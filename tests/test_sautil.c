/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief Unit tests for libsautil: XML parser, paths, base64, log file and thread pool.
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

#include <libsautil/base64.h>
#include <libsautil/log.h>
#include <libsautil/log_file.h>
#include <libsautil/mem.h>
#include <libsautil/sa_path.h>
#include <libsautil/sa_threads.h>
#include <libsautil/sa_tpool.h>
#include <libsautil/sxmlc.h>

#include <stdarg.h>
#include <stddef.h>
#include <setjmp.h>
#include <cmocka.h>

#include <errno.h>
#include <limits.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef _WIN32
#include <unistd.h>
#endif

/* =============================================================================
 * XML
 * ===========================================================================*/

static int parse(const char *xml, XMLDoc *doc)
{
    memset(doc, 0, sizeof(*doc));
    assert_true(XMLDoc_init(doc));
    return XMLDoc_parse_buffer_DOM(xml, "test", doc);
}

static void assert_rejected(const char *xml)
{
    XMLDoc doc;

    if (parse(xml, &doc)) {
        XMLDoc_free(&doc);
        fail_msg("accepted: %.60s", xml);
    }
    XMLDoc_free(&doc);
}

/* Returns depth nested <a> elements */
static char *nested_xml(int depth)
{
    char *xml = malloc((size_t)depth * 7 + 1);
    char *p = xml;

    assert_non_null(xml);
    for (int i = 0; i < depth; i++, p += 3)
        memcpy(p, "<a>", 3);
    for (int i = 0; i < depth; i++, p += 4)
        memcpy(p, "</a>", 4);
    *p = '\0';
    return xml;
}

static void test_xml_reads_document(void **state)
{
    XMLDoc doc;
    XMLNode *root, *child;
    const char *value = NULL;
    (void)state;

    assert_true(parse("<?xml version=\"1.0\"?>\n"
                      "<root><!-- a > b --><item id=\"7\">x &amp; y</item></root>",
                      &doc));

    root = XMLDoc_root(&doc);
    assert_non_null(root);
    assert_string_equal(root->tag, "root");
    assert_int_equal(XMLNode_get_children_count(root), 2);
    assert_string_equal(XMLNode_get_child(root, 0)->tag, " a > b ");

    child = XMLNode_get_child(root, 1);
    assert_string_equal(child->text, "x & y");
    assert_true(XMLNode_get_attribute(child, "id", &value));
    assert_string_equal(value, "7");
    free((void *)value);

    XMLDoc_free(&doc);
}

static void test_xml_rejects_malformed_input(void **state)
{
    static const char *const documents[] = {
        "<!--->", "<!-->", "<!--", "<!--->text", "<?>", "<?", "<![CDATA[]>",
        "<![CDATA[>", "<!DOCTYPE[>", "<", ">", "text", "<a", "<a></b>", "</a>",
        "<a b>", "<a b=>", "<a b=\">", "<a b=\"c>", "<a b='c\">", "<a =>",
        /* Cut off between two tags */
        "<a>", "<a>\n", "<a><b>text</b>", "<a><b>text</b>\n  ", "<a><b/>",
    };
    (void)state;

    for (size_t i = 0; i < sizeof(documents) / sizeof(documents[0]); i++)
        assert_rejected(documents[i]);
}

/* The start and end markers of a comment may not share characters */
static void test_xml_comment_markers_do_not_overlap(void **state)
{
    XMLDoc doc;
    XMLNode *comment;
    (void)state;

    assert_true(parse("<a><!---> text --></a>", &doc));
    comment = XMLNode_get_child(XMLDoc_root(&doc), 0);
    assert_non_null(comment);
    assert_int_equal(comment->tag_type, TAG_COMMENT);
    assert_string_equal(comment->tag, "-> text ");
    XMLDoc_free(&doc);
}

