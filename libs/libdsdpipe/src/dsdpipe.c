/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief Main pipeline implementation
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


#include "dsdpipe_internal.h"
#include "disc_log.h"
#include "frame_queue.h"
#include "loudness.h"
#include "reader_thread.h"
#include <libdsdpipe/version.h>

#include <math.h>
#include <string.h>
#include <stdarg.h>
#include <stdio.h>

#include <libdsdpcm/dsdpcm.h>
#include <libsacd/sacd.h>
#include <libsautil/log.h>
#include <libsautil/mem.h>
#include <libsautil/sa_path.h>
#include <libsautil/sastring.h>
#include <libsautil/time.h>

/*============================================================================
 * Error String Table
 *============================================================================*/

static const char *s_error_strings[] = {
    "Success",                              /* DSDPIPE_OK */
    "Invalid argument",                     /* DSDPIPE_ERROR_INVALID_ARG */
    "Out of memory",                        /* DSDPIPE_ERROR_OUT_OF_MEMORY */
    "Pipeline not configured",              /* DSDPIPE_ERROR_NOT_CONFIGURED */
    "Pipeline already running",             /* DSDPIPE_ERROR_ALREADY_RUNNING */
    "Failed to open source",                /* DSDPIPE_ERROR_SOURCE_OPEN */
    "Failed to open sink",                  /* DSDPIPE_ERROR_SINK_OPEN */
    "Read error",                           /* DSDPIPE_ERROR_READ */
    "Write error",                          /* DSDPIPE_ERROR_WRITE */
    "DST decoding error",                   /* DSDPIPE_ERROR_DST_DECODE */
    "PCM conversion error",                 /* DSDPIPE_ERROR_PCM_CONVERT */
    "Operation cancelled",                  /* DSDPIPE_ERROR_CANCELLED */
    "No source configured",                 /* DSDPIPE_ERROR_NO_SOURCE */
    "No sinks configured",                  /* DSDPIPE_ERROR_NO_SINKS */
    "Track not found",                      /* DSDPIPE_ERROR_TRACK_NOT_FOUND */
    "Unsupported operation",                /* DSDPIPE_ERROR_UNSUPPORTED */
    "Internal error",                       /* DSDPIPE_ERROR_INTERNAL */
    "FLAC support not available",           /* DSDPIPE_ERROR_FLAC_UNAVAILABLE */
    "Invalid track specification",          /* DSDPIPE_ERROR_INVALID_TRACK_SPEC */
    "Output path too long",                 /* DSDPIPE_ERROR_PATH_TOO_LONG */
    "Failed to create output file",         /* DSDPIPE_ERROR_FILE_CREATE */
    "Failed to write to output file",       /* DSDPIPE_ERROR_FILE_WRITE */
    "Invalid operation for current state",  /* DSDPIPE_ERROR_INVALID_STATE */
    "WavPack support not available"         /* DSDPIPE_ERROR_WAVPACK_UNAVAILABLE */
};

/*============================================================================
 * Error Handling
 *============================================================================*/

void dsdpipe_set_error(dsdpipe_t *pipe, dsdpipe_error_t error,
                        const char *format, ...)
{
    if (!pipe) {
        return;
    }

    pipe->last_error = error;

    if (format) {
        va_list args;
        va_start(args, format);
#ifdef _MSC_VER
        vsnprintf_s(pipe->error_message, sizeof(pipe->error_message),
                    _TRUNCATE, format, args);
#else
        vsnprintf(pipe->error_message, sizeof(pipe->error_message), format, args);
#endif
        va_end(args);
    } else {
        /* Use default error string */
        int idx = -error;
        if (idx >= 0 && idx < (int)(sizeof(s_error_strings) / sizeof(s_error_strings[0]))) {
            sa_strlcpy(pipe->error_message, s_error_strings[idx],
                       sizeof(pipe->error_message));
        } else {
            pipe->error_message[0] = '\0';
        }
    }
}

const char *dsdpipe_get_error_message(dsdpipe_t *pipe)
{
    if (!pipe) {
        return "Invalid pipeline handle";
    }
    return pipe->error_message;
}

const char *dsdpipe_error_string(dsdpipe_error_t error)
{
    int idx = -error;
    if (idx >= 0 && idx < (int)(sizeof(s_error_strings) / sizeof(s_error_strings[0]))) {
        return s_error_strings[idx];
    }
    return "Unknown error";
}

/*============================================================================
 * Buffers
 *============================================================================*/

int dsdpipe_close_written_file(FILE *file)
{
    bool failed = (ferror(file) != 0);

    if (fclose(file) != 0) {
        failed = true;
    }
    return failed ? DSDPIPE_ERROR_FILE_WRITE : DSDPIPE_OK;
}

dsdpipe_buffer_t *dsdpipe_buffer_alloc(sa_buffer_pool_t *pool)
{
    sa_buffer_ref_t *ref = sa_buffer_pool_get(pool);
    if (!ref) {
        return NULL;
    }

    dsdpipe_buffer_t *buffer = (dsdpipe_buffer_t *)sa_calloc(1, sizeof(*buffer));
    if (!buffer) {
        sa_buffer_unref(&ref);
        return NULL;
    }

    buffer->ref = ref;
    buffer->data = ref->data;
    buffer->capacity = ref->size;

    return buffer;
}

void dsdpipe_buffer_unref(dsdpipe_buffer_t *buffer)
{
    if (buffer) {
        if (buffer->ref) {
            sa_buffer_unref(&buffer->ref);
        }
        sa_free(buffer);
    }
}

void dsdpipe_buffers_unref(dsdpipe_buffer_t *const *buffers, size_t count)
{
    for (size_t i = 0; i < count; i++) {
        dsdpipe_buffer_unref(buffers[i]);
    }
}

/**
 * @brief Drop the current source and what was read next to it
 */
static void dsdpipe_drop_source(dsdpipe_t *pipe)
{
    static const dsdpipe_picture_t none = {0};

    dsdpipe_source_destroy(&pipe->source);
    sa_freep(&pipe->source_path);
    dsdpipe_picture_share(&pipe->cover, &none);
    pipe->cover_searched = false;
}

/**
 * @brief Forget the results of the last run
 */
static void dsdpipe_drop_track_logs(dsdpipe_t *pipe)
{
    sa_freep(&pipe->track_logs);
    pipe->track_log_count = 0;
    pipe->track_log = NULL;
}

/*============================================================================
 * Pipeline Lifecycle
 *============================================================================*/

static void dsdpipe_drop_pcm_filter(dsdpipe_t *pipe)
{
    dsdpcm_fir_destroy(pipe->pcm_filter);
    pipe->pcm_filter = NULL;
    sa_freep(&pipe->pcm_filter_name);
}

dsdpipe_t *dsdpipe_create(void)
{
    dsdpipe_t *pipe = (dsdpipe_t *)sa_calloc(1, sizeof(*pipe));
    if (!pipe) {
        return NULL;
    }

    pipe->state = DSDPIPE_STATE_CREATED;
    atomic_init(&pipe->cancelled, false);
    atomic_init(&pipe->reader_stopped, false);
    pipe->pcm_quality = DSDPIPE_PCM_QUALITY_NORMAL;
    pipe->pcm_volume = DSDPIPE_PCM_DEFAULT_VOLUME;
    pipe->pcm_use_fp64 = false;
    dsdpipe_set_track_filename_format(pipe, DSDPIPE_TRACK_NUM_TITLE);
    sa_strlcpy(pipe->edit_master_mask, DSDPIPE_DEFAULT_EDIT_MASTER_MASK,
               sizeof(pipe->edit_master_mask));
    pipe->id3_version = DSDPIPE_DEFAULT_ID3_VERSION;

    /* Initialize track selection */
    if (dsdpipe_track_selection_init(&pipe->tracks) != DSDPIPE_OK) {
        sa_free(pipe);
        return NULL;
    }

    return pipe;
}

void dsdpipe_destroy(dsdpipe_t *pipe)
{
    if (!pipe) {
        return;
    }

    dsdpipe_play_stop(pipe);
    dsdpipe_drop_source(pipe);

    dsdpipe_clear_sinks(pipe);

    /* Free track selection */
    dsdpipe_track_selection_free(&pipe->tracks);

    dsdpipe_drop_pcm_filter(pipe);
    dsdpipe_drop_track_logs(pipe);
    sa_free(pipe->disc_log_path);
    sa_free(pipe->disc_log_program);
    sa_free(pipe);
}

int dsdpipe_reset(dsdpipe_t *pipe)
{
    if (!pipe) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    if (pipe->state == DSDPIPE_STATE_RUNNING) {
        return DSDPIPE_ERROR_ALREADY_RUNNING;
    }

    dsdpipe_clear_sinks(pipe);

    /* Clear track selection */
    dsdpipe_track_selection_clear(&pipe->tracks);

    dsdpipe_drop_track_logs(pipe);
    sa_freep(&pipe->disc_log_path);
    sa_freep(&pipe->disc_log_program);

    /* Reset state */
    pipe->state = (pipe->source.type != DSDPIPE_SOURCE_NONE)
                  ? DSDPIPE_STATE_CONFIGURED
                  : DSDPIPE_STATE_CREATED;
    atomic_store(&pipe->cancelled, false);
    pipe->last_error = DSDPIPE_OK;
    pipe->error_message[0] = '\0';

    /* Reset progress */
    memset(&pipe->progress, 0, sizeof(pipe->progress));

    return DSDPIPE_OK;
}

/*============================================================================
 * Source Configuration
 *============================================================================*/

/**
 * @brief Check that a source delivers whole bytes in frames of 1/75 s
 */
static bool dsdpipe_format_supported(const dsdpipe_format_t *format)
{
    return format->channel_count >= 1 &&
           format->channel_count <= DSDPIPE_MAX_CHANNELS &&
           format->frame_rate != 0 &&
           format->sample_rate != 0 &&
           format->sample_rate <= DSDPIPE_MAX_SAMPLE_RATE &&
           format->sample_rate % (8 * format->frame_rate) == 0;
}

/**
 * @brief Read the metadata of the source
 *
 * Without a picture in the tags it gets the one next to the source.
 *
 * @param track_number Track number (1-based), or 0 for the album
 */
