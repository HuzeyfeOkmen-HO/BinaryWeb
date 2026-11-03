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

#include "bwc/compiler.h"
#include "bwc/buffer.h"

#include "bwc/ir.h"
#include "bwc/native.h"
#include "bwc/net.h"
#include "bwc/package.h"
#include "bwc/parser.h"
#include "bwc/util.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static char *write_generated_c(const uint8_t *const ir, const size_t ir_length, const bool debug_enabled)
{
    char *path = bwc_make_temp_path("/tmp/bwc.c", "bwc-generated-");
    if (path == nullptr) {
        return nullptr;
    }
    FILE *output = fopen(path, "wb");
    if (output == nullptr) {
        (void)fprintf(stderr, "bwc: cannot open temporary C file '%s': %s\n",
                      path, strerror(errno));
        (void)unlink(path);
        free(path);
        return nullptr;
    }
    bool success = bwc_ir_emit_c(output, ir, ir_length, debug_enabled);
    if (success && fflush(output) != 0) {
        success = false;
    }
    if (fclose(output) != 0) {
        success = false;
    }
    if (!success) {
        (void)unlink(path);
        free(path);
        return nullptr;
    }
    return path;
}

static bool compile_ir_to_output(const uint8_t *const ir, const size_t ir_length,
                                 const bool debug_enabled, const char *const output_path,
                                 const char *const standard)
{

    char *generated_path = write_generated_c(ir, ir_length, debug_enabled);
    if (generated_path == nullptr) {
        return false;
    }
    char *temporary_output = bwc_make_temp_path(output_path, ".bwc-output-");
    if (temporary_output == nullptr) {
        (void)unlink(generated_path);
        free(generated_path);
        return false;
    }

    bool success = bwc_compile_c_file(generated_path, temporary_output, standard);
    (void)unlink(generated_path);
    free(generated_path);
    if (success && chmod(temporary_output, 0755) != 0) {
        (void)fprintf(stderr, "bwc: cannot mark output executable: %s\n", strerror(errno));
        success = false;
    }
    if (success && rename(temporary_output, output_path) != 0) {
        (void)fprintf(stderr, "bwc: cannot publish executable '%s': %s\n",
                      output_path, strerror(errno));
        success = false;
    }
    if (!success) {
        (void)unlink(temporary_output);
    }
    free(temporary_output);
    return success;
}

bool bwc_compile_source_file(const char *const input_path, const char *const output_path,
                             const bool package_mode, const bool debug_enabled)
{
    uint8_t *source = nullptr;
    size_t source_length = 0U;
    if (!bwc_read_file(input_path, BWC_MAX_SOURCE_SIZE, &source, &source_length)) {
        return false;
    }

    BwcBuffer ir = { 0 };
    const bool parsed = bwc_parse_source(input_path, source, source_length,
                                         debug_enabled, &ir);
    free(source);
    if (!parsed) {
        return false;
    }

    bool success = false;
    if (package_mode) {
        success = bwc_package_write(output_path, ir.data, ir.length, debug_enabled);
        if (success) {
            (void)printf("bwc: packaged '%s' -> '%s' (BWPkg %u.%u, BWIR %u.%u, zlib DEFLATE%s)\n",
                         input_path, output_path,
                         BWC_PACKAGE_VERSION_MAJOR, BWC_PACKAGE_VERSION_MINOR,
                         BWC_IR_VERSION_MAJOR, BWC_IR_VERSION_MINOR,
                         debug_enabled ? ", debug enabled" : "");
        }
    } else {
        const char *standard = bwc_select_c_standard();
        if (standard == nullptr) {
            (void)fprintf(stderr,
                "bwc: installed GCC must support C2y or C23 and the nullptr keyword\n");
            bwc_buffer_free(&ir);
            return false;
        }
        success = compile_ir_to_output(ir.data, ir.length, debug_enabled, output_path, standard);
        if (success) {
            (void)printf("bwc: compiled '%s' -> '%s' using GCC (%s)%s\n",
                         input_path, output_path, standard,
                         debug_enabled ? ", debug enabled" : "");
        }
    }
    bwc_buffer_free(&ir);
    return success;
}

