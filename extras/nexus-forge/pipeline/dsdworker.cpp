/*
 * DSD Nexus - Qt6 frontend for DSD audio conversion
 * Copyright (c) 2026 Alexander Wichers
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "dsdworker.h"
#include "disccopy.h"
#include "discsource.h"
#include "services/applog.h"

extern "C" {
#include <dsd-nexus/version.h>
#include <libdsdpipe/dsdpipe.h>
#include <libsautil/sa_path.h>
#include <libsautil/sastring.h>
#include <libsautil/mem.h>
}

#include <QDir>
#include <QMutexLocker>

#include <cmath>
#include <exception>

namespace {
constexpr qint64 REPORT_INTERVAL_MS = 250;

/** A folder that does not exist yet, or the parent if every numbered name is taken */
QString uniqueFolder(const QString &parent, const char *name)
{
    char *path = sa_unique_path(parent.toUtf8().constData(), name, nullptr);
    if (!path)
        return parent;
    const QString folder = QDir::fromNativeSeparators(QString::fromUtf8(path));
    sa_free(path);
    return folder;
}
}

DsdWorker::DsdWorker(QObject *parent)
    : QObject(parent)
    , m_pipe(nullptr)
    , m_cancelled(false)
    , m_lastReportMs(0)
    , m_tracksStarted(0)
    , m_currentTrack(0)
{
}

DsdWorker::~DsdWorker()
{
    destroyPipeline();
}

void DsdWorker::destroyPipeline()
{
    QMutexLocker locker(&m_pipeMutex);
    if (m_pipe) {
        dsdpipe_destroy(m_pipe);
        m_pipe = nullptr;
    }
}

void DsdWorker::cancel()
{
    m_cancelled = true;

    QMutexLocker locker(&m_pipeMutex);
    if (m_pipe) {
        dsdpipe_cancel(m_pipe);
    }
}

void DsdWorker::run(DsdPipeParameters param)
{
    QString errMsg;
    AudioProblems problems;
    int rc = DSDPIPE_ERROR_INTERNAL;

    const DiscSource::Claim claim(param.source);

    /* An exception must not leave a slot, Qt would end the application */
    try {
        errMsg = claim.refusal();
        if (errMsg.isEmpty())
            rc = convert(param, errMsg);
        problems = audioProblems(param);
    } catch (const std::exception &e) {
        errMsg = tr("Conversion failed: %1").arg(QString::fromUtf8(e.what()));
    } catch (...) {
        errMsg = tr("Conversion failed: unknown error.");
    }

    destroyPipeline();
    if (!errMsg.isEmpty())
        AppLog::error(QStringLiteral("Conversion of %1 failed: %2").arg(param.source, errMsg));
    emit finished(rc, errMsg, problems);
}

AudioProblems DsdWorker::audioProblems(const DsdPipeParameters &param) const
{
    AudioProblems problems;
    double peak = 1.0;
    for (int i = 1; m_pipe && i <= UINT8_MAX; ++i) {
        dsdpipe_track_result_t result;
        if (dsdpipe_get_track_result(m_pipe, static_cast<uint8_t>(i), &result) != DSDPIPE_OK)
            continue;
        if (result.unreadable_frames + result.undecodable_frames > 0)
            problems.damaged << i;
        if (result.loud_samples > 0 && param.cutsOffLoudAudio()) {
            problems.loud << i;
            peak = qMax(peak, result.peak);
        }
    }
    /* Rounded up to the step of the volume */
    problems.excessDb = std::ceil(20.0 * std::log10(peak) * 10.0) / 10.0;
    return problems;
}

