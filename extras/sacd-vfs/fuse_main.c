/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief SACD FUSE Mount - Main Entry Point
 * Command-line interface for mounting SACD overlay filesystem using FUSE.
 * Works with both native libfuse3 (Linux/macOS) and WinFSP (Windows).
 * Usage: sacd-vfs [options] <source_dir> <mount_point>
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

#include "fuse_ops.h"

#include <libsacdvfs/sacd_overlay.h>
#include <libsautil/compat.h>
#include <libsautil/log.h>
#include <libsautil/sa_path.h>
#include <libsautil/sastring.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <winfsp/winfsp.h>
#else
#include <limits.h>
#include <signal.h>
#include <unistd.h>
#include <getopt.h>
#endif
#ifdef __GLIBC__
#include <malloc.h>
#endif

/* =============================================================================
 * Configuration
 * ===========================================================================*/

typedef struct {
    char *source_dir;
    char *mount_point;
    int threads;
    int foreground;
    int debug;
    int verbose;        /* verbosity counter: -v increments */
    int log_level;      /* explicit level from --log-level, or -1 if unset */
    int help;
    int stereo;         /* 1 = show stereo, 0 = hide (with fallback) */
    int multichannel;   /* 1 = show multichannel, 0 = hide (with fallback) */
} mount_options_t;

static mount_options_t g_options = {
    NULL,   /* source_dir */
    NULL,   /* mount_point */
    0,      /* threads - Auto */
    0,      /* foreground */
    0,      /* debug */
    0,      /* verbose */
    -1,     /* log_level - Unset */
    0,      /* help */
    1,      /* stereo - Show by default */
    1       /* multichannel - Show by default */
};

/* Global context for signal handler */
static sacd_overlay_ctx_t *g_ctx = NULL;
static struct fuse *g_fuse = NULL;
/* =============================================================================
 * Log Level Name Parser
 * ===========================================================================*/

static int _parse_log_level(const char *name)
{
    if (sa_strcasecmp(name, "quiet") == 0)   return SA_LOG_QUIET;
    if (sa_strcasecmp(name, "panic") == 0)   return SA_LOG_PANIC;
    if (sa_strcasecmp(name, "fatal") == 0)   return SA_LOG_FATAL;
    if (sa_strcasecmp(name, "error") == 0)   return SA_LOG_ERROR;
    if (sa_strcasecmp(name, "warning") == 0) return SA_LOG_WARNING;
    if (sa_strcasecmp(name, "info") == 0)    return SA_LOG_INFO;
    if (sa_strcasecmp(name, "verbose") == 0) return SA_LOG_VERBOSE;
    if (sa_strcasecmp(name, "debug") == 0)   return SA_LOG_DEBUG;
    if (sa_strcasecmp(name, "trace") == 0)   return SA_LOG_TRACE;
    return -1;
}

/* =============================================================================
 * Signal Handling
 * ===========================================================================*/

#ifdef _WIN32
static BOOL WINAPI console_ctrl_handler(DWORD ctrl_type)
{
    switch (ctrl_type) {
    case CTRL_C_EVENT:
    case CTRL_BREAK_EVENT:
    case CTRL_CLOSE_EVENT:
        fprintf(stderr, "\nShutting down...\n");
        if (g_fuse) {
            fuse_exit(g_fuse);
        }
        return TRUE;
    default:
        return FALSE;
    }
}

static void setup_signal_handlers(void)
{
    SetConsoleCtrlHandler(console_ctrl_handler, TRUE);
}

#else
static void signal_handler(int sig)
{
    (void)sig;
    if (g_fuse) {
        fuse_exit(g_fuse);
    }
}

static void setup_signal_handlers(void)
{
    struct sigaction sa;
    sa.sa_handler = signal_handler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;

    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGHUP, &sa, NULL);
}
#endif

/* =============================================================================
 * Usage and Help
 * ===========================================================================*/

