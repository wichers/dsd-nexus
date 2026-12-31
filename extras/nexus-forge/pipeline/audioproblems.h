/*
 * DSD Nexus - Qt6 frontend for DSD audio conversion
 * Copyright (c) 2026 Alexander Wichers
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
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
