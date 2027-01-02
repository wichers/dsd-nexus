/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief Convert command implementation
 * Converts DSD audio formats (SACD ISO, DSF, DSDIFF) to various output
 * formats using the libdsdpipe pipeline. Supports multi-channel extraction,
 * DSD-to-PCM conversion, and multiple simultaneous output sinks.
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


#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

#include "cmd_convert.h"
#include "cli_common.h"
#include "cli_copy.h"

#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>

#include <dsd-nexus/version.h>
#include <libdsdpipe/dsdpipe.h>
#include <libsautil/mem.h>
#include <libsautil/sa_path.h>
#include <libsautil/sastring.h>
#include <libsautil/getopt.h>
#include <libsautil/time.h>

/* ==========================================================================
 * Convert options
 * ========================================================================== */

typedef struct {
    const char *input_path;
    const char *output_dir;
    const char *log_path;       /* Append the log to this file, or NULL */
    const char *iso_path;       /* Copy the disc to this image meanwhile, or NULL */
    uint32_t out_formats;
    const char *area;
    const char *track_spec;
    int pcm_bit_depth;
    int pcm_sample_rate;
    double pcm_volume;
    double pcm_lfe_volume;
    const char *pcm_filter;     /* File with a low-pass filter, or NULL */
    int replaygain;
    dsdpipe_pcm_quality_t pcm_quality;
    int flac_compression;
    dsdpipe_wavpack_audio_t wavpack_audio;
    int write_dst;
    int write_id3;
    int id3_version;            /* 3 for ID3v2.3 or 4 for ID3v2.4 */
    int keep_pauses;
    int dsf_no_padding;
    int disc_log;
    const char *album_mask;
    const char *track_mask;
    const char *edit_master_mask;
    int list_only;
    int verbose;
    int show_progress;
} convert_opts_t;

/* ==========================================================================
 * Long options for getopt_long
 * ========================================================================== */

enum {
    OPT_DSF = 256,
    OPT_DSDIFF,
    OPT_DFF,
    OPT_EDIT_MASTER,
    OPT_EM,
    OPT_WAV,
    OPT_FLAC,
    OPT_WAVPACK,
    OPT_WAVPACK_AUDIO,
    OPT_VOLUME,
    OPT_LFE,
    OPT_FILTER,
    OPT_REPLAYGAIN,
    OPT_DST,
    OPT_DECODE_DST,
    OPT_ID3,
    OPT_NO_ID3,
    OPT_ID3_VERSION,
    OPT_PAUSES,
    OPT_DSF_NOPAD,
    OPT_XML,
    OPT_CUE,
    OPT_CUESHEET,
    OPT_PRINT,
    OPT_ARTIST,
    OPT_ALBUM_FORMAT,
    OPT_TRACK_FORMAT,
    OPT_EM_FORMAT,
    OPT_SAVE_ISO,
    OPT_DISC_LOG,
    OPT_LOG,
    OPT_NO_PROGRESS
};

static struct option long_options[] = {
    /* Output formats */
    {"dsf",         no_argument,       NULL, OPT_DSF},
    {"dsdiff",      no_argument,       NULL, OPT_DSDIFF},
    {"dff",         no_argument,       NULL, OPT_DFF},
    {"edit-master", no_argument,       NULL, OPT_EDIT_MASTER},
    {"em",          no_argument,       NULL, OPT_EM},
    {"wav",         no_argument,       NULL, OPT_WAV},
    {"flac",        no_argument,       NULL, OPT_FLAC},
    {"wavpack",     no_argument,       NULL, OPT_WAVPACK},
    {"wv",          no_argument,       NULL, OPT_WAVPACK},
    /* Metadata formats */
    {"xml",         no_argument,       NULL, OPT_XML},
    {"cue",         no_argument,       NULL, OPT_CUE},
    {"cuesheet",    no_argument,       NULL, OPT_CUESHEET},
    {"print",       no_argument,       NULL, OPT_PRINT},
    /* Format specification */
    {"format",      required_argument, NULL, 'f'},
    /* PCM options */
    {"bits",        required_argument, NULL, 'b'},
    {"rate",        required_argument, NULL, 'r'},
    {"quality",     required_argument, NULL, 'q'},
    {"compression", required_argument, NULL, 'c'},
    {"volume",      required_argument, NULL, OPT_VOLUME},
    {"lfe",         required_argument, NULL, OPT_LFE},
    {"filter",      required_argument, NULL, OPT_FILTER},
    {"replaygain",  no_argument,       NULL, OPT_REPLAYGAIN},
    /* WavPack options */
    {"wavpack-audio", required_argument, NULL, OPT_WAVPACK_AUDIO},
    /* DST options */
    {"dst",         no_argument,       NULL, OPT_DST},
    {"decode-dst",  no_argument,       NULL, OPT_DECODE_DST},
    /* Track/area selection */
    {"tracks",      required_argument, NULL, 't'},
    {"area",        required_argument, NULL, 'a'},
    {"pauses",      no_argument,       NULL, OPT_PAUSES},
    {"dsf-nopad",   no_argument,       NULL, OPT_DSF_NOPAD},
    /* Metadata options */
    {"id3",         no_argument,       NULL, OPT_ID3},
    {"no-id3",      no_argument,       NULL, OPT_NO_ID3},
    {"id3-version", required_argument, NULL, OPT_ID3_VERSION},
    /* Output directory options */
    {"artist",      no_argument,       NULL, 'A'},
    {"album-format", required_argument, NULL, OPT_ALBUM_FORMAT},
    {"track-format", required_argument, NULL, OPT_TRACK_FORMAT},
    {"em-format",   required_argument, NULL, OPT_EM_FORMAT},
    {"save-iso",    required_argument, NULL, OPT_SAVE_ISO},
    {"disc-log",    no_argument,       NULL, OPT_DISC_LOG},
    /* Behavior */
    {"log",         required_argument, NULL, OPT_LOG},
    {"no-progress", no_argument,       NULL, OPT_NO_PROGRESS},
    {"list",        no_argument,       NULL, 'l'},
    {"verbose",     no_argument,       NULL, 'v'},
    {"help",        no_argument,       NULL, 'h'},
    {NULL,          0,                 NULL, 0}
};

/* ==========================================================================
 * Help
 * ========================================================================== */

static void print_name_variables(const char *heading, bool track_only)
{
    const char *name;
    bool is_track_only;
    int column = printf("  %s", heading);

    for (size_t i = 0; (name = dsdpipe_get_name_variable(i, &is_track_only)) != NULL; i++) {
        if (is_track_only != track_only) {
            continue;
        }
        if (column + (int)strlen(name) + 3 > 90) {
            column = printf("\n%*s", 25, "") - 1;
        }
        column += printf(" %%%s%%", name);
    }
    printf("\n");
}

