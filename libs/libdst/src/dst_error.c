/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief Descriptions of the DST error codes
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

#include <libdst/dst_error.h>

const char *dst_error_string(int error)
{
    switch (error) {
    case DST_SUCCESS:             return "Success";
    case DST_ERROR_INVALID_ARG:   return "Invalid argument";
    case DST_ERROR_OUT_OF_MEMORY: return "Out of memory";
    case DST_ERROR_INVALID_DATA:  return "Damaged DST frame";
    case DST_ERROR_UNSUPPORTED:   return "DST frame that is not supported";
    case DST_ERROR_THREAD_POOL:   return "The thread pool was shut down";
    default:                      return "Unknown error";
    }
}
