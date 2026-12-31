/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief Tags of libdsdpipe: edits next to an SACD image, text frames and cover art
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
#include "gated_input.h"
#include "iso_builder.h"

#include <libdsdpipe/dsdpipe.h>
#include <libdsf/dsf.h>
#include <libsautil/base64.h>
#include <libsautil/mem.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <setjmp.h>
#include <cmocka.h>

/* =============================================================================
 * Building tags, byte by byte
 * ===========================================================================*/

typedef struct {
    uint8_t data[4096];
    size_t size;
    int version;
} tag_t;

static void tag_begin(tag_t *tag, int version)
{
    memset(tag, 0, sizeof(*tag));
    memcpy(tag->data, "ID3", 3);
    tag->data[3] = (uint8_t)version;
    tag->version = version;
    tag->size = 10;
}

/** @param declared_size Size in the frame header, which can be wrong */
static void add_sized_frame(tag_t *tag, const char *id, const void *content, size_t size,
                            size_t declared_size)
{
    uint8_t *header = tag->data + tag->size;
    const size_t id_size = tag->version == 2 ? 3 : 4;
    const size_t header_size = tag->version == 2 ? 6 : 10;
    const int bits = tag->version == 4 ? 7 : 8;

    assert_true(tag->size + header_size + size <= sizeof(tag->data));
    memcpy(header, id, id_size);
    for (size_t i = 0; i < id_size; i++) {
        header[id_size + i] =
            (uint8_t)(declared_size >> (bits * (int)(id_size - 1 - i)) & ((1u << bits) - 1));
    }
    memcpy(header + header_size, content, size);
    tag->size += header_size + size;

    const size_t body = tag->size - 10;
    for (int i = 0; i < 4; i++) {
        tag->data[6 + i] = (uint8_t)(body >> (7 * (3 - i)) & 0x7F);
    }
}

static void add_frame(tag_t *tag, const char *id, const void *content, size_t size)
{
    add_sized_frame(tag, id, content, size, size);
}

/** Latin-1 text; a description comes before a zero byte */
static void add_text(tag_t *tag, const char *id, const char *description, const char *text)
{
    char content[256] = {0};
    size_t size = 1;

    if (description) {
        size += strlen(strcpy(content + size, description)) + 1;
    }
    size += strlen(strcpy(content + size, text));
    add_frame(tag, id, content, size);
}

/** @param head What comes between the encoding and the image, as a string literal */
#define add_picture(tag, encoding, head, image) \
    add_picture_frame(tag, encoding, head, sizeof(head) - 1, image, sizeof(image) - 1)

static void add_picture_frame(tag_t *tag, uint8_t encoding, const char *head, size_t head_size,
                              const char *image, size_t image_size)
{
    uint8_t content[256];

    assert_true(1 + head_size + image_size <= sizeof(content));
    content[0] = encoding;
    memcpy(content + 1, head, head_size);
    memcpy(content + 1 + head_size, image, image_size);
    add_frame(tag, tag->version == 2 ? "PIC" : "APIC", content, 1 + head_size + image_size);
}

/* Only the first bytes tell the type */
#define JPEG "\xFF\xD8\xFF\xE0 a front cover \0 with a zero byte"
#define OTHER_JPEG "\xFF\xD8\xFF\xE0 another picture"
#define PNG "\x89PNG\r\n\x1A\n a front cover"

/* =============================================================================
 * Files
 * ===========================================================================*/

static const iso_track_t s_tracks[] = {
    {.frames = 6, .title = "First", .performer = "Someone"},
    {.frames = 3, .title = "Second", .performer = "Someone"},
};

static void build_disc(iso_image_t *image)
{
    iso_disc_t disc;

    iso_default_disc(&disc, FRAME_FORMAT_DSD_3_IN_14);
    disc.stereo.tracks = s_tracks;
    disc.stereo.track_count = 2;
    disc.multichannel = disc.stereo;
    disc.multichannel.channels = 6;
    disc.multichannel.format = FRAME_FORMAT_DST;
    disc.multichannel.opaque = &disc.multichannel;
    iso_build(&disc, image);
}

