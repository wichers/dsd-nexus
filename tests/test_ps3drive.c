/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief Unit tests for libps3drive against a simulated drive.
 *
 * This file implements the SCSI pass-through interface of sg_pt.h, so the
 * linker does not take the real one from the library.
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

#include <libps3drive/ps3drive.h>
#include <libsautil/log.h>

#include "ps3drive_crypto.h"
#include "ps3drive_internal.h"
#include "ps3drive_keys.h"

#include <sg_cmds_ps3.h>
#include <sg_pt.h>
#include <sg_unaligned.h>

#include <stdarg.h>
#include <stddef.h>
#include <setjmp.h>
#include <cmocka.h>

#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* =============================================================================
 * Simulated drive
 * ===========================================================================*/

enum {
    OP_TEST_UNIT_READY = 0x00,
    OP_INQUIRY = 0x12,
    OP_START_STOP = 0x1b,
    OP_READ_CAPACITY = 0x25,
    OP_WRITE_BUFFER = 0x3b,
    OP_GET_CONFIGURATION = 0x46,
    OP_REPORT_KEY = 0xa4,
    OP_READ_12 = 0xa8,
    OP_READ_DISC_STRUCTURE = 0xad,
};

/* Sense key, additional code and qualifier */
#define SENSE_BECOMING_READY 0x020401
#define SENSE_NO_DISC 0x023a00
#define SENSE_UNKNOWN_FIELD 0x052400
#define SENSE_NEW_DISC 0x062800

#define PS3_PRODUCT "PS-SYSTEM   302R"
#define OTHER_PRODUCT "BD-RE  BH16NS40 "

static struct {
    const char *product;  /* 16 characters, padded with spaces */
    int inquiry_fails;
    int inquiry_fails_after_flash;
    int failing_command;  /* The next failures commands with this code fail */
    int failures;
    int failure_sense;    /* 0 for a transport error */
    int unit_sense;       /* What TEST UNIT READY says, 0 for ready */
    int reply_missing;    /* Bytes cut off from the reply to REPORT KEY and READ CAPACITY */
    int readable;         /* Bytes on the disc */
    int open_devices;
    int firmware_writes;
    uint8_t layer_list[16];
    uint32_t layer_sectors[2];
    int layer;            /* selected layer */
    int layer_selections;
    uint8_t certificate[208];
    uint8_t key2[180];
    int last_key_block;   /* last key block the host asked for */
} g_drive;

struct sg_pt_base {
    const unsigned char *cdb;
    unsigned char *data_in;
    int data_in_len;
    unsigned char *sense;
    int sense_len;
    int resid;
    int category;
};

static void reply(struct sg_pt_base *pt, const void *data, int len)
{
    len = len < pt->data_in_len ? len : pt->data_in_len;
    memcpy(pt->data_in, data, (size_t)len);
    pt->resid = pt->data_in_len - len;
}

static void fail_command(struct sg_pt_base *pt, int sense)
{
    pt->category = SCSI_PT_RESULT_TRANSPORT_ERR;
    if (sense != 0) {
        memset(pt->sense, 0, (size_t)pt->sense_len);
        pt->sense[0] = 0x70;
        pt->sense[2] = (unsigned char)(sense >> 16);
        pt->sense[7] = 10;
        pt->sense[12] = (unsigned char)(sense >> 8);
        pt->sense[13] = (unsigned char)sense;
        pt->category = SCSI_PT_RESULT_SENSE;
    }
}

