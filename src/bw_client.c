#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE

/*
 * Copyright (C) 2026 Binary Web Compiler contributors
 *
 * This file is part of Binary Web Compiler (BWC).
 *
 * BWC is free software: you can redistribute it and/or modify it under the
 * terms of the GNU General Public License as published by the Free Software
 * Foundation, either version 3 of the License, or (at your option) any later
 * version.
 *
 * BWC is distributed in the hope that it will be useful, but WITHOUT ANY
 * WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
 * FOR A PARTICULAR PURPOSE. See the GNU General Public License for more
 * details.
 *
 * You should have received a copy of the GNU General Public License along
 * with BWC. If not, see <https://www.gnu.org/licenses/>.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "bwc/bw_security.h"
#include "bwc/bw_discovery.h"
#include "bwc/bw_transport.h"
#include "bwc/bw_uri.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sched.h>
#include <unistd.h>

static void bw_sleep_ms(const int milliseconds)
{
    struct timespec ts;
    ts.tv_sec = milliseconds / 1000;
    ts.tv_nsec = (milliseconds % 1000) * 1000000L;
    nanosleep(&ts, nullptr);
}

static void print_usage(const char *program_name)
{
    (void)fprintf(stderr,
        "Usage: %s [OPTIONS] COMMAND [ARGS]\n\n"
        "Binary Web Protocol Client\n\n"
        "Commands:\n"
        "  connect ADDRESS PORT    Connect to a specific server\n"
        "  discover              Discover available servers\n"
        "  list                  List discovered peers\n"
        "  get NODE_ID PATH      Get content from a node\n"
        "\n"
        "Options:\n"
        "  -d, --discovery       Enable mDNS discovery\n"
        "  -h, --help            Show this help\n",
        program_name);
}

static bool cmd_discover(BwDiscoveryContext *const discovery, BwSecurityKeyPair *const keypair)
{
    if (discovery == nullptr) {
        (void)fprintf(stderr, "Error: discovery not enabled\n");
        return false;
    }

    /* Set keypair for discovery */
    (void)bw_discovery_set_keypair(discovery, keypair);

    (void)printf("Discovering peers...\n");

    for (int i = 0; i < 50; i++) {
        (void)bw_discovery_process_events(discovery, 100);
        bw_sleep_ms(100);
    }

    size_t peer_count = 0;
    const BwDiscoveryPeer *peers = bw_discovery_get_peers(discovery, &peer_count);

    (void)printf("Found %zu peer(s):\n", peer_count);
    for (size_t i = 0; i < peer_count; i++) {
        (void)printf("  [%zu] ", i + 1);
        for (size_t j = 0; j < BW_DISCOVERY_NODE_ID_SIZE; j++) {
            (void)printf("%02x", peers[i].node_id[j]);
        }
        (void)printf(" @ %s:%u mac %s (latency: %ums)\n",
                      peers[i].address, peers[i].port,
                      peers[i].mac[0] ? peers[i].mac : "-", peers[i].latency_ms);
    }

    return true;
}

static bool cmd_list(BwDiscoveryContext *const discovery)
{
    if (discovery == nullptr) {
        (void)fprintf(stderr, "Error: discovery not enabled\n");
        return false;
    }

    size_t peer_count = 0;
    const BwDiscoveryPeer *peers = bw_discovery_get_peers(discovery, &peer_count);

    (void)printf("Discovered peers (%zu):\n", peer_count);
    for (size_t i = 0; i < peer_count; i++) {
        (void)printf("  [%zu] ", i + 1);
        for (size_t j = 0; j < 8; j++) {
            (void)printf("%02x", peers[i].node_id[j]);
        }
        (void)printf("... @ %s:%u mac %s\n", peers[i].address, peers[i].port,
                      peers[i].mac[0] ? peers[i].mac : "-");
    }

    return true;
}

static bool cmd_connect(const char *const address, const uint16_t port)
{
    (void)printf("Connecting to %s:%u...\n", address, port);

    /* Generate temporary keypair */
    BwSecurityKeyPair keypair;
    if (!bw_security_generate_keypair(&keypair)) {
        (void)fprintf(stderr, "Error: failed to generate keypair\n");
        return false;
    }

    /* Create client */
    BwTransportClient *client = bw_transport_client_create();
    if (client == nullptr) {
        (void)fprintf(stderr, "Error: failed to create client\n");
        return false;
    }

    /* Connect */
    if (!bw_transport_client_connect(client, address, port, &keypair, nullptr)) {
        (void)fprintf(stderr, "Error: failed to connect\n");
        bw_transport_client_destroy(client);
        return false;
    }

    (void)printf("Connected successfully!\n");
    BW_DEBUG("bwc[client]: transport connected via bwkm slot 1 to %s:%u\n", address, (unsigned)port);

    /* TODO: Implement actual data transfer */

    /* Cleanup */
    bw_transport_client_disconnect(client);
    bw_transport_client_destroy(client);
    bw_security_secure_zero(&keypair, sizeof(keypair));

    return true;
}

