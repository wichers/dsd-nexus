/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief DSD Audio Pipeline Library - Main Public API
 * libdsdpipe provides a simple pipeline for processing DSD audio with:
 * - Multiple source types (SACD ISO, DSDIFF, DSF)
 * - Multiple sink types (WAV, FLAC, DSDIFF, DSF)
 * - Transparent transformations (DST decoding, DSD-to-PCM conversion)
 * - Reference-counted buffer management for multi-sink scenarios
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

#ifndef LIBDSDPIPE_DSDPIPE_H
#define LIBDSDPIPE_DSDPIPE_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <libdsdpipe/dsdpipe_export.h>

/*============================================================================
 * Forward Declarations
 *============================================================================*/

/* Opaque type for flexible metadata tag storage (see metadata_tags.h) */
typedef struct metadata_tags_s metadata_tags_t;

/*============================================================================
 * Version Information
 *============================================================================*/

#include <libdsdpipe/version.h>

struct sacd_input_s;    /* sacd_input_t of <libsacd/sacd.h> */

/*============================================================================
 * Error Codes
 *============================================================================*/

/**
 * @brief Error codes returned by libdsdpipe functions
 */
typedef enum dsdpipe_error_e {
    DSDPIPE_OK                     =  0,   /**< Success */
    DSDPIPE_ERROR_INVALID_ARG      = -1,   /**< Invalid argument */
    DSDPIPE_ERROR_OUT_OF_MEMORY    = -2,   /**< Memory allocation failed */
    DSDPIPE_ERROR_NOT_CONFIGURED   = -3,   /**< Pipeline not fully configured */
    DSDPIPE_ERROR_ALREADY_RUNNING  = -4,   /**< Pipeline already running */
    DSDPIPE_ERROR_SOURCE_OPEN      = -5,   /**< Failed to open source */
    DSDPIPE_ERROR_SINK_OPEN        = -6,   /**< Failed to open sink */
    DSDPIPE_ERROR_READ             = -7,   /**< Read error from source */
    DSDPIPE_ERROR_WRITE            = -8,   /**< Write error to sink */
    DSDPIPE_ERROR_DST_DECODE       = -9,   /**< DST decoding error */
    DSDPIPE_ERROR_PCM_CONVERT      = -10,  /**< DSD-to-PCM conversion error */
    DSDPIPE_ERROR_CANCELLED        = -11,  /**< Operation cancelled by user */
    DSDPIPE_ERROR_NO_SOURCE        = -12,  /**< No source configured */
    DSDPIPE_ERROR_NO_SINKS         = -13,  /**< No sinks configured */
    DSDPIPE_ERROR_TRACK_NOT_FOUND  = -14,  /**< Requested track not found */
    DSDPIPE_ERROR_UNSUPPORTED      = -15,  /**< Unsupported operation */
    DSDPIPE_ERROR_INTERNAL         = -16,  /**< Internal error */
    DSDPIPE_ERROR_FLAC_UNAVAILABLE = -17,  /**< FLAC support not compiled in */
    DSDPIPE_ERROR_INVALID_TRACK_SPEC = -18, /**< Invalid track specification string */
    DSDPIPE_ERROR_PATH_TOO_LONG    = -19,  /**< Output path exceeds maximum length */
    DSDPIPE_ERROR_FILE_CREATE      = -20,  /**< Failed to create output file */
    DSDPIPE_ERROR_FILE_WRITE       = -21,  /**< Failed to write to output file */
    DSDPIPE_ERROR_INVALID_STATE    = -22,  /**< Invalid operation for current state */
    DSDPIPE_ERROR_WAVPACK_UNAVAILABLE = -23 /**< WavPack support not compiled in */
} dsdpipe_error_t;

/*============================================================================
 * Audio Format Types
 *============================================================================*/

/**
 * @brief Audio data format types
 */
typedef enum dsdpipe_audio_format_e {
    DSDPIPE_FORMAT_UNKNOWN = 0,    /**< Unknown format */
    DSDPIPE_FORMAT_DSD_RAW,        /**< Raw DSD (byte-interleaved, MSB first) */
    DSDPIPE_FORMAT_DST,            /**< DST compressed DSD */
    DSDPIPE_FORMAT_PCM_INT16,      /**< 16-bit signed integer PCM */
    DSDPIPE_FORMAT_PCM_INT24,      /**< 24-bit signed integer PCM */
    DSDPIPE_FORMAT_PCM_INT32,      /**< 32-bit signed integer PCM */
    DSDPIPE_FORMAT_PCM_FLOAT32,    /**< 32-bit float PCM */
    DSDPIPE_FORMAT_PCM_FLOAT64     /**< 64-bit float PCM */
} dsdpipe_audio_format_t;

/**
 * @brief Source type enumeration
 */
typedef enum dsdpipe_source_type_e {
    DSDPIPE_SOURCE_NONE = 0,       /**< No source configured */
    DSDPIPE_SOURCE_SACD,           /**< SACD ISO image via libsacd */
    DSDPIPE_SOURCE_DSDIFF,         /**< DSDIFF file via libdsdiff */
    DSDPIPE_SOURCE_DSF             /**< DSF file via libdsf */
} dsdpipe_source_type_t;

/**
 * @brief Sink type enumeration
 */
typedef enum dsdpipe_sink_type_e {
    DSDPIPE_SINK_DSF = 0,          /**< Sony DSF format */
    DSDPIPE_SINK_DSDIFF,           /**< DSDIFF format (per-track files) */
    DSDPIPE_SINK_DSDIFF_EDIT,      /**< DSDIFF Edit Master (single file with markers) */
    DSDPIPE_SINK_WAV,              /**< PCM WAV format */
    DSDPIPE_SINK_FLAC,             /**< PCM FLAC format */
    DSDPIPE_SINK_PRINT,            /**< Human-readable text output */
    DSDPIPE_SINK_XML,              /**< XML metadata export */
    DSDPIPE_SINK_CUE,              /**< CUE sheet generation */
    DSDPIPE_SINK_ID3,              /**< ID3 tag file */
    DSDPIPE_SINK_WAVPACK           /**< WavPack format, with DSD or PCM */
} dsdpipe_sink_type_t;

/**
 * @brief What a WavPack file contains; all of it is lossless
 */
typedef enum dsdpipe_wavpack_audio_e {
    DSDPIPE_WAVPACK_DSD = 0,       /**< DSD without conversion, in the smallest files */
    DSDPIPE_WAVPACK_DSD_FAST,      /**< The same in larger files, which are faster to write and play */
    DSDPIPE_WAVPACK_FLOAT          /**< 32-bit floating point PCM (requires DSD-to-PCM conversion) */
} dsdpipe_wavpack_audio_t;

/**
 * @brief Channel type for SACD source selection
 */
typedef enum dsdpipe_channel_type_e {
    DSDPIPE_CHANNEL_STEREO = 0,    /**< 2-channel stereo area */
    DSDPIPE_CHANNEL_MULTICHANNEL   /**< Multi-channel (surround) area */
} dsdpipe_channel_type_t;

/**
 * @brief DSD-to-PCM conversion quality setting
 */