static void print_convert_help(void)
{
    printf("Usage: dsdctl convert [options] <input> [output_dir]\n\n");
    printf("Convert DSD audio formats with support for multiple simultaneous outputs.\n\n");

    printf("Supported Input Formats:\n");
    printf("  SACD ISO images (.iso), DSF files (.dsf), DSDIFF files (.dff, .dsdiff),\n");
    printf("  PS3 drives (/dev/sr0, D:) and PS3 network addresses (host:port)\n\n");

    printf("Output Format Options (can specify multiple for simultaneous output):\n");
    printf("  -f, --format <fmt>      Add output format (can be repeated)\n");
    printf("                          Formats: dsf, dsdiff, dff, em, wav, flac, wavpack, xml,\n"
           "                          cue, print\n");
    printf("  --dsf                   Output as DSF files\n");
    printf("  --dsdiff, --dff         Output as DSDIFF files\n");
    printf("  --edit-master, --em     Output as single DSDIFF Edit Master\n");
    printf("  --wav                   Output as WAV (DSD-to-PCM conversion)\n");
    printf("  --flac                  Output as FLAC (DSD-to-PCM conversion)\n");
    printf("  --wavpack, --wv         Output as WavPack, which makes DSD smaller without loss\n");
    printf("  --xml                   Export XML metadata\n");
    printf("  --cue, --cuesheet       Generate CUE sheet\n");
    printf("  --print                 Print metadata to stdout\n");
    printf("\n");
    printf("  NOTE: If no format specified, defaults to DSF.\n");
    printf("        Example: --dsf --wav outputs both formats simultaneously.\n\n");

    printf("WAV/FLAC Options (PCM formats):\n");
    printf("  The others than --bits also apply to WavPack with floating point PCM.\n");
    printf("  -b, --bits <depth>      PCM bit depth: 16, 24, 32 (default: 24)\n");
    printf("  -r, --rate <Hz>         PCM sample rate (default: auto from DSD rate)\n"
           "                          44100, 48000, 88200, 96000, 176400, 192000 or 352800\n");
    printf("  -q, --quality <level>   DSD-to-PCM quality: fast, normal, high (default: normal)\n"
           "                          High has double precision and takes longer\n");
    printf("  --volume <dB>           Change of the volume, %g to %g (default: %+g, which gives\n"
           "                          an SACD the level of a CD; 0 keeps the level of the source)\n",
           DSDPIPE_PCM_MIN_VOLUME, DSDPIPE_PCM_MAX_VOLUME, DSDPIPE_PCM_DEFAULT_VOLUME);
    printf("  --lfe <dB>              Extra change for the subwoofer channel, %g to %g (default: 0)\n",
           -DSDPIPE_PCM_MAX_LFE_VOLUME, DSDPIPE_PCM_MAX_LFE_VOLUME);
    printf("  --filter <file>         Convert with your own low-pass filter: a text file with one\n"
           "                          FIR coefficient per line\n");
    printf("  --replaygain            Write ReplayGain values for players into FLAC files\n");
    printf("  -c, --compression <0-8> FLAC compression level (default: 5)\n\n");

    printf("WavPack Options:\n");
    printf("  --wavpack-audio <type>  dsd       DSD as in the source (default)\n"
           "                          dsd-fast  The same in larger files, for slow players\n"
           "                          float     32-bit floating point PCM\n\n");

    printf("DST Options:\n");
    printf("  --dst                   Keep DST compression (DSDIFF only)\n");
    printf("  --decode-dst            Decode DST to raw DSD (default)\n\n");

    printf("DSF Options:\n");
    printf("  --dsf-nopad             No padding between tracks, against clicks: the last\n");
    printf("                          milliseconds of a track move to the start of the next\n\n");

    printf("Track/Area Selection:\n");
    printf("  -t, --tracks <spec>     Track selection (default: all)\n");
    printf("                          Examples: \"all\", \"1\", \"1-5\", \"1,3,5\"\n");
    printf("  -a, --area <type>       Audio area: stereo, multichannel, both (default: stereo)\n");
    printf("                          Both areas of a disc go to their own folders in the\n");
    printf("                          album folder\n");
    printf("  --pauses                Keep the pause between two tracks, at the end of the first\n\n");

    printf("Metadata Options:\n");
    printf("  -i, --id3               Write ID3v2 metadata tags (default)\n");
    printf("  -n, --no-id3            Disable ID3v2 tags\n");
    printf("  --id3-version <version> Version of the tags: 2.3 (default), which more\n");
    printf("                          players can read, or 2.4\n\n");

    printf("Copy Options (PS3 drive or network address):\n");
    printf("  --save-iso <path>       Copy the whole disc to an ISO file at the same time.\n");
    printf("                          The copy continues if the conversion fails.\n\n");

    printf("Output Directory Options:\n");
    printf("  --album-format <mask>   Name of the album folder; / makes a folder in a folder\n");
    printf("                          (default: %s)\n", DSDPIPE_DEFAULT_ALBUM_MASK);
    printf("  -A, --artist            The default album folder again\n");
    printf("  --track-format <mask>   Names of the tracks\n");
    printf("                          (default: %s)\n", DSDPIPE_DEFAULT_TRACK_MASK);
    printf("                          Short for a mask: number, title (number and title) or\n");
    printf("                          artist (the default)\n");
    printf("  --em-format <mask>      Name of the Edit Master, CUE sheet, XML file and disc log\n");
    printf("                          (default: %s)\n", DSDPIPE_DEFAULT_EDIT_MASTER_MASK);
    printf("  --disc-log              Write a log that names the tracks that are damaged or\n");
    printf("                          missing\n\n");

    printf("Masks for Names:\n");
    print_name_variables("Variables              ", false);
    print_name_variables("Only for tracks        ", true);
    printf("  Empty variables are left out, with the brackets or folder around them.\n");
    printf("  Put a mask in quotes. In a Windows batch file, write %%%% for each %%.\n\n");

    printf("Other Options:\n");
    printf("  -l, --list              List tracks only, don't convert\n");
    printf("  --no-progress           Disable progress bar\n");
    printf("  --log <file>            Append all messages to a file, for a bug report\n");
    printf("  -v, --verbose           Verbose output\n");
    printf("  -h, --help              Show this help\n\n");

    printf("Examples:\n");
    printf("  dsdctl convert album.iso ./output\n");
    printf("  dsdctl convert --dsdiff album.iso ./output\n");
    printf("  dsdctl convert --flac -b 24 -q high album.iso ./output\n");
    printf("  dsdctl convert --dsf --wav --flac album.iso ./output\n");
    printf("  dsdctl convert --wavpack album.iso ./output\n");
    printf("  dsdctl convert --edit-master --cue --xml album.iso ./output\n");
    printf("  dsdctl convert -a multichannel --dsf album.iso ./output\n");
    printf("  dsdctl convert -a both --dsf album.iso ./output\n");
    printf("  dsdctl convert --album-format \"%%albumartist%%/%%album%% (%%year%%)\" album.iso ./output\n");
    printf("  dsdctl convert --dsdiff track.dsf ./output\n");
    printf("  dsdctl convert --flac --save-iso album.iso 192.168.1.100:2002 ./output\n");
    printf("  dsdctl convert -l album.iso\n");
}