static int dsdpipe_read_metadata(dsdpipe_t *pipe, uint8_t track_number,
                                 dsdpipe_metadata_t *metadata)
{
    dsdpipe_source_t *source = &pipe->source;
    int result = track_number > 0
                     ? source->ops->get_track_metadata(source->ctx, track_number, metadata)
                     : source->ops->get_album_metadata(source->ctx, metadata);

    if (result != DSDPIPE_OK || metadata->picture.data) {
        return result;
    }
    if (!pipe->cover_searched && pipe->source_has_folder) {
        dsdpipe_metadata_t found;
        dsdpipe_metadata_init(&found);
        result = dsdpipe_cover_file_read(pipe->source_path, &found);
        if (result == DSDPIPE_OK) {
            result = dsdpipe_picture_share(&pipe->cover, &found.picture);
        }
        dsdpipe_metadata_free(&found);
        if (result != DSDPIPE_OK) {
            return result;
        }
        pipe->cover_searched = true;
    }
    return dsdpipe_picture_share(&metadata->picture, &pipe->cover);
}

static void dsdpipe_apply_keep_pauses(dsdpipe_t *pipe)
{
    dsdpipe_source_t *source = &pipe->source;

    if (source->is_open && source->ops->set_keep_pauses) {
        source->ops->set_keep_pauses(source->ctx, pipe->keep_pauses);
    }
}

/**
 * @brief Open the source that has just been created in pipe->source
 */
static int dsdpipe_open_source(dsdpipe_t *pipe, int create_result,
                               const char *path, const char *kind)
{
    dsdpipe_source_t *source = &pipe->source;

    if (create_result != DSDPIPE_OK) {
        dsdpipe_set_error(pipe, create_result, "Failed to create %s source", kind);
        return create_result;
    }

    int result = source->ops->open(source->ctx, path);
    if (result != DSDPIPE_OK) {
        if (atomic_load(&pipe->cancelled)) {
            result = DSDPIPE_ERROR_CANCELLED;
        } else if (result != DSDPIPE_ERROR_UNSUPPORTED) {
            result = DSDPIPE_ERROR_SOURCE_OPEN;
        }
        dsdpipe_set_error(pipe, result, "Failed to open %s: %s", kind, path);
        dsdpipe_source_destroy(source);
        return result;
    }

    pipe->source_path = dsdpipe_strdup(path);
    if (!pipe->source_path) {
        dsdpipe_set_error(pipe, DSDPIPE_ERROR_OUT_OF_MEMORY, NULL);
        dsdpipe_drop_source(pipe);
        return DSDPIPE_ERROR_OUT_OF_MEMORY;
    }

    pipe->source_has_folder = sa_file_exists(path);
    source->is_open = true;
    source->ops->get_format(source->ctx, &source->format);

    if (!dsdpipe_format_supported(&source->format)) {
        dsdpipe_set_error(pipe, DSDPIPE_ERROR_UNSUPPORTED,
                          "Unsupported format (%u channels, %u Hz): %s",
                          source->format.channel_count,
                          source->format.sample_rate, path);
        dsdpipe_drop_source(pipe);
        return DSDPIPE_ERROR_UNSUPPORTED;
    }

    AVBPrint text;
    sa_bprint_init(&text, 0, SA_BPRINT_SIZE_AUTOMATIC);
    dsdpipe_describe_source(&text, pipe);
    sa_log(NULL, SA_LOG_VERBOSE, "Source: %s (%s)\n", path, text.str);

    dsdpipe_apply_keep_pauses(pipe);
    pipe->state = DSDPIPE_STATE_CONFIGURED;
    return DSDPIPE_OK;
}

/**
 * @brief Drop the current source before a new one is set
 */
static int dsdpipe_clear_source(dsdpipe_t *pipe)
{
    if (pipe->state == DSDPIPE_STATE_RUNNING) {
        dsdpipe_set_error(pipe, DSDPIPE_ERROR_ALREADY_RUNNING, NULL);
        return DSDPIPE_ERROR_ALREADY_RUNNING;
    }

    dsdpipe_drop_source(pipe);
    pipe->state = DSDPIPE_STATE_CREATED;
    return DSDPIPE_OK;
}

int dsdpipe_set_source_sacd(dsdpipe_t *pipe, const char *iso_path,
                             dsdpipe_channel_type_t channel_type)
{
    if (!pipe || !iso_path) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    int result = dsdpipe_clear_source(pipe);
    if (result != DSDPIPE_OK) {
        return result;
    }

    result = dsdpipe_source_sacd_create(&pipe->source, NULL, channel_type);
    return dsdpipe_open_source(pipe, result, iso_path, "SACD");
}

/** @brief Whether a read that waits for its data has to end */
static bool dsdpipe_is_reading_stopped(void *arg)
{
    dsdpipe_t *pipe = (dsdpipe_t *)arg;

    return atomic_load(&pipe->cancelled) || atomic_load(&pipe->reader_stopped);
}

int dsdpipe_set_source_sacd_input(dsdpipe_t *pipe, struct sacd_input_s *input,
                                  const char *iso_path, dsdpipe_channel_type_t channel_type)
{
    int result = DSDPIPE_ERROR_INVALID_ARG;

    if (pipe && input && iso_path) {
        result = dsdpipe_clear_source(pipe);
    }
    if (result != DSDPIPE_OK) {
        sacd_input_close(input);
        return result;
    }

    sacd_input_set_interrupt(input, dsdpipe_is_reading_stopped, pipe);
    atomic_store(&pipe->reader_stopped, false);
    result = dsdpipe_source_sacd_create(&pipe->source, input, channel_type);
    if (result != DSDPIPE_OK) {
        sacd_input_close(input);
    }
    result = dsdpipe_open_source(pipe, result, iso_path, "SACD");
    if (result == DSDPIPE_OK) {
        pipe->source_has_folder = true;     /* The image can still be on its way */
    }
    return result;
}

int dsdpipe_set_source_dsdiff(dsdpipe_t *pipe, const char *path)
{
    if (!pipe || !path) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    int result = dsdpipe_clear_source(pipe);
    if (result != DSDPIPE_OK) {
        return result;
    }

    result = dsdpipe_source_dsdiff_create(&pipe->source);
    return dsdpipe_open_source(pipe, result, path, "DSDIFF");
}

int dsdpipe_set_source_dsf(dsdpipe_t *pipe, const char *path)
{
    if (!pipe || !path) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    int result = dsdpipe_clear_source(pipe);
    if (result != DSDPIPE_OK) {
        return result;
    }

    result = dsdpipe_source_dsf_create(&pipe->source);
    return dsdpipe_open_source(pipe, result, path, "DSF");
}

dsdpipe_source_type_t dsdpipe_get_source_type(dsdpipe_t *pipe)
{
    if (!pipe) {
        return DSDPIPE_SOURCE_NONE;
    }
    return pipe->source.type;
}

int dsdpipe_get_source_format(dsdpipe_t *pipe, dsdpipe_format_t *format)
{
    if (!pipe || !format) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    if (pipe->source.type == DSDPIPE_SOURCE_NONE) {
        return DSDPIPE_ERROR_NO_SOURCE;
    }

    *format = pipe->source.format;
    return DSDPIPE_OK;
}

int dsdpipe_set_keep_pauses(dsdpipe_t *pipe, bool keep_pauses)
{
    if (!pipe) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    if (pipe->state == DSDPIPE_STATE_RUNNING) {
        dsdpipe_set_error(pipe, DSDPIPE_ERROR_ALREADY_RUNNING, NULL);
        return DSDPIPE_ERROR_ALREADY_RUNNING;
    }

    pipe->keep_pauses = keep_pauses;
    dsdpipe_apply_keep_pauses(pipe);
    return DSDPIPE_OK;
}

/*============================================================================
 * Track Selection
 *============================================================================*/

int dsdpipe_get_track_count(dsdpipe_t *pipe, uint8_t *count)
{
    if (!pipe || !count) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    if (pipe->source.type == DSDPIPE_SOURCE_NONE || !pipe->source.ops) {
        dsdpipe_set_error(pipe, DSDPIPE_ERROR_NO_SOURCE, NULL);
        return DSDPIPE_ERROR_NO_SOURCE;
    }

    return pipe->source.ops->get_track_count(pipe->source.ctx, count);
}

/**
 * @brief Use a new selection, or keep the current one if making the new one failed
 */
static int dsdpipe_replace_selection(dsdpipe_t *pipe, dsdpipe_track_selection_t *selection,
                                     int result)
{
    dsdpipe_track_selection_t unused = *selection;

    if (result == DSDPIPE_OK) {
        unused = pipe->tracks;
        pipe->tracks = *selection;
    }
    dsdpipe_track_selection_free(&unused);
    return result;
}

int dsdpipe_select_tracks(dsdpipe_t *pipe, const uint8_t *track_numbers,
                           size_t count)
{
    if (!pipe) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    if (!track_numbers || count == 0) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    dsdpipe_track_selection_t selection = {0};
    int result = dsdpipe_track_selection_init(&selection);

    for (size_t i = 0; i < count && result == DSDPIPE_OK; i++) {
        result = dsdpipe_track_selection_add(&selection, track_numbers[i]);
    }

    return dsdpipe_replace_selection(pipe, &selection, result);
}

int dsdpipe_select_tracks_str(dsdpipe_t *pipe, const char *selection)
{
    if (!pipe || !selection) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    uint8_t max_track = 0;
    int result = dsdpipe_get_track_count(pipe, &max_track);
    if (result != DSDPIPE_OK) {
        return result;
    }

    dsdpipe_track_selection_t parsed = {0};
    result = dsdpipe_track_selection_init(&parsed);
    if (result == DSDPIPE_OK) {
        result = dsdpipe_track_selection_parse(&parsed, selection, max_track);
        if (result != DSDPIPE_OK) {
            dsdpipe_set_error(pipe, result, "Invalid track specification: %s", selection);
        }
    }

    return dsdpipe_replace_selection(pipe, &parsed, result);
}

int dsdpipe_select_all_tracks(dsdpipe_t *pipe)
{
    if (!pipe) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    uint8_t count = 0;
    int result = dsdpipe_get_track_count(pipe, &count);
    if (result != DSDPIPE_OK) {
        return result;
    }

    dsdpipe_track_selection_t selection = {0};
    result = dsdpipe_track_selection_init(&selection);
    for (unsigned int i = 1; i <= count && result == DSDPIPE_OK; i++) {
        result = dsdpipe_track_selection_add(&selection, (uint8_t)i);
    }

    return dsdpipe_replace_selection(pipe, &selection, result);
}

