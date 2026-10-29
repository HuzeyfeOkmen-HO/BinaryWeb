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

#ifndef BWC_NATIVE_H
#define BWC_NATIVE_H

#include "bwc/common.h"
#include <sys/types.h>

const char *bwc_select_c_standard(void);
bool bwc_compile_c_file(const char *source_path, const char *output_path,
                        const char *standard_flag);
bool bwc_execute_native(const char *path);
bool bwc_wait_for_process(pid_t process_id, int *status_out);

#endif