/* ==========================================================================
 * Print album and track metadata
 * ========================================================================== */

static void print_album_info(dsdpipe_t *pipe)
{
    dsdpipe_metadata_t meta;
    dsdpipe_format_t format;
    uint8_t track_count = 0;

    dsdpipe_metadata_init(&meta);

    if (dsdpipe_get_album_metadata(pipe, &meta) == DSDPIPE_OK) {
        printf("\nAlbum Information:\n");
        printf("------------------\n");
        if (meta.album_title)
            printf("  Title:     %s\n", meta.album_title);
        if (meta.album_artist)
            printf("  Artist:    %s\n", meta.album_artist);
        if (meta.year > 0)
            printf("  Year:      %d\n", meta.year);
        if (meta.genre)
            printf("  Genre:     %s\n", meta.genre);
        if (meta.catalog_number)
            printf("  Catalog:   %s\n", meta.catalog_number);
        if (meta.disc_total > 1)
            printf("  Disc:      %d of %d\n", meta.disc_number, meta.disc_total);
        dsdpipe_metadata_free(&meta);
    }

    if (dsdpipe_get_source_format(pipe, &format) == DSDPIPE_OK) {
        printf("\nAudio Format:\n");
        printf("-------------\n");
        printf("  Channels:    %s (%d ch)\n",
               dsdpipe_get_speaker_config_string(&format),
               format.channel_count);
        printf("  Sample Rate: %u Hz (DSD%d)\n",
               format.sample_rate,
               format.sample_rate / 44100);
        printf("  Format:      %s\n",
               dsdpipe_get_frame_format_string(&format));
    }

    if (dsdpipe_get_track_count(pipe, &track_count) == DSDPIPE_OK) {
        printf("  Tracks:      %d\n", track_count);
    }

    printf("\n");
}

static void print_track_list(dsdpipe_t *pipe)
{
    uint8_t track_count = 0;
    dsdpipe_metadata_t meta;

    if (dsdpipe_get_track_count(pipe, &track_count) != DSDPIPE_OK) {
        return;
    }

    printf("Track List:\n");
    printf("-----------\n");

    for (int i = 1; i <= track_count; i++) {
        dsdpipe_metadata_init(&meta);
        if (dsdpipe_get_track_metadata(pipe, (uint8_t)i, &meta) == DSDPIPE_OK) {
            int minutes = (int)(meta.duration_seconds / 60);
            int seconds = (int)(meta.duration_seconds) % 60;
            printf("  %2d. %-40s %d:%02d\n",
                   i,
                   meta.track_title ? meta.track_title : "(untitled)",
                   minutes, seconds);
            dsdpipe_metadata_free(&meta);
        }
    }
    printf("\n");
}

/* ==========================================================================
 * Convert implementation
 * ========================================================================== */

/* The signal handler must not see a pipeline that no longer exists */
static void destroy_pipe(dsdpipe_t *pipe)
{
    cli_set_pipe_for_cancel(NULL);
    dsdpipe_destroy(pipe);
}

/** What is made from the album folder mask or the Edit Master mask, or NULL */
static char *make_album_name(dsdpipe_t *pipe, dsdpipe_name_type_t type, const char *mask,
                             const char *area_name)
{
    dsdpipe_metadata_t meta = {0};
    char *name = NULL;

    if (dsdpipe_get_album_metadata(pipe, &meta) == DSDPIPE_OK) {
        name = dsdpipe_make_name(type, mask, &meta, area_name);
        dsdpipe_metadata_free(&meta);
    }
    return name;
}

/** A new folder in the output directory with the name of the album, or NULL if it has none */
static char *choose_album_path(const convert_opts_t *opts, dsdpipe_t *pipe, const char *area_name)
{
    char *folder = make_album_name(pipe, DSDPIPE_NAME_ALBUM_FOLDER, opts->album_mask, area_name);
    char *path = folder ? sa_unique_folder(opts->output_dir, folder) : NULL;

    sa_free(folder);
    return path;
}

/**
 * Convert one area of a disc, or a file.
 *
 * @param copy Where the audio comes from, or NULL for the input path
 * @param area_dir Folder for this area in the album folder, or NULL
 * @param[in,out] album_path The album folder, chosen here if it is NULL. Free with sa_free().
 * @param has_run Set once the options are fine and the conversion has started
 */
