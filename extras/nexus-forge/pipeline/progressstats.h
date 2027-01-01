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

#ifndef PROGRESSSTATS_H
#define PROGRESSSTATS_H

#include <QMetaType>
#include <QString>
#include <QVector>
#include <QtGlobal>

/** @brief Average speed over the last few seconds */
class RateMeter
{
public:
    void reset() { m_samples.clear(); }

    /** @param ms Time since the start @param value Total since the start */
    void add(qint64 ms, double value);

    double perSecond() const;   ///< 0 until there are two samples

private:
    struct Sample { qint64 ms; double value; };
    QVector<Sample> m_samples;
};

/** @brief State of a running conversion, sent by its worker thread */
struct ConversionProgress {
    struct Activity {
        int type = 0;           ///< dsdpipe_activity_type_t
        int sinkType = 0;       ///< dsdpipe_sink_type_t
        quint64 frames = 0;
        quint64 busyUs = 0;
    };

    int track = 0;              ///< Position in the selection, 1-based
    int trackTotal = 0;
    QString trackTitle;
    double trackPercent = 0.0;
    double totalPercent = 0.0;
    quint64 framesDone = 0;     ///< Of all tracks
    quint64 framesTotal = 0;
    quint32 frameRate = 0;      ///< Frames per second of audio
    quint64 bytesRead = 0;
    qint64 elapsedMs = 0;
    QVector<Activity> activities;
};

Q_DECLARE_METATYPE(ConversionProgress)

/** @brief Derives speed, remaining time and bottlenecks from the progress of a conversion */
class ProgressStats
{
public:
    /** @brief What one kind of work takes */
    struct Work {
        QString name;           ///< "DST decoding"
        double share = 0.0;     ///< Part of the time, 0 to 1
        double speed = 0.0;     ///< Times real time, 0 for waiting and if not known yet
    };

    void reset();
    void update(const ConversionProgress &progress);

    const ConversionProgress &progress() const { return m_progress; }
    double speed() const;           ///< Times real time, over the last seconds
    double averageSpeed() const;    ///< Times real time, since the start
    double bytesPerSecond() const;  ///< Read from the source
    double secondsLeft() const;     ///< Negative if not known yet
    QVector<Work> work() const;     ///< Since the start of the conversion

private:
    ConversionProgress m_progress;
    RateMeter m_frames;
    RateMeter m_bytes;
};

#endif // PROGRESSSTATS_H
