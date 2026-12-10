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
    if (!e || !n) return;
    size_t len = strlen(s);
    if (len >= n) len = n - 1;
    memcpy(e, s, len);
    e[len] = '\0';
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
        const size_t domain_len = (size_t)(path_start - (url + 5));
        if (domain_len < sizeof(domain)) {
            (void)memcpy(domain, url + 5, domain_len);
            domain[domain_len] = '\0';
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

        /* Try to connect to bootstrap BW Protocol peers (BW_BOOTSTRAP env or built-in seeds) */
        char bootstrap[512];
        bw_bootstrap_list(bootstrap, sizeof(bootstrap));

        bool connected = false;
        char *boot_save = NULL;
        for (char *tok = strtok_r(bootstrap, ",", &boot_save); tok && !connected;
             tok = strtok_r(NULL, ",", &boot_save)) {
            char server_addr[128];
            uint16_t server_port = bw_default_port();
            if (!bw_parse_endpoint(tok, server_addr, sizeof(server_addr), &server_port, bw_default_port())) {
                continue;
            }
            if (bw_transport_client_connect(client, server_addr, server_port, NULL, NULL)) {
                connected = true;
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
