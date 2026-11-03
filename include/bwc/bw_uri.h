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

#ifndef BWC_BW_URI_H
#define BWC_BW_URI_H

#include "bwc/common.h"
#include <stddef.h>
#include <stdint.h>

#define BW_URI_MAX_LENGTH 512
#define BW_URI_NODE_ID_SIZE 32U
#define BW_URI_CONTENT_HASH_SIZE 32U
#define BW_URI_PATH_MAX 256

typedef enum {
    BW_URI_TYPE_NODE_HASH,      /* bw://node-id/content-hash */
    BW_URI_TYPE_NODE_PATH,      /* bw://node-id/path */
    BW_URI_TYPE_DOMAIN,         /* bw://domain/path */
    BW_URI_TYPE_LOCAL,          /* bw://local/path */
    BW_URI_TYPE_PRIVATE,        /* bw://private/session */
    BW_URI_TYPE_INVALID
} BwUriType;

typedef struct {
    BwUriType type;
    uint8_t node_id[BW_URI_NODE_ID_SIZE];
    uint8_t content_hash[BW_URI_CONTENT_HASH_SIZE];
    char path[BW_URI_PATH_MAX];
    char domain[128];
    char original[BW_URI_MAX_LENGTH];
} BwUri;

/* URI parsing */
bool bw_uri_parse(const char *uri, BwUri *out);
bool bw_uri_parse_hash(const char *uri, uint8_t *node_id, uint8_t *content_hash);
bool bw_uri_parse_path(const char *uri, uint8_t *node_id, char *path, size_t path_size);

/* URI construction */
bool bw_uri_build_node_hash(const uint8_t *node_id, const uint8_t *content_hash,
                             char *out, size_t out_size);
bool bw_uri_build_node_path(const uint8_t *node_id, const char *path,
                             char *out, size_t out_size);

/* Validation */
bool bw_uri_validate(const char *uri);
bool bw_uri_is_valid_node_id(const uint8_t *node_id);
bool bw_uri_is_valid_content_hash(const uint8_t *hash);

#endif
