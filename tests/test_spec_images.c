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

/**
 * @file test_spec_images.c
 * @brief Conversion, virtual files and network input with the images of tests/sacd-spec
 *
 * The checksums are those of its manifest: SHA-256 of the DSD audio of each channel, with the
 * first sample in the highest bit.
 */

#include "cmd_convert.h"
#include "dsdpipe_fixtures.h"
#include "sha256.h"
#include "spec_images.h"

#ifdef HAVE_RIPPER_DAEMON
#include "ripper_daemon.h"
#endif

#include <libsacd/sacd.h>
#include <libsacdvfs/sacd_vfs.h>

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <setjmp.h>
#include <cmocka.h>

#ifndef _WIN32
#include <iconv.h>
#endif

#define MAX_CHANNELS 6
/* Damaged images can claim tracks of hours, which would be written as silence */
#define MAX_CONVERTED_FRAMES 1000

typedef struct {
    int number;                         /* 0 ends the list */
    const char *checksums[MAX_CHANNELS];
} track_t;

typedef struct {
    const char *name;
    const char *album;
    const char *selection;              /* The tracks to convert */
    const track_t *stereo;
    const track_t *multichannel;        /* NULL if the area is not there or not supported */
} audio_t;

static const track_t s_dsd_stereo[] = {
    {1, {"f7491f5052062aa2c9d74b9b798223967dd13f81e9b9ee45f6a63ad07cc8308c",
         "371aee14d05b38a2ad0cf60ca8217554b2c3abfb7baca7c437644ba47c004bbd"}},
    {2, {"de5102a2d859973e2cda5177ffce8077f888dbdc5d06c90ea8cf86f191cb9ed1",
         "1b07f0a58c95992226fab6ab1d19de31c75febf6c58795969728dcb22e4e8bd7"}},
    {3, {"2a5004c26261292dd7bfc63c333d60f1413a06e00fc458287a463325ae52281d",
         "c0d87f8a569ab164610d378de0b9eb8e467e0ab0ad739db299975462f6338472"}},
    {0}
};

static const track_t s_dst_stereo[] = {
    {1, {"799f7b5f26caf6f213c167627a7b736d55b1b62a38c9f6fa9b5b981c9d21fa0a",
         "c1c5fe61e696df7b40d008aba1b1b944bb076df3b9cabf49fcf7a0c43ff8200f"}},
    {2, {"c4456dced78b7da9ea089173372eea42e4d7204ff9f87a5e94e39634ae5c39c4",
         "047f747d322a53fe110033c618d08e555128744495b505a0977948cd51061359"}},
    {0}
};

static const track_t s_dst_5ch[] = {
    {1, {"1bb78f914cd38cf17592224df4f65ad1ecfdfbd3b72eecb1f2563a003a210bfe",
         "af451a7644a34db331b3bae03aa849ba7056d59c2c56e9eb1c6016f152a0a799",
         "624438b1ba8a25c075d1ed20efda0c0f38444dce06d161d9753b63bde2f5b121",
         "4e0b5cfcab8c9ecdd74f9104fe569e8013518c280aa1add14a0b8748f0fe7d75",
         "fb815909f776107b8a8cb1d38c7df83b489777262cc97877b85d50c7ea1d9d25"}},
    {0}
};

/* The other tracks have DST frames with several segments, which are not supported */
static const track_t s_features_stereo[] = {
    {1, {"bce3b241c3acfa5da8f932c328481e9d7698b65773a86a3e75002ebbba4ee7f3",
         "7e00e9491ab83990d413bbd3bfe3517ef866ce1a7e496e007836574be9df47a2"}},
    {0}
};

static const track_t s_features_6ch[] = {
    {1, {"e1441f51236923a609efa5f44ffe69656a2578343a304a52ec6b02ae6d22410e",
         "90e6d42ace8e58ccd7dba7944e17311a94a063ca3d823ccee56341f35eef63b3",
         "81f43fc4d8d2f1d27565665fe1f7b263deef61a9af733d134f3d262451460af2",
         "2b155d6d211c4a7895a977d6c84dd2203b2f2b759f2f89410f514cdea9df0a89",
         "423851b8242885d2e073f6a7abff301bf923efe4c3ee85c6ce89ded066be3d14",
         "f2d424e17aaa64adb4c7fc222a1ae43c95b85b46bbe9a5df2eb2e9334b54b7e5"}},
    {0}
};