int dsdpipe_get_selected_tracks(dsdpipe_t *pipe, uint8_t *tracks,
                                 size_t max_count, size_t *count)
{
    if (!pipe || !count) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    *count = pipe->tracks.count;

    if (tracks && max_count > 0) {
        size_t copy_count = (pipe->tracks.count < max_count)
                           ? pipe->tracks.count : max_count;
        memcpy(tracks, pipe->tracks.tracks, copy_count);
    }

    return DSDPIPE_OK;
}

/*============================================================================
 * Sink Configuration
 *============================================================================*/

/**
 * @brief Add the sink a factory has just made, or report why it could not
 *
 * Takes ownership of the sink in every case.
 */
static int dsdpipe_add_sink(dsdpipe_t *pipe, dsdpipe_sink_t *sink,
                            int create_result, const char *kind)
{
    int result = create_result;

    if (result != DSDPIPE_OK) {
        dsdpipe_set_error(pipe, result, "Failed to create %s sink", kind);
    } else if (pipe->state == DSDPIPE_STATE_RUNNING) {
        result = DSDPIPE_ERROR_ALREADY_RUNNING;
        dsdpipe_set_error(pipe, result, NULL);
    } else if (pipe->sink_count >= DSDPIPE_MAX_SINKS) {
        result = DSDPIPE_ERROR_INVALID_ARG;
        dsdpipe_set_error(pipe, result, "Maximum number of sinks (%d) exceeded",
                          DSDPIPE_MAX_SINKS);
    }

    if (result != DSDPIPE_OK) {
        dsdpipe_sink_destroy(sink);
        return result;
    }

    pipe->sinks[pipe->sink_count++] = sink;
    return DSDPIPE_OK;
}

/**
 * @brief Allocate a metadata sink for its factory to fill in
 *
 * @param output_path Output path (NULL = stdout)
 */
static dsdpipe_sink_t *dsdpipe_alloc_metadata_sink(dsdpipe_t *pipe, const char *output_path)
{
    dsdpipe_sink_t *sink = (dsdpipe_sink_t *)sa_calloc(1, sizeof(*sink));

    if (sink && output_path) {
        sink->config.path = dsdpipe_strdup(output_path);
        if (!sink->config.path) {
            sa_free(sink);
            sink = NULL;
        }
    }

    if (!sink) {
        dsdpipe_set_error(pipe, DSDPIPE_ERROR_OUT_OF_MEMORY, NULL);
    }
    return sink;
}

/** What a sink that is added now calls its files */
static dsdpipe_sink_names_t get_sink_names(const dsdpipe_t *pipe, dsdpipe_name_type_t type)
{
    dsdpipe_sink_names_t names = {.type = type};

    sa_strlcpy(names.mask, type == DSDPIPE_NAME_TRACK ? pipe->track_mask : pipe->edit_master_mask,
               sizeof(names.mask));
    names.area = dsdpipe_get_area_name(&pipe->source.format);
    return names;
}

int dsdpipe_add_sink_dsf(dsdpipe_t *pipe, const char *output_path, bool write_id3)
{
    if (!pipe || !output_path) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    dsdpipe_sink_config_t config = {0};
    config.type = DSDPIPE_SINK_DSF;
    config.path = (char *)output_path;
    config.names = get_sink_names(pipe, DSDPIPE_NAME_TRACK);
    config.opts.dsf.id3_version = write_id3 ? pipe->id3_version : 0;
    config.opts.dsf.no_padding = pipe->dsf_no_padding;

    dsdpipe_sink_t *sink = NULL;
    int result = dsdpipe_sink_dsf_create(&sink, &config);
    return dsdpipe_add_sink(pipe, sink, result, "DSF");
}

int dsdpipe_add_sink_dsdiff(dsdpipe_t *pipe, const char *output_path,
                             bool write_dst, bool edit_master, bool write_id3)
{
    if (!pipe || !output_path) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    dsdpipe_sink_config_t config = {0};
    config.type = edit_master ? DSDPIPE_SINK_DSDIFF_EDIT : DSDPIPE_SINK_DSDIFF;
    config.path = (char *)output_path;
    config.names = get_sink_names(pipe, edit_master ? DSDPIPE_NAME_EDIT_MASTER
                                                    : DSDPIPE_NAME_TRACK);
    config.opts.dsdiff.write_dst = write_dst;
    config.opts.dsdiff.edit_master = edit_master;
    config.opts.dsdiff.id3_version = write_id3 ? pipe->id3_version : 0;

    dsdpipe_sink_t *sink = NULL;
    int result = dsdpipe_sink_dsdiff_create(&sink, &config);
    return dsdpipe_add_sink(pipe, sink, result, "DSDIFF");
}

