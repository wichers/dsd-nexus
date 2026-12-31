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


#ifndef SAUTIL_LOG_FILE_H
#define SAUTIL_LOG_FILE_H

#include <stdarg.h>

#include "attributes.h"
#include "export.h"

/**
 * Write every message of sa_log() to a file too, with its date, time and level.
 *
 * The file gets the messages of all levels, whatever sa_log_set_level() and
 * sa_log_set_callback() choose for the console. Every message is one line that
 * is written at once, from any thread. An open log file is closed first.
 *
 * @param path  File to append to; its folder has to exist
 * @return 0 on success, -1 if the file cannot be opened
 */
SACD_API int sa_log_open_file(const char *path);

SACD_API void sa_log_close_file(void);

/**
 * Write a message to the log file only, for what the program shows in a way of
 * its own. Does nothing without a log file.
 *
 * @param level  A @ref lavu_log_constants "Logging Constant"
 */
SACD_API void sa_log_file_only(int level, const char *fmt, ...) sa_printf_format(2, 3);

/** As sa_log_file_only() */
SACD_API void sa_vlog_file_only(int level, const char *fmt, va_list vl);

#endif /* SAUTIL_LOG_FILE_H */
