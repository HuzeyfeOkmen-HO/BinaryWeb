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

#ifndef BWC_COMMON_H
#define BWC_COMMON_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#define BWC_VERSION "0.2.0"
#define BWC_NAME "Binary Web Compiler"

#define BWC_PACKAGE_HEADER_SIZE 48U
#define BWC_PACKAGE_VERSION_MAJOR 1U
#define BWC_PACKAGE_VERSION_MINOR 0U
#define BWC_IR_VERSION_MAJOR 1U
#define BWC_IR_VERSION_MINOR 0U
#define BWC_MAX_PAYLOAD_SIZE (64U * 1024U * 1024U)
#define BWC_MAX_PACKAGE_SIZE (64U * 1024U * 1024U)
#define BWC_MAX_SOURCE_SIZE (16U * 1024U * 1024U)

#define BWC_IR_OP_INIT   0x01U
#define BWC_IR_OP_PRINT  0x02U
#define BWC_IR_OP_DEBUG  0x03U
#define BWC_IR_OP_FINISH 0x04U

typedef struct {
    uint8_t *data;
    size_t length;
    size_t capacity;
} BwcBuffer;

typedef struct {
    uint8_t *ir;
    size_t ir_length;
    bool debug_enabled;
} BwcPackage;

#endif
