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

#ifndef AUDIOPROBLEMS_H
#define AUDIOPROBLEMS_H

#include <QList>
#include <QMetaType>

/** @brief Tracks that a conversion wrote with other audio than that of the source */
struct AudioProblems {
    QList<int> damaged;     ///< Numbers of the tracks with silent spots
    QList<int> loud;        ///< Numbers of the tracks whose loudest samples were cut off
    double excessDb = 0.0;  ///< How much lower the volume must be to cut off nothing
};

Q_DECLARE_METATYPE(AudioProblems)

#endif // AUDIOPROBLEMS_H
