#define _POSIX_C_SOURCE 200809L
#include "site_internal.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static void err(char *out, size_t n, const char *s) {
    if (!out || !n) return;
    size_t len = strlen(s);
    if (len >= n) len = n - 1;
    memcpy(out, s, len);
    out[len] = '\0';
}

static uint32_t crc32_simple(const uint8_t *p, size_t n) {
    uint32_t c = 0xffffffffu;
    for (size_t i = 0; i < n; i++) {
        c ^= p[i];
        for (int j = 0; j < 8; j++)
            c = (c >> 1) ^ (0x82f63b78u & (uint32_t)-(int32_t)(c & 1u));
    }
    return ~c;
}

static void fill_title_from_payload(const uint8_t *p, uint32_t n, BwSiteInfo *info) {
    if (!info || n < 3 || p[0] != BW_OP_SITE_TITLE) return;
    uint32_t z = ((uint32_t)p[1] << 8) | p[2];
    if (3u + z > n) return;
    size_t copy = z < sizeof(info->title) - 1u ? z : sizeof(info->title) - 1u;
    memcpy(info->title, p + 3, copy);
    info->title[copy] = 0;
}

bool bw_site_load_bytes(const char *path, uint8_t **payload, uint32_t *payload_size,
                        BwSiteInfo *info, char *error, size_t error_size) {
    static const unsigned char magic[8] = {'B', 'W', 'S', 'I', 'T', 'E', 0, 1};
    if (payload) *payload = NULL;
    if (payload_size) *payload_size = 0;
    if (!path || !*path) {
        err(error, error_size, "missing package path");
        return false;
    }
    struct stat st;
    if (stat(path, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size < 16) {
        err(error, error_size, "package is missing, not a regular file, or truncated");
        return false;
    }
    if ((uint64_t)st.st_size > (uint64_t)BW_SITE_MAX_SIZE + 16u) {
        err(error, error_size, "package exceeds 64 MiB limit");
        return false;
    }
    FILE *f = fopen(path, "rb");
    if (!f) {
        err(error, error_size, strerror(errno));
        return false;
    }
    unsigned char h[16];
    if (fread(h, 1, sizeof h, f) != sizeof h) {
        fclose(f);
        err(error, error_size, "truncated BWSITE header");
        return false;
    }
    if (memcmp(h, magic, 8) != 0) {
        fclose(f);
        size_t plen = strlen(path);
        if (plen >= 3 && strcmp(path + plen - 3, ".bw") == 0)
            err(error, error_size, "this is BW source; compile it with bwcc source.bw -o site.bwsite");
        else
            err(error, error_size, "not a BWSITE package (missing BW SITE magic)");
        return false;
    }
    uint32_t len = ((uint32_t)h[8] << 24) | ((uint32_t)h[9] << 16) | ((uint32_t)h[10] << 8) | h[11];
    uint32_t expected = ((uint32_t)h[12] << 24) | ((uint32_t)h[13] << 16) | ((uint32_t)h[14] << 8) | h[15];
    if (len == 0 || len > BW_SITE_MAX_SIZE || (uint64_t)len + 16u != (uint64_t)st.st_size) {
        fclose(f);
        err(error, error_size, "invalid BWSITE header or payload length");
        return false;
    }
    uint8_t *buf = malloc(len);
    if (!buf) {
        fclose(f);
        err(error, error_size, "out of memory");
        return false;
    }
    if (fread(buf, 1, len, f) != len) {
        fclose(f);
        free(buf);
        err(error, error_size, "truncated BWSITE payload");
        return false;
    }
    (void)fclose(f);
    if (crc32_simple(buf, len) != expected) {
        free(buf);
        err(error, error_size, "BWSITE CRC mismatch");
        return false;
    }
    if (info) {
        memset(info, 0, sizeof *info);
        info->payload_size = len;
        info->checksum = expected;
        (void)snprintf(info->title, sizeof info->title, "Binary Web site");
        fill_title_from_payload(buf, len, info);
    }
    if (payload) *payload = buf;
    else free(buf);
    if (payload_size) *payload_size = len;
    err(error, error_size, "ok");
    return true;
}

bool bw_site_validate_file(const char *path, BwSiteInfo *info, char *error, size_t error_size) {
    uint8_t *payload = NULL;
    uint32_t n = 0;
    bool ok = bw_site_load_bytes(path, &payload, &n, info, error, error_size);
    free(payload);
    (void)n;
    return ok;
}

const char *bw_browser_version(void) { return "Binary Web Browser 0.3.1"; }