static void write_disc(void)
{
    iso_image_t image = {0};

    build_disc(&image);
    assert_true(iso_write(&image, "disc.iso", 0, 0));
    iso_free(&image);
}

/** Write a sidecar for tracks 1 and 2; a missing one is not listed */
static void write_sidecar(const char *area, const tag_t *first, const tag_t *second)
{
    const tag_t *const tags[] = {first, second};
    FILE *file = fopen("disc.iso.xml", "wb");

    assert_non_null(file);
    fprintf(file, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                  "<SacdId3Overlay version=\"1.0\" iso=\"disc.iso\">\n  <Area type=\"%s\">\n", area);
    for (int i = 0; i < 2; i++) {
        char base64[SA_BASE64_SIZE(sizeof(tags[i]->data))] = "";

        if (!tags[i]) {
            continue;
        }
        if (tags[i]->size > 0) {
            assert_non_null(sa_base64_encode(base64, sizeof(base64), tags[i]->data,
                                             (int)tags[i]->size));
        }
        fprintf(file, "    <Track number=\"%d\">\n      <Id3>%s</Id3>\n    </Track>\n", i + 1,
                base64);
    }
    fprintf(file, "  </Area>\n</SacdId3Overlay>\n");
    assert_int_equal(fclose(file), 0);
}

static void write_text_file(const char *path, const char *text)
{
    write_file(path, (const uint8_t *)text, strlen(text));
}

static void write_tagged_dsf(const char *path, const tag_t *tag)
{
    const size_t size = 3 * dsd_frame_bytes(DSD64_RATE, 2);
    uint8_t *dsd = make_noise(size, 1);

    write_dsf(path, DSD64_RATE, 2, dsd, size, tag ? tag->data : NULL, tag ? tag->size : 0);
    free(dsd);
}

static size_t count_bytes(const char *path, const void *text, size_t text_size)
{
    size_t size, count = 0;
    uint8_t *data = read_file(path, &size);

    for (size_t i = 0; i + text_size <= size; i++) {
        count += memcmp(data + i, text, text_size) == 0;
    }
    free(data);
    return count;
}

#define count_in_file(path, literal) count_bytes(path, literal, sizeof(literal) - 1)

/* =============================================================================
 * Pipelines
 * ===========================================================================*/

typedef enum { SACD, DSF, DSDIFF } source_t;

static dsdpipe_t *open_source(source_t type, const char *path)
{
    dsdpipe_t *pipe = dsdpipe_create();

    assert_non_null(pipe);
    dsdpipe_set_track_filename_format(pipe, DSDPIPE_TRACK_NUM_ONLY);
    assert_int_equal(type == SACD ? dsdpipe_set_source_sacd(pipe, path, DSDPIPE_CHANNEL_STEREO)
                     : type == DSF ? dsdpipe_set_source_dsf(pipe, path)
                                   : dsdpipe_set_source_dsdiff(pipe, path), DSDPIPE_OK);
    return pipe;
}

static void run_and_destroy(dsdpipe_t *pipe)
{
    if (dsdpipe_run(pipe) != DSDPIPE_OK) {
        fail_msg("dsdpipe_run: %s", dsdpipe_get_error_message(pipe));
    }
    dsdpipe_destroy(pipe);
}

/** Metadata of a track, or of the album with number 0 */
static dsdpipe_metadata_t read_metadata(source_t type, const char *path, uint8_t number)
{
    dsdpipe_t *pipe = open_source(type, path);
    dsdpipe_metadata_t metadata;

    dsdpipe_metadata_init(&metadata);
    assert_int_equal(number > 0 ? dsdpipe_get_track_metadata(pipe, number, &metadata)
                                : dsdpipe_get_album_metadata(pipe, &metadata), DSDPIPE_OK);
    dsdpipe_destroy(pipe);
    return metadata;
}

