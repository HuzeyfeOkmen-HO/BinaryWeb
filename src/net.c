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

#include "bwc/net.h"

#include "bwc/native.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

bool bwc_is_web_url(const char *value)
{
    return strncmp(value, "https://", 8U) == 0 || strncmp(value, "http://", 7U) == 0;
}

bool bwc_download_package(const char *url, const char *output_path, bool allow_http)
{
    if (strncmp(url, "http://", 7U) == 0 && !allow_http) {
        (void)fprintf(stderr,
            "bwc: plain HTTP is disabled because the package can be modified in transit.\n"
            "bwc: use HTTPS, or pass --allow-http only for trusted LAN testing.\n");
        return false;
    }
    if (!bwc_is_web_url(url)) {
        (void)fprintf(stderr, "bwc: only http:// and https:// package URLs are supported\n");
        return false;
    }

    const char *protocols = allow_http ? "=http,https" : "=https";
    const char *limit = "67108912"; /* 64 MiB payload limit plus the 48-byte BWPkg header. */
    const pid_t child = fork();
    if (child < 0) {
        (void)fprintf(stderr, "bwc: cannot start curl: %s\n", strerror(errno));
        return false;
    }
    if (child == 0) {
        execlp("curl", "curl", "--fail", "--silent", "--show-error", "--location",
               "--connect-timeout", "15", "--max-time", "120", "--max-filesize", limit,
               "--proto", protocols, "--proto-redir", protocols,
               "--output", output_path, "--url", url, (char *)nullptr);
        (void)fprintf(stderr, "bwc: cannot execute curl (install curl): %s\n", strerror(errno));
        _exit(127);
    }

    int status = 0;
    if (!bwc_wait_for_process(child, &status)) {
        (void)fprintf(stderr, "bwc: failed waiting for curl: %s\n", strerror(errno));
        return false;
    }
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        (void)fprintf(stderr, "bwc: download failed; check the URL and server response\n");
        return false;
    }
    return true;
}