int do_scsi_pt(struct sg_pt_base *pt, int fd, int timeout_secs, int verbose)
{
    (void)fd;
    (void)timeout_secs;
    (void)verbose;

    if (g_drive.failures > 0 && pt->cdb[0] == g_drive.failing_command) {
        g_drive.failures--;
        fail_command(pt, g_drive.failure_sense);
        return SCSI_PT_DO_START_OK;
    }

    switch (pt->cdb[0]) {
    case OP_TEST_UNIT_READY:
        if (g_drive.unit_sense != 0)
            fail_command(pt, g_drive.unit_sense);
        break;
    case OP_READ_12: {
        const int start = (int)sg_get_unaligned_be32(pt->cdb + 2) * PS3DRIVE_SECTOR_SIZE;
        const int left = g_drive.readable > start ? g_drive.readable - start : 0;
        if (left < pt->data_in_len)
            pt->resid = pt->data_in_len - left;
        break;
    }
    case OP_INQUIRY: {
        uint8_t identity[36] = { 0x05 };
        if (g_drive.inquiry_fails ||
            (g_drive.inquiry_fails_after_flash && g_drive.firmware_writes > 0)) {
            fail_command(pt, 0);
            break;
        }
        memcpy(identity + 8, "SONY    ", 8);
        memcpy(identity + 16, g_drive.product, 16);
        memcpy(identity + 32, "1.00", 4);
        reply(pt, identity, sizeof(identity));
        break;
    }
    case OP_WRITE_BUFFER:
        g_drive.firmware_writes++;
        break;
    case OP_START_STOP:
        g_drive.layer = pt->cdb[3];
        g_drive.layer_selections++;
        break;
    case OP_READ_CAPACITY: {
        uint8_t capacity[8];
        sg_put_unaligned_be32(g_drive.layer_sectors[g_drive.layer] - 1, capacity);
        sg_put_unaligned_be32(2048, capacity + 4);
        reply(pt, capacity, (int)sizeof(capacity) - g_drive.reply_missing);
        break;
    }
    case OP_READ_DISC_STRUCTURE:
        reply(pt, g_drive.layer_list, sizeof(g_drive.layer_list));
        break;
    case OP_REPORT_KEY:
        if (!pt->data_in)
            break;
        g_drive.last_key_block = pt->cdb[6];
        memset(pt->data_in, 0, (size_t)pt->data_in_len);
        if (pt->cdb[6] == 2)
            reply(pt, g_drive.certificate, sizeof(g_drive.certificate));
        else if (pt->cdb[6] == 3)
            reply(pt, g_drive.key2, (int)sizeof(g_drive.key2) - g_drive.reply_missing);
        break;
    default:
        break;
    }
    return SCSI_PT_DO_START_OK;
}

struct sg_pt_base *construct_scsi_pt_obj(void)
{
    static struct sg_pt_base pt;
    memset(&pt, 0, sizeof(pt));
    return &pt;
}

void set_scsi_pt_cdb(struct sg_pt_base *pt, const unsigned char *cdb, int cdb_len)
{
    (void)cdb_len;
    pt->cdb = cdb;
}

void set_scsi_pt_data_in(struct sg_pt_base *pt, unsigned char *data, int len)
{
    pt->data_in = data;
    pt->data_in_len = len;
}

int scsi_pt_open_device(const char *name, int read_only, int verbose)
{
    (void)name;
    (void)read_only;
    (void)verbose;
    g_drive.open_devices++;
    return 3;
}

int scsi_pt_open_flags(const char *name, int flags, int verbose)
{
    return scsi_pt_open_device(name, flags, verbose);
}

int scsi_pt_close_device(int fd) { (void)fd; g_drive.open_devices--; return 0; }
void destruct_scsi_pt_obj(struct sg_pt_base *pt) { (void)pt; }
void set_scsi_pt_data_out(struct sg_pt_base *pt, const unsigned char *data, int len)
{ (void)pt; (void)data; (void)len; }
void set_scsi_pt_sense(struct sg_pt_base *pt, unsigned char *sense, int len)
{ pt->sense = sense; pt->sense_len = len; }
void set_scsi_pt_packet_id(struct sg_pt_base *pt, int id) { (void)pt; (void)id; }
int get_scsi_pt_result_category(const struct sg_pt_base *pt)
{ return pt->category; }
int get_scsi_pt_resid(const struct sg_pt_base *pt) { return pt->resid; }
int get_scsi_pt_status_response(const struct sg_pt_base *pt) { (void)pt; return 0; }
int get_scsi_pt_sense_len(const struct sg_pt_base *pt)
{ return pt->category == SCSI_PT_RESULT_SENSE ? 18 : 0; }
int get_scsi_pt_duration_ms(const struct sg_pt_base *pt) { (void)pt; return -1; }
char *get_scsi_pt_os_err_str(const struct sg_pt_base *pt, int len, char *b)
{ (void)pt; (void)len; b[0] = '\0'; return b; }
char *get_scsi_pt_transport_err_str(const struct sg_pt_base *pt, int len, char *b)
{ (void)pt; (void)len; b[0] = '\0'; return b; }

