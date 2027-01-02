/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief Internal structures and functions for libdsdpipe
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

#ifndef LIBDSDPIPE_DSDPIPE_INTERNAL_H
#define LIBDSDPIPE_DSDPIPE_INTERNAL_H

#include <libdsdpipe/dsdpipe.h>
#include <libsautil/buffer.h>

#include <stdatomic.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

/*============================================================================
 * Constants
 *============================================================================*/

#define DSDPIPE_MAX_SINKS          16      /**< Maximum simultaneous sinks */
#define DSDPIPE_MAX_ACTIVITIES     (3 + DSDPIPE_MAX_SINKS) /**< Source, DST, PCM and sinks */
#define DSDPIPE_MAX_TRACKS         255     /**< Maximum tracks to select */
#define DSDPIPE_MAX_CHANNELS       6       /**< Maximum audio channels */
#define DSDPIPE_MAX_SAMPLE_RATE    49152000 /**< Highest DSD rate (1024 * 48 kHz) */
#define DSDPIPE_ERROR_MSG_SIZE     512     /**< Size of error message buffer */

/** Frames converted and written per step, about 0.2 s of audio. Each step ends
 * with a progress report and a check for cancellation. */
#define DSDPIPE_STEP_SIZE          16

/** DSD idle pattern, converts to digital silence */
#define DSDPIPE_DSD_SILENCE        0x69

/** Returned by a source's read_frame after the last frame of a track */
#define DSDPIPE_END_OF_TRACK       1

/*============================================================================
 * Internal Buffer Structure
 *============================================================================*/

/**
 * @brief Part that a frame has in the track that is read
 *
 * The PCM converter needs the audio around a track, no sink gets that.
 */
typedef enum dsdpipe_frame_role_e {
    DSDPIPE_FRAME_TRACK = 0,
    DSDPIPE_FRAME_BEFORE,           /**< The frame in front of the track */
    DSDPIPE_FRAME_AFTER             /**< The frame behind the track */
} dsdpipe_frame_role_t;

/**
 * @brief Internal buffer wrapper around sa_buffer_pool_t
 */
typedef struct dsdpipe_buffer_s {
    sa_buffer_ref_t *ref;           /**< Underlying pool buffer reference */
    uint8_t *data;                  /**< Pointer to audio data (== ref->data) */
    size_t size;                    /**< Size of valid data */
    size_t capacity;                /**< Total buffer capacity */
    dsdpipe_format_t format;       /**< Audio format of this buffer */
    dsdpipe_frame_role_t role;      /**< Set for frames of a source */
} dsdpipe_buffer_t;

/**
 * @brief Bytes of one uncompressed DSD frame, all channels
 */
static inline size_t dsdpipe_dsd_frame_bytes(const dsdpipe_format_t *format)
{
    return (size_t)(format->sample_rate / 8 / format->frame_rate) * format->channel_count;
}

/**
 * @brief Room for any DST frame: one that does not compress is stored as DSD
 *        behind a header byte
 */
static inline size_t dsdpipe_dst_frame_capacity(const dsdpipe_format_t *format)
{
    return dsdpipe_dsd_frame_bytes(format) + 1;
}

/**
 * @brief Bytes of one PCM frame, all channels
 */
static inline size_t dsdpipe_pcm_frame_bytes(const dsdpipe_format_t *format)
{
    return (size_t)(format->sample_rate / format->frame_rate) *
           format->channel_count * (format->bits_per_sample / 8);
}

/*============================================================================
 * Track Selection State
 *============================================================================*/

/**
 * @brief Track selection state
 */
typedef struct dsdpipe_track_selection_s {
    uint8_t *tracks;                /**< Array of selected track numbers (1-based) */
    size_t count;                   /**< Number of selected tracks */
    size_t capacity;                /**< Allocated capacity */
    size_t current_idx;             /**< Current index in tracks array */
} dsdpipe_track_selection_t;

/*============================================================================
 * Source Interface (Virtual)
 *============================================================================*/

/**
 * @brief Source operations interface
 */