int dsdpipe_add_sink_wav(dsdpipe_t *pipe, const char *output_path,
                          int bit_depth, int sample_rate)
{
    if (!pipe || !output_path) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    /* Validate bit depth */
    if (bit_depth != 16 && bit_depth != 24 && bit_depth != 32) {
        dsdpipe_set_error(pipe, DSDPIPE_ERROR_INVALID_ARG,
                          "Invalid bit depth %d (must be 16, 24, or 32)", bit_depth);
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    if (sample_rate < 0) {
        dsdpipe_set_error(pipe, DSDPIPE_ERROR_INVALID_ARG,
                          "Invalid sample rate %d", sample_rate);
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    dsdpipe_sink_config_t config = {0};
    config.type = DSDPIPE_SINK_WAV;
    config.path = (char *)output_path;
    config.names = get_sink_names(pipe, DSDPIPE_NAME_TRACK);
    config.opts.wav.bit_depth = bit_depth;
    config.opts.wav.sample_rate = sample_rate;

    dsdpipe_sink_t *sink = NULL;
    int result = dsdpipe_sink_wav_create(&sink, &config);
    return dsdpipe_add_sink(pipe, sink, result, "WAV");
}

int dsdpipe_add_sink_flac(dsdpipe_t *pipe, const char *output_path,
                           int bit_depth, int compression)
{
    if (!pipe || !output_path) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

#ifndef HAVE_LIBFLAC
    dsdpipe_set_error(pipe, DSDPIPE_ERROR_FLAC_UNAVAILABLE, NULL);
    return DSDPIPE_ERROR_FLAC_UNAVAILABLE;
#endif

    /* Validate bit depth */
    if (bit_depth != 16 && bit_depth != 24) {
        dsdpipe_set_error(pipe, DSDPIPE_ERROR_INVALID_ARG,
                          "Invalid bit depth %d for FLAC (must be 16 or 24)", bit_depth);
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    /* Validate compression */
    if (compression < 0 || compression > 8) {
        dsdpipe_set_error(pipe, DSDPIPE_ERROR_INVALID_ARG,
                          "Invalid FLAC compression %d (must be 0-8)", compression);
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    dsdpipe_sink_config_t config = {0};
    config.type = DSDPIPE_SINK_FLAC;
    config.path = (char *)output_path;
    config.names = get_sink_names(pipe, DSDPIPE_NAME_TRACK);
    config.opts.flac.bit_depth = bit_depth;
    config.opts.flac.compression = compression;

    dsdpipe_sink_t *sink = NULL;
    int result = dsdpipe_sink_flac_create(&sink, &config);
    return dsdpipe_add_sink(pipe, sink, result, "FLAC");
}

int dsdpipe_add_sink_wavpack(dsdpipe_t *pipe, const char *output_path,
                              dsdpipe_wavpack_audio_t audio)
{
    if (!pipe || !output_path) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    if (audio != DSDPIPE_WAVPACK_DSD && audio != DSDPIPE_WAVPACK_DSD_FAST &&
        audio != DSDPIPE_WAVPACK_FLOAT) {
        dsdpipe_set_error(pipe, DSDPIPE_ERROR_INVALID_ARG,
                          "Invalid audio %d for WavPack", (int)audio);
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    dsdpipe_sink_config_t config = {0};
    config.type = DSDPIPE_SINK_WAVPACK;
    config.path = (char *)output_path;
    config.names = get_sink_names(pipe, DSDPIPE_NAME_TRACK);
    config.opts.wavpack.audio = audio;

    dsdpipe_sink_t *sink = NULL;
    int result = dsdpipe_sink_wavpack_create(&sink, &config);
    return dsdpipe_add_sink(pipe, sink, result, "WavPack");
}

int dsdpipe_add_sink_print(dsdpipe_t *pipe, const char *output_path)
{
    if (!pipe) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    dsdpipe_sink_t *sink = dsdpipe_alloc_metadata_sink(pipe, output_path);
    if (!sink) {
        return DSDPIPE_ERROR_OUT_OF_MEMORY;
    }

    int result = dsdpipe_sink_print_create(sink);
    return dsdpipe_add_sink(pipe, sink, result, "print");
}

int dsdpipe_add_sink_xml(dsdpipe_t *pipe, const char *output_path)
{
    if (!pipe || !output_path) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    dsdpipe_sink_t *sink = dsdpipe_alloc_metadata_sink(pipe, output_path);
    if (!sink) {
        return DSDPIPE_ERROR_OUT_OF_MEMORY;
    }

    int result = dsdpipe_sink_xml_create(sink);
    return dsdpipe_add_sink(pipe, sink, result, "XML");
}

static int dsdpipe_add_cue(dsdpipe_t *pipe, const char *output_path,
                           const char *audio_filename, const char *track_extension)
{
    if (!pipe || !output_path) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    dsdpipe_sink_t *sink = dsdpipe_alloc_metadata_sink(pipe, output_path);
    if (!sink) {
        return DSDPIPE_ERROR_OUT_OF_MEMORY;
    }

    const dsdpipe_sink_names_t names = get_sink_names(pipe, DSDPIPE_NAME_TRACK);
    int result = dsdpipe_sink_cue_create(sink, audio_filename, track_extension, &names);
    return dsdpipe_add_sink(pipe, sink, result, "CUE sheet");
}

int dsdpipe_add_sink_cue(dsdpipe_t *pipe, const char *output_path,
                          const char *audio_filename)
{
    return dsdpipe_add_cue(pipe, output_path, audio_filename, NULL);
}

int dsdpipe_add_sink_cue_tracks(dsdpipe_t *pipe, const char *output_path,
                                const char *extension)
{
    if (!extension) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }
    return dsdpipe_add_cue(pipe, output_path, NULL, extension);
}

int dsdpipe_add_sink_id3(dsdpipe_t *pipe, const char *output_path, bool per_track)
{
    if (!pipe || !output_path) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    dsdpipe_sink_t *sink = dsdpipe_alloc_metadata_sink(pipe, output_path);
    if (!sink) {
        return DSDPIPE_ERROR_OUT_OF_MEMORY;
    }

    const dsdpipe_sink_names_t names = get_sink_names(pipe, DSDPIPE_NAME_TRACK);
    int result = dsdpipe_sink_id3_create(sink, per_track, &names, pipe->id3_version);
    return dsdpipe_add_sink(pipe, sink, result, "ID3");
}

int dsdpipe_get_sink_count(dsdpipe_t *pipe)
{
    return pipe ? pipe->sink_count : 0;
}

int dsdpipe_clear_sinks(dsdpipe_t *pipe)
{
    if (!pipe) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    if (pipe->state == DSDPIPE_STATE_RUNNING) {
        return DSDPIPE_ERROR_ALREADY_RUNNING;
    }

    for (int i = 0; i < pipe->sink_count; i++) {
        dsdpipe_sink_destroy(pipe->sinks[i]);
        pipe->sinks[i] = NULL;
    }
    pipe->sink_count = 0;

    return DSDPIPE_OK;
}

/*============================================================================
 * Transformation Configuration
 *============================================================================*/

int dsdpipe_set_pcm_quality(dsdpipe_t *pipe, dsdpipe_pcm_quality_t quality)
{
    if (!pipe) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    pipe->pcm_quality = quality;
    return DSDPIPE_OK;
}

int dsdpipe_set_pcm_sample_rate(dsdpipe_t *pipe, int sample_rate)
{
    if (!pipe) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }
    if (sample_rate < 0) {
        dsdpipe_set_error(pipe, DSDPIPE_ERROR_INVALID_ARG,
                          "Invalid sample rate %d", sample_rate);
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    pipe->pcm_sample_rate = sample_rate;
    return DSDPIPE_OK;
}

int dsdpipe_set_pcm_volume(dsdpipe_t *pipe, double volume)
{
    if (!pipe) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }
    if (!(volume >= DSDPIPE_PCM_MIN_VOLUME && volume <= DSDPIPE_PCM_MAX_VOLUME)) {
        dsdpipe_set_error(pipe, DSDPIPE_ERROR_INVALID_ARG, "Invalid volume %g dB", volume);
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    pipe->pcm_volume = volume;
    return DSDPIPE_OK;
}

int dsdpipe_set_pcm_lfe_volume(dsdpipe_t *pipe, double volume)
{
    if (!pipe) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }
    if (!(fabs(volume) <= DSDPIPE_PCM_MAX_LFE_VOLUME)) {
        dsdpipe_set_error(pipe, DSDPIPE_ERROR_INVALID_ARG, "Invalid LFE volume %g dB", volume);
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    pipe->pcm_lfe_volume = volume;
    return DSDPIPE_OK;
}

/**
 * @brief Largest reduction of the rate that a filter of this length is used for
 *
 * A filter that is shorter than that cannot remove what the lower rate cannot hold.
 */
static dsdpcm_decimation_t dsdpipe_choose_decimation(size_t coefficients)
{
    int decimation = DSDPCM_DECIMATION_8;

    while (decimation < DSDPCM_DECIMATION_1024 && (size_t)decimation * 20 <= coefficients) {
        decimation *= 2;
    }
    return (dsdpcm_decimation_t)decimation;
}

int dsdpipe_set_pcm_filter(dsdpipe_t *pipe, const char *path)
{
    if (!pipe) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }
    if (pipe->state == DSDPIPE_STATE_RUNNING) {
        dsdpipe_set_error(pipe, DSDPIPE_ERROR_ALREADY_RUNNING, NULL);
        return DSDPIPE_ERROR_ALREADY_RUNNING;
    }

    dsdpipe_drop_pcm_filter(pipe);
    if (!path) {
        return DSDPIPE_OK;
    }

    pipe->pcm_filter = dsdpcm_fir_create();
    pipe->pcm_filter_name = dsdpipe_strdup(sa_basename(path));
    const int loaded = (pipe->pcm_filter && pipe->pcm_filter_name)
                           ? dsdpcm_fir_load(pipe->pcm_filter, path) : DSDPCM_ERR_ALLOC_FAILED;
    if (loaded != DSDPCM_OK) {
        const dsdpipe_error_t error = loaded == DSDPCM_ERR_ALLOC_FAILED
                                          ? DSDPIPE_ERROR_OUT_OF_MEMORY : DSDPIPE_ERROR_INVALID_ARG;
        dsdpipe_drop_pcm_filter(pipe);
        dsdpipe_set_error(pipe, error, "Cannot use the filter %s: %s", path,
                          dsdpcm_error_string(loaded));
        return error;
    }
    if (pipe->pcm_filter->decimation == DSDPCM_DECIMATION_AUTO) {
        pipe->pcm_filter->decimation = dsdpipe_choose_decimation(pipe->pcm_filter->count);
    }
    return DSDPIPE_OK;
}

int dsdpipe_set_replaygain(dsdpipe_t *pipe, bool enable)
{
    if (!pipe) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    pipe->replaygain = enable;
    return DSDPIPE_OK;
}

int dsdpipe_set_pcm_use_fp64(dsdpipe_t *pipe, bool use_fp64)
{
    if (!pipe) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    pipe->pcm_use_fp64 = use_fp64;
    return DSDPIPE_OK;
}

int dsdpipe_set_dsf_no_padding(dsdpipe_t *pipe, bool no_padding)
{
    if (!pipe) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    pipe->dsf_no_padding = no_padding;
    return DSDPIPE_OK;
}

int dsdpipe_set_id3_version(dsdpipe_t *pipe, int version)
{
    if (!pipe || (version != 3 && version != 4)) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    pipe->id3_version = version;
    return DSDPIPE_OK;
}

int dsdpipe_set_disc_log(dsdpipe_t *pipe, const char *path, const char *program)
{
    if (!pipe || (path && !program)) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }
    if (pipe->state == DSDPIPE_STATE_RUNNING) {
        dsdpipe_set_error(pipe, DSDPIPE_ERROR_ALREADY_RUNNING, NULL);
        return DSDPIPE_ERROR_ALREADY_RUNNING;
    }

    char *new_path = path ? dsdpipe_strdup(path) : NULL;
    char *new_program = path ? dsdpipe_strdup(program) : NULL;
    if (path && (!new_path || !new_program)) {
        sa_free(new_path);
        sa_free(new_program);
        dsdpipe_set_error(pipe, DSDPIPE_ERROR_OUT_OF_MEMORY, NULL);
        return DSDPIPE_ERROR_OUT_OF_MEMORY;
    }

    sa_free(pipe->disc_log_path);
    sa_free(pipe->disc_log_program);
    pipe->disc_log_path = new_path;
    pipe->disc_log_program = new_program;
    return DSDPIPE_OK;
}

int dsdpipe_set_track_filename_format(dsdpipe_t *pipe,
                                       dsdpipe_track_format_t format)
{
    if (!pipe) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    pipe->track_filename_format = format;
    sa_strlcpy(pipe->track_mask, dsdpipe_get_track_format_mask(format), sizeof(pipe->track_mask));
    return DSDPIPE_OK;
}

dsdpipe_track_format_t dsdpipe_get_track_filename_format(dsdpipe_t *pipe)
{
    if (!pipe) {
        return DSDPIPE_TRACK_NUM_TITLE;  /* Default */
    }

    return pipe->track_filename_format;
}

static int set_name_mask(dsdpipe_t *pipe, dsdpipe_name_type_t type, const char *mask,
                         char *pipe_mask, size_t size)
{
    if (dsdpipe_check_name_mask(type, mask, NULL, 0) != DSDPIPE_MASK_OK) {
        dsdpipe_set_error(pipe, DSDPIPE_ERROR_INVALID_ARG, "Invalid mask for the names of files: %s",
                          mask ? mask : "(none)");
        return DSDPIPE_ERROR_INVALID_ARG;
    }
    sa_strlcpy(pipe_mask, mask, size);
    return DSDPIPE_OK;
}

int dsdpipe_set_track_name_mask(dsdpipe_t *pipe, const char *mask)
{
    return pipe ? set_name_mask(pipe, DSDPIPE_NAME_TRACK, mask, pipe->track_mask,
                                sizeof(pipe->track_mask))
                : DSDPIPE_ERROR_INVALID_ARG;
}

int dsdpipe_set_edit_master_mask(dsdpipe_t *pipe, const char *mask)
{
    return pipe ? set_name_mask(pipe, DSDPIPE_NAME_EDIT_MASTER, mask, pipe->edit_master_mask,
                                sizeof(pipe->edit_master_mask))
                : DSDPIPE_ERROR_INVALID_ARG;
}

/*============================================================================
 * Progress
 *============================================================================*/

int dsdpipe_set_progress_callback(dsdpipe_t *pipe, dsdpipe_progress_cb callback,
                                   void *userdata)
{
    if (!pipe) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    pipe->progress_callback = callback;
    pipe->progress_userdata = userdata;
    return DSDPIPE_OK;
}

static int dsdpipe_report_progress(dsdpipe_t *pipe)
{
    if (!pipe->progress_callback) {
        return 0;
    }

    return pipe->progress_callback(&pipe->progress, pipe->progress_userdata);
}

static dsdpipe_activity_t *dsdpipe_add_activity(dsdpipe_t *pipe, dsdpipe_activity_type_t type)
{
    dsdpipe_activity_t *activity = &pipe->activities[pipe->progress.activity_count++];
    activity->type = type;
    return activity;
}

void dsdpipe_init_progress(dsdpipe_t *pipe)
{
    dsdpipe_progress_t *progress = &pipe->progress;

    memset(progress, 0, sizeof(*progress));
    progress->track_total = (uint8_t)pipe->tracks.count;
    progress->frame_rate = pipe->source.format.frame_rate;
    pipe->earlier_frames = 0;

    for (size_t i = 0; i < pipe->tracks.count; i++) {
        uint64_t frames = 0;
        pipe->source.ops->get_track_frames(pipe->source.ctx, pipe->tracks.tracks[i], &frames);
        progress->all_frames_total += frames;
    }

    memset(pipe->activities, 0, sizeof(pipe->activities));
    progress->activities = pipe->activities;
    pipe->source_activity = dsdpipe_add_activity(pipe, DSDPIPE_ACTIVITY_SOURCE);
    pipe->dst_activity = pipe->dst_decoder
                         ? dsdpipe_add_activity(pipe, DSDPIPE_ACTIVITY_DST_DECODE) : NULL;
    pipe->pcm_activity = pipe->dsd2pcm
                         ? dsdpipe_add_activity(pipe, DSDPIPE_ACTIVITY_PCM_CONVERT) : NULL;
    for (int i = 0; i < pipe->sink_count; i++) {
        dsdpipe_sink_t *sink = pipe->sinks[i];
        sink->activity = NULL;
        if (sink->stage != DSDPIPE_STAGE_NONE) {
            sink->activity = dsdpipe_add_activity(pipe, DSDPIPE_ACTIVITY_SINK);
            sink->activity->sink_type = sink->type;
        }
    }
}

/**
 * @brief Add the time since start_us to an activity
 */
static void dsdpipe_end_activity(dsdpipe_activity_t *activity, int64_t start_us, size_t frames)
{
    if (activity) {
        activity->busy_us += (uint64_t)(sa_gettime_relative() - start_us);
        activity->frames += frames;
    }
}

/*============================================================================
 * Cancellation
 *============================================================================*/

void dsdpipe_cancel(dsdpipe_t *pipe)
{
    if (pipe) {
        atomic_store(&pipe->cancelled, true);
    }
}

bool dsdpipe_is_cancelled(dsdpipe_t *pipe)
{
    return pipe ? atomic_load(&pipe->cancelled) : false;
}

/*============================================================================
 * Run Setup
 *============================================================================*/

/** Smallest frame queue. It holds several steps so that the reader stays ahead. */
#define DSDPIPE_MIN_QUEUE_CAPACITY 64

/**
 * @brief Name of a sink for error messages
 */
static const char *dsdpipe_sink_name(const dsdpipe_sink_t *sink)
{
    return sink->config.path ? sink->config.path : "stdout";
}

/**
 * @brief Format a sink receives
 */
static const dsdpipe_format_t *dsdpipe_sink_format(const dsdpipe_t *pipe,
                                                   const dsdpipe_sink_t *sink)
{
    if (sink->stage == DSDPIPE_STAGE_PCM) {
        return &pipe->dsd2pcm->output_format;
    }
    if (sink->stage != DSDPIPE_STAGE_SOURCE && pipe->dst_decoder) {
        return &pipe->dst_decoder->output_format;
    }
    return &pipe->source.format;
}

void dsdpipe_release_run(dsdpipe_t *pipe)
{
    dsdpipe_transform_destroy(pipe->dst_decoder);
    pipe->dst_decoder = NULL;
    dsdpipe_transform_destroy(pipe->dsd2pcm);
    pipe->dsd2pcm = NULL;

    if (pipe->dsd_pool) {
        sa_buffer_pool_uninit(&pipe->dsd_pool);
    }
    if (pipe->pcm_pool) {
        sa_buffer_pool_uninit(&pipe->pcm_pool);
    }
    dsdpipe_loudness_destroy(pipe->loudness);
    pipe->loudness = NULL;
}

static int dsdpipe_setup_dst_decoder(dsdpipe_t *pipe)
{
    const dsdpipe_format_t *source = &pipe->source.format;

    int result = dsdpipe_transform_dst_create(&pipe->dst_decoder);
    if (result == DSDPIPE_OK) {
        result = pipe->dst_decoder->ops->init(pipe->dst_decoder->ctx, source,
                                              &pipe->dst_decoder->output_format,
                                              &pipe->dst_decoder->batch_size);
    }
    if (result != DSDPIPE_OK) {
        dsdpipe_set_error(pipe, result, "Cannot decode DST with %u channels at %u Hz",
                          source->channel_count, source->sample_rate);
    }
    return result;
}

static int dsdpipe_setup_dsd2pcm(dsdpipe_t *pipe, int pcm_rate)
{
    const dsdpipe_format_t *dsd = pipe->dst_decoder ? &pipe->dst_decoder->output_format
                                                    : &pipe->source.format;

    int result = dsdpipe_transform_dsd2pcm_create(&pipe->dsd2pcm, pipe->pcm_quality,
                                                  pipe->pcm_use_fp64, pcm_rate,
                                                  pipe->pcm_filter);
    if (result == DSDPIPE_OK) {
        result = pipe->dsd2pcm->ops->init(pipe->dsd2pcm->ctx, dsd,
                                          &pipe->dsd2pcm->output_format,
                                          &pipe->dsd2pcm->batch_size);
    }
    if (result != DSDPIPE_OK) {
        if (pcm_rate != 0) {
            dsdpipe_set_error(pipe, result, "Cannot convert %u Hz DSD to %d Hz PCM",
                              dsd->sample_rate, pcm_rate);
        } else {
            dsdpipe_set_error(pipe, result, "Cannot convert %u Hz DSD to PCM",
                              dsd->sample_rate);
        }
        return result;
    }

    pipe->pcm_pool = sa_buffer_pool_init(
        dsdpipe_pcm_frame_bytes(&pipe->dsd2pcm->output_format), NULL);
    if (!pipe->pcm_pool) {
        dsdpipe_set_error(pipe, DSDPIPE_ERROR_OUT_OF_MEMORY, NULL);
        return DSDPIPE_ERROR_OUT_OF_MEMORY;
    }
    return DSDPIPE_OK;
}

int dsdpipe_setup_run(dsdpipe_t *pipe)
{
    const dsdpipe_format_t *source = &pipe->source.format;
    const bool source_is_dst = (source->type == DSDPIPE_FORMAT_DST);
    bool need_dsd = false;
    bool need_pcm = false;
    bool need_loudness = false;
    int pcm_rate = pipe->pcm_sample_rate;
    int result = DSDPIPE_OK;

    for (int i = 0; i < pipe->sink_count; i++) {
        dsdpipe_sink_t *sink = pipe->sinks[i];
        uint32_t caps = sink->ops->get_capabilities(sink->ctx);

        if (caps & DSDPIPE_SINK_CAP_PCM) {
            sink->stage = DSDPIPE_STAGE_PCM;
            need_pcm = true;
        } else if (source_is_dst && (caps & DSDPIPE_SINK_CAP_DST)) {
            sink->stage = DSDPIPE_STAGE_SOURCE;
        } else if (caps & DSDPIPE_SINK_CAP_DSD) {
            sink->stage = DSDPIPE_STAGE_DSD;
            need_dsd = true;
        } else {
            sink->stage = DSDPIPE_STAGE_NONE;
        }

        need_loudness |= pipe->replaygain && sink->ops->write_gains;

        /* There is one converter, so all PCM sinks share its rate */
        if (sink->type == DSDPIPE_SINK_WAV && sink->config.opts.wav.sample_rate != 0) {
            int rate = sink->config.opts.wav.sample_rate;
            if (pcm_rate != 0 && pcm_rate != rate) {
                dsdpipe_set_error(pipe, DSDPIPE_ERROR_INVALID_ARG,
                                  "Conflicting PCM sample rates %d and %d",
                                  pcm_rate, rate);
                return DSDPIPE_ERROR_INVALID_ARG;
            }
            pcm_rate = rate;
        }
    }

    pipe->dsd_pool = sa_buffer_pool_init(dsdpipe_dst_frame_capacity(source), NULL);
    if (!pipe->dsd_pool) {
        dsdpipe_set_error(pipe, DSDPIPE_ERROR_OUT_OF_MEMORY, NULL);
        return DSDPIPE_ERROR_OUT_OF_MEMORY;
    }

    if (source_is_dst && (need_dsd || need_pcm)) {
        result = dsdpipe_setup_dst_decoder(pipe);
    }
    if (result == DSDPIPE_OK && need_pcm) {
        result = dsdpipe_setup_dsd2pcm(pipe, pcm_rate);
    }
    if (result == DSDPIPE_OK && need_loudness) {
        pipe->loudness = dsdpipe_loudness_create(&pipe->dsd2pcm->output_format);
        if (!pipe->loudness) {
            result = DSDPIPE_ERROR_OUT_OF_MEMORY;
            dsdpipe_set_error(pipe, result, NULL);
        }
    }
    return result;
}

/**
 * @brief Create the directory of an output file
 *
 * Audio sinks create the directory they write to, but metadata can be the only output.
 */
static int dsdpipe_make_parent_dir(const char *path)
{
    char *dir = dsdpipe_strdup(path);
    int result = DSDPIPE_OK;

    if (!dir) {
        return DSDPIPE_ERROR_OUT_OF_MEMORY;
    }

    size_t length = strlen(dir);
    while (length > 0 && !sa_is_path_separator(dir[length - 1])) {
        length--;
    }
    dir[length] = '\0';

    if (length > 0 && sa_mkdir_p(dir, NULL, 0755) != 0) {
        result = DSDPIPE_ERROR_FILE_CREATE;
    }
    sa_free(dir);
    return result;
}

/**
 * @brief Open all sinks
 */
static int dsdpipe_open_sinks(dsdpipe_t *pipe, const dsdpipe_metadata_t *album_meta)
{
    for (int i = 0; i < pipe->sink_count; i++) {
        dsdpipe_sink_t *sink = pipe->sinks[i];

        /* Pass track selection count to DSDIFF edit master sink for ID3 renumbering */
        if (sink->type == DSDPIPE_SINK_DSDIFF_EDIT) {
            dsdpipe_sink_dsdiff_set_track_count(sink->ctx, (uint8_t)pipe->tracks.count);
        }
        if (sink->type == DSDPIPE_SINK_FLAC) {
            dsdpipe_sink_flac_expect_gains(sink->ctx, pipe->loudness != NULL);
        }

        /* A failed open can leave resources behind, so it counts as open for
         * dsdpipe_close_sinks() */
        sink->is_open = true;
        int result = DSDPIPE_OK;
        if (sink->config.path) {
            result = dsdpipe_make_parent_dir(sink->config.path);
        }
        if (result == DSDPIPE_OK) {
            result = sink->ops->open(sink->ctx, sink->config.path,
                                     dsdpipe_sink_format(pipe, sink), album_meta);
        }
        if (result != DSDPIPE_OK) {
            dsdpipe_set_error(pipe, DSDPIPE_ERROR_SINK_OPEN,
                              "Failed to open sink: %s", dsdpipe_sink_name(sink));
            return DSDPIPE_ERROR_SINK_OPEN;
        }
    }

    return DSDPIPE_OK;
}

/**
 * @brief Finalize all sinks and return the first error
 */
static int dsdpipe_finalize_sinks(dsdpipe_t *pipe, int result)
{
    for (int i = 0; i < pipe->sink_count; i++) {
        dsdpipe_sink_t *sink = pipe->sinks[i];
        int sink_result = sink->ops->finalize(sink->ctx);

        if (sink_result != DSDPIPE_OK && result == DSDPIPE_OK) {
            result = sink_result;
            dsdpipe_set_error(pipe, result, "Failed to finalize sink: %s",
                              dsdpipe_sink_name(sink));
        }
    }
    return result;
}

static void dsdpipe_close_sinks(dsdpipe_t *pipe)
{
    for (int i = 0; i < pipe->sink_count; i++) {
        dsdpipe_sink_t *sink = pipe->sinks[i];
        if (sink->is_open) {
            sink->ops->close(sink->ctx);
            sink->is_open = false;
        }
    }
}

/*============================================================================
 * Track Processing
 *============================================================================*/

/**
 * @brief Count the frames that are not around the track
 */
static size_t dsdpipe_count_track_frames(dsdpipe_buffer_t *const *source, size_t count)
{
    size_t frames = 0;
    for (size_t i = 0; i < count; i++) {
        frames += (source[i]->role == DSDPIPE_FRAME_TRACK);
    }
    return frames;
}

/**
 * @brief Write frames to the sinks that take their data from a stage
 */
static int dsdpipe_write_to_sinks(dsdpipe_t *pipe, dsdpipe_stage_t stage,
                                  dsdpipe_buffer_t *const *frames, size_t count)
{
    for (int i = 0; i < pipe->sink_count; i++) {
        dsdpipe_sink_t *sink = pipe->sinks[i];
        if (sink->stage != stage) {
            continue;
        }

        const int64_t start = sa_gettime_relative();
        for (size_t j = 0; j < count; j++) {
            if (frames[j]->size == 0) {
                continue;
            }
            if (sink->ops->write_frame(sink->ctx, frames[j]) != DSDPIPE_OK) {
                dsdpipe_set_error(pipe, DSDPIPE_ERROR_WRITE,
                                  "Write error to sink: %s", dsdpipe_sink_name(sink));
                return DSDPIPE_ERROR_WRITE;
            }
        }
        dsdpipe_end_activity(sink->activity, start, count);
    }

    return DSDPIPE_OK;
}

/**
 * @brief Run a batch through a transform into newly allocated buffers
 *
 * The caller releases the buffers in outputs, also on failure.
 */
static int dsdpipe_transform_frames(dsdpipe_t *pipe, dsdpipe_transform_t *transform,
                                    sa_buffer_pool_t *pool,
                                    dsdpipe_buffer_t *const *inputs,
                                    dsdpipe_buffer_t **outputs, size_t count)
{
    for (size_t i = 0; i < count; i++) {
        outputs[i] = dsdpipe_buffer_alloc(pool);
        if (!outputs[i]) {
            dsdpipe_set_error(pipe, DSDPIPE_ERROR_OUT_OF_MEMORY, NULL);
            return DSDPIPE_ERROR_OUT_OF_MEMORY;
        }
        outputs[i]->format = transform->output_format;
    }

    int result = transform->ops->process_batch(transform->ctx, inputs, outputs, count);
    if (result != DSDPIPE_OK) {
        dsdpipe_set_error(pipe, result, NULL);
    }
    return result;
}

/**
 * @brief Decode a batch of DST frames
 *
 * Damaged frames become silence, so that the audio behind them stays in place.
 * Those around the track are no damage of it. The caller releases the buffers
 * in decoded, also on failure.
 */
static int dsdpipe_decode_batch(dsdpipe_t *pipe, dsdpipe_buffer_t *const *source,
                                dsdpipe_buffer_t **decoded, size_t count)
{
    const int64_t start = sa_gettime_relative();
    int result = dsdpipe_transform_frames(pipe, pipe->dst_decoder, pipe->dsd_pool,
                                          source, decoded, count);
    dsdpipe_end_activity(pipe->dst_activity, start, dsdpipe_count_track_frames(source, count));
    if (result != DSDPIPE_OK) {
        return result;
    }

    size_t damaged = 0;
    uint64_t first = 0;
    uint64_t frame = pipe->progress.frames_done;
    for (size_t i = 0; i < count; i++) {
        const bool in_track = (source[i]->role == DSDPIPE_FRAME_TRACK);
        if (decoded[i]->size == 0) {
            decoded[i]->size = dsdpipe_dsd_frame_bytes(&decoded[i]->format);
            memset(decoded[i]->data, DSDPIPE_DSD_SILENCE, decoded[i]->size);
            if (in_track) {
                if (damaged++ == 0) {
                    first = frame;
                }
                dsdpipe_damage_add(&pipe->track_log->undecodable, frame);
            }
        }
        frame += in_track;
    }

    if (damaged > 0) {
        sa_log(NULL, SA_LOG_WARNING,
               "Track %u: %zu damaged DST frames replaced with silence, the first is frame %llu\n",
               pipe->progress.track_number, damaged, (unsigned long long)first);
    }
    return DSDPIPE_OK;
}

/**
 * @brief Set the volume of converted frames and write them
 */
static int dsdpipe_write_pcm(dsdpipe_t *pipe, dsdpipe_buffer_t *const *pcm, size_t count)
{
    const double gain = pow(10.0, pipe->pcm_volume / 20.0);
    const double lfe_gain = pow(10.0, pipe->pcm_lfe_volume / 20.0);

    for (size_t i = 0; i < count; i++) {
        if (pipe->pcm_lfe_volume != 0.0) {
            dsdpipe_pcm_amplify_lfe(pcm[i], lfe_gain);
        }
        dsdpipe_pcm_amplify(pcm[i], gain, &pipe->track_log->level);
        if (pipe->loudness && dsdpipe_loudness_add(pipe->loudness, pcm[i]) != DSDPIPE_OK) {
            dsdpipe_set_error(pipe, DSDPIPE_ERROR_OUT_OF_MEMORY, NULL);
            return DSDPIPE_ERROR_OUT_OF_MEMORY;
        }
    }
    return dsdpipe_write_to_sinks(pipe, DSDPIPE_STAGE_PCM, pcm, count);
}

/**
 * @brief Convert and write up to DSDPIPE_STEP_SIZE frames
 *
 * @param source Frames as read
 * @param dsd The same frames uncompressed, equal to source if no sink needs that
 */
static int dsdpipe_process_step(dsdpipe_t *pipe, dsdpipe_buffer_t *const *source,
                                dsdpipe_buffer_t *const *dsd, size_t count)
{
    int result = dsdpipe_write_to_sinks(pipe, DSDPIPE_STAGE_SOURCE, source, count);

    if (result == DSDPIPE_OK) {
        result = dsdpipe_write_to_sinks(pipe, DSDPIPE_STAGE_DSD, dsd, count);
    }
    if (result == DSDPIPE_OK && pipe->dsd2pcm) {
        dsdpipe_buffer_t *pcm[DSDPIPE_STEP_SIZE] = {NULL};
        const int64_t start = sa_gettime_relative();
        result = dsdpipe_transform_frames(pipe, pipe->dsd2pcm, pipe->pcm_pool,
                                          dsd, pcm, count);
        dsdpipe_end_activity(pipe->pcm_activity, start, count);
        if (result == DSDPIPE_OK) {
            result = dsdpipe_write_pcm(pipe, pcm, count);
        }
        dsdpipe_buffers_unref(pcm, count);
    }

    if (result == DSDPIPE_OK) {
        for (size_t i = 0; i < count; i++) {
            pipe->progress.bytes_read += source[i]->size;
            pipe->progress.bytes_written += dsd[i]->size;
        }
    }
    return result;
}

static int dsdpipe_start_pcm(dsdpipe_t *pipe, const dsdpipe_buffer_t *before)
{
    int result = pipe->dsd2pcm->ops->start_track(pipe->dsd2pcm->ctx, before);
    if (result != DSDPIPE_OK) {
        dsdpipe_set_error(pipe, result, NULL);
    }
    return result;
}

/**
 * @brief Write what the PCM converter still holds at the end of a track
 */
static int dsdpipe_end_pcm(dsdpipe_t *pipe, const dsdpipe_buffer_t *after)
{
    dsdpipe_buffer_t tail = {0};
    dsdpipe_buffer_t *const tails[] = {&tail};

    int result = pipe->dsd2pcm->ops->end_track(pipe->dsd2pcm->ctx, after, &tail);
    if (result != DSDPIPE_OK) {
        dsdpipe_set_error(pipe, result, NULL);
        return result;
    }
    return dsdpipe_write_pcm(pipe, tails, 1);
}

/**
 * @brief Update the progress after a step
 * @return false if the callback asks to stop
 */
static bool dsdpipe_advance_progress(dsdpipe_t *pipe, size_t frames)
{
    dsdpipe_progress_t *progress = &pipe->progress;

    progress->frames_done += frames;
    if (progress->frames_total > 0) {
        progress->track_percent =
            (float)progress->frames_done / (float)progress->frames_total * 100.0f;
        if (progress->track_percent > 100.0f) {
            progress->track_percent = 100.0f;
        }
    }
    if (progress->all_frames_total > 0) {
        /* A track with more frames than announced does not run into the next one */
        const uint64_t track_frames = (progress->frames_done < progress->frames_total)
                                      ? progress->frames_done : progress->frames_total;
        progress->all_frames_done = pipe->earlier_frames + track_frames;
        progress->total_percent = (float)((double)progress->all_frames_done /
                                          (double)progress->all_frames_total * 100.0);
    }

    return dsdpipe_report_progress(pipe) == 0;
}

int dsdpipe_process_batch(dsdpipe_t *pipe, dsdpipe_buffer_t *const *source,
                          dsdpipe_buffer_t **decoded, size_t count)
{
    dsdpipe_buffer_t *const *dsd = source;
    int result = DSDPIPE_OK;

    if (pipe->dst_decoder) {
        memset(decoded, 0, count * sizeof(*decoded));
        result = dsdpipe_decode_batch(pipe, source, decoded, count);
        dsd = decoded;
    }

    size_t done = 0;
    size_t end = count;
    if (result == DSDPIPE_OK && source[0]->role == DSDPIPE_FRAME_BEFORE) {
        result = dsdpipe_start_pcm(pipe, dsd[0]);
        done = 1;
    }
    if (source[count - 1]->role == DSDPIPE_FRAME_AFTER) {
        end--;
    }

    while (done < end && result == DSDPIPE_OK && !atomic_load(&pipe->cancelled)) {
        size_t step = end - done;
        if (step > DSDPIPE_STEP_SIZE) {
            step = DSDPIPE_STEP_SIZE;
        }

        result = dsdpipe_process_step(pipe, source + done, dsd + done, step);
        if (result == DSDPIPE_OK && !dsdpipe_advance_progress(pipe, step)) {
            dsdpipe_cancel(pipe);
        }
        done += step;
    }

    if (end < count && result == DSDPIPE_OK && !atomic_load(&pipe->cancelled)) {
        result = dsdpipe_end_pcm(pipe, dsd[end]);
    }

    if (pipe->dst_decoder) {
        dsdpipe_buffers_unref(decoded, count);
    }
    return result;
}

/**
 * @brief Move the audio of one track from the source to the sinks
 *
 * A reader thread fills a queue while this thread decodes, converts and
 * writes, so that I/O overlaps with the processing.
 */
static int dsdpipe_stream_track(dsdpipe_t *pipe, uint8_t track_number)
{
    const size_t batch_size = pipe->dst_decoder ? pipe->dst_decoder->batch_size
                                                : DSDPIPE_STEP_SIZE;
    const size_t capacity = (batch_size > DSDPIPE_MIN_QUEUE_CAPACITY)
                            ? batch_size : DSDPIPE_MIN_QUEUE_CAPACITY;

    dsdpipe_buffer_t **frames =
        (dsdpipe_buffer_t **)sa_calloc(2 * batch_size, sizeof(*frames));
    dsdpipe_frame_queue_t *queue = dsdpipe_frame_queue_create(capacity);
    dsdpipe_reader_thread_t *reader =
        (frames && queue) ? dsdpipe_reader_thread_create(pipe, queue, track_number) : NULL;
    if (!reader) {
        dsdpipe_frame_queue_destroy(queue);
        sa_free(frames);
        dsdpipe_set_error(pipe, DSDPIPE_ERROR_OUT_OF_MEMORY,
                          "Failed to start reader thread");
        return DSDPIPE_ERROR_OUT_OF_MEMORY;
    }

    int result = DSDPIPE_OK;
    while (result == DSDPIPE_OK && !atomic_load(&pipe->cancelled)) {
        const int64_t start = sa_gettime_relative();
        size_t count = dsdpipe_frame_queue_pop_batch(queue, frames, batch_size);
        dsdpipe_end_activity(pipe->source_activity, start,
                             dsdpipe_count_track_frames(frames, count));

        if (count == 0) {
            result = dsdpipe_reader_thread_get_error(reader);
            if (result != DSDPIPE_OK) {
                dsdpipe_set_error(pipe, result, "Failed to read track %u: %s",
                                  track_number, dsdpipe_error_string(result));
            }
            break;
        }

        result = dsdpipe_process_batch(pipe, frames, frames + batch_size, count);
        dsdpipe_buffers_unref(frames, count);
    }

    if (result == DSDPIPE_OK && atomic_load(&pipe->cancelled)) {
        result = DSDPIPE_ERROR_CANCELLED;
        dsdpipe_set_error(pipe, result, NULL);
    }
    /* Not a damaged spot but audio that is no DST */
    const uint64_t undecodable = pipe->track_log->undecodable.frames;
    if (result == DSDPIPE_OK && undecodable > 0 && undecodable == pipe->progress.frames_done) {
        result = DSDPIPE_ERROR_DST_DECODE;
        dsdpipe_set_error(pipe, result, "No frame of track %u can be decoded", track_number);
    }

    dsdpipe_reader_thread_destroy(reader);
    dsdpipe_frame_queue_destroy(queue);
    sa_free(frames);
    return result;
}

/**
 * @brief Warn if the current track is cut off in one of the outputs
 */
static void dsdpipe_warn_if_loud(const dsdpipe_t *pipe)
{
    const dsdpipe_pcm_level_t *level = &pipe->track_log->level;
    bool is_cut_off = false;

    for (int i = 0; i < pipe->sink_count; i++) {
        const dsdpipe_sink_t *sink = pipe->sinks[i];
        is_cut_off |= sink->type == DSDPIPE_SINK_FLAC ||
                      (sink->type == DSDPIPE_SINK_WAV && sink->config.opts.wav.bit_depth != 32);
    }
    if (is_cut_off && level->loud_samples > 0) {
        sa_log(NULL, SA_LOG_WARNING,
               "Track %u is too loud: %llu samples are cut off, the volume should be %.1f dB lower\n",
               pipe->track_log->track_number, (unsigned long long)level->loud_samples,
               ceil(dsdpipe_peak_db(level) * 10.0) / 10.0);
    }
}

static int dsdpipe_process_track(dsdpipe_t *pipe, dsdpipe_track_log_t *track_log)
{
    const uint8_t track_number = track_log->track_number;
    dsdpipe_metadata_t track_meta;
    dsdpipe_metadata_init(&track_meta);

    int result = dsdpipe_read_metadata(pipe, track_number, &track_meta);
    if (result != DSDPIPE_OK) {
        dsdpipe_set_error(pipe, result, "Track %u: %s", track_number,
                          dsdpipe_error_string(result));
        dsdpipe_metadata_free(&track_meta);
        return result;
    }

    pipe->progress.track_number = track_number;
    pipe->progress.track_title = track_meta.track_title;
    pipe->progress.track_percent = 0.0f;
    pipe->progress.frames_done = 0;
    pipe->progress.frames_total = 0;
    pipe->source.ops->get_track_frames(pipe->source.ctx, track_number,
                                       &pipe->progress.frames_total);
    pipe->track_log = track_log;
    track_log->started = true;
    track_log->frames_total = pipe->progress.frames_total;

    int started = 0;
    while (started < pipe->sink_count) {
        dsdpipe_sink_t *sink = pipe->sinks[started];
        result = sink->ops->track_start(sink->ctx, track_number, &track_meta);
        if (result != DSDPIPE_OK) {
            dsdpipe_set_error(pipe, result, "Failed to start track %u on sink: %s",
                              track_number, dsdpipe_sink_name(sink));
            break;
        }
        started++;
    }

    if (result == DSDPIPE_OK) {
        if (pipe->loudness) {
            dsdpipe_loudness_start_track(pipe->loudness);
        }
        result = dsdpipe_stream_track(pipe, track_number);
        dsdpipe_warn_if_loud(pipe);
        if (pipe->loudness) {
            track_log->loudness = dsdpipe_loudness_of_track(pipe->loudness);
        }
    }

    for (int i = 0; i < started; i++) {
        dsdpipe_sink_t *sink = pipe->sinks[i];
        const int64_t start = sa_gettime_relative();
        int sink_result = sink->ops->track_end(sink->ctx, track_number);
        dsdpipe_end_activity(sink->activity, start, 0);
        if (sink_result != DSDPIPE_OK && result == DSDPIPE_OK) {
            result = sink_result;
            dsdpipe_set_error(pipe, result, "Failed to finish track %u on sink: %s",
                              track_number, dsdpipe_sink_name(sink));
        }
    }

    track_log->frames_done = pipe->progress.frames_done;
    track_log->complete = (result == DSDPIPE_OK);
    pipe->earlier_frames += pipe->progress.frames_total;
    pipe->progress.track_title = NULL;
    dsdpipe_metadata_free(&track_meta);
    return result;
}

/**
 * @brief Give the loudness of all tracks to the sinks that write ReplayGain values
 */
static int dsdpipe_write_gains(dsdpipe_t *pipe)
{
    const size_t count = pipe->track_log_count;
    dsdpipe_gain_t *tracks = (dsdpipe_gain_t *)sa_calloc(count, sizeof(*tracks));
    dsdpipe_gain_t album = {.loudness = dsdpipe_loudness_of_album(pipe->loudness)};
    uint8_t source_tracks = 0;

    if (!tracks) {
        dsdpipe_set_error(pipe, DSDPIPE_ERROR_OUT_OF_MEMORY, NULL);
        return DSDPIPE_ERROR_OUT_OF_MEMORY;
    }
    for (size_t i = 0; i < count; i++) {
        tracks[i].loudness = pipe->track_logs[i].loudness;
        tracks[i].peak = pipe->track_logs[i].level.peak;
        album.peak = fmax(album.peak, tracks[i].peak);
    }

    /* A source with one track can be a part of an album, as DSF files are */
    pipe->source.ops->get_track_count(pipe->source.ctx, &source_tracks);
    const bool is_album = count > 1 && count == source_tracks;

    int result = DSDPIPE_OK;
    for (int i = 0; i < pipe->sink_count && result == DSDPIPE_OK; i++) {
        dsdpipe_sink_t *sink = pipe->sinks[i];
        if (sink->ops->write_gains) {
            result = sink->ops->write_gains(sink->ctx, tracks, count, is_album ? &album : NULL);
            if (result != DSDPIPE_OK) {
                dsdpipe_set_error(pipe, result, "Failed to write ReplayGain values to sink: %s",
                                  dsdpipe_sink_name(sink));
            }
        }
    }
    sa_free(tracks);
    return result;
}

/*============================================================================
 * Main Run Function
 *============================================================================*/

/**
 * @brief Process all selected tracks with the sinks open
 */
static int dsdpipe_run_tracks(dsdpipe_t *pipe, const dsdpipe_metadata_t *album_meta)
{
    int result = dsdpipe_open_sinks(pipe, album_meta);
    if (result != DSDPIPE_OK) {
        dsdpipe_close_sinks(pipe);
        return result;
    }

    dsdpipe_init_progress(pipe);

    for (size_t i = 0; i < pipe->tracks.count && result == DSDPIPE_OK; i++) {
        pipe->tracks.current_idx = i;
        result = dsdpipe_process_track(pipe, &pipe->track_logs[i]);
    }

    if (result == DSDPIPE_OK && pipe->loudness) {
        result = dsdpipe_write_gains(pipe);
    }

    /* After an error too, so that what was written stays readable */
    result = dsdpipe_finalize_sinks(pipe, result);
    dsdpipe_close_sinks(pipe);
    return result;
}

/**
 * @brief Make an empty result for every selected track
 */
static int dsdpipe_init_track_logs(dsdpipe_t *pipe)
{
    dsdpipe_drop_track_logs(pipe);
    pipe->track_logs =
        (dsdpipe_track_log_t *)sa_calloc(pipe->tracks.count, sizeof(*pipe->track_logs));
    if (!pipe->track_logs) {
        dsdpipe_set_error(pipe, DSDPIPE_ERROR_OUT_OF_MEMORY, NULL);
        return DSDPIPE_ERROR_OUT_OF_MEMORY;
    }

    pipe->track_log_count = pipe->tracks.count;
    for (size_t i = 0; i < pipe->tracks.count; i++) {
        pipe->track_logs[i].track_number = pipe->tracks.tracks[i];
    }
    return DSDPIPE_OK;
}

/**
 * @brief Write the disc log if there has to be one
 * @return The result of the run, or that of the log if the run succeeded
 */
static int dsdpipe_finish_disc_log(dsdpipe_t *pipe, const dsdpipe_metadata_t *album_meta,
                                   int result)
{
    if (!pipe->disc_log_path) {
        return result;
    }

    int log_result = dsdpipe_make_parent_dir(pipe->disc_log_path);
    if (log_result == DSDPIPE_OK) {
        log_result = dsdpipe_disc_log_write(pipe, album_meta, result);
    }
    if (log_result == DSDPIPE_OK) {
        return result;
    }

    if (result != DSDPIPE_OK) {
        sa_log(NULL, SA_LOG_WARNING, "Cannot write the disc log: %s\n", pipe->disc_log_path);
        return result;
    }
    dsdpipe_set_error(pipe, log_result, "Cannot write the disc log: %s", pipe->disc_log_path);
    return log_result;
}

/**
 * @brief Log what a run is going to do, when its transforms are there
 */
static void dsdpipe_log_start(const dsdpipe_t *pipe)
{
    sa_log(NULL, SA_LOG_VERBOSE, "Conversion of %zu tracks started, pauses %s\n",
           pipe->tracks.count, pipe->keep_pauses ? "kept" : "left out");
    if (pipe->dsd2pcm) {
        AVBPrint text;
        sa_bprint_init(&text, 0, SA_BPRINT_SIZE_AUTOMATIC);
        dsdpipe_describe_pcm(&text, pipe);
        sa_log(NULL, SA_LOG_VERBOSE, "PCM: %s, quality %d, ReplayGain %s\n", text.str,
               (int)pipe->pcm_quality, pipe->loudness ? "on" : "off");
    }
    for (int i = 0; i < pipe->sink_count; i++) {
        AVBPrint text;
        sa_bprint_init(&text, 0, SA_BPRINT_SIZE_AUTOMATIC);
        dsdpipe_describe_sink(&text, pipe, pipe->sinks[i]);
        sa_log(NULL, SA_LOG_VERBOSE, "Output: %s to %s\n", text.str,
               dsdpipe_sink_name(pipe->sinks[i]));
    }
}

int dsdpipe_run(dsdpipe_t *pipe)
{
    if (!pipe) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    if (pipe->state == DSDPIPE_STATE_RUNNING) {
        dsdpipe_set_error(pipe, DSDPIPE_ERROR_ALREADY_RUNNING, NULL);
        return DSDPIPE_ERROR_ALREADY_RUNNING;
    }

    if (pipe->source.type == DSDPIPE_SOURCE_NONE) {
        dsdpipe_set_error(pipe, DSDPIPE_ERROR_NO_SOURCE, NULL);
        return DSDPIPE_ERROR_NO_SOURCE;
    }

    if (pipe->sink_count == 0) {
        dsdpipe_set_error(pipe, DSDPIPE_ERROR_NO_SINKS, NULL);
        return DSDPIPE_ERROR_NO_SINKS;
    }

    if (atomic_load(&pipe->cancelled)) {
        dsdpipe_set_error(pipe, DSDPIPE_ERROR_CANCELLED, NULL);
        return DSDPIPE_ERROR_CANCELLED;
    }

    /* No selection means all tracks of whatever the source is at the time */
    const bool select_all = (pipe->tracks.count == 0);
    if (select_all) {
        int result = dsdpipe_select_all_tracks(pipe);
        if (result != DSDPIPE_OK) {
            return result;
        }
    }

    pipe->state = DSDPIPE_STATE_RUNNING;
    pipe->last_error = DSDPIPE_OK;
    pipe->error_message[0] = '\0';

    const int64_t start = sa_gettime_relative();
    dsdpipe_metadata_t album_meta;
    dsdpipe_metadata_init(&album_meta);

    int result = dsdpipe_init_track_logs(pipe);
    if (result == DSDPIPE_OK) {
        result = dsdpipe_setup_run(pipe);
    }
    if (result == DSDPIPE_OK) {
        dsdpipe_log_start(pipe);
        result = dsdpipe_read_metadata(pipe, 0, &album_meta);
        if (result != DSDPIPE_OK) {
            dsdpipe_set_error(pipe, result, "Failed to read album metadata");
        }
    }
    if (result == DSDPIPE_OK) {
        result = dsdpipe_run_tracks(pipe, &album_meta);
    }
    result = dsdpipe_finish_disc_log(pipe, &album_meta, result);
    sa_log(NULL, SA_LOG_VERBOSE, "Conversion ended after %.1f s: %s\n",
           (double)(sa_gettime_relative() - start) / 1000000.0,
           result == DSDPIPE_OK ? "finished" : pipe->error_message);

    dsdpipe_metadata_free(&album_meta);
    dsdpipe_release_run(pipe);
    if (select_all) {
        dsdpipe_track_selection_clear(&pipe->tracks);
    }

    pipe->state = (result == DSDPIPE_OK) ? DSDPIPE_STATE_FINISHED
                                          : DSDPIPE_STATE_ERROR;
    return result;
}

int dsdpipe_get_track_result(dsdpipe_t *pipe, uint8_t track_number,
                             dsdpipe_track_result_t *result)
{
    if (!pipe || !result) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }
    if (pipe->state == DSDPIPE_STATE_RUNNING) {
        return DSDPIPE_ERROR_ALREADY_RUNNING;
    }

    for (size_t i = 0; i < pipe->track_log_count; i++) {
        const dsdpipe_track_log_t *track = &pipe->track_logs[i];
        if (track->track_number == track_number) {
            result->is_complete = track->complete;
            result->frames_done = track->frames_done;
            result->frames_total = track->frames_total;
            result->unreadable_frames = track->unreadable.frames;
            result->undecodable_frames = track->undecodable.frames;
            result->loud_samples = track->level.loud_samples;
            result->peak = track->level.peak;
            return DSDPIPE_OK;
        }
    }
    return DSDPIPE_ERROR_TRACK_NOT_FOUND;
}

/*============================================================================
 * Metadata Functions
 *============================================================================*/

int dsdpipe_get_album_metadata(dsdpipe_t *pipe, dsdpipe_metadata_t *metadata)
{
    if (!pipe || !metadata) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    dsdpipe_metadata_init(metadata);
    if (pipe->source.type == DSDPIPE_SOURCE_NONE || !pipe->source.ops) {
        return DSDPIPE_ERROR_NO_SOURCE;
    }

    return dsdpipe_read_metadata(pipe, 0, metadata);
}

int dsdpipe_get_track_metadata(dsdpipe_t *pipe, uint8_t track_number,
                                dsdpipe_metadata_t *metadata)
{
    if (!pipe || !metadata) {
        return DSDPIPE_ERROR_INVALID_ARG;
    }

    dsdpipe_metadata_init(metadata);
    if (pipe->source.type == DSDPIPE_SOURCE_NONE || !pipe->source.ops) {
        return DSDPIPE_ERROR_NO_SOURCE;
    }

    if (track_number == 0) {
        return DSDPIPE_ERROR_TRACK_NOT_FOUND;
    }
    return dsdpipe_read_metadata(pipe, track_number, metadata);
}

/*============================================================================
 * Utility Functions
 *============================================================================*/

bool dsdpipe_has_flac_support(void)
{
#ifdef HAVE_LIBFLAC
    return true;
#else
    return false;
#endif
}

bool dsdpipe_has_wavpack_support(void)
{
#ifdef HAVE_LIBWAVPACK
    return true;
#else
    return false;
#endif
}

const char *dsdpipe_version_string(void)
{
    return DSDPIPE_VERSION_STRING;
}

int dsdpipe_version_int(void)
{
    return DSDPIPE_VERSION_INT;
}

/*============================================================================
 * Source/Sink Destroy Helpers
 *============================================================================*/

void dsdpipe_source_destroy(dsdpipe_source_t *source)
{
    if (!source) {
        return;
    }

    if (source->is_open && source->ops && source->ops->close) {
        source->ops->close(source->ctx);
    }

    if (source->ops && source->ops->destroy) {
        source->ops->destroy(source->ctx);
    }

    source->type = DSDPIPE_SOURCE_NONE;
    source->ops = NULL;
    source->ctx = NULL;
    source->is_open = false;
}

void dsdpipe_sink_destroy(dsdpipe_sink_t *sink)
{
    if (!sink) {
        return;
    }

    if (sink->is_open && sink->ops && sink->ops->close) {
        sink->ops->close(sink->ctx);
    }

    if (sink->ops && sink->ops->destroy) {
        sink->ops->destroy(sink->ctx);
    }

    if (sink->config.path) {
        sa_free(sink->config.path);
    }

    sa_free(sink);
}

void dsdpipe_transform_destroy(dsdpipe_transform_t *transform)
{
    if (!transform) {
        return;
    }

    if (transform->ops && transform->ops->destroy) {
        transform->ops->destroy(transform->ctx);
    }

    sa_free(transform);
}
