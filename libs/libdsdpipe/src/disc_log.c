/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief Results of the tracks of a run, and the disc log made from them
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


#include "disc_log.h"

#include <libsautil/compat.h>
#include <libsautil/sa_path.h>
#include <libsautil/sastring.h>
#include <libsautil/time_internal.h>

#include <inttypes.h>
#include <math.h>
#include <time.h>

void dsdpipe_damage_add(dsdpipe_damage_t *damage, uint64_t frame)
{
    if (damage->frames == 0 || frame != damage->next_frame) {
        if (damage->spots < DSDPIPE_MAX_LISTED_SPOTS) {
            damage->first_frames[damage->spots] = frame;
        }
        damage->spots++;
    }
    damage->frames++;
    damage->next_frame = frame + 1;
}

double dsdpipe_peak_db(const dsdpipe_pcm_level_t *level)
{
    return 20.0 * log10(level->peak);
}

/** @brief Minutes, seconds and hundredths */
static void print_time(FILE *file, uint64_t frames, uint32_t frame_rate)
{
    const uint64_t hundredths = frames * 100 / frame_rate;

    sa_fprintf(file, "%02" PRIu64 ":%02u.%02u", hundredths / 6000,
               (unsigned)(hundredths / 100 % 60), (unsigned)(hundredths % 100));
}

void dsdpipe_describe_source(AVBPrint *text, const dsdpipe_t *pipe)
{
    static const char *const types[] = {
        [DSDPIPE_SOURCE_NONE] = "none",
        [DSDPIPE_SOURCE_SACD] = "SACD",
        [DSDPIPE_SOURCE_DSDIFF] = "DSDIFF",
        [DSDPIPE_SOURCE_DSF] = "DSF",
    };
    const dsdpipe_format_t *format = &pipe->source.format;

    sa_bprintf(text, "%s, ", types[pipe->source.type]);
    if (format->channel_count == 2) {
        sa_bprintf(text, "stereo");
    } else {
        sa_bprintf(text, "%u channels", format->channel_count);
    }
    if (format->sample_rate % 44100 == 0) {
        sa_bprintf(text, ", DSD%u", format->sample_rate / 44100);
    } else {
        sa_bprintf(text, ", DSD %u Hz", format->sample_rate);
    }
    sa_bprintf(text, "%s", format->type == DSDPIPE_FORMAT_DST ? ", DST" : "");
}

static void print_source(FILE *file, const dsdpipe_t *pipe)
{
    /* People share these logs, so no folder and no address of a server */
    const char *name = pipe->source_has_folder ? sa_basename(pipe->source_path)
                                               : "drive or server";
    AVBPrint text;

    sa_bprint_init(&text, 0, SA_BPRINT_SIZE_AUTOMATIC);
    dsdpipe_describe_source(&text, pipe);
    sa_fprintf(file, "Source:   %s (%s)\n", name, text.str);
}

static void print_album(FILE *file, const dsdpipe_metadata_t *album)
{
    const char *const parts[] = {album->album_artist, album->album_title, album->catalog_number};
    static const char *const separators[] = {"", " - ", ", "};
    bool is_first = true;

    for (size_t i = 0; i < sizeof(parts) / sizeof(parts[0]); i++) {
        if (parts[i] && parts[i][0] != '\0') {
            sa_fprintf(file, "%s%s", is_first ? "Album:    " : separators[i], parts[i]);
            is_first = false;
        }
    }
    if (!is_first) {
        sa_fprintf(file, "\n");
    }
}