static int convert_area(const convert_opts_t *opts, sacd_copy_t *copy,
                        dsdpipe_channel_type_t channel_type, const char *area_dir,
                        char **album_path, bool *has_run)
{
    dsdpipe_t *pipe = NULL;
    dsdpipe_format_t format;
    const char *area_name = NULL;
    cli_input_type_t in_type;
    int result;

    /* Create pipeline */
    pipe = dsdpipe_create();
    if (!pipe) {
        cli_error("Failed to create pipeline");
        return 1;
    }

    cli_set_pipe_for_cancel(pipe);

    if (dsdpipe_set_pcm_filter(pipe, opts->pcm_filter) != DSDPIPE_OK) {
        cli_error("%s", dsdpipe_get_error_message(pipe));
        destroy_pipe(pipe);
        return 1;
    }

    /* Detect and configure source */
    in_type = cli_detect_input_type(opts->input_path);
    printf("Opening: %s\n", opts->input_path);
    printf("Source:  %s\n", cli_input_type_name(in_type));

    switch (in_type) {
    case CLI_INPUT_SACD:
    case CLI_INPUT_PS3_DEVICE:
    case CLI_INPUT_NETWORK:
        printf("Area:    %s\n",
               channel_type == DSDPIPE_CHANNEL_STEREO ? "stereo" : "multichannel");
        result = copy ? dsdpipe_set_source_sacd_input(pipe, sacd_copy_open_input(copy),
                                                      opts->iso_path, channel_type)
                      : dsdpipe_set_source_sacd(pipe, opts->input_path, channel_type);
        break;
    case CLI_INPUT_DSF:
        result = dsdpipe_set_source_dsf(pipe, opts->input_path);
        break;
    case CLI_INPUT_DSDIFF:
        result = dsdpipe_set_source_dsdiff(pipe, opts->input_path);
        break;
    default:
        cli_error("Unsupported input type for convert: %s",
                  cli_input_type_name(in_type));
        destroy_pipe(pipe);
        return 1;
    }

    if (result != DSDPIPE_OK) {
        cli_error("Failed to open source: %s", dsdpipe_get_error_message(pipe));
        destroy_pipe(pipe);
        return 1;
    }

    if ((in_type == CLI_INPUT_DSF || in_type == CLI_INPUT_DSDIFF) &&
        sa_strcasecmp(opts->area, "stereo") != 0) {
        printf("Note:    Area option ignored for %s input\n",
               cli_input_type_name(in_type));
    }

    dsdpipe_set_keep_pauses(pipe, opts->keep_pauses);

    /* Print album information */
    print_album_info(pipe);

    /* List-only mode */
    if (opts->list_only) {
        print_track_list(pipe);
        destroy_pipe(pipe);
        return 0;
    }

    if (opts->verbose) {
        print_track_list(pipe);
    }

    /* Select tracks */
    result = dsdpipe_select_tracks_str(pipe, opts->track_spec);
    if (result != DSDPIPE_OK) {
        cli_error("Invalid track selection: %s (%s)",
                  opts->track_spec, dsdpipe_get_error_message(pipe));
        destroy_pipe(pipe);
        return 1;
    }

    /* Print selected tracks */
    {
        uint8_t selected[256];
        size_t count = 0;
        if (dsdpipe_get_selected_tracks(pipe, selected, 256, &count) == DSDPIPE_OK) {
            printf("Selected: %zu track(s)", count);
            if (opts->verbose && count <= 20) {
                printf(" [");
                for (size_t i = 0; i < count; i++) {
                    printf("%s%d", i > 0 ? "," : "", selected[i]);
                }
                printf("]");
            }
            printf("\n");
        }
    }

    if (dsdpipe_get_source_format(pipe, &format) == DSDPIPE_OK) {
        area_name = dsdpipe_get_area_name(&format);
    }

    /* Generate album output directory from metadata */
    if (!*album_path) {
        *album_path = choose_album_path(opts, pipe, area_name);
    }
    char *final_output = sa_append_path_component(*album_path ? *album_path : opts->output_dir,
                                                  area_dir);
    if (!final_output) {
        cli_error("Out of memory");
        destroy_pipe(pipe);
        return 1;
    }

    /* The Edit Master and the files about the album */
    char album_base_name[256] = "album";
    {
        char *name = make_album_name(pipe, DSDPIPE_NAME_EDIT_MASTER, opts->edit_master_mask,
                                     area_name);
        if (name) {
            sa_strlcpy(album_base_name, name, sizeof(album_base_name));
            sa_free(name);
        }
    }

    /* Print output configuration */
    printf("Output:  %s\n", final_output);
    if (*album_path)
        printf("         (auto-generated from album metadata)\n");

    {
        int format_count = cli_count_formats(opts->out_formats);
        printf("Formats: %d output%s\n", format_count, format_count > 1 ? "s" : "");
    }

    /* Set PCM quality if any PCM format requested */
    if (opts->out_formats & CLI_FORMAT_PCM_MASK) {
        dsdpipe_set_pcm_quality(pipe, opts->pcm_quality);
        dsdpipe_set_pcm_volume(pipe, opts->pcm_volume);
        dsdpipe_set_pcm_lfe_volume(pipe, opts->pcm_lfe_volume);
        dsdpipe_set_replaygain(pipe, opts->replaygain);
    }

    if (opts->verbose) {
        printf("Track naming: %s\n", opts->track_mask);
    }

    /* Configure sinks based on format bitmask. They take the masks when they are added. */
    result = dsdpipe_set_track_name_mask(pipe, opts->track_mask);
    if (result == DSDPIPE_OK) {
        result = dsdpipe_set_edit_master_mask(pipe, opts->edit_master_mask);
    }
    if (result != DSDPIPE_OK) {
        cli_error("Failed to set the names: %s", dsdpipe_error_string((dsdpipe_error_t)result));
    }
    int sink_count = 0;

    dsdpipe_set_id3_version(pipe, opts->id3_version);

    /* Print sink (first, for immediate visibility) */
    if ((opts->out_formats & CLI_FORMAT_PRINT) && result == DSDPIPE_OK) {
        printf("\n[Sink %d] Text Metadata\n", ++sink_count);
        result = dsdpipe_add_sink_print(pipe, NULL);
        if (result != DSDPIPE_OK)
            cli_error("Failed to configure text output: %s",
                      dsdpipe_get_error_message(pipe));
    }

    /* DSF sink */
    if ((opts->out_formats & CLI_FORMAT_DSF) && result == DSDPIPE_OK) {
        printf("\n[Sink %d] DSF (ID3: %s)\n", ++sink_count,
               opts->write_id3 ? "enabled" : "disabled");
        dsdpipe_set_dsf_no_padding(pipe, opts->dsf_no_padding);
        result = dsdpipe_add_sink_dsf(pipe, final_output, opts->write_id3);
        if (result != DSDPIPE_OK)
            cli_error("Failed to configure DSF output: %s",
                      dsdpipe_get_error_message(pipe));
    }

    /* DSDIFF sink */
    if ((opts->out_formats & CLI_FORMAT_DSDIFF) && result == DSDPIPE_OK) {
        printf("\n[Sink %d] DSDIFF (DST: %s, ID3: %s)\n", ++sink_count,
               opts->write_dst ? "passthrough" : "decode",
               opts->write_id3 ? "enabled" : "disabled");
        result = dsdpipe_add_sink_dsdiff(pipe, final_output,
                                          opts->write_dst, false, opts->write_id3);
        if (result != DSDPIPE_OK)
            cli_error("Failed to configure DSDIFF output: %s",
                      dsdpipe_get_error_message(pipe));
    }

    /* DSDIFF Edit Master sink */
    if ((opts->out_formats & CLI_FORMAT_DSDIFF_EM) && result == DSDPIPE_OK) {
        printf("\n[Sink %d] DSDIFF Edit Master (DST: %s, ID3: %s)\n", ++sink_count,
               opts->write_dst ? "passthrough" : "decode",
               opts->write_id3 ? "enabled" : "disabled");
        result = dsdpipe_add_sink_dsdiff(pipe, final_output,
                                          opts->write_dst, true, opts->write_id3);
        if (result != DSDPIPE_OK)
            cli_error("Failed to configure DSDIFF Edit Master output: %s",
                      dsdpipe_get_error_message(pipe));
    }

    /* PCM sinks share one sample rate */
    dsdpipe_set_pcm_sample_rate(pipe, opts->pcm_sample_rate);

    /* WAV sink */
    if ((opts->out_formats & CLI_FORMAT_WAV) && result == DSDPIPE_OK) {
        printf("\n[Sink %d] WAV (%d-bit, %s, quality: %s, volume: %+g dB)\n", ++sink_count,
               opts->pcm_bit_depth,
               opts->pcm_sample_rate > 0 ? "custom rate" : "auto rate",
               cli_pcm_quality_name(opts->pcm_quality), opts->pcm_volume);
        result = dsdpipe_add_sink_wav(pipe, final_output,
                                       opts->pcm_bit_depth, opts->pcm_sample_rate);
        if (result != DSDPIPE_OK)
            cli_error("Failed to configure WAV output: %s",
                      dsdpipe_get_error_message(pipe));
    }

    /* FLAC sink */
    if ((opts->out_formats & CLI_FORMAT_FLAC) && result == DSDPIPE_OK) {
        int flac_bit_depth = (opts->pcm_bit_depth == 32) ? 24 : opts->pcm_bit_depth;
        printf("\n[Sink %d] FLAC (%d-bit, compression: %d, quality: %s, volume: %+g dB)\n",
               ++sink_count, flac_bit_depth, opts->flac_compression,
               cli_pcm_quality_name(opts->pcm_quality), opts->pcm_volume);
        result = dsdpipe_add_sink_flac(pipe, final_output,
                                        flac_bit_depth, opts->flac_compression);
        if (result != DSDPIPE_OK)
            cli_error("Failed to configure FLAC output: %s",
                      dsdpipe_get_error_message(pipe));
    }

    /* WavPack sink */
    if ((opts->out_formats & (CLI_FORMAT_WAVPACK | CLI_FORMAT_WAVPACK_PCM)) &&
        result == DSDPIPE_OK) {
        static const char *const names[] = {
            [DSDPIPE_WAVPACK_DSD] = "DSD",
            [DSDPIPE_WAVPACK_DSD_FAST] = "DSD, fast",
            [DSDPIPE_WAVPACK_FLOAT] = "32-bit float",
        };
        printf("\n[Sink %d] WavPack (%s)\n", ++sink_count, names[opts->wavpack_audio]);
        result = dsdpipe_add_sink_wavpack(pipe, final_output, opts->wavpack_audio);
        if (result != DSDPIPE_OK)
            cli_error("Failed to configure WavPack output: %s",
                      dsdpipe_get_error_message(pipe));
    }

    /* XML metadata sink */
    if ((opts->out_formats & CLI_FORMAT_XML) && result == DSDPIPE_OK) {
        char *xml_path = sa_make_path(final_output, NULL, album_base_name, "xml");
        if (!xml_path) {
            cli_error("Failed to build XML output path");
            result = DSDPIPE_ERROR_OUT_OF_MEMORY;
        } else {
            printf("\n[Sink %d] XML Metadata: %s\n", ++sink_count, xml_path);
            result = dsdpipe_add_sink_xml(pipe, xml_path);
            if (result != DSDPIPE_OK)
                cli_error("Failed to configure XML output: %s",
                          dsdpipe_get_error_message(pipe));
            sa_free(xml_path);
        }
    }

    /* CUE sheet sink */
    if ((opts->out_formats & CLI_FORMAT_CUE) && result == DSDPIPE_OK) {
        const char *track_extension = NULL;
        if (!(opts->out_formats & CLI_FORMAT_DSDIFF_EM)) {
            if (opts->out_formats & CLI_FORMAT_DSDIFF)
                track_extension = "dff";
            else if (opts->out_formats & CLI_FORMAT_DSF)
                track_extension = "dsf";
            else if (opts->out_formats & CLI_FORMAT_WAV)
                track_extension = "wav";
            else if (opts->out_formats & CLI_FORMAT_FLAC)
                track_extension = "flac";
            else if (opts->out_formats & (CLI_FORMAT_WAVPACK | CLI_FORMAT_WAVPACK_PCM))
                track_extension = "wv";
        }

        char *cue_path = sa_make_path(final_output, NULL, album_base_name, "cue");
        if (!cue_path) {
            cli_error("Failed to build CUE output path");
            result = DSDPIPE_ERROR_OUT_OF_MEMORY;
        } else {
            printf("\n[Sink %d] CUE Sheet: %s\n", ++sink_count, cue_path);
            if (track_extension) {
                result = dsdpipe_add_sink_cue_tracks(pipe, cue_path, track_extension);
            } else {
                char audio_ref[280];
                snprintf(audio_ref, sizeof(audio_ref), "%s.dff", album_base_name);
                result = dsdpipe_add_sink_cue(pipe, cue_path, audio_ref);
            }
            if (result != DSDPIPE_OK)
                cli_error("Failed to configure CUE output: %s",
                          dsdpipe_get_error_message(pipe));
            sa_free(cue_path);
        }
    }

    if (opts->disc_log && result == DSDPIPE_OK) {
        char *log_path = sa_make_path(final_output, NULL, album_base_name, "log");
        result = log_path ? dsdpipe_set_disc_log(pipe, log_path,
                                                 "dsdctl " DSD_NEXUS_VERSION_STRING)
                          : DSDPIPE_ERROR_OUT_OF_MEMORY;
        if (result != DSDPIPE_OK)
            cli_error("Failed to configure the disc log: %s",
                      dsdpipe_error_string((dsdpipe_error_t)result));
        sa_free(log_path);
    }

    if (result != DSDPIPE_OK) {
        sa_free(final_output);
        destroy_pipe(pipe);
        return 1;
    }

    /* Preview files to be created */
    {
        uint8_t selected[256];
        size_t sel_count = 0;
        dsdpipe_get_selected_tracks(pipe, selected, 256, &sel_count);

        int has_per_track = opts->out_formats &
            (CLI_FORMAT_AUDIO_MASK & ~(uint32_t)CLI_FORMAT_DSDIFF_EM);
        if (has_per_track && sel_count > 0) {
            printf("\nFiles:\n");
            for (size_t i = 0; i < sel_count; i++) {
                dsdpipe_metadata_t trk_meta = {0};
                dsdpipe_get_track_metadata(pipe, selected[i], &trk_meta);
                char *trk_name = dsdpipe_make_name(DSDPIPE_NAME_TRACK, opts->track_mask,
                                                   &trk_meta, area_name);
                if (!trk_name)
                    trk_name = sa_asprintf("%02u - Track %u",
                                           selected[i], selected[i]);

                if (opts->out_formats & CLI_FORMAT_DSF)
                    printf("  %s.dsf\n", trk_name);
                if (opts->out_formats & CLI_FORMAT_DSDIFF)
                    printf("  %s.dff\n", trk_name);
                if (opts->out_formats & CLI_FORMAT_WAV)
                    printf("  %s.wav\n", trk_name);
                if (opts->out_formats & CLI_FORMAT_FLAC)
                    printf("  %s.flac\n", trk_name);
                if (opts->out_formats & (CLI_FORMAT_WAVPACK | CLI_FORMAT_WAVPACK_PCM))
                    printf("  %s.wv\n", trk_name);

                sa_free(trk_name);
                dsdpipe_metadata_free(&trk_meta);
            }
        }

        if (opts->out_formats & CLI_FORMAT_DSDIFF_EM)
            printf("  %s.dff  [Edit Master]\n", album_base_name);
        if (opts->out_formats & CLI_FORMAT_XML)
            printf("  %s.xml\n", album_base_name);
        if (opts->out_formats & CLI_FORMAT_CUE)
            printf("  %s.cue\n", album_base_name);
        if (opts->disc_log)
            printf("  %s.log\n", album_base_name);
    }

    /* Set up progress context */
    cli_progress_ctx_t prog_ctx = {0};
    prog_ctx.verbose = opts->verbose;
    prog_ctx.start_time_ms = (uint64_t)(sa_gettime_relative() / 1000);
    prog_ctx.last_speed_time_ms = prog_ctx.start_time_ms;
    prog_ctx.last_display_time_ms = prog_ctx.start_time_ms;

    if (opts->show_progress && !copy) {
        dsdpipe_set_progress_callback(pipe, cli_progress_callback, &prog_ctx);
    }

    /* Note DST handling */
    {
        dsdpipe_format_t src_format;
        if (dsdpipe_get_source_format(pipe, &src_format) == DSDPIPE_OK) {
            int needs_pcm = (opts->out_formats & CLI_FORMAT_PCM_MASK) != 0;
            int needs_dsd = (opts->out_formats & CLI_FORMAT_DSD_MASK) != 0;

            if (src_format.type == DSDPIPE_FORMAT_DST) {
                if (needs_pcm && needs_dsd)
                    printf("\nNote: DST source. Decoding to DSD + converting to PCM.\n");
                else if (needs_pcm)
                    printf("\nNote: DST source. Decoding + converting to PCM.\n");
                else
                    printf("\nNote: DST source. Decoding to DSD.\n");
            } else if (needs_pcm) {
                printf("\nNote: DSD-to-PCM conversion for the PCM output.\n");
            }
        }
    }

    /* Build format list for display */
    {
        char format_list[256] = "";
        size_t pos = 0;
        static const struct { uint32_t flag; const char *name; } fmts[] = {
            {CLI_FORMAT_DSF, "DSF"}, {CLI_FORMAT_DSDIFF, "DSDIFF"},
            {CLI_FORMAT_DSDIFF_EM, "Edit Master"}, {CLI_FORMAT_WAV, "WAV"},
            {CLI_FORMAT_FLAC, "FLAC"}, {CLI_FORMAT_WAVPACK, "WavPack"},
            {CLI_FORMAT_WAVPACK_PCM, "WavPack"}, {CLI_FORMAT_XML, "XML"},
            {CLI_FORMAT_CUE, "CUE"}, {CLI_FORMAT_PRINT, "TEXT"},
        };
        for (int i = 0; i < (int)(sizeof(fmts) / sizeof(fmts[0])); i++) {
            if (opts->out_formats & fmts[i].flag) {
                pos += (size_t)snprintf(format_list + pos,
                                         sizeof(format_list) - pos,
                                         "%s%s", pos > 0 ? ", " : "",
                                         fmts[i].name);
            }
        }
        printf("\nConverting to %s...\n", format_list);
    }

    /* Run pipeline */
    uint64_t run_start_ms = (uint64_t)(sa_gettime_relative() / 1000);
    *has_run = true;
    if (cli_is_interrupted()) {
        result = DSDPIPE_ERROR_CANCELLED;
    } else if (copy) {
        result = cli_copy_run_pipe(copy, pipe, opts->show_progress, &prog_ctx.bytes_written);
    } else {
        result = dsdpipe_run(pipe);
    }
    uint64_t run_end_ms = (uint64_t)(sa_gettime_relative() / 1000);

    if (opts->show_progress)
        cli_progress_clear();

    printf("\n");

    /* Print statistics */
    cli_print_statistics(run_start_ms, run_end_ms, prog_ctx.bytes_written);

    if (result == DSDPIPE_ERROR_CANCELLED) {
        printf("Cancelled by user.\n");
    } else if (result != DSDPIPE_OK) {
        cli_error("Conversion failed: %s", dsdpipe_get_error_message(pipe));
        sa_free(final_output);
        destroy_pipe(pipe);
        return 1;
    } else {
        printf("Done!\n");
    }

    /* Cleanup */
    sa_free(final_output);
    destroy_pipe(pipe);

    return (result == DSDPIPE_OK) ? 0 : 1;
}