typedef enum dsdpipe_pcm_quality_e {
    DSDPIPE_PCM_QUALITY_FAST = 0,  /**< Fewer filter steps */
    DSDPIPE_PCM_QUALITY_NORMAL,    /**< All filter steps */
    DSDPIPE_PCM_QUALITY_HIGH       /**< Like normal, with double precision */
} dsdpipe_pcm_quality_t;

/**
 * @brief Track filename format options
 *
 * Controls how track filenames are generated from metadata.
 */
typedef enum dsdpipe_track_format_e {
    DSDPIPE_TRACK_NUM_ONLY = 0,    /**< Track number only: "01" */
    DSDPIPE_TRACK_NUM_TITLE,       /**< Number and title: "01 - Title" */
    DSDPIPE_TRACK_NUM_ARTIST_TITLE /**< Number, artist, title: "01 - Artist - Title" */
} dsdpipe_track_format_t;

/**
 * @brief What a mask names, see dsdpipe_make_name()
 */
typedef enum dsdpipe_name_type_e {
    DSDPIPE_NAME_ALBUM_FOLDER = 0, /**< Folder of an album, or several folders in each other */
    DSDPIPE_NAME_TRACK,            /**< File with one track, without extension */
    DSDPIPE_NAME_EDIT_MASTER       /**< Edit master, without extension */
} dsdpipe_name_type_t;

/**
 * @brief What is wrong with a mask
 */
typedef enum dsdpipe_mask_problem_e {
    DSDPIPE_MASK_OK = 0,
    DSDPIPE_MASK_EMPTY,            /**< There is nothing in it that gives a name */
    DSDPIPE_MASK_TOO_LONG,         /**< Longer than DSDPIPE_MAX_NAME_MASK */
    DSDPIPE_MASK_UNKNOWN_VARIABLE, /**< A variable does not exist */
    DSDPIPE_MASK_TRACK_VARIABLE,   /**< A variable is only for the names of tracks */
    DSDPIPE_MASK_NO_TRACK,         /**< %track% is missing, so two tracks could get one name */
    DSDPIPE_MASK_HAS_FOLDER        /**< Only the mask of an album folder can have folders */
} dsdpipe_mask_problem_t;

/** @brief Longest mask in bytes, without the null */
#define DSDPIPE_MAX_NAME_MASK 255

/** @name Masks that applications start with
 * @{ */
#define DSDPIPE_DEFAULT_ALBUM_MASK       "%albumartist% - %album%"
#define DSDPIPE_DEFAULT_TRACK_MASK       "%track% - %artist% - %title%"
#define DSDPIPE_DEFAULT_EDIT_MASTER_MASK "%albumartist% - %album%"
/** @} */

/*============================================================================
 * Audio Format Descriptor
 *============================================================================*/

/**
 * @brief Audio format descriptor
 */
typedef struct dsdpipe_format_s {
    dsdpipe_audio_format_t type;   /**< Audio data format */
    uint32_t sample_rate;           /**< Sample rate in Hz */
    uint16_t channel_count;         /**< Number of channels (1-6) */
    uint16_t bits_per_sample;       /**< Bits per sample (for PCM) */
    uint32_t frame_rate;            /**< Frames per second (75 for SACD) */
} dsdpipe_format_t;

/*============================================================================
 * Metadata Structure
 *============================================================================*/

/** @brief Largest picture in bytes; a FLAC file has no room for more than 16 MiB */
#define DSDPIPE_MAX_PICTURE_SIZE ((size_t)16 * 1024 * 1024 - 1024)

/**
 * @brief Front cover
 *
 * Copies of the metadata share the data. Change it with
 * dsdpipe_metadata_set_picture() only.
 */
typedef struct dsdpipe_picture_s {
    const char *mime_type;          /**< Such as "image/jpeg"; NULL without a picture */
    const uint8_t *data;            /**< Contents of the image file */
    size_t size;                    /**< Size of data in bytes; 0 without a picture */
    struct sa_buffer_ref_t *buffer; /**< Internal: holds the data and the MIME type */
} dsdpipe_picture_t;

/**
 * @brief Metadata container for album and track information
 *
 * All string fields are dynamically allocated and must be freed
 * using dsdpipe_metadata_free().
 */
typedef struct dsdpipe_metadata_s {
    /* Album information */
    char *album_title;              /**< Album title */
    char *album_artist;             /**< Album artist */
    char *album_publisher;          /**< Publisher/label */
    char *album_copyright;          /**< Copyright notice */
    char *catalog_number;           /**< Catalog number */
    uint16_t year;                  /**< Release year (0 if unknown) */
    uint8_t month;                  /**< Release month (0 if unknown) */
    uint8_t day;                    /**< Release day (0 if unknown) */
    char *genre;                    /**< Genre string */

    /* Track information */
    char *track_title;              /**< Track title */
    char *track_performer;          /**< Track performer */
    char *track_composer;           /**< Track composer */
    char *track_arranger;           /**< Track arranger */
    char *track_songwriter;         /**< Track songwriter */
    char *track_message;            /**< Track comment/message */
    char isrc[13];                  /**< ISRC code (12 chars + null) */
    uint8_t track_number;           /**< Track number (1-based) */
    uint8_t track_total;            /**< Total tracks */

    /* Disc set information */
    uint16_t disc_number;           /**< Disc number in set */
    uint16_t disc_total;            /**< Total discs in set */

    /* Timing */
    uint32_t start_frame;           /**< Start position in SACD frames (1/75 sec) */
    uint32_t duration_frames;       /**< Duration in SACD frames (1/75 sec) */
    double duration_seconds;        /**< Duration in seconds */

    /* Flexible tag storage for arbitrary metadata (ID3 frames, custom fields) */
    metadata_tags_t *tags;          /**< Key-value tag storage (may be NULL) */

    double pause_seconds;           /**< Part of the duration that is a pause kept at the end, see
                                         dsdpipe_set_keep_pauses() */
    dsdpipe_picture_t picture;      /**< Cover from the tags, or from a file next to the source */
} dsdpipe_metadata_t;

/*============================================================================
 * Progress Information
 *============================================================================*/

/**
 * @brief Kinds of work the pipeline spends its time on
 */
typedef enum dsdpipe_activity_type_e {
    DSDPIPE_ACTIVITY_SOURCE = 0,   /**< Waiting for frames from the source */
    DSDPIPE_ACTIVITY_DST_DECODE,   /**< Decoding DST to DSD */
    DSDPIPE_ACTIVITY_PCM_CONVERT,  /**< Converting DSD to PCM */
    DSDPIPE_ACTIVITY_SINK          /**< Encoding and writing one audio output */
} dsdpipe_activity_type_t;

/**
 * @brief Time spent on one kind of work since the start of the run
 *
 * The activities follow each other, so their times can be added and compared.
 * frames / frame_rate seconds of audio took busy_us microseconds.
 */
typedef struct dsdpipe_activity_s {
    dsdpipe_activity_type_t type;   /**< Kind of work */
    dsdpipe_sink_type_t sink_type;  /**< Output, only for DSDPIPE_ACTIVITY_SINK */
    uint64_t frames;                /**< Frames processed */
    uint64_t busy_us;               /**< Time spent in microseconds */
} dsdpipe_activity_t;