void dsdpipe_describe_sink(AVBPrint *text, const dsdpipe_t *pipe, const dsdpipe_sink_t *sink)
{
    const bool is_dst = (pipe->source.format.type == DSDPIPE_FORMAT_DST);
    const dsdpipe_sink_config_t *config = &sink->config;

    switch (sink->type) {
    case DSDPIPE_SINK_DSF:
        sa_bprintf(text, "DSF%s", config->opts.dsf.no_padding ? " without padding" : "");
        break;
    case DSDPIPE_SINK_DSDIFF:
    case DSDPIPE_SINK_DSDIFF_EDIT:
        sa_bprintf(text, "%s%s",
                   config->opts.dsdiff.edit_master ? "DSDIFF Edit Master" : "DSDIFF",
                   is_dst && config->opts.dsdiff.write_dst ? " with DST" : "");
        break;
    case DSDPIPE_SINK_WAV:
        sa_bprintf(text, "WAV %d-bit", config->opts.wav.bit_depth);
        break;
    case DSDPIPE_SINK_FLAC:
        sa_bprintf(text, "FLAC %d-bit", config->opts.flac.bit_depth);
        break;
    case DSDPIPE_SINK_WAVPACK:
        sa_bprintf(text, "WavPack %s",
                   config->opts.wavpack.audio == DSDPIPE_WAVPACK_FLOAT ? "32-bit float" : "DSD");
        break;
    case DSDPIPE_SINK_PRINT:
        sa_bprintf(text, "text");
        break;
    case DSDPIPE_SINK_XML:
        sa_bprintf(text, "XML");
        break;
    case DSDPIPE_SINK_CUE:
        sa_bprintf(text, "CUE sheet");
        break;
    case DSDPIPE_SINK_ID3:
        sa_bprintf(text, "ID3 tags");
        break;
    }
}

void dsdpipe_describe_pcm(AVBPrint *text, const dsdpipe_t *pipe)
{
    sa_bprintf(text, "%u Hz, volume %+.1f dB", pipe->dsd2pcm->output_format.sample_rate,
               pipe->pcm_volume);
    if (pipe->pcm_lfe_volume != 0.0) {
        sa_bprintf(text, ", LFE %+.1f dB", pipe->pcm_lfe_volume);
    }
    if (pipe->pcm_filter) {
        sa_bprintf(text, ", filter %s", pipe->pcm_filter_name);
    }
}

static void print_outputs(FILE *file, const dsdpipe_t *pipe)
{
    AVBPrint text;

    sa_bprint_init(&text, 0, SA_BPRINT_SIZE_AUTOMATIC);
    for (int i = 0; i < pipe->sink_count; i++) {
        sa_bprintf(&text, "%s", i == 0 ? "" : ", ");
        dsdpipe_describe_sink(&text, pipe, pipe->sinks[i]);
    }
    sa_fprintf(file, "Output:   %s\n", text.str);
}

static void print_damage(FILE *file, const dsdpipe_damage_t *damage, const char *reason,
                         uint32_t frame_rate)
{
    const uint64_t listed = damage->spots < DSDPIPE_MAX_LISTED_SPOTS ? damage->spots
                                                                     : DSDPIPE_MAX_LISTED_SPOTS;

    if (damage->frames == 0) {
        return;
    }
    sa_fprintf(file, "%" PRIu64 " frame%s silent, cannot be %s: ", damage->frames,
               damage->frames == 1 ? "" : "s", reason);
    for (uint64_t i = 0; i < listed; i++) {
        sa_fprintf(file, "%s", i == 0 ? "" : ", ");
        print_time(file, damage->first_frames[i], frame_rate);
    }
    if (damage->spots > listed) {
        sa_fprintf(file, " and %" PRIu64 " more", damage->spots - listed);
    }
}

static void print_level(FILE *file, const dsdpipe_pcm_level_t *level)
{
    if (level->loud_samples > 0) {
        sa_fprintf(file, "; %" PRIu64 " sample%s too loud", level->loud_samples,
                   level->loud_samples == 1 ? "" : "s");
    }
    if (level->peak > 0.0) {
        sa_fprintf(file, "; peak %+.2f dB", dsdpipe_peak_db(level));
    }
}

static bool is_damaged(const dsdpipe_track_log_t *track)
{
    return track->unreadable.frames > 0 || track->undecodable.frames > 0;
}

static void print_track(FILE *file, const dsdpipe_track_log_t *track, uint32_t frame_rate)
{
    sa_fprintf(file, " %02u     ", track->track_number);
    if (!track->started) {
        sa_fprintf(file, "%-8s  %-7s  not converted\n", "-", "-");
        return;
    }

    print_time(file, track->frames_total, frame_rate);
    sa_fprintf(file, "  %-7" PRIu64 "  ", track->frames_total);
    if (!track->complete) {
        sa_fprintf(file, "incomplete, ends at ");
        print_time(file, track->frames_done, frame_rate);
    } else if (track->frames_done < track->frames_total) {
        sa_fprintf(file, "the last %" PRIu64 " frames are missing",
                   track->frames_total - track->frames_done);
    } else if (!is_damaged(track)) {
        sa_fprintf(file, "complete");
    }

    const bool has_text = !track->complete || track->frames_done < track->frames_total;
    sa_fprintf(file, "%s", has_text && is_damaged(track) ? "; " : "");
    print_damage(file, &track->unreadable, "read", frame_rate);
    sa_fprintf(file, "%s", track->unreadable.frames > 0 && track->undecodable.frames > 0
                               ? "; " : "");
    print_damage(file, &track->undecodable, "decoded", frame_rate);
    print_level(file, &track->level);
    sa_fprintf(file, "\n");
}