typedef struct dsdpipe_source_ops_s {
    /**
     * @brief Open the source
     * @param ctx Source context
     * @param path Path to source file
     * @return DSDPIPE_OK on success
     */
    int (*open)(void *ctx, const char *path);

    /**
     * @brief Close the source
     * @param ctx Source context
     */
    void (*close)(void *ctx);

    /**
     * @brief Get number of tracks
     * @param ctx Source context
     * @param count Output track count
     * @return DSDPIPE_OK on success
     */
    int (*get_track_count)(void *ctx, uint8_t *count);

    /**
     * @brief Get audio format
     * @param ctx Source context
     * @param format Output format
     * @return DSDPIPE_OK on success
     */
    int (*get_format)(void *ctx, dsdpipe_format_t *format);

    /**
     * @brief Seek to track
     * @param ctx Source context
     * @param track_number Track number (1-based)
     * @return DSDPIPE_OK on success
     */
    int (*seek_track)(void *ctx, uint8_t track_number);

    /**
     * @brief Choose the frame of the current track that is read next
     * @param ctx Source context
     * @param frame Frames from the start of the track, at most its length
     * @return DSDPIPE_OK on success
     */
    int (*seek_frame)(void *ctx, uint64_t frame);

    /**
     * @brief Read next frame
     * @param ctx Source context
     * @param buffer Output buffer
     * @return DSDPIPE_OK on success, DSDPIPE_END_OF_TRACK after the last
     *         frame, or error code. Only the last frame of a track may be
     *         shorter than a full frame. An empty frame is one that is missing
     *         or damaged, and becomes silence.
     */
    int (*read_frame)(void *ctx, dsdpipe_buffer_t *buffer);

    /**
     * @brief Read the full frame in front of the track, or the one behind it
     * @param ctx Source context
     * @param role DSDPIPE_FRAME_BEFORE, between seek_track and read_frame, or
     *             DSDPIPE_FRAME_AFTER, after DSDPIPE_END_OF_TRACK
     * @param buffer Output buffer; empty if there is no audio or it cannot be read
     * @return DSDPIPE_OK, or an error that keeps the track from being read
     *
     * NULL for a source that has no audio outside its tracks.
     */
    int (*read_outside)(void *ctx, dsdpipe_frame_role_t role, dsdpipe_buffer_t *buffer);

    /**
     * @brief Get album metadata
     * @param ctx Source context
     * @param metadata Output metadata
     * @return DSDPIPE_OK on success
     */
    int (*get_album_metadata)(void *ctx, dsdpipe_metadata_t *metadata);

    /**
     * @brief Get track metadata
     * @param ctx Source context
     * @param track_number Track number (1-based)
     * @param metadata Output metadata
     * @return DSDPIPE_OK on success
     */
    int (*get_track_metadata)(void *ctx, uint8_t track_number,
                              dsdpipe_metadata_t *metadata);

    /**
     * @brief Get total frames for track
     * @param ctx Source context
     * @param track_number Track number (1-based)
     * @param frames Output frame count
     * @return DSDPIPE_OK on success
     */
    int (*get_track_frames)(void *ctx, uint8_t track_number, uint64_t *frames);

    /**
     * @brief Choose whether a track includes the pause after it
     * @param ctx Source context
     * @param keep_pauses Include the pauses
     *
     * NULL for a source without pauses.
     */
    void (*set_keep_pauses)(void *ctx, bool keep_pauses);

    /**
     * @brief Destroy source context
     * @param ctx Source context
     */
    void (*destroy)(void *ctx);
} dsdpipe_source_ops_t;

/**
 * @brief Source instance
 */
typedef struct dsdpipe_source_s {
    dsdpipe_source_type_t type;    /**< Source type */
    const dsdpipe_source_ops_t *ops; /**< Operations */
    void *ctx;                      /**< Implementation context */
    dsdpipe_format_t format;       /**< Cached format */
    bool is_open;                   /**< Open state */
} dsdpipe_source_t;

/*============================================================================
 * Sink Interface (Virtual)
 *============================================================================*/

/**
 * @brief Sink capabilities flags
 */
typedef enum dsdpipe_sink_caps_e {
    DSDPIPE_SINK_CAP_DSD           = (1 << 0),   /**< Accepts DSD data */
    DSDPIPE_SINK_CAP_DST           = (1 << 1),   /**< Accepts DST data */
    DSDPIPE_SINK_CAP_PCM           = (1 << 2),   /**< Accepts PCM data */
    DSDPIPE_SINK_CAP_METADATA      = (1 << 3),   /**< Supports metadata */
    DSDPIPE_SINK_CAP_MARKERS       = (1 << 4),   /**< Supports track markers */
    DSDPIPE_SINK_CAP_MULTI_TRACK   = (1 << 5)    /**< Single file, multiple tracks */
} dsdpipe_sink_caps_t;

