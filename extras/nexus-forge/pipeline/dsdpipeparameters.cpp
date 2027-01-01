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

#include "dsdpipeparameters.h"

#include <libdsdpipe/dsdpipe.h>

DsdPipeParameters::DsdPipeParameters()
    : sourceType(0)          // auto-detect
    , outputFormats(DSD_FORMAT_NONE)
    , channelType(0)         // DSDPIPE_CHANNEL_STEREO
    , trackSpec(QStringLiteral("all"))
    , keepPauses(false)
    , dsfNoPadding(false)
    , pcmBitDepth(24)
    , pcmSampleRate(0)       // auto
    , pcmQuality(1)          // DSDPIPE_PCM_QUALITY_NORMAL
    , pcmVolume(DSDPIPE_PCM_DEFAULT_VOLUME)
    , pcmLfeVolume(0.0)
    , flacCompression(5)
    , replayGain(false)
    , wavpackAudio(DSDPIPE_WAVPACK_DSD)
    , writeDst(false)
    , writeId3(true)
    , id3Version(DSDPIPE_DEFAULT_ID3_VERSION)
    , albumMask(QStringLiteral(DSDPIPE_DEFAULT_ALBUM_MASK))
    , trackMask(QStringLiteral(DSDPIPE_DEFAULT_TRACK_MASK))
    , editMasterMask(QStringLiteral(DSDPIPE_DEFAULT_EDIT_MASTER_MASK))
    , discLog(false)
{
}

void DsdPipeParameters::copyConfigurationFrom(const DsdPipeParameters &other)
{
    outputFormats = other.outputFormats;
    keepPauses = other.keepPauses;
    dsfNoPadding = other.dsfNoPadding;
    pcmBitDepth = other.pcmBitDepth;
    pcmSampleRate = other.pcmSampleRate;
    pcmQuality = other.pcmQuality;
    pcmVolume = other.pcmVolume;
    pcmLfeVolume = other.pcmLfeVolume;
    pcmFilter = other.pcmFilter;
    flacCompression = other.flacCompression;
    replayGain = other.replayGain;
    wavpackAudio = other.wavpackAudio;
    writeDst = other.writeDst;
    writeId3 = other.writeId3;
    id3Version = other.id3Version;
    albumMask = other.albumMask;
    trackMask = other.trackMask;
    editMasterMask = other.editMasterMask;
    discLog = other.discLog;
    outputDir = other.outputDir;
}

bool DsdPipeParameters::isTrackSelected(int number) const
{
    return trackSpec == QLatin1String("all")
           || trackSpec.split(QLatin1Char(',')).contains(QString::number(number));
}

bool DsdPipeParameters::hasPcm() const
{
    return (outputFormats & (DSD_FORMAT_WAV | DSD_FORMAT_FLAC))
           || ((outputFormats & DSD_FORMAT_WAVPACK) && wavpackAudio == DSDPIPE_WAVPACK_FLOAT);
}

bool DsdPipeParameters::cutsOffLoudAudio() const
{
    return (outputFormats & DSD_FORMAT_FLAC)
           || ((outputFormats & DSD_FORMAT_WAV) && pcmBitDepth != 32);
}

int DsdPipeParameters::selectedTrackCount() const
{
    int count = 0;
    if (const AreaInfo *converted = area()) {
        for (const TrackInfo &track : converted->tracks)
            count += isTrackSelected(track.number);
    }
    return count;
}

double DsdPipeParameters::selectedSeconds() const
{
    double seconds = 0.0;
    if (const AreaInfo *converted = area()) {
        for (const TrackInfo &track : converted->tracks) {
            if (isTrackSelected(track.number))
                seconds += track.seconds;
        }
    }
    return seconds;
}

DsdPipeParameters::OutputSize DsdPipeParameters::outputSize() const
{
    OutputSize size;
    const AreaInfo *converted = area();
    if (!converted)
        return size;

    const double samples = selectedSeconds() * converted->channels;
    const double dsd = samples * converted->sampleRate / 8.0;
    /* The rate that libdsdpipe chooses without one */
    const double pcmRate = pcmSampleRate > 0 ? pcmSampleRate : converted->sampleRate / 32.0;
    const double dst = converted->compression > 0.0 ? dsd / converted->compression : dsd;
    double bytes = 0.0;

    if (outputFormats & DSD_FORMAT_DSF)
        bytes += dsd;
    for (const uint32_t format : {DSD_FORMAT_DSDIFF, DSD_FORMAT_EDIT_MASTER}) {
        if (outputFormats & format)
            bytes += (writeDst && converted->dst) ? dst : dsd;
    }
    if (outputFormats & DSD_FORMAT_WAV)
        bytes += samples * pcmRate * pcmBitDepth / 8.0;
    if (outputFormats & DSD_FORMAT_FLAC) {
        bytes += samples * pcmRate * flacBitDepth() / 8.0;
        size.upperBound = true;
    }
    if (outputFormats & DSD_FORMAT_WAVPACK) {
        bytes += wavpackAudio == DSDPIPE_WAVPACK_FLOAT ? samples * pcmRate * sizeof(float) : dsd;
        size.upperBound = true;
    }
    size.bytes = static_cast<quint64>(bytes);
    return size;
}

QString DsdPipeParameters::formatSummary() const
{
    QStringList parts;

    if (outputFormats & DSD_FORMAT_DSF)
        parts << QStringLiteral("DSF");
    if (outputFormats & DSD_FORMAT_DSDIFF)
        parts << QStringLiteral("DSDIFF");
    if (outputFormats & DSD_FORMAT_EDIT_MASTER)
        parts << QStringLiteral("Edit Master");
    if (outputFormats & DSD_FORMAT_WAV)
        parts << QStringLiteral("WAV %1-bit").arg(pcmBitDepth);
    if (outputFormats & DSD_FORMAT_FLAC)
        parts << QStringLiteral("FLAC %1-bit").arg(flacBitDepth());
    if (outputFormats & DSD_FORMAT_WAVPACK)
        parts << (wavpackAudio == DSDPIPE_WAVPACK_FLOAT ? QStringLiteral("WavPack 32-bit float")
                                                        : QStringLiteral("WavPack DSD"));
    if (outputFormats & DSD_FORMAT_XML)
        parts << QStringLiteral("XML");
    if (outputFormats & DSD_FORMAT_CUE)
        parts << QStringLiteral("CUE");

    return parts.isEmpty() ? QStringLiteral("(none)") : parts.join(QStringLiteral(" + "));
}