/**
 * @param copy Where the audio comes from, or NULL for the input path
 * @param has_run Set once the options are fine and the conversion has started
 */
static int do_convert(const convert_opts_t *opts, sacd_copy_t *copy, bool *has_run)
{
    /* The names of these folders are the same as in sacd-vfs */
    static const struct { dsdpipe_channel_type_t type; const char *dir; } areas[] = {
        {DSDPIPE_CHANNEL_STEREO, "Stereo"}, {DSDPIPE_CHANNEL_MULTICHANNEL, "Multi-channel"}
    };
    const bool both = sa_strcasecmp(opts->area, "both") == 0;
    const bool mask_has_area = dsdpipe_mask_has_variable(opts->album_mask, "area");
    dsdpipe_channel_type_t area = DSDPIPE_CHANNEL_STEREO;
    char *album_path = NULL;
    int ret = 0;

    if (!both &&
        cli_parse_area(opts->area, "'stereo', 'multichannel' or 'both'", &area) != 0) {
        return 1;
    }

    /* Validate format-specific options */
    if (opts->write_dst &&
        (opts->out_formats & ~(CLI_FORMAT_DSDIFF | CLI_FORMAT_DSDIFF_EM))) {
        if (opts->out_formats & CLI_FORMAT_DSF)
            cli_warning("DSF does not support DST passthrough. DST will be decoded.");
        if (opts->out_formats & CLI_FORMAT_WAVPACK)
            cli_warning("WavPack does not support DST passthrough. DST will be decoded.");
        if (opts->out_formats & CLI_FORMAT_PCM_MASK)
            cli_warning("PCM formats do not support DST passthrough. DST will be decoded.");
    }

    if ((opts->out_formats & CLI_FORMAT_FLAC) && opts->pcm_bit_depth == 32) {
        cli_warning("FLAC does not support 32-bit. Using 24-bit for FLAC.");
    }

    if (opts->replaygain && !(opts->out_formats & CLI_FORMAT_FLAC)) {
        cli_warning("Only FLAC files get ReplayGain values.");
    }

    if ((opts->out_formats & CLI_FORMAT_FLAC) && !dsdpipe_has_flac_support()) {
        cli_error("FLAC support not available (libFLAC not compiled in).");
        return 1;
    }

    if ((opts->out_formats & (CLI_FORMAT_WAVPACK | CLI_FORMAT_WAVPACK_PCM)) &&
        !dsdpipe_has_wavpack_support()) {
        cli_error("WavPack support not available (libwavpack not compiled in).");
        return 1;
    }

    if (both && cli_is_disc(cli_detect_input_type(opts->input_path))) {
        cli_disc_t disc;

        if (cli_read_disc(opts->input_path, copy, &disc) != 0) {
            cli_error("Failed to read the disc: %s", opts->input_path);
            return 1;
        }
        if (disc.has_stereo && disc.has_multichannel) {
            for (int i = 0; i < 2 && !cli_is_interrupted(); i++) {
                bool area_has_run = false;
                const int area_ret = convert_area(opts, copy, areas[i].type,
                                                  mask_has_area ? NULL : areas[i].dir,
                                                  &album_path, &area_has_run);

                if (mask_has_area) {
                    sa_free(album_path);
                    album_path = NULL;      /* The other area has its own */
                }
                *has_run |= area_has_run;
                ret |= area_ret;
                if (area_ret != 0 && !area_has_run) {
                    break;      /* The other area would only repeat the error */
                }
            }
            sa_free(album_path);
            return cli_is_interrupted() ? 1 : ret;
        }
        area = disc.has_stereo ? DSDPIPE_CHANNEL_STEREO : DSDPIPE_CHANNEL_MULTICHANNEL;
    }

    ret = convert_area(opts, copy, area, NULL, &album_path, has_run);
    sa_free(album_path);
    return ret;
}

