/*
 * DSD Nexus - Qt6 frontend for DSD audio conversion
 * Copyright (c) 2026 Alexander Wichers
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef DSDPIPEPARAMETERS_H
#define DSDPIPEPARAMETERS_H

#include <QString>
#include <QMetaType>
#include <QStringList>
#include <cstdint>
#include <memory>

#include "discinfo.h"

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
};

/**
 * @brief Album folder that the tasks for both areas of a disc share
 *
 * Only the conversion thread uses it. The first task to run chooses the folder. A task whose
 * settings were changed since then chooses another one.
 */
struct AlbumFolder {
    QString path;               ///< Empty until it is chosen
    QString outputDir;          ///< Settings that it was chosen with
    int albumFormat = 0;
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
    uint32_t outputFormats;     ///< Bitmask of DsdOutputFormat flags

    // SACD-specific
    int channelType;            ///< DSDPIPE_CHANNEL_STEREO (0) or MULTICHANNEL (1)
    std::shared_ptr<AlbumFolder> albumFolder; ///< Set if the other area is converted as well

    // Track selection
    QString trackSpec;          ///< "all", "1-5", "1,3,5"

    bool keepPauses;            ///< Keep the pause between two tracks, at the end of the first

    bool dsfNoPadding;          ///< Move the end of a track that does not fill a block to the next

    // PCM options (WAV/FLAC)
    int pcmBitDepth;            ///< 16, 24, or 32
    int pcmSampleRate;          ///< 0 = auto
    int pcmQuality;             ///< DSDPIPE_PCM_QUALITY_FAST/NORMAL/HIGH
    double pcmVolume;           ///< Change of the volume in dB
    double pcmLfeVolume;        ///< Extra change of the subwoofer channel in dB
    QString pcmFilter;          ///< File with a low-pass filter, empty for the built-in ones
    int flacCompression;        ///< 0-8
    bool replayGain;            ///< Write ReplayGain values into FLAC files

    // DSD options
    bool writeDst;              ///< Preserve DST compression (DSDIFF output)
    bool writeId3;              ///< Write ID3v2 metadata tags
    int id3Version;             ///< 3 for ID3v2.3 or 4 for ID3v2.4

    // Output naming
    int trackFormat;            ///< DSDPIPE_TRACK_NUM_ONLY/NUM_TITLE/NUM_ARTIST_TITLE
    int albumFormat;            ///< DSDPIPE_ALBUM_TITLE_ONLY/ARTIST_TITLE

    bool discLog;               ///< Write a file that names the damaged tracks

    DiscInfo disc;              ///< Contents of the source when it was added

    DsdPipeParameters();

    /** @brief Copy the output settings, not the source and its selected tracks */
    void copyConfigurationFrom(const DsdPipeParameters &other);

    /** @brief Output formats in words, such as "DSF + WAV 24-bit" */
    QString formatSummary() const;

    /** @brief Bit depth of FLAC files, which cannot hold floating point */
    int flacBitDepth() const { return qMin(pcmBitDepth, 24); }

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
