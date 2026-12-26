/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief SACD FUSE Operations - Implementation
 * FUSE callback implementations for the SACD overlay VFS.
 * Works with both native libfuse3 (Linux/macOS) and WinFSP (Windows).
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

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>

/* Global overlay context */
static sacd_overlay_ctx_t *g_overlay_ctx = NULL;

/* =============================================================================
 * Context Management
 * ===========================================================================*/

void sacd_fuse_set_context(sacd_overlay_ctx_t *ctx)
{
    g_overlay_ctx = ctx;
}

/* =============================================================================
 * FUSE Callbacks
 * ===========================================================================*/

static void fill_stat(const sacd_overlay_entry_t *entry, fuse_compat_stat_t *stbuf)
{
    memset(stbuf, 0, sizeof(*stbuf));
    if (entry->type == SACD_OVERLAY_ENTRY_FILE) {
        stbuf->st_mode = S_IFREG | entry->mode;
        stbuf->st_nlink = 1;
        stbuf->st_size = (fuse_compat_off_t)entry->size;
    } else {
        stbuf->st_mode = S_IFDIR | entry->mode;
        stbuf->st_nlink = 2;
    }

    stbuf->st_uid = fuse_compat_getuid();
    stbuf->st_gid = fuse_compat_getgid();

    FUSE_SET_STAT_ATIME(stbuf, (time_t)entry->atime);
    FUSE_SET_STAT_MTIME(stbuf, (time_t)entry->mtime);
    FUSE_SET_STAT_CTIME(stbuf, (time_t)entry->ctime);
}

/**
 * Get file attributes (stat).
 */
static int fuse_sacd_getattr(const char *path, fuse_compat_stat_t *stbuf,
                             struct fuse_file_info *fi)
{
    if (!g_overlay_ctx) {
        return -EIO;
    }

    /* An open file knows the size of a tag that is being changed */
    sacd_overlay_entry_t entry;
    int result = fi && fi->fh
        ? sacd_overlay_fstat((sacd_overlay_file_t *)(uintptr_t)fi->fh, &entry)
        : sacd_overlay_stat(g_overlay_ctx, path, &entry);
    if (result != SACD_OVERLAY_OK) {
        return -sacd_overlay_error_to_errno(result);
    }
    fill_stat(&entry, stbuf);
    return 0;
}

/**
 * Readdir callback adapter.
 */
typedef struct {
    void *buf;
    fuse_fill_dir_t filler;
    enum fuse_fill_dir_flags flags;
} fuse_readdir_ctx_t;

static int fuse_readdir_callback(const sacd_overlay_entry_t *entry, void *userdata)
{
    const fuse_readdir_ctx_t *ctx = (const fuse_readdir_ctx_t *)userdata;
    fuse_compat_stat_t st;

    fill_stat(entry, &st);
    return ctx->filler(ctx->buf, entry->name, (const struct stat *)&st, 0, ctx->flags);
}

/**
 * Read directory contents.
 */
static int fuse_sacd_readdir(const char *path, void *buf, fuse_fill_dir_t filler,
                             fuse_compat_off_t offset, struct fuse_file_info *fi,
                             enum fuse_readdir_flags flags)
{
    (void)offset;
    (void)fi;

    if (!g_overlay_ctx) {
        return -EIO;
    }

    /* Add . and .. */
    fuse_compat_stat_t st;
    memset(&st, 0, sizeof(st));
    st.st_mode = S_IFDIR | 0755;

    filler(buf, ".", (const struct stat *)&st, 0, 0);
    filler(buf, "..", (const struct stat *)&st, 0, 0);

    /* List directory contents */
    fuse_readdir_ctx_t ctx = {
        buf, filler, (flags & FUSE_READDIR_PLUS) ? FUSE_FILL_DIR_PLUS : (enum fuse_fill_dir_flags)0
    };
    int result = sacd_overlay_readdir(g_overlay_ctx, path,
                                       fuse_readdir_callback, &ctx);

    if (result < 0) {
        return -sacd_overlay_error_to_errno(result);
    }

    return 0;
}

/**
 * Open a file.
 */
static int fuse_sacd_open(const char *path, struct fuse_file_info *fi)
{
    if (!g_overlay_ctx) {
        return -EIO;
    }

    /* Determine open flags */
    int flags = SACD_OVERLAY_OPEN_READ;
    if ((fi->flags & O_ACCMODE) != O_RDONLY) {
        flags |= SACD_OVERLAY_OPEN_WRITE;
    }

    sacd_overlay_file_t *file = NULL;
    int result = sacd_overlay_open(g_overlay_ctx, path, flags, &file);
    if (result != SACD_OVERLAY_OK) {
        return -sacd_overlay_error_to_errno(result);
    }

#ifdef O_TRUNC
    /* The kernel leaves this to the file system */
    if (fi->flags & O_TRUNC) {
        result = sacd_overlay_truncate(file, 0);
        if (result != SACD_OVERLAY_OK) {
            sacd_overlay_close(file);
            return -sacd_overlay_error_to_errno(result);
        }
    }
#endif

    fi->fh = (uint64_t)(uintptr_t)file;
    fi->direct_io = 1;  /* Bypass kernel cache for virtual files */
    fi->keep_cache = 0;

    return 0;
}

