/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief Shared CLI utilities implementation for dsdctl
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


/* Platform headers first */
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

#include "cli_common.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <signal.h>

#include <dsd-nexus/version.h>
#include <libsautil/bprint.h>
#include <libsautil/log.h>
#include <libsautil/log_file.h>
#include <libsautil/time.h>
#include <libsautil/sastring.h>
#include <libsautil/sa_path.h>

/* ==========================================================================
 * Global state
 * ========================================================================== */

static bool g_verbose = false;
static volatile sig_atomic_t g_interrupted = 0;
static dsdpipe_t *volatile g_cancel_pipe = NULL;

/* ==========================================================================
 * Console initialization
 * ========================================================================== */

void cli_init_console(void)
{
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);

    /* Enable ANSI escape codes */
    HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
    if (hOut != INVALID_HANDLE_VALUE) {
        DWORD mode = 0;
        if (GetConsoleMode(hOut, &mode)) {
            mode |= ENABLE_VIRTUAL_TERMINAL_PROCESSING;
            SetConsoleMode(hOut, mode);
        }
    }
#endif
}

/* ==========================================================================
 * Signal handling
 * ========================================================================== */

static void signal_handler(int sig)
{
    dsdpipe_t *pipe = g_cancel_pipe;

    (void)sig;
    g_interrupted = 1;
    if (pipe) {
        dsdpipe_cancel(pipe);
    }
}

void cli_install_signal_handler(void)
{
    signal(SIGINT, signal_handler);
#ifndef _WIN32
    signal(SIGTERM, signal_handler);
#endif
}

int cli_is_interrupted(void)
{
    return g_interrupted;
}

void cli_set_pipe_for_cancel(dsdpipe_t *pipe)
{
    g_cancel_pipe = pipe;
}

/* ==========================================================================
 * Output format handling
 * ========================================================================== */

uint32_t cli_parse_format(const char *format)
{
    if (!format) {
        return CLI_FORMAT_NONE;
    }

    if (sa_strcasecmp(format, "dsf") == 0) {
        return CLI_FORMAT_DSF;
    }
    if (sa_strcasecmp(format, "dsdiff") == 0 || sa_strcasecmp(format, "dff") == 0) {
        return CLI_FORMAT_DSDIFF;
    }
    if (sa_strcasecmp(format, "em") == 0 ||
        sa_strcasecmp(format, "edit-master") == 0 ||
        sa_strcasecmp(format, "editmaster") == 0 ||
        sa_strcasecmp(format, "master") == 0) {
        return CLI_FORMAT_DSDIFF_EM;
    }
    if (sa_strcasecmp(format, "wav") == 0 || sa_strcasecmp(format, "wave") == 0) {
        return CLI_FORMAT_WAV;
    }
    if (sa_strcasecmp(format, "flac") == 0) {
        return CLI_FORMAT_FLAC;
    }
    if (sa_strcasecmp(format, "wavpack") == 0 || sa_strcasecmp(format, "wv") == 0) {
        return CLI_FORMAT_WAVPACK;
    }
    if (sa_strcasecmp(format, "xml") == 0) {
        return CLI_FORMAT_XML;
    }
    if (sa_strcasecmp(format, "cue") == 0 || sa_strcasecmp(format, "cuesheet") == 0) {
        return CLI_FORMAT_CUE;
    }
    if (sa_strcasecmp(format, "print") == 0 || sa_strcasecmp(format, "text") == 0 ||
        sa_strcasecmp(format, "txt") == 0) {
        return CLI_FORMAT_PRINT;
    }

    return CLI_FORMAT_NONE;
}

const char *cli_format_extension(uint32_t format)
{
    switch (format) {
    case CLI_FORMAT_DSF:       return ".dsf";
    case CLI_FORMAT_DSDIFF:    return ".dff";
    case CLI_FORMAT_DSDIFF_EM: return ".dff";
    case CLI_FORMAT_WAV:       return ".wav";
    case CLI_FORMAT_FLAC:      return ".flac";
    case CLI_FORMAT_WAVPACK:
    case CLI_FORMAT_WAVPACK_PCM: return ".wv";
    case CLI_FORMAT_XML:       return ".xml";
    case CLI_FORMAT_CUE:       return ".cue";
    case CLI_FORMAT_PRINT:     return ".txt";
    default:                   return "";
    }
}

