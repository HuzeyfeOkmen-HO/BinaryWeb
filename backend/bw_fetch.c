#define _POSIX_C_SOURCE 200809L
#include <bw/backend.h>
#include <bw/browser.h>
#include "bwc/bw_uri.h"
#include "bwc/bw_security.h"
#include "bwc/bw_transport.h"
#include "bwc/bw_discovery.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void seterr(char *e, size_t n, const char *s) {
    if (e && n) (void)snprintf(e, n, "%s", s);
}

bool bw_backend_fetch_bw(const char *url, const char *output, char *error, size_t error_size) {
    if (!url || strncmp(url, "bw://", 5) != 0) {
        seterr(error, error_size, "Only bw:// URIs are supported");
        return false;
    }

    /* Parse the URI to extract domain and path */
    const char *path_start = strchr(url + 5, '/');
    char domain[256] = {0};
    const char *request_path = "/binary-web.bwsite";

    if (path_start) {
        size_t domain_len = path_start - (url + 5);
        if (domain_len < sizeof(domain)) {
            snprintf(domain, domain_len + 1, "%s", url + 5);
            request_path = path_start;
        }
    } else {
        snprintf(domain, sizeof(domain), "%s", url + 5);
    }

    /* For bw://bw.binaryweb.com, try BW Protocol network first, then fallback to local */
    if (strstr(domain, "bw.binaryweb.com")) {
        /* Try BW Protocol network fetch */
        BwSecurityKeyPair keypair;
        (void)memset(&keypair, 0, sizeof(keypair));

        BwTransportClient *client = bw_transport_client_create();
        if (!client) {
            seterr(error, error_size, "Failed to create transport client");
            goto local_fallback;
        }

        /* Try to connect to known BW Protocol servers */
        const char *servers[] = {
            "127.0.0.1:9443",
            "bw.binaryweb.com:8443",
            NULL
        };

        bool connected = false;
        for (int i = 0; servers[i] && !connected; i++) {
            char server_addr[64];
            uint16_t server_port = 8443;
            sscanf(servers[i], "%63[^:]:%hu", server_addr, &server_port);

            if (bw_transport_client_connect(client, server_addr, server_port, NULL, NULL)) {
                connected = true;
                break;
            }
        }

        if (!connected) {
            bw_transport_client_destroy(client);
            seterr(error, error_size, "No BW Protocol server reachable");
            goto local_fallback;
        }

        /* Create stream and request */
        uint32_t stream_id = bw_transport_stream_create(client->active_connection);
        if (stream_id == 0) {
            bw_transport_client_disconnect(client);
            bw_transport_client_destroy(client);
            seterr(error, error_size, "Failed to create stream");
            goto local_fallback;
        }

        if (!bw_transport_client_send(client, (const uint8_t*)request_path,
                                       strlen(request_path), stream_id)) {
            bw_transport_client_disconnect(client);
            bw_transport_client_destroy(client);
            seterr(error, error_size, "Failed to send request");
            goto local_fallback;
        }

        /* Receive response */
        uint8_t response_buffer[65536];
        size_t response_length = 0;

        if (!bw_transport_client_receive(client, response_buffer, sizeof(response_buffer),
                                         &response_length, &stream_id)) {
            bw_transport_client_disconnect(client);
            bw_transport_client_destroy(client);
            seterr(error, error_size, "Failed to receive response");
            goto local_fallback;
        }

        bw_transport_client_disconnect(client);
        bw_transport_client_destroy(client);

        /* Save to output file */
        FILE *dst = fopen(output, "wb");
        if (!dst) {
            seterr(error, error_size, "Failed to create output file");
            return false;
        }

        size_t written = fwrite(response_buffer, 1, response_length, dst);
        fclose(dst);

        if (written != response_length) {
            seterr(error, error_size, "Failed to write complete file");
            return false;
        }

        BwSiteInfo info;
        if (!bw_site_validate_file(output, &info, error, error_size)) {
            unlink(output);
            return false;
        }

        seterr(error, error_size, "Downloaded via BW Protocol network");
        return true;
    }

local_fallback:
    /* Fallback to local file */
    const char *local_path = "bw-sites/binary-web.bwsite";
    FILE *src = fopen(local_path, "rb");
    if (!src) {
        seterr(error, error_size, "Local demo file not found and network unreachable");
        return false;
    }

    fseek(src, 0, SEEK_END);
    long size = ftell(src);
    fseek(src, 0, SEEK_SET);

    if (size <= 0 || size > 10 * 1024 * 1024) {
        fclose(src);
        seterr(error, error_size, "Invalid file size");
        return false;
    }

    uint8_t *data = malloc((size_t)size);
    if (!data) {
        fclose(src);
        seterr(error, error_size, "Out of memory");
        return false;
    }

    size_t read = fread(data, 1, (size_t)size, src);
    fclose(src);

    FILE *dst = fopen(output, "wb");
    if (!dst) {
        free(data);
        seterr(error, error_size, "Failed to create output file");
        return false;
    }

    size_t written = fwrite(data, 1, read, dst);
    fclose(dst);
    free(data);

    if (written != read) {
        seterr(error, error_size, "Failed to write complete file");
        return false;
    }

    BwSiteInfo info;
    if (!bw_site_validate_file(output, &info, error, error_size)) {
        unlink(output);
        return false;
    }

    seterr(error, error_size, "Loaded local demo file (network unavailable)");
    return true;
}