static void test_xml_limits_nesting(void **state)
{
    XMLDoc doc;
    char *xml;
    (void)state;

    xml = nested_xml(SXMLC_MAX_DEPTH);
    assert_true(parse(xml, &doc));
    XMLDoc_free(&doc);
    free(xml);

    xml = nested_xml(SXMLC_MAX_DEPTH + 1);
    assert_rejected(xml);
    free(xml);

    xml = nested_xml(100000);
    assert_rejected(xml);
    free(xml);
}

static void test_xml_nesting_limit_ignores_siblings(void **state)
{
    enum { SIBLINGS = SXMLC_MAX_DEPTH * 2 };
    char xml[SIBLINGS * 11 + 16];
    char *p = xml;
    XMLDoc doc;
    (void)state;

    p += sprintf(p, "<r>");
    for (int i = 0; i < SIBLINGS; i++)
        p += sprintf(p, i % 2 ? "<b/>" : "<a></a>");
    sprintf(p, "</r>");

    assert_true(parse(xml, &doc));
    assert_int_equal(XMLNode_get_children_count(XMLDoc_root(&doc)), SIBLINGS);
    XMLDoc_free(&doc);
}

static void test_xml_dup_copies_text_and_children(void **state)
{
    XMLDoc doc;
    XMLNode *copy;
    (void)state;

    assert_true(parse("<a k=\"v\">one<b>two</b></a>", &doc));
    copy = XMLNode_dup(XMLDoc_root(&doc), TRUE);
    XMLDoc_free(&doc);

    assert_non_null(copy);
    assert_string_equal(copy->text, "one");
    assert_int_equal(copy->n_attributes, 1);
    assert_int_equal(XMLNode_get_children_count(copy), 1);
    assert_string_equal(XMLNode_get_child(copy, 0)->text, "two");
    assert_ptr_equal(XMLNode_get_child(copy, 0)->father, copy);

    XMLNode_free(copy);
    free(copy);
}

/* =============================================================================
 * Paths
 * ===========================================================================*/

/* Compares with expected, written with '/' as separator */
static void assert_path(char *path, const char *expected)
{
    assert_non_null(path);
    for (char *p = path; *p; p++)
        if (*p == '\\')
            *p = '/';
    assert_string_equal(path, expected);
    sa_free(path);
}

static void test_make_path_keeps_base_directory(void **state)
{
    static const char *const bases[] = {
        ".", "./out", "../x", "../../x", ".hidden", "/a/.hidden", "a.b.", " a ", "/",
    };
    char expected[64];
    (void)state;

    for (size_t i = 0; i < sizeof(bases) / sizeof(bases[0]); i++) {
        const char *base = bases[i];
        snprintf(expected, sizeof(expected), "%s%st.wav", base,
                 strcmp(base, "/") ? "/" : "");
        assert_path(sa_make_path(base, NULL, "t", "wav"), expected);
    }

    assert_path(sa_make_path("./out/", NULL, "t", "wav"), "./out/t.wav");
}

static void test_make_path_components(void **state)
{
    (void)state;

    assert_path(sa_make_path(NULL, NULL, "t", NULL), "t");
    assert_path(sa_make_path("", NULL, "t", "dsf"), "t.dsf");
    assert_path(sa_make_path("out", "Disc 1", "t", "dsf"), "out/Disc 1/t.dsf");
    assert_path(sa_make_path("out", "../up", "../a:b?", "dsf"), "out/_up/_a_b_.dsf");
    assert_path(sa_make_path("out", NULL, "...", "dsf"), "out/untitled.dsf");
}

static void test_make_path_shortens_names_between_characters(void **state)
{
    char name[401];
    char *path;
    size_t len;
    (void)state;

    for (size_t i = 0; i < 200; i++)
        memcpy(name + 2 * i, "\xc3\xa9", 2);
    name[400] = '\0';

    path = sa_make_path(NULL, NULL, name, "flac");
    assert_non_null(path);
    len = strlen(path);
    assert_uint_in_range(len, SA_FILENAME_MAX - 1, SA_FILENAME_MAX);
    assert_string_equal(path + len - 5, ".flac");
    assert_int_equal((len - 5) % 2, 0);
    assert_memory_equal(path, name, len - 5);
    sa_free(path);
}

