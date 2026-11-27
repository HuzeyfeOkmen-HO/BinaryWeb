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
#include "bwc/bw_fileshare.h"
#include "bwc/bw_uri.h"

#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static void bw_sleep_ms(const int milliseconds)
{
    struct timespec ts;
    ts.tv_sec = milliseconds / 1000;
    ts.tv_nsec = (milliseconds % 1000) * 1000000L;
    nanosleep(&ts, nullptr);
}

static volatile sig_atomic_t server_running = 1;

static void signal_handler(int signum)
{
    (void)signum;
    server_running = 0;
}

static void print_usage(const char *program_name)
{
    (void)fprintf(stderr,
        "Usage: %s [OPTIONS]\n\n"
        "Binary Web Protocol Server\n\n"
        "Options:\n"
        "  -p, --port PORT       Listen port (default: 8443)\n"
        "  -d, --directory DIR   Directory to share (default: ./bw-sites)\n"
        "  --no-discovery        Disable mDNS discovery\n"
        "  --no-fileshare        Disable file sharing\n"
        "  -h, --help            Show this help\n",
        program_name);
}

int main(int argc, char **argv)
{
    const char *port_str = "8443";
    const char *directory = "./bw-sites";
    bool enable_discovery = true;
    bool enable_fileshare = true;

    /* Parse arguments */
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            print_usage(argv[0]);
            return EXIT_SUCCESS;
        }
        if (strcmp(argv[i], "-p") == 0 || strcmp(argv[i], "--port") == 0) {
            if (i + 1 >= argc) {
                (void)fprintf(stderr, "Error: --port requires an argument\n");
                return EXIT_FAILURE;
            }
            port_str = argv[++i];
            continue;
        }
        if (strcmp(argv[i], "-d") == 0 || strcmp(argv[i], "--directory") == 0) {
            if (i + 1 >= argc) {
                (void)fprintf(stderr, "Error: --directory requires an argument\n");
                return EXIT_FAILURE;
            }
            directory = argv[++i];
            continue;
        }
        if (strcmp(argv[i], "--no-discovery") == 0) {
            enable_discovery = false;
            continue;
        }
        if (strcmp(argv[i], "--no-fileshare") == 0) {
            enable_fileshare = false;
            continue;
        }
        (void)fprintf(stderr, "Error: unknown option '%s'\n", argv[i]);
        print_usage(argv[0]);
        return EXIT_FAILURE;
    }

    const uint16_t port = (uint16_t)atoi(port_str);
    if (port == 0) {
        (void)fprintf(stderr, "Error: invalid port '%s'\n", port_str);
        return EXIT_FAILURE;
    }

    /* Setup signal handlers */
    (void)signal(SIGINT, signal_handler);
    (void)signal(SIGTERM, signal_handler);

    /* Disable stdout buffering */
    setbuf(stdout, nullptr);
    setbuf(stderr, nullptr);

    (void)printf("BW Protocol Server v1.0\n");
    (void)printf("=========================\n");
    (void)printf("Port: %u\n", port);
    (void)printf("Directory: %s\n", directory);
    (void)printf("Discovery: %s\n", enable_discovery ? "enabled" : "disabled");
    (void)printf("Fileshare: %s\n", enable_fileshare ? "enabled" : "disabled");
    (void)printf("\n");
    (void)fflush(stdout);

    /* Generate security keypair */
    BwSecurityKeyPair keypair;
    if (!bw_security_generate_keypair(&keypair)) {
        (void)fprintf(stderr, "Error: failed to generate security keypair\n");
        return EXIT_FAILURE;
    }

    (void)printf("Node ID: ");
    for (size_t i = 0; i < BW_SECURITY_NODE_ID_SIZE; i++) {
        (void)printf("%02x", keypair.node_id[i]);
    }
    (void)printf("\n\n");

    /* Initialize discovery */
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

        /* Set keypair for discovery */
        (void)bw_discovery_set_keypair(discovery, &keypair);

        /* Advertise service */
        BwDiscoveryService service;
        (void)snprintf(service.name, sizeof(service.name), "bw-server");
        service.port = port;
        (void)snprintf(service.description, sizeof(service.description),
                      "Binary Web Protocol Server");
        (void)bw_discovery_advertise_service(discovery, &service);

        /* Announce presence */
        (void)bw_discovery_announce(discovery, port);

        (void)printf("Discovery started on %s:%d\n",
                      BW_DISCOVERY_MULTICAST_GROUP, BW_DISCOVERY_MULTICAST_PORT);
    }

    /* Initialize fileshare */
    BwFileShareContext *fileshare = nullptr;
    if (enable_fileshare) {
        fileshare = bw_fileshare_create(directory);
        if (fileshare == nullptr) {
            (void)fprintf(stderr, "Error: failed to create fileshare context\n");
            if (discovery != nullptr) {
                bw_discovery_destroy(discovery);
            }
            return EXIT_FAILURE;
        }

        /* Scan directory for .bwsite files */
        (void)bw_fileshare_scan_directory(fileshare);

        size_t file_count = 0;
        const BwFileShareEntry *files = bw_fileshare_get_files(fileshare, &file_count);
        (void)printf("Fileshare initialized: %zu .bwsite file(s) shared\n", file_count);
        for (size_t i = 0; i < file_count; i++) {
            (void)printf("  [%zu] %s (hash: ", i + 1, files[i].path);
            for (size_t j = 0; j < 8; j++) {
                (void)printf("%02x", files[i].content_hash[j]);
            }
            (void)printf("...)\n");
        }
        (void)printf("\n");
    }

    /* Initialize transport server */
    BwTransportServer *server = bw_transport_server_create(port);
    if (server == nullptr) {
        (void)fprintf(stderr, "Error: failed to create transport server\n");
        if (discovery != nullptr) {
            bw_discovery_destroy(discovery);
        }
        return EXIT_FAILURE;
    }

    if (!bw_transport_server_start(server)) {
        (void)fprintf(stderr, "Error: failed to start transport server\n");
        bw_transport_server_destroy(server);
        if (discovery != nullptr) {
            bw_discovery_destroy(discovery);
        }
        return EXIT_FAILURE;
    }

    (void)printf("Transport server listening on port %u\n", port);
    (void)printf("Server ready. Press Ctrl+C to stop.\n\n");

    /* Main loop */
    while (server_running) {
        /* Process discovery events */
        if (discovery != nullptr) {
            (void)bw_discovery_process_events(discovery, 100);
        }

        /* Process transport events */
        (void)bw_transport_server_process(server, 100);

        /* Handle DATA frames - send files from fileshare */
        if (enable_fileshare && fileshare != nullptr) {
            for (size_t i = 0; i < server->connection_count; i++) {
                BwTransportConnection *conn = &server->connections[i];
                if (conn->socket >= 0 && conn->is_established) {
                    /* Check for incoming data requests */
                    uint8_t request_buffer[1024];
                    size_t request_length = 0;
                    uint32_t request_stream_id = 0;

                    if (bw_transport_connection_receive(conn, request_buffer, sizeof(request_buffer), &request_length, &request_stream_id)) {
                        if (request_length > 0) {
                            (void)printf("Received request: %.*s on stream %u\n", (int)request_length, request_buffer, request_stream_id);

                            /* Parse request path */
                            char request_path[256];
                            (void)snprintf(request_path, sizeof(request_path), "%.*s", (int)request_length, request_buffer);

                            /* Build file path (ensure a '/' separator) */
                            char file_path[512];
                            if (request_path[0] == '/')
                                (void)snprintf(file_path, sizeof(file_path), "%s%s", directory, request_path);
                            else
                                (void)snprintf(file_path, sizeof(file_path), "%s/%s", directory, request_path);

                            /* Try to open and send the file */
                            FILE *f = fopen(file_path, "rb");
                            if (f) {
                                fseek(f, 0, SEEK_END);
                                long size = ftell(f);
                                fseek(f, 0, SEEK_SET);
                                if (size > 0 && size < 65536) {
                                    uint8_t *data = malloc((size_t)size);
                                    if (data) {
                                        fread(data, 1, (size_t)size, f);
                                        /* Send on the same stream */
                                        bw_transport_connection_send(conn, data, (size_t)size, request_stream_id);
                                        (void)printf("Sent %ld bytes on stream %u\n", size, request_stream_id);
                                        free(data);
                                    }
                                }
                                fclose(f);
                            } else {
                                (void)printf("File not found: %s\n", file_path);
                            }
                        }
                    }
                }
            }
        }

        /* Announce presence periodically */
        static int announce_counter = 0;
        if (discovery != nullptr && ++announce_counter >= 300) {
            (void)bw_discovery_announce(discovery, port);
            announce_counter = 0;
        }

        bw_sleep_ms(10);
    }

    (void)printf("\nShutting down...\n");

    /* Cleanup */
    bw_transport_server_destroy(server);
    if (discovery != nullptr) {
        bw_discovery_destroy(discovery);
    }
    if (fileshare != nullptr) {
        bw_fileshare_destroy(fileshare);
    }

    /* Securely wipe keypair */
    bw_security_secure_zero(&keypair, sizeof(keypair));

    (void)printf("Server stopped.\n");
    return EXIT_SUCCESS;
}
