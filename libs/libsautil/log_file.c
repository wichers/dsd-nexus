/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief A file that receives the log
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


#include "log_file.h"

#include <stdatomic.h>
#include <stdbool.h>
#include <stdio.h>
#include <time.h>

#include "bprint.h"
#include "compat.h"
#include "log.h"
#include "sa_threads.h"
#include "time.h"
#include "time_internal.h"

#define MAX_LINE 65536

static mtx_t s_mutex;
static once_flag s_mutex_once = ONCE_FLAG_INIT;
static FILE *s_file;            /* Guarded by the mutex */
static atomic_bool s_is_open;   /* Spares a message the lock if there is no file */

static void init_mutex(void)
{
    mtx_init(&s_mutex, mtx_plain);
}

/* Use with the mutex held */
static void replace_file(FILE *file)
{
    if (s_file) {
        fclose(s_file);
    }
    s_file = file;
    atomic_store(&s_is_open, file != NULL);
}

int sa_log_open_file(const char *path)
{
    FILE *file = sa_fopen(path, "a");

    if (!file) {
        return -1;
    }
    call_once(&s_mutex_once, init_mutex);
    mtx_lock(&s_mutex);
    replace_file(file);
    mtx_unlock(&s_mutex);
    return 0;
}

void sa_log_close_file(void)
{
    call_once(&s_mutex_once, init_mutex);
    mtx_lock(&s_mutex);
    replace_file(NULL);
    mtx_unlock(&s_mutex);
}

static const char *level_name(int level)
{
    if (level <= SA_LOG_ERROR) {
        return "error";
    }
    if (level <= SA_LOG_WARNING) {
        return "warning";
    }
    if (level <= SA_LOG_INFO) {
        return "info";
    }
    return level <= SA_LOG_VERBOSE ? "verbose" : "debug";
}

static void format_time(AVBPrint *line)
{
    const int64_t now_ms = sa_gettime() / 1000;
    const time_t seconds = (time_t)(now_ms / 1000);
    struct tm local;

    if (localtime_r(&seconds, &local)) {
        sa_bprint_strftime(line, "%Y-%m-%d %H:%M:%S", &local);
        sa_bprintf(line, ".%03d ", (int)(now_ms % 1000));
    }
}

/* One message is one line, also if a text from a disc has a line break */
static void make_single_line(AVBPrint *line)
{
    const unsigned length = line->len < line->size ? line->len : line->size - 1;

    for (unsigned i = 0; i < length; i++) {
        if ((unsigned char)line->str[i] < 0x20) {
            line->str[i] = ' ';
        }
    }
    for (unsigned i = length; i > 0 && line->str[i - 1] == ' '; i--) {
        line->str[i - 1] = '\0';
    }
}

void sa_vlog_file_only(int level, const char *fmt, va_list vl)
{
    AVBPrint line;

    /* Above the level is a color, see SA_LOG_C() */
    if (!atomic_load(&s_is_open) || level < 0) {
        return;
    }
    level &= 0xff;

    sa_bprint_init(&line, 0, MAX_LINE);
    format_time(&line);
    sa_bprintf(&line, "[%s] ", level_name(level));
    sa_vbprintf(&line, fmt, vl);
    make_single_line(&line);

    mtx_lock(&s_mutex);
    if (s_file) {
        fprintf(s_file, "%s\n", line.str);
        fflush(s_file);
    }
    mtx_unlock(&s_mutex);
    sa_bprint_finalize(&line, NULL);
}

void sa_log_file_only(int level, const char *fmt, ...)
{
    va_list vl;

    va_start(vl, fmt);
    sa_vlog_file_only(level, fmt, vl);
    va_end(vl);
}
