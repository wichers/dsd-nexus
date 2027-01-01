/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief Texts of a track for formats that store them as names and values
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

#ifndef LIBDSDPIPE_TRACK_TEXTS_H
#define LIBDSDPIPE_TRACK_TEXTS_H

#include "dsdpipe_internal.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @param name  Name as in a Vorbis comment, such as "ALBUMARTIST". Those of the user-defined
 *              texts can have any characters, and be the name of an earlier text.
 * @param value UTF-8, not empty
 */
typedef void (*dsdpipe_track_text_fn)(void *ctx, const char *name, const char *value);

/**
 * @brief Call a function for each text: first the known ones, then the user-defined ones (TXXX)
 *        of the source
 */
void dsdpipe_enumerate_track_texts(const dsdpipe_metadata_t *metadata, uint8_t track_number,
                                   void *ctx, dsdpipe_track_text_fn add);

#ifdef __cplusplus
}
#endif

#endif /* LIBDSDPIPE_TRACK_TEXTS_H */
