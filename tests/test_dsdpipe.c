/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief Conversions of libdsdpipe: PCM length and rate, tracks, DST and DSD outputs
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

#include "dsdpipe_fixtures.h"
#include "dsdpipe_internal.h"
#include "dsf_expected.h"
#include "iso_builder.h"

#include <libdsdiff/dsdiff.h>
#include <libdsdpipe/dsdpipe.h>
#include <libdsdpcm/dsdpcm.h>
#include <libsautil/mem.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <setjmp.h>
#include <cmocka.h>

#define DSD_SILENCE 0x69

/** Named after the artist and title of iso_default_disc() */
#define EDIT_MASTER "master/Test artist - Test album.dff"

static dsdpipe_t *create_pipe(void)
{
    dsdpipe_t *pipe = dsdpipe_create();
    assert_non_null(pipe);
    dsdpipe_set_track_filename_format(pipe, DSDPIPE_TRACK_NUM_ONLY);
    dsdpipe_set_pcm_volume(pipe, 0.0);  /* As libdsdpcm converts */
    return pipe;
}

static void run_and_destroy(dsdpipe_t *pipe)
{
    int result = dsdpipe_run(pipe);
    if (result != DSDPIPE_OK) {
        fail_msg("dsdpipe_run: %s", dsdpipe_get_error_message(pipe));
    }
    dsdpipe_destroy(pipe);
}

static void assert_audio(const uint8_t *actual, size_t actual_size,
                         const uint8_t *expected, size_t expected_size)
{
    assert_int_equal(actual_size, expected_size);
    assert_memory_equal(actual, expected, expected_size);
}

static void assert_dsf(const char *path, const uint8_t *expected, size_t expected_size)
{
    size_t size;
    uint8_t *data = read_dsf(path, &size);
    assert_audio(data, size, expected, expected_size);
    free(data);
}

/* =============================================================================
 * DSD to PCM
 * ===========================================================================*/

/** Convert whole frames between silence with libdsdpcm directly, without its delay */
static float *convert_directly(const uint8_t *dsd, uint32_t frames, uint32_t rate,
                               uint32_t pcm_rate, uint16_t channels)
{
    size_t frame_bytes = dsd_frame_bytes(rate, channels);
    size_t frame_samples = pcm_rate / FRAME_RATE * channels;
    float *pcm = malloc((frames + 2) * frame_samples * sizeof(*pcm));
    uint8_t *silence = malloc(frame_bytes);
    dsdpcm_decoder_t *decoder = dsdpcm_create();
    double delay = 0.0;
    assert_non_null(pcm);
    assert_non_null(silence);
    assert_non_null(decoder);
    memset(silence, 0x69, frame_bytes);
    assert_int_equal(dsdpcm_init(decoder, channels, FRAME_RATE, rate, pcm_rate,
                                 DSDPCM_CONV_MULTISTAGE, DSDPCM_PRECISION_FP32, NULL), DSDPCM_OK);
    assert_int_equal(dsdpcm_get_delay(decoder, &delay), DSDPCM_OK);
    for (uint32_t i = 0; i < frames + 2; i++) {
        const bool is_audio = i > 0 && i <= frames;
        size_t samples = 0;
        assert_int_equal(dsdpcm_convert_fp32(decoder,
                                             is_audio ? dsd + (i - 1) * frame_bytes : silence,
                                             frame_bytes, pcm + i * frame_samples, &samples),
                         DSDPCM_OK);
    }
    dsdpcm_destroy(decoder);
    free(silence);
    memmove(pcm, pcm + frame_samples + (size_t)(delay - 0.5) * channels,
            frames * frame_samples * sizeof(*pcm));
    return pcm;
}

static void check_pcm(uint32_t rate, uint16_t channels, int wav_rate, uint32_t expected_rate)
{
    const uint32_t frames = rate > 2 * DSD64_RATE ? 1 : 3;
    size_t size = frames * dsd_frame_bytes(rate, channels);
    uint8_t *dsd = make_noise(size, rate + channels);
    write_dsf("in.dsf", rate, channels, dsd, size, NULL, 0);

    dsdpipe_t *pipe = create_pipe();
    assert_int_equal(dsdpipe_set_source_dsf(pipe, "in.dsf"), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_wav(pipe, "out", 32, wav_rate), DSDPIPE_OK);
    run_and_destroy(pipe);

    wav_file_t wav = read_wav("out/01.wav");
    assert_int_equal(wav.sample_rate, expected_rate);
    assert_int_equal(wav.channels, channels);
    assert_int_equal(wav.bits, 32);

    float *expected = convert_directly(dsd, frames, rate, expected_rate, channels);
    assert_audio(wav.data, wav.size, (const uint8_t *)expected,
                 (size_t)frames * (expected_rate / FRAME_RATE) * channels * sizeof(float));
    free(expected);
    free_wav(&wav);
    free(dsd);
}

static void test_pcm_length_and_rate(void **state)
{
    (void)state;
    static const uint16_t channels[] = {2, 5, 6};

    for (uint32_t multiple = 1; multiple <= 8; multiple *= 2) {
        for (size_t i = 0; i < sizeof(channels) / sizeof(channels[0]); i++) {
            check_pcm(DSD64_RATE * multiple, channels[i], 0, DSD64_RATE * multiple / 32);
        }
    }
}

static void test_pcm_rate_can_be_chosen(void **state)
{
    (void)state;
    check_pcm(DSD64_RATE, 2, 176400, 176400);
    check_pcm(DSD64_RATE * 2, 2, 88200, 88200);
    check_pcm(DSD64_RATE, 6, 96000, 96000);
}

static void test_flac_length_and_rate(void **state)
{
    (void)state;
    if (!dsdpipe_has_flac_support()) {
        skip();
    }

    for (uint32_t multiple = 1; multiple <= 8; multiple *= 2) {
        const uint32_t rate = DSD64_RATE * multiple;
        const uint32_t frames = 3;
        size_t size = frames * dsd_frame_bytes(rate, 2);
        uint8_t *dsd = make_noise(size, multiple);
        write_dsf("in.dsf", rate, 2, dsd, size, NULL, 0);
        free(dsd);

        dsdpipe_t *pipe = create_pipe();
        assert_int_equal(dsdpipe_set_source_dsf(pipe, "in.dsf"), DSDPIPE_OK);
        assert_int_equal(dsdpipe_add_sink_flac(pipe, "out", 24, 0), DSDPIPE_OK);

        run_and_destroy(pipe);

        /* STREAMINFO: 20 bits rate, 3 bits channels, 5 bits depth, 36 bits length */
        uint8_t *flac = read_file("out/01.flac", &size);
        assert_true(size > 42);
        assert_memory_equal(flac, "fLaC", 4);
        const uint8_t *info = flac + 8 + 10;
        assert_int_equal(info[0] << 12 | info[1] << 4 | info[2] >> 4, rate / 32);
        assert_int_equal((info[2] >> 1 & 7) + 1, 2);
        assert_int_equal((uint32_t)info[4] << 24 | info[5] << 16 | info[6] << 8 | info[7],
                         frames * (rate / 32 / FRAME_RATE));
        free(flac);
    }
}

static void test_pcm_rate_applies_to_flac(void **state)
{
    (void)state;
    if (!dsdpipe_has_flac_support()) {
        skip();
    }

    size_t size = 3 * dsd_frame_bytes(DSD64_RATE, 2);
    uint8_t *dsd = make_noise(size, 5);
    write_dsf("in.dsf", DSD64_RATE, 2, dsd, size, NULL, 0);
    free(dsd);

    dsdpipe_t *pipe = create_pipe();
    assert_int_equal(dsdpipe_set_source_dsf(pipe, "in.dsf"), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_flac(pipe, "out", 24, 0), DSDPIPE_OK);
    assert_int_equal(dsdpipe_set_pcm_sample_rate(pipe, -1), DSDPIPE_ERROR_INVALID_ARG);
    assert_int_equal(dsdpipe_set_pcm_sample_rate(pipe, 176400), DSDPIPE_OK);
    assert_int_equal(dsdpipe_run(pipe), DSDPIPE_OK);

    uint8_t *flac = read_file("out/01.flac", &size);
    const uint8_t *info = flac + 8 + 10;
    assert_int_equal(info[0] << 12 | info[1] << 4 | info[2] >> 4, 176400);
    free(flac);

    /* There is one converter, so a WAV output cannot have another rate */
    assert_int_equal(dsdpipe_add_sink_wav(pipe, "out", 24, 88200), DSDPIPE_OK);
    assert_int_equal(dsdpipe_run(pipe), DSDPIPE_ERROR_INVALID_ARG);
    dsdpipe_destroy(pipe);
}

static void test_48k_family_is_rejected_for_pcm(void **state)
{
    (void)state;
    const uint32_t rate = 3072000;
    size_t size = 2 * dsd_frame_bytes(rate, 2);
    uint8_t *dsd = make_noise(size, 1);
    write_dff_audio("in.dff", rate, 2, false, dsd, 2, NULL, 0);
    free(dsd);

    dsdpipe_t *pipe = create_pipe();
    assert_int_equal(dsdpipe_set_source_dsdiff(pipe, "in.dff"), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_wav(pipe, "out", 24, 0), DSDPIPE_OK);
    assert_int_equal(dsdpipe_run(pipe), DSDPIPE_ERROR_UNSUPPORTED);
    assert_false(file_exists("out/01.wav"));
    dsdpipe_destroy(pipe);
}

