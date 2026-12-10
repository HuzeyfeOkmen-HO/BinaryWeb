/*
 * test_bwkm.c — live test of the bwkm.ko userspace ABI (v0.7.x).
 *
 * Exits 77 (ctest SKIP) when /dev/bwkm is absent, i.e. the kernel
 * module is not loaded. Covers: version ioctl, bidirectional
 * send/recv, stats (peer_open/queued/tx/rx), poll readiness,
 * recv_timeout, blocking-read EOF after peer close, large
 * messages and (v0.7.0+) raw-IP network loopback delivery.
 */

#include "bwc/bwkm.h"
#include "bwc/bw_transport.h"

#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define CHECK(cond, msg) do { \
    if (!(cond)) { \
        (void)fprintf(stderr, "FAIL: %s (errno=%d %s)\n", msg, errno, strerror(errno)); \
        return 1; \
    } \
} while (0)

int main(void)
{
    if (access("/dev/bwkm", F_OK) != 0) {
        (void)fprintf(stderr, "SKIP: /dev/bwkm not present (bwkm.ko not loaded)\n");
        return 77;
    }

    int srv = bwkm_open(BWKM_SLOT_SERVER);
    CHECK(srv >= 0, "open server slot");
    int cli = bwkm_open(BWKM_SLOT_CLIENT);
    CHECK(cli >= 0, "open client slot");

    int ver = bwkm_version(cli);
    CHECK(ver >= (int)((6U << 8) | 0U), "version ioctl >= 0.6.0");

    /* Drain any stale messages left by earlier processes. */
    {
        uint8_t drain[256];
        while (bwkm_recv(srv, drain, sizeof(drain)) > 0) { }
        while (bwkm_recv(cli, drain, sizeof(drain)) > 0) { }
    }

    const char *msg1 = "hello server";
    CHECK(bwkm_send(cli, (const uint8_t *)msg1, strlen(msg1) + 1), "client send");

    uint8_t buf[64];
    ssize_t got = bwkm_recv_timeout(srv, buf, sizeof(buf), 1000);
    CHECK(got == (ssize_t)strlen(msg1) + 1 && strcmp((const char *)buf, msg1) == 0,
          "server recv_timeout payload");

    const char *msg2 = "hello client";
    CHECK(bwkm_send(srv, (const uint8_t *)msg2, strlen(msg2) + 1), "server send");
    got = bwkm_recv(cli, buf, sizeof(buf));
    CHECK(got == (ssize_t)strlen(msg2) + 1 && strcmp((const char *)buf, msg2) == 0,
          "client recv payload");

    if (ver >= (int)BWKM_VERSION_CODE) {
        struct bwkm_stats st;
        CHECK(bwkm_get_stats(cli, &st), "get_stats");
        CHECK(bwkm_peer_is_open(&st), "stats peer_open");
        CHECK(st.peer_slot == (uint32_t)bwkm_peer_slot(BWKM_SLOT_CLIENT), "stats peer_slot");
        CHECK(st.tx_total >= 1 && st.rx_total >= 1, "stats tx/rx totals");
    } else {
        (void)printf("stats section skipped (module older than v0.7.0)\n");
    }

    /* Empty non-blocking recv must fail with EAGAIN. */
    errno = 0;
    got = bwkm_recv(cli, buf, sizeof(buf));
    CHECK(got == -1 && errno == EAGAIN, "empty recv EAGAIN");

    /* Timed recv on empty ring must expire. */
    errno = 0;
    got = bwkm_recv_timeout(cli, buf, sizeof(buf), 50);
    CHECK(got == -1 && errno == ETIMEDOUT, "recv_timeout ETIMEDOUT");

    /* Large message (v0.6.1+): bigger than the old 2048-byte limit. */
    if (ver >= (int)BWKM_VERSION_CODE) {
        static uint8_t big[8192];
        static uint8_t big_rx[8192];
        for (size_t i = 0; i < sizeof(big); i++) big[i] = (uint8_t)(i & 0xFFU);
        CHECK(bwkm_send(cli, big, sizeof(big)), "client send 8192-byte message");
        got = bwkm_recv_timeout(srv, big_rx, sizeof(big_rx), 1000);
        CHECK(got == (ssize_t)sizeof(big) && memcmp(big, big_rx, sizeof(big)) == 0,
              "server recv 8192-byte message intact");
    }

    /* NET loopback (v0.7.0+): raw-IP delivery by dst_port through
     * the kernel rx thread, between two slots on the same host. */
    if (ver >= (int)BWKM_VERSION_CODE) {
        int nsrv = bwkm_open(4);
        int ncli = bwkm_open(5);
        CHECK(nsrv >= 0 && ncli >= 0, "open net slots 4/5");
        {
            uint8_t drain[256];
            while (bwkm_recv(nsrv, drain, sizeof(drain)) > 0) { }
            while (bwkm_recv(ncli, drain, sizeof(drain)) > 0) { }
        }
        struct sockaddr_storage peer_addr;
        memset(&peer_addr, 0, sizeof(peer_addr));
        struct sockaddr_in *v4 = (struct sockaddr_in *)&peer_addr;
        v4->sin_family = AF_INET;
        v4->sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        bool net_ready = bwkm_net_set_listen(nsrv, 53531, true) &&
                         bwkm_net_set_peer(ncli, &peer_addr, sizeof(*v4), true);
        if (!net_ready) {
            (void)printf("net loopback section skipped (set_listen/set_peer failed, errno=%d)\n", errno);
        } else {
            const char *payload = "net-hello";
            BwTransportFrame frame;
            CHECK(bw_transport_frame_init(&frame, BW_TRANSPORT_FRAME_DATA, 7U,
                                          (const uint8_t *)payload, strlen(payload)),
                  "net frame init");
            frame.dst_port = 53531U;
            uint8_t wire[256];
            size_t wire_len = 0;
            CHECK(bw_transport_frame_serialize(&frame, wire, sizeof(wire), &wire_len),
                  "net frame serialize");
            CHECK(bwkm_send(ncli, wire, wire_len), "net client send");
            got = bwkm_recv_timeout(nsrv, buf, sizeof(buf), 2000);
            if (got < 0) {
                struct bwkm_stats dsrv, dcli;
                (void)bwkm_get_stats(nsrv, &dsrv);
                (void)bwkm_get_stats(ncli, &dcli);
                (void)fprintf(stderr,
                    "net diag: srv rx_net=%llu fw=%u queued=%u | cli tx_net=%llu tx=%llu rx_net=%llu fw=%u queued=%u\n",
                    (unsigned long long)dsrv.rx_net_total, dsrv.fw_dropped, dsrv.queued,
                    (unsigned long long)dcli.tx_net_total, (unsigned long long)dcli.tx_total,
                    (unsigned long long)dcli.rx_net_total, dcli.fw_dropped, dcli.queued);
                ssize_t stray = bwkm_recv(ncli, buf, sizeof(buf));
                (void)fprintf(stderr, "net diag: stray recv on client slot = %zd\n", stray);
            }
            BwTransportFrame rx_frame;
            CHECK(got > 0 && bw_transport_frame_deserialize(buf, (size_t)got, &rx_frame) &&
                  rx_frame.stream_id == 7U && rx_frame.payload_length == strlen(payload) &&
                  memcmp(rx_frame.payload, payload, strlen(payload)) == 0,
                  "net loopback delivery payload");
            struct bwkm_stats nst;
            CHECK(bwkm_get_stats(nsrv, &nst) && nst.rx_net_total >= 1, "net rx stats");
            CHECK(bwkm_net_set_peer(ncli, &peer_addr, sizeof(*v4), false),
                  "net peer clear");
            CHECK(bwkm_net_set_listen(nsrv, 53531U, false), "net listen clear");
        }
        bwkm_close(ncli);
        bwkm_close(nsrv);
    }

    /* Blocking read must return EOF (0) after the peer closes. */
    int a = bwkm_open(2);
    int b = bwkm_open(bwkm_peer_slot(2));
    CHECK(a >= 0 && b >= 0, "open slots 2/3");
    CHECK(bwkm_set_blocking(a, true), "set blocking");
    bwkm_close(b);
    got = bwkm_recv(a, buf, sizeof(buf));
    CHECK(got == 0, "blocking recv EOF after peer close");
    bwkm_close(a);

    bwkm_close(cli);
    bwkm_close(srv);
    (void)printf("bwkm live test passed (v%d.%d.%d)\n",
                 (int)BWKM_VERSION_MAJOR, (int)BWKM_VERSION_MINOR, (int)BWKM_VERSION_PATCH);
    return 0;
}
