#define _POSIX_C_SOURCE 200809L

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

#include "bwc/bw_uri.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool parse_hex(const char *hex, uint8_t *out, size_t out_size)
{
    if (hex == nullptr || out == nullptr) {
        return false;
    }

    const size_t hex_len = strlen(hex);
    if (hex_len != out_size * 2U) {
        return false;
    }

    for (size_t i = 0; i < out_size; i++) {
        const char high = hex[i * 2U];
        const char low = hex[i * 2U + 1U];

        if (!isxdigit((unsigned char)high) || !isxdigit((unsigned char)low)) {
            return false;
        }

        const uint8_t high_val = (uint8_t)(high <= '9' ? high - '0' : 
                                               (high <= 'F' ? high - 'A' + 10 : high - 'a' + 10));
        const uint8_t low_val = (uint8_t)(low <= '9' ? low - '0' :
                                              (low <= 'F' ? low - 'A' + 10 : low - 'a' + 10));

        out[i] = (high_val << 4U) | low_val;
    }

    return true;
}

static bool is_hex_string(const char *str, size_t expected_length)
{
    if (str == nullptr) {
        return false;
    }

    const size_t len = strlen(str);
    if (len != expected_length) {
        return false;
    }

    for (size_t i = 0; i < len; i++) {
        if (!isxdigit((unsigned char)str[i])) {
            return false;
        }
    }

    return true;
}

bool bw_uri_parse(const char *const uri, BwUri *const out)
{
    if (uri == nullptr || out == nullptr) {
        return false;
    }

    (void)memset(out, 0, sizeof(BwUri));
    (void)snprintf(out->original, sizeof(out->original), "%s", uri);

    /* Check for bw:// prefix */
    if (strncmp(uri, "bw://", 5U) != 0) {
        return false;
    }

    const char *rest = uri + 5U;
    const char *slash = strchr(rest, '/');

    if (slash == nullptr) {
        /* Only node ID or keyword */
        if (strcmp(rest, "local") == 0) {
            out->type = BW_URI_TYPE_LOCAL;
            return true;
        }
        if (strcmp(rest, "private") == 0) {
            out->type = BW_URI_TYPE_PRIVATE;
            return true;
        }
        if (is_hex_string(rest, BW_URI_NODE_ID_SIZE * 2U)) {
            out->type = BW_URI_TYPE_NODE_PATH;
            if (!parse_hex(rest, out->node_id, BW_URI_NODE_ID_SIZE)) {
                return false;
            }
            (void)snprintf(out->path, sizeof(out->path), "/");
            return true;
        }
        return false;
    }

    /* Extract node ID or domain name */
    const size_t node_id_len = (size_t)(slash - rest);
    if (node_id_len == BW_URI_NODE_ID_SIZE * 2U && is_hex_string(rest, node_id_len)) {
        if (!parse_hex(rest, out->node_id, BW_URI_NODE_ID_SIZE)) {
            return false;
        }
    } else if (node_id_len == 5 && strcmp(rest, "local") == 0) {
        out->type = BW_URI_TYPE_LOCAL;
        const char *path = slash + 1;
        (void)snprintf(out->path, sizeof(out->path), "%s", path);
        return true;
    } else if (node_id_len > 0 && node_id_len < sizeof(out->domain)) {
        /* Domain name */
        out->type = BW_URI_TYPE_DOMAIN;
        (void)snprintf(out->domain, sizeof(out->domain), "%.*s", (int)node_id_len, rest);
    } else {
        return false;
    }

    /* Extract path or content hash */
    const char *after_slash = slash + 1U;
    const size_t after_len = strlen(after_slash);

    if (out->type == BW_URI_TYPE_DOMAIN) {
        (void)snprintf(out->path, sizeof(out->path), "%s", after_slash);
        return true;
    }

    if (after_len == BW_URI_CONTENT_HASH_SIZE * 2U && is_hex_string(after_slash, after_len)) {
        out->type = BW_URI_TYPE_NODE_HASH;
        if (!parse_hex(after_slash, out->content_hash, BW_URI_CONTENT_HASH_SIZE)) {
            return false;
        }
    } else {
        out->type = BW_URI_TYPE_NODE_PATH;
        (void)snprintf(out->path, sizeof(out->path), "%s", after_slash);
    }

    return true;
}