static void test_rate_without_whole_frames_is_rejected(void **state)
{
    (void)state;
    static const uint32_t rates[] = {0, 50, 2822401};
    uint8_t *dsd = make_noise(9408, 1);
    const uint8_t *frame = dsd;
    const uint32_t frame_size = 9408;

    for (size_t i = 0; i < sizeof(rates) / sizeof(rates[0]); i++) {
        dff_spec_t spec = {
            .sample_rate = rates[i], .channels = 2, .dst = false,
            .frames = &frame, .frame_sizes = &frame_size, .frame_count = 1
        };
        write_dff("in.dff", &spec);
        dsdpipe_t *pipe = create_pipe();
        assert_int_not_equal(dsdpipe_set_source_dsdiff(pipe, "in.dff"), DSDPIPE_OK);
        assert_int_equal(dsdpipe_get_source_type(pipe), DSDPIPE_SOURCE_NONE);
        dsdpipe_destroy(pipe);
    }
    free(dsd);
}

/** The end of a track that does not fill a frame is converted up to its last sample */
static void test_pcm_tail_of_dsf_track(void **state)
{
    (void)state;
    const size_t frame_bytes = dsd_frame_bytes(DSD64_RATE, 2);
    const size_t size = 2 * frame_bytes + 2002;
    const size_t samples = (size / 2 * 8 + 31) / 32;
    uint8_t *dsd = make_noise(3 * frame_bytes, 11);
    memset(dsd + size, 0x69, 3 * frame_bytes - size);
    write_dsf("in.dsf", DSD64_RATE, 2, dsd, size, NULL, 0);

    dsdpipe_t *pipe = create_pipe();
    assert_int_equal(dsdpipe_set_source_dsf(pipe, "in.dsf"), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_wav(pipe, "out", 32, 0), DSDPIPE_OK);
    run_and_destroy(pipe);

    float *expected = convert_directly(dsd, 3, DSD64_RATE, DSD64_RATE / 32, 2);
    wav_file_t wav = read_wav("out/01.wav");
    assert_audio(wav.data, wav.size, (const uint8_t *)expected, samples * 2 * sizeof(float));
    free_wav(&wav);
    free(expected);
    free(dsd);
}

/** The output has the time of the input: an edge in the middle of the track stays there */
static void test_pcm_is_not_late(void **state)
{
    (void)state;
    static const dsdpipe_pcm_quality_t qualities[] = {
        DSDPIPE_PCM_QUALITY_FAST, DSDPIPE_PCM_QUALITY_NORMAL, DSDPIPE_PCM_QUALITY_HIGH
    };
    static const int rates[] = {44100, 48000, 88200, 192000, 352800};
    const size_t frame_bytes = dsd_frame_bytes(DSD64_RATE, 2);
    uint8_t *dsd = malloc(4 * frame_bytes);
    assert_non_null(dsd);
    memset(dsd, 0x24, 2 * frame_bytes);                     /* a quarter ones */
    memset(dsd + 2 * frame_bytes, 0xDB, 2 * frame_bytes);   /* three quarters */
    write_dsf("in.dsf", DSD64_RATE, 2, dsd, 4 * frame_bytes, NULL, 0);
    free(dsd);

    for (size_t q = 0; q < sizeof(qualities) / sizeof(qualities[0]); q++) {
        for (size_t r = 0; r < sizeof(rates) / sizeof(rates[0]); r++) {
            dsdpipe_t *pipe = create_pipe();
            assert_int_equal(dsdpipe_set_source_dsf(pipe, "in.dsf"), DSDPIPE_OK);
            assert_int_equal(dsdpipe_set_pcm_quality(pipe, qualities[q]), DSDPIPE_OK);
            assert_int_equal(dsdpipe_add_sink_wav(pipe, "out", 32, rates[r]), DSDPIPE_OK);
            run_and_destroy(pipe);

            wav_file_t wav = read_wav("out/01.wav");
            const size_t middle = wav.size / sizeof(float) / 2 / 2;
            size_t edge = middle / 2;
            float left = -1.0f;
            while (left < 0.0f && edge < 2 * middle) {
                memcpy(&left, wav.data + ++edge * 2 * sizeof(float), sizeof(left));
            }
            assert_uint_in_range(edge, middle - 1, middle + 1);
            free_wav(&wav);
        }
    }
}

static void convert_track_to_wav(const char *source, const char *selection, const char *output)
{
    dsdpipe_t *pipe = create_pipe();
    assert_int_equal(dsdpipe_set_source_dsdiff(pipe, source), DSDPIPE_OK);
    assert_int_equal(dsdpipe_select_tracks_str(pipe, selection), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_wav(pipe, output, 32, 0), DSDPIPE_OK);
    run_and_destroy(pipe);
}

/** A track is the same whether it is converted alone, in order or after a later one */
static void test_pcm_of_a_track_does_not_depend_on_the_selection(void **state)
{
    (void)state;
    const uint32_t frames = 9;
    const uint32_t frame_samples = DSD64_RATE / FRAME_RATE;
    uint8_t *dsd = make_noise(frames * dsd_frame_bytes(DSD64_RATE, 2), 6);

    for (int dst = 0; dst <= 1; dst++) {
        /* Only DSD can be split inside a frame. The third track follows on a pause. */
        const uint32_t split = 3 * frame_samples + (dst ? 0 : 800);
        const marker_t markers[] = {
            {MARK_TRACK_START, 0}, {MARK_TRACK_START, split},
            {MARK_TRACK_STOP, 5 * frame_samples}, {MARK_TRACK_START, 7 * frame_samples}
        };
        write_dff_audio("in.dff", DSD64_RATE, 2, dst, dsd, frames, markers, 4);
        convert_track_to_wav("in.dff", "1-3", "album");
        convert_track_to_wav("in.dff", "3,2,1", "backwards");

        float *whole = convert_directly(dsd, frames, DSD64_RATE, DSD64_RATE / 32, 2);
        const size_t starts[] = {0, split / 32, 7 * frame_samples / 32};
        for (int i = 0; i < 3; i++) {
            const char number[] = {(char)('1' + i), 0};
            char name[32];
            convert_track_to_wav("in.dff", number, "alone");

            snprintf(name, sizeof(name), "alone/%02d.wav", i + 1);
            wav_file_t alone = read_wav(name);
            snprintf(name, sizeof(name), "album/%02d.wav", i + 1);
            wav_file_t album = read_wav(name);
            snprintf(name, sizeof(name), "backwards/%02d.wav", i + 1);
            wav_file_t backwards = read_wav(name);

            assert_audio(alone.data, alone.size, album.data, album.size);
            assert_audio(backwards.data, backwards.size, album.data, album.size);
            if (starts[i] % (frame_samples / 32) == 0) {
                /* In step with the frames, so equal to one long conversion */
                assert_memory_equal(album.data, whole + 2 * starts[i], album.size);
            }
            free_wav(&alone);
            free_wav(&album);
            free_wav(&backwards);
        }
        free(whole);
    }
    free(dsd);
}

/** Adjacent tracks converted in one run are one continuous conversion */
static void test_pcm_tracks_join_without_gap(void **state)
{
    (void)state;
    const uint32_t frames = 6;
    const uint32_t frame_samples = DSD64_RATE / FRAME_RATE;
    size_t size = frames * dsd_frame_bytes(DSD64_RATE, 2);
    uint8_t *dsd = make_noise(size, 5);
    const marker_t markers[] = {
        {MARK_TRACK_START, 0}, {MARK_TRACK_START, 4 * frame_samples}
    };
    write_dff_audio("in.dff", DSD64_RATE, 2, false, dsd, frames, markers, 2);

    dsdpipe_t *pipe = create_pipe();
    assert_int_equal(dsdpipe_set_source_dsdiff(pipe, "in.dff"), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_wav(pipe, "out", 32, 0), DSDPIPE_OK);
    run_and_destroy(pipe);

    float *expected = convert_directly(dsd, frames, DSD64_RATE, DSD64_RATE / 32, 2);
    const size_t frame_bytes = DSD64_RATE / 32 / FRAME_RATE * 2 * sizeof(float);
    wav_file_t first = read_wav("out/01.wav");
    wav_file_t second = read_wav("out/02.wav");
    assert_audio(first.data, first.size, (const uint8_t *)expected, 4 * frame_bytes);
    assert_audio(second.data, second.size, (const uint8_t *)expected + 4 * frame_bytes,
                 2 * frame_bytes);
    free_wav(&first);
    free_wav(&second);
    free(expected);
    free(dsd);
}

/* =============================================================================
 * Tracks
 * ===========================================================================*/

static void check_track_order(bool dst)
{
    const uint32_t frames = 7;
    const uint32_t frame_samples = DSD64_RATE / FRAME_RATE;
    const size_t frame_bytes = dsd_frame_bytes(DSD64_RATE, 2);
    uint8_t *dsd = make_noise(frames * frame_bytes, 2);
    const marker_t markers[] = {
        {MARK_TRACK_START, 0}, {MARK_TRACK_STOP, 3 * frame_samples},
        {MARK_TRACK_START, 4 * frame_samples}, {MARK_TRACK_STOP, 7 * frame_samples}
    };
    write_dff_audio("in.dff", DSD64_RATE, 2, dst, dsd, frames, markers, 4);

    dsdpipe_t *pipe = create_pipe();
    assert_int_equal(dsdpipe_set_source_dsdiff(pipe, "in.dff"), DSDPIPE_OK);
    assert_int_equal(dsdpipe_select_tracks_str(pipe, "2,1"), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_dsf(pipe, "out", false), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_dsdiff(pipe, "master", false, true, false), DSDPIPE_OK);
    run_and_destroy(pipe);

    assert_dsf("out/01.dsf", dsd, 3 * frame_bytes);
    assert_dsf("out/02.dsf", dsd + 4 * frame_bytes, 3 * frame_bytes);
    free(dsd);
}

