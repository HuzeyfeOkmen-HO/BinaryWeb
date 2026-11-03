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

#ifndef BWC_BW_FILESHARE_H
#define BWC_BW_FILESHARE_H

#include "bwc/common.h"
#include <stddef.h>
#include <stdint.h>

#define BW_FILESHARE_MAX_PATH 4096
#define BW_FILESHARE_MAX_FILES 1024
#define BW_FILESHARE_CONTENT_HASH_SIZE 32U

typedef struct {
    char path[BW_FILESHARE_MAX_PATH];
    uint8_t content_hash[BW_FILESHARE_CONTENT_HASH_SIZE];
    uint64_t size;
    uint64_t last_modified;
    bool is_shared;
} BwFileShareEntry;

typedef struct {
    BwFileShareEntry files[BW_FILESHARE_MAX_FILES];
    size_t file_count;
    char base_directory[BW_FILESHARE_MAX_PATH];
    bool is_scanning;
    void *user_data;
} BwFileShareContext;

typedef void (*BwFileShareCallback)(const BwFileShareEntry *entry, void *user_data);

/* Context management */
BwFileShareContext *bw_fileshare_create(const char *base_directory);
void bw_fileshare_destroy(BwFileShareContext *ctx);

/* Directory scanning */
bool bw_fileshare_scan_directory(BwFileShareContext *ctx);
bool bw_fileshare_start_autoscan(BwFileShareContext *ctx, int interval_seconds);
bool bw_fileshare_stop_autoscan(BwFileShareContext *ctx);

/* File operations */
bool bw_fileshare_add_file(BwFileShareContext *ctx, const char *path);
bool bw_fileshare_remove_file(BwFileShareContext *ctx, const char *path);
const BwFileShareEntry *bw_fileshare_find_by_hash(BwFileShareContext *ctx,
                                                   const uint8_t *content_hash);
const BwFileShareEntry *bw_fileshare_find_by_path(BwFileShareContext *ctx,
                                                   const char *path);
const BwFileShareEntry *bw_fileshare_get_files(BwFileShareContext *ctx,
                                                size_t *file_count);

/* Content handling */
bool bw_fileshare_read_content(BwFileShareContext *ctx, const uint8_t *content_hash,
                               uint8_t **data_out, size_t *length_out);
bool bw_fileshare_write_content(BwFileShareContext *ctx, const char *path,
                                const uint8_t *data, size_t length);

/* Callbacks */
bool bw_fileshare_set_change_callback(BwFileShareContext *ctx,
                                      BwFileShareCallback callback,
                                      void *user_data);

/* Utility functions */
bool bw_fileshare_compute_hash(const char *path, uint8_t *hash_out);
bool bw_fileshare_validate_bwsite(const char *path);

#endif
