/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief Copies a disc to an image, alone or while it is converted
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

#ifndef DSDCTL_CLI_COPY_H
#define DSDCTL_CLI_COPY_H

#include <stdbool.h>

#include <libdsdpipe/dsdpipe.h>
#include <libsacd/sacd.h>

/**
 * Open a disc and start to copy it. Prints what goes wrong.
 * @return NULL on failure
 */
sacd_copy_t *cli_copy_start(const char *source, const char *iso_path);

/**
 * Wait for a copy and free it. Ctrl+C cancels it. Prints the result.
 * @return 0 if the image is complete
 */
int cli_copy_finish(sacd_copy_t *copy, const char *iso_path, bool show_progress);

/**
 * Run a pipeline that reads from a copy, with one progress line for both.
 * Returns when the pipeline has finished; the copy can still be running then.
 * @param[out] bytes_written  By the pipeline
 * @return Result of dsdpipe_run()
 */
int cli_copy_run_pipe(sacd_copy_t *copy, dsdpipe_t *pipe, bool show_progress,
                      uint64_t *bytes_written);

#endif /* DSDCTL_CLI_COPY_H */