static void test_track_order_dsd(void **state)
{
    (void)state;
    check_track_order(false);
}

static void test_track_order_dst_without_index(void **state)
{
    (void)state;
    check_track_order(true);
}

static void test_edit_master_without_stop_markers(void **state)
{
    (void)state;
    const uint32_t frame_samples = DSD64_RATE / FRAME_RATE;
    const size_t frame_bytes = dsd_frame_bytes(DSD64_RATE, 2);
    uint8_t *dsd = make_noise(5 * frame_bytes, 3);
    /* The second track starts inside a frame, the third behind the audio */
    const marker_t markers[] = {
        {MARK_TRACK_START, 0}, {MARK_TRACK_START, 2 * frame_samples + 80},
        {MARK_TRACK_START, 9 * frame_samples}
    };
    write_dff_audio("in.dff", DSD64_RATE, 2, false, dsd, 5, markers, 3);

    dsdpipe_t *pipe = create_pipe();
    assert_int_equal(dsdpipe_set_source_dsdiff(pipe, "in.dff"), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_dsf(pipe, "out", false), DSDPIPE_OK);
    run_and_destroy(pipe);

    const size_t split = 2 * frame_bytes + 80 / 8 * 2;
    assert_dsf("out/01.dsf", dsd, split);
    assert_dsf("out/02.dsf", dsd + split, 5 * frame_bytes - split);
    assert_dsf("out/03.dsf", dsd, 0);
    free(dsd);
}

static void test_zero_length_track(void **state)
{
    (void)state;
    const uint32_t frame_samples = DSD64_RATE / FRAME_RATE;
    const size_t frame_bytes = dsd_frame_bytes(DSD64_RATE, 2);
    uint8_t *dsd = make_noise(4 * frame_bytes, 4);
    const marker_t markers[] = {
        {MARK_TRACK_START, 0}, {MARK_TRACK_START, 4 * frame_samples}
    };

    for (int dst = 0; dst <= 1; dst++) {
        write_dff_audio("in.dff", DSD64_RATE, 2, dst, dsd, 4, markers, 2);

        dsdpipe_t *pipe = create_pipe();
        assert_int_equal(dsdpipe_set_source_dsdiff(pipe, "in.dff"), DSDPIPE_OK);
        assert_int_equal(dsdpipe_select_tracks_str(pipe, "2,1"), DSDPIPE_OK);
        assert_int_equal(dsdpipe_add_sink_wav(pipe, "out", 24, 0), DSDPIPE_OK);
        assert_int_equal(dsdpipe_add_sink_dsf(pipe, "out", false), DSDPIPE_OK);
        assert_int_equal(dsdpipe_add_sink_dsdiff(pipe, "out", dst, false, false), DSDPIPE_OK);
        run_and_destroy(pipe);

        wav_file_t wav = read_wav("out/02.wav");
        assert_int_equal(wav.size, 0);
        assert_int_equal(wav.sample_rate, DSD64_RATE / 32);
        free_wav(&wav);
        assert_dsf("out/01.dsf", dsd, 4 * frame_bytes);
    }
    free(dsd);
}

static void test_255_tracks(void **state)
{
    (void)state;
    enum { TRACKS = 255 };
    const uint32_t frame_samples = DSD64_RATE / FRAME_RATE;
    uint8_t *dsd = make_noise(TRACKS * dsd_frame_bytes(DSD64_RATE, 1), 6);
    marker_t markers[TRACKS];
    uint8_t tracks[TRACKS] = {0};
    size_t count = 0;

    for (uint32_t i = 0; i < TRACKS; i++) {
        markers[i] = (marker_t){MARK_TRACK_START, i * frame_samples};
    }
    write_dff_audio("in.dff", DSD64_RATE, 1, false, dsd, TRACKS, markers, TRACKS);
    free(dsd);

    static const char *const selections[] = {NULL, "all", "1-255"};
    for (size_t i = 0; i < sizeof(selections) / sizeof(selections[0]); i++) {
        dsdpipe_t *pipe = create_pipe();
        assert_int_equal(dsdpipe_set_source_dsdiff(pipe, "in.dff"), DSDPIPE_OK);
        assert_int_equal(selections[i] ? dsdpipe_select_tracks_str(pipe, selections[i])
                                       : dsdpipe_select_all_tracks(pipe), DSDPIPE_OK);
        assert_int_equal(dsdpipe_get_selected_tracks(pipe, tracks, TRACKS, &count), DSDPIPE_OK);
        assert_int_equal(count, TRACKS);
        assert_int_equal(tracks[TRACKS - 1], TRACKS);
        dsdpipe_destroy(pipe);
    }
}

/* =============================================================================
 * DST
 * ===========================================================================*/

/** Every output of a DST source gets all frames, whatever stage it needs */
static void check_dst_outputs(uint16_t channels, uint32_t frames)
{
    const size_t frame_bytes = dsd_frame_bytes(DSD64_RATE, channels);
    uint8_t *dsd = make_noise(frames * frame_bytes, channels);
    write_dff_audio("in.dff", DSD64_RATE, channels, true, dsd, frames, NULL, 0);

    dsdpipe_t *pipe = create_pipe();
    assert_int_equal(dsdpipe_set_source_dsdiff(pipe, "in.dff"), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_dsdiff(pipe, "dst", true, false, false), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_dsdiff(pipe, "dsd", false, false, false), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_dsf(pipe, "dsf", false), DSDPIPE_OK);
    run_and_destroy(pipe);

    size_t size;
    uint32_t count;
    uint8_t *passed = read_dff("dst/01.dff", true, &size, &count);
    assert_int_equal(count, frames);
    assert_int_equal(size, frames * (frame_bytes + 1));
    for (uint32_t i = 0; i < frames; i++) {
        const uint8_t *frame = passed + i * (frame_bytes + 1);
        assert_int_equal(frame[0], 0);
        assert_memory_equal(frame + 1, dsd + i * frame_bytes, frame_bytes);
    }
    free(passed);

    uint8_t *decoded = read_dff("dsd/01.dff", false, &size, NULL);
    assert_audio(decoded, size, dsd, frames * frame_bytes);
    free(decoded);

    assert_dsf("dsf/01.dsf", dsd, frames * frame_bytes);
    free(dsd);
}

static void test_dst_and_dsd_outputs(void **state)
{
    (void)state;
    check_dst_outputs(2, 5);
    check_dst_outputs(6, 5);
}

/** More frames than are decoded at a time on most machines */
static void test_dst_track_longer_than_a_batch(void **state)
{
    (void)state;
    check_dst_outputs(1, 1200);
}

static void test_dst_and_pcm_outputs(void **state)
{
    (void)state;
    const uint32_t frames = 3;
    const size_t frame_bytes = dsd_frame_bytes(DSD64_RATE, 2);
    uint8_t *dsd = make_noise(frames * frame_bytes, 9);
    write_dff_audio("in.dff", DSD64_RATE, 2, true, dsd, frames, NULL, 0);

    dsdpipe_t *pipe = create_pipe();
    assert_int_equal(dsdpipe_set_source_dsdiff(pipe, "in.dff"), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_wav(pipe, "out", 32, 0), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_dsdiff(pipe, "out", true, false, false), DSDPIPE_OK);
    run_and_destroy(pipe);

    float *expected = convert_directly(dsd, frames, DSD64_RATE, DSD64_RATE / 32, 2);
    wav_file_t wav = read_wav("out/01.wav");
    assert_audio(wav.data, wav.size, (const uint8_t *)expected,
                 (size_t)frames * (DSD64_RATE / 32 / FRAME_RATE) * 2 * sizeof(float));
    free_wav(&wav);
    free(expected);

    size_t size;
    uint32_t count;
    free(read_dff("out/01.dff", true, &size, &count));
    assert_int_equal(count, frames);
    free(dsd);
}

