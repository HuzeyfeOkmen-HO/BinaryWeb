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

#include "bwc/cli.h"

#include "bwc/common.h"
#include "bwc/compiler.h"
#include "bwc/util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void print_usage(FILE *stream)
{
    (void)fprintf(stream,
        "Usage: bwc [--debug] [--package] [-o OUTPUT] SOURCE.bw\n"
        "       bwc run [--allow-http] PACKAGE.bwpkg-or-URL\n"
        "       bwc --help\n"
        "       bwc --version\n\n"
        "Compile .bw source to native code or a .bwpkg; validate, AOT-compile,\n"
        "and run a local or remote package.\n\n"
        "Options:\n"
        "  -o OUTPUT     Set the output path.\n"
        "  --package     Emit a BWPkg package instead of a native executable.\n"
        "  --debug       Include Console.Debug instructions and output.\n"
        "  --allow-http  Allow unencrypted HTTP for trusted-LAN testing only.\n"
        "  -h, --help    Show this help.\n"
        "  --version     Show compiler version.\n");
}

int bwc_cli_main(int argc, char **argv)
{
    const char *input_path = nullptr;
    const char *output_argument = nullptr;
    bool debug_enabled = false;
    bool package_mode = false;
    bool run_mode = false;
    bool allow_http = false;

    for (int index = 1; index < argc; ++index) {
        const char *argument = argv[index];
        if (strcmp(argument, "--help") == 0 || strcmp(argument, "-h") == 0) {
            print_usage(stdout);
            return EXIT_SUCCESS;
        }
        if (strcmp(argument, "--version") == 0) {
            (void)printf("bwc %s (%s)\n", BWC_VERSION, BWC_NAME);
            return EXIT_SUCCESS;
        }
        if (strcmp(argument, "--debug") == 0) {
            debug_enabled = true;
            continue;
        }
        if (strcmp(argument, "run") == 0) {
            if (run_mode) {
                (void)fprintf(stderr, "bwc: 'run' may only be specified once\n");
                return EXIT_FAILURE;
            }
            run_mode = true;
            continue;
        }
        if (strcmp(argument, "--allow-http") == 0) {
            allow_http = true;
            continue;
        }
        if (strcmp(argument, "--package") == 0 ||
            strcmp(argument, "--emit-package") == 0) {
            package_mode = true;
            continue;
        }
        if (strcmp(argument, "-o") == 0) {
            if (index + 1 >= argc || argv[index + 1][0] == '\0' ||
                argv[index + 1][0] == '-') {
                (void)fprintf(stderr, "bwc: -o requires a valid output path\n");
                return EXIT_FAILURE;
            }
            if (output_argument != nullptr) {
                (void)fprintf(stderr, "bwc: -o may only be specified once\n");
                return EXIT_FAILURE;
            }
            output_argument = argv[++index];
            continue;
        }
        if (argument[0] == '-') {
            (void)fprintf(stderr, "bwc: unknown option '%s'\n", argument);
            return EXIT_FAILURE;
        }
        if (input_path != nullptr) {
            (void)fprintf(stderr, "bwc: only one input/package is supported\n");
            return EXIT_FAILURE;
        }
        input_path = argument;
    }

    if (input_path == nullptr) {
        print_usage(stderr);
        return EXIT_FAILURE;
    }
    if (run_mode) {
        if (package_mode || debug_enabled || output_argument != nullptr) {
            (void)fprintf(stderr,
                "bwc: run mode cannot be combined with --package, --debug, or -o\n");
            return EXIT_FAILURE;
        }
        return bwc_run_package_argument(input_path, allow_http);
    }
    if (allow_http) {
        (void)fprintf(stderr, "bwc: --allow-http is only valid with 'bwc run'\n");
        return EXIT_FAILURE;
    }
    if (!bwc_has_suffix(input_path, ".bw")) {
        (void)fprintf(stderr, "bwc: source files must use the .bw extension\n");
        return EXIT_FAILURE;
    }

    char *default_output = nullptr;
    const char *output_path = output_argument;
    if (output_path == nullptr) {
        default_output = package_mode ? bwc_default_package_path(input_path)
                                      : bwc_default_native_path(input_path);
        if (default_output == nullptr) {
            (void)fprintf(stderr, "bwc: cannot derive a default output path\n");
            return EXIT_FAILURE;
        }
        output_path = default_output;
    }
    if (strcmp(input_path, output_path) == 0) {
        (void)fprintf(stderr, "bwc: input and output paths must be different\n");
        free(default_output);
        return EXIT_FAILURE;
    }

    const bool success = bwc_compile_source_file(input_path, output_path,
                                                 package_mode, debug_enabled);
    free(default_output);
    return success ? EXIT_SUCCESS : EXIT_FAILURE;
}
