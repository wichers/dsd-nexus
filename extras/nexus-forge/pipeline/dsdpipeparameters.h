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

#ifndef DSDPIPEPARAMETERS_H
#define DSDPIPEPARAMETERS_H

#include <QString>
#include <QMetaType>
#include <QStringList>
#include <cstdint>
#include <memory>

#include "discinfo.h"

class AlbumFolder;
class DiscCopy;

/**
 * @brief Output format bitmask flags
 */
enum DsdOutputFormat : uint32_t {
    DSD_FORMAT_NONE       = 0,
    DSD_FORMAT_DSF        = (1 << 0),
    DSD_FORMAT_DSDIFF     = (1 << 1),
    DSD_FORMAT_EDIT_MASTER = (1 << 2),
    DSD_FORMAT_WAV        = (1 << 3),
    DSD_FORMAT_FLAC       = (1 << 4),
    DSD_FORMAT_XML        = (1 << 5),
    DSD_FORMAT_CUE        = (1 << 6),
    DSD_FORMAT_WAVPACK    = (1 << 7),
};

/**
 * @brief Parameters for a single DSD conversion task
 *
 * Each task in the queue has one DsdPipeParameters object describing
 * the complete conversion configuration.
 */
struct DsdPipeParameters {
    // Source
    QString source;             ///< Input file path (ISO, DSF, DFF)
    int sourceType;             ///< DSDPIPE_SOURCE_SACD/DSDIFF/DSF (0 = auto-detect)
    std::shared_ptr<DiscCopy> copy; ///< Makes the source, if the task was added before that ended

    // Output
    QString outputDir;          ///< Base output directory
    std::shared_ptr<AlbumFolder> albumFolder; ///< Shared with the other tasks of the album, if any
    uint32_t outputFormats;     ///< Bitmask of DsdOutputFormat flags

    // SACD-specific
    int channelType;            ///< DSDPIPE_CHANNEL_STEREO (0) or MULTICHANNEL (1)

    // Track selection
    QString trackSpec;          ///< "all", "1-5", "1,3,5"

    bool keepPauses;            ///< Keep the pause between two tracks, at the end of the first

    bool dsfNoPadding;          ///< Move the end of a track that does not fill a block to the next

    // PCM options (WAV, FLAC and WavPack with PCM)
    int pcmBitDepth;            ///< 16, 24, or 32
    int pcmSampleRate;          ///< 0 = auto
    int pcmQuality;             ///< DSDPIPE_PCM_QUALITY_FAST/NORMAL/HIGH
    double pcmVolume;           ///< Change of the volume in dB
    double pcmLfeVolume;        ///< Extra change of the subwoofer channel in dB
    QString pcmFilter;          ///< File with a low-pass filter, empty for the built-in ones
    int flacCompression;        ///< 0-8
    bool replayGain;            ///< Write ReplayGain values into FLAC files

    int wavpackAudio;           ///< dsdpipe_wavpack_audio_t

    // DSD options
    bool writeDst;              ///< Preserve DST compression (DSDIFF output)
    bool writeId3;              ///< Write ID3v2 metadata tags
    int id3Version;             ///< 3 for ID3v2.3 or 4 for ID3v2.4

    // Masks for names, see dsdpipe_make_name()
    QString albumMask;          ///< Of the folder of the album
    QString trackMask;
    QString editMasterMask;     ///< Also for the files about the album

    bool discLog;               ///< Write a file that names the damaged tracks

    DiscInfo disc;              ///< Contents of the source when it was added

    DsdPipeParameters();

    /** @brief Copy the output settings, not the source and its selected tracks */
    void copyConfigurationFrom(const DsdPipeParameters &other);

    /** @brief Output formats in words, such as "DSF + WAV 24-bit" */
    QString formatSummary() const;

    /** @brief Bit depth of FLAC files, which cannot hold floating point */
    int flacBitDepth() const { return qMin(pcmBitDepth, 24); }

    /** @brief Whether an output needs the conversion to PCM */
    bool hasPcm() const;

    /** @brief Whether an output cuts off what is too loud; 32-bit files keep it */
    bool cutsOffLoudAudio() const;

    /** @brief The converted area, or nullptr if the source was not read */
    const AreaInfo *area() const { return disc.area(channelType); }
    bool isTrackSelected(int number) const;
    int selectedTrackCount() const;
    double selectedSeconds() const;

    struct OutputSize {
        quint64 bytes = 0;
        bool upperBound = false;    ///< Compressed output is smaller by an unknown amount
    };
    /** @brief Expected size of the audio files, without pauses that are kept */
    OutputSize outputSize() const;
};

Q_DECLARE_METATYPE(DsdPipeParameters)

#endif // DSDPIPEPARAMETERS_H