/** Frames without usable data become silence, so the frames behind them keep their time */
static void test_unusable_dst_frames_become_silence(void **state)
{
    (void)state;
    enum { FRAMES = 5, EMPTY = 1, DAMAGED = 3 };
    /* A compressed frame that ends in its header */
    static const uint8_t damaged[] = {0xFF, 0xFF, 0xFF, 0xFF};
    const size_t frame_bytes = dsd_frame_bytes(DSD64_RATE, 2);
    uint8_t *dsd = make_noise(FRAMES * frame_bytes, 7);
    uint8_t *stored = calloc(FRAMES, frame_bytes + 1);
    const uint8_t *frames[FRAMES];
    uint32_t sizes[FRAMES];
    assert_non_null(stored);

    for (int i = 0; i < FRAMES; i++) {
        uint8_t *frame = stored + (size_t)i * (frame_bytes + 1);
        memcpy(frame + 1, dsd + (size_t)i * frame_bytes, frame_bytes);
        frames[i] = frame;
        sizes[i] = (uint32_t)frame_bytes + 1;
    }
    sizes[EMPTY] = 0;
    frames[DAMAGED] = damaged;
    sizes[DAMAGED] = sizeof(damaged);

    dff_spec_t spec = {
        .sample_rate = DSD64_RATE, .channels = 2, .dst = true,
        .frames = frames, .frame_sizes = sizes, .frame_count = FRAMES
    };
    write_dff("in.dff", &spec);

    dsdpipe_t *pipe = create_pipe();
    assert_int_equal(dsdpipe_set_source_dsdiff(pipe, "in.dff"), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_dsf(pipe, "out", false), DSDPIPE_OK);
    run_and_destroy(pipe);

    memset(dsd + EMPTY * frame_bytes, DSD_SILENCE, frame_bytes);
    memset(dsd + DAMAGED * frame_bytes, DSD_SILENCE, frame_bytes);
    assert_dsf("out/01.dsf", dsd, FRAMES * frame_bytes);

    free(stored);
    free(dsd);
}

/** Undecodable audio is not reported as a silent track */
static void test_track_without_decodable_frames_is_an_error(void **state)
{
    (void)state;
    static const uint8_t damaged[] = {0xFF, 0xFF, 0xFF, 0xFF};
    static const uint8_t *const frames[] = {damaged, damaged, damaged};
    static const uint32_t sizes[] = {sizeof(damaged), sizeof(damaged), sizeof(damaged)};
    const dff_spec_t spec = {
        .sample_rate = DSD64_RATE, .channels = 2, .dst = true,
        .frames = frames, .frame_sizes = sizes, .frame_count = 3
    };
    write_dff("in.dff", &spec);

    for (int pass_through = 0; pass_through < 2; pass_through++) {
        dsdpipe_t *pipe = create_pipe();
        assert_int_equal(dsdpipe_set_source_dsdiff(pipe, "in.dff"), DSDPIPE_OK);
        assert_int_equal(dsdpipe_add_sink_dsdiff(pipe, "out", pass_through, false, false),
                         DSDPIPE_OK);
        assert_int_equal(dsdpipe_run(pipe), pass_through ? DSDPIPE_OK : DSDPIPE_ERROR_DST_DECODE);
        dsdpipe_destroy(pipe);
    }
}

/* =============================================================================
 * Metadata of the source
 * ===========================================================================*/

/** Edit master with two tracks of a frame, whose tags all have the same track number */
static void write_edit_master(const char *title)
{
    const uint32_t frame_bytes = (uint32_t)dsd_frame_bytes(DSD64_RATE, 2);
    const uint32_t frame_samples = DSD64_RATE / FRAME_RATE;
    uint8_t *dsd = make_noise(2 * (size_t)frame_bytes, 3);
    dsdpipe_metadata_t metadata;
    dsdiff_t *file = NULL;
    uint32_t written;
    uint8_t *tag;
    size_t size;

    dsdpipe_metadata_init(&metadata);
    assert_int_equal(dsdpipe_id3_render(&metadata, 1, &tag, &size), DSDPIPE_OK);
    assert_int_equal(dsdiff_new(&file), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_create(file, "in.dff", DSDIFF_AUDIO_DSD, 2, 1, DSD64_RATE),
                     DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_write_dsd_data(file, dsd, 2 * frame_bytes, &written), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_set_id3_tag(file, tag, (uint32_t)size), DSDIFF_SUCCESS);
    for (uint32_t i = 0; i < 2; i++) {
        const dsdiff_marker_t marker = {
            .time.samples = i * frame_samples,
            .mark_type = DSDIFF_MARK_TRACK_START,
            .text_length = (uint32_t)strlen(title),
            .marker_text = (char *)title
        };
        assert_int_equal(dsdiff_add_dsd_marker(file, &marker), DSDIFF_SUCCESS);
        assert_int_equal(dsdiff_set_track_id3_tag(file, i, tag, (uint32_t)size), DSDIFF_SUCCESS);
    }
    assert_int_equal(dsdiff_finalize(file), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_close(file), DSDIFF_SUCCESS);
    free(tag);
    free(dsd);
}

/** The second track would replace the file of the first */
static void test_equal_track_numbers_in_tags(void **state)
{
    (void)state;
    write_edit_master("Title");

    dsdpipe_t *pipe = create_pipe();
    assert_int_equal(dsdpipe_set_source_dsdiff(pipe, "in.dff"), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_dsf(pipe, "out", false), DSDPIPE_OK);
    run_and_destroy(pipe);
    assert_true(file_exists("out/01.dsf"));
    assert_true(file_exists("out/02.dsf"));
}

static bool contains(const uint8_t *data, size_t size, const char *text)
{
    const size_t length = strlen(text);

    for (size_t i = 0; i + length <= size; i++) {
        if (memcmp(data + i, text, length) == 0) {
            return true;
        }
    }
    return false;
}

static void assert_third_of_nine(dsdpipe_t *pipe)
{
    dsdpipe_metadata_t metadata;

    assert_int_equal(dsdpipe_get_track_metadata(pipe, 1, &metadata), DSDPIPE_OK);
    assert_int_equal(metadata.track_number, 3);
    assert_int_equal(metadata.track_total, 9);
    dsdpipe_metadata_free(&metadata);
}

/** Files of one track, converted into the same folder, would replace each other as 01 */
static void test_file_with_one_track_keeps_its_number(void **state)
{
    (void)state;
    const size_t size = dsd_frame_bytes(DSD64_RATE, 2);
    uint8_t *dsd = make_noise(size, 5);
    dsdpipe_metadata_t metadata;
    uint8_t *tag;
    size_t tag_size;

    dsdpipe_metadata_init(&metadata);
    metadata.track_total = 9;
    assert_int_equal(dsdpipe_id3_render(&metadata, 3, &tag, &tag_size), DSDPIPE_OK);
    write_dsf("in.dsf", DSD64_RATE, 2, dsd, size, tag, tag_size);
    free(tag);
    free(dsd);

    dsdpipe_t *pipe = create_pipe();
    assert_int_equal(dsdpipe_set_source_dsf(pipe, "in.dsf"), DSDPIPE_OK);
    assert_third_of_nine(pipe);
    assert_int_equal(dsdpipe_add_sink_dsf(pipe, "out", true), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_dsdiff(pipe, "out", false, false, true), DSDPIPE_OK);
    if (dsdpipe_has_flac_support()) {
        assert_int_equal(dsdpipe_add_sink_flac(pipe, "out", 24, 0), DSDPIPE_OK);
    }
    run_and_destroy(pipe);

    pipe = create_pipe();
    assert_int_equal(dsdpipe_set_source_dsf(pipe, "out/03.dsf"), DSDPIPE_OK);
    assert_third_of_nine(pipe);
    dsdpipe_destroy(pipe);

    pipe = create_pipe();
    assert_int_equal(dsdpipe_set_source_dsdiff(pipe, "out/03.dff"), DSDPIPE_OK);
    assert_third_of_nine(pipe);
    dsdpipe_destroy(pipe);

    if (dsdpipe_has_flac_support()) {
        size_t flac_size;
        uint8_t *flac = read_file("out/03.flac", &flac_size);
        assert_true(contains(flac, flac_size, "TRACKNUMBER=3/9"));
        free(flac);
    }
}

static void test_title_that_is_not_utf8(void **state)
{
    (void)state;
    static const char *const titles[][2] = {
        {"Caf\xE9", "TITLE=Caf\xC3\xA9"},                      /* Latin-1 */
        {"Caf\xC3\xA9 \xE2\x99\xAB", "TITLE=Caf\xC3\xA9 \xE2\x99\xAB"}   /* UTF-8 */
    };
    if (!dsdpipe_has_flac_support()) {
        skip();
    }

    for (size_t i = 0; i < 2; i++) {
        size_t size;
        write_edit_master(titles[i][0]);

        dsdpipe_t *pipe = create_pipe();
        assert_int_equal(dsdpipe_set_source_dsdiff(pipe, "in.dff"), DSDPIPE_OK);
        assert_int_equal(dsdpipe_add_sink_flac(pipe, "out", 24, 0), DSDPIPE_OK);
        run_and_destroy(pipe);

        uint8_t *flac = read_file("out/01.flac", &size);
        assert_true(contains(flac, size, titles[i][1]));
        free(flac);
    }
}

/* =============================================================================
 * WAV files with more than 4 GiB
 * ===========================================================================*/

