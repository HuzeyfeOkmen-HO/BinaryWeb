/*
 * test_transport.c — encrypted end-to-end transport test (v1.0.0).
 *
 * Forks a server child (own ML-KEM keypair) and connects a client
 * with its own keypair. The client performs the two-leg ML-KEM
 * handshake, sends a DATA payload, and the server child verifies
 * that the decrypted payload matches before exiting 0.
 *
 * Exits 77 (ctest SKIP) when /dev/bwkm is absent.
 */

#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE

#include "bwc/bw_security.h"
#include "bwc/bw_transport.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define TEST_PORT 18531U
#define TEST_PAYLOAD "hello-encrypted-transport"

#define CHECK(cond, msg) do { \
    if (!(cond)) { \
        (void)fprintf(stderr, "FAIL: %s (errno=%d %s)\n", msg, errno, strerror(errno)); \
        return 1; \
    } \
} while (0)

static void sleep_ms(long ms)
{
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (ms % 1000) * 1000000L;
    (void)nanosleep(&ts, nullptr);
}

/* Server child: runs the transport loop until the expected
 * plaintext arrives, then _exit(0); any other outcome _exit != 0.
 * Writes one readiness byte to ready_fd once listening. */
static _Noreturn void run_server_child(int ready_fd)
{
    BwSecurityKeyPair keypair;
    if (!bw_security_generate_keypair(&keypair)) {
        _exit(10);
    }

    BwTransportServer *server = bw_transport_server_create(TEST_PORT);
    if (server == nullptr) {
        _exit(11);
    }
    (void)bw_transport_server_set_keypair(server, &keypair);
    if (!bw_transport_server_start(server)) {
        _exit(12);
    }

    const char ready = 'R';
    const ssize_t ready_written = write(ready_fd, &ready, 1);
    (void)ready_written;
    (void)close(ready_fd);

    const size_t expected_len = strlen(TEST_PAYLOAD);
    struct timespec start_ts;
    (void)clock_gettime(CLOCK_MONOTONIC, &start_ts);
    for (;;) {
        (void)bw_transport_server_process(server, 50);
        for (size_t i = 0; i < server->connection_count; i++) {
            const BwTransportConnection *conn = &server->connections[i];
            if (conn->is_established && conn->recv_len > 0U) {
                const bool match = conn->recv_len == expected_len &&
                    memcmp(conn->recv_buf, TEST_PAYLOAD, expected_len) == 0;
                (void)bw_transport_server_destroy(server);
                _exit(match ? 0 : 3);
            }
        }
        struct timespec now_ts;
        (void)clock_gettime(CLOCK_MONOTONIC, &now_ts);
        const double elapsed_s = (double)(now_ts.tv_sec - start_ts.tv_sec) +
                                 (double)(now_ts.tv_nsec - start_ts.tv_nsec) / 1.0e9;
        if (elapsed_s > 20.0) {
            break;
        }
        sleep_ms(5);
    }

    (void)bw_transport_server_destroy(server);
    _exit(4);
}

int main(void)
{
    if (access("/dev/bwkm", F_OK) != 0) {
        (void)fprintf(stderr, "SKIP: /dev/bwkm not present (bwkm.ko not loaded)\n");
        return 77;
    }

    int ready_pipe[2];
    CHECK(pipe(ready_pipe) == 0, "create ready pipe");

    const pid_t child = fork();
    CHECK(child >= 0, "fork server child");
    if (child == 0) {
        (void)close(ready_pipe[0]);
        run_server_child(ready_pipe[1]);
    }
    (void)close(ready_pipe[1]);

    /* Wait until the child is listening (EOF if it died early). */
    char ready_byte = 0;
    const ssize_t ready_got = read(ready_pipe[0], &ready_byte, 1);
    (void)close(ready_pipe[0]);
    CHECK(ready_got == 1 && ready_byte == 'R', "server child ready");

    BwSecurityKeyPair keypair;
    bool have_keypair = bw_security_generate_keypair(&keypair) != 0;
    CHECK(have_keypair, "client generate keypair");

    BwTransportClient *client = bw_transport_client_create();
    CHECK(client != nullptr, "client create");
    const bool connected = bw_transport_client_connect(client, "127.0.0.1",
                                                       TEST_PORT, &keypair, nullptr);
    CHECK(connected, "client connect (encrypted handshake)");

    BwTransportConnection *conn = client->active_connection;
    CHECK(conn != nullptr, "client active connection");
    const uint32_t stream_id = bw_transport_stream_create(conn);
    CHECK(stream_id != 0U, "client stream create");
    const bool sent = bw_transport_client_send(client,
                                               (const uint8_t *)TEST_PAYLOAD,
                                               strlen(TEST_PAYLOAD), stream_id);
    CHECK(sent, "client send encrypted DATA");
    /* The send nonce counter only advances on the encrypt path:
     * this proves the payload left encrypted, not plaintext. */
    CHECK(conn->send_nonce.counter > 0U, "client encrypt path used");

    /* Reap the server child: exit 0 means it received and decrypted
     * the exact payload. */
    int status = 0;
    bool reaped = false;
    for (int iter = 0; iter < 80 && !reaped; iter++) {
        const pid_t done = waitpid(child, &status, WNOHANG);
        if (done == child) {
            reaped = true;
        } else {
            sleep_ms(100);
        }
    }
    if (!reaped) {
        (void)kill(child, SIGKILL);
        (void)waitpid(child, &status, 0);
    }

    bw_transport_client_destroy(client);
    bw_security_secure_zero(&keypair, sizeof(keypair));

    CHECK(reaped, "server child exited in time");
    CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0,
          "server received exact decrypted payload");

    (void)printf("transport encrypted e2e test passed\n");
    return 0;
}