/* The second track has only an invalid frame */
static const track_t s_all_ones[] = {
    {1, {"3d9d87ef1c72895d08e560d04b610b6a71cca43cb7855405168f41b8d68e6067",
         "4f18565f5db0d545ccae0169ba8053e23b7c9473dc50f14a79e40175d2dbb3c3"}},
    {3, {"8e1bc1c9ee05127c6f035ab5499806797e33df3303a751c813dea4504ba1d963",
         "5a8b885af2849a263d4c6820ecaa27e94c36def33bbc70f34c31a9155e4a3dda"}},
    {0}
};

static const audio_t s_dst_both = {
    "dst-stereo-5ch-2064.iso", "sacd-spec corpus - DST coded in 2054", "all", s_dst_stereo,
    s_dst_5ch
};

static const audio_t s_audio[] = {
    {"hostile-base.iso", "pysacd synthetic - pysacd hostile base", "all", s_dsd_stereo, NULL},
    {"layout-2054.iso", "pysacd synthetic - pysacd hostile base", "all", s_dsd_stereo, NULL},
    {"layout-2064.iso", "pysacd synthetic - pysacd hostile base", "all", s_dsd_stereo, NULL},
    {"dst-stereo-5ch-2054.iso", "sacd-spec corpus - DST coded in 2054", "all", s_dst_stereo,
     s_dst_5ch},
    {"dst-features-2ch-6ch.iso", "sacd-spec corpus - DST features 2ch and 6ch", "1",
     s_features_stereo, s_features_6ch},
    {"dst-code-all-ones.iso", "pysacd synthetic - DST code all ones", "1,3", s_all_ones, NULL},
};

/** Write an image to the test directory, as it is or in the order of real discs */
static void write_image(const char *name, bool ordered, const char *path)
{
    spec_image_t image;

    spec_image_load(&image, name);
    if (ordered) {
        spec_image_order_tables(&image);
    }
    write_file(path, image.file, image.size);
    free(image.file);
}

/** Convert to DSF files that are named by their number */
static int convert(const char *input, const char *area, const char *tracks, const char *output,
                   const char *save_iso)
{
    const char *argv[14] = {"convert", "--no-progress", "--dsf", "--track-format", "number",
                            "-a", area, "-t", tracks};
    int argc = 9;

    if (save_iso) {
        argv[argc++] = "--save-iso";
        argv[argc++] = save_iso;
    }
    argv[argc++] = input;
    argv[argc++] = output;
    return cmd_convert(argc, (char **)argv);
}

static void assert_audio(const char *path, const track_t *track)
{
    size_t size;
    uint8_t *dsd = read_dsf(path, &size);
    int channels = 0;
    uint8_t *channel;

    while (channels < MAX_CHANNELS && track->checksums[channels]) {
        channels++;
    }
    assert_int_equal(size % channels, 0);
    size /= channels;
    channel = malloc(size);
    assert_non_null(channel);
    for (int c = 0; c < channels; c++) {
        char checksum[SHA256_HEX_SIZE];

        for (size_t i = 0; i < size; i++) {
            channel[i] = dsd[i * channels + c];
        }
        sha256_hex(channel, size, checksum);
        assert_string_equal(checksum, track->checksums[c]);
    }
    free(channel);
    free(dsd);
}

/* ---- Virtual files ---- */

typedef struct {
    int count;
    char names[255][SACD_VFS_MAX_FILENAME];
} names_t;

static int collect(const sacd_vfs_entry_t *entry, void *userdata)
{
    names_t *names = userdata;

    if (names->count == 255) {
        return 1;
    }
    strcpy(names->names[names->count++], entry->name);
    return 0;
}