/** The container is chosen before the audio is written, from the length of the track */
static void test_wav_container_for_the_length(void **state)
{
    (void)state;
    /* 88200 Hz, 6 channels and 4 bytes: 4 GiB are 2029 seconds */
    static const struct {
        double seconds;
        const char *id;
    } tracks[] = {{1800, "RIFF"}, {2040, "RF64"}, {20000, "RF64"}};
    const dsdpipe_sink_config_t config = {
        .type = DSDPIPE_SINK_WAV, .path = (char *)"out",
        .names = {.type = DSDPIPE_NAME_TRACK, .mask = "%track%"},
        .opts.wav = {.bit_depth = 32}
    };
    const dsdpipe_format_t format = {
        .type = DSDPIPE_FORMAT_PCM_FLOAT32, .sample_rate = 88200, .channel_count = 6,
        .bits_per_sample = 32, .frame_rate = FRAME_RATE
    };
    static float samples[6 * 4] = {0.5f};
    dsdpipe_buffer_t buffer = {
        .data = (uint8_t *)samples, .size = sizeof(samples), .capacity = sizeof(samples),
        .format = format
    };
    dsdpipe_sink_t *sink = NULL;

    assert_int_equal(dsdpipe_sink_wav_create(&sink, &config), DSDPIPE_OK);
    assert_int_equal(sink->ops->open(sink->ctx, "out", &format, NULL), DSDPIPE_OK);
    for (uint8_t i = 0; i < 3; i++) {
        dsdpipe_metadata_t metadata;
        char path[32];
        size_t size;

        dsdpipe_metadata_init(&metadata);
        metadata.track_number = i + 1;
        metadata.duration_seconds = tracks[i].seconds;
        assert_int_equal(sink->ops->track_start(sink->ctx, i + 1, &metadata), DSDPIPE_OK);
        assert_int_equal(sink->ops->write_frame(sink->ctx, &buffer), DSDPIPE_OK);
        assert_int_equal(sink->ops->track_end(sink->ctx, i + 1), DSDPIPE_OK);

        snprintf(path, sizeof(path), "out/%02d.wav", i + 1);
        uint8_t *file = read_file(path, &size);
        assert_memory_equal(file, tracks[i].id, 4);
        assert_memory_equal(file + size - sizeof(samples), samples, sizeof(samples));
        if (strcmp(tracks[i].id, "RF64") == 0) {
            /* 64-bit sizes of the file and of the audio */
            assert_memory_equal(file + 12, "ds64", 4);
            assert_int_equal(file[20] | file[21] << 8, size - 8);
            assert_int_equal(file[28] | file[29] << 8, sizeof(samples));
        }
        free(file);
    }
    dsdpipe_sink_destroy(sink);
}

/* =============================================================================
 * SACD images
 * ===========================================================================*/

/* Frames in the area: tracks at 5 to 24 and 25 to 32 */
static const iso_track_t s_sacd_tracks[] = {
    {.pause = 5, .frames = 20, .title = "First"}, {.frames = 8, .title = "Second"}
};

static void set_sacd_area(iso_area_t *area, int channels, frame_format_t format)
{
    area->channels = channels;
    area->format = format;
    area->tracks = s_sacd_tracks;
    area->track_count = 2;
    area->get_frame =
        format == FRAME_FORMAT_DST ? dsf_expected_dst_frame : dsf_expected_dsd_frame;
    area->opaque = area;
}

static dsdpipe_t *open_sacd(dsdpipe_channel_type_t type)
{
    dsdpipe_t *pipe = create_pipe();

    assert_int_equal(dsdpipe_set_source_sacd(pipe, "disc.iso", type), DSDPIPE_OK);
    assert_int_equal(dsdpipe_set_track_filename_format(pipe, DSDPIPE_TRACK_NUM_ONLY), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_dsf(pipe, "out", false), DSDPIPE_OK);
    return pipe;
}

static void assert_sacd_track(const char *path, int channels, uint32_t first, uint32_t frames,
                              bool (*is_silent)(uint32_t frame))
{
    dsf_expected_t expected;
    size_t size;
    uint8_t *actual = read_file(path, &size);

    dsf_expected_build(&expected, channels, first, frames, is_silent, NULL, 0);
    assert_int_equal(size, expected.size);
    assert_memory_equal(actual, expected.data, size);
    dsf_expected_free(&expected);
    free(actual);
}

static void test_sacd_areas(void **state)
{
    iso_disc_t disc;
    iso_image_t image = {0};
    (void)state;

    iso_default_disc(&disc, FRAME_FORMAT_DSD_3_IN_14);
    set_sacd_area(&disc.stereo, 2, FRAME_FORMAT_DSD_3_IN_14);
    set_sacd_area(&disc.multichannel, 6, FRAME_FORMAT_DST);
    iso_build(&disc, &image);
    assert_true(iso_write(&image, "disc.iso", 0, 0));
    iso_free(&image);

    run_and_destroy(open_sacd(DSDPIPE_CHANNEL_STEREO));
    assert_sacd_track("out/01.dsf", 2, 5, 20, NULL);
    assert_sacd_track("out/02.dsf", 2, 25, 8, NULL);
    run_and_destroy(open_sacd(DSDPIPE_CHANNEL_MULTICHANNEL));
    assert_sacd_track("out/01.dsf", 6, 5, 20, NULL);
    assert_sacd_track("out/02.dsf", 6, 25, 8, NULL);
}

static void convert_sacd_to_wav(dsdpipe_channel_type_t type, const char *selection,
                                const char *output)
{
    dsdpipe_t *pipe = create_pipe();
    assert_int_equal(dsdpipe_set_source_sacd(pipe, "disc.iso", type), DSDPIPE_OK);
    assert_int_equal(dsdpipe_set_track_filename_format(pipe, DSDPIPE_TRACK_NUM_ONLY), DSDPIPE_OK);
    assert_int_equal(dsdpipe_select_tracks_str(pipe, selection), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_wav(pipe, output, 32, 0), DSDPIPE_OK);
    run_and_destroy(pipe);
}

static void test_pcm_of_an_sacd_track_uses_the_audio_around_it(void **state)
{
    static const dsdpipe_channel_type_t types[] = {
        DSDPIPE_CHANNEL_STEREO, DSDPIPE_CHANNEL_MULTICHANNEL
    };
    const iso_track_t whole_area = {.frames = 33, .title = "All"};
    iso_disc_t disc;
    iso_image_t image = {0};
    (void)state;

    iso_default_disc(&disc, FRAME_FORMAT_DSD_3_IN_14);
    set_sacd_area(&disc.stereo, 2, FRAME_FORMAT_DSD_3_IN_14);
    set_sacd_area(&disc.multichannel, 5, FRAME_FORMAT_DST);
    iso_build(&disc, &image);
    assert_true(iso_write(&image, "disc.iso", 0, 0));
    iso_free(&image);
    convert_sacd_to_wav(types[0], "2", "stereo");
    convert_sacd_to_wav(types[1], "2", "multichannel");

    disc.stereo.tracks = disc.multichannel.tracks = &whole_area;
    disc.stereo.track_count = disc.multichannel.track_count = 1;
    iso_build(&disc, &image);
    assert_true(iso_write(&image, "disc.iso", 0, 0));
    iso_free(&image);

    for (int i = 0; i < 2; i++) {
        const size_t frame_bytes = DSD64_RATE / 32 / FRAME_RATE * (i == 0 ? 2 : 5) * sizeof(float);
        convert_sacd_to_wav(types[i], "1", "whole");
        wav_file_t whole = read_wav("whole/01.wav");
        wav_file_t track = read_wav(i == 0 ? "stereo/02.wav" : "multichannel/02.wav");
        assert_audio(track.data, track.size, whole.data + 25 * frame_bytes, 8 * frame_bytes);
        free_wav(&whole);
        free_wav(&track);
    }
}

/** A damaged frame behind a track is no damage of that track */
static void test_damage_around_a_track_is_not_counted(void **state)
{
    static const iso_track_t tracks[] = {{.frames = 24}, {.frames = 6}};
    dsdpipe_track_result_t result;
    iso_disc_t disc;
    iso_image_t image = {0};
    (void)state;

    iso_default_disc(&disc, FRAME_FORMAT_DSD_3_IN_14);
    set_sacd_area(&disc.stereo, 2, FRAME_FORMAT_DSD_3_IN_14);
    disc.stereo.tracks = tracks;
    iso_build(&disc, &image);
    image.sectors = image.stereo.audio_start + 24 / 3 * 14;
    assert_true(iso_write(&image, "disc.iso", 0, 0));
    iso_free(&image);

    dsdpipe_t *pipe = open_sacd(DSDPIPE_CHANNEL_STEREO);
    assert_int_equal(dsdpipe_add_sink_wav(pipe, "out", 24, 0), DSDPIPE_OK);
    assert_int_equal(dsdpipe_select_tracks_str(pipe, "1"), DSDPIPE_OK);
    assert_int_equal(dsdpipe_run(pipe), DSDPIPE_OK);
    assert_int_equal(dsdpipe_get_track_result(pipe, 1, &result), DSDPIPE_OK);
    assert_true(result.is_complete);
    assert_int_equal(result.frames_done, 24);
    assert_int_equal(result.unreadable_frames, 0);
    dsdpipe_destroy(pipe);
}

static uint32_t s_first_silent;

static bool is_silent(uint32_t frame)
{
    return frame >= s_first_silent;
}

/** @param frames_left A multiple of 3, because plain DSD has three frames in 14 sectors */
static void check_truncated_sacd(uint32_t frames_left, bool second_track_readable)
{
    iso_disc_t disc;
    iso_image_t image = {0};

    iso_default_disc(&disc, FRAME_FORMAT_DSD_3_IN_14);
    set_sacd_area(&disc.stereo, 2, FRAME_FORMAT_DSD_3_IN_14);
    iso_build(&disc, &image);
    image.sectors = image.stereo.audio_start + frames_left / 3 * 14;
    assert_true(iso_write(&image, "disc.iso", 0, 0));
    iso_free(&image);

    s_first_silent = frames_left;
    dsdpipe_t *pipe = open_sacd(DSDPIPE_CHANNEL_STEREO);
    assert_int_equal(dsdpipe_run(pipe), second_track_readable ? DSDPIPE_OK : DSDPIPE_ERROR_READ);
    dsdpipe_destroy(pipe);
    assert_sacd_track("out/01.dsf", 2, 5, 20, is_silent);
    assert_sacd_track("out/02.dsf", 2, 25, 8, is_silent);
}

