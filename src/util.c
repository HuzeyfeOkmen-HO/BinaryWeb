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

#include "bwc/util.h"

#include <errno.h>
#include <limits.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>

static_assert(sizeof(uint16_t) == 2U, "uint16_t must be 2 bytes");
static_assert(sizeof(uint32_t) == 4U, "uint32_t must be 4 bytes");
static_assert(sizeof(uint64_t) == 8U, "uint64_t must be 8 bytes");

bool bwc_read_file(const char *const path, const size_t maximum_size,
                   uint8_t **const data_out, size_t *const length_out)
{
    *data_out = nullptr;
    *length_out = 0U;

    FILE *stream = fopen(path, "rb");
    if (stream == nullptr) {
        (void)fprintf(stderr, "bwc: cannot open '%s': %s\n", path, strerror(errno));
        return false;
    }

    struct stat info;
    if (fstat(fileno(stream), &info) != 0 || !S_ISREG(info.st_mode) ||
        info.st_size < 0 || (uintmax_t)info.st_size > (uintmax_t)maximum_size) {
        (void)fprintf(stderr, "bwc: '%s' is not a regular file or exceeds the %zu-byte limit\n",
                      path, maximum_size);
        (void)fclose(stream);
        return false;
    }

    const size_t length = (size_t)info.st_size;
    uint8_t *data = malloc(length == 0U ? 1U : length);
    if (data == nullptr) {
        (void)fprintf(stderr, "bwc: out of memory reading '%s'\n", path);
        (void)fclose(stream);
        return false;
    }

    size_t offset = 0U;
    while (offset < length) {
        const size_t count = fread(data + offset, 1U, length - offset, stream);
        if (count == 0U) {
            if (ferror(stream) != 0) {
                (void)fprintf(stderr, "bwc: failed reading '%s': %s\n", path,
                              errno != 0 ? strerror(errno) : "I/O error");
            } else {
                (void)fprintf(stderr, "bwc: '%s' changed or was truncated while reading\n", path);
            }
            free(data);
            (void)fclose(stream);
            return false;
        }
        offset += count;
    }

    if (fclose(stream) != 0) {
        (void)fprintf(stderr, "bwc: failed closing '%s': %s\n", path, strerror(errno));
        free(data);
        return false;
    }
    *data_out = data;
    *length_out = length;
    return true;
}

bool bwc_write_all(FILE *const stream, const void *const data, const size_t length)
{
    const uint8_t *const bytes = data;
    size_t offset = 0U;
    while (offset < length) {
        const size_t count = fwrite(bytes + offset, 1U, length - offset, stream);
        if (count == 0U) {
            return false;
        }
        offset += count;
    }
    return true;
}

char *bwc_make_temp_path(const char *const near_path, const char *const prefix)
{
    const char *slash = strrchr(near_path, '/');
    const size_t directory_length = slash == nullptr ? 0U : (size_t)(slash - near_path + 1);
    const size_t prefix_length = strlen(prefix);
    static const char template_suffix[] = "XXXXXX";
    if (directory_length > SIZE_MAX - prefix_length - sizeof template_suffix) {
        (void)fprintf(stderr, "bwc: temporary path is too long\n");
        return nullptr;
    }

    const size_t allocation = directory_length + prefix_length + sizeof template_suffix;
    char *path = malloc(allocation);
    if (path == nullptr) {
        (void)fprintf(stderr, "bwc: out of memory creating temporary path\n");
        return nullptr;
    }
    if (directory_length != 0U) {
        (void)memcpy(path, near_path, directory_length);
    }
    (void)memcpy(path + directory_length, prefix, prefix_length);
    (void)memcpy(path + directory_length + prefix_length, template_suffix,
                 sizeof template_suffix);

    const int fd = mkstemp(path);
    if (fd < 0) {
        (void)fprintf(stderr, "bwc: cannot create temporary file near '%s': %s\n",
                      near_path, strerror(errno));
        free(path);
        return nullptr;
    }
    if (close(fd) != 0) {
        (void)fprintf(stderr, "bwc: cannot close temporary file '%s': %s\n",
                      path, strerror(errno));
        (void)unlink(path);
        free(path);
        return nullptr;
    }
    return path;
}

