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

#ifndef BWC_PACKAGE_H
#define BWC_PACKAGE_H

#include "bwc/common.h"

bool bwc_package_write(const char *path, const uint8_t *ir, size_t ir_length,
                       bool debug_enabled);
bool bwc_package_load(const char *path, BwcPackage *package_out);
void bwc_package_free(BwcPackage *package);

#endif
