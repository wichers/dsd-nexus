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

/**
 * @file ripper_daemon.h
 * @brief Runs the original daemon of SACD Ripper, see tests/sacd_ripper
 */

#ifndef TESTS_RIPPER_DAEMON_H
#define TESTS_RIPPER_DAEMON_H

#include <sys/types.h>

typedef struct {
    pid_t process;
    char address[32];
} ripper_daemon_t;

/** Fails the test if the daemon cannot start. The image has sectors of 2048 bytes. */
void start_ripper_daemon(ripper_daemon_t *daemon, const char *image_path);
void stop_ripper_daemon(ripper_daemon_t *daemon);

#endif /* TESTS_RIPPER_DAEMON_H */
