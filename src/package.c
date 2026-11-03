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

#include "bwc/package.h"

#include "bwc/util.h"

#include <limits.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

static const uint8_t package_magic[8] = {
    'B', 'W', 'P', 'K', 'G', '\r', '\n', 0x1aU
};

bool bwc_package_write(const char *const path, const uint8_t *const ir, const size_t ir_length,
                       const bool debug_enabled)
{
    if (ir == nullptr || ir_length < 8U || ir_length > BWC_MAX_PAYLOAD_SIZE ||
        memcmp(ir, "BWIR", 4U) != 0) {
        (void)fprintf(stderr, "bwc: cannot package invalid or oversized BWIR\n");
        return false;
    }
    if ((uintmax_t)ir_length > (uintmax_t)ULONG_MAX) {
        (void)fprintf(stderr, "bwc: BWIR is too large for zlib on this platform\n");
        return false;
    }

    const uLong input_length = (uLong)ir_length;
    const uLongf compressed_capacity = compressBound(input_length);
    if ((uintmax_t)compressed_capacity > (uintmax_t)SIZE_MAX ||
        (uintmax_t)compressed_capacity > (uintmax_t)BWC_MAX_PACKAGE_SIZE) {
        (void)fprintf(stderr, "bwc: compressed BWPkg would exceed the package size limit\n");
        return false;
    }

    uint8_t *compressed = malloc((size_t)compressed_capacity);
    if (compressed == nullptr) {
        (void)fprintf(stderr, "bwc: out of memory compressing BWIR\n");
        return false;
    }
    uLongf compressed_length = compressed_capacity;
    const int result = compress2(compressed, &compressed_length, ir, input_length,
                                 Z_BEST_COMPRESSION);
    if (result != Z_OK) {
        (void)fprintf(stderr, "bwc: zlib compression failed (code %d)\n", result);
        free(compressed);
        return false;
    }

    if ((uintmax_t)compressed_length > (uintmax_t)SIZE_MAX - BWC_PACKAGE_HEADER_SIZE) {
        (void)fprintf(stderr, "bwc: compressed package size overflow\n");
        free(compressed);
        return false;
    }
    const size_t output_length = BWC_PACKAGE_HEADER_SIZE + (size_t)compressed_length;
    uint8_t *output = calloc(output_length, 1U);
    if (output == nullptr) {
        (void)fprintf(stderr, "bwc: out of memory assembling BWPkg\n");
        free(compressed);
        return false;
    }

    (void)memcpy(output, package_magic, sizeof package_magic);
    bwc_put_u16le(output + 8U, BWC_PACKAGE_HEADER_SIZE);
    bwc_put_u16le(output + 10U, BWC_PACKAGE_VERSION_MAJOR);
    bwc_put_u16le(output + 12U, BWC_PACKAGE_VERSION_MINOR);
    bwc_put_u16le(output + 14U, BWC_IR_VERSION_MAJOR);
    bwc_put_u16le(output + 16U, BWC_IR_VERSION_MINOR);
    bwc_put_u16le(output + 18U, 1U); /* zlib-wrapped DEFLATE */
    bwc_put_u32le(output + 20U, debug_enabled ? 1U : 0U);
    bwc_put_u64le(output + 24U, (uint64_t)ir_length);
    bwc_put_u64le(output + 32U, (uint64_t)compressed_length);
    bwc_put_u32le(output + 40U, bwc_crc32(ir, ir_length));
    bwc_put_u32le(output + 44U, 0U);
    (void)memcpy(output + BWC_PACKAGE_HEADER_SIZE, compressed, (size_t)compressed_length);

    const bool success = bwc_write_atomic(path, output, output_length, 0644U);
    if (!success) {
        (void)fprintf(stderr, "bwc: failed writing package '%s'\n", path);
    }
    free(output);
    free(compressed);
    return success;
}