static bool cmd_get(const char *const uri, BwDiscoveryContext *const discovery, BwSecurityKeyPair *const keypair)
{
    (void)discovery;
    (void)keypair;
    (void)printf("Getting content from %s...\n", uri);

    /* Parse URI */
    BwUri parsed;
    if (!bw_uri_parse(uri, &parsed)) {
        (void)fprintf(stderr, "Error: invalid BW URI\n");
        return false;
    }

    /* Extract host and port from URI (defaults from BW_HOST/BW_PORT config) */
    char address[64] = {0};
    bw_copy_text(address, sizeof(address), bw_default_host());
    uint16_t port = bw_default_port();

    if (strlen(parsed.domain) > 0) {
        /* Check if domain contains a port */
        char *colon = strchr(parsed.domain, ':');
        if (colon) {
            *colon = '\0';
            port = (uint16_t)atoi(colon + 1);
        }
        size_t addr_len = strlen(parsed.domain);
        if (addr_len >= sizeof(address)) addr_len = sizeof(address) - 1;
        (void)memcpy(address, parsed.domain, addr_len);
        address[addr_len] = '\0';
    }

    (void)printf("Connecting to %s:%u...\n", address, port);

    BwTransportClient *client = bw_transport_client_create();
    if (client == nullptr) {
        (void)fprintf(stderr, "Error: failed to create client\n");
        return false;
    }

    /* Fresh ephemeral keypair: the server always completes the
       ML-KEM handshake, so plaintext demo mode is gone. */
    BwSecurityKeyPair ephemeral;
    if (!bw_security_generate_keypair(&ephemeral)) {
        (void)fprintf(stderr, "Error: failed to generate keypair\n");
        bw_transport_client_destroy(client);
        return false;
    }

    /* Connect with keypair for encryption */
    if (!bw_transport_client_connect(client, address, port, &ephemeral, nullptr)) {
        (void)fprintf(stderr, "Error: failed to connect\n");
        bw_security_secure_zero(&ephemeral, sizeof(ephemeral));
        bw_transport_client_destroy(client);
        return false;
    }

    (void)printf("Connected successfully\n");

    /* Give the server a cycle to reach ESTABLISHED before sending data */
    usleep(50000);

    /* Create stream */
    uint32_t stream_id = bw_transport_stream_create(client->active_connection);
    if (stream_id == 0) {
        (void)fprintf(stderr, "Error: failed to create stream\n");
        bw_transport_client_disconnect(client);
        bw_transport_client_destroy(client);
        bw_security_secure_zero(&ephemeral, sizeof(ephemeral));
        return false;
    }

    /* Send request for the path */
    const char *request_data = parsed.path;
    if (strlen(request_data) == 0) request_data = "/";
    if (!bw_transport_client_send(client, (const uint8_t *)request_data, strlen(request_data), stream_id)) {
        (void)fprintf(stderr, "Error: failed to send request\n");
        bw_transport_client_disconnect(client);
        bw_transport_client_destroy(client);
        bw_security_secure_zero(&ephemeral, sizeof(ephemeral));
        return false;
    }

    /* Streaming receive: 8-byte size header message, then body
       messages until the advertised size is complete. The idle
       timer resets on every message, so a slow-but-alive transfer
       never times out while a dead peer is detected after ~30 s
       of silence. */
    uint8_t response_buffer[65536];
    char output_path[256];
    const char *filename = strrchr(parsed.path, '/');
    if (filename && strlen(filename) > 1) {
        filename++; /* Skip the / */
    } else if (parsed.path[0] != '\0' && strcmp(parsed.path, "/") != 0) {
        filename = parsed.path;
    } else {
        filename = "content";
    }
    /* Save under the original filename (basename of the URL path;
       extension preserved, e.g. profile_picture.jxl stays .jxl). */
    (void)snprintf(output_path, sizeof(output_path), "%.255s", filename);

    uint64_t file_size = 0;
    uint64_t received = 0;
    bool have_header = false;
    bool failed = false;
    FILE *out = nullptr;
    int idle_attempts = 0;
    while (!failed) {
        size_t response_length = 0;
        uint32_t recv_stream = 0;
        const bool got_msg =
            bw_transport_client_receive(client, response_buffer, sizeof(response_buffer),
                                        &response_length, &recv_stream) &&
            response_length > 0;
        if (!got_msg) {
            /* Transport receive already polls briefly; a short
               yield avoids busy-spinning without throttling ACK
               generation (previous 20 ms sleep). ~30 s silence
               budget at ~50 us/turn would spin too long, so count
               turns against a generous cap instead. */
            if (++idle_attempts > 200000) {
                failed = true;
            } else {
                (void)sched_yield();
            }
            continue;
        }
        idle_attempts = 0;

        if (!have_header) {
            /* skip the raw-socket echo of our own request */
            if (response_length == strlen(request_data) &&
                memcmp(response_buffer, request_data, response_length) == 0) {
                continue;
            }
            if (response_length != BW_FILESHARE_HEADER_SIZE) {
                (void)fprintf(stderr, "Error: bad response header (%zu bytes)\n", response_length);
                failed = true;
                break;
            }
            for (size_t i = 0; i < BW_FILESHARE_HEADER_SIZE; i++) {
                file_size |= (uint64_t)response_buffer[i] << (8 * i);
            }
            if (file_size == BW_FILESHARE_NOT_FOUND) {
                (void)fprintf(stderr, "Error: file not found on server\n");
                failed = true;
                break;
            }
            have_header = true;
            out = fopen(output_path, "wb");
            if (out == nullptr) {
                (void)fprintf(stderr, "Error: cannot create %s\n", output_path);
                failed = true;
                break;
            }
            if (file_size == 0) {
                break;
            }
            continue;
        }

        if (out == nullptr || received + response_length > file_size) {
            (void)fprintf(stderr, "Error: received more data than advertised\n");
            failed = true;
            break;
        }
        if (fwrite(response_buffer, 1, response_length, out) != response_length) {
            (void)fprintf(stderr, "Error: failed to write %s\n", output_path);
            failed = true;
            break;
        }
        received += response_length;
        if (received == file_size) {
            break;
        }
    }
    if (out != nullptr) {
        fclose(out);
    }
    if (failed || !have_header || received != file_size) {
        (void)fprintf(stderr, "Error: download failed (%llu of %llu bytes)\n",
                      (unsigned long long)received, (unsigned long long)file_size);
        (void)unlink(output_path);
        bw_transport_client_disconnect(client);
        bw_transport_client_destroy(client);
        bw_security_secure_zero(&ephemeral, sizeof(ephemeral));
        return false;
    }

    (void)printf("Received %llu bytes\n", (unsigned long long)received);
    (void)printf("Saved to %s\n", output_path);

    bw_transport_client_disconnect(client);
    bw_transport_client_destroy(client);
    bw_security_secure_zero(&ephemeral, sizeof(ephemeral));
    return true;
}