static void print_usage(const char *prog)
{
    fprintf(stderr,
        "SACD Overlay Mount - Mount SACD ISOs as virtual directories\n"
        "\n"
        "Usage: %s [options] <source_dir> <mount_point>\n"
        "\n"
        "Options:\n"
#ifdef _WIN32
        "  /threads:N          Number of DST decoder threads (default: auto)\n"
        "  /no_stereo          Hide stereo area (unless it's the only area)\n"
        "  /no_multichannel    Hide multichannel area (unless it's the only area)\n"
        "  /v                  Increase verbosity (-v=verbose, -vv=debug, -vvv=trace)\n"
        "  /log_level:LEVEL    Set log level (quiet/error/warning/info/verbose/debug/trace)\n"
        "  /f                  Foreground mode (don't daemonize)\n"
        "  /d                  Debug mode (implies /f, enables FUSE debug output)\n"
        "  /h, /help           Show this help message\n"
#else
        "  -o threads=N        Number of DST decoder threads (default: auto)\n"
        "  -o no_stereo        Hide stereo area (unless it's the only area)\n"
        "  -o no_multichannel  Hide multichannel area (unless it's the only area)\n"
        "  -v                  Increase verbosity (-v=verbose, -vv=debug, -vvv=trace)\n"
        "  -o log_level=LEVEL  Set log level (quiet/error/warning/info/verbose/debug/trace)\n"
        "  -f                  Foreground mode (don't daemonize)\n"
        "  -d                  Debug mode (implies -f, enables FUSE debug output)\n"
        "  -h, --help          Show this help message\n"
#endif
        "\n"
        "Examples:\n"
#ifdef _WIN32
        "  %s D:\\SACD S:\n"
        "  %s /threads:4 /no_multichannel D:\\SACD S:\n"
#else
        "  %s /media/sacd /mnt/sacd-vfs\n"
        "  %s -f -o threads=4 -o no_multichannel /media/sacd /mnt/sacd-vfs\n"
#endif
        "\n"
        "When mounted, SACD ISO files appear as directories containing DSF files.\n"
        "The original directory structure is preserved (shadow copied).\n"
        "\n",
        prog, prog, prog);
}

/* =============================================================================
 * Option Parsing
 * ===========================================================================*/

#ifdef _WIN32
static int parse_options(int argc, char *argv[])
{
    int i;
    int nonopt = 0;

    for (i = 1; i < argc; i++) {
        if (argv[i][0] == '/' || argv[i][0] == '-') {
            char *opt = argv[i] + 1;

            if (strncmp(opt, "threads:", 8) == 0) {
                g_options.threads = atoi(opt + 8);
            } else if (strcmp(opt, "f") == 0) {
                g_options.foreground = 1;
            } else if (strcmp(opt, "v") == 0) {
                g_options.verbose++;
            } else if (strcmp(opt, "d") == 0) {
                g_options.debug = 1;
                g_options.foreground = 1;
            } else if (strncmp(opt, "log_level:", 10) == 0) {
                g_options.log_level = _parse_log_level(opt + 10);
                if (g_options.log_level < 0) {
                    fprintf(stderr, "Unknown log level: %s\n", opt + 10);
                    return -1;
                }
            } else if (strcmp(opt, "no_stereo") == 0) {
                g_options.stereo = 0;
            } else if (strcmp(opt, "no_multichannel") == 0) {
                g_options.multichannel = 0;
            } else if (strcmp(opt, "h") == 0 || strcmp(opt, "help") == 0 ||
                       strcmp(opt, "?") == 0) {
                g_options.help = 1;
                return 0;
            } else {
                fprintf(stderr, "Unknown option: %s\n", argv[i]);
                return -1;
            }
        } else {
            /* Non-option argument */
            if (nonopt == 0) {
                g_options.source_dir = argv[i];
            } else if (nonopt == 1) {
                g_options.mount_point = argv[i];
            }
            nonopt++;
        }
    }

    if (nonopt < 2 && !g_options.help) {
        fprintf(stderr, "Error: Missing source directory or mount point\n\n");
        return -1;
    }

    return 0;
}