const char *cli_format_name(uint32_t format)
{
    switch (format) {
    case CLI_FORMAT_DSF:       return "DSF";
    case CLI_FORMAT_DSDIFF:    return "DSDIFF";
    case CLI_FORMAT_DSDIFF_EM: return "DSDIFF Edit Master";
    case CLI_FORMAT_WAV:       return "WAV";
    case CLI_FORMAT_FLAC:      return "FLAC";
    case CLI_FORMAT_WAVPACK:
    case CLI_FORMAT_WAVPACK_PCM: return "WavPack";
    case CLI_FORMAT_XML:       return "XML Metadata";
    case CLI_FORMAT_CUE:       return "CUE Sheet";
    case CLI_FORMAT_PRINT:     return "Text Metadata";
    default:                   return "Unknown";
    }
}

int cli_count_formats(uint32_t formats)
{
    int count = 0;
    while (formats) {
        count += (int)(formats & 1);
        formats >>= 1;
    }
    return count;
}

/* ==========================================================================
 * PCM quality
 * ========================================================================== */

int cli_parse_pcm_quality(const char *str, dsdpipe_pcm_quality_t *quality)
{
    if (sa_strcasecmp(str, "fast") == 0) {
        *quality = DSDPIPE_PCM_QUALITY_FAST;
        return 0;
    }
    if (sa_strcasecmp(str, "normal") == 0 || sa_strcasecmp(str, "standard") == 0) {
        *quality = DSDPIPE_PCM_QUALITY_NORMAL;
        return 0;
    }
    if (sa_strcasecmp(str, "high") == 0 || sa_strcasecmp(str, "best") == 0) {
        *quality = DSDPIPE_PCM_QUALITY_HIGH;
        return 0;
    }
    return -1;
}

int cli_parse_volume(const char *str, double min, double max, double *volume)
{
    char *end = NULL;
    const double value = strtod(str, &end);

    if (end == str || *end != '\0' || !(value >= min && value <= max)) {
        return -1;
    }
    *volume = value;
    return 0;
}

const char *cli_pcm_quality_name(dsdpipe_pcm_quality_t quality)
{
    switch (quality) {
    case DSDPIPE_PCM_QUALITY_FAST:   return "fast";
    case DSDPIPE_PCM_QUALITY_NORMAL: return "normal";
    case DSDPIPE_PCM_QUALITY_HIGH:   return "high";
    default:                          return "unknown";
    }
}

/* ==========================================================================
 * Masks for names
 * ========================================================================== */

const char *cli_get_track_mask(const char *value)
{
    if (sa_strcasecmp(value, "number") == 0 || sa_strcasecmp(value, "num") == 0) {
        return "%track%";
    }
    if (sa_strcasecmp(value, "title") == 0 || sa_strcasecmp(value, "num-title") == 0) {
        return "%track% - %title%";
    }
    if (sa_strcasecmp(value, "artist") == 0 || sa_strcasecmp(value, "num-artist-title") == 0) {
        return DSDPIPE_DEFAULT_TRACK_MASK;
    }
    return value;
}

bool cli_check_name_mask(dsdpipe_name_type_t type, const char *option, const char *mask)
{
    char variable[64];

    switch (dsdpipe_check_name_mask(type, mask, variable, sizeof(variable))) {
    case DSDPIPE_MASK_OK:
        return true;
    case DSDPIPE_MASK_EMPTY:
        cli_error("%s needs a name", option);
        break;
    case DSDPIPE_MASK_TOO_LONG:
        cli_error("%s can have %d characters at most", option, DSDPIPE_MAX_NAME_MASK);
        break;
    case DSDPIPE_MASK_UNKNOWN_VARIABLE:
        cli_error("%s does not know %%%s%%. 'dsdctl convert --help' lists all variables.",
                  option, variable);
        break;
    case DSDPIPE_MASK_TRACK_VARIABLE:
        cli_error("%s cannot have %%%s%%, which is only for the names of tracks", option,
                  variable);
        break;
    case DSDPIPE_MASK_NO_TRACK:
        cli_error("%s needs %%track%%, or tracks could get the same name: %s", option, mask);
        break;
    case DSDPIPE_MASK_HAS_FOLDER:
        cli_error("%s cannot make folders, only --album-format can: %s", option, mask);
        break;
    }
    return false;
}

/* ==========================================================================
 * Input source detection
 * ========================================================================== */