int DsdWorker::convert(const DsdPipeParameters &param, QString &errorMessage)
{
    int rc = configurePipeline(param);
    m_runTime.start();
    m_lastReportMs = -REPORT_INTERVAL_MS;
    if (rc == DSDPIPE_OK)
        rc = m_cancelled ? DSDPIPE_ERROR_CANCELLED : dsdpipe_run(m_pipe);

    if (!m_pipe) {
        errorMessage = tr("Failed to create pipeline");
    } else if (rc != DSDPIPE_OK && rc != DSDPIPE_ERROR_CANCELLED) {
        if (param.copy)
            errorMessage = param.copy->failure();
        if (errorMessage.isEmpty())
            errorMessage = QString::fromUtf8(dsdpipe_get_error_message(m_pipe));
        if (errorMessage.isEmpty())
            errorMessage = QString::fromUtf8(
                dsdpipe_error_string(static_cast<dsdpipe_error_t>(rc)));
    }
    return rc;
}

int DsdWorker::configurePipeline(const DsdPipeParameters &param)
{
    {
        QMutexLocker locker(&m_pipeMutex);
        m_pipe = dsdpipe_create();
    }
    if (!m_pipe) {
        return DSDPIPE_ERROR_OUT_OF_MEMORY;
    }

    QByteArray srcPath = param.source.toUtf8();
    int rc = DSDPIPE_OK;

    /* === Set source === */
    switch (param.sourceType) {
    case 1: { /* DSDPIPE_SOURCE_SACD */
        dsdpipe_channel_type_t ch = (param.channelType == 1)
            ? DSDPIPE_CHANNEL_MULTICHANNEL
            : DSDPIPE_CHANNEL_STEREO;
        rc = param.copy
                 ? dsdpipe_set_source_sacd_input(m_pipe, param.copy->openInput(),
                                                 srcPath.constData(), ch)
                 : dsdpipe_set_source_sacd(m_pipe, srcPath.constData(), ch);
        break;
    }
    case 2: /* DSDPIPE_SOURCE_DSDIFF */
        rc = dsdpipe_set_source_dsdiff(m_pipe, srcPath.constData());
        break;
    case 3: /* DSDPIPE_SOURCE_DSF */
        rc = dsdpipe_set_source_dsf(m_pipe, srcPath.constData());
        break;
    default:
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    if (rc != DSDPIPE_OK)
        return rc;

    dsdpipe_set_keep_pauses(m_pipe, param.keepPauses);

    /* === Select tracks === */
    QByteArray trackSpec = param.trackSpec.toUtf8();
    if (param.trackSpec.toLower() == QStringLiteral("all")) {
        rc = dsdpipe_select_all_tracks(m_pipe);
    } else {
        rc = dsdpipe_select_tracks_str(m_pipe, trackSpec.constData());
    }
    if (rc != DSDPIPE_OK)
        return rc;

    /* === Generate album output directory from metadata === */
    QString finalOutputDir = param.outputDir;
    QByteArray albumName = "album"; /* base name of the XML, CUE and log files */
    {
        dsdpipe_metadata_t album_meta;
        dsdpipe_metadata_init(&album_meta);

        if (dsdpipe_get_album_metadata(m_pipe, &album_meta) == DSDPIPE_OK) {
            dsdpipe_album_format_t dir_format =
                (param.albumFormat == 1)
                    ? DSDPIPE_ALBUM_ARTIST_TITLE
                    : DSDPIPE_ALBUM_TITLE_ONLY;

            char *album_dir = dsdpipe_get_album_dir(&album_meta, dir_format);
            if (album_dir) {
                albumName = album_dir;
                AlbumFolder *shared = param.albumFolder.get();
                if (shared && !shared->path.isEmpty() && shared->outputDir == param.outputDir
                    && shared->albumFormat == param.albumFormat) {
                    finalOutputDir = shared->path;
                } else {
                    finalOutputDir = uniqueFolder(param.outputDir, album_dir);
                    /* Handle multi-disc sets */
                    if (album_meta.disc_total > 1 && album_meta.disc_number > 0)
                        finalOutputDir += QStringLiteral("/Disc %1").arg(album_meta.disc_number);
                    if (shared)
                        *shared = {finalOutputDir, param.outputDir, param.albumFormat};
                }
                sa_free(album_dir);
            }
            dsdpipe_metadata_free(&album_meta);
        }
        /* The names of these folders are the same as in dsdctl and sacd-vfs */
        if (param.albumFolder) {
            finalOutputDir = uniqueFolder(finalOutputDir,
                                          param.channelType == DSDPIPE_CHANNEL_MULTICHANNEL
                                              ? "Multi-channel" : "Stereo");
        }
    }

    /* === Ensure output directory exists === */
    QByteArray outDir = finalOutputDir.toUtf8();
    QDir().mkpath(finalOutputDir);
    emit outputDirChosen(finalOutputDir);

    /* === Set track filename format, which a sink copies when it is added === */
    dsdpipe_track_format_t tfmt;
    switch (param.trackFormat) {
    case 0:  tfmt = DSDPIPE_TRACK_NUM_ONLY;         break;
    case 1:  tfmt = DSDPIPE_TRACK_NUM_TITLE;         break;
    default: tfmt = DSDPIPE_TRACK_NUM_ARTIST_TITLE;  break;
    }
    rc = dsdpipe_set_track_filename_format(m_pipe, tfmt);
    if (rc != DSDPIPE_OK) return rc;

    /* === Add sinks === */
    dsdpipe_set_id3_version(m_pipe, param.id3Version);
    if (param.outputFormats & DSD_FORMAT_DSF) {
        dsdpipe_set_dsf_no_padding(m_pipe, param.dsfNoPadding);
        rc = dsdpipe_add_sink_dsf(m_pipe, outDir.constData(), param.writeId3);
        if (rc != DSDPIPE_OK) return rc;
    }

    if (param.outputFormats & DSD_FORMAT_DSDIFF) {
        rc = dsdpipe_add_sink_dsdiff(m_pipe, outDir.constData(),
                                     param.writeDst, false, param.writeId3);
        if (rc != DSDPIPE_OK) return rc;
    }

    if (param.outputFormats & DSD_FORMAT_EDIT_MASTER) {
        rc = dsdpipe_add_sink_dsdiff(m_pipe, outDir.constData(),
                                     param.writeDst, true, param.writeId3);
        if (rc != DSDPIPE_OK) return rc;
    }

    if (param.outputFormats & DSD_FORMAT_WAV) {
        rc = dsdpipe_add_sink_wav(m_pipe, outDir.constData(),
                                  param.pcmBitDepth, param.pcmSampleRate);
        if (rc != DSDPIPE_OK) return rc;
    }

    if (param.outputFormats & DSD_FORMAT_FLAC) {
        rc = dsdpipe_add_sink_flac(m_pipe, outDir.constData(),
                                   param.flacBitDepth(), param.flacCompression);
        if (rc != DSDPIPE_OK) return rc;
    }

    if (param.outputFormats & DSD_FORMAT_XML) {
        char *xmlPath = sa_make_path(outDir.constData(), nullptr,
                                     albumName.constData(), "xml");
        if (!xmlPath) return DSDPIPE_ERROR_OUT_OF_MEMORY;
        rc = dsdpipe_add_sink_xml(m_pipe, xmlPath);
        sa_free(xmlPath);
        if (rc != DSDPIPE_OK) return rc;
    }

    if (param.outputFormats & DSD_FORMAT_CUE) {
        const char *trackExtension = nullptr;
        if (!(param.outputFormats & DSD_FORMAT_EDIT_MASTER)) {
            if (param.outputFormats & DSD_FORMAT_DSDIFF)
                trackExtension = "dff";
            else if (param.outputFormats & DSD_FORMAT_DSF)
                trackExtension = "dsf";
            else if (param.outputFormats & DSD_FORMAT_WAV)
                trackExtension = "wav";
            else if (param.outputFormats & DSD_FORMAT_FLAC)
                trackExtension = "flac";
        }

        char *cuePath = sa_make_path(outDir.constData(), nullptr,
                                     albumName.constData(), "cue");
        if (!cuePath) return DSDPIPE_ERROR_OUT_OF_MEMORY;
        rc = trackExtension
                 ? dsdpipe_add_sink_cue_tracks(m_pipe, cuePath, trackExtension)
                 : dsdpipe_add_sink_cue(m_pipe, cuePath, (albumName + ".dff").constData());
        sa_free(cuePath);
        if (rc != DSDPIPE_OK) return rc;
    }

    if (param.discLog) {
        char *logPath = sa_make_path(outDir.constData(), nullptr,
                                     albumName.constData(), "log");
        if (!logPath) return DSDPIPE_ERROR_OUT_OF_MEMORY;
        rc = dsdpipe_set_disc_log(m_pipe, logPath, "Nexus Forge " DSD_NEXUS_VERSION_STRING);
        sa_free(logPath);
        if (rc != DSDPIPE_OK) return rc;
    }

    /* === Set conversion quality === */
    dsdpipe_pcm_quality_t quality;
    switch (param.pcmQuality) {
    case 0:  quality = DSDPIPE_PCM_QUALITY_FAST;   break;
    case 2:  quality = DSDPIPE_PCM_QUALITY_HIGH;    break;
    default: quality = DSDPIPE_PCM_QUALITY_NORMAL;  break;
    }
    rc = dsdpipe_set_pcm_quality(m_pipe, quality);
    if (rc != DSDPIPE_OK) return rc;

    rc = dsdpipe_set_pcm_sample_rate(m_pipe, param.pcmSampleRate);
    if (rc != DSDPIPE_OK) return rc;

    rc = dsdpipe_set_pcm_volume(m_pipe, param.pcmVolume);
    if (rc != DSDPIPE_OK) return rc;

    rc = dsdpipe_set_pcm_lfe_volume(m_pipe, param.pcmLfeVolume);
    if (rc != DSDPIPE_OK) return rc;

    if ((param.outputFormats & (DSD_FORMAT_WAV | DSD_FORMAT_FLAC)) && !param.pcmFilter.isEmpty()) {
        rc = dsdpipe_set_pcm_filter(m_pipe, param.pcmFilter.toUtf8().constData());
        if (rc != DSDPIPE_OK) return rc;
    }

    rc = dsdpipe_set_replaygain(m_pipe, param.replayGain);
    if (rc != DSDPIPE_OK) return rc;

    /* === Set progress callback === */
    rc = dsdpipe_set_progress_callback(m_pipe,
        &DsdWorker::progressCallback,
        this);
    if (rc != DSDPIPE_OK) return rc;

    return DSDPIPE_OK;
}

int DsdWorker::progressCallback(const dsdpipe_progress_t *progress, void *userdata)
{
    auto *self = static_cast<DsdWorker *>(userdata);

    if (self->m_cancelled)
        return 1; /* request cancellation */

    if (progress->track_number != self->m_currentTrack) {
        self->m_currentTrack = progress->track_number;
        self->m_tracksStarted++;
    }

    const qint64 now = self->m_runTime.elapsed();
    const bool complete = progress->all_frames_done >= progress->all_frames_total;
    if (now - self->m_lastReportMs < REPORT_INTERVAL_MS && !complete)
        return 0;
    self->m_lastReportMs = now;

    ConversionProgress report;
    report.track = self->m_tracksStarted;
    report.trackTotal = progress->track_total;
    report.trackTitle = QString::fromUtf8(progress->track_title);
    report.trackPercent = progress->track_percent;
    report.totalPercent = progress->total_percent;
    report.framesDone = progress->all_frames_done;
    report.framesTotal = progress->all_frames_total;
    report.frameRate = progress->frame_rate;
    report.bytesRead = progress->bytes_read;
    report.elapsedMs = now;
    for (size_t i = 0; i < progress->activity_count; i++) {
        const dsdpipe_activity_t &activity = progress->activities[i];
        report.activities.append({activity.type, activity.sink_type,
                                  activity.frames, activity.busy_us});
    }
    emit self->progressUpdated(report);

    return 0; /* continue */
}
