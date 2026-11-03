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

#include "bwc/native.h"

#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

bool bwc_wait_for_process(const pid_t process_id, int *const status_out)
{
    for (;;) {
        const pid_t result = waitpid(process_id, status_out, 0);
        if (result == process_id) {
            return true;
        }
        if (result < 0 && errno == EINTR) {
            continue;
        }
        return false;
    }
}

static bool write_fd_all(const int fd, const char *const data, const size_t length)
{
    size_t offset = 0U;
    while (offset < length) {
        const ssize_t count = write(fd, data + offset, length - offset);
        if (count < 0) {
            if (errno == EINTR) {
                continue;
            }
            return false;
        }
        if (count == 0) {
            return false;
        }
        offset += (size_t)count;
    }
    return true;
}

static bool compiler_accepts(const char *const standard_flag)
{
    static const char probe[] =
        "int main(void) { void *pointer = nullptr; return pointer != nullptr; }\n";
    char path[] = "/tmp/bwc-standard-XXXXXX";
    const int fd = mkstemp(path);
    if (fd < 0) {
        (void)fprintf(stderr, "bwc: cannot create C standard probe: %s\n", strerror(errno));
        return false;
    }
    const bool wrote = write_fd_all(fd, probe, sizeof probe - 1U);
    const int saved_errno = errno;
    (void)close(fd);
    if (!wrote) {
        (void)unlink(path);
        (void)fprintf(stderr, "bwc: cannot write C standard probe: %s\n", strerror(saved_errno));
        return false;
    }

    const pid_t child = fork();
    if (child < 0) {
        (void)fprintf(stderr, "bwc: cannot start GCC standard probe: %s\n", strerror(errno));
        (void)unlink(path);
        return false;
    }
    if (child == 0) {
        const int null_fd = open("/dev/null", O_WRONLY);
        if (null_fd >= 0) {
            (void)dup2(null_fd, STDERR_FILENO);
            (void)close(null_fd);
        }
        execlp("gcc", "gcc", standard_flag, "-fsyntax-only", "-x", "c", path,
               (char *)nullptr);
        _exit(127);
    }

    int status = 0;
    const bool waited = bwc_wait_for_process(child, &status);
    (void)unlink(path);
    return waited && WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

const char *bwc_select_c_standard(void)
{
    static const char *const candidates[] = { "-std=c2y", "-std=c23", "-std=c2x" };
    for (size_t index = 0U; index < sizeof candidates / sizeof candidates[0]; ++index) {
        if (compiler_accepts(candidates[index])) {
            return candidates[index];
        }
    }
    return nullptr;
}

bool bwc_compile_c_file(const char *const source_path, const char *const output_path,
                        const char *const standard_flag)
{
    const pid_t child = fork();
    if (child < 0) {
        (void)fprintf(stderr, "bwc: cannot start GCC: %s\n", strerror(errno));
        return false;
    }
    if (child == 0) {
        execlp("gcc", "gcc", standard_flag, "-O2", "-Wall", "-Wextra",
               "-Wpedantic", "-fstack-protector-strong", "-x", "c", source_path,
               "-o", output_path, (char *)nullptr);
        (void)fprintf(stderr, "bwc: cannot execute gcc (install GCC): %s\n", strerror(errno));
        _exit(127);
    }

    int status = 0;
    if (!bwc_wait_for_process(child, &status)) {
        (void)fprintf(stderr, "bwc: failed waiting for GCC: %s\n", strerror(errno));
        return false;
    }
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        (void)fprintf(stderr, "bwc: GCC failed to compile the generated C source\n");
        return false;
    }
    return true;
}

bool bwc_execute_native(const char *const path)
{
    const pid_t child = fork();
    if (child < 0) {
        (void)fprintf(stderr, "bwc: cannot start native program: %s\n", strerror(errno));
        return false;
    }
    if (child == 0) {
        execl(path, path, (char *)nullptr);
        (void)fprintf(stderr, "bwc: cannot execute generated program: %s\n", strerror(errno));
        _exit(127);
    }

    int status = 0;
    if (!bwc_wait_for_process(child, &status)) {
        (void)fprintf(stderr, "bwc: failed waiting for native program: %s\n", strerror(errno));
        return false;
    }
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        if (WIFSIGNALED(status)) {
            (void)fprintf(stderr, "bwc: program terminated by signal %d\n", WTERMSIG(status));
        } else {
            (void)fprintf(stderr, "bwc: program exited with status %d\n",
                          WIFEXITED(status) ? WEXITSTATUS(status) : -1);
        }
        return false;
    }
    return true;
}