cli_input_type_t cli_detect_input_type(const char *path)
{
    if (!path) {
        return CLI_INPUT_SACD;
    }

    switch (sacd_get_source_type(path)) {
    case SACD_SOURCE_DRIVE:
        return CLI_INPUT_PS3_DEVICE;
    case SACD_SOURCE_NETWORK:
        return CLI_INPUT_NETWORK;
    case SACD_SOURCE_FILE:
        break;
    }

    /* Detect file type from extension */
    size_t len = strlen(path);
    if (len < 4) {
        return CLI_INPUT_SACD;
    }

    const char *ext = strrchr(path, '.');
    if (!ext) {
        return CLI_INPUT_SACD;
    }

    if (sa_strcasecmp(ext, ".dsf") == 0) {
        return CLI_INPUT_DSF;
    }
    if (sa_strcasecmp(ext, ".dff") == 0 || sa_strcasecmp(ext, ".dsdiff") == 0) {
        return CLI_INPUT_DSDIFF;
    }

    /* Default to SACD for .iso and anything else */
    return CLI_INPUT_SACD;
}

const char *cli_input_type_name(cli_input_type_t type)
{
    switch (type) {
    case CLI_INPUT_SACD:       return "SACD ISO";
    case CLI_INPUT_DSF:        return "DSF";
    case CLI_INPUT_DSDIFF:     return "DSDIFF";
    case CLI_INPUT_PS3_DEVICE: return "PS3 Drive";
    case CLI_INPUT_NETWORK:    return "Network";
    default:                   return "Unknown";
    }
}

bool cli_is_disc(cli_input_type_t type)
{
    return type == CLI_INPUT_SACD || type == CLI_INPUT_PS3_DEVICE || type == CLI_INPUT_NETWORK;
}

/* ==========================================================================
 * Discs
 * ========================================================================== */

int cli_read_disc(const char *path, sacd_copy_t *copy, cli_disc_t *disc)
{
    channel_t types[2];
    uint16_t count = 2;
    sacd_t *reader = sacd_create();
    int result;

    memset(disc, 0, sizeof(*disc));
    if (!reader) {
        return -1;
    }
    result = copy ? sacd_init_input(reader, sacd_copy_open_input(copy), 1, 1)
                  : sacd_init(reader, path, 1, 1);
    if (result == SACD_OK) {
        result = sacd_get_available_channel_types(reader, types, &count);
        for (uint16_t i = 0; result == SACD_OK && i < count; i++) {
            if (types[i] == MULTI_CHANNEL) {
                disc->has_multichannel = true;
            } else {
                disc->has_stereo = true;
            }
        }
        if (result == SACD_OK) {
            result = sacd_get_disc_is_hybrid(reader, &disc->is_hybrid);
        }
        sacd_close(reader);
    }
    sacd_destroy(reader);
    return result == SACD_OK ? 0 : -1;
}

int cli_parse_area(const char *str, const char *known, dsdpipe_channel_type_t *area)
{
    if (sa_strcasecmp(str, "stereo") == 0 || sa_strcasecmp(str, "2ch") == 0) {
        *area = DSDPIPE_CHANNEL_STEREO;
        return 0;
    }
    if (sa_strcasecmp(str, "multichannel") == 0 || sa_strcasecmp(str, "multi") == 0 ||
        sa_strcasecmp(str, "5.1") == 0) {
        *area = DSDPIPE_CHANNEL_MULTICHANNEL;
        return 0;
    }
    cli_error("Unknown area type: %s (use %s)", str, known);
    return -1;
}

/* ==========================================================================
 * Progress display
 * ========================================================================== */

int cli_progress_callback(const dsdpipe_progress_t *progress, void *userdata)
{
    cli_progress_ctx_t *ctx = (cli_progress_ctx_t *)userdata;
    uint64_t now_ms = (uint64_t)(sa_gettime_relative() / 1000);
    double speed_elapsed_sec;
    uint64_t display_elapsed_ms;

    if (g_interrupted) {
        return 1;  /* Cancel */
    }

    /* Update bytes written */
    ctx->bytes_written = progress->bytes_written;

    /* Recalculate speed every 500ms to smooth the value */
    speed_elapsed_sec = (double)(now_ms - ctx->last_speed_time_ms) / 1000.0;
    if (speed_elapsed_sec >= 0.5) {
        uint64_t bytes_delta = ctx->bytes_written - ctx->last_bytes_written;
        ctx->current_speed_mbs = (double)bytes_delta / (1024.0 * 1024.0) / speed_elapsed_sec;
        ctx->last_bytes_written = ctx->bytes_written;
        ctx->last_speed_time_ms = now_ms;
    }

    /* Refresh display every 250ms */
    display_elapsed_ms = now_ms - ctx->last_display_time_ms;
    if (display_elapsed_ms < 250) {
        return 0;
    }
    ctx->last_display_time_ms = now_ms;

    if (ctx->verbose) {
        printf("\r[%d/%d] Track %d: %.1f%% @ %.2f MB/s - %-40s",
               progress->track_number,
               progress->track_total,
               progress->track_number,
               progress->track_percent,
               ctx->current_speed_mbs,
               progress->track_title ? progress->track_title : "");
    } else {
        printf("\rProgress: %3d%% @ %.2f MB/s",
               (int)progress->total_percent, ctx->current_speed_mbs);
    }
    fflush(stdout);

    return 0;  /* Continue */
}