static void test_unreadable_sacd_frames_become_silence(void **state)
{
    (void)state;
    check_truncated_sacd(27, true);
}

static void test_sacd_track_that_is_gone_is_an_error(void **state)
{
    (void)state;
    check_truncated_sacd(12, false);
}

/* =============================================================================
 * CUE sheets and pauses
 * ===========================================================================*/

/* Frames in the area: tracks at 5 to 24, 28 to 36 and 39 to 50 */
static const iso_track_t s_paused_tracks[] = {
    {.pause = 5, .frames = 20, .title = "First"},
    {.pause = 3, .frames = 9, .title = "Second"},
    {.pause = 2, .frames = 12, .title = "Third"}
};

static void write_paused_disc(frame_format_t format)
{
    iso_disc_t disc;
    iso_image_t image = {0};

    iso_default_disc(&disc, format);
    set_sacd_area(&disc.stereo, 2, format);
    disc.stereo.tracks = s_paused_tracks;
    disc.stereo.track_count = 3;
    iso_build(&disc, &image);
    assert_true(iso_write(&image, "disc.iso", 0, 0));
    iso_free(&image);
}

/** Positions of a track in an Edit Master, in frames */
typedef struct {
    int number;
    uint32_t start;
    uint32_t stop;
} position_t;

static uint64_t marker_time(const dsdiff_marker_t *marker)
{
    uint64_t seconds = marker->time.hours * 3600u + marker->time.minutes * 60u +
                       marker->time.seconds;
    return seconds * DSD64_RATE + marker->time.samples;
}

static void assert_marker(dsdiff_t *file, int index, dsdiff_mark_type_t type, uint32_t frame)
{
    const int32_t frame_samples = DSD64_RATE / FRAME_RATE;
    dsdiff_marker_t marker = {0};

    assert_int_equal(dsdiff_get_dsd_marker(file, index, &marker), DSDIFF_SUCCESS);
    assert_int_equal(marker.mark_type, type);
    assert_int_equal(marker.mark_channel, DSDIFF_MARK_CHANNEL_ALL);
    assert_int_equal(marker_time(&marker) + marker.offset, (uint64_t)frame * frame_samples);
    assert_int_equal(marker.offset % frame_samples, 0);
    /* Sadie warns about an old Edit Master if there is no offset */
    assert_int_not_equal(marker.offset, 0);
    sa_free(marker.marker_text);
}

/**
 * The rules for an Edited Master in the DSDIFF specification: an ID, a start time,
 * and no two markers at the same time except for ProgramStart
 */
static void assert_markers(const char *path, const position_t *tracks, int count)
{
    dsdiff_t *file = NULL;
    dsdiff_timecode_t start;
    char id[64] = "";
    uint32_t id_size = sizeof(id);
    int marker_count = 0, index = 0;

    assert_int_equal(dsdiff_new(&file), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_open(file, path), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_get_emid(file, &id_size, id), DSDIFF_SUCCESS);
    assert_true(strlen(id) > 0);
    assert_int_equal(dsdiff_get_start_timecode(file, &start), DSDIFF_SUCCESS);
    assert_int_equal(start.hours + start.minutes + start.seconds + start.samples, 0);

    assert_int_equal(dsdiff_get_dsd_marker_count(file, &marker_count), DSDIFF_SUCCESS);
    assert_marker(file, index++, DSDIFF_MARK_PROGRAM_START, 0);
    for (int i = 0; i < count; i++) {
        assert_marker(file, index++, DSDIFF_MARK_TRACK_START, tracks[i].start);
        if (i == count - 1 || tracks[i].stop < tracks[i + 1].start)
            assert_marker(file, index++, DSDIFF_MARK_TRACK_STOP, tracks[i].stop);
    }
    assert_int_equal(index, marker_count);
    dsdiff_close(file);
}

/** INDEX 01 is the start of a track, INDEX 00 the end of the one before if there is a pause */
static void assert_cue(const char *path, const position_t *tracks, int count)
{
    FILE *file = fopen(path, "rb");
    char line[512];
    int track = -1, starts = 0;
    bool has_pause = false;

    assert_non_null(file);
    while (fgets(line, sizeof(line), file)) {
        int number, index, minutes, seconds, frames;
        if (sscanf(line, " TRACK %d AUDIO", &number) == 1) {
            assert_true(++track < count);
            assert_int_equal(number, tracks[track].number);
            has_pause = false;
        } else if (sscanf(line, " INDEX %d %d:%d:%d", &index, &minutes, &seconds, &frames) == 4) {
            uint32_t position = (uint32_t)((minutes * 60 + seconds) * 75 + frames);
            assert_true(track >= 0);
            if (index == 0) {
                assert_true(track > 0);
                assert_int_equal(position, tracks[track - 1].stop);
                has_pause = true;
            } else {
                assert_int_equal(position, tracks[track].start);
                assert_true(has_pause ==
                            (track > 0 && tracks[track - 1].stop < tracks[track].start));
                starts++;
            }
        }
    }
    fclose(file);
    assert_int_equal(starts, count);
}

static void check_cue(const char *selection, bool keep_pauses, const position_t *tracks, int count)
{
    write_paused_disc(FRAME_FORMAT_DSD_3_IN_14);
    dsdpipe_t *pipe = open_sacd(DSDPIPE_CHANNEL_STEREO);
    assert_int_equal(dsdpipe_set_keep_pauses(pipe, keep_pauses), DSDPIPE_OK);
    assert_int_equal(dsdpipe_select_tracks_str(pipe, selection), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_dsdiff(pipe, "master", false, true, false), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_cue(pipe, "album.cue", "album.dff"), DSDPIPE_OK);
    run_and_destroy(pipe);

    assert_markers(EDIT_MASTER, tracks, count);
    assert_cue("album.cue", tracks, count);
}

static void read_edit_master_id(const char *selection, char *id, uint32_t size)
{
    dsdiff_t *file = NULL;
    dsdpipe_t *pipe = open_sacd(DSDPIPE_CHANNEL_STEREO);

    assert_int_equal(dsdpipe_select_tracks_str(pipe, selection), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_dsdiff(pipe, "master", false, true, false), DSDPIPE_OK);
    run_and_destroy(pipe);
    assert_int_equal(dsdiff_new(&file), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_open(file, EDIT_MASTER), DSDIFF_SUCCESS);
    assert_int_equal(dsdiff_get_emid(file, &size, id), DSDIFF_SUCCESS);
    dsdiff_close(file);
}

static void test_edit_master_id(void **state)
{
    char all[64], again[64], two[64];
    (void)state;

    write_paused_disc(FRAME_FORMAT_DSD_3_IN_14);
    read_edit_master_id("all", all, sizeof(all));
    read_edit_master_id("all", again, sizeof(again));
    read_edit_master_id("1,3", two, sizeof(two));
    assert_string_equal(all, again);
    assert_string_not_equal(all, two);
}

static void test_cue_of_all_tracks(void **state)
{
    static const position_t tracks[] = {{1, 0, 20}, {2, 20, 29}, {3, 29, 41}};
    static const position_t with_pauses[] = {{1, 0, 20}, {2, 23, 32}, {3, 34, 46}};
    (void)state;
    check_cue("all", false, tracks, 3);
    check_cue("all", true, with_pauses, 3);
}

/** Every FILE exists and has one track, which starts with it */
static void check_track_cue(const char *selection, bool keep_pauses, const char *const *files,
                            int count)
{
    write_paused_disc(FRAME_FORMAT_DSD_3_IN_14);
    dsdpipe_t *pipe = open_sacd(DSDPIPE_CHANNEL_STEREO);
    assert_int_equal(dsdpipe_set_keep_pauses(pipe, keep_pauses), DSDPIPE_OK);
    assert_int_equal(dsdpipe_select_tracks_str(pipe, selection), DSDPIPE_OK);
    assert_int_equal(dsdpipe_set_track_filename_format(pipe, DSDPIPE_TRACK_NUM_TITLE), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_dsf(pipe, ".", false), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_cue_tracks(pipe, "tracks.cue", "dsf"), DSDPIPE_OK);
    run_and_destroy(pipe);

    FILE *cue = fopen("tracks.cue", "rb");
    char line[512], name[512];
    int found = 0, tracks = 0, starts = 0;
    assert_non_null(cue);
    while (fgets(line, sizeof(line), cue)) {
        int index, minutes, seconds, frames;
        if (sscanf(line, "FILE \"%511[^\"]\" WAVE", name) == 1) {
            assert_true(found < count);
            assert_string_equal(name, files[found++]);
            assert_true(file_exists(name));
        } else if (strstr(line, " TRACK ")) {
            assert_int_equal(++tracks, found);
        } else if (sscanf(line, " INDEX %d %d:%d:%d", &index, &minutes, &seconds, &frames) == 4) {
            assert_int_equal(index, 1);
            assert_int_equal(minutes + seconds + frames, 0);
            starts++;
        }
    }
    fclose(cue);
    assert_int_equal(found, count);
    assert_int_equal(tracks, count);
    assert_int_equal(starts, count);
}