static void assert_title(source_t type, const char *path, uint8_t number, const char *title)
{
    dsdpipe_metadata_t metadata = read_metadata(type, path, number);

    assert_string_equal(number > 0 ? metadata.track_title : metadata.album_title, title);
    dsdpipe_metadata_free(&metadata);
}

/** @param image Expected picture, or NULL if there must be none */
static void assert_picture(source_t type, const char *path, const char *mime_type,
                           const char *image, size_t size)
{
    dsdpipe_metadata_t metadata = read_metadata(type, path, 1);

    if (image) {
        assert_non_null(metadata.picture.data);
        assert_string_equal(metadata.picture.mime_type, mime_type);
        assert_int_equal(metadata.picture.size, size);
        assert_memory_equal(metadata.picture.data, image, size);
    } else {
        assert_null(metadata.picture.data);
    }
    dsdpipe_metadata_free(&metadata);
}

/* =============================================================================
 * Edits next to an SACD image
 * ===========================================================================*/

static void test_edited_tags_replace_the_disc_texts(void **state)
{
    tag_t tags[2];
    size_t size, size_after;
    (void)state;

    for (int i = 0; i < 2; i++) {
        tag_begin(&tags[i], 3);
        add_text(&tags[i], "TIT2", NULL, i == 0 ? "New first" : "New second");
        add_text(&tags[i], "TALB", NULL, "New album");
        add_text(&tags[i], "TPE2", NULL, "New artist");
        add_text(&tags[i], "TRCK", NULL, "9/99");
        add_text(&tags[i], "TPUB", NULL, i == 0 ? "One label" : "Another label");
    }
    write_disc();
    write_sidecar("stereo", &tags[0], &tags[1]);
    uint8_t *before = read_file("disc.iso.xml", &size);

    dsdpipe_metadata_t metadata = read_metadata(SACD, "disc.iso", 2);
    assert_string_equal(metadata.track_title, "New second");
    assert_null(metadata.track_performer);          /* removed in the edited tag */
    assert_int_equal(metadata.track_number, 2);
    assert_int_equal(metadata.track_total, 2);
    assert_int_equal(metadata.duration_frames, 3);
    dsdpipe_metadata_free(&metadata);

    metadata = read_metadata(SACD, "disc.iso", 0);
    assert_string_equal(metadata.album_title, "New album");
    assert_string_equal(metadata.album_artist, "New artist");
    assert_null(metadata.album_publisher);          /* the tracks do not agree */
    dsdpipe_metadata_free(&metadata);

    dsdpipe_t *pipe = open_source(SACD, "disc.iso");
    assert_int_equal(dsdpipe_add_sink_dsf(pipe, "out", true), DSDPIPE_OK);
    run_and_destroy(pipe);
    assert_title(DSF, "out/01.dsf", 1, "New first");
    assert_title(DSF, "out/02.dsf", 1, "New second");

    uint8_t *after = read_file("disc.iso.xml", &size_after);
    assert_int_equal(size_after, size);
    assert_memory_equal(after, before, size);
    free(before);
    free(after);
}

static void test_one_edited_track(void **state)
{
    tag_t tag;
    (void)state;

    tag_begin(&tag, 4);
    add_text(&tag, "TIT2", NULL, "New second");
    add_text(&tag, "TALB", NULL, "New album");
    write_disc();
    write_sidecar("stereo", NULL, &tag);
    assert_title(SACD, "disc.iso", 1, "First");
    assert_title(SACD, "disc.iso", 2, "New second");
    assert_title(SACD, "disc.iso", 0, "Test album");
}

static void test_edits_of_the_other_area(void **state)
{
    tag_t tag;
    (void)state;

    tag_begin(&tag, 4);
    add_text(&tag, "TIT2", NULL, "New first");
    write_disc();
    write_sidecar("multichannel", &tag, NULL);
    assert_title(SACD, "disc.iso", 1, "First");
}

static void test_removed_tag_keeps_the_disc_texts(void **state)
{
    const tag_t removed = {.size = 0};
    (void)state;

    write_disc();
    write_sidecar("stereo", &removed, &removed);
    assert_title(SACD, "disc.iso", 1, "First");
    assert_title(SACD, "disc.iso", 0, "Test album");
}