#else
static int parse_options(int argc, char *argv[])
{
    static struct option long_options[] = {
        {"help", no_argument, 0, 'h'},
        {0, 0, 0, 0}
    };

    int opt;
    while ((opt = getopt_long(argc, argv, "fdvo:h", long_options, NULL)) != -1) {
        switch (opt) {
        case 'f':
            g_options.foreground = 1;
            break;
        case 'd':
            g_options.debug = 1;
            g_options.foreground = 1;
            break;
        case 'v':
            g_options.verbose++;
            break;
        case 'o':
            /* Parse -o options */
            if (strncmp(optarg, "threads=", 8) == 0) {
                g_options.threads = atoi(optarg + 8);
            } else if (strcmp(optarg, "no_stereo") == 0) {
                g_options.stereo = 0;
            } else if (strcmp(optarg, "no_multichannel") == 0) {
                g_options.multichannel = 0;
            } else if (strncmp(optarg, "log_level=", 10) == 0) {
                g_options.log_level = _parse_log_level(optarg + 10);
                if (g_options.log_level < 0) {
                    fprintf(stderr, "Unknown log level: %s\n", optarg + 10);
                    return -1;
                }
            } else {
                fprintf(stderr, "Warning: Ignoring unknown option: -o %s\n", optarg);
            }
            break;
        case 'h':
            g_options.help = 1;
            return 0;
        default:
            return -1;
        }
    }

    /* Need at least source_dir and mount_point */
    if (optind + 2 > argc) {
        if (!g_options.help) {
            fprintf(stderr, "Error: Missing source directory or mount point\n");
            return -1;
        }
        return 0;
    }

    g_options.source_dir = argv[optind];
    g_options.mount_point = argv[optind + 1];

    return 0;
}
#endif

/* =============================================================================
 * Main
 * ===========================================================================*/