static void test_sanitize_filepath(void **state)
{
    static const char *const cases[][2] = {
        { "./output", "./output" },
        { "../a/../b", "../a/../b" },
        { "/music/a.b/c.dsf", "/music/a.b/c.dsf" },
        { "C:/what?/<x>|\"y\"*", "C:/what_/_x___y__" },
        { "/a / b./..c../d", "/a/b/c/d" },
        { "a/.../b", "a/_/b" },
        { "a\tb\x7f/", "a_b_/" },
        { "\xc3\xa9/\xe3\x81\x82", "\xc3\xa9/\xe3\x81\x82" },
        { "", "" },
    };
    (void)state;

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        char *path = sa_strdup(cases[i][0]);
        assert_non_null(path);
        sa_sanitize_filepath(path, strlen(path) + 1);
        assert_string_equal(path, cases[i][1]);
        sa_free(path);
    }
}

static void write_file(const char *path)
{
    FILE *f = fopen(path, "wb");
    assert_non_null(f);
    fclose(f);
}

#ifndef _WIN32 /* A whole path is limited to 260 characters there */
static void test_unique_path_numbers_existing_names(void **state)
{
    char name[SA_FILENAME_MAX + 1];
    char *first, *second;
    (void)state;

    /* So long that the number only fits if the name is shortened */
    memset(name, 'n', sizeof(name) - 1);
    name[sizeof(name) - 1] = '\0';

    first = sa_unique_path(".", name, "x");
    assert_non_null(first);
    write_file(first);

    second = sa_unique_path(".", name, "x");
    assert_non_null(second);
    assert_string_not_equal(first, second);
    assert_string_equal(second + strlen(second) - 6, " (1).x");
    assert_false(sa_path_exists(second));

    remove(first);
    sa_free(first);
    sa_free(second);
}
#endif

static void test_unique_folder_numbers_the_last_one(void **state)
{
    (void)state;

    assert_path(sa_unique_folder("unique", "a/b"), "unique/a/b");
    assert_int_equal(sa_mkdir_p("unique/a/b", NULL, 0755), 0);
    assert_path(sa_unique_folder("unique", "a/b"), "unique/a/b (1)");
    assert_path(sa_unique_folder("unique", "a/c"), "unique/a/c");
    assert_path(sa_unique_folder("unique", "a"), "unique/a (1)");
    assert_null(sa_unique_folder("unique", "a/"));
    remove("unique/a/b");
    remove("unique/a");
    remove("unique");
}

static void test_same_file(void **state)
{
    (void)state;

    write_file("same_a");
    write_file("same_b");
    assert_true(sa_same_file("same_a", "./same_a"));
    assert_false(sa_same_file("same_a", "same_b"));
    assert_false(sa_same_file("same_a", "missing"));
    assert_false(sa_same_file("missing", "missing"));
#ifndef _WIN32
    unlink("same_link");
    assert_int_equal(symlink("same_a", "same_link"), 0);
    assert_true(sa_same_file("same_link", "same_a"));
    remove("same_link");
#endif
    remove("same_a");
    remove("same_b");
}

static void test_mkdir_p_reports_failure(void **state)
{
    (void)state;

    write_file("plain_file");
    assert_int_not_equal(sa_mkdir_p("plain_file", NULL, 0755), 0);
    assert_int_not_equal(sa_mkdir_p("plain_file/sub", NULL, 0755), 0);
    assert_int_not_equal(sa_mkdir_p("", NULL, 0755), 0);
    assert_int_not_equal(sa_mkdir_p(NULL, NULL, 0755), 0);
    remove("plain_file");
}

#ifndef _WIN32
static mode_t permissions(const char *path)
{
    struct stat st;
    assert_int_equal(stat(path, &st), 0);
    return st.st_mode & 07777;
}

