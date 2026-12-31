/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief Extract command implementation
 * Extracts a raw SACD ISO image from a PS3 BluRay drive or PS3 network
 * streaming server. Uses sacd which wraps sacd_input for transparent
 * authentication, key exchange, and sector decryption.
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

#include "cmd_extract.h"
#include "cli_common.h"
#include "cli_copy.h"

#include <stdio.h>
#include <stdint.h>
#include <string.h>

#include <libsacd/sacd.h>
#include <libsautil/time.h>

#define SACD_SECTOR_SIZE     2048

/* ==========================================================================
 * Extract options
 * ========================================================================== */

typedef struct {
    const char *device_path;
    const char *network_addr;
    const char *output_path;
    const char *log_path;       /* Append the log to this file, or NULL */
    bool show_progress;
    bool verbose;
} extract_opts_t;

/* ==========================================================================
 * Help
 * ========================================================================== */

static void print_extract_help(void)
{
    printf("Usage: dsdctl extract [options]\n\n");
    printf("Extract a raw SACD ISO image from a PS3 BluRay drive or network server.\n\n");

    printf("Input Source (one required):\n");
    printf("  -d, --device <path>     PS3 drive device path\n");
    printf("                          Linux: /dev/sr0, /dev/sg0\n");
    printf("                          Windows: D:, \\\\.\\D:, \\\\.\\CdRom0\n");
    printf("  -n, --network <addr>    PS3 network address (host:port)\n");
    printf("                          Example: 192.168.1.100:2002\n\n");

    printf("Output:\n");
    printf("  -o, --output <path>     Output ISO file path (required)\n\n");

    printf("Options:\n");
    printf("  --no-progress           Disable progress display\n");
    printf("  --log <file>            Append all messages to a file, for a bug report\n");
    printf("  -v, --verbose           Verbose output\n");
    printf("  -h, --help              Show this help message\n\n");

    printf("Examples:\n");
    printf("  dsdctl extract -d /dev/sr0 -o album.iso\n");
    printf("  dsdctl extract -d D: -o album.iso\n");
    printf("  dsdctl extract -n 192.168.1.100:2002 -o album.iso\n");
}

/* ==========================================================================
 * Extract implementation
 * ========================================================================== */

static int do_extract(const extract_opts_t *opts)
{
    const char *input_path = opts->device_path ? opts->device_path : opts->network_addr;
    uint32_t sectors = 0, total_sectors = 0;
    uint64_t start_ms;
    sacd_copy_t *copy;
    int ret;

    printf("Source:  %s (%s)\n", opts->device_path ? "PS3 Drive" : "PS3 Network", input_path);
    printf("Output:  %s\n", opts->output_path);

    cli_install_signal_handler();

    copy = cli_copy_start(input_path, opts->output_path);
    if (!copy) {
        return 1;
    }

    start_ms = (uint64_t)(sa_gettime_relative() / 1000);
    sacd_copy_get_progress(copy, &sectors, &total_sectors);
    ret = cli_copy_finish(copy, opts->output_path, opts->show_progress);
    if (ret == 0) {
        cli_print_statistics(start_ms, (uint64_t)(sa_gettime_relative() / 1000),
                             (uint64_t)total_sectors * SACD_SECTOR_SIZE);
    }
    return ret;
}

/* ==========================================================================
 * Command entry point
 * ========================================================================== */

int cmd_extract(int argc, char *argv[])
{
    extract_opts_t opts = {
        .device_path = NULL,
        .network_addr = NULL,
        .output_path = NULL,
        .show_progress = true,
        .verbose = false
    };

    for (int i = 1; i < argc; i++) {
        const char *arg = argv[i];

        if (cli_match_option(arg, "-h", "--help")) {
            print_extract_help();
            return 0;
        }

        if (cli_match_option(arg, "-d", "--device")) {
            opts.device_path = cli_get_option_value(argc, argv, &i);
            if (!opts.device_path) {
                cli_error("Missing value for --device");
                return 1;
            }
            continue;
        }

        if (cli_match_option(arg, "-n", "--network")) {
            opts.network_addr = cli_get_option_value(argc, argv, &i);
            if (!opts.network_addr) {
                cli_error("Missing value for --network");
                return 1;
            }
            continue;
        }

        if (cli_match_option(arg, "-o", "--output")) {
            opts.output_path = cli_get_option_value(argc, argv, &i);
            if (!opts.output_path) {
                cli_error("Missing value for --output");
                return 1;
            }
            continue;
        }

        if (strcmp(arg, "--log") == 0) {
            opts.log_path = cli_get_option_value(argc, argv, &i);
            if (!opts.log_path) {
                cli_error("Missing value for --log");
                return 1;
            }
            continue;
        }

        if (strcmp(arg, "--no-progress") == 0) {
            opts.show_progress = false;
            continue;
        }

        if (cli_match_option(arg, "-v", "--verbose")) {
            opts.verbose = true;
            cli_set_verbose(true);
            continue;
        }

        /* Unknown option */
        if (cli_is_option(arg)) {
            cli_error("Unknown option: %s", arg);
            return 1;
        }

        /* Positional argument: auto-detect device vs network */
        if (!opts.device_path && !opts.network_addr) {
            cli_input_type_t type = cli_detect_input_type(arg);
            if (type == CLI_INPUT_NETWORK) {
                opts.network_addr = arg;
            } else if (type == CLI_INPUT_PS3_DEVICE) {
                opts.device_path = arg;
            } else {
                cli_error("Cannot determine input type for: %s\n"
                          "  Use -d for device or -n for network.", arg);
                return 1;
            }
        } else if (!opts.output_path) {
            opts.output_path = arg;
        } else {
            cli_error("Unexpected argument: %s", arg);
            return 1;
        }
    }

    /* Validate */
    if (!opts.device_path && !opts.network_addr) {
        cli_error("Input source required (-d/--device or -n/--network)");
        fprintf(stderr, "Run 'dsdctl extract --help' for usage.\n");
        return 1;
    }

    if (opts.device_path && opts.network_addr) {
        cli_error("Specify only one input source: device or network, not both");
        return 1;
    }

    if (!opts.output_path) {
        cli_error("Output path required (-o/--output)");
        fprintf(stderr, "Run 'dsdctl extract --help' for usage.\n");
        return 1;
    }

    if (!cli_open_log(opts.log_path, argc, argv)) {
        return 1;
    }
    return cli_close_log(do_extract(&opts));
}