static void assert_virtual_audio(sacd_vfs_ctx_t *vfs, const char *area, const track_t *tracks)
{
    names_t *names = calloc(1, sizeof(*names));
    char folder[2 * SACD_VFS_MAX_FILENAME];

    assert_non_null(names);
    assert_int_equal(sacd_vfs_readdir(vfs, "/", collect, names), 1);
    snprintf(folder, sizeof(folder), "/%s/%s", names->names[0], area);
    names->count = 0;
    assert_true(sacd_vfs_readdir(vfs, folder, collect, names) > 0);

    for (const track_t *track = tracks; track->number; track++) {
        char path[3 * SACD_VFS_MAX_FILENAME];
        sacd_vfs_file_t *file = NULL;
        sacd_vfs_file_info_t info;
        size_t size = 0;
        uint8_t *data;

        assert_true(track->number <= names->count);
        snprintf(path, sizeof(path), "%s/%s", folder, names->names[track->number - 1]);
        assert_int_equal(sacd_vfs_file_open(vfs, path, &file), SACD_VFS_OK);
        assert_int_equal(sacd_vfs_file_get_info(file, &info), SACD_VFS_OK);
        data = malloc((size_t)info.total_size);
        assert_non_null(data);
        assert_int_equal(sacd_vfs_file_pread(file, data, (size_t)info.total_size, 0, &size),
                         SACD_VFS_OK);
        assert_int_equal(size, info.total_size);
        sacd_vfs_file_close(file);
        write_file("virtual.dsf", data, size);
        free(data);
        assert_audio("virtual.dsf", track);
    }
    free(names);
}

/* ---- Audio ---- */

static void assert_converted_audio(const char *output, const audio_t *audio)
{
    const track_t *areas[] = {audio->stereo, audio->multichannel};
    const char *folders[] = {audio->multichannel ? "Stereo/" : "", "Multi-channel/"};

    for (int area = 0; area < 2; area++) {
        for (const track_t *track = areas[area]; track && track->number; track++) {
            char path[512];

            snprintf(path, sizeof(path), "%s/%s/%s%02d.dsf", output, audio->album, folders[area],
                     track->number);
            assert_audio(path, track);
        }
    }
}

static void assert_all_virtual_audio(const char *path, const audio_t *audio)
{
    sacd_vfs_ctx_t *vfs = sacd_vfs_create();

    assert_int_equal(sacd_vfs_open(vfs, path), SACD_VFS_OK);
    assert_virtual_audio(vfs, "Stereo", audio->stereo);
    if (audio->multichannel) {
        assert_virtual_audio(vfs, "Multi-channel", audio->multichannel);
    }
    sacd_vfs_destroy(vfs);
}

static void test_audio_has_the_published_checksums(void **state)
{
    (void)state;
    for (size_t i = 0; i < sizeof(s_audio) / sizeof(s_audio[0]); i++) {
        const audio_t *audio = &s_audio[i];
        char output[16];

        print_message("%s\n", audio->name);
        snprintf(output, sizeof(output), "out%d", (int)i);
        write_image(audio->name, true, "disc.iso");
        assert_int_equal(convert("disc.iso", audio->multichannel ? "both" : "stereo",
                                 audio->selection, output, NULL), 0);
        assert_converted_audio(output, audio);
        assert_all_virtual_audio("disc.iso", audio);
    }
}

#ifdef HAVE_RIPPER_DAEMON
static void test_from_the_original_daemon_to_virtual_files(void **state)
{
    spec_image_t image;
    iso_image_t sectors;
    ripper_daemon_t daemon;
    uint8_t *copy;
    size_t size;

    (void)state;
    spec_image_load(&image, s_dst_both.name);
    spec_image_order_tables(&image);
    spec_image_get_sectors(&image, &sectors);
    free(image.file);
    assert_true(iso_write(&sectors, "disc.iso", 0, 0));

    start_ripper_daemon(&daemon, "disc.iso");
    assert_int_equal(convert(daemon.address, "both", "all", "direct", NULL), 0);
    assert_int_equal(convert(daemon.address, "both", "all", "copied", "copy.iso"), 0);
    stop_ripper_daemon(&daemon);

    assert_converted_audio("direct", &s_dst_both);
    assert_converted_audio("copied", &s_dst_both);
    copy = read_file("copy.iso", &size);
    assert_int_equal(size, (size_t)sectors.sectors * ISO_SECTOR);
    assert_memory_equal(copy, sectors.data, size);
    free(copy);
    assert_all_virtual_audio("copy.iso", &s_dst_both);
    iso_free(&sectors);
}
#endif