/**
 * @brief Point in the pipeline a sink takes its data from
 */
typedef enum dsdpipe_stage_e {
    DSDPIPE_STAGE_NONE = 0,        /**< Metadata only */
    DSDPIPE_STAGE_SOURCE,          /**< DST frames as read */
    DSDPIPE_STAGE_DSD,             /**< Uncompressed DSD */
    DSDPIPE_STAGE_PCM              /**< Converted PCM */
} dsdpipe_stage_t;

/**
 * @brief Loudness and peak of a track or an album
 */
typedef struct dsdpipe_gain_s {
    double loudness;                /**< In LUFS, -INFINITY for silence */
    double peak;                    /**< 1.0 is full scale */
} dsdpipe_gain_t;

/**
 * @brief Sink operations interface
 *
 * open may fail halfway and close may be called more than once, so close has
 * to release whatever is present.
 */
typedef struct dsdpipe_sink_ops_s {
    /**
     * @brief Open sink for writing
     * @param ctx Sink context
     * @param path Output path
     * @param format Audio format
     * @param metadata Album metadata (may be NULL)
     * @return DSDPIPE_OK on success
     */
    int (*open)(void *ctx, const char *path, const dsdpipe_format_t *format,
                const dsdpipe_metadata_t *metadata);

    /**
     * @brief Close sink
     * @param ctx Sink context
     */
    void (*close)(void *ctx);

    /**
     * @brief Called at track start
     * @param ctx Sink context
     * @param track_number Track number (1-based)
     * @param metadata Track metadata (may be NULL)
     * @return DSDPIPE_OK on success
     */
    int (*track_start)(void *ctx, uint8_t track_number,
                       const dsdpipe_metadata_t *metadata);

    /**
     * @brief Called at track end
     * @param ctx Sink context
     * @param track_number Track number (1-based)
     * @return DSDPIPE_OK on success
     */
    int (*track_end)(void *ctx, uint8_t track_number);

    /**
     * @brief Write audio frame
     * @param ctx Sink context
     * @param buffer Buffer to write
     * @return DSDPIPE_OK on success
     */
    int (*write_frame)(void *ctx, const dsdpipe_buffer_t *buffer);

    /**
     * @brief Add ReplayGain values to the files of all tracks, after the last one
     * @param ctx Sink context
     * @param tracks One entry for each track_start, in the same order
     * @param count Number of tracks
     * @param album Values of the album, or NULL
     * @return DSDPIPE_OK on success
     *
     * NULL for a sink that has no such values.
     */
    int (*write_gains)(void *ctx, const dsdpipe_gain_t *tracks, size_t count,
                       const dsdpipe_gain_t *album);

    /**
     * @brief Finalize output (flush, update headers)
     * @param ctx Sink context
     * @return DSDPIPE_OK on success
     */
    int (*finalize)(void *ctx);

    /**
     * @brief Get sink capabilities
     * @param ctx Sink context
     * @return Capability flags
     */
    uint32_t (*get_capabilities)(void *ctx);

    /**
     * @brief Destroy sink context
     * @param ctx Sink context
     */
    void (*destroy)(void *ctx);
} dsdpipe_sink_ops_t;

/**
 * @brief How a sink names its files
 */
typedef struct dsdpipe_sink_names_s {
    dsdpipe_name_type_t type;       /**< Track or edit master */
    char mask[DSDPIPE_MAX_NAME_MASK + 1];
    const char *area;               /**< Static string, or NULL */
} dsdpipe_sink_names_t;

/**
 * @brief Path of a file of a sink
 *
 * @param folder   Folder of the file, or NULL for only its name
 * @param metadata Of the track, or of the album for an edit master; NULL if unknown
 * @return Path to free with sa_free(), or NULL if memory runs out
 */
char *dsdpipe_make_sink_path(const char *folder, const dsdpipe_sink_names_t *names,
                             const dsdpipe_metadata_t *metadata, const char *extension);

/** @brief Mask that gives the names of a format */
const char *dsdpipe_get_track_format_mask(dsdpipe_track_format_t format);

/**
 * @brief Sink configuration
 */
