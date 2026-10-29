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

#ifndef BWC_BUFFER_H
#define BWC_BUFFER_H

#include "bwc/common.h"

bool bwc_buffer_reserve(BwcBuffer *buffer, size_t needed);
bool bwc_buffer_append(BwcBuffer *buffer, const void *data, size_t length);
bool bwc_buffer_append_u8(BwcBuffer *buffer, uint8_t value);
bool bwc_buffer_append_u32le(BwcBuffer *buffer, uint32_t value);
void bwc_buffer_free(BwcBuffer *buffer);

#endif