static void test_mkdir_p_keeps_existing_permissions(void **state)
{
    mode_t old_umask = umask(022);
    (void)state;

    rmdir("private/a/b");
    rmdir("private/a");
    rmdir("private");
    assert_int_equal(mkdir("private", 0700), 0);

    assert_int_equal(sa_mkdir_p("private/a/b/", NULL, 0755), 0);
    assert_int_equal(permissions("private"), 0700);
    assert_int_equal(permissions("private/a/b"), 0755);

    /* All directories exist */
    assert_int_equal(sa_mkdir_p("private", NULL, 0755), 0);
    assert_int_equal(sa_mkdir_p("private/a", "private", 0700), 0);
    assert_int_equal(permissions("private"), 0700);
    assert_int_equal(permissions("private/a"), 0755);

    /* A base that is longer than the path */
    assert_int_equal(sa_mkdir_p("private", "private/a/b/c/d", 0755), 0);

    assert_int_equal(rmdir("private/a/b"), 0);
    assert_int_equal(rmdir("private/a"), 0);
    assert_int_equal(rmdir("private"), 0);
    umask(old_umask);
}
#endif

/* =============================================================================
 * Base64
 * ===========================================================================*/

static void test_base64_round_trip(void **state)
{
    /* RFC 4648 test vectors */
    static const struct { const char *plain, *encoded; } vectors[] = {
        { "", "" }, { "f", "Zg==" }, { "fo", "Zm8=" }, { "foo", "Zm9v" },
        { "foob", "Zm9vYg==" }, { "fooba", "Zm9vYmE=" }, { "foobar", "Zm9vYmFy" },
    };
    (void)state;

    for (size_t i = 0; i < sizeof(vectors) / sizeof(vectors[0]); i++) {
        int plain_len = (int)strlen(vectors[i].plain);
        int encoded_len = (int)strlen(vectors[i].encoded);
        /* Exact heap sizes let the address sanitizer see any overrun */
        int size = SA_BASE64_SIZE(plain_len);
        char *encoded = malloc((size_t)size);
        int decoded_size = (int)SA_BASE64_DECODE_SIZE(encoded_len);
        uint8_t *decoded = malloc((size_t)decoded_size + 1);

        assert_null(sa_base64_encode(encoded, size - 1,
                                     (const uint8_t *)vectors[i].plain, plain_len));
        assert_non_null(sa_base64_encode(encoded, size,
                                         (const uint8_t *)vectors[i].plain, plain_len));
        assert_string_equal(encoded, vectors[i].encoded);

        assert_int_equal(sa_base64_decode(decoded, encoded, decoded_size), plain_len);
        assert_memory_equal(decoded, vectors[i].plain, (size_t)plain_len);

        free(encoded);
        free(decoded);
    }
}

static void test_base64_decode_edge_cases(void **state)
{
    uint8_t out[8];
    (void)state;

    assert_true(sa_base64_decode(out, "Zm9v!mFy", sizeof(out)) < 0);
    assert_true(sa_base64_decode(out, "Zm 9v", sizeof(out)) < 0);
    assert_true(sa_base64_decode(out, "\xff\xfe", sizeof(out)) < 0);
    assert_int_equal(sa_base64_decode(out, "=", sizeof(out)), 0);

    /* Output is cut at the buffer size */
    memset(out, 0xaa, sizeof(out));
    assert_int_equal(sa_base64_decode(out, "Zm9vYmFy", 2), 2);
    assert_memory_equal(out, "fo\xaa", 3);
}

/* =============================================================================
 * Thread pool
 * ===========================================================================*/

enum { JOBS = 2000, THREADS = 4 };

static void *square(void *arg)
{
    int *value = arg;

    if (*value % 7 == 0)
        thrd_yield();
    *value *= *value;
    return value;
}

static void take_result(sa_tpool_process *q, int expected)
{
    sa_tpool_result *r = sa_tpool_next_result_wait(q);
    int *value;

    assert_non_null(r);
    value = sa_tpool_result_data(r);
    assert_int_equal(*value, expected * expected);
    sa_tpool_delete_result(r, 0);
}

