/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * DSD-Nexus is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * DSD-Nexus is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with DSD-Nexus; if not, see <https://www.gnu.org/licenses/>.
 */

#include "ripper_daemon.h"

#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <setjmp.h>
#include <cmocka.h>

#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

void start_ripper_daemon(ripper_daemon_t *daemon, const char *image_path)
{
    int output[2];
    FILE *lines;

    assert_int_equal(pipe(output), 0);
    daemon->process = fork();
    assert_true(daemon->process >= 0);
    if (daemon->process == 0) {
        dup2(output[1], STDOUT_FILENO);
        close(output[0]);
        close(output[1]);
#ifdef RIPPER_DAEMON_EMULATOR
        execlp(RIPPER_DAEMON_EMULATOR, RIPPER_DAEMON_EMULATOR, RIPPER_DAEMON_PATH, image_path,
               (char *)NULL);
#else
        execl(RIPPER_DAEMON_PATH, RIPPER_DAEMON_PATH, image_path, (char *)NULL);
#endif
        _exit(127);
    }
    close(output[1]);
    lines = fdopen(output[0], "r");
    assert_non_null(lines);
    assert_non_null(fgets(daemon->address, sizeof(daemon->address), lines));
    daemon->address[strcspn(daemon->address, "\n")] = '\0';
    fclose(lines);
}

void stop_ripper_daemon(ripper_daemon_t *daemon)
{
    kill(daemon->process, SIGKILL);
    waitpid(daemon->process, NULL, 0);
}