static void test_picture_without_texts_keeps_the_disc_texts(void **state)
{
    tag_t tag;
    (void)state;

    tag_begin(&tag, 4);
    add_picture(&tag, 0, "image/jpeg\0\3\0", JPEG);
    write_disc();
    write_sidecar("stereo", &tag, &tag);
    assert_title(SACD, "disc.iso", 1, "First");
    assert_picture(SACD, "disc.iso", "image/jpeg", JPEG, sizeof(JPEG) - 1);

    dsdpipe_metadata_t album = read_metadata(SACD, "disc.iso", 0);
    assert_int_equal(album.picture.size, sizeof(JPEG) - 1);
    dsdpipe_metadata_free(&album);
}

static void test_damaged_sidecar(void **state)
{
    static const char *const damaged[] = {
        "", "not XML", "<SacdId3Overlay><Area type=\"stereo\"><Track number=\"1\"><Id3>SUQz",
        "<SacdId3Overlay><Area type=\"stereo\"><Track number=\"1\"><Id3>!!!</Id3></Track>"
        "<Track number=\"3\"><Id3></Id3></Track><Track number=\"0\"><Id3></Id3></Track>"
        "<Track number=\"2\"><Id3>bm90IGEgdGFn</Id3></Track></Area></SacdId3Overlay>",
    };
    tag_t good, bad = {.size = 20};
    (void)state;

    write_disc();
    for (size_t i = 0; i < sizeof(damaged) / sizeof(damaged[0]); i++) {
        write_text_file("disc.iso.xml", damaged[i]);
        assert_title(SACD, "disc.iso", 1, "First");
        assert_title(SACD, "disc.iso", 2, "Second");
        assert_int_equal(count_bytes("disc.iso.xml", damaged[i], strlen(damaged[i])) > 0, 1);
        assert_false(file_exists("disc.iso.xml.bad1"));
    }

    /* The part that can be read is used */
    tag_begin(&good, 3);
    add_text(&good, "TIT2", NULL, "New second");
    write_sidecar("stereo", &bad, &good);
    assert_title(SACD, "disc.iso", 1, "First");
    assert_title(SACD, "disc.iso", 2, "New second");
}

/* =============================================================================
 * Text frames
 * ===========================================================================*/

static void test_other_text_frames_are_copied(void **state)
{
    tag_t tag;
    (void)state;

    tag_begin(&tag, 3);
    add_text(&tag, "TIT2", NULL, "Title");
    add_text(&tag, "TIT1", NULL, "Grouping text");
    add_text(&tag, "TXXX", "Mood", "Blue");
    add_text(&tag, "TXXX", "title", "Not the title");
    add_text(&tag, "TXXX", "b\xE4""d=name", "Odd");
    add_text(&tag, "TXXX", "Comment", "A remark");
    add_text(&tag, "TXXX", "replaygain_track_gain", "+1.23 dB");
    add_text(&tag, "TYER", NULL, "1999");
    add_text(&tag, "TDAT", NULL, "3112");
    add_text(&tag, "TLEN", NULL, "123456");
    write_tagged_dsf("in.dsf", &tag);

    dsdpipe_t *pipe = open_source(DSF, "in.dsf");
    assert_int_equal(dsdpipe_set_id3_version(pipe, 4), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_dsf(pipe, "out", true), DSDPIPE_OK);
    if (dsdpipe_has_flac_support()) {
        assert_int_equal(dsdpipe_add_sink_flac(pipe, "out", 24, 0), DSDPIPE_OK);
    }
    run_and_destroy(pipe);

    dsdpipe_metadata_t metadata = read_metadata(DSF, "out/01.dsf", 1);
    assert_string_equal(metadata.track_message, "A remark");
    assert_int_equal(metadata.year, 1999);
    assert_int_equal(metadata.month, 12);
    assert_int_equal(metadata.day, 31);
    assert_string_equal(dsdpipe_metadata_get_tag(&metadata, "TIT1"), "Grouping text");
    assert_string_equal(dsdpipe_metadata_get_tag(&metadata, "TXXX:Mood"), "Blue");
    assert_null(dsdpipe_metadata_get_tag(&metadata, "TLEN"));
    dsdpipe_metadata_free(&metadata);
    assert_int_equal(count_in_file("out/01.dsf", "TYER"), 0);
    assert_int_equal(count_in_file("out/01.dsf", "TDAT"), 0);
    assert_int_equal(count_in_file("out/01.dsf", "A remark"), 1);
    assert_int_equal(count_in_file("out/01.dsf", "+1.23 dB"), 1);

    if (dsdpipe_has_flac_support()) {
        assert_int_equal(count_in_file("out/01.flac", "Mood=Blue"), 1);
        assert_int_equal(count_in_file("out/01.flac", "COMMENT=A remark"), 1);
        assert_int_equal(count_in_file("out/01.flac", "A remark"), 1);
        assert_int_equal(count_in_file("out/01.flac", "Not the title"), 0);
        assert_int_equal(count_in_file("out/01.flac", "Odd"), 0);
        /* The volume of the audio is not the same */
        assert_int_equal(count_in_file("out/01.flac", "+1.23 dB"), 0);
    }
}