/**
 * @brief Progress information passed to callback
 *
 * Valid during the callback only.
 */
typedef struct dsdpipe_progress_s {
    uint8_t track_number;           /**< Current track number (1-based) */
    uint8_t track_total;            /**< Total tracks being processed */
    uint64_t frames_done;           /**< Frames processed in current track */
    uint64_t frames_total;          /**< Total frames in current track */
    uint64_t bytes_written;         /**< Uncompressed DSD bytes processed, however many
                                         sinks there are and whatever they write */
    float track_percent;            /**< Track progress (0.0 - 100.0) */
    float total_percent;            /**< Overall progress by playing time (0.0 - 100.0) */
    const char *track_title;        /**< Current track title (may be NULL) */
    const char *current_sink;       /**< Always NULL: all sinks have written when the
                                         progress is reported. See activities. */
    uint64_t all_frames_done;       /**< Frames processed in all selected tracks */
    uint64_t all_frames_total;      /**< Total frames of all selected tracks */
    uint32_t frame_rate;            /**< Frames per second of audio */
    uint64_t bytes_read;            /**< Audio bytes taken from the source, as stored there */
    const dsdpipe_activity_t *activities; /**< One entry per kind of work in this run */
    size_t activity_count;          /**< Number of entries in activities */
} dsdpipe_progress_t;

/**
 * @brief Progress callback function type
 *
 * @param progress Progress information
 * @param userdata User-provided context pointer
 * @return 0 to continue, non-zero to cancel the pipeline
 */
typedef int (*dsdpipe_progress_cb)(const dsdpipe_progress_t *progress,
                                    void *userdata);

/*============================================================================
 * Opaque Pipeline Handle
 *============================================================================*/

/**
 * @brief Opaque pipeline handle
 */
typedef struct dsdpipe_s dsdpipe_t;

/*============================================================================
 * Pipeline Lifecycle Functions
 *============================================================================*/

/**
 * @brief Create a new pipeline instance
 *
 * @return New pipeline handle, or NULL on allocation failure
 */
DSDPIPE_API dsdpipe_t *dsdpipe_create(void);

/**
 * @brief Destroy a pipeline instance and free all resources
 *
 * @param pipe Pipeline handle (may be NULL)
 */
void DSDPIPE_API dsdpipe_destroy(dsdpipe_t *pipe);

/**
 * @brief Reset pipeline to initial state (keeps source, clears sinks and tracks)
 *
 * Useful for processing multiple track selections from the same source.
 * Also clears a cancellation, after which the pipeline can run again.
 *
 * @param pipe Pipeline handle
 * @return DSDPIPE_OK on success, error code otherwise
 */
int DSDPIPE_API dsdpipe_reset(dsdpipe_t *pipe);

/*============================================================================
 * Source Configuration Functions
 *
 * A source needs 1 to 6 channels and a sample rate that gives a whole number of
 * bytes per 1/75 second frame, or it is refused with DSDPIPE_ERROR_UNSUPPORTED.
 *============================================================================*/

/**
 * @brief Set SACD ISO image as source
 *
 * @param pipe Pipeline handle
 * @param iso_path Path to SACD ISO file
 * @param channel_type Channel type to extract (stereo or multichannel)
 * @return DSDPIPE_OK on success, error code otherwise
 */
int DSDPIPE_API dsdpipe_set_source_sacd(dsdpipe_t *pipe,
                             const char *iso_path,
                             dsdpipe_channel_type_t channel_type);

/**
 * @brief Set an SACD that is open already as source, such as a copy that is being made
 *
 * dsdpipe_cancel() ends a read that waits for the copy. If the copy fails, the
 * run fails with DSDPIPE_ERROR_READ.
 *
 * @param pipe Pipeline handle
 * @param input From sacd_copy_open_input(). The pipeline closes it, also if this function fails.
 * @param iso_path Path of the image, to find the edited tags and the cover next to it. The
 *                 image itself does not have to exist.
 * @param channel_type Channel type to extract (stereo or multichannel)
 * @return DSDPIPE_OK on success, error code otherwise
 */
int DSDPIPE_API dsdpipe_set_source_sacd_input(dsdpipe_t *pipe,
                             struct sacd_input_s *input,
                             const char *iso_path,
                             dsdpipe_channel_type_t channel_type);

/**
 * @brief Set DSDIFF file as source
 *
 * Supports both single-track files and Edit Master files with markers.
 *
 * @param pipe Pipeline handle
 * @param path Path to DSDIFF file
 * @return DSDPIPE_OK on success, error code otherwise
 */
int DSDPIPE_API dsdpipe_set_source_dsdiff(dsdpipe_t *pipe, const char *path);

/**
 * @brief Set DSF file as source
 *
 * @param pipe Pipeline handle
 * @param path Path to DSF file
 * @return DSDPIPE_OK on success, error code otherwise
 */
int DSDPIPE_API dsdpipe_set_source_dsf(dsdpipe_t *pipe, const char *path);

/**
 * @brief Get the currently configured source type
 *
 * @param pipe Pipeline handle
 * @return Source type, or DSDPIPE_SOURCE_NONE if not configured
 */
dsdpipe_source_type_t DSDPIPE_API dsdpipe_get_source_type(dsdpipe_t *pipe);

/**
 * @brief Get the audio format of the current source
 *
 * @param pipe Pipeline handle
 * @param format Output format descriptor
 * @return DSDPIPE_OK on success, error code otherwise
 */
int DSDPIPE_API dsdpipe_get_source_format(dsdpipe_t *pipe, dsdpipe_format_t *format);

/**
 * @brief Keep the pauses between tracks, which can contain sound
 *
 * A pause becomes the end of the track before it, also if the track after it is
 * not selected. The durations in the track metadata include it. What comes
 * before the first track is never kept. Off by default; the setting stays when
 * the source is replaced. A DSF source has no pauses.
 *
 * @param pipe Pipeline handle
 * @param keep_pauses Keep the pauses
 * @return DSDPIPE_OK on success, error code otherwise
 */
int DSDPIPE_API dsdpipe_set_keep_pauses(dsdpipe_t *pipe, bool keep_pauses);

/*============================================================================
 * Track Selection Functions
 *============================================================================*/

/**
 * @brief Get the number of tracks available from the source
 *
 * For DSDIFF Edit Master files, tracks are determined by markers.
 * For single-track DSF/DSDIFF files, returns 1.
 *
 * @param pipe Pipeline handle
 * @param count Output track count
 * @return DSDPIPE_OK on success, error code otherwise
 */
int DSDPIPE_API dsdpipe_get_track_count(dsdpipe_t *pipe, uint8_t *count);

/**
 * @brief Select specific tracks by number
 *
 * @param pipe Pipeline handle
 * @param track_numbers Array of 1-based track numbers
 * @param count Number of tracks in array
 * @return DSDPIPE_OK on success, error code otherwise
 */
int DSDPIPE_API dsdpipe_select_tracks(dsdpipe_t *pipe,
                           const uint8_t *track_numbers,
                           size_t count);

