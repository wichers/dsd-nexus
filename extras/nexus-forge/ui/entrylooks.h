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

#ifndef UI_ENTRYLOOKS_H
#define UI_ENTRYLOOKS_H

#include "sidebar.h"

class ConversionQueue;
class DiscCopier;
class Session;
struct Album;

/** @brief What the entries of the sidebar show */
namespace EntryLooks {

/** @brief An album with the most important thing that happens to it */
EntryLook ofAlbum(const Album &album, const Session &session);
EntryLook ofQueue(const ConversionQueue &queue);
EntryLook ofCopy(const DiscCopier &copier);

} // namespace EntryLooks

#endif // UI_ENTRYLOOKS_H