/* ---- Texts ---- */

static bool can_convert(const char *charset)
{
#ifdef _WIN32
    (void)charset;
    return true;
#else
    iconv_t cd = charset ? iconv_open("UTF-8", charset) : NULL;

    if (cd == (iconv_t)-1) {
        return false; /* A system without the conversion tables */
    }
    if (cd) {
        iconv_close(cd);
    }
    return true;
#endif
}

static void test_texts_in_every_character_set(void **state)
{
    static const struct {
        const char *name;
        const char *charset;            /* For iconv, or NULL if it is not used */
        album_text_type_t type;
        const char *text;
    } images[] = {
        {"charset-1.iso", NULL, ALBUM_TEXT_TYPE_TITLE,
         "ISO 646 text: plain ASCII"},  /* ISO 646 text: plain ASCII */
        {"charset-2.iso", NULL, ALBUM_TEXT_TYPE_TITLE,
         "Caf\xC3\xA9 M\xC3\xBCller \xC3\x85ngstr\xC3\xB6m \xC2\xBD"},  /* Café Müller Ångström ½ */
        {"charset-3.iso", "CP932", ALBUM_TEXT_TYPE_ARTIST,
         "\xE6\x9D\xB1\xE4\xBA\xAC\xE4\xBA\xA4\xE9\x9F\xBF\xE6\xA5\xBD\xE5\x9B\xA3"},  /* 東京交響楽団 */
        {"charset-4.iso", "CP949", ALBUM_TEXT_TYPE_TITLE,
         "\xEB\xB2\xA0\xED\x86\xA0\xEB\xB2\xA4 \xEA\xB5\x90\xED\x96\xA5\xEA\xB3\xA1 \xEC\xA0\x9C" "9\xEB\xB2\x88"},  /* 베토벤 교향곡 제9번 */
        {"charset-5.iso", "GBK", ALBUM_TEXT_TYPE_TITLE,
         "\xE8\xB4\x9D\xE5\xA4\x9A\xE8\x8A\xAC \xE7\xAC\xAC\xE4\xB9\x9D\xE4\xBA\xA4\xE5\x93\x8D\xE6\x9B\xB2"},  /* 贝多芬 第九交响曲 */
        {"charset-6.iso", "BIG5", ALBUM_TEXT_TYPE_TITLE,
         "\xE8\xB2\x9D\xE5\xA4\x9A\xE8\x8A\xAC \xE7\xAC\xAC\xE4\xB9\x9D\xE8\x99\x9F\xE4\xBA\xA4\xE9\x9F\xBF\xE6\x9B\xB2"},  /* 貝多芬 第九號交響曲 */
        {"charset-7.iso", NULL, ALBUM_TEXT_TYPE_TITLE,
         "Code seven Latin-1 \xC3\xA9\xC3\xA8"},  /* Code seven Latin-1 éè */
    };

    (void)state;
    for (size_t i = 0; i < sizeof(images) / sizeof(images[0]); i++) {
        sacd_t *disc = sacd_create();
        const char *text = NULL;

        if (can_convert(images[i].charset)) {
            write_image(images[i].name, true, "disc.iso");
            assert_int_equal(sacd_init(disc, "disc.iso", 1, 1), SACD_OK);
            assert_int_equal(sacd_get_album_text(disc, 1, images[i].type, &text), SACD_OK);
            assert_non_null(text);
            assert_string_equal(text, images[i].text);
        }
        sacd_destroy(disc);
    }
}

/* ---- Damaged images ---- */