/**
 * @brief Select tracks using a specification string
 *
 * Supported formats:
 * - "all" - All tracks
 * - "1" - Single track
 * - "1,3,5" - Specific tracks
 * - "1-5" - Range of tracks
 * - "1-3,5,7-9" - Combination
 *
 * @param pipe Pipeline handle
 * @param selection Track selection string
 * @return DSDPIPE_OK on success, error code otherwise
 */
int DSDPIPE_API dsdpipe_select_tracks_str(dsdpipe_t *pipe, const char *selection);

/**
 * @brief Select all available tracks
 *
 * @param pipe Pipeline handle
 * @return DSDPIPE_OK on success, error code otherwise
 */
int DSDPIPE_API dsdpipe_select_all_tracks(dsdpipe_t *pipe);

/**
 * @brief Get the list of currently selected tracks
 *
 * The list is empty if nothing was selected. dsdpipe_run() then processes all
 * tracks without changing the selection.
 *
 * @param pipe Pipeline handle
 * @param tracks Output array (caller-allocated)
 * @param max_count Maximum tracks to return
 * @param count Output actual count of selected tracks
 * @return DSDPIPE_OK on success, error code otherwise
 */
int DSDPIPE_API dsdpipe_get_selected_tracks(dsdpipe_t *pipe,
                                 uint8_t *tracks,
                                 size_t max_count,
                                 size_t *count);

/*============================================================================
 * Sink Configuration Functions
 *============================================================================*/

/**
 * @brief Add DSF output sink
 *
 * For multiple tracks, creates separate files with track numbers appended.
 *
 * @param pipe Pipeline handle
 * @param output_path Output path (base name for multiple tracks)
 * @param write_id3 Whether to write ID3v2 metadata tag
 * @return DSDPIPE_OK on success, error code otherwise
 */
int DSDPIPE_API dsdpipe_add_sink_dsf(dsdpipe_t *pipe,
                          const char *output_path,
                          bool write_id3);

/**
 * @brief Add DSDIFF output sink
 *
 * @param pipe Pipeline handle
 * @param output_path Output path
 * @param write_dst Keep DST compression if source is DST (false = decode to DSD)
 * @param edit_master Create Edit Master with markers (true) or per-track files (false)
 * @param write_id3 Write ID3v2 metadata tag
 * @return DSDPIPE_OK on success, error code otherwise
 */
int DSDPIPE_API dsdpipe_add_sink_dsdiff(dsdpipe_t *pipe,
                             const char *output_path,
                             bool write_dst,
                             bool edit_master,
                             bool write_id3);

/**
 * @brief Add WAV output sink (requires DSD-to-PCM conversion)
 *
 * @param pipe Pipeline handle
 * @param output_path Output path
 * @param bit_depth PCM bit depth (16, 24, or 32)
 * @param sample_rate Output sample rate in Hz (0 = 1/32 of the DSD rate, 88200
 *                    for DSD64). There is one converter, so this is the rate of
 *                    all PCM sinks; dsdpipe_run() refuses sinks that ask for
 *                    different ones and rates the converter does not support.
 * @return DSDPIPE_OK on success, error code otherwise
 */
int DSDPIPE_API dsdpipe_add_sink_wav(dsdpipe_t *pipe,
                          const char *output_path,
                          int bit_depth,
                          int sample_rate);

/**
 * @brief Add FLAC output sink (requires DSD-to-PCM conversion)
 *
 * See dsdpipe_set_pcm_sample_rate() for the sample rate.
 *
 * @param pipe Pipeline handle
 * @param output_path Output path
 * @param bit_depth PCM bit depth (16 or 24)
 * @param compression FLAC compression level (0-8, default 5)
 * @return DSDPIPE_OK on success, error code otherwise
 */
int DSDPIPE_API dsdpipe_add_sink_flac(dsdpipe_t *pipe,
                           const char *output_path,
                           int bit_depth,
                           int compression);

/**
 * @brief Add WavPack output sink
 *
 * All WavPack files have the same extension, so a second sink needs another path.
 * See dsdpipe_set_pcm_sample_rate() for the sample rate of PCM.
 *
 * @param pipe Pipeline handle
 * @param output_path Output path
 * @param audio What the files contain
 * @return DSDPIPE_OK on success, error code otherwise
 */
int DSDPIPE_API dsdpipe_add_sink_wavpack(dsdpipe_t *pipe,
                              const char *output_path,
                              dsdpipe_wavpack_audio_t audio);

/**
 * @brief Add a human-readable text metadata sink
 *
 * Outputs formatted text containing all metadata fields.
 * If output_path is NULL, writes to stdout.
 *
 * @param pipe Pipeline handle
 * @param output_path Output file path (or NULL for stdout)
 * @return DSDPIPE_OK on success, error code otherwise
 */
int DSDPIPE_API dsdpipe_add_sink_print(dsdpipe_t *pipe, const char *output_path);

/**
 * @brief Add an XML metadata sink
 *
 * Generates an XML file containing all album and track metadata.
 * Designed as a companion file for DSDIFF edit masters.
 *
 * @param pipe Pipeline handle
 * @param output_path Output XML file path
 * @return DSDPIPE_OK on success, error code otherwise
 */
int DSDPIPE_API dsdpipe_add_sink_xml(dsdpipe_t *pipe, const char *output_path);

/**
 * @brief Add a CUE sheet sink
 *
 * Generates a CUE sheet file containing track listings with timing.
 * Designed as a companion file for DSDIFF edit masters: the times are positions
 * in a file with the selected tracks one after the other. For one file per
 * track use dsdpipe_add_sink_cue_tracks().
 *
 * @param pipe Pipeline handle
 * @param output_path Output CUE file path
 * @param audio_filename Referenced audio file name in CUE sheet
 * @return DSDPIPE_OK on success, error code otherwise
 */
int DSDPIPE_API dsdpipe_add_sink_cue(dsdpipe_t *pipe,
                          const char *output_path,
                          const char *audio_filename);

/**
 * @brief Add a CUE sheet sink for outputs with one file per track
 *
 * Refers to the file of each track by the name that the track outputs use.
 * Call dsdpipe_set_track_filename_format() before the outputs are added, so
 * that all of them use the same names.
 *
 * @param pipe Pipeline handle
 * @param output_path Output CUE file path, in the folder of the track files
 * @param extension Extension of the track files without a dot, such as "flac"
 * @return DSDPIPE_OK on success, error code otherwise
 */
int DSDPIPE_API dsdpipe_add_sink_cue_tracks(dsdpipe_t *pipe,
                          const char *output_path,
                          const char *extension);

/**
 * @brief Add an ID3 tag sink
 *
 * Writes the tags that DSF and DSDIFF files would get as separate files. Per
 * track, the file has the name of the track (see dsdpipe_set_track_filename_format())
 * and the extension .id3. A single file gets the tag of the first track.
 *
 * @param pipe Pipeline handle
 * @param output_path Output path (file for single mode, directory for per-track)
 * @param per_track Generate per-track ID3 files
 * @return DSDPIPE_OK on success, error code otherwise
 */
int DSDPIPE_API dsdpipe_add_sink_id3(dsdpipe_t *pipe,
                          const char *output_path,
                          bool per_track);