typedef struct dsdpipe_sink_config_s {
    dsdpipe_sink_type_t type;      /**< Sink type */
    char *path;                     /**< Output path (NULL = stdout) */
    dsdpipe_sink_names_t names;     /**< Of the files */
    union {
        struct {
            int id3_version;        /**< Of the ID3 tags, 0 for none */
            bool no_padding;        /**< See dsdpipe_set_dsf_no_padding() */
        } dsf;
        struct {
            bool write_dst;         /**< Keep DST compression */
            bool edit_master;       /**< Create edit master */
            int id3_version;        /**< Of the ID3 tags, 0 for none */
        } dsdiff;
        struct {
            int bit_depth;          /**< PCM bit depth */
            int sample_rate;        /**< Output sample rate (0 = default) */
        } wav;
        struct {
            int bit_depth;          /**< PCM bit depth */
            int compression;        /**< FLAC compression level */
        } flac;
        struct {
            dsdpipe_wavpack_audio_t audio;
        } wavpack;
    } opts;
} dsdpipe_sink_config_t;

/**
 * @brief Sink instance
 */
typedef struct dsdpipe_sink_s {
    dsdpipe_sink_type_t type;      /**< Sink type */
    const dsdpipe_sink_ops_t *ops; /**< Operations */
    void *ctx;                      /**< Implementation context */
    dsdpipe_sink_config_t config;  /**< Configuration */
    dsdpipe_stage_t stage;         /**< Input, chosen when a run starts */
    dsdpipe_activity_t *activity;  /**< Time spent during a run, NULL without audio input */
    bool is_open;                   /**< Open state */
} dsdpipe_sink_t;

/*============================================================================
 * Transform Interface (Virtual)
 *============================================================================*/

/**
 * @brief Transform operations interface
 */
typedef struct dsdpipe_transform_ops_s {
    /**
     * @brief Initialize transform
     * @param ctx Transform context
     * @param input_format Input audio format
     * @param output_format Output format (filled by transform)
     * @param batch_size Most frames per process_batch call, and the number that
     *                   gives the best throughput (filled by transform)
     * @return DSDPIPE_OK on success
     */
    int (*init)(void *ctx, const dsdpipe_format_t *input_format,
                dsdpipe_format_t *output_format, size_t *batch_size);

    /**
     * @brief Process up to batch_size frames
     * @param ctx Transform context
     * @param inputs Input buffers
     * @param outputs Output buffers, one per input; the transform sets size,
     *                to 0 for a frame that is too damaged to process
     * @param count Number of frames
     * @return DSDPIPE_OK on success
     */
    int (*process_batch)(void *ctx, dsdpipe_buffer_t *const *inputs,
                         dsdpipe_buffer_t *const *outputs, size_t count);

    /**
     * @brief Begin a track (NULL if the transform works on single frames)
     * @param ctx Transform context
     * @param before The frame in front of the track
     * @return DSDPIPE_OK on success
     */
    int (*start_track)(void *ctx, const dsdpipe_buffer_t *before);

    /**
     * @brief Emit what is left at the end of a track (NULL like start_track)
     * @param ctx Transform context
     * @param after The frame behind the track
     * @param output Receives data that is valid until the next call; size is 0
     *               if nothing is left
     * @return DSDPIPE_OK on success
     */
    int (*end_track)(void *ctx, const dsdpipe_buffer_t *after, dsdpipe_buffer_t *output);

    /**
     * @brief Destroy transform context
     * @param ctx Transform context
     */
    void (*destroy)(void *ctx);
} dsdpipe_transform_ops_t;

/**
 * @brief Transform instance
 */
typedef struct dsdpipe_transform_s {
    const dsdpipe_transform_ops_t *ops; /**< Operations */
    void *ctx;                      /**< Implementation context */
    dsdpipe_format_t output_format; /**< Output format */
    size_t batch_size;              /**< Most frames per process_batch call */
} dsdpipe_transform_t;

/*============================================================================
 * Main Pipeline Structure
 *============================================================================*/

/**
 * @brief Pipeline state enumeration
 */
typedef enum dsdpipe_state_e {
    DSDPIPE_STATE_CREATED = 0,     /**< Just created */
    DSDPIPE_STATE_CONFIGURED,      /**< Configured with source and sinks */
    DSDPIPE_STATE_RUNNING,         /**< Currently running */
    DSDPIPE_STATE_FINISHED,        /**< Finished successfully */
    DSDPIPE_STATE_ERROR            /**< Finished with error */
} dsdpipe_state_t;

/** State of playback, see play.c */
typedef struct dsdpipe_play_s dsdpipe_play_t;

