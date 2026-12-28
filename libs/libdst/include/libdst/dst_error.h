/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief Error codes of the DST decoders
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

#ifndef LIBDST_DST_ERROR_H
#define LIBDST_DST_ERROR_H

#include <libdst/dst_export.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Every error is negative */
typedef enum dst_error_e {
    DST_SUCCESS             = 0,
    DST_ERROR_INVALID_ARG   = -1,   /**< Null pointer, or impossible channel count or sample rate */
    DST_ERROR_OUT_OF_MEMORY = -2,   /**< Memory allocation failed */
    DST_ERROR_INVALID_DATA  = -3,   /**< The frame is damaged */
    DST_ERROR_UNSUPPORTED   = -4,   /**< The frame uses a part of the format that is not supported */
    DST_ERROR_THREAD_POOL   = -5    /**< The thread pool was shut down during the call */
} dst_error_t;

/** Describe an error code; never NULL */
DST_API const char *dst_error_string(int error);

#ifdef __cplusplus
}
#endif

#endif /* LIBDST_DST_ERROR_H */