/**
 * @brief Render ID3v2.4 tag to buffer
 *
 * Always ID3v2.4, whatever dsdpipe_set_id3_version() chose for the sinks.
 *
 * Creates an ID3v2.4 tag from metadata that can be embedded directly
 * in DSF or DSDIFF files.
 *
 * @param metadata Source metadata
 * @param track_number Track number for the tag
 * @param out_data Output buffer (caller must free with free())
 * @param out_size Output size in bytes
 * @return DSDPIPE_OK on success, error code otherwise
 */
int DSDPIPE_API dsdpipe_id3_render(const dsdpipe_metadata_t *metadata,
                        uint8_t track_number,
                        uint8_t **out_data,
                        size_t *out_size);

/**
 * @brief Get the number of configured sinks
 *
 * @param pipe Pipeline handle
 * @return Number of configured sinks
 */
int DSDPIPE_API dsdpipe_get_sink_count(dsdpipe_t *pipe);

/**
 * @brief Clear all configured sinks
 *
 * @param pipe Pipeline handle
 * @return DSDPIPE_OK on success, error code otherwise
 */
int DSDPIPE_API dsdpipe_clear_sinks(dsdpipe_t *pipe);

/*============================================================================
 * Transformation Configuration
 *============================================================================*/

/**
 * @brief Set DSD-to-PCM conversion quality
 *
 * Only affects sinks that require PCM (WAV, FLAC).
 *
 * @param pipe Pipeline handle
 * @param quality Conversion quality setting
 * @return DSDPIPE_OK on success, error code otherwise
 */
int DSDPIPE_API dsdpipe_set_pcm_quality(dsdpipe_t *pipe, dsdpipe_pcm_quality_t quality);

/**
 * @brief Set the PCM sample rate of all PCM sinks (WAV, FLAC)
 *
 * A WAV sink with a sample rate of its own has to ask for the same rate, or
 * the run fails with DSDPIPE_ERROR_INVALID_ARG.
 *
 * @param pipe Pipeline handle
 * @param sample_rate Rate in Hz, or 0 for the rate of the WAV sinks or else
 *                    1/32 of the DSD rate (default)
 * @return DSDPIPE_OK on success, error code otherwise
 */
int DSDPIPE_API dsdpipe_set_pcm_sample_rate(dsdpipe_t *pipe, int sample_rate);

/** Range and default of dsdpipe_set_pcm_volume(), in dB */
#define DSDPIPE_PCM_MIN_VOLUME     (-20.0)
#define DSDPIPE_PCM_MAX_VOLUME     20.0
#define DSDPIPE_PCM_DEFAULT_VOLUME 6.0

/**
 * @brief Set the volume of all PCM sinks (WAV, FLAC)
 *
 * The reference level of an SACD is 6 dB below the largest signal that DSD can
 * hold. Without a change of volume, PCM files are therefore quieter than those
 * of a CD. A track that gets too loud is cut off, which shows in its
 * dsdpipe_track_result_t, in the disc log and as a warning.
 *
 * @param pipe Pipeline handle
 * @param volume Change in dB, 0 to keep the level of the source
 * @return DSDPIPE_OK on success, error code otherwise
 */
int DSDPIPE_API dsdpipe_set_pcm_volume(dsdpipe_t *pipe, double volume);

/** Largest change of dsdpipe_set_pcm_lfe_volume() in both directions, in dB */
#define DSDPIPE_PCM_MAX_LFE_VOLUME 10.0

/**
 * @brief Change the volume of the subwoofer (LFE) channel in all PCM sinks (WAV, FLAC)
 *
 * It comes on top of dsdpipe_set_pcm_volume(). Only a source with six channels
 * has this channel, others stay as they are.
 *
 * @param pipe Pipeline handle
 * @param volume Change in dB, 0 for none (default)
 * @return DSDPIPE_OK on success, error code otherwise
 */
int DSDPIPE_API dsdpipe_set_pcm_lfe_volume(dsdpipe_t *pipe, double volume);

/**
 * @brief Convert DSD to PCM with a low-pass filter from a file
 *
 * It replaces the filter that the quality chooses; the quality still sets the
 * precision. The file is read at once. It has one coefficient of a FIR filter
 * per line, for the sample rate of the source, and comments that start with #.
 * Coefficients with a sum of 1 keep the volume.
 *
 * The filter also reduces the sample rate, by the number in a line such as
 * "# Decimation: 32" or else by a power of two up to a tenth of its length, but
 * never below the rate of the output. Built-in filters do the rest.
 *
 * @param pipe Pipeline handle
 * @param path Path of the file, or NULL for the built-in filters (default)
 * @return DSDPIPE_OK on success, error code otherwise
 */
int DSDPIPE_API dsdpipe_set_pcm_filter(dsdpipe_t *pipe, const char *path);

/**
 * @brief Write ReplayGain values into FLAC files
 *
 * Players use them to play all tracks or albums equally loud. The loudness is
 * measured as in ITU-R BS.1770, with -18 LUFS as the reference. The audio does
 * not change.
 *
 * The values are written after the last track, so files of a run that fails or
 * is cancelled have none. Those of the album are left out unless the run
 * converts all tracks of a source with more than one.
 *
 * @param pipe Pipeline handle
 * @param enable Write the values (default: false)
 * @return DSDPIPE_OK on success, error code otherwise
 */
int DSDPIPE_API dsdpipe_set_replaygain(dsdpipe_t *pipe, bool enable);

/**
 * @brief Enable/disable double precision for DSD-to-PCM conversion
 *
 * @param pipe Pipeline handle
 * @param use_fp64 Use double precision for every quality; DSDPIPE_PCM_QUALITY_HIGH always does
 * @return DSDPIPE_OK on success, error code otherwise
 */
int DSDPIPE_API dsdpipe_set_pcm_use_fp64(dsdpipe_t *pipe, bool use_fp64);

/**
 * @brief Write DSF files without padding between tracks
 *
 * The audio of a DSF file is a number of whole blocks. Zeros fill the last one,
 * which some players make audible as a click. Without padding, the audio that
 * does not fill the last block (less than 4096 bytes per channel) moves to the
 * start of the next track. No audio is lost. The last track is still padded, and
 * so is a track if the one with the next number is not selected.
 *
 * Applies to DSF sinks that are added after this call. Off by default.
 *
 * @param pipe Pipeline handle
 * @param no_padding Move the audio instead of padding it
 * @return DSDPIPE_OK on success, error code otherwise
 */
int DSDPIPE_API dsdpipe_set_dsf_no_padding(dsdpipe_t *pipe, bool no_padding);

/** Default of dsdpipe_set_id3_version() */
#define DSDPIPE_DEFAULT_ID3_VERSION 3

/**
 * @brief Choose the version of the ID3 tags
 *
 * Some players and converters only read ID3v2.3. It has no frame for some
 * texts of ID3v2.4, such as the mood; these are left out.
 *
 * Applies to DSF, DSDIFF and ID3 sinks that are added after this call.
 *
 * @param pipe Pipeline handle
 * @param version 3 for ID3v2.3 (default) or 4 for ID3v2.4
 * @return DSDPIPE_OK on success, error code otherwise
 */
int DSDPIPE_API dsdpipe_set_id3_version(dsdpipe_t *pipe, int version);