/**
 * @brief Main pipeline structure
 */
struct dsdpipe_s {
    /* State */
    dsdpipe_state_t state;         /**< Current state */
    atomic_bool cancelled;         /**< Set from any thread or a signal handler */
    atomic_bool reader_stopped;    /**< Ends the reader thread, also after an error of a sink */

    /* Error handling */
    dsdpipe_error_t last_error;    /**< Last error code */
    char error_message[DSDPIPE_ERROR_MSG_SIZE]; /**< Last error message */

    /* Source */
    dsdpipe_source_t source;       /**< Input source */

    bool keep_pauses;               /**< Applied to every source that is opened */
    char *source_path;
    bool source_has_folder;         /**< Whether there can be files next to the source */
    dsdpipe_picture_t cover;        /**< From a file next to the source */
    bool cover_searched;            /**< Whether that file has been looked for */

    /* Track selection */
    dsdpipe_track_selection_t tracks; /**< Selected tracks */

    /* Sinks */
    dsdpipe_sink_t *sinks[DSDPIPE_MAX_SINKS]; /**< Output sinks */
    int sink_count;                 /**< Number of configured sinks */

    /* Transforms and pools, present only during a run */
    dsdpipe_transform_t *dst_decoder;   /**< DST decoder (auto-inserted) */
    dsdpipe_transform_t *dsd2pcm;       /**< DSD-to-PCM converter (auto-inserted) */
    sa_buffer_pool_t *dsd_pool;     /**< Pool for DSD/DST buffers */
    sa_buffer_pool_t *pcm_pool;     /**< Pool for PCM buffers */

    dsdpipe_play_t *play;           /**< Present during playback, which is a run without an end */

    /* Conversion settings */
    dsdpipe_pcm_quality_t pcm_quality;  /**< PCM conversion quality */
    bool pcm_use_fp64;              /**< Use double precision for PCM */
    int pcm_sample_rate;            /**< Rate of all PCM sinks, 0 = not set */
    double pcm_volume;              /**< In dB */
    double pcm_lfe_volume;          /**< In dB, on top of pcm_volume */
    struct dsdpcm_fir_s *pcm_filter; /**< NULL for the built-in filters */
    char *pcm_filter_name;          /**< Its file name, without the folder */
    bool replaygain;                /**< Write ReplayGain values into FLAC files */
    struct dsdpipe_loudness_s *loudness; /**< Present during a run that needs it */

    /* Filename generation settings */
    dsdpipe_track_format_t track_filename_format;  /**< The last one that was set */
    char track_mask[DSDPIPE_MAX_NAME_MASK + 1];
    char edit_master_mask[DSDPIPE_MAX_NAME_MASK + 1];

    bool dsf_no_padding;            /**< Applied to every DSF sink that is added */
    int id3_version;                /**< Applied to every sink with ID3 tags that is added */

    /* Progress */
    dsdpipe_progress_cb progress_callback; /**< Progress callback */
    void *progress_userdata;        /**< Progress callback userdata */
    dsdpipe_progress_t progress;   /**< Current progress state */
    uint64_t earlier_frames;        /**< Length of the tracks before the current one */

    /* Results of the last run, one entry per selected track */
    struct dsdpipe_track_log_s *track_logs;
    size_t track_log_count;
    struct dsdpipe_track_log_s *track_log;  /**< Current track */
    char *disc_log_path;            /**< NULL for no disc log */
    char *disc_log_program;

    /* Activities, in progress.activities */
    dsdpipe_activity_t activities[DSDPIPE_MAX_ACTIVITIES];
    dsdpipe_activity_t *source_activity;
    dsdpipe_activity_t *dst_activity;   /**< NULL without DST decoder */
    dsdpipe_activity_t *pcm_activity;   /**< NULL without PCM converter */
};

/*============================================================================
 * Internal Helper Functions
 *============================================================================*/

/**
 * @brief Set error message
 */
void dsdpipe_set_error(dsdpipe_t *pipe, dsdpipe_error_t error,
                        const char *format, ...);

/**
 * @brief Close a file that was written to
 * @return DSDPIPE_ERROR_FILE_WRITE if any write to it failed
 */
int dsdpipe_close_written_file(FILE *file);

/**
 * @brief Keep the first error of several steps that are all taken
 */
static inline void dsdpipe_keep_error(int *result, int step)
{
    if (*result == DSDPIPE_OK) {
        *result = step;
    }
}