static bool has_loud_track(const dsdpipe_t *pipe)
{
    for (size_t i = 0; i < pipe->track_log_count; i++) {
        if (pipe->track_logs[i].level.loud_samples > 0) {
            return true;
        }
    }
    return false;
}

static void print_result(FILE *file, const dsdpipe_t *pipe, int result)
{
    size_t damaged = 0;
    size_t shorter = 0;
    size_t loud = 0;

    for (size_t i = 0; i < pipe->track_log_count; i++) {
        const dsdpipe_track_log_t *track = &pipe->track_logs[i];
        damaged += is_damaged(track);
        shorter += track->complete && track->frames_done < track->frames_total;
        loud += track->level.loud_samples > 0;
    }

    if (result == DSDPIPE_ERROR_CANCELLED) {
        sa_fprintf(file, "Result: cancelled");
    } else if (result != DSDPIPE_OK) {
        /* The message of the pipeline can contain a path */
        sa_fprintf(file, "Result: failed, %s", dsdpipe_error_string((dsdpipe_error_t)result));
    } else {
        sa_fprintf(file, "Result: finished");
    }
    if (damaged > 0) {
        sa_fprintf(file, ", %zu of %zu tracks with silent spots", damaged, pipe->track_log_count);
    }
    if (shorter > 0) {
        sa_fprintf(file, ", %zu of %zu tracks too short", shorter, pipe->track_log_count);
    }
    if (result == DSDPIPE_OK && damaged == 0 && shorter == 0) {
        sa_fprintf(file, ", all tracks complete");
    }
    if (loud > 0) {
        sa_fprintf(file, ", %zu of %zu tracks too loud", loud, pipe->track_log_count);
    }
    sa_fprintf(file, "\n");
}

int dsdpipe_disc_log_write(const dsdpipe_t *pipe, const dsdpipe_metadata_t *album, int result)
{
    FILE *file = sa_fopen(pipe->disc_log_path, "w");
    if (!file) {
        return DSDPIPE_ERROR_FILE_CREATE;
    }

    const uint32_t frame_rate = pipe->source.format.frame_rate;
    const time_t now = time(NULL);
    struct tm local = {0};
    char date[32] = "";
    if (localtime_r(&now, &local)) {
        strftime(date, sizeof(date), "%Y-%m-%d %H:%M", &local);
    }

    sa_fprintf(file, "%s, %s\n", pipe->disc_log_program, date);
    print_source(file, pipe);
    print_album(file, album);
    print_outputs(file, pipe);
    if (pipe->dsd2pcm) {
        AVBPrint text;
        sa_bprint_init(&text, 0, SA_BPRINT_SIZE_AUTOMATIC);
        dsdpipe_describe_pcm(&text, pipe);
        sa_fprintf(file, "PCM:      %s\n", text.str);
    }
    if (pipe->keep_pauses && pipe->source.ops->set_keep_pauses) {
        sa_fprintf(file, "Pauses:   kept at the end of the track before\n");
    }

    sa_fprintf(file, "\n Track  Length    Frames   Result\n");
    for (size_t i = 0; i < pipe->track_log_count; i++) {
        print_track(file, &pipe->track_logs[i], frame_rate);
    }
    if (pipe->source.format.type == DSDPIPE_FORMAT_DST && !pipe->dst_decoder) {
        sa_fprintf(file, "\nThe DST audio was copied without decoding it, so damage inside a "
                         "frame is not noticed.\n");
    }

    sa_fprintf(file, "\n");
    print_result(file, pipe, result);
    if (has_loud_track(pipe)) {
        sa_fprintf(file, "\nWhat is too loud is cut off in 16-bit and 24-bit files. A lower volume "
                         "avoids that.\n");
    }
    return dsdpipe_close_written_file(file);
}
