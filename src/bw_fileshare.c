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

#include "bwc/bw_fileshare.h"
#include "bwc/util.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

/* SHA-256 provided by Rust libbwsc (opt-disabled). */
extern void bwsc_sha256(uint8_t *out, const uint8_t *data, size_t len);

BwFileShareContext *bw_fileshare_create(const char *const base_directory)
{
    if (base_directory == nullptr) {
        (void)fprintf(stderr, "bwc: base directory cannot be null\n");
        return nullptr;
    }

    BwFileShareContext *ctx = calloc(1, sizeof(BwFileShareContext));
    if (ctx == nullptr) {
        (void)fprintf(stderr, "bwc: failed to allocate fileshare context\n");
        return nullptr;
    }

    (void)snprintf(ctx->base_directory, sizeof(ctx->base_directory), "%s", base_directory);
    ctx->file_count = 0U;
    ctx->is_scanning = false;

    return ctx;
}

void bw_fileshare_destroy(BwFileShareContext *const ctx)
{
    if (ctx == nullptr) {
        return;
    }

    if (ctx->is_scanning) {
        (void)bw_fileshare_stop_autoscan(ctx);
    }

    free(ctx);
}

bool bw_fileshare_compute_hash(const char *const path, uint8_t *const hash_out)
{
    if (path == nullptr || hash_out == nullptr) {
        return false;
    }

    uint8_t *data = nullptr;
    size_t length = 0U;

    if (!bwc_read_file(path, 64U * 1024U * 1024U, &data, &length)) {
        return false;
    }

    /* Compute SHA-256 hash (Rust libbwsc) */
    bwsc_sha256(hash_out, data, length);
    free(data);

    return true;
}

bool bw_fileshare_validate_bwsite(const char *const path)
{
    if (path == nullptr) {
        return false;
    }

    /* Check file extension */
    if (!bwc_has_suffix(path, ".bwsite")) {
        return false;
    }

    /* Check if file exists and is readable */
    FILE *f = fopen(path, "rb");
    if (f == nullptr) {
        return false;
    }

    /* Read magic bytes */
    uint8_t magic[8];
    if (fread(magic, 1, sizeof(magic), f) != sizeof(magic)) {
        fclose(f);
        return false;
    }

    fclose(f);

    /* Validate magic - accept both BWPKG and BWSITE formats */
    const uint8_t expected_bw_pkg[8] = {
        'B', 'W', 'P', 'K', 'G', '\r', '\n', 0x1aU
    };
    const uint8_t expected_bw_site[8] = {
        'B', 'W', 'S', 'I', 'T', 'E', 0x00, 0x01
    };

    return memcmp(magic, expected_bw_pkg, sizeof(magic)) == 0 ||
           memcmp(magic, expected_bw_site, sizeof(magic)) == 0;
}

bool bw_fileshare_add_file(BwFileShareContext *const ctx, const char *const path)
{
    if (ctx == nullptr || path == nullptr) {
        return false;
    }

    if (ctx->file_count >= BW_FILESHARE_MAX_FILES) {
        (void)fprintf(stderr, "bwc: fileshare table full\n");
        return false;
    }

    /* Check if file already exists */
    for (size_t i = 0; i < ctx->file_count; i++) {
        if (strcmp(ctx->files[i].path, path) == 0) {
            /* Update existing entry */
            if (!bw_fileshare_compute_hash(path, ctx->files[i].content_hash)) {
                return false;
            }

            struct stat info;
            if (stat(path, &info) == 0) {
                ctx->files[i].size = (uint64_t)info.st_size;
                ctx->files[i].last_modified = (uint64_t)info.st_mtime;
            }
            ctx->files[i].is_shared = true;
            return true;
        }
    }

    /* Add new file */
    BwFileShareEntry *entry = &ctx->files[ctx->file_count];
    (void)snprintf(entry->path, sizeof(entry->path), "%s", path);

    if (!bw_fileshare_compute_hash(path, entry->content_hash)) {
        return false;
    }

    struct stat info;
    if (stat(path, &info) == 0) {
        entry->size = (uint64_t)info.st_size;
        entry->last_modified = (uint64_t)info.st_mtime;
    } else {
        entry->size = 0U;
        entry->last_modified = 0U;
    }

    entry->is_shared = true;
    ctx->file_count++;

    return true;
}

bool bw_fileshare_remove_file(BwFileShareContext *const ctx, const char *const path)
{
    if (ctx == nullptr || path == nullptr) {
        return false;
    }

    for (size_t i = 0; i < ctx->file_count; i++) {
        if (strcmp(ctx->files[i].path, path) == 0) {
            /* Remove by shifting */
            for (size_t j = i; j + 1 < ctx->file_count; j++) {
                ctx->files[j] = ctx->files[j + 1];
            }
            ctx->file_count--;
            return true;
        }
    }

    return false;
}