int main(int argc, char *argv[])
{
#ifdef __GLIBC__
    /* Give the audio buffers of closed files back to the system. If the threshold is not
     * set, glibc raises it when the first one is freed and keeps the later ones. */
    mallopt(M_MMAP_THRESHOLD, 32 * 1024);
#endif

    int ret = 1;

#ifdef _WIN32
    /* The libraries expect UTF-8 */
    if (get_utf8_argv(&argc, &argv) != 0) {
        fprintf(stderr, "Error: Cannot convert the command line to UTF-8\n");
        return 1;
    }
#endif

    /* Parse our options first */
    if (parse_options(argc, argv) != 0) {
        print_usage(argv[0]);
        return 1;
    }

    if (g_options.help) {
        print_usage(argv[0]);
        return 0;
    }

#ifdef _WIN32
    /* The installer of WinFsp leaves its folder out of the search path */
    if (!NT_SUCCESS(FspLoad(NULL))) {
        fprintf(stderr, "Error: Cannot load WinFsp. Install it from https://winfsp.dev/\n");
        return 1;
    }
#endif

    /* Verify source directory exists */
    if (!sa_dir_exists(g_options.source_dir)) {
        fprintf(stderr, "Error: Cannot access source directory: %s\n",
                g_options.source_dir);
        return 1;
    }

#ifndef _WIN32
    /* Going to the background changes the current directory */
    static char source_dir[PATH_MAX];
    if (!realpath(g_options.source_dir, source_dir)) {
        fprintf(stderr, "Error: Cannot access source directory: %s\n",
                g_options.source_dir);
        return 1;
    }
    g_options.source_dir = source_dir;

    /* Verify mount point exists */
    if (access(g_options.mount_point, R_OK) != 0) {
        fprintf(stderr, "Error: Cannot access mount point: %s\n",
                g_options.mount_point);
        return 1;
    }
#endif

    /* Configure log level:
     *   -d           → SA_LOG_DEBUG (+ FUSE debug output)
     *   -v           → SA_LOG_VERBOSE
     *   -vv          → SA_LOG_DEBUG
     *   -vvv         → SA_LOG_TRACE
     *   -o log_level → explicit override */
    if (g_options.log_level >= 0) {
        sa_log_set_level(g_options.log_level);
    } else if (g_options.debug) {
        sa_log_set_level(SA_LOG_DEBUG);
    } else if (g_options.verbose >= 3) {
        sa_log_set_level(SA_LOG_TRACE);
    } else if (g_options.verbose >= 2) {
        sa_log_set_level(SA_LOG_DEBUG);
    } else if (g_options.verbose >= 1) {
        sa_log_set_level(SA_LOG_VERBOSE);
    }

    /* Enable timestamps and level prefixes when verbose */
    if (g_options.verbose || g_options.debug) {
        sa_log_set_flags(SA_LOG_PRINT_LEVEL | SA_LOG_PRINT_TIME);
    }

    /* Create overlay context */
    sacd_overlay_config_t config;
    sacd_overlay_config_init(&config);
    config.source_dir = g_options.source_dir;
    config.thread_pool_size = g_options.threads;
    config.stereo_visible = g_options.stereo ? true : false;
    config.multichannel_visible = g_options.multichannel ? true : false;

    g_ctx = sacd_overlay_create(&config);
    if (!g_ctx) {
        fprintf(stderr, "Error: Failed to create overlay context\n");
        return 1;
    }

    sacd_fuse_set_context(g_ctx);

    /* Setup signal handlers */
    setup_signal_handlers();

    /* Build FUSE arguments */
    char *fuse_argv[32];
    int fuse_argc = 0;

    fuse_argv[fuse_argc++] = argv[0];

#ifdef _WIN32
    /* WinFSP handles -f, -d, and mountpoint through fuse_new() args */
    if (g_options.foreground) {
        fuse_argv[fuse_argc++] = (char *)"-f";
    }

    if (g_options.debug) {
        fuse_argv[fuse_argc++] = (char *)"-d";
    }

    /* WinFSP options for write support */
    fuse_argv[fuse_argc++] = (char *)"-o";
    fuse_argv[fuse_argc++] = (char *)"uid=-1,gid=-1";  /* Match any user */

    /* WinFSP needs mount point in args */
    fuse_argv[fuse_argc++] = g_options.mount_point;
#else
    /* libfuse3: Only pass -o suboptions to fuse_new(). Foreground mode
     * is handled via fuse_daemonize() and mount point via fuse_mount(). */
    if (g_options.debug) {
        fuse_argv[fuse_argc++] = (char *)"-o";
        fuse_argv[fuse_argc++] = (char *)"debug";
    }
#endif

    /* Initialize FUSE operations */
    struct fuse_operations ops;
    sacd_fuse_init_ops(&ops);

    /* Parse FUSE arguments */
    struct fuse_args args = FUSE_ARGS_INIT(fuse_argc, fuse_argv);

    /* Create FUSE instance */
    g_fuse = fuse_new(&args, &ops, sizeof(ops), g_ctx);
    if (!g_fuse) {
        fprintf(stderr, "Error: Failed to create FUSE instance\n");
        goto cleanup;
    }

    /* Mount */
    if (fuse_mount(g_fuse, g_options.mount_point) != 0) {
        fprintf(stderr, "Error: Failed to mount filesystem at %s\n",
                g_options.mount_point);
        goto cleanup;
    }

    printf("SACD VFS mounted: %s -> %s\n",
           g_options.source_dir, g_options.mount_point);
    printf("Press Ctrl+C to unmount...\n\n");

#ifndef _WIN32
    if (!g_options.foreground) {
        /* Daemonize */
        if (fuse_daemonize(0) != 0) {
            fprintf(stderr, "Error: Failed to daemonize\n");
            goto cleanup;
        }
    }
#endif

    /* Run FUSE event loop.
     * Use single-threaded loop only for -d (debug output is unreadable in MT).
     * Foreground mode (-f) and daemon mode both use multi-threaded. */
    if (g_options.debug) {
        ret = fuse_loop(g_fuse);
    } else {
        struct fuse_loop_config loop_cfg;
        memset(&loop_cfg, 0, sizeof(loop_cfg));
        loop_cfg.clone_fd = 0;
        loop_cfg.max_idle_threads = 10;
        ret = fuse_loop_mt(g_fuse, &loop_cfg);
    }

    if (ret != 0) {
        fprintf(stderr, "Error in FUSE event loop: %d\n", ret);
    }

    printf("\nUnmounting...\n");

cleanup:
    if (g_fuse) {
        fuse_unmount(g_fuse);
        fuse_destroy(g_fuse);
        g_fuse = NULL;
    }

    fuse_opt_free_args(&args);

    if (g_ctx) {
        sacd_overlay_destroy(g_ctx);
        g_ctx = NULL;
    }

    printf("Done.\n");
    return ret;
}
