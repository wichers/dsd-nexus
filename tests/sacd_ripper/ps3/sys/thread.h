/**
 * SACD Ripper daemon for the tests of DSD-Nexus
 * Copyright (c) 2026 Alexander Wichers
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, see <https://www.gnu.org/licenses/>.
 */

#ifndef PS3_SYS_THREAD_H
#define PS3_SYS_THREAD_H

#include <pthread.h>
#include <sched.h>
#include <stdint.h>

typedef pthread_t sys_ppu_thread_t;

int sysThreadCreate(sys_ppu_thread_t *id, void (*entry)(void *), void *arg, int priority,
                    uint64_t stack_size, uint64_t flags, const char *name);
#define sysThreadYield() sched_yield()
#define sysThreadExit(code) pthread_exit(NULL)

#endif
