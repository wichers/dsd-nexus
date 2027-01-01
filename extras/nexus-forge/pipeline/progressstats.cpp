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

#include "progressstats.h"

#include <libdsdpipe/dsdpipe.h>

#include <QCoreApplication>

namespace {

/** Long enough to even out the batches in which DST is decoded */
constexpr qint64 RATE_WINDOW_MS = 5000;

struct Text {
    Q_DECLARE_TR_FUNCTIONS(ProgressStats)
};

QString sinkName(int sinkType)
{
    switch (sinkType) {
    case DSDPIPE_SINK_DSF:          return Text::tr("Writing DSF");
    case DSDPIPE_SINK_DSDIFF:       return Text::tr("Writing DSDIFF");
    case DSDPIPE_SINK_DSDIFF_EDIT:  return Text::tr("Writing edit master");
    case DSDPIPE_SINK_WAV:          return Text::tr("Writing WAV");
    case DSDPIPE_SINK_FLAC:         return Text::tr("FLAC encoding");
    case DSDPIPE_SINK_WAVPACK:      return Text::tr("WavPack encoding");
    default:                        return Text::tr("Writing");
    }
}

QString activityName(const ConversionProgress::Activity &activity)
{
    switch (activity.type) {
    case DSDPIPE_ACTIVITY_SOURCE:       return Text::tr("Waiting for the source");
    case DSDPIPE_ACTIVITY_DST_DECODE:   return Text::tr("DST decoding");
    case DSDPIPE_ACTIVITY_PCM_CONVERT:  return Text::tr("DSD to PCM");
    default:                            return sinkName(activity.sinkType);
    }
}

} // namespace

void RateMeter::add(qint64 ms, double value)
{
    m_samples.append({ms, value});
    /* Keep one sample from before the window, so that it stays covered */
    while (m_samples.size() > 2 && m_samples.at(1).ms <= ms - RATE_WINDOW_MS)
        m_samples.removeFirst();
}

double RateMeter::perSecond() const
{
    if (m_samples.size() < 2)
        return 0.0;
    const Sample &first = m_samples.first();
    const Sample &last = m_samples.last();
    return last.ms > first.ms ? (last.value - first.value) * 1000.0 / (last.ms - first.ms) : 0.0;
}

void ProgressStats::reset()
{
    m_progress = ConversionProgress();
    m_frames.reset();
    m_bytes.reset();
}

void ProgressStats::update(const ConversionProgress &progress)
{
    m_progress = progress;
    m_frames.add(progress.elapsedMs, static_cast<double>(progress.framesDone));
    m_bytes.add(progress.elapsedMs, static_cast<double>(progress.bytesRead));
}

double ProgressStats::speed() const
{
    return m_progress.frameRate > 0 ? m_frames.perSecond() / m_progress.frameRate : 0.0;
}

double ProgressStats::averageSpeed() const
{
    if (m_progress.frameRate == 0 || m_progress.elapsedMs <= 0)
        return 0.0;
    return static_cast<double>(m_progress.framesDone) / m_progress.frameRate
           * 1000.0 / m_progress.elapsedMs;
}

double ProgressStats::bytesPerSecond() const
{
    return m_bytes.perSecond();
}

double ProgressStats::secondsLeft() const
{
    const double rate = m_frames.perSecond();
    if (rate <= 0.0)
        return -1.0;
    return static_cast<double>(m_progress.framesTotal - m_progress.framesDone) / rate;
}

QVector<ProgressStats::Work> ProgressStats::work() const
{
    quint64 total = 0;
    for (const ConversionProgress::Activity &activity : m_progress.activities)
        total += activity.busyUs;

    QVector<Work> list;
    for (const ConversionProgress::Activity &activity : m_progress.activities) {
        Work work;
        work.name = activityName(activity);
        if (total > 0)
            work.share = static_cast<double>(activity.busyUs) / total;
        if (activity.type != DSDPIPE_ACTIVITY_SOURCE && activity.busyUs > 0
            && m_progress.frameRate > 0) {
            work.speed = static_cast<double>(activity.frames) / m_progress.frameRate
                         * 1.0e6 / activity.busyUs;
        }
        list.append(work);
    }
    return list;
}
