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

#ifndef PIPELINE_OUTPUTSETTINGS_H
#define PIPELINE_OUTPUTSETTINGS_H

#include "dsdpipeparameters.h"

/** @brief How albums are converted, as the user left it. Kept for the next start of the program. */
namespace OutputSettings {

/** @brief The output part of these parameters; the source is empty */
DsdPipeParameters load();
void save(const DsdPipeParameters &param);

/** @brief Replace the formats of names that older versions saved by masks. Once, when the program starts. */
void migrate();

/** @brief In place of a channel type: convert the stereo and the multichannel area */
constexpr int BOTH_AREAS = -1;

/** @brief Channel type that a disc with both areas starts with, or BOTH_AREAS */
int preferredArea();
void setPreferredArea(int channelType);

} // namespace OutputSettings

#endif // PIPELINE_OUTPUTSETTINGS_H