bool bw_uri_parse_hash(const char *const uri, uint8_t *const node_id,
                        uint8_t *const content_hash)
{
    BwUri parsed;
    if (!bw_uri_parse(uri, &parsed)) {
        return false;
    }

    if (parsed.type != BW_URI_TYPE_NODE_HASH) {
        return false;
    }

    if (node_id != nullptr) {
        (void)memcpy(node_id, parsed.node_id, BW_URI_NODE_ID_SIZE);
    }
    if (content_hash != nullptr) {
        (void)memcpy(content_hash, parsed.content_hash, BW_URI_CONTENT_HASH_SIZE);
    }

    return true;
}

bool bw_uri_parse_path(const char *const uri, uint8_t *const node_id,
                       char *const path, const size_t path_size)
{
    BwUri parsed;
    if (!bw_uri_parse(uri, &parsed)) {
        return false;
    }

    if (parsed.type != BW_URI_TYPE_NODE_PATH && parsed.type != BW_URI_TYPE_LOCAL) {
        return false;
    }

    if (node_id != nullptr && parsed.type == BW_URI_TYPE_NODE_PATH) {
        (void)memcpy(node_id, parsed.node_id, BW_URI_NODE_ID_SIZE);
    }
    if (path != nullptr && path_size > 0U) {
        const size_t path_len = strlen(parsed.path);
        if (path_len + 1 > path_size) {
            return false; /* path does not fit — never silently truncate */
        }
        (void)memcpy(path, parsed.path, path_len + 1);
    }

    return true;
}

bool bw_uri_build_node_hash(const uint8_t *const node_id, const uint8_t *const content_hash,
                             char *const out, const size_t out_size)
{
    if (node_id == nullptr || content_hash == nullptr || out == nullptr) {
        return false;
    }

    if (out_size < 5U + BW_URI_NODE_ID_SIZE * 2U + 1U + BW_URI_CONTENT_HASH_SIZE * 2U + 1U) {
        return false;
    }

    size_t offset = 0U;
    (void)memcpy(out + offset, "bw://", 4U);
    offset += 4U;

    for (size_t i = 0; i < BW_URI_NODE_ID_SIZE; i++) {
        (void)snprintf(out + offset, out_size - offset, "%02x", node_id[i]);
        offset += 2U;
    }

    out[offset++] = '/';

    for (size_t i = 0; i < BW_URI_CONTENT_HASH_SIZE; i++) {
        (void)snprintf(out + offset, out_size - offset, "%02x", content_hash[i]);
        offset += 2U;
    }

    out[offset] = '\0';
    return true;
}

bool bw_uri_build_node_path(const uint8_t *const node_id, const char *const path,
                             char *const out, const size_t out_size)
{
    if (node_id == nullptr || path == nullptr || out == nullptr) {
        return false;
    }

    const size_t path_len = strlen(path);
    if (out_size < 5U + BW_URI_NODE_ID_SIZE * 2U + 1U + path_len + 1U) {
        return false;
    }

    size_t offset = 0U;
    (void)memcpy(out + offset, "bw://", 4U);
    offset += 4U;

    for (size_t i = 0; i < BW_URI_NODE_ID_SIZE; i++) {
        (void)snprintf(out + offset, out_size - offset, "%02x", node_id[i]);
        offset += 2U;
    }

    out[offset++] = '/';
    (void)snprintf(out + offset, out_size - offset, "%s", path);

    return true;
}

bool bw_uri_validate(const char *const uri)
{
    BwUri parsed;
    return bw_uri_parse(uri, &parsed);
}

bool bw_uri_is_valid_node_id(const uint8_t *const node_id)
{
    if (node_id == nullptr) {
        return false;
    }

    /* Check if not all zeros */
    bool all_zero = true;
    for (size_t i = 0; i < BW_URI_NODE_ID_SIZE; i++) {
        if (node_id[i] != 0U) {
            all_zero = false;
            break;
        }
    }

    return !all_zero;
}

bool bw_uri_is_valid_content_hash(const uint8_t *const hash)
{
    if (hash == nullptr) {
        return false;
    }

    /* Check if not all zeros */
    bool all_zero = true;
    for (size_t i = 0; i < BW_URI_CONTENT_HASH_SIZE; i++) {
        if (hash[i] != 0U) {
            all_zero = false;
            break;
        }
    }

    return !all_zero;
}