/* =============================================================================
 * Fixture
 * ===========================================================================*/

static int setup(void **state)
{
    ps3drive_t *handle = NULL;

    memset(&g_drive, 0, sizeof(g_drive));
    g_drive.product = PS3_PRODUCT;
    g_drive.unit_sense = SENSE_NO_DISC;
    g_drive.layer_sectors[0] = 1000;
    g_drive.layer_sectors[1] = 2000;
    if (ps3drive_open("simulated", &handle) != PS3DRIVE_OK)
        return -1;
    *state = handle;
    return 0;
}

static int teardown(void **state)
{
    return ps3drive_close(*state) == PS3DRIVE_OK ? 0 : -1;
}

static void fail_commands(int command, int count, int sense)
{
    g_drive.failing_command = command;
    g_drive.failures = count;
    g_drive.failure_sense = sense;
}

/* Fills the layer list; claimed is the number of layers the header announces */
static void set_layers(int claimed, const uint16_t *types, int count)
{
    sg_put_unaligned_be16((uint16_t)(4 + 2 * claimed), g_drive.layer_list);
    g_drive.layer_list[4] = (uint8_t)claimed;
    for (int i = 0; i < count; i++)
        sg_put_unaligned_be16(types[i], g_drive.layer_list + 6 + 2 * i);
}

/* =============================================================================
 * Identification
 * ===========================================================================*/

static void test_open_identifies_the_drive(void **state)
{
    ps3drive_info_t info;
    ps3drive_type_t type = PS3DRIVE_TYPE_UNKNOWN;
    bool is_ps3 = false;

    assert_int_equal(ps3drive_get_info(*state, &info), PS3DRIVE_OK);
    assert_string_equal(info.vendor_id, "SONY");
    assert_string_equal(info.product_id, PS3_PRODUCT);
    assert_int_equal(ps3drive_get_type(*state, &type), PS3DRIVE_OK);
    assert_string_equal(ps3drive_type_string(type), PS3_PRODUCT);
    assert_true(info.drive_type == (uint64_t)type);

    assert_int_equal(ps3drive_is_ps3_drive("simulated", &is_ps3), PS3DRIVE_OK);
    assert_true(is_ps3);
}

static void test_open_refuses_another_drive(void **state)
{
    ps3drive_t *handle = NULL;
    bool is_ps3 = true;
    int open_devices = g_drive.open_devices;

    (void)state;
    g_drive.product = OTHER_PRODUCT;
    assert_int_equal(ps3drive_open("simulated", &handle), PS3DRIVE_ERR_NOT_PS3_DRIVE);
    assert_null(handle);
    assert_int_equal(ps3drive_is_ps3_drive("simulated", &is_ps3), PS3DRIVE_OK);
    assert_false(is_ps3);
    assert_int_equal(g_drive.open_devices, open_devices);
}

/* Not knowing what the drive is differs from knowing that it is another one */
static void test_failed_identification_is_an_error(void **state)
{
    bool is_ps3 = true;

    (void)state;
    g_drive.inquiry_fails = 1;
    assert_int_equal(ps3drive_is_ps3_drive("simulated", &is_ps3), PS3DRIVE_ERR_SCSI_FAILED);
    assert_false(is_ps3);
}