static void test_cue_of_track_files(void **state)
{
    static const char *const all[] = {"01 - First.dsf", "02 - Second.dsf", "03 - Third.dsf"};
    static const char *const first_and_third[] = {"01 - First.dsf", "03 - Third.dsf"};
    (void)state;
    check_track_cue("all", false, all, 3);
    check_track_cue("all", true, all, 3);
    check_track_cue("1,3", false, first_and_third, 2);
}

static void test_cue_of_selected_tracks(void **state)
{
    static const position_t second[] = {{2, 0, 9}};
    static const position_t first_and_third[] = {{1, 0, 20}, {3, 20, 32}};
    static const position_t with_pause[] = {{1, 0, 20}, {3, 23, 35}};
    (void)state;
    check_cue("2", false, second, 1);
    check_cue("2", true, second, 1);
    check_cue("1,3", false, first_and_third, 2);
    check_cue("1,3", true, with_pause, 2);
}

/** @param set_first Choose the option before the source instead of after it */
static void check_kept_pauses(frame_format_t format, bool set_first)
{
    const size_t frame_bytes = dsd_frame_bytes(DSD64_RATE, 2);
    const size_t pcm_frame_bytes = DSD64_RATE / 32 / FRAME_RATE * 2 * 3;
    static const uint32_t lengths[] = {23, 11, 12};
    static const uint32_t pauses[] = {3, 2, 0};
    dsdpipe_t *pipe = create_pipe();

    write_paused_disc(format);
    if (set_first)
        assert_int_equal(dsdpipe_set_keep_pauses(pipe, true), DSDPIPE_OK);
    assert_int_equal(dsdpipe_set_source_sacd(pipe, "disc.iso", DSDPIPE_CHANNEL_STEREO), DSDPIPE_OK);
    if (!set_first)
        assert_int_equal(dsdpipe_set_keep_pauses(pipe, true), DSDPIPE_OK);
    for (uint8_t i = 0; i < 3; i++) {
        dsdpipe_metadata_t metadata;
        dsdpipe_metadata_init(&metadata);
        assert_int_equal(dsdpipe_get_track_metadata(pipe, i + 1, &metadata), DSDPIPE_OK);
        assert_int_equal(metadata.duration_frames, lengths[i]);
        assert_float_equal(metadata.duration_seconds, lengths[i] / 75.0, 1e-9);
        assert_float_equal(metadata.pause_seconds, pauses[i] / 75.0, 1e-9);
        dsdpipe_metadata_free(&metadata);
    }
    assert_int_equal(dsdpipe_add_sink_dsf(pipe, "out", false), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_wav(pipe, "out", 24, 0), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_dsdiff(pipe, "master", true, true, false), DSDPIPE_OK);
    run_and_destroy(pipe);

    assert_sacd_track("out/01.dsf", 2, 5, 23, NULL);
    assert_sacd_track("out/02.dsf", 2, 28, 11, NULL);
    assert_sacd_track("out/03.dsf", 2, 39, 12, NULL);
    static const char *const wavs[] = {"out/01.wav", "out/02.wav", "out/03.wav"};
    for (int i = 0; i < 3; i++) {
        wav_file_t wav = read_wav(wavs[i]);
        assert_int_equal(wav.size, lengths[i] * pcm_frame_bytes);
        free_wav(&wav);
    }

    /* Splitting the Edit Master loses nothing, or only the pauses */
    pipe = create_pipe();
    assert_int_equal(dsdpipe_set_source_dsdiff(pipe, EDIT_MASTER), DSDPIPE_OK);
    assert_int_equal(dsdpipe_set_keep_pauses(pipe, true), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_dsf(pipe, "split", false), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_dsdiff(pipe, "again", false, true, false), DSDPIPE_OK);
    run_and_destroy(pipe);
    assert_sacd_track("split/01.dsf", 2, 5, 23, NULL);
    assert_sacd_track("split/02.dsf", 2, 28, 11, NULL);
    assert_sacd_track("split/03.dsf", 2, 39, 12, NULL);
    static const position_t positions[] = {{1, 0, 20}, {2, 23, 32}, {3, 34, 46}};
    assert_markers("again/Test artist - Test album.dff", positions, 3);

    pipe = create_pipe();
    assert_int_equal(dsdpipe_set_source_dsdiff(pipe, EDIT_MASTER), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_dsf(pipe, "short", false), DSDPIPE_OK);
    run_and_destroy(pipe);
    assert_sacd_track("short/01.dsf", 2, 5, 20, NULL);
    assert_sacd_track("short/02.dsf", 2, 28, 9, NULL);
    assert_sacd_track("short/03.dsf", 2, 39, 12, NULL);

    size_t size;
    uint32_t count;
    free(read_dff(EDIT_MASTER, format == FRAME_FORMAT_DST, &size, &count));
    if (format == FRAME_FORMAT_DST)
        assert_int_equal(count, 46);
    else
        assert_int_equal(size, 46 * frame_bytes);
}

static void test_kept_pauses_dsd(void **state)
{
    (void)state;
    check_kept_pauses(FRAME_FORMAT_DSD_3_IN_14, true);
}

static void test_kept_pauses_dst(void **state)
{
    (void)state;
    check_kept_pauses(FRAME_FORMAT_DST, false);
}

/* =============================================================================
 * DSF without padding
 * ===========================================================================*/

#define DSF_BLOCK 4096u

/** Convert the paused disc to <dir>/01.dsf and so on */
static void convert_to_dsf(const char *dir, const char *selection, bool no_padding)
{
    dsdpipe_t *pipe = create_pipe();

    assert_int_equal(dsdpipe_set_source_sacd(pipe, "disc.iso", DSDPIPE_CHANNEL_STEREO), DSDPIPE_OK);
    assert_int_equal(dsdpipe_select_tracks_str(pipe, selection), DSDPIPE_OK);
    assert_int_equal(dsdpipe_set_track_filename_format(pipe, DSDPIPE_TRACK_NUM_ONLY), DSDPIPE_OK);
    assert_int_equal(dsdpipe_set_dsf_no_padding(pipe, no_padding), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_dsf(pipe, dir, true), DSDPIPE_OK);
    run_and_destroy(pipe);
}

static void assert_same_file(const char *actual_path, const char *expected_path)
{
    size_t actual_size, expected_size;
    uint8_t *actual = read_file(actual_path, &actual_size);
    uint8_t *expected = read_file(expected_path, &expected_size);

    assert_audio(actual, actual_size, expected, expected_size);
    free(actual);
    free(expected);
}

/** The audio of tracks 1 to count, one after the other. Free with free(). */
static uint8_t *join_tracks(const char *dir, int count, bool whole_blocks, size_t *size)
{
    uint8_t *joined = NULL;

    *size = 0;
    for (int i = 1; i <= count; i++) {
        char path[64];
        size_t track_size;
        snprintf(path, sizeof(path), "%s/%02d.dsf", dir, i);
        uint8_t *track = read_dsf(path, &track_size);
        if (whole_blocks && i < count)
            assert_int_equal(track_size % (2 * DSF_BLOCK), 0);
        joined = realloc(joined, *size + track_size);
        assert_non_null(joined);
        memcpy(joined + *size, track, track_size);
        *size += track_size;
        free(track);
    }
    return joined;
}

static void assert_same_audio(const char *moved_dir, const char *plain_dir, int count)
{
    size_t moved_size, plain_size;
    uint8_t *moved = join_tracks(moved_dir, count, true, &moved_size);
    uint8_t *plain = join_tracks(plain_dir, count, false, &plain_size);

    assert_audio(moved, moved_size, plain, plain_size);
    free(moved);
    free(plain);
}

static void test_dsf_without_padding(void **state)
{
    (void)state;
    write_paused_disc(FRAME_FORMAT_DSD_3_IN_14);
    convert_to_dsf("plain", "all", false);

    convert_to_dsf("all", "all", true);
    assert_same_audio("all", "plain", 3);

    /* The last selected track gets the padding, also if the disc goes on */
    convert_to_dsf("two", "1-2", true);
    assert_same_audio("two", "plain", 2);
}

/** Audio only moves to the track that comes next on the disc */
static void test_padding_before_a_gap(void **state)
{
    (void)state;
    write_paused_disc(FRAME_FORMAT_DSD_3_IN_14);
    convert_to_dsf("plain", "all", false);

    convert_to_dsf("gap", "1,3", true);
    assert_same_file("gap/01.dsf", "plain/01.dsf");
    assert_same_file("gap/03.dsf", "plain/03.dsf");

    convert_to_dsf("one", "2", true);
    assert_same_file("one/02.dsf", "plain/02.dsf");
}

static void test_metadata_as_the_only_output(void **state)
{
    uint8_t *dsd = make_noise(dsd_frame_bytes(DSD64_RATE, 2), 3);
    (void)state;

    write_dff_audio("in.dff", DSD64_RATE, 2, false, dsd, 1, NULL, 0);

    dsdpipe_t *pipe = create_pipe();
    assert_int_equal(dsdpipe_set_source_dsdiff(pipe, "in.dff"), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_xml(pipe, "xml/album/disc.xml"), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_cue(pipe, "cue/disc.cue", "disc.dff"), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_print(pipe, "text/disc.txt"), DSDPIPE_OK);
    run_and_destroy(pipe);

    assert_true(file_exists("xml/album/disc.xml"));
    assert_true(file_exists("cue/disc.cue"));
    assert_true(file_exists("text/disc.txt"));
    free(dsd);
}