static void test_id3v23_is_the_default_of_every_output(void **state)
{
    static const char *const files[] = {
        "out/01.dsf", "out/01.dff", "master/Artist - Album.dff", "out/01.id3",
    };
    tag_t tag;
    (void)state;

    tag_begin(&tag, 4);
    add_text(&tag, "TIT2", NULL, "Title");
    add_text(&tag, "TPE2", NULL, "Artist");
    add_text(&tag, "TALB", NULL, "Album");
    add_text(&tag, "TDRC", NULL, "1999-12-31");
    add_text(&tag, "TDOR", NULL, "1965-03-01");
    add_text(&tag, "TMOO", NULL, "Blue");
    add_text(&tag, "TSOA", NULL, "Album, The");
    write_tagged_dsf("in.dsf", &tag);

    dsdpipe_t *pipe = open_source(DSF, "in.dsf");
    assert_int_equal(dsdpipe_set_id3_version(pipe, 2), DSDPIPE_ERROR_INVALID_ARG);
    assert_int_equal(dsdpipe_add_sink_dsf(pipe, "out", true), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_dsdiff(pipe, "out", false, false, true), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_dsdiff(pipe, "master", false, true, true), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_id3(pipe, "out", true), DSDPIPE_OK);
    run_and_destroy(pipe);

    for (size_t i = 0; i < sizeof(files) / sizeof(files[0]); i++) {
        assert_true(count_in_file(files[i], "ID3\3\0") > 0);
        assert_int_equal(count_in_file(files[i], "ID3\4\0"), 0);
        assert_true(count_in_file(files[i], "TYER\0\0\0\6\0\0\0" "1999") > 0);
        assert_true(count_in_file(files[i], "TDAT\0\0\0\6\0\0\0" "3112") > 0);
        assert_true(count_in_file(files[i], "TORY\0\0\0\6\0\0\0" "1965\0") > 0);
        assert_true(count_in_file(files[i], "Album, The") > 0);
        assert_int_equal(count_in_file(files[i], "TDRC"), 0);
        assert_int_equal(count_in_file(files[i], "TDOR"), 0);
        assert_int_equal(count_in_file(files[i], "TMOO"), 0);
    }
}

/* =============================================================================
 * Pictures
 * ===========================================================================*/