/**
 * @brief Allocate a buffer from a pool
 */
dsdpipe_buffer_t *dsdpipe_buffer_alloc(sa_buffer_pool_t *pool);

/**
 * @brief Decrement buffer reference count (returns to pool when zero)
 */
void dsdpipe_buffer_unref(dsdpipe_buffer_t *buffer);

/** Entries can be NULL */
void dsdpipe_buffers_unref(dsdpipe_buffer_t *const *buffers, size_t count);

/*============================================================================
 * Steps of a Run
 *============================================================================*/

/**
 * @brief Choose where each sink taps the pipeline and create what that needs
 */
int dsdpipe_setup_run(dsdpipe_t *pipe);

/**
 * @brief Start the progress of a run, after its transforms and sinks were set up
 */
void dsdpipe_init_progress(dsdpipe_t *pipe);

/**
 * @brief Decode a batch if needed and take it to the sinks in steps
 *
 * The frames around the track only go to the PCM converter. Needs a track_log.
 *
 * @param source Frames as read; those around the track are the first and the last
 * @param decoded Room for count buffers
 */
int dsdpipe_process_batch(dsdpipe_t *pipe, dsdpipe_buffer_t *const *source,
                          dsdpipe_buffer_t **decoded, size_t count);

/**
 * @brief Release the transforms and pools of a run
 */
void dsdpipe_release_run(dsdpipe_t *pipe);

/*============================================================================
 * Track Selection Functions
 *============================================================================*/

/**
 * @brief Initialize track selection
 */
int dsdpipe_track_selection_init(dsdpipe_track_selection_t *sel);

/**
 * @brief Free track selection
 */
void dsdpipe_track_selection_free(dsdpipe_track_selection_t *sel);

/**
 * @brief Clear track selection
 */
void dsdpipe_track_selection_clear(dsdpipe_track_selection_t *sel);

/**
 * @brief Add a track to selection
 */
int dsdpipe_track_selection_add(dsdpipe_track_selection_t *sel, uint8_t track);

/**
 * @brief Parse track selection string
 *
 * @param sel Track selection to populate
 * @param str Selection string ("all", "1,2,3", "1-5", "1-3,5,7-9")
 * @param max_track Maximum valid track number
 * @return DSDPIPE_OK on success
 */
int dsdpipe_track_selection_parse(dsdpipe_track_selection_t *sel,
                                   const char *str, uint8_t max_track);

/*============================================================================
 * Source Factory Functions
 *============================================================================*/

/**
 * @brief Create SACD source
 * @param input Read instead of the path that is opened, or NULL; opening the source closes it
 *              on failure
 */
int dsdpipe_source_sacd_create(dsdpipe_source_t *source, struct sacd_input_s *input,
                                dsdpipe_channel_type_t channel_type);

/**
 * @brief Create DSDIFF source
 */
int dsdpipe_source_dsdiff_create(dsdpipe_source_t *source);

/**
 * @brief Create DSF source
 */
int dsdpipe_source_dsf_create(dsdpipe_source_t *source);

/**
 * @brief Destroy source (calls ops->destroy if set)
 */
void dsdpipe_source_destroy(dsdpipe_source_t *source);

/*============================================================================
 * Sink Factory Functions
 *============================================================================*/

/**
 * @brief Create DSF sink
 */
int dsdpipe_sink_dsf_create(dsdpipe_sink_t **sink,
                             const dsdpipe_sink_config_t *config);

/**
 * @brief Create DSDIFF sink
 */
int dsdpipe_sink_dsdiff_create(dsdpipe_sink_t **sink,
                                const dsdpipe_sink_config_t *config);

/**
 * @brief Set track selection count for DSDIFF edit master sink
 * @param ctx DSDIFF sink context
 * @param track_count Number of tracks in the selection (for ID3 renumbering)
 */
void dsdpipe_sink_dsdiff_set_track_count(void *ctx, uint8_t track_count);

/**
 * @brief Create WAV sink
 */
int dsdpipe_sink_wav_create(dsdpipe_sink_t **sink,
                             const dsdpipe_sink_config_t *config);

/**
 * @brief Create FLAC sink
 */
int dsdpipe_sink_flac_create(dsdpipe_sink_t **sink,
                              const dsdpipe_sink_config_t *config);

/**
 * @brief Tell a FLAC sink before it is opened whether write_gains will be called
 */