static void test_id3_files(void **state)
{
    const uint32_t frame_samples = DSD64_RATE / FRAME_RATE;
    uint8_t *dsd = make_noise(4 * dsd_frame_bytes(DSD64_RATE, 2), 9);
    const marker_t markers[] = {
        {MARK_TRACK_START, 0}, {MARK_TRACK_START, 2 * frame_samples}
    };
    const char *const files[] = { "out/01.id3", "out/02.id3", "album.id3" };
    const uint8_t numbers[] = { 1, 2, 1 };
    (void)state;

    write_dff_audio("in.dff", DSD64_RATE, 2, false, dsd, 4, markers, 2);

    dsdpipe_t *pipe = create_pipe();
    assert_int_equal(dsdpipe_set_source_dsdiff(pipe, "in.dff"), DSDPIPE_OK);
    assert_int_equal(dsdpipe_set_id3_version(pipe, 4), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_id3(pipe, "out", true), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_id3(pipe, "album.id3", false), DSDPIPE_OK);

    for (size_t i = 0; i < 3; i++) {
        dsdpipe_metadata_t metadata;
        uint8_t *expected;
        size_t expected_size, size;

        if (i == 0)
            assert_int_equal(dsdpipe_run(pipe), DSDPIPE_OK);

        dsdpipe_metadata_init(&metadata);
        assert_int_equal(dsdpipe_get_track_metadata(pipe, numbers[i], &metadata), DSDPIPE_OK);
        assert_int_equal(dsdpipe_id3_render(&metadata, numbers[i], &expected, &expected_size),
                         DSDPIPE_OK);
        uint8_t *actual = read_file(files[i], &size);
        assert_int_equal(size, expected_size);
        assert_memory_equal(actual, expected, size);

        free(actual);
        free(expected);
        dsdpipe_metadata_free(&metadata);
    }

    dsdpipe_destroy(pipe);
    free(dsd);
}

/* =============================================================================
 * Progress
 * ===========================================================================*/

typedef struct progress_log_s {
    dsdpipe_progress_t last;
    dsdpipe_activity_t activities[16];
    float track_end_percent[256];   /**< Overall progress at the end of each track */
    unsigned calls;
} progress_log_t;

static int log_progress(const dsdpipe_progress_t *progress, void *userdata)
{
    progress_log_t *log = userdata;

    assert_true(progress->total_percent >= log->last.total_percent);
    assert_true(progress->all_frames_done >= log->last.all_frames_done);
    assert_true(progress->bytes_read >= log->last.bytes_read);
    assert_true(progress->activity_count <= 16);
    for (size_t i = 0; i < progress->activity_count && log->calls > 0; i++) {
        assert_true(progress->activities[i].busy_us >= log->activities[i].busy_us);
    }

    log->last = *progress;
    memcpy(log->activities, progress->activities,
           progress->activity_count * sizeof(*progress->activities));
    log->track_end_percent[progress->track_number] = progress->total_percent;
    log->calls++;
    return 0;
}

static void test_progress_counts_playing_time(void **state)
{
    (void)state;
    const uint32_t lengths[] = {40, 10, 150};
    const uint32_t frames = 200;
    const uint32_t frame_samples = DSD64_RATE / FRAME_RATE;
    marker_t markers[3];
    uint32_t start = 0;
    for (size_t i = 0; i < 3; i++) {
        markers[i] = (marker_t){MARK_TRACK_START, start * frame_samples};
        start += lengths[i];
    }
    uint8_t *dsd = make_noise(frames * dsd_frame_bytes(DSD64_RATE, 2), 3);
    write_dff_audio("in.dff", DSD64_RATE, 2, false, dsd, frames, markers, 3);
    free(dsd);

    progress_log_t log = {0};
    dsdpipe_t *pipe = create_pipe();
    assert_int_equal(dsdpipe_set_source_dsdiff(pipe, "in.dff"), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_dsf(pipe, "out", false), DSDPIPE_OK);
    dsdpipe_set_progress_callback(pipe, log_progress, &log);
    run_and_destroy(pipe);

    assert_int_equal(log.last.frame_rate, FRAME_RATE);
    assert_int_equal(log.last.all_frames_total, frames);
    assert_int_equal(log.last.all_frames_done, frames);
    assert_int_equal(log.last.bytes_read, frames * dsd_frame_bytes(DSD64_RATE, 2));
    assert_float_equal(log.track_end_percent[1], 20.0f, 0.01f);
    assert_float_equal(log.track_end_percent[2], 25.0f, 0.01f);
    assert_float_equal(log.track_end_percent[3], 100.0f, 0.01f);
}

static void test_progress_lists_the_work(void **state)
{
    (void)state;
    const uint32_t frames = 20;
    uint8_t *dsd = make_noise(frames * dsd_frame_bytes(DSD64_RATE, 2), 4);
    write_dff_audio("in.dff", DSD64_RATE, 2, true, dsd, frames, NULL, 0);
    free(dsd);

    progress_log_t log = {0};
    dsdpipe_t *pipe = create_pipe();
    assert_int_equal(dsdpipe_set_source_dsdiff(pipe, "in.dff"), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_wav(pipe, "out", 24, 0), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_xml(pipe, "out/album.xml"), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_dsf(pipe, "out", false), DSDPIPE_OK);
    dsdpipe_set_progress_callback(pipe, log_progress, &log);
    assert_int_equal(dsdpipe_run(pipe), DSDPIPE_OK);

    static const dsdpipe_activity_type_t types[] = {
        DSDPIPE_ACTIVITY_SOURCE, DSDPIPE_ACTIVITY_DST_DECODE, DSDPIPE_ACTIVITY_PCM_CONVERT,
        DSDPIPE_ACTIVITY_SINK, DSDPIPE_ACTIVITY_SINK
    };
    assert_int_equal(log.last.activity_count, 5);
    for (size_t i = 0; i < 5; i++) {
        assert_int_equal(log.activities[i].type, types[i]);
        assert_int_equal(log.activities[i].frames, frames);
    }
    assert_int_equal(log.activities[3].sink_type, DSDPIPE_SINK_WAV);
    assert_int_equal(log.activities[4].sink_type, DSDPIPE_SINK_DSF);
    assert_true(log.activities[1].busy_us > 0);

    /* Kept DST needs neither a decoder nor a converter, also in a second run */
    assert_int_equal(dsdpipe_clear_sinks(pipe), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_dsdiff(pipe, "dst", true, false, false), DSDPIPE_OK);
    log = (progress_log_t){0};
    run_and_destroy(pipe);
    assert_int_equal(log.last.activity_count, 2);
    assert_int_equal(log.activities[1].type, DSDPIPE_ACTIVITY_SINK);
    assert_int_equal(log.activities[1].sink_type, DSDPIPE_SINK_DSDIFF);
}

/* =============================================================================
 * Main
 * ===========================================================================*/

#define pipe_test(name) cmocka_unit_test_setup_teardown(name, enter_test_dir, leave_test_dir)

int main(void)
{
    const struct CMUnitTest tests[] = {
        pipe_test(test_pcm_length_and_rate),
        pipe_test(test_pcm_rate_can_be_chosen),
        pipe_test(test_flac_length_and_rate),
        pipe_test(test_pcm_rate_applies_to_flac),
        pipe_test(test_48k_family_is_rejected_for_pcm),
        pipe_test(test_rate_without_whole_frames_is_rejected),
        pipe_test(test_pcm_tail_of_dsf_track),
        pipe_test(test_pcm_is_not_late),
        pipe_test(test_pcm_of_a_track_does_not_depend_on_the_selection),
        pipe_test(test_pcm_tracks_join_without_gap),
        pipe_test(test_track_order_dsd),
        pipe_test(test_track_order_dst_without_index),
        pipe_test(test_edit_master_without_stop_markers),
        pipe_test(test_zero_length_track),
        pipe_test(test_255_tracks),
        pipe_test(test_dst_and_dsd_outputs),
        pipe_test(test_dst_track_longer_than_a_batch),
        pipe_test(test_dst_and_pcm_outputs),
        pipe_test(test_unusable_dst_frames_become_silence),
        pipe_test(test_track_without_decodable_frames_is_an_error),
        pipe_test(test_equal_track_numbers_in_tags),
        pipe_test(test_file_with_one_track_keeps_its_number),
        pipe_test(test_title_that_is_not_utf8),
        pipe_test(test_wav_container_for_the_length),
        pipe_test(test_sacd_areas),
        pipe_test(test_pcm_of_an_sacd_track_uses_the_audio_around_it),
        pipe_test(test_damage_around_a_track_is_not_counted),
        pipe_test(test_unreadable_sacd_frames_become_silence),
        pipe_test(test_sacd_track_that_is_gone_is_an_error),
        pipe_test(test_edit_master_id),
        pipe_test(test_cue_of_all_tracks),
        pipe_test(test_cue_of_selected_tracks),
        pipe_test(test_cue_of_track_files),
        pipe_test(test_kept_pauses_dsd),
        pipe_test(test_kept_pauses_dst),
        pipe_test(test_dsf_without_padding),
        pipe_test(test_padding_before_a_gap),
        pipe_test(test_metadata_as_the_only_output),
        pipe_test(test_id3_files),
        pipe_test(test_progress_counts_playing_time),
        pipe_test(test_progress_lists_the_work),
    };

    return cmocka_run_group_tests_name("dsdpipe conversions", tests, NULL, NULL);
}
