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

#include "bwc/buffer.h"

#include <stddef.h>
#include <stdlib.h>
#include <string.h>

static_assert(sizeof(uint8_t) == 1U, "uint8_t must be 1 byte");
static_assert(sizeof(uint32_t) == 4U, "uint32_t must be 4 bytes");

bool bwc_buffer_reserve(BwcBuffer *const buffer, const size_t needed)
{
    if (needed <= buffer->capacity) {
        return true;
    }

    size_t capacity = buffer->capacity == 0U ? 64U : buffer->capacity;
    while (capacity < needed) {
        if (capacity > SIZE_MAX / 2U) {
            capacity = needed;
            break;
        }
        capacity *= 2U;
    }

    uint8_t *const data = realloc(buffer->data, capacity);
    if (data == nullptr) {
        return false;
    }
    buffer->data = data;
    buffer->capacity = capacity;
    return true;
}

bool bwc_buffer_append(BwcBuffer *const buffer, const void *const data, const size_t length)
{
    if (length > SIZE_MAX - buffer->length) {
        return false;
    }
    const size_t needed = buffer->length + length;
    if (!bwc_buffer_reserve(buffer, needed)) {
        return false;
    }
    if (length != 0U) {
        (void)memcpy(buffer->data + buffer->length, data, length);
    }
    buffer->length = needed;
    return true;
}

bool bwc_buffer_append_u8(BwcBuffer *const buffer, const uint8_t value)
{
    return bwc_buffer_append(buffer, &value, sizeof value);
}

bool bwc_buffer_append_u32le(BwcBuffer *const buffer, const uint32_t value)
{
    const uint8_t bytes[4] = {
        (uint8_t)(value & 0xffU),
        (uint8_t)((value >> 8U) & 0xffU),
        (uint8_t)((value >> 16U) & 0xffU),
        (uint8_t)((value >> 24U) & 0xffU)
    };
    return bwc_buffer_append(buffer, bytes, sizeof bytes);
}

void bwc_buffer_free(BwcBuffer *const buffer)
{
    if (buffer == nullptr) {
        return;
    }
    free(buffer->data);
    buffer->data = nullptr;
    buffer->length = 0U;
    buffer->capacity = 0U;
}