/* The device behind an open handle can be replaced */
static void test_firmware_is_not_sent_to_another_drive(void **state)
{
    static const uint8_t firmware[64] = { 1 };

    g_drive.product = OTHER_PRODUCT;
    assert_int_equal(ps3drive_update_firmware(*state, firmware, sizeof(firmware), 0, 1),
                     PS3DRIVE_ERR_NOT_PS3_DRIVE);
    assert_int_equal(g_drive.firmware_writes, 0);
    assert_int_equal(g_drive.layer_selections, 0); /* START STOP UNIT also ejects */
}

/* =============================================================================
 * Firmware
 * ===========================================================================*/

static const uint8_t g_firmware[PS3DRIVE_MAX_WRITE_LEN + 1];

static void test_firmware_update(void **state)
{
    assert_int_equal(ps3drive_update_firmware(*state, g_firmware, sizeof(g_firmware), 0, 1),
                     PS3DRIVE_OK);
    assert_int_equal(g_drive.firmware_writes, 2);
}

/* The offset in the command would start again at 0 */
static void test_too_large_firmware_is_refused(void **state)
{
    assert_int_equal(ps3drive_update_firmware(*state, g_firmware, ((size_t)1 << 24) + 1, 0, 1),
                     PS3DRIVE_ERR_INVALID_ARG);
    assert_int_equal(g_drive.firmware_writes, 0);
}

static void test_silent_drive_after_the_update_is_an_error(void **state)
{
    g_drive.inquiry_fails_after_flash = 1;
    assert_int_equal(ps3drive_update_firmware(*state, g_firmware, sizeof(g_firmware), 0, 1),
                     PS3DRIVE_ERR_FW_UPDATE);
    assert_string_not_equal(ps3drive_get_error(*state), "");
}

static void test_update_that_does_not_end_times_out(void **state)
{
    g_drive.unit_sense = SENSE_BECOMING_READY;
    fail_commands(OP_TEST_UNIT_READY, 1, SENSE_NO_DISC); /* Ready to start */
    assert_int_equal(ps3drive_update_firmware(*state, g_firmware, sizeof(g_firmware), 0, 1),
                     PS3DRIVE_ERR_TIMEOUT);
}

/* =============================================================================
 * Disc
 * ===========================================================================*/

static void test_only_complete_sectors_count(void **state)
{
    static uint8_t data[40 * PS3DRIVE_SECTOR_SIZE];

    g_drive.readable = 40 * PS3DRIVE_SECTOR_SIZE;
    assert_int_equal(ps3drive_read_sectors(*state, 0, 40, data), 40);
    g_drive.readable--;
    assert_int_equal(ps3drive_read_sectors(*state, 0, 40, data), 39);
    assert_string_not_equal(ps3drive_get_error(*state), "");
    g_drive.readable = 32 * PS3DRIVE_SECTOR_SIZE;
    assert_int_equal(ps3drive_read_sectors(*state, 0, 40, data), 32);
    assert_int_equal(ps3drive_read_sectors(*state, 32, 8, data), 0);
}

static void test_eject_drops_the_key(void **state)
{
    ps3drive_t *handle = *state;
    static const uint8_t zeros[16];
    uint8_t sector[PS3DRIVE_SECTOR_SIZE] = { 0 };

    /* As after a key exchange */
    memset(handle->aes_key, 0x5a, sizeof(handle->aes_key));
    handle->sac_exchanged = true;
    assert_int_equal(ps3drive_decrypt(handle, sector, 1), PS3DRIVE_OK);

    assert_int_equal(ps3drive_eject(handle), PS3DRIVE_OK);
    assert_int_equal(ps3drive_decrypt(handle, sector, 1), PS3DRIVE_ERR_NOT_AUTHENTICATED);
    assert_memory_equal(handle->aes_key, zeros, sizeof(zeros));
}