/**
 * @brief Write a text file that tells how well each track was converted
 *
 * The file is written when dsdpipe_run() ends, also after an error or a
 * cancellation, and names the tracks that are damaged or missing. If it cannot
 * be written, a run that succeeded otherwise fails. Of the source it has the
 * file name only. dsdpipe_reset() switches it off.
 *
 * @param pipe Pipeline handle
 * @param path Path of the file, or NULL for none (default)
 * @param program Name and version of the program, for the first line
 * @return DSDPIPE_OK on success, error code otherwise
 */
int DSDPIPE_API dsdpipe_set_disc_log(dsdpipe_t *pipe, const char *path, const char *program);

/**
 * @brief Set track filename format for output sinks
 *
 * Controls how track filenames are generated from metadata. Applies to the
 * outputs that are added after this call.
 * Default is DSDPIPE_TRACK_NUM_TITLE.
 *
 * @param pipe Pipeline handle
 * @param format Track filename format
 * @return DSDPIPE_OK on success, error code otherwise
 */
int DSDPIPE_API dsdpipe_set_track_filename_format(dsdpipe_t *pipe,
                                       dsdpipe_track_format_t format);

/**
 * @brief Get current track filename format
 *
 * @param pipe Pipeline handle
 * @return Current track filename format
 */
dsdpipe_track_format_t DSDPIPE_API dsdpipe_get_track_filename_format(dsdpipe_t *pipe);

/**
 * @brief Name the files with one track each after a mask
 *
 * In place of dsdpipe_set_track_filename_format(); the last of the two calls counts. Applies to
 * the outputs that are added after this call. %area% is that of the source, so set the source
 * before adding them.
 *
 * @param pipe Pipeline handle
 * @param mask See dsdpipe_make_name()
 * @return DSDPIPE_OK on success, DSDPIPE_ERROR_INVALID_ARG if dsdpipe_check_name_mask() finds a
 *         problem
 */
int DSDPIPE_API dsdpipe_set_track_name_mask(dsdpipe_t *pipe, const char *mask);

/**
 * @brief Name edit masters after a mask
 *
 * As dsdpipe_set_track_name_mask(). Default is DSDPIPE_DEFAULT_EDIT_MASTER_MASK.
 */
int DSDPIPE_API dsdpipe_set_edit_master_mask(dsdpipe_t *pipe, const char *mask);

/*============================================================================
 * Progress and Execution
 *============================================================================*/

/**
 * @brief Set progress callback function
 *
 * @param pipe Pipeline handle
 * @param callback Callback function (NULL to disable)
 * @param userdata User-provided context pointer
 * @return DSDPIPE_OK on success, error code otherwise
 */
int DSDPIPE_API dsdpipe_set_progress_callback(dsdpipe_t *pipe,
                                   dsdpipe_progress_cb callback,
                                   void *userdata);

/**
 * @brief Run the pipeline synchronously
 *
 * Blocks until all tracks are processed or an error occurs. Tracks are written
 * in the order they were selected. A failure to write or complete an output is
 * an error. The pipeline can run again afterwards.
 *
 * @param pipe Pipeline handle
 * @return DSDPIPE_OK on success, error code otherwise
 */
int DSDPIPE_API dsdpipe_run(dsdpipe_t *pipe);

/**
 * @brief How well a track was converted
 *
 * Unreadable and undecodable frames are silent in the output, so that the
 * audio behind them keeps its place. Damage inside a DST frame is only noticed
 * if an output needs it decoded.
 */
typedef struct dsdpipe_track_result_s {
    bool is_complete;               /**< Read to its end and written; frames can be silent */
    uint64_t frames_done;           /**< Frames written, silent ones included */
    uint64_t frames_total;          /**< Frames the source announces */
    uint64_t unreadable_frames;     /**< Missing or damaged in the source */
    uint64_t undecodable_frames;    /**< Read, but with damaged DST data */
    uint64_t loud_samples;          /**< PCM samples above full scale, which are cut off in all but
                                         32-bit files; see dsdpipe_set_pcm_volume() */
    double peak;                    /**< Largest PCM sample, 1.0 is full scale; 0 without PCM output */
} dsdpipe_track_result_t;

/**
 * @brief Get the result of a track after dsdpipe_run(), also if that failed
 *
 * @param pipe Pipeline handle
 * @param track_number Track number (1-based)
 * @param result Output result; all zero for a track that was not reached
 * @return DSDPIPE_OK on success, DSDPIPE_ERROR_TRACK_NOT_FOUND if the track was
 *         not selected in the last run, or there was none since dsdpipe_reset()
 */
int DSDPIPE_API dsdpipe_get_track_result(dsdpipe_t *pipe, uint8_t track_number,
                                         dsdpipe_track_result_t *result);

/**
 * @brief Cancel a running pipeline
 *
 * Can be called from the progress callback, another thread or a signal handler.
 * Stays in effect until dsdpipe_reset(): a run that starts later returns
 * DSDPIPE_ERROR_CANCELLED without processing anything.
 *
 * @param pipe Pipeline handle
 */
void DSDPIPE_API dsdpipe_cancel(dsdpipe_t *pipe);

/**
 * @brief Check if the pipeline was cancelled
 *
 * @param pipe Pipeline handle
 * @return true if cancelled, false otherwise
 */
bool DSDPIPE_API dsdpipe_is_cancelled(dsdpipe_t *pipe);

/*============================================================================
 * Playback
 *
 * Reads a source as PCM or DSD from any position, for players. Set the source and the
 * PCM settings first, and add no sinks:
 *
 *     dsdpipe_play_start(pipe, &format);
 *     dsdpipe_play_seek(pipe, 1, 0);
 *     while (dsdpipe_play_read(pipe, &samples, &size) == DSDPIPE_OK && size > 0) {
 *         play(samples, size);
 *     }
 *     dsdpipe_play_stop(pipe);
 *
 * The samples are those that a conversion with the same settings writes to a
 * 32-bit WAV file, wherever reading starts. Tracks that follow each other on the
 * disc join without a gap, if the pauses are kept (dsdpipe_set_keep_pauses()).
 *
 * Use a pipeline from one thread at a time; only dsdpipe_cancel() can be called
 * from others.
 *============================================================================*/

/**
 * @brief Prepare the source for playback
 *
 * Until dsdpipe_play_stop(), functions that need a pipeline that is not running
 * fail with DSDPIPE_ERROR_ALREADY_RUNNING.
 *
 * @param pipe Pipeline handle
 * @param format Receives the format of the samples: DSDPIPE_FORMAT_PCM_FLOAT32, or
 *               DSDPIPE_FORMAT_PCM_FLOAT64 if double precision was chosen
 * @return DSDPIPE_OK on success, DSDPIPE_ERROR_UNSUPPORTED if the source cannot be
 *         converted to the rate of dsdpipe_set_pcm_sample_rate(), another error code otherwise
 */
int DSDPIPE_API dsdpipe_play_start(dsdpipe_t *pipe, dsdpipe_format_t *format);

