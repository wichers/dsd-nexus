/*
 * Copyright (c) 2026 Alexander Wichers
 * All rights reserved.
 * Use of this source code is governed by a BSD-style
 * license that can be found in the BSD_LICENSE file.
 *
 * @file sg_cmds_ps3.c
 * @brief PS3 BluRay drive SCSI command implementations
 *
 * This file implements PS3-specific SCSI commands for BluRay drive
 * authentication, key exchange, and disc structure reading. These commands
 * are used for:
 * - BD drive authentication (SEND KEY / REPORT KEY with key_class 0xE0)
 * - SAC (Secure Authenticated Channel) key exchange
 * - E0/E1 proprietary commands for session establishment
 * - D7 command for drive state flags
 * - Disc structure reading
 * - Mode page operations for buffer write enable
 *
 * The commands follow the MMC specification with PS3-specific extensions.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef _MSC_VER
#include <unistd.h>
#endif
#include <libsautil/log.h>
#include "sg_lib.h"
#include "sg_cmds_basic.h"
#include "sg_cmds_ps3.h"
#include "sg_pt.h"
#include "sg_unaligned.h"

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

/* Needs to be after config.h */
#ifdef SG_LIB_LINUX
#include <errno.h>
#endif

/** Sense buffer length for SCSI commands */
#define SENSE_BUFF_LEN 64

/** Default pass-through timeout in seconds */
#define DEF_PT_TIMEOUT 120

/** D7 command timeout in seconds (shorter for proprietary commands) */
#define D7_TIMEOUT 20

/* SCSI command opcodes */
#define SEND_KEY_OUT_CMD        0xa3    /**< SEND KEY command opcode */
#define SEND_KEY_OUT_CMDLEN     12      /**< SEND KEY CDB length */
#define REPORT_KEY_IN_CMD       0xa4    /**< REPORT KEY command opcode */
#define REPORT_KEY_IN_CMDLEN    12      /**< REPORT KEY CDB length */
#define E1_KEY_OUT_CMD          0xe1    /**< PS3 E1 SEND KEY command opcode */
#define E1_KEY_OUT_CMDLEN       12      /**< E1 CDB length */
#define E0_KEY_OUT_CMD          0xe0    /**< PS3 E0 REPORT KEY command opcode */
#define E0_KEY_OUT_CMDLEN       12      /**< E0 CDB length */
#define D7_KEY_IN_CMD           0xd7    /**< PS3 D7 command opcode */
#define D7_KEY_IN_CMDLEN        12      /**< D7 CDB length */
#define READ_DISC_STRUCTURE_CMD     0xad    /**< READ DISC STRUCTURE opcode */
#define READ_DISC_STRUCTURE_CMDLEN  12      /**< READ DISC STRUCTURE CDB length */
#define MODE_SELECT10_CMD       0x55    /**< MODE SELECT (10) command opcode */
#define MODE_SELECT10_CMDLEN    10      /**< MODE SELECT (10) CDB length */
#define READ12_CMD              0xa8    /**< READ (12) command opcode */
#define READ12_CMDLEN           12      /**< READ (12) CDB length */
#define GET_EVENT_STATUS_NOTIFICATION_CMD       0x4a    /**< GET EVENT STATUS NOTIFICATION opcode */
#define GET_EVENT_STATUS_NOTIFICATION_CMDLEN    10      /**< GET EVENT STATUS NOTIFICATION CDB length */

/* The caller has already chosen what to print with noisy and verbose, so all of it has the level that
 * is on by default. */
#define ps3_log(...) sa_log(NULL, SA_LOG_INFO, __VA_ARGS__)

static void
ps3_log_hex(const void *data, int len)
{
    const unsigned char *bytes = (const unsigned char *)data;
    char line[16 * 3 + 1];
    int i;

    for (i = 0; i < len; i++) {
        snprintf(line + (i % 16) * 3, 4, "%02x ", bytes[i]);
        if (i % 16 == 15 || i == len - 1)
            ps3_log(" %02x     %s\n", i - i % 16, line);
    }
}

/**
 * @brief Send authentication key to PS3 BluRay drive
 *
 * The SEND KEY command provides data necessary for authentication and for
 * generating a Bus Key for protected data transfers between the Host and Drive.
 * This command, in conjunction with REPORT KEY command, is intended to perform
 * authentication for Drives that conform to a specified Content Protection
 * scheme and to generate a Bus Key as the result of authentication.
 *
 * CDB Format (12 bytes):
 *   [0]     Opcode (0xA3)
 *   [1]     Reserved
 *   [2-5]   Reserved
 *   [6]     VCPS Function
 *   [7]     Key Class
 *   [8-9]   Parameter List Length
 *   [10]    AGID (bits 7-6), Key Format (bits 5-0)
 *   [11]    Control
 *
 * @param sg_fd         SCSI generic file descriptor
 * @param paramp        Pointer to parameter data to send
 * @param param_list_len Length of parameter data in bytes
 * @param vcps_fun      VCPS function code
 * @param key_class     Key class (0xE0 for PS3 BD auth)
 * @param agid          Authentication Grant ID (2 bits)
 * @param key_fmt       Key format (6 bits)
 * @param ctrl          Control byte
 * @param noisy         If non-zero, print error messages
 * @param verbose       Verbosity level for debug output
 * @return 0 on success, SG_LIB_CAT_* error code or -1 on failure
 */