static void test_cut_off_capacity_is_an_error(void **state)
{
    uint32_t sectors = 0;

    g_drive.reply_missing = 4;
    assert_int_equal(ps3drive_get_total_sectors(*state, &sectors), PS3DRIVE_ERR_SCSI_FAILED);
    g_drive.reply_missing = 0;
    assert_int_equal(ps3drive_get_total_sectors(*state, &sectors), PS3DRIVE_OK);
    assert_int_equal(sectors, 1000);
}

/* =============================================================================
 * Layer selection
 * ===========================================================================*/

static void test_new_disc_report_does_not_hide_the_layers(void **state)
{
    static const uint16_t types[] = { 0x01, 0x10 };

    set_layers(2, types, 2);
    fail_commands(OP_READ_DISC_STRUCTURE, 1, SENSE_NEW_DISC);
    assert_int_equal(ps3drive_select_sacd_layer(*state), PS3DRIVE_OK);
    assert_int_equal(g_drive.layer, 1);
}

static void test_unknown_layers_differ_from_a_single_layer(void **state)
{
    static const uint16_t types[] = { 0x01, 0x10 };
    bool hybrid = false;

    set_layers(2, types, 2);
    fail_commands(OP_READ_DISC_STRUCTURE, 2, 0);
    assert_int_equal(ps3drive_select_sacd_layer(*state), PS3DRIVE_ERR_SCSI_FAILED);
    assert_int_equal(ps3drive_is_hybrid_disc(*state, &hybrid), PS3DRIVE_ERR_SCSI_FAILED);
    assert_int_equal(ps3drive_is_hybrid_disc(*state, &hybrid), PS3DRIVE_OK);
    assert_true(hybrid);
}

static void test_disc_without_a_layer_list(void **state)
{
    bool hybrid = true;

    fail_commands(OP_READ_DISC_STRUCTURE, 1, SENSE_UNKNOWN_FIELD);
    assert_int_equal(ps3drive_select_sacd_layer(*state), PS3DRIVE_ERR_NOT_HYBRID);
    assert_int_equal(ps3drive_is_hybrid_disc(*state, &hybrid), PS3DRIVE_OK);
    assert_false(hybrid);
}

static void test_capacity_follows_layer_selection(void **state)
{
    static const uint16_t types[] = { 0x01, 0x10 };
    uint32_t sectors = 0;
    bool hybrid = false;

    set_layers(2, types, 2);
    assert_int_equal(ps3drive_get_total_sectors(*state, &sectors), PS3DRIVE_OK);
    assert_int_equal(sectors, 1000);

    assert_int_equal(ps3drive_select_sacd_layer(*state), PS3DRIVE_OK);
    assert_int_equal(g_drive.layer, 1);
    assert_int_equal(ps3drive_get_total_sectors(*state, &sectors), PS3DRIVE_OK);
    assert_int_equal(sectors, 2000);

    assert_int_equal(ps3drive_is_hybrid_disc(*state, &hybrid), PS3DRIVE_OK);
    assert_true(hybrid);
}

/* The announced count needs more bytes than the response buffer holds */
static void test_layer_list_longer_than_response(void **state)
{
    static const uint16_t types[] = { 1, 1, 1, 1, 1 };
    bool hybrid = true;

    set_layers(120, types, 5);
    assert_int_equal(ps3drive_select_sacd_layer(*state), PS3DRIVE_ERR_NOT_HYBRID);
    assert_int_equal(ps3drive_is_hybrid_disc(*state, &hybrid), PS3DRIVE_OK);
    assert_false(hybrid);
    assert_int_equal(g_drive.layer_selections, 0);
}

/* =============================================================================
 * Key exchange
 * ===========================================================================*/

static void assert_exchange_fails(ps3drive_t *handle, int at_key_block)
{
    uint8_t key[16], iv[16], untouched[16];

    memset(untouched, 0xa5, sizeof(untouched));
    memcpy(key, untouched, sizeof(key));
    memcpy(iv, untouched, sizeof(iv));

    assert_int_not_equal(ps3drive_sac_exchange_internal(handle, key, iv),
                         PS3DRIVE_OK);
    assert_int_equal(g_drive.last_key_block, at_key_block);
    assert_string_not_equal(ps3drive_get_error(handle), "");
    assert_memory_equal(key, untouched, sizeof(key));
    assert_memory_equal(iv, untouched, sizeof(iv));
}