/**
 * @brief Prepare the source for playback without conversion, for devices that play DSD
 *
 * Takes the place of dsdpipe_play_start(). DST is decompressed; the PCM settings have no
 * effect. The samples are those that a conversion writes to a DSDIFF file: one byte for
 * each channel in turn, with the first bit in the most significant place.
 *
 * @param pipe Pipeline handle
 * @param format Receives the format of the samples: DSDPIPE_FORMAT_DSD_RAW
 * @return DSDPIPE_OK on success, error code otherwise
 */
int DSDPIPE_API dsdpipe_play_start_dsd(dsdpipe_t *pipe, dsdpipe_format_t *format);

/**
 * @brief Choose what dsdpipe_play_read() returns next
 *
 * In a DSDIFF file with DST but without an index, going back takes long.
 *
 * @param pipe Pipeline handle
 * @param track_number Track number (1-based)
 * @param frame Position in the track, in units of 1 / dsdpipe_format_t.frame_rate
 *              seconds; 0 or less than the length of the track
 * @return DSDPIPE_OK on success, error code otherwise
 */
int DSDPIPE_API dsdpipe_play_seek(dsdpipe_t *pipe, uint8_t track_number, uint64_t frame);

/**
 * @brief Read and convert the next part of the track, a fraction of a second
 *
 * Damaged frames are silent. After an error, dsdpipe_play_seek() has to be
 * called again.
 *
 * @param pipe Pipeline handle
 * @param samples Receives the samples, channels interleaved; valid until the next call
 * @param size Receives their size in bytes, 0 at the end of the track
 * @return DSDPIPE_OK on success, error code otherwise
 */
int DSDPIPE_API dsdpipe_play_read(dsdpipe_t *pipe, const void **samples, size_t *size);

/**
 * @brief End playback; does nothing if there is none
 *
 * @param pipe Pipeline handle (may be NULL)
 */
void DSDPIPE_API dsdpipe_play_stop(dsdpipe_t *pipe);

/*============================================================================
 * Error Handling
 *============================================================================*/

/**
 * @brief Get the last error message
 *
 * @param pipe Pipeline handle
 * @return Error message string (valid until next API call)
 */
DSDPIPE_API const char *dsdpipe_get_error_message(dsdpipe_t *pipe);

/**
 * @brief Convert error code to string
 *
 * @param error Error code
 * @return Static string describing the error
 */
DSDPIPE_API const char *dsdpipe_error_string(dsdpipe_error_t error);

/*============================================================================
 * Metadata Functions
 *============================================================================*/

/**
 * @brief Get album-level metadata from source
 *
 * @param pipe Pipeline handle
 * @param metadata Output metadata structure (caller must call dsdpipe_metadata_free)
 * @return DSDPIPE_OK on success, error code otherwise
 */
int DSDPIPE_API dsdpipe_get_album_metadata(dsdpipe_t *pipe, dsdpipe_metadata_t *metadata);

/**
 * @brief Get track-level metadata from source
 *
 * @param pipe Pipeline handle
 * @param track_number Track number (1-based)
 * @param metadata Output metadata structure (caller must call dsdpipe_metadata_free)
 * @return DSDPIPE_OK on success, error code otherwise
 */
int DSDPIPE_API dsdpipe_get_track_metadata(dsdpipe_t *pipe,
                                uint8_t track_number,
                                dsdpipe_metadata_t *metadata);

/**
 * @brief Initialize metadata structure to zero/NULL values
 *
 * @param metadata Metadata structure to initialize
 */
void DSDPIPE_API dsdpipe_metadata_init(dsdpipe_metadata_t *metadata);

/**
 * @brief Free dynamically allocated strings in metadata structure
 *
 * @param metadata Metadata structure to free
 */
void DSDPIPE_API dsdpipe_metadata_free(dsdpipe_metadata_t *metadata);

/**
 * @brief Copy metadata from source to destination
 *
 * Performs deep copy of all string fields.
 *
 * @param dest Destination metadata structure
 * @param src Source metadata structure
 * @return DSDPIPE_OK on success, error code otherwise
 */
int DSDPIPE_API dsdpipe_metadata_copy(dsdpipe_metadata_t *dest,
                           const dsdpipe_metadata_t *src);

/**
 * @brief Replace the picture
 *
 * @param metadata Metadata to change
 * @param mime_type Such as "image/jpeg"
 * @param data Contents of the image file, which are copied; NULL removes the picture
 * @param size Size of data, at most DSDPIPE_MAX_PICTURE_SIZE
 * @return DSDPIPE_OK on success, error code otherwise
 */
int DSDPIPE_API dsdpipe_metadata_set_picture(dsdpipe_metadata_t *metadata,
                                              const char *mime_type,
                                              const uint8_t *data, size_t size);

/**
 * @brief Set an arbitrary metadata tag
 *
 * Tags are stored in a flexible key-value structure that can hold
 * any metadata field (ID3 frames, custom fields, etc.).
 *
 * @param metadata Metadata structure
 * @param key Tag key (e.g., "TIT2", "custom_field")
 * @param value Tag value (UTF-8 string)
 * @return DSDPIPE_OK on success, error code otherwise
 */
int DSDPIPE_API dsdpipe_metadata_set_tag(dsdpipe_metadata_t *metadata,
                              const char *key,
                              const char *value);

/**
 * @brief Get an arbitrary metadata tag
 *
 * @param metadata Metadata structure
 * @param key Tag key to look up
 * @return Tag value (do not free), or NULL if not found
 */
DSDPIPE_API const char *dsdpipe_metadata_get_tag(const dsdpipe_metadata_t *metadata,
                                                 const char *key);

/**
 * @brief Callback function for metadata tag enumeration
 */
typedef int (*dsdpipe_tag_callback_t)(void *ctx, const char *key, const char *value);

/**
 * @brief Enumerate all metadata tags
 *
 * Calls the callback for each tag in sorted order by key.
 *
 * @param metadata Metadata structure
 * @param ctx User-provided context passed to callback
 * @param callback Function to call for each tag
 */
void DSDPIPE_API dsdpipe_metadata_enumerate_tags(const dsdpipe_metadata_t *metadata,
                                      void *ctx,
                                      dsdpipe_tag_callback_t callback);

/**
 * @brief Get the number of metadata tags
 *
 * @param metadata Metadata structure
 * @return Number of tags
 */
size_t DSDPIPE_API dsdpipe_metadata_tag_count(const dsdpipe_metadata_t *metadata);

/**
 * @brief Make the name of a folder or file from metadata and a mask
 *
 * A mask is text with variables, such as "%albumartist%/%album% (%year%)".
 *
 * | Masks       | Variables                                                                |
 * |-------------|--------------------------------------------------------------------------|
 * | All         | %albumartist% %album% %year% %catalog% %disc% %genre% %publisher% %area% |
 * | Tracks only | %track% %totaltracks% %title% %artist% %composer% %lyricist% %isrc%      |
 *
 * - A folder, a pair of brackets, or a piece between " - " whose variables are all empty is
 *   left out. %disc% is empty for an album of one disc.
 * - "/" and "\" separate folders in the mask of an album folder. In the value of a variable
 *   they become "_", like other characters that a file name cannot have.
 * - %artist% is the album artist if the track has no performer. Of several artists, the first is
 *   used.
 * - %title% of a track without one is "Track 1" and so on, unless %artist% names the track.
 * - A disc of a set gets " (disc 1-2)" behind the name of its folder and edit master, unless the
 *   mask has %disc%.
 * - Long texts are shortened until each folder or file name fits on all systems.
 * - A percent sign that does not belong to a variable is ordinary text.
 *
 * @param[in] type      What to name
 * @param[in] mask      Mask in UTF-8
 * @param[in] metadata  Of the track, or of the album
 * @param[in] area      Value of %area%, see dsdpipe_get_area_name(), or NULL
 *
 * @return Name without extension, with "/" between folders. Free it with sa_free(). NULL if
 *         memory runs out or dsdpipe_check_name_mask() finds a problem.
 */