static bool is_short(const char *path)
{
    sacd_t *disc = sacd_create();
    channel_t types[2];
    uint16_t type_count = 2;
    uint64_t total = 0;

    if (sacd_init(disc, path, 1, 1) == SACD_OK &&
        sacd_get_available_channel_types(disc, types, &type_count) == SACD_OK) {
        for (uint16_t i = 0; i < type_count; i++) {
            uint8_t tracks = 0;

            sacd_select_channel_type(disc, types[i]);
            sacd_get_track_count(disc, &tracks);
            for (int track = 1; track <= tracks; track++) {
                uint32_t frames = 0;

                sacd_get_track_frame_length(disc, (uint8_t)track, &frames);
                total += frames;
            }
        }
    }
    sacd_destroy(disc);
    return total <= MAX_CONVERTED_FRAMES;
}

/** Read the start and the end of each virtual file */
static void read_virtual_files(const char *path)
{
    static const char *const areas[] = {"Stereo", "Multi-channel"};
    enum { BLOCK = 65536 };
    sacd_vfs_ctx_t *vfs = sacd_vfs_create();
    names_t *names = calloc(1, sizeof(*names));
    uint8_t *block = malloc(BLOCK);
    char album[SACD_VFS_MAX_FILENAME];

    assert_non_null(names);
    assert_non_null(block);
    if (sacd_vfs_open(vfs, path) == SACD_VFS_OK) {
        assert_int_equal(sacd_vfs_readdir(vfs, "/", collect, names), 1);
        strcpy(album, names->names[0]);
        for (int area = 0; area < 2; area++) {
            char folder[2 * SACD_VFS_MAX_FILENAME];

            snprintf(folder, sizeof(folder), "/%s/%s", album, areas[area]);
            names->count = 0;
            sacd_vfs_readdir(vfs, folder, collect, names);
            for (int i = 0; i < names->count; i++) {
                char name[3 * SACD_VFS_MAX_FILENAME];
                sacd_vfs_file_t *file = NULL;
                sacd_vfs_file_info_t info;
                size_t size;

                snprintf(name, sizeof(name), "%s/%s", folder, names->names[i]);
                if (sacd_vfs_file_open(vfs, name, &file) != SACD_VFS_OK) {
                    continue;
                }
                assert_int_equal(sacd_vfs_file_get_info(file, &info), SACD_VFS_OK);
                sacd_vfs_file_pread(file, block, BLOCK, 0, &size);
                sacd_vfs_file_pread(file, block, BLOCK,
                                    info.total_size > BLOCK ? info.total_size - BLOCK : 0, &size);
                sacd_vfs_file_close(file);
            }
        }
    }
    free(block);
    free(names);
    sacd_vfs_destroy(vfs);
}

/* Most images are damaged on purpose: any result is fine, but no crash and no endless loop */
static void test_every_image_is_read_or_refused(void **state)
{
    char *names = read_text(SPEC_IMAGES_DIR "/names.txt");
    int count = 0;

    (void)state;
    for (char *name = strtok(names, "\n"); name; name = strtok(NULL, "\n")) {
        for (int ordered = 0; ordered < 2; ordered++) {
            /* Names the culprit if the program ends here */
            print_message("%s%s\n", name, ordered ? ", ordered" : "");
            assert_int_equal(enter_test_dir(NULL), 0);
            write_image(name, ordered, "disc.iso");
            if (is_short("disc.iso")) {
                convert("disc.iso", "both", "all", "out", NULL);
            }
            read_virtual_files("disc.iso");
            assert_int_equal(leave_test_dir(NULL), 0);
        }
        count++;
    }
    assert_true(count > 0);
    free(names);
}

int main(void)
{
    const struct CMUnitTest tests[] = {
#define TEST(name) cmocka_unit_test_setup_teardown(name, enter_test_dir, leave_test_dir)
        TEST(test_audio_has_the_published_checksums),
#ifdef HAVE_RIPPER_DAEMON
        TEST(test_from_the_original_daemon_to_virtual_files),
#endif
        TEST(test_texts_in_every_character_set),
        TEST(test_every_image_is_read_or_refused),
    };
    return cmocka_run_group_tests(tests, NULL, NULL);
}