static void test_exchange_rejects_certificate_type(void **state)
{
    assert_exchange_fails(*state, 2);
}

static void test_exchange_rejects_certificate_signature(void **state)
{
    g_drive.certificate[4 + 25] = 0x95;
    g_drive.certificate[4 + 26 + 127] = 1; /* 1 stays 1 for any RSA key */
    assert_exchange_fails(*state, 2);
}

static void test_exchange_rejects_key_confirmation(void **state)
{
    uint8_t *modulus = g_drive.certificate + 4 + 26;
    uint8_t opened[128];
    uint32_t candidate = 1;

    /* Search for a value that opens to the expected marker */
    do {
        sg_put_unaligned_be32(++candidate, modulus + 124);
        assert_int_equal(ps3drive_rsa1024_public_op(PS3DRIVE_CA_ROOT_N, modulus,
                                                    opened), 0);
    } while (opened[0] != 0x6a);

    g_drive.certificate[4 + 25] = 0x95;
    memset(modulus + 128, 0xff, 39); /* rest of the public key, must be odd */
    g_drive.key2[4 + 127] = 1;
    assert_exchange_fails(*state, 3);
}

static void test_missing_bytes_of_a_key_are_reported(void **state)
{
    uint8_t key[180];
    int missing = -1;

    (void)state;
    assert_int_equal(sg_ll_ps3_sac_report_key(3, 3, key, sizeof(key), &missing, 16, 0, 0, 0, 0, 0),
                     0);
    assert_int_equal(missing, 0);
    g_drive.reply_missing = 100;
    assert_int_equal(sg_ll_ps3_sac_report_key(3, 3, key, sizeof(key), &missing, 16, 0, 0, 0, 0, 0),
                     0);
    assert_int_equal(missing, 100);
}

static void test_failed_question_is_not_a_missing_feature(void **state)
{
    fail_commands(OP_GET_CONFIGURATION, 1, 0);
    assert_int_equal(ps3drive_check_sacd_feature_internal(*state), PS3DRIVE_ERR_SCSI_FAILED);
    fail_commands(OP_GET_CONFIGURATION, 1, SENSE_UNKNOWN_FIELD);
    assert_int_equal(ps3drive_check_sacd_feature_internal(*state), PS3DRIVE_ERR_NO_SACD_FEATURE);
}

static void test_failed_pairing_ends_the_authentication(void **state)
{
    ps3drive_t *handle = *state;
    ps3drive_pairing_ctx_t *pairing = NULL;
    bool authenticated = true;

    handle->authenticated = true;
    assert_int_equal(ps3drive_pairing_create_default(&pairing), PS3DRIVE_OK);
    assert_int_not_equal(ps3drive_pair(handle, pairing), PS3DRIVE_OK);
    ps3drive_pairing_free(pairing);
    assert_int_equal(ps3drive_is_authenticated(handle, &authenticated), PS3DRIVE_OK);
    assert_false(authenticated);
}

/* =============================================================================
 * Log
 * ===========================================================================*/

static char g_log[4096];

static void capture_log(void *context, int level, const char *fmt, va_list args)
{
    size_t used = strlen(g_log);

    (void)context;
    if (level <= SA_LOG_INFO)
        vsnprintf(g_log + used, sizeof(g_log) - used, fmt, args);
}

static int setup_log(void **state)
{
    g_log[0] = '\0';
    sa_log_set_callback(capture_log);
    return setup(state);
}

static int teardown_log(void **state)
{
    sa_log_set_callback(sa_log_default_callback);
    return teardown(state);
}