int
sg_ll_ps3_send_key(int sg_fd,
                   void * paramp, int param_list_len,
                   unsigned char vcps_fun, unsigned char key_class,
                   unsigned char agid, unsigned char key_fmt,
                   unsigned char ctrl, int noisy, int verbose)
{
    int res, ret, sense_cat;
    unsigned char rtpgCmdBlk[SEND_KEY_OUT_CMDLEN] =
        {SEND_KEY_OUT_CMD, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    unsigned char sense_b[SENSE_BUFF_LEN];
    struct sg_pt_base * ptvp;

    rtpgCmdBlk[6] = vcps_fun;
    rtpgCmdBlk[7] = key_class;
    rtpgCmdBlk[8] = (param_list_len >> 8) & 0xff;
    rtpgCmdBlk[9] = param_list_len & 0xff;
    rtpgCmdBlk[10] = ((agid & 0x3) << 6) | (key_fmt & 0x3f);
    rtpgCmdBlk[11] = ctrl;


    if (verbose) {
        int k;
        ps3_log("    send key cdb: ");
        for (k = 0; k < SEND_KEY_OUT_CMDLEN; ++k)
            ps3_log("%02x ", rtpgCmdBlk[k]);
        ps3_log("\n");
        if ((verbose > 1) && paramp && param_list_len) {
            ps3_log("    send key parameter data:\n");
            ps3_log_hex(paramp, param_list_len);
        }
    }

    ptvp = construct_scsi_pt_obj();
    if (NULL == ptvp) {
        ps3_log("send key: out of memory\n");
        return -1;
    }
    set_scsi_pt_cdb(ptvp, rtpgCmdBlk, sizeof(rtpgCmdBlk));
    set_scsi_pt_sense(ptvp, sense_b, sizeof(sense_b));
    set_scsi_pt_data_out(ptvp, (unsigned char *)paramp, param_list_len);
    res = do_scsi_pt(ptvp, sg_fd, DEF_PT_TIMEOUT, verbose);
    /* Note: For DATA_OUT commands, mx_di_len should be 0 */
    ret = sg_cmds_process_resp(ptvp, "send key", res, 0,
                               sense_b, noisy, verbose, &sense_cat);
    if (-1 == ret) {
        /* Transport error */
        ;
    } else if (-2 == ret) {
        switch (sense_cat) {
        case SG_LIB_CAT_RECOVERED:
        case SG_LIB_CAT_NO_SENSE:
            ret = 0;
            break;
        default:
            ret = sense_cat;
            break;
        }
    } else {
        if ((verbose > 2) && (ret > 0)) {
            ps3_log("    send key: response%s\n",
                  (ret > 256 ? ", first 256 bytes" : ""));
            ps3_log_hex(paramp, (ret > 256 ? 256 : ret));
        }
        ret = 0;
    }
    destruct_scsi_pt_obj(ptvp);
    return ret;
}

/**
 * @brief Request authentication key from PS3 BluRay drive
 *
 * The REPORT KEY command requests the start of the authentication process and
 * provides data necessary for authentication and for generating a Bus Key for
 * protected transfers between the Host and Drive. This command, in conjunction
 * with the SEND KEY command, is intended to perform authentication for Drives
 * that conform to specified Content Protection schemes, and generates a Bus Key
 * as the result of that authentication.
 *
 * CDB Format (12 bytes):
 *   [0]     Opcode (0xA4)
 *   [1]     Reserved
 *   [2-5]   Start LBA (for block-based key formats)
 *   [6]     Block Count
 *   [7]     Key Class
 *   [8-9]   Allocation Length
 *   [10]    AGID (bits 7-6), Key Format (bits 5-0)
 *   [11]    Control
 *
 * @param sg_fd         SCSI generic file descriptor
 * @param start_llba    Starting logical block address
 * @param block_cnt     Block count
 * @param resp          Buffer to receive response data
 * @param resp_len      Size of response buffer in bytes
 * @param key_class     Key class (0xE0 for PS3 BD auth)
 * @param agid          Authentication Grant ID (2 bits)
 * @param key_fmt       Key format (6 bits)
 * @param ctrl          Control byte
 * @param noisy         If non-zero, print error messages
 * @param verbose       Verbosity level for debug output
 * @return 0 on success, SG_LIB_CAT_* error code or -1 on failure
 */
int
sg_ll_ps3_report_key(int sg_fd, unsigned int start_llba, unsigned char block_cnt,
                     void * resp, int resp_len, unsigned char key_class,
                     unsigned char agid, unsigned char key_fmt,
                     unsigned char ctrl, int noisy, int verbose)
{
    int res, ret, sense_cat;
    unsigned char stpgCmdBlk[REPORT_KEY_IN_CMDLEN] =
        {REPORT_KEY_IN_CMD, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    unsigned char sense_b[SENSE_BUFF_LEN];
    struct sg_pt_base * ptvp;

    stpgCmdBlk[2] = (start_llba >> 24) & 0xff;
    stpgCmdBlk[3] = (start_llba >> 16) & 0xff;
    stpgCmdBlk[4] = (start_llba >> 8) & 0xff;
    stpgCmdBlk[5] = start_llba & 0xff;
    stpgCmdBlk[6] = block_cnt;
    stpgCmdBlk[7] = key_class;
    stpgCmdBlk[8] = (resp_len >> 8) & 0xff;
    stpgCmdBlk[9] = resp_len & 0xff;
    stpgCmdBlk[10] = ((agid & 0x3) << 6) | (key_fmt & 0x3f);
    stpgCmdBlk[11] = ctrl;


    if (verbose) {
        int k;
        ps3_log("    report key cdb: ");
        for (k = 0; k < REPORT_KEY_IN_CMDLEN; ++k)
            ps3_log("%02x ", stpgCmdBlk[k]);
        ps3_log("\n");
    }

    ptvp = construct_scsi_pt_obj();
    if (NULL == ptvp) {
        ps3_log("report key: out of memory\n");
        return -1;
    }
    set_scsi_pt_cdb(ptvp, stpgCmdBlk, sizeof(stpgCmdBlk));
    set_scsi_pt_sense(ptvp, sense_b, sizeof(sense_b));
    set_scsi_pt_data_in(ptvp, (unsigned char *)resp, resp_len);
    res = do_scsi_pt(ptvp, sg_fd, DEF_PT_TIMEOUT, verbose);
    /* Note: For DATA_IN commands, mx_di_len must be non-zero to process response */
    ret = sg_cmds_process_resp(ptvp, "report key", res, resp_len,
                               sense_b, noisy, verbose, &sense_cat);
    if (-1 == ret) {
        /* Transport error */
        ;
    } else if (-2 == ret) {
        switch (sense_cat) {
        case SG_LIB_CAT_RECOVERED:
        case SG_LIB_CAT_NO_SENSE:
            ret = 0;
            break;
        default:
            ret = sense_cat;
            break;
        }
    } else {
        if ((verbose > 2) && (ret > 0) && resp) {
            ps3_log("    report key: response%s\n",
                  (ret > 256 ? ", first 256 bytes" : ""));
            ps3_log_hex(resp, (ret > 256 ? 256 : ret));
        }
        ret = 0;
    }
    destruct_scsi_pt_obj(ptvp);
    return ret;
}

/**
 * @brief Send SAC authentication key to PS3 BluRay drive
 *
 * Variant of SEND KEY used for SAC (Secure Authenticated Channel) protocol.
 * The parameter list length is placed in bytes [2-5] instead of [8-9].
 *
 * CDB Format (12 bytes):
 *   [0]     Opcode (0xA3)
 *   [1]     Reserved
 *   [2-5]   Parameter List Length (32-bit, big-endian)
 *   [6]     VCPS Function
 *   [7]     Key Class
 *   [8-9]   Reserved
 *   [10]    AGID (bits 7-6), Key Format (bits 5-0)
 *   [11]    Control
 *
 * @param sg_fd         SCSI generic file descriptor
 * @param paramp        Pointer to parameter data to send
 * @param param_list_len Length of parameter data in bytes
 * @param vcps_fun      VCPS function code
 * @param key_class     Key class
 * @param agid          Authentication Grant ID (2 bits)
 * @param key_fmt       Key format (6 bits)
 * @param ctrl          Control byte
 * @param noisy         If non-zero, print error messages
 * @param verbose       Verbosity level for debug output
 * @return 0 on success, SG_LIB_CAT_* error code or -1 on failure
 */
int
sg_ll_ps3_sac_send_key(int sg_fd,
                       void * paramp, int param_list_len,
                       unsigned char vcps_fun, unsigned char key_class,
                       unsigned char agid, unsigned char key_fmt,
                       unsigned char ctrl, int noisy, int verbose)
{
	int k, res, ret, sense_cat;
	unsigned char rtpgCmdBlk[SEND_KEY_OUT_CMDLEN] =
	{SEND_KEY_OUT_CMD, 0,
	0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
	unsigned char sense_b[SENSE_BUFF_LEN];
	struct sg_pt_base * ptvp;

	rtpgCmdBlk[2] = (param_list_len >> 24) & 0xff;
	rtpgCmdBlk[3] = (param_list_len >> 16) & 0xff;
	rtpgCmdBlk[4] = (param_list_len >> 8) & 0xff;
	rtpgCmdBlk[5] = param_list_len & 0xff; 
	rtpgCmdBlk[6] = vcps_fun;
	rtpgCmdBlk[7] = key_class;
	rtpgCmdBlk[10] = ((agid & 0x3) << 6) | (key_fmt & 0x3f);
	rtpgCmdBlk[11] = ctrl;
	if (verbose) {
		ps3_log("    send key: ");
		for (k = 0; k < SEND_KEY_OUT_CMDLEN; ++k)
			ps3_log("%02x ", rtpgCmdBlk[k]);
		ps3_log("\n");
	}

	ptvp = construct_scsi_pt_obj();
	if (NULL == ptvp) {
		ps3_log("send key: out of "
			"memory\n");
		return -1;
	}
	set_scsi_pt_cdb(ptvp, rtpgCmdBlk, sizeof(rtpgCmdBlk));
	set_scsi_pt_sense(ptvp, sense_b, sizeof(sense_b));
	set_scsi_pt_data_out(ptvp, (unsigned char *)paramp, param_list_len);
	res = do_scsi_pt(ptvp, sg_fd, DEF_PT_TIMEOUT, verbose);
	ret = sg_cmds_process_resp(ptvp, "send key", res,
		param_list_len, sense_b, noisy, verbose,
		&sense_cat);
	if (-1 == ret)
		;
	else if (-2 == ret) {
		switch (sense_cat) {
		case SG_LIB_CAT_RECOVERED:
		case SG_LIB_CAT_NO_SENSE:
			ret = 0;
			break;
		default:
			ret = sense_cat;
			break;
		}
	} else {
		if ((verbose > 2) && (ret > 0)) {
			ps3_log("    send key: "
				"response%s\n", (ret > 256 ? ", first 256 bytes" : ""));
			ps3_log_hex(paramp, (ret > 256 ? 256 : ret));
		}
		ret = 0;
	}
	destruct_scsi_pt_obj(ptvp);
	return ret;
} 

/**
 * @brief Request SAC authentication key from PS3 BluRay drive
 *
 * Variant of REPORT KEY used for SAC (Secure Authenticated Channel) protocol.
 * The allocation length is placed in bytes [2-5] instead of [8-9].
 *
 * CDB Format (12 bytes):
 *   [0]     Opcode (0xA4)
 *   [1]     Reserved
 *   [2-5]   Allocation Length (32-bit, big-endian)
 *   [6]     Block Count
 *   [7]     Key Class
 *   [8-9]   Reserved
 *   [10]    AGID (bits 7-6), Key Format (bits 5-0)
 *   [11]    Control
 *
 * @param sg_fd         SCSI generic file descriptor
 * @param block_cnt     Block count
 * @param resp          Buffer to receive response data
 * @param resp_len      Size of response buffer in bytes
 * @param residp        Receives the number of bytes that are missing in resp (may be NULL)
 * @param key_class     Key class
 * @param agid          Authentication Grant ID (2 bits)
 * @param key_fmt       Key format (6 bits)
 * @param ctrl          Control byte
 * @param noisy         If non-zero, print error messages
 * @param verbose       Verbosity level for debug output
 * @return 0 on success, SG_LIB_CAT_* error code or -1 on failure
 */
int
sg_ll_ps3_sac_report_key(int sg_fd, unsigned char block_cnt,
                         void * resp, int resp_len, int * residp,
                         unsigned char key_class,
                         unsigned char agid, unsigned char key_fmt,
                         unsigned char ctrl, int noisy, int verbose)
{
    int k, res, ret, sense_cat;
	unsigned char stpgCmdBlk[REPORT_KEY_IN_CMDLEN] =
	{REPORT_KEY_IN_CMD, 0,
	0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
	unsigned char sense_b[SENSE_BUFF_LEN];
	struct sg_pt_base * ptvp;

	stpgCmdBlk[2] = (resp_len >> 24) & 0xff;
	stpgCmdBlk[3] = (resp_len >> 16) & 0xff;
	stpgCmdBlk[4] = (resp_len >> 8) & 0xff;
	stpgCmdBlk[5] = resp_len & 0xff; 
	stpgCmdBlk[6] = block_cnt;
	stpgCmdBlk[7] = key_class;
	stpgCmdBlk[10] = ((agid & 0x3) << 6) | (key_fmt & 0x3f);
	stpgCmdBlk[11] = ctrl;
	if (verbose) {
		ps3_log("    report key: ");
		for (k = 0; k < REPORT_KEY_IN_CMDLEN; ++k)
			ps3_log("%02x ", stpgCmdBlk[k]);
		ps3_log("\n");
		if ((verbose > 1) && resp && resp_len) {
			ps3_log("    report key "
				"parameter list:\n");
			ps3_log_hex(resp, resp_len);
		}
	}

	ptvp = construct_scsi_pt_obj();
	if (NULL == ptvp) {
		ps3_log("report key: out of "
			"memory\n");
		return -1;
	}
	set_scsi_pt_cdb(ptvp, stpgCmdBlk, sizeof(stpgCmdBlk));
	set_scsi_pt_sense(ptvp, sense_b, sizeof(sense_b));
	set_scsi_pt_data_in(ptvp, (unsigned char *)resp, resp_len);
	res = do_scsi_pt(ptvp, sg_fd, DEF_PT_TIMEOUT, verbose);
	ret = sg_cmds_process_resp(ptvp, "report key", res, 0,
		sense_b, noisy, verbose, &sense_cat);
	if (-1 == ret)
		;
	else if (-2 == ret) {
		switch (sense_cat) {
		case SG_LIB_CAT_RECOVERED:
		case SG_LIB_CAT_NO_SENSE:
			ret = 0;
			break;
		default:
			ret = sense_cat;
			break;
		}
	} else
		ret = 0;
	if ((0 == ret) && residp)
		*residp = get_scsi_pt_resid(ptvp);
	destruct_scsi_pt_obj(ptvp);
	return ret;
} 

/**
 * @brief PS3 E0 command - Report key for session establishment
 *
 * Proprietary PS3 command (opcode 0xE0) used during session establishment.
 * The command receives encrypted challenge/response data from the drive.
 *
 * CDB Format (12 bytes):
 *   [0]     Opcode (0xE0)
 *   [1]     Reserved (0x00)
 *   [2]     Allocation Length (8-bit)
 *   [3]     Reserved (0x00)
 *   [4-11]  Command-specific data (from cdb parameter)
 *
 * @param sg_fd         SCSI generic file descriptor
 * @param resp          Buffer to receive response data
 * @param mx_resp_len   Size of response buffer in bytes
 * @param cdb           8 bytes of command-specific data for CDB[4-11]
 * @param noisy         If non-zero, print error messages
 * @param verbose       Verbosity level for debug output
 * @return 0 on success, SG_LIB_CAT_* error code or -1 on failure
 */
int
sg_ll_ps3_e0_report_key(int sg_fd, void * resp, int mx_resp_len,
                        const unsigned char cdb[8], int noisy, int verbose)
{
    int res, ret, sense_cat;
    unsigned char rtpgCmdBlk[E0_KEY_OUT_CMDLEN] =
        {E0_KEY_OUT_CMD, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    unsigned char sense_b[SENSE_BUFF_LEN];
    struct sg_pt_base * ptvp;

    rtpgCmdBlk[1] = 0x00;
    rtpgCmdBlk[2] = mx_resp_len & 0xff;
    rtpgCmdBlk[3] = 0x00;
    memcpy(rtpgCmdBlk + 4, cdb, 8);


    if (verbose) {
        int k;
        ps3_log("    e0 report key cdb: ");
        for (k = 0; k < E0_KEY_OUT_CMDLEN; ++k)
            ps3_log("%02x ", rtpgCmdBlk[k]);
        ps3_log("\n");
    }

    ptvp = construct_scsi_pt_obj();
    if (NULL == ptvp) {
        ps3_log("e0 report key: out of memory\n");
        return -1;
    }
    set_scsi_pt_cdb(ptvp, rtpgCmdBlk, sizeof(rtpgCmdBlk));
    set_scsi_pt_sense(ptvp, sense_b, sizeof(sense_b));
    set_scsi_pt_data_in(ptvp, (unsigned char *)resp, mx_resp_len);
    res = do_scsi_pt(ptvp, sg_fd, DEF_PT_TIMEOUT, verbose);
    ret = sg_cmds_process_resp(ptvp, "e0 report key", res,
                               mx_resp_len, sense_b, noisy, verbose,
                               &sense_cat);
    if (-1 == ret) {
        /* Transport error */
        ;
    } else if (-2 == ret) {
        switch (sense_cat) {
        case SG_LIB_CAT_RECOVERED:
        case SG_LIB_CAT_NO_SENSE:
            ret = 0;
            break;
        default:
            ret = sense_cat;
            break;
        }
    } else {
        if ((verbose > 2) && (ret > 0) && resp) {
            ps3_log("    e0 report key: response%s\n",
                  (ret > 256 ? ", first 256 bytes" : ""));
            ps3_log_hex(resp, (ret > 256 ? 256 : ret));
        }
        ret = 0;
    }
    destruct_scsi_pt_obj(ptvp);
    return ret;
}

/**
 * @brief PS3 E1 command - Send key for session establishment
 *
 * Proprietary PS3 command (opcode 0xE1) used during session establishment.
 * The command sends encrypted challenge/response data to the drive.
 *
 * Note: This command may return unrecognized sense data (SG_LIB_CAT_SENSE)
 * which is treated as success, matching the behavior of working implementations.
 *
 * CDB Format (12 bytes):
 *   [0]     Opcode (0xE1)
 *   [1]     Reserved (0x00)
 *   [2]     Parameter Length (8-bit)
 *   [3]     Reserved (0x00)
 *   [4-11]  Command-specific data (from cdb parameter)
 *
 * @param sg_fd         SCSI generic file descriptor
 * @param paramp        Pointer to parameter data to send
 * @param param_len     Length of parameter data in bytes
 * @param cdb           8 bytes of command-specific data for CDB[4-11]
 * @param noisy         If non-zero, print error messages
 * @param verbose       Verbosity level for debug output
 * @return 0 on success, SG_LIB_CAT_* error code or -1 on failure
 */
int
sg_ll_ps3_e1_send_key(int sg_fd, void * paramp, int param_len,
                      const unsigned char cdb[8], int noisy, int verbose)
{
    int res, ret, sense_cat;
    unsigned char stpgCmdBlk[E1_KEY_OUT_CMDLEN] =
        {E1_KEY_OUT_CMD, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    unsigned char sense_b[SENSE_BUFF_LEN];
    struct sg_pt_base * ptvp;

    stpgCmdBlk[1] = 0x00;
    stpgCmdBlk[2] = param_len & 0xff;
    stpgCmdBlk[3] = 0x00;
    memcpy(stpgCmdBlk + 4, cdb, 8);


    if (verbose) {
        int k;
        ps3_log("    e1 send key cdb: ");
        for (k = 0; k < E1_KEY_OUT_CMDLEN; ++k)
            ps3_log("%02x ", stpgCmdBlk[k]);
        ps3_log("\n");
        if ((verbose > 1) && paramp && param_len) {
            ps3_log("    e1 send key parameter data:\n");
            ps3_log_hex(paramp, param_len);
        }
    }

    ptvp = construct_scsi_pt_obj();
    if (NULL == ptvp) {
        ps3_log("e1 send key: out of memory\n");
        return -1;
    }
    set_scsi_pt_cdb(ptvp, stpgCmdBlk, sizeof(stpgCmdBlk));
    set_scsi_pt_sense(ptvp, sense_b, sizeof(sense_b));
    set_scsi_pt_data_out(ptvp, (unsigned char *)paramp, param_len);
    res = do_scsi_pt(ptvp, sg_fd, DEF_PT_TIMEOUT, verbose);
    /* Note: For DATA_OUT commands, mx_di_len should be 0 */
    ret = sg_cmds_process_resp(ptvp, "e1 send key", res, 0,
                               sense_b, noisy, verbose, &sense_cat);
    if (-1 == ret) {
        /* Transport error */
        ;
    } else if (-2 == ret) {
        switch (sense_cat) {
        case SG_LIB_CAT_RECOVERED:
        case SG_LIB_CAT_NO_SENSE:
        case SG_LIB_CAT_SENSE:
            /*
             * E1 command may return unrecognized sense data with empty
             * sense buffer. Working implementations don't check SCSI status
             * for this command, so we treat SG_LIB_CAT_SENSE as success.
             */
            ret = 0;
            break;
        default:
            ret = sense_cat;
            break;
        }
    } else {
        ret = 0;
    }
    destruct_scsi_pt_obj(ptvp);
    return ret;
}

/**
 * @brief PS3 D7 command - Set drive state flag
 *
 * Proprietary PS3 command (opcode 0xD7) used to set a drive state flag.
 * This is a DATA_IN command that reads back drive state after setting.
 *
 * CDB Format (12 bytes):
 *   [0]     Opcode (0xD7)
 *   [1]     Subcommand (0x1A for set)
 *   [2]     Mode page code high (0x0E)
 *   [3]     Mode page code low (0x0F)
 *   [4-5]   Reserved
 *   [6]     Reserved (0x06)
 *   [7]     Allocation length (0x72)
 *   [8-10]  Reserved
 *   [11]    Flag value to set
 *
 * @param sg_fd         SCSI generic file descriptor
 * @param flag          Flag value to set
 * @param noisy         If non-zero, print error messages
 * @param verbose       Verbosity level for debug output
 * @return 0 on success, SG_LIB_CAT_* error code or -1 on failure
 */
int
sg_ll_ps3_d7_set(int sg_fd, unsigned char flag, int noisy, int verbose)
{
    int res, ret, sense_cat;
    unsigned char paramp[0x72];
    unsigned char stpgCmdBlk[D7_KEY_IN_CMDLEN] =
        {D7_KEY_IN_CMD, 0x1a, 0x0e, 0x0f, 0, 0, 0x06, 0x72, 0, 0, 0, 0};
    unsigned char sense_b[SENSE_BUFF_LEN];
    struct sg_pt_base * ptvp;
    int param_len = sizeof(paramp);

    /* Initialize buffer to zero (fix: was uninitialized) */
    memset(paramp, 0, sizeof(paramp));

    stpgCmdBlk[11] = flag;


    if (verbose) {
        int k;
        ps3_log("    d7 set cdb: ");
        for (k = 0; k < D7_KEY_IN_CMDLEN; ++k)
            ps3_log("%02x ", stpgCmdBlk[k]);
        ps3_log("\n");
    }

    ptvp = construct_scsi_pt_obj();
    if (NULL == ptvp) {
        ps3_log("d7 set: out of memory\n");
        return -1;
    }
    set_scsi_pt_cdb(ptvp, stpgCmdBlk, sizeof(stpgCmdBlk));
    set_scsi_pt_sense(ptvp, sense_b, sizeof(sense_b));
    set_scsi_pt_data_in(ptvp, paramp, param_len);
    res = do_scsi_pt(ptvp, sg_fd, D7_TIMEOUT, verbose);
    /* Fix: Use param_len instead of 0 for DATA_IN command */
    ret = sg_cmds_process_resp(ptvp, "d7 set", res, param_len,
                               sense_b, noisy, verbose, &sense_cat);
    if (-1 == ret) {
        /* Transport error */
        ;
    } else if (-2 == ret) {
        switch (sense_cat) {
        case SG_LIB_CAT_RECOVERED:
        case SG_LIB_CAT_NO_SENSE:
            ret = 0;
            break;
        default:
            ret = sense_cat;
            break;
        }
    } else {
        ret = 0;
    }
    destruct_scsi_pt_obj(ptvp);
    return ret;
}

/**
 * @brief PS3 D7 command - Get drive state flag
 *
 * Proprietary PS3 command (opcode 0xD7) used to read a drive state flag.
 *
 * CDB Format (12 bytes):
 *   [0]     Opcode (0xD7)
 *   [1]     Subcommand (0x1A for get)
 *   [2]     Mode page code high (0x0F)
 *   [3]     Mode page code low (0x0F)
 *   [4-5]   Reserved
 *   [6]     Reserved (0x06)
 *   [7]     Allocation length (0x72)
 *   [8-11]  Reserved
 *
 * @param sg_fd         SCSI generic file descriptor
 * @param flag          Pointer to receive flag value (must not be NULL)
 * @param noisy         If non-zero, print error messages
 * @param verbose       Verbosity level for debug output
 * @return 0 on success, SG_LIB_CAT_* error code or -1 on failure
 */
int
sg_ll_ps3_d7_get(int sg_fd, unsigned char *flag, int noisy, int verbose)
{
    int res, ret, sense_cat;
    unsigned char paramp[0x72];
    unsigned char stpgCmdBlk[D7_KEY_IN_CMDLEN] =
        {D7_KEY_IN_CMD, 0x1a, 0x0f, 0x0f, 0, 0, 0x06, 0x72, 0, 0, 0, 0};
    unsigned char sense_b[SENSE_BUFF_LEN];
    struct sg_pt_base * ptvp;
    int param_len = sizeof(paramp);

    /* Validate output parameter */
    if (NULL == flag) {
        ps3_log("d7 get: flag pointer is NULL\n");
        return -1;
    }

    /* Initialize buffer to zero */
    memset(paramp, 0, sizeof(paramp));


    if (verbose) {
        int k;
        ps3_log("    d7 get cdb: ");
        for (k = 0; k < D7_KEY_IN_CMDLEN; ++k)
            ps3_log("%02x ", stpgCmdBlk[k]);
        ps3_log("\n");
    }

    ptvp = construct_scsi_pt_obj();
    if (NULL == ptvp) {
        ps3_log("d7 get: out of memory\n");
        return -1;
    }
    set_scsi_pt_cdb(ptvp, stpgCmdBlk, sizeof(stpgCmdBlk));
    set_scsi_pt_sense(ptvp, sense_b, sizeof(sense_b));
    set_scsi_pt_data_in(ptvp, paramp, param_len);
    /* Use shorter D7_TIMEOUT matching original implementation */
    res = do_scsi_pt(ptvp, sg_fd, D7_TIMEOUT, verbose);
    /* Fix: Use param_len instead of 0 for DATA_IN command */
    ret = sg_cmds_process_resp(ptvp, "d7 get", res, param_len,
                               sense_b, noisy, verbose, &sense_cat);
    if (-1 == ret) {
        /* Transport error */
        ;
    } else if (-2 == ret) {
        switch (sense_cat) {
        case SG_LIB_CAT_RECOVERED:
        case SG_LIB_CAT_NO_SENSE:
            ret = 0;
            *flag = paramp[11];
            break;
        default:
            ret = sense_cat;
            break;
        }
    } else {
        ret = 0;
        *flag = paramp[11];
    }

    destruct_scsi_pt_obj(ptvp);
    return ret;
}

/**
 * @brief Read disc structure from PS3 BluRay drive
 *
 * The READ DISC STRUCTURE command retrieves disc structure information
 * such as physical format info, copyright info, and disc key.
 *
 * CDB Format (12 bytes):
 *   [0]     Opcode (0xAD)
 *   [1]     Media Type (bits 3-0)
 *   [2-5]   Address (LBA)
 *   [6]     Layer Number
 *   [7]     Format
 *   [8-9]   Allocation Length
 *   [10]    AGID (bits 7-6)
 *   [11]    Control
 *
 * @param sg_fd         SCSI generic file descriptor
 * @param media_type    Media type (0 = DVD, 1 = BD)
 * @param address       LBA address (format-dependent)
 * @param layer_nr      Layer number (0 or 1)
 * @param fmt           Structure format code
 * @param agid          Authentication Grant ID (2 bits)
 * @param ctrl          Control byte
 * @param resp          Buffer to receive response data
 * @param mx_resp_len   Size of response buffer in bytes
 * @param noisy         If non-zero, print error messages
 * @param verbose       Verbosity level for debug output
 * @return 0 on success, SG_LIB_CAT_* error code or -1 on failure
 */
int
sg_ll_ps3_read_disc_structure(int sg_fd, int media_type, unsigned int address,
                              int layer_nr, int fmt, int agid,
                              unsigned char ctrl, void * resp,
                              int mx_resp_len, int noisy, int verbose)
{
    int res, ret, sense_cat;
    unsigned char gpCmdBlk[READ_DISC_STRUCTURE_CMDLEN] =
        {READ_DISC_STRUCTURE_CMD, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    unsigned char sense_b[SENSE_BUFF_LEN];
    struct sg_pt_base * ptvp;


    gpCmdBlk[1] = (media_type & 0xf);
    gpCmdBlk[2] = (unsigned char)((address >> 24) & 0xff);
    gpCmdBlk[3] = (unsigned char)((address >> 16) & 0xff);
    gpCmdBlk[4] = (unsigned char)((address >> 8) & 0xff);
    gpCmdBlk[5] = (unsigned char)(address & 0xff);
    gpCmdBlk[6] = (unsigned char)layer_nr;
    gpCmdBlk[7] = (unsigned char)fmt;
    gpCmdBlk[8] = (unsigned char)((mx_resp_len >> 8) & 0xff);
    gpCmdBlk[9] = (unsigned char)(mx_resp_len & 0xff);
    gpCmdBlk[10] = (agid & 0x3) << 6;
    gpCmdBlk[11] = ctrl;

    if (verbose) {
        int k;
        ps3_log("    read disc structure cdb: ");
        for (k = 0; k < READ_DISC_STRUCTURE_CMDLEN; ++k)
            ps3_log("%02x ", gpCmdBlk[k]);
        ps3_log("\n");
    }

    ptvp = construct_scsi_pt_obj();
    if (NULL == ptvp) {
        ps3_log("read disc structure: out of memory\n");
        return -1;
    }
    set_scsi_pt_cdb(ptvp, gpCmdBlk, sizeof(gpCmdBlk));
    set_scsi_pt_sense(ptvp, sense_b, sizeof(sense_b));
    set_scsi_pt_data_in(ptvp, (unsigned char *)resp, mx_resp_len);
    res = do_scsi_pt(ptvp, sg_fd, DEF_PT_TIMEOUT, verbose);
    ret = sg_cmds_process_resp(ptvp, "read disc structure", res, mx_resp_len,
                               sense_b, noisy, verbose, &sense_cat);
    if (-1 == ret) {
        /* Transport error */
        ;
    } else if (-2 == ret) {
        switch (sense_cat) {
        case SG_LIB_CAT_INVALID_OP:
        case SG_LIB_CAT_ILLEGAL_REQ:
        case SG_LIB_CAT_UNIT_ATTENTION:
        case SG_LIB_CAT_ABORTED_COMMAND:
            ret = sense_cat;
            break;
        case SG_LIB_CAT_RECOVERED:
        case SG_LIB_CAT_NO_SENSE:
            ret = 0;
            break;
        default:
            ret = -1;
            break;
        }
    } else {
        if ((verbose > 2) && (ret > 3) && resp) {
            unsigned char * ucp;
            int len;

            ucp = (unsigned char *)resp;
            len = (ucp[0] << 24) + (ucp[1] << 16) + (ucp[2] << 8) + ucp[3] + 4;
            if (len < 0)
                len = 0;
            len = (ret < len) ? ret : len;
            ps3_log("    read disc structure: response%s\n",
                  (len > 256 ? ", first 256 bytes" : ""));
            ps3_log_hex(resp, (len > 256 ? 256 : len));
        }
        ret = 0;
    }
    destruct_scsi_pt_obj(ptvp);
    return ret;
}

/* SCSI command opcodes for TEST UNIT READY */
#define TUR_CMD         0x00    /**< TEST UNIT READY command opcode */
#define TUR_CMDLEN      6       /**< TEST UNIT READY CDB length */

/**
 * @brief PS3-specific TEST UNIT READY with sense code extraction
 *
 * Invokes a SCSI TEST UNIT READY command and returns the full sense code
 * (sense_key << 16 | ASC << 8 | ASCQ) in the req_sense output parameter.
 * This matches the original bd_util.c implementation which returns sense
 * codes in a 24-bit format for firmware update status checking.
 *
 * CDB Format (6 bytes):
 *   [0]     Opcode (0x00)
 *   [1-5]   Reserved
 *
 * @param sg_fd         SCSI generic file descriptor
 * @param req_sense     Pointer to receive sense code (sense_key<<16|ASC<<8|ASCQ)
 *                      Must not be NULL
 * @param noisy         If non-zero, print error messages
 * @param verbose       Verbosity level for debug output
 * @return 0 on success, -1 on transport error, -2 on command failure with sense
 */
int
sg_ll_ps3_test_unit_ready(int sg_fd, unsigned int *req_sense,
                          int noisy, int verbose)
{
    int k, res, ret, sense_cat;
    unsigned char turCmdBlk[TUR_CMDLEN] = {TUR_CMD, 0, 0, 0, 0, 0};
    unsigned char sense_b[SENSE_BUFF_LEN];
    struct sg_pt_base * ptvp;

    if (NULL == req_sense) {
        ps3_log("test unit ready: req_sense pointer is NULL\n");
        return -1;
    }

    *req_sense = 0;


    if (verbose) {
        ps3_log("    test unit ready cdb: ");
        for (k = 0; k < TUR_CMDLEN; ++k)
            ps3_log("%02x ", turCmdBlk[k]);
        ps3_log("\n");
    }

    ptvp = construct_scsi_pt_obj();
    if (NULL == ptvp) {
        ps3_log("test unit ready: out of memory\n");
        return -1;
    }
    set_scsi_pt_cdb(ptvp, turCmdBlk, sizeof(turCmdBlk));
    set_scsi_pt_sense(ptvp, sense_b, sizeof(sense_b));
    res = do_scsi_pt(ptvp, sg_fd, D7_TIMEOUT, verbose);
    ret = sg_cmds_process_resp(ptvp, "test unit ready", res, 0,
                               sense_b, noisy, verbose, &sense_cat);
    if (-1 == ret) {
        /* Transport error */
        destruct_scsi_pt_obj(ptvp);
        return -1;
    } else if (-2 == ret) {
        /* Command completed with sense data - extract sense key/ASC/ASCQ */
        int slen = get_scsi_pt_sense_len(ptvp);
        if (slen >= 14) {
            /* Fixed format sense: sense_key in byte 2, ASC in byte 12, ASCQ in byte 13 */
            *req_sense = ((sense_b[2] & 0x0F) << 16) |
                         (sense_b[12] << 8) |
                         sense_b[13];
        } else if (slen >= 3) {
            /* Minimal sense data */
            *req_sense = (sense_b[2] & 0x0F) << 16;
        }
        destruct_scsi_pt_obj(ptvp);
        return -2;
    } else {
        /* Success - no sense data */
        destruct_scsi_pt_obj(ptvp);
        return 0;
    }
}

/**
 * @brief Set drive buffer mode via MODE SELECT (10)
 *
 * Writes a mode page (0x2D) to enable buffer write operations on the drive.
 * This must be called before using WRITE BUFFER commands.
 *
 * Mode Page 0x2D Format (6 bytes):
 *   [0]     Page code (0x2D)
 *   [1]     Page length (0x06)
 *   [2]     Buffer ID
 *   [3-5]   Reserved
 *
 * @param sg_fd         SCSI generic file descriptor
 * @param buffer_id     Buffer ID to enable for writing
 * @param noisy         If non-zero, print error messages
 * @param verbose       Verbosity level for debug output
 * @return 0 on success, SG_LIB_CAT_* error code or -1 on failure
 */
int
sg_ll_ps3_write_mode(int sg_fd, int buffer_id, int noisy, int verbose)
{
    unsigned char ref_md[16];
    int res;

    memset(ref_md, 0, sizeof(ref_md));

    /* Mode parameter header (8 bytes) + mode page (8 bytes) */
    ref_md[1]  = 0x0e;              /* Mode data length (14 bytes following) */
    ref_md[8]  = 0x2d;              /* Mode page code */
    ref_md[9]  = 0x06;              /* Mode page length */
    ref_md[10] = buffer_id & 0xff;  /* Buffer ID to enable */

    res = sg_ll_mode_select10(sg_fd, 1 /* PF */, 0 /* save */, ref_md,
                              sizeof(ref_md), noisy, verbose);

    return res;
}

/**
 * @brief PS3-specific MODE SELECT (10) command
 *
 * Extended MODE SELECT (10) command with additional PS3-specific parameters.
 * This variant includes reserved, NACA, and flag fields not present in
 * standard MODE SELECT.
 *
 * CDB Format (10 bytes):
 *   [0]     Opcode (0x55)
 *   [1]     PF (bit 4), Reserved (bits 3-1), SP (bit 0)
 *   [2-6]   Reserved
 *   [7-8]   Parameter List Length
 *   [9]     NACA (bit 2), Flag (bit 1)
 *
 * @param sg_fd         SCSI generic file descriptor
 * @param pf            Page Format bit (1 = page format, 0 = vendor-specific)
 * @param reserved      Reserved field value (3 bits)
 * @param sp            Save Pages bit
 * @param naca          Normal ACA bit
 * @param flag          PS3-specific flag bit
 * @param paramp        Pointer to mode page data
 * @param param_len     Length of mode page data in bytes
 * @param noisy         If non-zero, print error messages
 * @param verbose       Verbosity level for debug output
 * @return 0 on success, SG_LIB_CAT_* error code or -1 on failure
 */
int
sg_ll_ps3_mode_select10(int sg_fd, int pf, int reserved, int sp, int naca,
                        int flag, void * paramp, int param_len,
                        int noisy, int verbose)
{
    int res, ret, sense_cat;
    unsigned char modesCmdBlk[MODE_SELECT10_CMDLEN] =
        {MODE_SELECT10_CMD, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    unsigned char sense_b[SENSE_BUFF_LEN];
    struct sg_pt_base * ptvp;

    modesCmdBlk[1] = (unsigned char)(((pf << 4) & 0x10) |
                                     ((reserved << 1) & 0xE) |
                                     (sp & 0x1));
    sg_put_unaligned_be16((int16_t)param_len, modesCmdBlk + 7);
    modesCmdBlk[9] = (unsigned char)(((naca << 2) & 0x4) |
                                     ((flag << 1) & 0x2));

    if (param_len > 0xffff) {
        ps3_log("mode select (10): param_len too big\n");
        return -1;
    }

    if (verbose) {
        int k;
        ps3_log("    mode select (10) cdb: ");
        for (k = 0; k < MODE_SELECT10_CMDLEN; ++k)
            ps3_log("%02x ", modesCmdBlk[k]);
        ps3_log("\n");
    }
    if (verbose > 1) {
        ps3_log("    mode select (10) parameter list\n");
        ps3_log_hex(paramp, param_len);
    }

    ptvp = construct_scsi_pt_obj();
    if (NULL == ptvp) {
        ps3_log("mode select (10): out of memory\n");
        return -1;
    }
    set_scsi_pt_cdb(ptvp, modesCmdBlk, sizeof(modesCmdBlk));
    set_scsi_pt_sense(ptvp, sense_b, sizeof(sense_b));
    set_scsi_pt_data_out(ptvp, (unsigned char *)paramp, param_len);
    res = do_scsi_pt(ptvp, sg_fd, DEF_PT_TIMEOUT, verbose);
    /* Note: For DATA_OUT commands, mx_di_len should be 0 */
    ret = sg_cmds_process_resp(ptvp, "mode select (10)", res, 0, sense_b,
                               noisy, verbose, &sense_cat);
    if (-1 == ret) {
        /* Transport error */
        ;
    } else if (-2 == ret) {
        switch (sense_cat) {
        case SG_LIB_CAT_RECOVERED:
        case SG_LIB_CAT_NO_SENSE:
            ret = 0;
            break;
        default:
            ret = sense_cat;
            break;
        }
    } else {
        ret = 0;
    }

    destruct_scsi_pt_obj(ptvp);
    return ret;
}

/**
 * @brief Read sectors from drive using READ (12) command
 *
 * The READ (12) command reads one or more logical blocks from the medium.
 * This is the standard MMC READ (12) command used for reading sectors
 * from optical media including SACD discs.
 *
 * CDB Format (12 bytes):
 *   [0]     Opcode (0xA8)
 *   [1]     Reserved
 *   [2-5]   Logical Block Address (big-endian)
 *   [6-9]   Transfer Length in blocks (big-endian)
 *   [10]    Reserved
 *   [11]    Control
 *
 * @param sg_fd         SCSI generic file descriptor
 * @param lba           Starting logical block address
 * @param num_sectors   Number of sectors to read
 * @param buffer        Buffer to receive data (must be num_sectors * sector_size bytes)
 * @param sector_size   Size of each sector in bytes (typically 2048)
 * @param residp        Receives the number of bytes that were not read (may be NULL)
 * @param noisy         If non-zero, print error messages
 * @param verbose       Verbosity level for debug output
 * @return 0 on success, SG_LIB_CAT_* error code or -1 on failure
 */
int
sg_ll_ps3_read12(int sg_fd, uint32_t lba, uint32_t num_sectors,
                 void *buffer, int sector_size, int *residp,
                 int noisy, int verbose)
{
    int res, ret, sense_cat;
    int transfer_len;
    unsigned char readCmdBlk[READ12_CMDLEN] =
        {READ12_CMD, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    unsigned char sense_b[SENSE_BUFF_LEN];
    struct sg_pt_base *ptvp;

    if (NULL == buffer) {
        ps3_log("read12: buffer pointer is NULL\n");
        return -1;
    }

    if (num_sectors == 0) {
        return 0;
    }

    transfer_len = (int)(num_sectors * (uint32_t)sector_size);

    /* Build CDB: LBA in bytes 2-5, transfer length in bytes 6-9 */
    readCmdBlk[2] = (unsigned char)((lba >> 24) & 0xff);
    readCmdBlk[3] = (unsigned char)((lba >> 16) & 0xff);
    readCmdBlk[4] = (unsigned char)((lba >> 8) & 0xff);
    readCmdBlk[5] = (unsigned char)(lba & 0xff);

    readCmdBlk[6] = (unsigned char)((num_sectors >> 24) & 0xff);
    readCmdBlk[7] = (unsigned char)((num_sectors >> 16) & 0xff);
    readCmdBlk[8] = (unsigned char)((num_sectors >> 8) & 0xff);
    readCmdBlk[9] = (unsigned char)(num_sectors & 0xff);


    if (verbose) {
        int k;
        ps3_log("    read12 cdb: ");
        for (k = 0; k < READ12_CMDLEN; ++k)
            ps3_log("%02x ", readCmdBlk[k]);
        ps3_log("\n");
        ps3_log("    lba=0x%08x, num_sectors=%u, transfer_len=%d\n",
              lba, num_sectors, transfer_len);
    }

    ptvp = construct_scsi_pt_obj();
    if (NULL == ptvp) {
        ps3_log("read12: out of memory\n");
        return -1;
    }
    set_scsi_pt_cdb(ptvp, readCmdBlk, sizeof(readCmdBlk));
    set_scsi_pt_sense(ptvp, sense_b, sizeof(sense_b));
    set_scsi_pt_data_in(ptvp, (unsigned char *)buffer, transfer_len);
    res = do_scsi_pt(ptvp, sg_fd, DEF_PT_TIMEOUT, verbose);
    ret = sg_cmds_process_resp(ptvp, "read12", res, transfer_len,
                               sense_b, noisy, verbose, &sense_cat);
    if (-1 == ret) {
        /* Transport error */
        ;
    } else if (-2 == ret) {
        switch (sense_cat) {
        case SG_LIB_CAT_RECOVERED:
        case SG_LIB_CAT_NO_SENSE:
            ret = 0;
            break;
        default:
            ret = sense_cat;
            break;
        }
    } else {
        if ((verbose > 2) && (ret > 0) && buffer) {
            ps3_log("    read12: read %d bytes\n", ret);
        }
        ret = 0;
    }
    if ((0 == ret) && residp)
        *residp = get_scsi_pt_resid(ptvp);
    destruct_scsi_pt_obj(ptvp);
    return ret;
}

/**
 * @brief Get event status notification from drive
 *
 * The GET EVENT STATUS NOTIFICATION command retrieves asynchronous event
 * status from the drive. This is commonly used to detect media changes
 * (disc insertion/removal) and other drive events.
 *
 * CDB Format (10 bytes):
 *   [0]     Opcode (0x4A)
 *   [1]     Polled (bit 0): 1 = polled, 0 = asynchronous
 *   [2-3]   Reserved
 *   [4]     Notification Class Request (bit mask)
 *   [5-6]   Reserved
 *   [7-8]   Allocation Length (big-endian)
 *   [9]     Control
 *
 * Notification Class Request values:
 *   0x01 = Operational Change
 *   0x02 = Power Management
 *   0x04 = External Request
 *   0x10 = Media (disc insertion/removal)
 *   0x20 = Multi-Initiator
 *   0x40 = Device Busy
 *
 * @param sg_fd                      SCSI generic file descriptor
 * @param polled                     1 for polled operation, 0 for async
 * @param notification_class_request Bit mask of event classes to query
 * @param resp                       Buffer to receive response data
 * @param resp_len                   Size of response buffer in bytes
 * @param noisy                      If non-zero, print error messages
 * @param verbose                    Verbosity level for debug output
 * @return 0 on success, SG_LIB_CAT_* error code or -1 on failure
 */
int
sg_ll_ps3_get_event_status_notification(int sg_fd, int polled,
                                         int notification_class_request,
                                         void *resp, int resp_len,
                                         int noisy, int verbose)
{
    int res, ret, sense_cat;
    unsigned char gesnCmdBlk[GET_EVENT_STATUS_NOTIFICATION_CMDLEN] =
        {GET_EVENT_STATUS_NOTIFICATION_CMD, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    unsigned char sense_b[SENSE_BUFF_LEN];
    struct sg_pt_base *ptvp;

    if (NULL == resp) {
        ps3_log("get event status notification: resp pointer is NULL\n");
        return -1;
    }

    /* Build CDB */
    gesnCmdBlk[1] = polled ? 0x01 : 0x00;
    gesnCmdBlk[4] = (unsigned char)(notification_class_request & 0xff);
    gesnCmdBlk[7] = (unsigned char)((resp_len >> 8) & 0xff);
    gesnCmdBlk[8] = (unsigned char)(resp_len & 0xff);


    if (verbose) {
        int k;
        ps3_log("    get event status notification cdb: ");
        for (k = 0; k < GET_EVENT_STATUS_NOTIFICATION_CMDLEN; ++k)
            ps3_log("%02x ", gesnCmdBlk[k]);
        ps3_log("\n");
    }

    ptvp = construct_scsi_pt_obj();
    if (NULL == ptvp) {
        ps3_log("get event status notification: out of memory\n");
        return -1;
    }
    set_scsi_pt_cdb(ptvp, gesnCmdBlk, sizeof(gesnCmdBlk));
    set_scsi_pt_sense(ptvp, sense_b, sizeof(sense_b));
    set_scsi_pt_data_in(ptvp, (unsigned char *)resp, resp_len);
    res = do_scsi_pt(ptvp, sg_fd, DEF_PT_TIMEOUT, verbose);
    ret = sg_cmds_process_resp(ptvp, "get event status notification", res,
                               resp_len, sense_b, noisy, verbose, &sense_cat);
    if (-1 == ret) {
        /* Transport error */
        ;
    } else if (-2 == ret) {
        switch (sense_cat) {
        case SG_LIB_CAT_RECOVERED:
        case SG_LIB_CAT_NO_SENSE:
            ret = 0;
            break;
        default:
            ret = sense_cat;
            break;
        }
    } else {
        if ((verbose > 2) && (ret > 0) && resp) {
            ps3_log("    get event status notification: received %d bytes\n", ret);
            ps3_log_hex(resp, (ret > 64 ? 64 : ret));
        }
        ret = 0;
    }
    destruct_scsi_pt_obj(ptvp);
    return ret;
}