int main(int argc, char **argv)
{
    bool enable_discovery = false;

    /* Parse options */
    int arg_index = 1;
    while (arg_index < argc) {
        if (strcmp(argv[arg_index], "-h") == 0 || strcmp(argv[arg_index], "--help") == 0) {
            print_usage(argv[0]);
            return EXIT_SUCCESS;
        }
        if (strcmp(argv[arg_index], "-d") == 0 || strcmp(argv[arg_index], "--discovery") == 0) {
            enable_discovery = true;
            arg_index++;
            continue;
        }
        if (argv[arg_index][0] == '-') {
            (void)fprintf(stderr, "Error: unknown option '%s'\n", argv[arg_index]);
            print_usage(argv[0]);
            return EXIT_FAILURE;
        }
        break;
    }

    if (arg_index >= argc) {
        (void)fprintf(stderr, "Error: no command specified\n");
        print_usage(argv[0]);
        return EXIT_FAILURE;
    }

    const char *command = argv[arg_index++];

    /* Initialize discovery if enabled */
    BwDiscoveryContext *discovery = nullptr;
    if (enable_discovery) {
        discovery = bw_discovery_create();
        if (discovery == nullptr) {
            (void)fprintf(stderr, "Error: failed to create discovery context\n");
            return EXIT_FAILURE;
        }

        if (!bw_discovery_start(discovery)) {
            (void)fprintf(stderr, "Error: failed to start discovery\n");
            bw_discovery_destroy(discovery);
            return EXIT_FAILURE;
        }

        (void)printf("Discovery enabled on %s:%d\n",
                      BW_DISCOVERY_MULTICAST_GROUP, BW_DISCOVERY_MULTICAST_PORT);
    }

    /* Execute command */
    bool success = false;

    /* Generate keypair for discovery */
    BwSecurityKeyPair keypair;
    (void)memset(&keypair, 0, sizeof(keypair));
    if (enable_discovery) {
        if (!bw_security_generate_keypair(&keypair)) {
            (void)fprintf(stderr, "Error: failed to generate keypair\n");
            if (discovery != nullptr) {
                bw_discovery_destroy(discovery);
            }
            return EXIT_FAILURE;
        }
    }

    if (strcmp(command, "discover") == 0) {
        success = cmd_discover(discovery, &keypair);
    } else if (strcmp(command, "list") == 0) {
        success = cmd_list(discovery);
    } else if (strcmp(command, "connect") == 0) {
        if (arg_index + 1 >= argc) {
            (void)fprintf(stderr, "Error: connect requires ADDRESS and PORT\n");
            success = false;
        } else {
            const char *address = argv[arg_index];
            const uint16_t port = (uint16_t)atoi(argv[arg_index + 1]);
            success = cmd_connect(address, port);
        }
    } else if (strcmp(command, "get") == 0) {
        if (arg_index >= argc) {
            (void)fprintf(stderr, "Error: get requires URI\n");
            success = false;
        } else {
            success = cmd_get(argv[arg_index], discovery, &keypair);
        }
    } else {
        (void)fprintf(stderr, "Error: unknown command '%s'\n", command);
        print_usage(argv[0]);
        success = false;
    }

    /* Cleanup */
    if (discovery != nullptr) {
        bw_discovery_destroy(discovery);
    }
    if (enable_discovery) {
        bw_security_secure_zero(&keypair, sizeof(keypair));
    }

    return success ? EXIT_SUCCESS : EXIT_FAILURE;
}