void cli_progress_clear(void)
{
    printf("\r%80s\r", "");
    fflush(stdout);
}

/* ==========================================================================
 * Timing and statistics
 * ========================================================================== */

void cli_print_statistics(uint64_t start_ms, uint64_t end_ms,
                          uint64_t bytes_written)
{
    double elapsed_secs = (double)(end_ms - start_ms) / 1000.0;
    double total_mb = (double)bytes_written / (1024.0 * 1024.0);
    double avg_speed_mbs = (elapsed_secs > 0.0) ? (total_mb / elapsed_secs) : 0.0;

    int hours = (int)(elapsed_secs / 3600);
    int minutes = (int)((elapsed_secs - hours * 3600) / 60);
    double seconds = elapsed_secs - hours * 3600 - minutes * 60;

    printf("\nStatistics:\n");
    printf("-----------\n");
    if (hours > 0) {
        printf("  Elapsed time:  %d:%02d:%05.2f\n", hours, minutes, seconds);
    } else if (minutes > 0) {
        printf("  Elapsed time:  %d:%05.2f\n", minutes, seconds);
    } else {
        printf("  Elapsed time:  %.2f seconds\n", seconds);
    }
    printf("  Data written:  %.2f MB\n", total_mb);
    printf("  Average speed: %.2f MB/s\n", avg_speed_mbs);
    printf("\n");
}

/* ==========================================================================
 * Error handling and logging
 * ========================================================================== */

void cli_error(const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    fprintf(stderr, "Error: ");
    vfprintf(stderr, fmt, args);
    fprintf(stderr, "\n");
    va_end(args);

    va_start(args, fmt);
    sa_vlog_file_only(SA_LOG_ERROR, fmt, args);
    va_end(args);
}

void cli_warning(const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    fprintf(stderr, "Warning: ");
    vfprintf(stderr, fmt, args);
    fprintf(stderr, "\n");
    va_end(args);

    va_start(args, fmt);
    sa_vlog_file_only(SA_LOG_WARNING, fmt, args);
    va_end(args);
}

bool cli_open_log(const char *path, int argc, char *const argv[])
{
    AVBPrint command;

    if (!path) {
        return true;
    }
    if (sa_log_open_file(path) != 0) {
        cli_error("Cannot open the log file: %s", path);
        return false;
    }

    sa_bprint_init(&command, 0, SA_BPRINT_SIZE_UNLIMITED);
    for (int i = 0; i < argc; i++) {
        const char *quote = strpbrk(argv[i], " \t") ? "\"" : "";
        sa_bprintf(&command, " %s%s%s", quote, argv[i], quote);
    }
    sa_log_file_only(SA_LOG_INFO, "dsdctl " DSD_NEXUS_VERSION_STRING ":%s", command.str);
    sa_bprint_finalize(&command, NULL);
    return true;
}

int cli_close_log(int status)
{
    sa_log_file_only(SA_LOG_INFO, "dsdctl ended with status %d", status);
    sa_log_close_file();
    return status;
}

void cli_info(const char *fmt, ...)
{
    if (!g_verbose) {
        return;
    }
    va_list args;
    va_start(args, fmt);
    vprintf(fmt, args);
    printf("\n");
    va_end(args);
}

void cli_set_verbose(bool verbose)
{
    g_verbose = verbose;
}

bool cli_is_verbose(void)
{
    return g_verbose;
}

/* ==========================================================================
 * Option parsing helpers
 * ========================================================================== */

bool cli_is_option(const char *arg)
{
    return arg && arg[0] == '-';
}

bool cli_match_option(const char *arg, const char *short_opt, const char *long_opt)
{
    if (!arg) {
        return false;
    }
    if (short_opt && strcmp(arg, short_opt) == 0) {
        return true;
    }
    if (long_opt && strcmp(arg, long_opt) == 0) {
        return true;
    }
    return false;
}

const char *cli_get_option_value(int argc, char *argv[], int *idx)
{
    int i = *idx;
    if (i + 1 >= argc) {
        return NULL;
    }
    const char *next = argv[i + 1];
    if (cli_is_option(next)) {
        return NULL;
    }
    (*idx)++;
    return next;
}