const BwFileShareEntry *bw_fileshare_find_by_hash(BwFileShareContext *const ctx,
                                                   const uint8_t *const content_hash)
{
    if (ctx == nullptr || content_hash == nullptr) {
        return nullptr;
    }

    for (size_t i = 0; i < ctx->file_count; i++) {
        if (memcmp(ctx->files[i].content_hash, content_hash, BW_FILESHARE_CONTENT_HASH_SIZE) == 0) {
            return &ctx->files[i];
        }
    }

    return nullptr;
}

const BwFileShareEntry *bw_fileshare_find_by_path(BwFileShareContext *const ctx,
                                                   const char *const path)
{
    if (ctx == nullptr || path == nullptr) {
        return nullptr;
    }

    for (size_t i = 0; i < ctx->file_count; i++) {
        if (strcmp(ctx->files[i].path, path) == 0) {
            return &ctx->files[i];
        }
    }

    return nullptr;
}

const BwFileShareEntry *bw_fileshare_get_files(BwFileShareContext *const ctx,
                                                size_t *const file_count)
{
    if (ctx == nullptr) {
        return nullptr;
    }

    if (file_count != nullptr) {
        *file_count = ctx->file_count;
    }

    return ctx->files;
}

bool bw_fileshare_scan_directory(BwFileShareContext *const ctx)
{
    if (ctx == nullptr) {
        return false;
    }

    DIR *dir = opendir(ctx->base_directory);
    if (dir == nullptr) {
        (void)fprintf(stderr, "bwc: failed to open directory '%s': %s\n",
                      ctx->base_directory, strerror(errno));
        return false;
    }

    struct dirent *entry;
    while ((entry = readdir(dir)) != nullptr) {
        /* Skip . and .. */
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
            continue;
        }

        /* Build full path */
        char full_path[BW_FILESHARE_MAX_PATH];
        const size_t base_len = strlen(ctx->base_directory);
        const size_t name_len = strlen(entry->d_name);
        const size_t need = base_len + 1U + name_len + 1U;
        if (need < base_len || need > sizeof(full_path)) {
            continue; /* path too long — skip this entry */
        }
        (void)memcpy(full_path, ctx->base_directory, base_len);
        full_path[base_len] = '/';
        (void)memcpy(full_path + base_len + 1U, entry->d_name, name_len + 1U);

        /* Check if it's a regular file */
        struct stat info;
        if (stat(full_path, &info) != 0 || !S_ISREG(info.st_mode)) {
            continue;
        }

        /* Validate .bwsite files */
        if (bw_fileshare_validate_bwsite(full_path)) {
            (void)bw_fileshare_add_file(ctx, full_path);
        }
    }

    closedir(dir);
    return true;
}

bool bw_fileshare_read_content(BwFileShareContext *const ctx, const uint8_t *const content_hash,
                               uint8_t **const data_out, size_t *const length_out)
{
    if (ctx == nullptr || content_hash == nullptr || data_out == nullptr || length_out == nullptr) {
        return false;
    }

    const BwFileShareEntry *entry = bw_fileshare_find_by_hash(ctx, content_hash);
    if (entry == nullptr) {
        (void)fprintf(stderr, "bwc: file not found by hash\n");
        return false;
    }

    return bwc_read_file(entry->path, 64U * 1024U * 1024U, data_out, length_out);
}

bool bw_fileshare_write_content(BwFileShareContext *const ctx, const char *const path,
                                const uint8_t *const data, const size_t length)
{
    if (ctx == nullptr || path == nullptr) {
        return false;
    }

    /* Build full path */
    char full_path[BW_FILESHARE_MAX_PATH];
    const size_t base_len = strlen(ctx->base_directory);
    const size_t name_len = strlen(path);
    const size_t need = base_len + 1U + name_len + 1U;
    if (need < base_len || need > sizeof(full_path)) {
        return false; /* path too long — never write to a truncated path */
    }
    (void)memcpy(full_path, ctx->base_directory, base_len);
    full_path[base_len] = '/';
    (void)memcpy(full_path + base_len + 1U, path, name_len + 1U);

    /* Write atomically */
    const bool success = bwc_write_atomic(full_path, data, length, 0644U);
    if (success) {
        /* Add to fileshare if it's a .bwsite */
        if (bw_fileshare_validate_bwsite(full_path)) {
            (void)bw_fileshare_add_file(ctx, full_path);
        }
    }

    return success;
}

bool bw_fileshare_set_change_callback(BwFileShareContext *const ctx,
                                      const BwFileShareCallback callback,
                                      void *const user_data)
{
    if (ctx == nullptr) {
        return false;
    }

    /* TODO: Implement callback storage and invocation */
    (void)callback;
    (void)user_data;
    return true;
}

bool bw_fileshare_start_autoscan(BwFileShareContext *const ctx, const int interval_seconds)
{
    if (ctx == nullptr) {
        return false;
    }

    if (ctx->is_scanning) {
        return true;
    }

    /* TODO: Implement proper thread-based autoscan */
    (void)interval_seconds;
    ctx->is_scanning = true;

    return true;
}

bool bw_fileshare_stop_autoscan(BwFileShareContext *const ctx)
{
    if (ctx == nullptr) {
        return false;
    }

    ctx->is_scanning = false;
    return true;
}