bool bwc_write_atomic(const char *const path, const void *const data, const size_t length,
                      const unsigned int mode)
{
    const char *slash = strrchr(path, '/');
    const size_t directory_length = slash == nullptr ? 0U : (size_t)(slash - path + 1);
    static const char temp_name[] = ".bwc-write-XXXXXX";
    if (directory_length > SIZE_MAX - sizeof temp_name) {
        (void)fprintf(stderr, "bwc: output path is too long\n");
        return false;
    }
    char *temporary = malloc(directory_length + sizeof temp_name);
    if (temporary == nullptr) {
        (void)fprintf(stderr, "bwc: out of memory creating temporary output path\n");
        return false;
    }
    if (directory_length != 0U) {
        (void)memcpy(temporary, path, directory_length);
    }
    (void)memcpy(temporary + directory_length, temp_name, sizeof temp_name);

    const int fd = mkstemp(temporary);
    if (fd < 0) {
        (void)fprintf(stderr, "bwc: cannot create temporary output: %s\n", strerror(errno));
        free(temporary);
        return false;
    }

    FILE *stream = fdopen(fd, "wb");
    if (stream == nullptr) {
        (void)fprintf(stderr, "bwc: cannot open temporary output stream: %s\n", strerror(errno));
        (void)close(fd);
        (void)unlink(temporary);
        free(temporary);
        return false;
    }

    bool success = bwc_write_all(stream, data, length);
    if (success && fflush(stream) != 0) {
        success = false;
    }
    if (success && fchmod(fileno(stream), (mode_t)mode) != 0) {
        (void)fprintf(stderr, "bwc: cannot set output permissions: %s\n", strerror(errno));
        success = false;
    }
    if (fclose(stream) != 0) {
        success = false;
    }
    if (success && rename(temporary, path) != 0) {
        (void)fprintf(stderr, "bwc: cannot publish '%s': %s\n", path, strerror(errno));
        success = false;
    }
    if (!success) {
        (void)unlink(temporary);
        (void)fprintf(stderr, "bwc: failed writing '%s' atomically\n", path);
    }
    free(temporary);
    return success;
}

char *bwc_default_package_path(const char *const source_path)
{
    const size_t length = strlen(source_path);
    if (length < 3U) {
        return nullptr;
    }
    if (memcmp(source_path + length - 3U, ".bw", 3U) != 0) {
        return nullptr;
    }
    if (length > SIZE_MAX - 4U) {
        return nullptr;
    }
    char *const output = malloc(length + 4U);
    if (output == nullptr) {
        return nullptr;
    }
    (void)memcpy(output, source_path, length + 1U);
    (void)memcpy(output + length - 3U, ".bwpkg", sizeof ".bwpkg");
    return output;
}

char *bwc_default_native_path(const char *const source_path)
{
    const size_t length = strlen(source_path);
    if (length < 3U) {
        return nullptr;
    }
    if (memcmp(source_path + length - 3U, ".bw", 3U) != 0) {
        return nullptr;
    }
    const size_t stem_length = length - 3U;
    char *const output = malloc(stem_length + 1U);
    if (output == nullptr) {
        return nullptr;
    }
    (void)memcpy(output, source_path, stem_length);
    output[stem_length] = '\0';
    return output;
}

bool bwc_has_suffix(const char *const path, const char *const suffix)
{
    const size_t path_length = strlen(path);
    const size_t suffix_length = strlen(suffix);
    return path_length >= suffix_length &&
           memcmp(path + path_length - suffix_length, suffix, suffix_length) == 0;
}

uint16_t bwc_get_u16le(const uint8_t *const bytes)
{
    return (uint16_t)((uint16_t)bytes[0] | ((uint16_t)bytes[1] << 8U));
}

uint32_t bwc_get_u32le(const uint8_t *const bytes)
{
    return (uint32_t)bytes[0] |
           ((uint32_t)bytes[1] << 8U) |
           ((uint32_t)bytes[2] << 16U) |
           ((uint32_t)bytes[3] << 24U);
}

uint64_t bwc_get_u64le(const uint8_t *const bytes)
{
    uint64_t value = 0U;
    for (size_t index = 0U; index < 8U; ++index) {
        value |= (uint64_t)bytes[index] << (index * 8U);
    }
    return value;
}

void bwc_put_u16le(uint8_t *const bytes, const uint16_t value)
{
    bytes[0] = (uint8_t)(value & 0xffU);
    bytes[1] = (uint8_t)((value >> 8U) & 0xffU);
}

void bwc_put_u32le(uint8_t *const bytes, const uint32_t value)
{
    bytes[0] = (uint8_t)(value & 0xffU);
    bytes[1] = (uint8_t)((value >> 8U) & 0xffU);
    bytes[2] = (uint8_t)((value >> 16U) & 0xffU);
    bytes[3] = (uint8_t)((value >> 24U) & 0xffU);
}

void bwc_put_u64le(uint8_t *const bytes, const uint64_t value)
{
    for (size_t index = 0U; index < 8U; ++index) {
        bytes[index] = (uint8_t)((value >> (index * 8U)) & 0xffU);
    }
}

uint32_t bwc_crc32(const uint8_t *const bytes, const size_t length)
{
    uLong checksum = crc32(0L, Z_NULL, 0);
    size_t offset = 0U;
    while (offset < length) {
        const size_t remaining = length - offset;
        const uInt chunk = remaining > (size_t)UINT_MAX ? UINT_MAX : (uInt)remaining;
        checksum = crc32(checksum, bytes + offset, chunk);
        offset += (size_t)chunk;
    }
    return (uint32_t)checksum;
}