void dsdpipe_sink_flac_expect_gains(void *ctx, bool expect);

/**
 * @brief Create WavPack sink
 */
int dsdpipe_sink_wavpack_create(dsdpipe_sink_t **sink,
                                 const dsdpipe_sink_config_t *config);

/**
 * @brief Create Print (text metadata) sink
 */
int dsdpipe_sink_print_create(dsdpipe_sink_t *sink);

/**
 * @brief Create XML metadata sink
 */
int dsdpipe_sink_xml_create(dsdpipe_sink_t *sink);

/**
 * @brief Create CUE sheet sink
 *
 * @param audio_filename  File with all tracks, or NULL
 * @param track_extension Extension of the files with one track each, or NULL
 * @param names           Of the files with one track each
 */
int dsdpipe_sink_cue_create(dsdpipe_sink_t *sink, const char *audio_filename,
                            const char *track_extension, const dsdpipe_sink_names_t *names);

/**
 * @brief Create ID3 tag file sink
 */
int dsdpipe_sink_id3_create(dsdpipe_sink_t *sink, bool per_track,
                            const dsdpipe_sink_names_t *names, int version);

/**
 * @brief As dsdpipe_id3_render(), with a choice of the version
 * @param version 3 for ID3v2.3 or 4 for ID3v2.4
 */
int dsdpipe_id3_render_version(const dsdpipe_metadata_t *metadata, uint8_t track_number,
                               int version, uint8_t **out_data, size_t *out_size);

/**
 * @brief Destroy sink (may be NULL)
 */
void dsdpipe_sink_destroy(dsdpipe_sink_t *sink);

/*============================================================================
 * Transform Factory Functions
 *============================================================================*/

/**
 * @brief Create DST decoder transform
 */
int dsdpipe_transform_dst_create(dsdpipe_transform_t **transform);

/**
 * @brief Create DSD-to-PCM converter transform
 *
 * @param filter Used instead of the filter of the quality, or NULL; has to exist as long as
 *               the transform
 */
int dsdpipe_transform_dsd2pcm_create(dsdpipe_transform_t **transform,
                                      dsdpipe_pcm_quality_t quality,
                                      bool use_fp64,
                                      int pcm_sample_rate,
                                      const struct dsdpcm_fir_s *filter);

/**
 * @brief Destroy transform (may be NULL)
 */
void dsdpipe_transform_destroy(dsdpipe_transform_t *transform);

/*============================================================================
 * Metadata Helper Functions
 *============================================================================*/

/**
 * @brief Duplicate a string (returns NULL if src is NULL)
 */
char *dsdpipe_strdup(const char *src);

/**
 * @brief Set a metadata string field (frees old value)
 *
 * All fields are UTF-8. DSDIFF files and tags can hold text that is not; it is taken as Latin-1.
 */
int dsdpipe_metadata_set_string(char **field, const char *value);

/**
 * @brief MIME type of a picture from its first bytes, NULL if it is not JPEG or PNG
 */
const char *dsdpipe_picture_type(const uint8_t *data, size_t size);

/**
 * @brief Make picture refer to the same data as src, or release it if src has none
 */
int dsdpipe_picture_share(dsdpipe_picture_t *picture, const dsdpipe_picture_t *src);

bool dsdpipe_picture_equal(const dsdpipe_picture_t *a, const dsdpipe_picture_t *b);

/**
 * @brief Read the cover from an image file next to a source
 * @param metadata Receives the picture; stays as it is if there is none that can be used
 * @return DSDPIPE_OK, also without a cover, or DSDPIPE_ERROR_OUT_OF_MEMORY
 */
int dsdpipe_cover_file_read(const char *source_path, dsdpipe_metadata_t *metadata);

/**
 * @brief Number of a track for file names and tags
 * @param track_number Number in the source, for a track without one in its metadata
 */
static inline uint8_t dsdpipe_number_in_album(const dsdpipe_metadata_t *metadata,
                                              uint8_t track_number)
{
    return metadata && metadata->track_number > 0 ? metadata->track_number : track_number;
}

/**
 * @brief Set a metadata string as one of several steps that are all taken
 */
static inline void dsdpipe_copy_string(int *result, char **field, const char *value)
{
    dsdpipe_keep_error(result, dsdpipe_metadata_set_string(field, value));
}

#ifdef __cplusplus
}
#endif

#endif /* LIBDSDPIPE_DSDPIPE_INTERNAL_H */
