/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief SACD Overlay Virtual Filesystem - Header
 * This module provides a directory overlay layer that shadows a source
 * directory and automatically presents SACD ISO files as expandable folders
 * containing virtual DSF files.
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

#ifndef LIBSACDVFS_SACD_OVERLAY_H
#define LIBSACDVFS_SACD_OVERLAY_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <libsacdvfs/sacdvfs_export.h>

#ifdef __cplusplus
extern "C" {
#endif

/* =============================================================================
 * Constants
 * ===========================================================================*/

#define SACD_OVERLAY_MAX_FILENAME   256
#define SACD_OVERLAY_MAX_PATH       1024    /**< For buffers; longer paths work, too */

/* =============================================================================
 * Error Codes
 * ===========================================================================*/

typedef enum {
    SACD_OVERLAY_OK = 0,
    SACD_OVERLAY_ERROR_INVALID_PARAMETER = -1,
    SACD_OVERLAY_ERROR_NOT_FOUND = -2,      /**< ENOENT */
    SACD_OVERLAY_ERROR_IO = -3,             /**< EIO */
    SACD_OVERLAY_ERROR_MEMORY = -4,         /**< ENOMEM */
    SACD_OVERLAY_ERROR_ACCESS = -5,         /**< EACCES */
    SACD_OVERLAY_ERROR_NOT_DIR = -6,        /**< ENOTDIR */
    SACD_OVERLAY_ERROR_IS_DIR = -7          /**< EISDIR */
} sacd_overlay_error_t;

/* =============================================================================
 * Types and Structures
 * ===========================================================================*/

/** Entry type enumeration */
typedef enum {
    SACD_OVERLAY_ENTRY_FILE = 0,        /**< Regular file */
    SACD_OVERLAY_ENTRY_DIRECTORY = 1,   /**< Directory */
    SACD_OVERLAY_ENTRY_ISO_FOLDER = 2   /**< SACD ISO presented as folder */
} sacd_overlay_entry_type_t;

/** File source type */
typedef enum {
    SACD_OVERLAY_SOURCE_PASSTHROUGH = 0, /**< Direct passthrough to source */
    SACD_OVERLAY_SOURCE_VIRTUAL = 1      /**< Virtual file from libsacdvfs */
} sacd_overlay_source_t;

/** Open mode flags */
typedef enum {
    SACD_OVERLAY_OPEN_READ = 0x01,      /**< Open for reading */
    SACD_OVERLAY_OPEN_WRITE = 0x02      /**< Open for writing (ID3 only) */
} sacd_overlay_open_flags_t;

/** Directory entry for stat/readdir */
typedef struct {
    char name[SACD_OVERLAY_MAX_FILENAME];
    sacd_overlay_entry_type_t type;
    sacd_overlay_source_t source;
    uint64_t size;              /**< File size in bytes (0 for directories) */
    int64_t mtime;              /**< Modification time (Unix timestamp) */
    int64_t atime;              /**< Access time */
    int64_t ctime;              /**< Creation/status change time */
    uint32_t mode;              /**< Unix permission mode (e.g., 0644, 0755) */
    int writable;               /**< True if ID3 writes are supported */
} sacd_overlay_entry_t;

/** Configuration options */
typedef struct {
    const char *source_dir;         /**< Root source directory to shadow */
    int thread_pool_size;           /**< DST decoder threads (0 = one per CPU) */
    bool stereo_visible;            /**< Show stereo area (default: true) */
    bool multichannel_visible;      /**< Show multichannel area (default: true) */
} sacd_overlay_config_t;

/** Opaque overlay context handle. Its functions can be called from several threads.
 *  Close all files before destroying it. */
typedef struct sacd_overlay_ctx sacd_overlay_ctx_t;

/** Opaque file handle. Its functions can be called from several threads, except
 *  sacd_overlay_close(). */
typedef struct sacd_overlay_file sacd_overlay_file_t;

/** Directory listing callback */
typedef int (*sacd_overlay_readdir_cb)(const sacd_overlay_entry_t *entry, void *userdata);

/* =============================================================================
 * Context Management
 * ===========================================================================*/

/**
 * Create overlay context with configuration.
 *
 * @param config Configuration options (source_dir is required)
 * @return New context or NULL on failure
 */
SACDVFS_API sacd_overlay_ctx_t *sacd_overlay_create(const sacd_overlay_config_t *config);

/**
 * Destroy overlay context and release all resources.
 *
 * @param ctx Context to destroy (may be NULL)
 */
void SACDVFS_API sacd_overlay_destroy(sacd_overlay_ctx_t *ctx);

/**
 * Get the source directory path.
 *
 * @param ctx Overlay context
 * @return Source directory without separators at the end, valid until the context is
 *         destroyed, or NULL without a context
 */
SACDVFS_API const char *sacd_overlay_get_source_dir(sacd_overlay_ctx_t *ctx);

/* =============================================================================
 * Path Resolution
 * ===========================================================================*/

/**
 * Resolve a virtual path and get entry information (stat).
 *
 * Path resolution rules:
 * 1. If path points to real file/directory in source: PASSTHROUGH
 * 2. If path is the folder name of an ISO, as sacd_overlay_readdir() gives it: ISO_FOLDER
 * 3. If path is inside an ISO_FOLDER: VIRTUAL
 * The parent directory does not have to be listed first.
 *
 * @param ctx   Overlay context
 * @param path  Virtual path (relative to mount point, starting with /)
 * @param entry Output entry information
 * @return SACD_OVERLAY_OK on success, error code on failure
 */
int SACDVFS_API sacd_overlay_stat(sacd_overlay_ctx_t *ctx, const char *path,
                      sacd_overlay_entry_t *entry);

/**
 * Translate virtual path to source filesystem path.
 * Only for paths outside ISO folders. The path does not have to exist.
 *
 * @param ctx         Overlay context
 * @param path        Virtual path
 * @param source_path Output buffer for source path
 * @param size        Buffer size
 * @return SACD_OVERLAY_OK on success, SACD_OVERLAY_ERROR_INVALID_PARAMETER for a path in an
 *         ISO folder or if the buffer is too small, error code on other failures
 */
int SACDVFS_API sacd_overlay_get_source_path(sacd_overlay_ctx_t *ctx, const char *path,
                                  char *source_path, size_t size);

/**
 * Check if a path points to a virtual (ISO-based) entry.
 *
 * @param ctx  Overlay context
 * @param path Virtual path
 * @return true if path is an ISO folder or below one, whether or not the entry exists
 */
bool SACDVFS_API sacd_overlay_is_virtual_path(sacd_overlay_ctx_t *ctx, const char *path);

/* =============================================================================
 * Directory Operations
 * ===========================================================================*/

/**
 * List directory contents.
 *
 * For passthrough directories: lists source directory entries with ISO replacement
 * For ISO folders: lists the album folder, which contains Stereo/ and Multi-channel/
 *
 * Special handling:
 * - ISO files are hidden; those of SACDs are replaced with virtual folders
 * - An ISO file that can't be read now has a folder too, which gives SACD_OVERLAY_ERROR_IO
 * - XML sidecar files (.iso.xml) are hidden
 * - Name collisions are resolved with (1), (2), etc., in the order of the file names
 *
 * @param ctx       Overlay context
 * @param path      Directory path
 * @param callback  Called for each entry (return non-zero to stop)
 * @param userdata  Passed to callback
 * @return Number of entries on success, or negative error code
 */
int SACDVFS_API sacd_overlay_readdir(sacd_overlay_ctx_t *ctx, const char *path,
                         sacd_overlay_readdir_cb callback, void *userdata);

/* =============================================================================
 * File Operations
 * ===========================================================================*/

/**
 * Open a file for reading (and optionally writing for virtual DSF files).
 *
 * For passthrough files: opens source file directly
 * For virtual files: opens libsacdvfs file handle
 *
 * @param ctx   Overlay context
 * @param path  File path
 * @param flags Open flags (SACD_OVERLAY_OPEN_*)
 * @param file  Output file handle
 * @return SACD_OVERLAY_OK on success, error code on failure
 */
int SACDVFS_API sacd_overlay_open(sacd_overlay_ctx_t *ctx, const char *path,
                      int flags, sacd_overlay_file_t **file);

/**
 * Close a file handle, also if an error is returned.
 * For virtual files: saves a changed ID3 tag.
 *
 * @param file File handle
 * @return SACD_OVERLAY_OK on success, or the error of saving
 */
int SACDVFS_API sacd_overlay_close(sacd_overlay_file_t *file);

/**
 * Read from file at specified offset.
 *
 * @param file       File handle
 * @param buffer     Output buffer
 * @param size       Bytes to read
 * @param offset     File offset
 * @param bytes_read Output: actual bytes read
 * @return SACD_OVERLAY_OK on success, error code on failure
 */
int SACDVFS_API sacd_overlay_read(sacd_overlay_file_t *file, void *buffer, size_t size,
                      uint64_t offset, size_t *bytes_read);

/**
 * Write to file at specified offset.
 *
 * For passthrough files: writes to source file
 * For virtual DSF files: changes the ID3 tag; the header and the audio stay as they are
 *
 * @param file          File handle
 * @param buffer        Input buffer
 * @param size          Bytes to write
 * @param offset        File offset
 * @param bytes_written Output: actual bytes written
 * @return SACD_OVERLAY_OK on success, error code on failure
 */
int SACDVFS_API sacd_overlay_write(sacd_overlay_file_t *file, const void *buffer,
                       size_t size, uint64_t offset, size_t *bytes_written);

/**
 * Change the size of a file.
 *
 * For virtual DSF files this changes the size of the ID3 tag; the audio always stays.
 *
 * @param file File handle, open for writing
 * @param size New size
 * @return SACD_OVERLAY_OK on success, error code on failure
 */
int SACDVFS_API sacd_overlay_truncate(sacd_overlay_file_t *file, uint64_t size);

/**
 * Flush pending writes.
 * For virtual files: saves ID3 overlay changes to XML sidecar.
 *
 * @param file File handle
 * @return SACD_OVERLAY_OK on success
 */
int SACDVFS_API sacd_overlay_flush(sacd_overlay_file_t *file);

/**
 * Get file attributes from open handle (fstat).
 *
 * @param file  File handle
 * @param entry Output entry information
 * @return SACD_OVERLAY_OK on success
 */
int SACDVFS_API sacd_overlay_fstat(sacd_overlay_file_t *file, sacd_overlay_entry_t *entry);

/**
 * Get file size from open handle.
 *
 * @param file File handle
 * @param size Output file size
 * @return SACD_OVERLAY_OK on success
 */
int SACDVFS_API sacd_overlay_file_size(sacd_overlay_file_t *file, uint64_t *size);

/* =============================================================================
 * ISO Management
 * ===========================================================================*/

/**
 * Get the number of ISOs that were found so far and are available.
 *
 * ISOs are found by listing their directory or by using a path in them. They are not
 * kept open; an ISO is only open while audio of it is being read.
 *
 * @param ctx Overlay context
 * @return Number of ISOs
 */
int SACDVFS_API sacd_overlay_get_mounted_iso_count(sacd_overlay_ctx_t *ctx);

/* =============================================================================
 * Utility Functions
 * ===========================================================================*/

/**
 * Get error string for an error code.
 *
 * @param error Error code
 * @return Human-readable error string
 */
SACDVFS_API const char *sacd_overlay_error_string(int error);

/**
 * Convert overlay error code to errno value.
 *
 * @param error Overlay error code
 * @return Corresponding errno value (e.g., ENOENT, EIO)
 */
int SACDVFS_API sacd_overlay_error_to_errno(int error);

/**
 * Initialize default configuration.
 *
 * @param config Configuration structure to initialize
 */
void SACDVFS_API sacd_overlay_config_init(sacd_overlay_config_t *config);

#ifdef __cplusplus
}
#endif

#endif /* LIBSACDVFS_SACD_OVERLAY_H */