bool bwc_package_load(const char *const path, BwcPackage *const package_out)
{
    *package_out = (BwcPackage){ 0 };
    uint8_t *file = nullptr;
    size_t file_length = 0U;
    if (!bwc_read_file(path, BWC_MAX_PACKAGE_SIZE + BWC_PACKAGE_HEADER_SIZE,
                       &file, &file_length)) {
        return false;
    }
    if (file_length < BWC_PACKAGE_HEADER_SIZE ||
        memcmp(file, package_magic, sizeof package_magic) != 0) {
        (void)fprintf(stderr, "bwc: '%s' is not a valid BWPkg file (bad magic or truncated header)\n", path);
        free(file);
        return false;
    }

    const uint16_t header_size = bwc_get_u16le(file + 8U);
    const uint16_t package_major = bwc_get_u16le(file + 10U);
    const uint16_t package_minor = bwc_get_u16le(file + 12U);
    const uint16_t ir_major = bwc_get_u16le(file + 14U);
    const uint16_t ir_minor = bwc_get_u16le(file + 16U);
    const uint16_t compression = bwc_get_u16le(file + 18U);
    const uint32_t flags = bwc_get_u32le(file + 20U);
    const uint64_t unpacked_size_u64 = bwc_get_u64le(file + 24U);
    const uint64_t compressed_size_u64 = bwc_get_u64le(file + 32U);
    const uint32_t expected_crc = bwc_get_u32le(file + 40U);
    const uint32_t reserved = bwc_get_u32le(file + 44U);

    if (header_size != BWC_PACKAGE_HEADER_SIZE ||
        package_major != BWC_PACKAGE_VERSION_MAJOR ||
        package_minor > BWC_PACKAGE_VERSION_MINOR ||
        ir_major != BWC_IR_VERSION_MAJOR || ir_minor > BWC_IR_VERSION_MINOR ||
        compression != 1U || (flags & ~1U) != 0U || reserved != 0U) {
        (void)fprintf(stderr, "bwc: unsupported or invalid BWPkg header in '%s'\n", path);
        free(file);
        return false;
    }

    if (unpacked_size_u64 < 8U || unpacked_size_u64 > BWC_MAX_PAYLOAD_SIZE ||
        compressed_size_u64 > BWC_MAX_PACKAGE_SIZE ||
        compressed_size_u64 != (uint64_t)(file_length - BWC_PACKAGE_HEADER_SIZE)) {
        (void)fprintf(stderr, "bwc: invalid BWPkg payload sizes in '%s'\n", path);
        free(file);
        return false;
    }

    const size_t unpacked_size = (size_t)unpacked_size_u64;
    if ((uintmax_t)compressed_size_u64 > (uintmax_t)ULONG_MAX ||
        (uintmax_t)unpacked_size_u64 > (uintmax_t)ULONG_MAX) {
        (void)fprintf(stderr, "bwc: BWPkg size cannot be represented by this zlib build\n");
        free(file);
        return false;
    }

    uint8_t *ir = malloc(unpacked_size);
    if (ir == nullptr) {
        (void)fprintf(stderr, "bwc: out of memory loading BWPkg payload\n");
        free(file);
        return false;
    }
    uLongf actual_size = (uLongf)unpacked_size;
    const int result = uncompress(ir, &actual_size,
                                  file + BWC_PACKAGE_HEADER_SIZE,
                                  (uLong)compressed_size_u64);
    free(file);
    if (result != Z_OK || actual_size != (uLongf)unpacked_size) {
        (void)fprintf(stderr, "bwc: cannot decompress BWPkg payload (zlib code %d)\n", result);
        free(ir);
        return false;
    }
    if (bwc_crc32(ir, unpacked_size) != expected_crc) {
        (void)fprintf(stderr, "bwc: BWPkg CRC32 mismatch; the package may be damaged\n");
        free(ir);
        return false;
    }
    if (memcmp(ir, "BWIR", 4U) != 0 ||
        ir[4] != BWC_IR_VERSION_MAJOR || ir[5] != BWC_IR_VERSION_MINOR ||
        ir[6] != 0U || ir[7] != 0U) {
        (void)fprintf(stderr, "bwc: unsupported or invalid BWIR payload\n");
        free(ir);
        return false;
    }

    package_out->ir = ir;
    package_out->ir_length = unpacked_size;
    package_out->debug_enabled = (flags & 1U) != 0U;
    return true;
}

void bwc_package_free(BwcPackage *const package)
{
    if (package == nullptr) {
        return;
    }
    free(package->ir);
    *package = (BwcPackage){ 0 };
}