static void test_tpool_returns_results_in_order(void **state)
{
    sa_tpool *pool = sa_tpool_init(THREADS);
    sa_tpool_process *q;
    int *values = malloc(JOBS * sizeof(*values));
    int taken = 0;
    (void)state;

    assert_non_null(pool);
    assert_non_null(values);
    q = sa_tpool_process_init(pool, THREADS * 2, 0);
    assert_non_null(q);

    for (int i = 0; i < JOBS; i++) {
        values[i] = i;
        while (sa_tpool_dispatch3(pool, q, square, &values[i], NULL, NULL, 1) != 0) {
            assert_int_equal(errno, EAGAIN);
            take_result(q, taken++);
        }
    }
    while (taken < JOBS)
        take_result(q, taken++);

    assert_int_equal(sa_tpool_process_flush(q), 0);
    assert_true(sa_tpool_process_empty(q));

    sa_tpool_process_destroy(q);
    sa_tpool_destroy(pool);
    free(values);
}

static atomic_int g_jobs_run;
static atomic_int g_jobs_dropped;

static void *count_run(void *arg)
{
    atomic_fetch_add(&g_jobs_run, 1);
    return arg;
}

static void count_dropped(void *arg)
{
    (void)arg;
    atomic_fetch_add(&g_jobs_dropped, 1);
}

static void test_tpool_accounts_for_every_job_on_reset(void **state)
{
    sa_tpool *pool = sa_tpool_init(THREADS);
    sa_tpool_process *q = sa_tpool_process_init(pool, JOBS, 0);
    int value = 3;
    (void)state;

    atomic_store(&g_jobs_run, 0);
    atomic_store(&g_jobs_dropped, 0);
    for (int i = 0; i < JOBS; i++)
        assert_int_equal(sa_tpool_dispatch3(pool, q, count_run, &value,
                                            count_dropped, NULL, -1), 0);
    assert_int_equal(sa_tpool_process_reset(q, 0), 0);

    assert_int_equal(atomic_load(&g_jobs_run) + atomic_load(&g_jobs_dropped), JOBS);
    assert_true(sa_tpool_process_empty(q));

    /* The queue works again and starts a new sequence */
    assert_int_equal(sa_tpool_dispatch(pool, q, square, &value), 0);
    take_result(q, 3);

    sa_tpool_process_destroy(q);
    sa_tpool_destroy(pool);
}

static void *use_up_memory(void *arg)
{
    sa_max_alloc(1);
    return arg;
}

/* A job that is accepted has a result, whatever happens after that */
static void test_tpool_needs_no_memory_for_results(void **state)
{
    sa_tpool *pool = sa_tpool_init(1);
    sa_tpool_process *q = sa_tpool_process_init(pool, THREADS, 0);
    int value = 3;
    (void)state;

    assert_int_equal(sa_tpool_dispatch(pool, q, use_up_memory, &value), 0);
    sa_tpool_result *r = sa_tpool_next_result_wait(q);
    int refused = sa_tpool_dispatch(pool, q, square, &value);
    sa_max_alloc(INT_MAX);
    assert_non_null(r);
    assert_ptr_equal(sa_tpool_result_data(r), &value);
    sa_tpool_delete_result(r, 0);
    assert_int_equal(refused, -1);

    /* Neither the queue nor its only thread is lost */
    assert_int_equal(sa_tpool_dispatch(pool, q, square, &value), 0);
    take_result(q, 3);

    sa_tpool_process_destroy(q);
    sa_tpool_destroy(pool);
}

static int wait_for_result(void *arg)
{
    return sa_tpool_next_result_wait(arg) != NULL;
}

static void test_tpool_shutdown_wakes_waiting_consumer(void **state)
{
    sa_tpool *pool = sa_tpool_init(THREADS);
    sa_tpool_process *q = sa_tpool_process_init(pool, THREADS, 0);
    thrd_t consumer;
    int got_result = -1;
    (void)state;

    assert_int_equal(thrd_create(&consumer, wait_for_result, q), thrd_success);
    sa_tpool_process_shutdown(q);
    assert_int_equal(thrd_join(consumer, &got_result), thrd_success);
    assert_int_equal(got_result, 0);
    assert_true(sa_tpool_process_is_shutdown(q));

    sa_tpool_process_destroy(q);
    sa_tpool_destroy(pool);
}