static void test_verbosity_decides_what_is_logged(void **state)
{
    static const uint16_t types[] = { 0x01, 0x10 };
    static const uint8_t data[17] = { [15] = 0xaa, [16] = 0xbb };

    set_layers(2, types, 2);
    assert_int_equal(ps3drive_select_sacd_layer(*state), PS3DRIVE_OK);
    ps3drive_set_verbose(*state, 2);
    ps3drive_debug_hex(*state, "data", data, sizeof(data));
    assert_string_equal(g_log, "");

    ps3drive_set_verbose(*state, 3);
    ps3drive_debug_hex(*state, "data", data, sizeof(data));
    assert_non_null(strstr(g_log, "aa \nbb \n"));
}

/* The command layer has its own log function */
static void test_commands_are_logged(void **state)
{
    uint8_t response[16];

    (void)state;
    assert_int_equal(sg_ll_ps3_read_disc_structure(3, 0, 0, 0, 0x90, 0, 0, response, sizeof(response),
                                                   0, 0), 0);
    assert_string_equal(g_log, "");

    assert_int_equal(sg_ll_ps3_read_disc_structure(3, 0, 0, 0, 0x90, 0, 0, response, sizeof(response),
                                                   0, 1), 0);
    assert_non_null(strstr(g_log, "ad 00 "));
}

int main(void)
{
    const struct CMUnitTest tests[] = {
        cmocka_unit_test_setup_teardown(test_open_identifies_the_drive, setup, teardown),
        cmocka_unit_test_setup_teardown(test_open_refuses_another_drive, setup, teardown),
        cmocka_unit_test_setup_teardown(test_failed_identification_is_an_error, setup, teardown),
        cmocka_unit_test_setup_teardown(test_firmware_is_not_sent_to_another_drive, setup, teardown),
        cmocka_unit_test_setup_teardown(test_firmware_update, setup, teardown),
        cmocka_unit_test_setup_teardown(test_too_large_firmware_is_refused, setup, teardown),
        cmocka_unit_test_setup_teardown(test_silent_drive_after_the_update_is_an_error, setup, teardown),
        cmocka_unit_test_setup_teardown(test_update_that_does_not_end_times_out, setup, teardown),
        cmocka_unit_test_setup_teardown(test_only_complete_sectors_count, setup, teardown),
        cmocka_unit_test_setup_teardown(test_eject_drops_the_key, setup, teardown),
        cmocka_unit_test_setup_teardown(test_cut_off_capacity_is_an_error, setup, teardown),
        cmocka_unit_test_setup_teardown(test_new_disc_report_does_not_hide_the_layers, setup, teardown),
        cmocka_unit_test_setup_teardown(test_unknown_layers_differ_from_a_single_layer, setup, teardown),
        cmocka_unit_test_setup_teardown(test_disc_without_a_layer_list, setup, teardown),
        cmocka_unit_test_setup_teardown(test_missing_bytes_of_a_key_are_reported, setup, teardown),
        cmocka_unit_test_setup_teardown(test_failed_question_is_not_a_missing_feature, setup, teardown),
        cmocka_unit_test_setup_teardown(test_failed_pairing_ends_the_authentication, setup, teardown),
        cmocka_unit_test_setup_teardown(test_capacity_follows_layer_selection, setup, teardown),
        cmocka_unit_test_setup_teardown(test_layer_list_longer_than_response, setup, teardown),
        cmocka_unit_test_setup_teardown(test_exchange_rejects_certificate_type, setup, teardown),
        cmocka_unit_test_setup_teardown(test_exchange_rejects_certificate_signature, setup, teardown),
        cmocka_unit_test_setup_teardown(test_exchange_rejects_key_confirmation, setup, teardown),
        cmocka_unit_test_setup_teardown(test_verbosity_decides_what_is_logged, setup_log, teardown_log),
        cmocka_unit_test_setup_teardown(test_commands_are_logged, setup_log, teardown_log),
    };

    return cmocka_run_group_tests(tests, NULL, NULL);
}