static void test_picture_goes_to_every_output(void **state)
{
    tag_t tag;
    (void)state;

    tag_begin(&tag, 3);
    add_text(&tag, "TIT2", NULL, "Title");
    add_text(&tag, "TPE2", NULL, "Artist");
    add_text(&tag, "TALB", NULL, "Album");
    add_picture(&tag, 0, "image/jpeg\0\3Front\0", JPEG);
    write_tagged_dsf("in.dsf", &tag);

    dsdpipe_t *pipe = open_source(DSF, "in.dsf");
    assert_int_equal(dsdpipe_add_sink_dsf(pipe, "out", true), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_dsdiff(pipe, "out", false, false, true), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_dsdiff(pipe, "master", false, true, true), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_id3(pipe, "out", true), DSDPIPE_OK);
    if (dsdpipe_has_flac_support()) {
        assert_int_equal(dsdpipe_add_sink_flac(pipe, "out", 24, 0), DSDPIPE_OK);
    }
    run_and_destroy(pipe);

    assert_picture(DSF, "out/01.dsf", "image/jpeg", JPEG, sizeof(JPEG) - 1);
    assert_picture(DSDIFF, "out/01.dff", "image/jpeg", JPEG, sizeof(JPEG) - 1);
    assert_picture(DSDIFF, "master/Artist - Album.dff", "image/jpeg", JPEG, sizeof(JPEG) - 1);
    assert_int_equal(count_in_file("master/Artist - Album.dff", JPEG), 1);
    assert_int_equal(count_in_file("out/01.id3", "image/jpeg\0\3\0" JPEG), 1);
    if (dsdpipe_has_flac_support()) {
        /* Front cover, type, no description, no dimensions, length */
        assert_int_equal(count_in_file("out/01.flac",
            "\0\0\0\3" "\0\0\0\xA" "image/jpeg" "\0\0\0\0"
            "\0\0\0\0" "\0\0\0\0" "\0\0\0\0" "\0\0\0\0" "\0\0\0\x25" JPEG), 1);
    }
}

static void test_choice_of_the_picture(void **state)
{
    tag_t tag;
    (void)state;

    /* The front cover, wherever it is */
    tag_begin(&tag, 4);
    add_picture(&tag, 0, "image/jpeg\0\4\0", OTHER_JPEG);
    add_picture(&tag, 1, "image/jpg\0\3\xFF\xFE" "C\0\0\0", JPEG);
    add_picture(&tag, 0, "image/jpeg\0\3\0", OTHER_JPEG);
    write_tagged_dsf("front.dsf", &tag);
    assert_picture(DSF, "front.dsf", "image/jpeg", JPEG, sizeof(JPEG) - 1);

    /* The first one without a front cover; links are not followed */
    tag_begin(&tag, 3);
    add_picture(&tag, 0, "-->\0\3\0", "http://example.com/cover.jpg");
    add_picture(&tag, 0, "image/jpeg\0\0\0", PNG);
    add_picture(&tag, 0, "image/jpeg\0\4\0", OTHER_JPEG);
    write_tagged_dsf("first.dsf", &tag);
    assert_picture(DSF, "first.dsf", "image/png", PNG, sizeof(PNG) - 1);

    tag_begin(&tag, 2);
    add_picture(&tag, 0, "PNG\3\0", PNG);
    write_tagged_dsf("v22.dsf", &tag);
    assert_picture(DSF, "v22.dsf", "image/png", PNG, sizeof(PNG) - 1);

    /* Other types keep their name if it can be written */
    tag_begin(&tag, 3);
    add_picture(&tag, 0, "image/webp\0\3\0", "RIFF");
    write_tagged_dsf("webp.dsf", &tag);
    assert_picture(DSF, "webp.dsf", "image/webp", "RIFF", 4);
    tag_begin(&tag, 3);
    add_picture(&tag, 0, "image/\xE9\0\3\0", "RIFF");
    write_tagged_dsf("odd.dsf", &tag);
    assert_picture(DSF, "odd.dsf", "image/", "RIFF", 4);
}