/* =============================================================================
 * Log file
 * ===========================================================================*/

#define LOG_FILE "test.log"

static unsigned g_callback_messages;

static void count_messages(void *context, int level, const char *format, va_list args)
{
    (void)context;
    (void)level;
    (void)format;
    (void)args;
    g_callback_messages++;
}

static int start_without_log(void **state)
{
    (void)state;
    remove(LOG_FILE);
    g_callback_messages = 0;
    sa_log_set_callback(count_messages);
    return 0;
}

static int end_log(void **state)
{
    (void)state;
    sa_log_close_file();
    sa_log_set_callback(sa_log_default_callback);
    remove(LOG_FILE);
    return 0;
}

/** Read the next line without its line break and its date and time */
static bool read_message(FILE *file, char *message, size_t size)
{
    char line[512];
    int length = 0;

    if (!fgets(line, sizeof(line), file)) {
        return false;
    }
    assert_non_null(strchr(line, '\n'));
    *strchr(line, '\n') = '\0';
    (void)sscanf(line, "%*4d-%*2d-%*2d %*2d:%*2d:%*2d.%*3d %n", &length);
    if (length != 24) {
        fail_msg("No date and time: %s", line);
    }
    assert_true(strlen(line + length) < size);
    strcpy(message, line + length);
    return true;
}

static void assert_log(const char *const *expected, size_t count)
{
    FILE *file = fopen(LOG_FILE, "r");
    char message[512];

    assert_non_null(file);
    for (size_t i = 0; i < count; i++) {
        assert_true(read_message(file, message, sizeof(message)));
        assert_string_equal(message, expected[i]);
    }
    assert_false(read_message(file, message, sizeof(message)));
    fclose(file);
}

/** The file has everything, and the console what it had before */
static void test_log_file_has_all_levels(void **state)
{
    static const char *const expected[] = {
        "[error] one 1", "[warning] two", "[info] three", "[verbose] four", "[debug] five",
        "[warning] file only 6"
    };
    const int level = sa_log_get_level();
    (void)state;

    sa_log(NULL, SA_LOG_ERROR, "before the file\n");
    assert_int_equal(sa_log_open_file(LOG_FILE), 0);
    sa_log_set_level(SA_LOG_QUIET);
    sa_log(NULL, SA_LOG_ERROR, "one %d\n", 1);
    sa_log(NULL, SA_LOG_WARNING, "two\n");
    sa_log(NULL, SA_LOG_INFO, "three\n");
    sa_log(NULL, SA_LOG_VERBOSE, "four\n");
    sa_log(NULL, SA_LOG_DEBUG, "five\n");
    sa_log_file_only(SA_LOG_WARNING, "file only %d", 6);
    sa_log_set_level(level);

    /* Without closing it: a program that crashes does not do that either */
    assert_log(expected, 6);
    assert_int_equal(g_callback_messages, 6);
}

static void test_log_file_is_appended(void **state)
{
    static const char *const expected[] = {"[info] first", "[info] second"};
    (void)state;

    assert_int_equal(sa_log_open_file(LOG_FILE), 0);
    sa_log(NULL, SA_LOG_INFO, "first\n");
    sa_log_close_file();
    sa_log(NULL, SA_LOG_INFO, "in no file\n");
    assert_int_equal(sa_log_open_file(LOG_FILE), 0);
    sa_log(NULL, SA_LOG_INFO, "second\n");
    sa_log_close_file();
    assert_log(expected, 2);
}

static void test_log_file_has_one_line_per_message(void **state)
{
    static const char *const expected[] = {"[info] a title  with breaks", "[info] next"};
    (void)state;

    assert_int_equal(sa_log_open_file(LOG_FILE), 0);
    sa_log(NULL, SA_LOG_INFO, "a title\r\nwith breaks\n\n");
    sa_log(NULL, SA_LOG_INFO, "next\n");
    assert_log(expected, 2);
}