bool bwc_run_package_file(const char *const package_path)
{
    BwcPackage package = { 0 };
    if (!bwc_package_load(package_path, &package)) {
        return false;
    }
    (void)fprintf(stderr, "bwc: validated BWPkg %u.%u; compiling BWIR to native code...\n",
                  BWC_PACKAGE_VERSION_MAJOR, BWC_PACKAGE_VERSION_MINOR);

    const char *standard = bwc_select_c_standard();
    if (standard == nullptr) {
        (void)fprintf(stderr, "bwc: GCC must support C2y or C23 and nullptr\n");
        bwc_package_free(&package);
        return false;
    }
    char *generated_path = write_generated_c(package.ir, package.ir_length,
                                             package.debug_enabled);
    if (generated_path == nullptr) {
        bwc_package_free(&package);
        return false;
    }
    char *native_path = bwc_make_temp_path("/tmp/bwc-run", ".bwc-run-");
    if (native_path == nullptr) {
        (void)unlink(generated_path);
        free(generated_path);
        bwc_package_free(&package);
        return false;
    }

    bool success = bwc_compile_c_file(generated_path, native_path, standard);
    (void)unlink(generated_path);
    free(generated_path);
    bwc_package_free(&package);

    if (success && chmod(native_path, 0700) != 0) {
        (void)fprintf(stderr, "bwc: cannot set temporary executable permissions: %s\n",
                      strerror(errno));
        success = false;
    }
    if (success) {
        success = bwc_execute_native(native_path);
    }
    if (unlink(native_path) != 0 && success) {
        (void)fprintf(stderr, "bwc: warning: cannot remove temporary executable '%s': %s\n",
                      native_path, strerror(errno));
    }
    free(native_path);
    if (success) {
        (void)fprintf(stderr, "bwc: program finished successfully\n");
    }
    return success;
}

int bwc_run_package_argument(const char *const argument, const bool allow_http)
{
    const bool remote = bwc_is_web_url(argument);
    const char *package_path = argument;
    char downloaded_path[] = "/tmp/bwc-download-XXXXXX";

    if (remote) {
        if (strncmp(argument, "http://", 7U) == 0 && !allow_http) {
            (void)fprintf(stderr,
                "bwc: plain HTTP is disabled because packages can be modified in transit.\n"
                "bwc: use HTTPS, or --allow-http for trusted local-network testing.\n");
            return 1;
        }
        const int fd = mkstemp(downloaded_path);
        if (fd < 0) {
            (void)fprintf(stderr, "bwc: cannot create temporary download: %s\n", strerror(errno));
            return 1;
        }
        if (close(fd) != 0) {
            (void)fprintf(stderr, "bwc: cannot close temporary download file: %s\n", strerror(errno));
            (void)unlink(downloaded_path);
            return 1;
        }
        (void)fprintf(stderr, "bwc: downloading package...\n");
        if (!bwc_download_package(argument, downloaded_path, allow_http)) {
            (void)unlink(downloaded_path);
            return 1;
        }
        if (strncmp(argument, "http://", 7U) == 0) {
            (void)fprintf(stderr, "bwc: warning: HTTP is unencrypted; use only on a trusted LAN\n");
        }
        package_path = downloaded_path;
    }

    const bool success = bwc_run_package_file(package_path);
    if (remote) {
        if (success) {
            if (unlink(downloaded_path) == 0) {
                (void)fprintf(stderr, "bwc: removed downloaded package after successful run\n");
            } else {
                (void)fprintf(stderr, "bwc: warning: program succeeded, but could not remove '%s': %s\n",
                              downloaded_path, strerror(errno));
            }
        } else {
            (void)fprintf(stderr,
                "bwc: failed package kept for inspection at '%s'\n", downloaded_path);
        }
    }
    return success ? 0 : 1;
}
