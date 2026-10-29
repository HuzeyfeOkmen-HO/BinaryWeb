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

#ifndef BWC_UTIL_H
#define BWC_UTIL_H

#include "bwc/common.h"

bool bwc_read_file(const char *path, size_t maximum_size,
                   uint8_t **data_out, size_t *length_out);
bool bwc_write_all(FILE *stream, const void *data, size_t length);
bool bwc_write_atomic(const char *path, const void *data, size_t length,
                      unsigned int mode);
char *bwc_make_temp_path(const char *near_path, const char *prefix);
char *bwc_default_native_path(const char *source_path);
char *bwc_default_package_path(const char *source_path);
bool bwc_has_suffix(const char *path, const char *suffix);
uint16_t bwc_get_u16le(const uint8_t *bytes);
uint32_t bwc_get_u32le(const uint8_t *bytes);
uint64_t bwc_get_u64le(const uint8_t *bytes);
void bwc_put_u16le(uint8_t *bytes, uint16_t value);
void bwc_put_u32le(uint8_t *bytes, uint32_t value);
void bwc_put_u64le(uint8_t *bytes, uint64_t value);
uint32_t bwc_crc32(const uint8_t *bytes, size_t length);

#endif