static void test_damaged_pictures_are_skipped(void **state)
{
    static const struct {
        const char *content;
        size_t size;
    } frames[] = {
        {"\0image/jpeg", 11},               /* no end of the type */
        {"\0image/jpeg\0", 12},
        {"\0image/jpeg\0\3", 13},
        {"\0image/jpeg\0\3text", 17},       /* no end of the description */
        {"\1image/jpeg\0\3a\0b\0c", 18},
        {"\0image/jpeg\0\3\0", 14},         /* no image */
        {"\0", 1},
    };
    tag_t tag;
    (void)state;

    for (size_t i = 0; i < sizeof(frames) / sizeof(frames[0]); i++) {
        tag_begin(&tag, 3);
        add_text(&tag, "TIT2", NULL, "Title");
        add_frame(&tag, "APIC", frames[i].content, frames[i].size);
        write_tagged_dsf("in.dsf", &tag);
        assert_title(DSF, "in.dsf", 1, "Title");
        assert_picture(DSF, "in.dsf", NULL, NULL, 0);
    }

    /* Longer than the tag */
    tag_begin(&tag, 3);
    add_text(&tag, "TIT2", NULL, "Title");
    add_sized_frame(&tag, "APIC", "\0image/jpeg\0\3\0" JPEG, 14 + sizeof(JPEG) - 1, 5000);
    write_tagged_dsf("in.dsf", &tag);
    assert_title(DSF, "in.dsf", 1, "Title");
    assert_picture(DSF, "in.dsf", NULL, NULL, 0);
}

static void test_cover_next_to_the_source(void **state)
{
    tag_t tag;
    (void)state;

    write_disc();
    write_text_file("cover.txt", JPEG);
    assert_picture(SACD, "disc.iso", NULL, NULL, 0);

    write_file("folder.png", (const uint8_t *)PNG, sizeof(PNG) - 1);
    assert_picture(SACD, "disc.iso", "image/png", PNG, sizeof(PNG) - 1);

    /* One that cannot be used does not hide the others */
    write_text_file("cover.jpg", "not an image");
    assert_picture(SACD, "disc.iso", "image/png", PNG, sizeof(PNG) - 1);
    write_file("disc.jpg", (const uint8_t *)JPEG, sizeof(JPEG) - 1);
    assert_picture(SACD, "disc.iso", "image/jpeg", JPEG, sizeof(JPEG) - 1);

    dsdpipe_t *pipe = open_source(SACD, "disc.iso");
    assert_int_equal(dsdpipe_add_sink_dsf(pipe, "out", true), DSDPIPE_OK);
    run_and_destroy(pipe);
    assert_picture(DSF, "out/01.dsf", "image/jpeg", JPEG, sizeof(JPEG) - 1);
    assert_picture(DSF, "out/02.dsf", "image/jpeg", JPEG, sizeof(JPEG) - 1);

    /* The picture in a tag goes first */
    tag_begin(&tag, 3);
    add_picture(&tag, 0, "image/jpeg\0\4\0", OTHER_JPEG);
    write_tagged_dsf("in.dsf", &tag);
    assert_picture(DSF, "in.dsf", "image/jpeg", OTHER_JPEG, sizeof(OTHER_JPEG) - 1);
}

/** The files next to an image are found before the image has its name */
static void test_files_next_to_a_copy(void **state)
{
    iso_image_t image = {0};
    tag_t tag;
    dsdpipe_metadata_t metadata;
    (void)state;

    build_disc(&image);
    tag_begin(&tag, 4);
    add_text(&tag, "TIT2", NULL, "New second");
    write_sidecar("stereo", NULL, &tag);
    write_text_file("disc.jpg", OTHER_JPEG);

    /* Not in the same read of the copy as the master TOC, which is needed to open the disc */
    const uint32_t held = image.multichannel.audio_start;
    assert_true(held / 256 > ISO_MASTER_TOC_LSN / 256 + 1);
    gate_t *gate = gate_create(&image, held, held);
    sacd_copy_t *copy = sacd_copy_start(gate_open_disc(gate), "disc.iso");
    dsdpipe_t *pipe = dsdpipe_create();
    gate_wait_for_read(gate);
    assert_int_equal(dsdpipe_set_source_sacd_input(pipe, sacd_copy_open_input(copy), "disc.iso",
                                                   DSDPIPE_CHANNEL_STEREO), DSDPIPE_OK);
    dsdpipe_metadata_init(&metadata);
    assert_int_equal(dsdpipe_get_track_metadata(pipe, 2, &metadata), DSDPIPE_OK);
    assert_false(file_exists("disc.iso"));
    assert_string_equal(metadata.track_title, "New second");
    assert_non_null(metadata.picture.data);
    dsdpipe_metadata_free(&metadata);
    dsdpipe_destroy(pipe);

    gate_open(gate);
    sacd_copy_destroy(copy);
    gate_destroy(gate);
    iso_free(&image);
}