static int convert_and_copy(const convert_opts_t *opts)
{
    const cli_input_type_t in_type = cli_detect_input_type(opts->input_path);
    bool has_run = false;
    sacd_copy_t *copy;
    int ret;

    if (in_type != CLI_INPUT_PS3_DEVICE && in_type != CLI_INPUT_NETWORK) {
        cli_error("--save-iso needs a PS3 drive or a network address as input");
        return 1;
    }
    if (opts->list_only) {
        cli_error("--save-iso cannot be used with --list");
        return 1;
    }

    copy = cli_copy_start(opts->input_path, opts->iso_path);
    if (!copy) {
        return 1;
    }
    ret = do_convert(opts, copy, &has_run);
    if (!has_run) {
        sacd_copy_cancel(copy);     /* The user wants to try again with other options */
    }
    return cli_copy_finish(copy, opts->iso_path, opts->show_progress) != 0 ? 1 : ret;
}

/* ==========================================================================
 * Command entry point
 * ========================================================================== */

int cmd_convert(int argc, char *argv[])
{
    convert_opts_t opts = {
        .input_path = NULL,
        .output_dir = NULL,
        .out_formats = 0,
        .area = "stereo",
        .track_spec = "all",
        .pcm_bit_depth = 24,
        .pcm_sample_rate = 0,
        .pcm_quality = DSDPIPE_PCM_QUALITY_NORMAL,
        .pcm_volume = DSDPIPE_PCM_DEFAULT_VOLUME,
        .flac_compression = 5,
        .wavpack_audio = DSDPIPE_WAVPACK_DSD,
        .write_dst = 0,
        .write_id3 = 1,
        .id3_version = DSDPIPE_DEFAULT_ID3_VERSION,
        .album_mask = DSDPIPE_DEFAULT_ALBUM_MASK,
        .track_mask = DSDPIPE_DEFAULT_TRACK_MASK,
        .edit_master_mask = DSDPIPE_DEFAULT_EDIT_MASTER_MASK,
        .list_only = 0,
        .verbose = 0,
        .show_progress = 1
    };

    uint32_t fmt;
    int opt;

    /* Reset getopt state for subcommand parsing */
    optind = 1;

    while ((opt = getopt_long(argc, argv, "f:b:r:q:c:t:a:inlvhA",
                               long_options, NULL)) != -1) {
        switch (opt) {
        /* Output format flags */
        case OPT_DSF:
            opts.out_formats |= CLI_FORMAT_DSF;
            break;
        case OPT_DSDIFF:
        case OPT_DFF:
            opts.out_formats |= CLI_FORMAT_DSDIFF;
            break;
        case OPT_EDIT_MASTER:
        case OPT_EM:
            opts.out_formats |= CLI_FORMAT_DSDIFF_EM;
            break;
        case OPT_WAV:
            opts.out_formats |= CLI_FORMAT_WAV;
            break;
        case OPT_FLAC:
            opts.out_formats |= CLI_FORMAT_FLAC;
            break;
        case OPT_WAVPACK:
            opts.out_formats |= CLI_FORMAT_WAVPACK;
            break;
        case OPT_XML:
            opts.out_formats |= CLI_FORMAT_XML;
            break;
        case OPT_CUE:
        case OPT_CUESHEET:
            opts.out_formats |= CLI_FORMAT_CUE;
            break;
        case OPT_PRINT:
            opts.out_formats |= CLI_FORMAT_PRINT;
            break;

        /* Format via -f */
        case 'f':
            fmt = cli_parse_format(optarg);
            if (fmt == 0) {
                cli_error("Unknown output format: %s", optarg);
                fprintf(stderr, "  Use: dsf, dsdiff, dff, em, wav, flac, wavpack, xml, cue, print\n");
                return 1;
            }
            opts.out_formats |= fmt;
            break;

        /* PCM options */
        case 'b':
            opts.pcm_bit_depth = atoi(optarg);
            if (opts.pcm_bit_depth != 16 && opts.pcm_bit_depth != 24 &&
                opts.pcm_bit_depth != 32) {
                cli_error("Invalid bit depth: %d (use 16, 24, or 32)", opts.pcm_bit_depth);
                return 1;
            }
            break;
        case 'r':
            opts.pcm_sample_rate = atoi(optarg);
            if (opts.pcm_sample_rate < 0) {
                cli_error("Invalid sample rate: %s", optarg);
                return 1;
            }
            break;
        case 'q':
            if (cli_parse_pcm_quality(optarg, &opts.pcm_quality) != 0) {
                cli_error("Unknown quality: %s (use fast, normal, or high)", optarg);
                return 1;
            }
            break;
        case 'c':
            opts.flac_compression = atoi(optarg);
            if (opts.flac_compression < 0 || opts.flac_compression > 8) {
                cli_error("Invalid FLAC compression: %d (use 0-8)",
                          opts.flac_compression);
                return 1;
            }
            break;

        case OPT_VOLUME:
            if (cli_parse_volume(optarg, DSDPIPE_PCM_MIN_VOLUME, DSDPIPE_PCM_MAX_VOLUME,
                                 &opts.pcm_volume) != 0) {
                cli_error("Invalid volume: %s (use %g to %g dB)", optarg,
                          DSDPIPE_PCM_MIN_VOLUME, DSDPIPE_PCM_MAX_VOLUME);
                return 1;
            }
            break;
        case OPT_LFE:
            if (cli_parse_volume(optarg, -DSDPIPE_PCM_MAX_LFE_VOLUME, DSDPIPE_PCM_MAX_LFE_VOLUME,
                                 &opts.pcm_lfe_volume) != 0) {
                cli_error("Invalid LFE volume: %s (use %g to %g dB)", optarg,
                          -DSDPIPE_PCM_MAX_LFE_VOLUME, DSDPIPE_PCM_MAX_LFE_VOLUME);
                return 1;
            }
            break;
        case OPT_FILTER:
            opts.pcm_filter = optarg;
            break;
        case OPT_REPLAYGAIN:
            opts.replaygain = 1;
            break;

        /* WavPack options */
        case OPT_WAVPACK_AUDIO:
            if (strcmp(optarg, "dsd") == 0) {
                opts.wavpack_audio = DSDPIPE_WAVPACK_DSD;
            } else if (strcmp(optarg, "dsd-fast") == 0) {
                opts.wavpack_audio = DSDPIPE_WAVPACK_DSD_FAST;
            } else if (strcmp(optarg, "float") == 0) {
                opts.wavpack_audio = DSDPIPE_WAVPACK_FLOAT;
            } else {
                cli_error("Unknown WavPack audio: %s (use dsd, dsd-fast or float)", optarg);
                return 1;
            }
            break;

        /* DST options */
        case OPT_DST:
            opts.write_dst = 1;
            break;
        case OPT_DECODE_DST:
            opts.write_dst = 0;
            break;

        /* Track/area */
        case 't':
            opts.track_spec = optarg;
            break;
        case 'a':
            opts.area = optarg;
            break;

        case OPT_PAUSES:
            opts.keep_pauses = 1;
            break;

        case OPT_DSF_NOPAD:
            opts.dsf_no_padding = 1;
            break;

        /* Metadata */
        case 'i':
        case OPT_ID3:
            opts.write_id3 = 1;
            break;
        case 'n':
        case OPT_NO_ID3:
            opts.write_id3 = 0;
            break;
        case OPT_ID3_VERSION:
            if (strcmp(optarg, "2.3") == 0) {
                opts.id3_version = 3;
            } else if (strcmp(optarg, "2.4") == 0) {
                opts.id3_version = 4;
            } else {
                cli_error("Invalid ID3 version: %s (use 2.3 or 2.4)", optarg);
                return 1;
            }
            break;

        case OPT_DISC_LOG:
            opts.disc_log = 1;
            break;

        case OPT_SAVE_ISO:
            opts.iso_path = optarg;
            break;

        /* Output directory options */
        case 'A':
            opts.album_mask = DSDPIPE_DEFAULT_ALBUM_MASK;
            break;
        case OPT_ALBUM_FORMAT:
            opts.album_mask = optarg;
            if (!cli_check_name_mask(DSDPIPE_NAME_ALBUM_FOLDER, "--album-format", optarg)) {
                return 1;
            }
            break;
        case OPT_TRACK_FORMAT:
            opts.track_mask = cli_get_track_mask(optarg);
            if (!cli_check_name_mask(DSDPIPE_NAME_TRACK, "--track-format", opts.track_mask)) {
                return 1;
            }
            break;
        case OPT_EM_FORMAT:
            opts.edit_master_mask = optarg;
            if (!cli_check_name_mask(DSDPIPE_NAME_EDIT_MASTER, "--em-format", optarg)) {
                return 1;
            }
            break;

        /* Behavior */
        case OPT_LOG:
            opts.log_path = optarg;
            break;
        case OPT_NO_PROGRESS:
            opts.show_progress = 0;
            break;
        case 'l':
            opts.list_only = 1;
            break;
        case 'v':
            opts.verbose = 1;
            cli_set_verbose(true);
            break;
        case 'h':
            print_convert_help();
            return 0;

        default:
            fprintf(stderr, "Try 'dsdctl convert --help' for usage.\n");
            return 1;
        }
    }

    /* Get positional arguments */
    for (int i = optind; i < argc; i++) {
        if (!opts.input_path)
            opts.input_path = argv[i];
        else if (!opts.output_dir)
            opts.output_dir = argv[i];
    }

    /* Default to DSF if no format specified */
    if (opts.out_formats == 0) {
        opts.out_formats = CLI_FORMAT_DSF;
    }
    if (opts.wavpack_audio == DSDPIPE_WAVPACK_FLOAT &&
        (opts.out_formats & CLI_FORMAT_WAVPACK)) {
        opts.out_formats ^= CLI_FORMAT_WAVPACK | CLI_FORMAT_WAVPACK_PCM;
    }

    /* Validate required arguments */
    if (!opts.input_path) {
        cli_error("No input file specified");
        fprintf(stderr, "Run 'dsdctl convert --help' for usage.\n");
        return 1;
    }

    if (!opts.output_dir && !opts.list_only) {
        cli_error("No output directory specified");
        fprintf(stderr, "Run 'dsdctl convert --help' for usage.\n");
        return 1;
    }

    if (!cli_open_log(opts.log_path, argc, argv)) {
        return 1;
    }
    cli_install_signal_handler();

    bool has_run = false;
    return cli_close_log(opts.iso_path ? convert_and_copy(&opts)
                                       : do_convert(&opts, NULL, &has_run));
}