/**
 * Read from a file.
 */
static int fuse_sacd_read(const char *path, char *buf, size_t size,
                          fuse_compat_off_t offset, struct fuse_file_info *fi)
{
    (void)path;

    if (!fi->fh) {
        return -EBADF;
    }

    sacd_overlay_file_t *file = (sacd_overlay_file_t *)(uintptr_t)fi->fh;
    size_t bytes_read = 0;

    int result = sacd_overlay_read(file, buf, size, (uint64_t)offset, &bytes_read);
    if (result != SACD_OVERLAY_OK) {
        return -sacd_overlay_error_to_errno(result);
    }

    return (int)bytes_read;
}

/**
 * Write to a file.
 */
static int fuse_sacd_write(const char *path, const char *buf, size_t size,
                           fuse_compat_off_t offset, struct fuse_file_info *fi)
{
    (void)path;

    if (!fi->fh) {
        return -EBADF;
    }

    sacd_overlay_file_t *file = (sacd_overlay_file_t *)(uintptr_t)fi->fh;
    size_t bytes_written = 0;

    int result = sacd_overlay_write(file, buf, size, (uint64_t)offset, &bytes_written);
    if (result != SACD_OVERLAY_OK) {
        return -sacd_overlay_error_to_errno(result);
    }

    return (int)bytes_written;
}

/**
 * Flush file data.
 */
static int fuse_sacd_flush(const char *path, struct fuse_file_info *fi)
{
    (void)path;

    if (!fi->fh) {
        return 0;  /* No file handle, nothing to flush */
    }

    sacd_overlay_file_t *file = (sacd_overlay_file_t *)(uintptr_t)fi->fh;
    int result = sacd_overlay_flush(file);

    return result == SACD_OVERLAY_OK ? 0 : -sacd_overlay_error_to_errno(result);
}

/**
 * Release (close) a file.
 */
static int fuse_sacd_release(const char *path, struct fuse_file_info *fi)
{
    (void)path;

    if (!fi->fh) {
        return 0;
    }

    sacd_overlay_file_t *file = (sacd_overlay_file_t *)(uintptr_t)fi->fh;
    sacd_overlay_close(file);
    fi->fh = 0;

    return 0;
}

/**
 * Filesystem initialization.
 */
static void *fuse_sacd_init(struct fuse_conn_info *conn, struct fuse_config *cfg)
{
    (void)conn;

    /* Images and tags can change behind our back, so the kernel must ask again soon.
     * A program that trusts an old size would cut off a tag that has grown. */
    cfg->kernel_cache = 0;
    cfg->entry_timeout = 1.0;
    cfg->attr_timeout = 1.0;
    cfg->negative_timeout = 0;

    return g_overlay_ctx;
}

/**
 * Filesystem cleanup.
 */
static void fuse_sacd_destroy(void *private_data)
{
    (void)private_data;
    /* Cleanup is handled by main */
}

/**
 * Check file access permissions.
 * Required by WinFSP to allow write access to files.
 */
static int fuse_sacd_access(const char *path, int mask)
{
    if (!g_overlay_ctx) {
        return -EIO;
    }

    sacd_overlay_entry_t entry;
    int result = sacd_overlay_stat(g_overlay_ctx, path, &entry);
    if (result != SACD_OVERLAY_OK) {
        return -sacd_overlay_error_to_errno(result);
    }

    /* Check write permission for virtual files */
    if ((mask & W_OK) && !entry.writable) {
        return -EACCES;
    }

    return 0;  /* Allow access */
}

/**
 * Truncate a file.
 */
static int fuse_sacd_truncate(const char *path, fuse_compat_off_t size,
                              struct fuse_file_info *fi)
{
    if (!g_overlay_ctx) {
        return -EIO;
    }
    if (size < 0) {
        return -EINVAL;
    }
    if (fi && fi->fh) {
        return -sacd_overlay_error_to_errno(
            sacd_overlay_truncate((sacd_overlay_file_t *)(uintptr_t)fi->fh, (uint64_t)size));
    }

    sacd_overlay_file_t *file = NULL;
    int result = sacd_overlay_open(g_overlay_ctx, path,
                                   SACD_OVERLAY_OPEN_READ | SACD_OVERLAY_OPEN_WRITE, &file);
    if (result == SACD_OVERLAY_OK) {
        int closed;

        result = sacd_overlay_truncate(file, (uint64_t)size);
        closed = sacd_overlay_close(file);
        result = result == SACD_OVERLAY_OK ? closed : result;
    }
    return -sacd_overlay_error_to_errno(result);
}

/* =============================================================================
 * Operations Structure
 * ===========================================================================*/

void sacd_fuse_init_ops(struct fuse_operations *ops)
{
    memset(ops, 0, sizeof(*ops));

    ops->getattr    = fuse_sacd_getattr;
    ops->readdir    = fuse_sacd_readdir;
    ops->open       = fuse_sacd_open;
    ops->read       = fuse_sacd_read;
    ops->write      = fuse_sacd_write;
    ops->flush      = fuse_sacd_flush;
    ops->release    = fuse_sacd_release;
    ops->access     = fuse_sacd_access;
    ops->truncate   = fuse_sacd_truncate;
    ops->init       = fuse_sacd_init;
    ops->destroy    = fuse_sacd_destroy;
}
