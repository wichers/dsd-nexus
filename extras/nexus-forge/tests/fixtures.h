/*
 * DSD Nexus - Qt6 frontend for DSD audio conversion
 * Copyright (c) 2026 Alexander Wichers
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef FIXTURES_H
#define FIXTURES_H

#include <QString>
#include <QTemporaryDir>

#include "gated_input.h"
#include "pipeline/disccopy.h"
#include "pipeline/dsdpipeparameters.h"

/** @brief Test files and an empty configuration */
namespace Fixtures {

/** @brief Contents of a generated SACD image; an area without tracks is left out */
struct Disc {
    QByteArray title = "Test album";
    QByteArray artist = "Test artist";
    int stereoTracks = 2;
    int multichannelTracks = 0;
    unsigned framesPerTrack = 75;   ///< 75 frames are one second
    unsigned pauseFrames = 0;       ///< Before every track
    unsigned dstFrameSize = 0;      ///< Bytes of unreadable DST frames, 0 for DSD
    bool loud = false;              ///< The largest signal that DSD can hold
};

constexpr int MULTICHANNEL_COUNT = 5;

/** @brief Use settings and program constants of the test, not those of the user */
void useSettings(const QTemporaryDir &dir);

/** @brief Write an image; its tracks are named "Track 1" and so on */
QString writeDisc(const QTemporaryDir &dir, const QString &name, const Disc &disc = Disc());

/** @brief A file with the name of a disc image that is not one */
QString writeGarbage(const QTemporaryDir &dir, const QString &name);

/** @brief Task that converts all stereo tracks of an image into a folder of the directory */
DsdPipeParameters task(const QTemporaryDir &dir, const QString &source, uint32_t formats,
                       const QString &outputFolder = QStringLiteral("out"));

/**
 * @brief A copy of a disc whose drive stops before the end of the stereo audio
 *
 * The copy goes on after open() and fails after fail().
 */
class HeldCopy
{
public:
    HeldCopy(const QTemporaryDir &dir, const QString &name, const Disc &contents = Disc());
    /** @brief Tasks with the copy must be gone */
    ~HeldCopy();
    void open() { gate_open(m_gate); }
    void fail() { gate_fail(m_gate); }
    /** @brief As task(), for the image that the copy makes */
    DsdPipeParameters task(const QTemporaryDir &dir, uint32_t formats) const;

    QString path;
    DiscInfo disc;
    std::shared_ptr<DiscCopy> copy;

private:
    iso_image_t m_image;
    gate_t *m_gate;
};

/** @brief Files below a folder with this extension */
QStringList filesIn(const QString &folder, const QString &extension);

} // namespace Fixtures

#endif // FIXTURES_H