static void test_cover_that_is_too_large(void **state)
{
    const size_t size = DSDPIPE_MAX_PICTURE_SIZE + 1;
    uint8_t *image = calloc(1, size);
    dsdpipe_metadata_t metadata;
    (void)state;

    assert_non_null(image);
    memcpy(image, JPEG, sizeof(JPEG) - 1);
    write_disc();
    write_file("cover.jpg", image, size);
    assert_picture(SACD, "disc.iso", NULL, NULL, 0);

    dsdpipe_metadata_init(&metadata);
    assert_int_equal(dsdpipe_metadata_set_picture(&metadata, "image/jpeg", image, size),
                     DSDPIPE_ERROR_INVALID_ARG);
    assert_null(metadata.picture.data);

    /* The largest one fits in every output */
    write_file("cover.jpg", image, size - 1);
    dsdpipe_t *pipe = open_source(SACD, "disc.iso");
    assert_int_equal(dsdpipe_select_tracks_str(pipe, "2"), DSDPIPE_OK);
    assert_int_equal(dsdpipe_add_sink_dsf(pipe, "out", true), DSDPIPE_OK);
    if (dsdpipe_has_flac_support()) {
        assert_int_equal(dsdpipe_add_sink_flac(pipe, "out", 24, 0), DSDPIPE_OK);
    }
    run_and_destroy(pipe);
    assert_picture(DSF, "out/02.dsf", "image/jpeg", (const char *)image, size - 1);
    free(image);
}

static void test_copies_share_the_picture(void **state)
{
    dsdpipe_metadata_t metadata, copy;
    (void)state;

    dsdpipe_metadata_init(&metadata);
    dsdpipe_metadata_init(&copy);
    assert_int_equal(dsdpipe_metadata_set_picture(&metadata, "image/png", (const uint8_t *)PNG,
                                                  sizeof(PNG) - 1), DSDPIPE_OK);
    assert_int_equal(dsdpipe_metadata_copy(&copy, &metadata), DSDPIPE_OK);
    assert_ptr_equal(copy.picture.data, metadata.picture.data);
    assert_int_equal(dsdpipe_metadata_set_picture(&metadata, NULL, NULL, 0), DSDPIPE_OK);
    assert_null(metadata.picture.data);
    assert_memory_equal(copy.picture.data, PNG, sizeof(PNG) - 1);
    assert_string_equal(copy.picture.mime_type, "image/png");
    dsdpipe_metadata_free(&copy);
    dsdpipe_metadata_free(&metadata);
}

#define tag_test(name) cmocka_unit_test_setup_teardown(name, enter_test_dir, leave_test_dir)

int main(void)
{
    const struct CMUnitTest tests[] = {
        tag_test(test_edited_tags_replace_the_disc_texts),
        tag_test(test_one_edited_track),
        tag_test(test_edits_of_the_other_area),
        tag_test(test_removed_tag_keeps_the_disc_texts),
        tag_test(test_picture_without_texts_keeps_the_disc_texts),
        tag_test(test_damaged_sidecar),
        tag_test(test_other_text_frames_are_copied),
        tag_test(test_id3v23_is_the_default_of_every_output),
        tag_test(test_picture_goes_to_every_output),
        tag_test(test_choice_of_the_picture),
        tag_test(test_damaged_pictures_are_skipped),
        tag_test(test_cover_next_to_the_source),
        tag_test(test_files_next_to_a_copy),
        tag_test(test_cover_that_is_too_large),
        tag_test(test_copies_share_the_picture),
    };

    return cmocka_run_group_tests_name("tags and covers", tests, NULL, NULL);
}