DSDPIPE_API char *dsdpipe_make_name(dsdpipe_name_type_t type, const char *mask,
                                    const dsdpipe_metadata_t *metadata, const char *area);

/**
 * @brief Find what is wrong with a mask
 *
 * @param[in]  type          What it names
 * @param[in]  mask          Mask in UTF-8
 * @param[out] variable      Receives the name of the variable that is the problem, without percent
 *                           signs, or an empty string. Can be NULL.
 * @param[in]  variable_size Size of the buffer
 * @return DSDPIPE_MASK_OK if it can be used
 */
DSDPIPE_API dsdpipe_mask_problem_t dsdpipe_check_name_mask(dsdpipe_name_type_t type,
                                                           const char *mask, char *variable,
                                                           size_t variable_size);

/**
 * @brief List the variables of masks
 *
 * @param[in]  index      From 0
 * @param[out] track_only Receives whether only the names of tracks can have it. Can be NULL.
 * @return Name without percent signs, or NULL behind the last one
 */
DSDPIPE_API const char *dsdpipe_get_name_variable(size_t index, bool *track_only);

/**
 * @brief Whether a mask has a variable
 * @param[in] name Without percent signs, in upper or lower case
 */
DSDPIPE_API bool dsdpipe_mask_has_variable(const char *mask, const char *name);

/**
 * @brief Value of %area% for audio of this format
 * @return "Stereo", "Multi-channel", or NULL for other audio. Static string.
 */
DSDPIPE_API const char *dsdpipe_get_area_name(const dsdpipe_format_t *format);

/**
 * @brief Generate a track filename from metadata
 *
 * Creates a sanitized filename suitable for filesystem use.
 * Does not include file extension.
 *
 * This function uses:
 * - Track title from metadata
 * - Track performer, falling back to album artist if not set
 *
 * @param[in] metadata  Metadata containing track and album information
 * @param[in] format    Track filename format option
 *
 * @return Newly allocated string with the track filename, or NULL on error.
 *         Caller must free with sa_free().
 *
 * @note Track numbers are zero-padded to 2 digits.
 * @note Characters invalid for filenames are replaced with underscores.
 * @note Leading/trailing spaces and dots are trimmed.
 *
 * Example outputs:
 * - DSDPIPE_TRACK_NUM_TITLE: "01 - Track Title"
 * - DSDPIPE_TRACK_NUM_ARTIST_TITLE: "01 - Artist Name - Track Title"
 * - DSDPIPE_TRACK_NUM_ONLY: "01"
 */
DSDPIPE_API char *dsdpipe_get_track_filename(const dsdpipe_metadata_t *metadata,
                                             dsdpipe_track_format_t format);

/**
 * @brief Get the best available artist from metadata
 *
 * Returns track performer if available, otherwise falls back to album artist.
 *
 * @param[in] metadata Metadata to search
 * @return Artist string (do not free), or NULL if no artist found
 */
DSDPIPE_API const char *dsdpipe_get_best_artist(const dsdpipe_metadata_t *metadata);

/**
 * @brief Album directory format options
 *
 * Controls whether artist is included in album directory name.
 */
typedef enum dsdpipe_album_format_e {
    DSDPIPE_ALBUM_TITLE_ONLY = 0,  /**< Title only: "Album Title" */
    DSDPIPE_ALBUM_ARTIST_TITLE     /**< Artist and title: "Artist - Album Title" */
} dsdpipe_album_format_t;

/**
 * @brief Generate an album directory name from metadata
 *
 * Creates a sanitized directory name for album output.
 * For multi-disc sets, appends " (disc N-M)" suffix.
 *
 * @param[in] metadata  Album metadata
 * @param[in] format    Album directory format option
 *
 * @return Newly allocated string with the directory name, or NULL on error.
 *         Caller must free with sa_free().
 *
 * @note Characters invalid for filenames are replaced with underscores.
 *
 * Example outputs:
 * - Single disc: "Artist - Album Title"
 * - Multi-disc:  "Artist - Album Title (disc 1-3)"
 * - Title only:  "Album Title"
 */
DSDPIPE_API char *dsdpipe_get_album_dir(const dsdpipe_metadata_t *metadata,
                                        dsdpipe_album_format_t format);

/**
 * @brief Generate an album path with optional disc subdirectory
 *
 * Creates a sanitized path for album output. For multi-disc sets,
 * adds a "Disc N" subdirectory component.
 *
 * @param[in] metadata  Album metadata
 * @param[in] format    Album directory format option
 *
 * @return Newly allocated string with the path, or NULL on error.
 *         Caller must free with sa_free().
 *
 * Example outputs:
 * - Single disc: "Artist - Album Title"
 * - Multi-disc:  "Artist - Album Title/Disc 1"
 */
DSDPIPE_API char *dsdpipe_get_album_path(const dsdpipe_metadata_t *metadata,
                                         dsdpipe_album_format_t format);

/**
 * @brief Get speaker configuration string from format
 *
 * Returns a human-readable string describing the speaker configuration.
 *
 * @param[in] format Audio format descriptor
 * @return Static string describing speaker config ("Stereo", "5ch", "6ch", etc.)
 */
DSDPIPE_API const char *dsdpipe_get_speaker_config_string(const dsdpipe_format_t *format);

/**
 * @brief Get frame format string from audio format
 *
 * Returns a human-readable string describing the frame format.
 *
 * @param[in] format Audio format descriptor
 * @return Static string describing frame format ("DSD", "DST", "PCM", etc.)
 */
DSDPIPE_API const char *dsdpipe_get_frame_format_string(const dsdpipe_format_t *format);

/*============================================================================
 * Utility Functions
 *============================================================================*/

/**
 * @brief Check if FLAC sink support is available
 *
 * @return true if FLAC support was compiled in
 */
bool DSDPIPE_API dsdpipe_has_flac_support(void);

/**
 * @brief Check if WavPack sink support is available
 *
 * @return true if WavPack support was compiled in
 */
bool DSDPIPE_API dsdpipe_has_wavpack_support(void);

/**
 * @brief Get library version string
 *
 * @return Version string (e.g., "1.0.0")
 */
DSDPIPE_API const char *dsdpipe_version_string(void);

/**
 * @brief Get library version as integer
 *
 * @return Version as (major << 16 | minor << 8 | patch)
 */
int DSDPIPE_API dsdpipe_version_int(void);

#ifdef __cplusplus
}
#endif

#endif /* LIBDSDPIPE_DSDPIPE_H */