static void test_log_file_that_cannot_be_opened(void **state)
{
    static const char *const expected[] = {"[info] still here"};
    (void)state;

    assert_int_equal(sa_log_open_file("missing_folder/" LOG_FILE), -1);
    assert_int_equal(sa_log_open_file(LOG_FILE), 0);
    assert_int_equal(sa_log_open_file("missing_folder/" LOG_FILE), -1);
    sa_log(NULL, SA_LOG_INFO, "still here\n");
    assert_log(expected, 1);
}

enum { LOG_MESSAGES = 500 };

static int write_messages(void *arg)
{
    for (int i = 0; i < LOG_MESSAGES; i++) {
        sa_log(NULL, SA_LOG_INFO, "thread %d message %d end\n", *(const int *)arg, i);
    }
    return 0;
}

static void test_log_file_from_several_threads(void **state)
{
    thrd_t threads[THREADS];
    int numbers[THREADS], next[THREADS] = {0};
    char message[512], expected[64];
    int count = 0;
    (void)state;

    sa_log_set_callback(NULL);
    assert_int_equal(sa_log_open_file(LOG_FILE), 0);
    for (int i = 0; i < THREADS; i++) {
        numbers[i] = i;
        assert_int_equal(thrd_create(&threads[i], write_messages, &numbers[i]), thrd_success);
    }
    for (int i = 0; i < THREADS; i++) {
        thrd_join(threads[i], NULL);
    }

    FILE *file = fopen(LOG_FILE, "r");
    assert_non_null(file);
    while (read_message(file, message, sizeof(message))) {
        int thread = -1;
        assert_int_equal(sscanf(message, "[info] thread %d", &thread), 1);
        assert_true(thread >= 0 && thread < THREADS);
        snprintf(expected, sizeof(expected), "[info] thread %d message %d end", thread,
                 next[thread]++);
        assert_string_equal(message, expected);
        count++;
    }
    fclose(file);
    assert_int_equal(count, THREADS * LOG_MESSAGES);
}

#define log_test(name) cmocka_unit_test_setup_teardown(name, start_without_log, end_log)

int main(void)
{
    const struct CMUnitTest tests[] = {
        cmocka_unit_test(test_xml_reads_document),
        cmocka_unit_test(test_xml_rejects_malformed_input),
        cmocka_unit_test(test_xml_comment_markers_do_not_overlap),
        cmocka_unit_test(test_xml_limits_nesting),
        cmocka_unit_test(test_xml_nesting_limit_ignores_siblings),
        cmocka_unit_test(test_xml_dup_copies_text_and_children),
        cmocka_unit_test(test_make_path_keeps_base_directory),
        cmocka_unit_test(test_make_path_components),
        cmocka_unit_test(test_make_path_shortens_names_between_characters),
        cmocka_unit_test(test_sanitize_filepath),
#ifndef _WIN32
        cmocka_unit_test(test_unique_path_numbers_existing_names),
#endif
        cmocka_unit_test(test_unique_folder_numbers_the_last_one),
        cmocka_unit_test(test_same_file),
        cmocka_unit_test(test_mkdir_p_reports_failure),
#ifndef _WIN32
        cmocka_unit_test(test_mkdir_p_keeps_existing_permissions),
#endif
        cmocka_unit_test(test_base64_round_trip),
        cmocka_unit_test(test_base64_decode_edge_cases),
        cmocka_unit_test(test_tpool_returns_results_in_order),
        cmocka_unit_test(test_tpool_accounts_for_every_job_on_reset),
        cmocka_unit_test(test_tpool_needs_no_memory_for_results),
        cmocka_unit_test(test_tpool_shutdown_wakes_waiting_consumer),
        log_test(test_log_file_has_all_levels),
        log_test(test_log_file_is_appended),
        log_test(test_log_file_has_one_line_per_message),
        log_test(test_log_file_that_cannot_be_opened),
        log_test(test_log_file_from_several_threads),
    };

    return cmocka_run_group_tests(tests, NULL, NULL);
}
