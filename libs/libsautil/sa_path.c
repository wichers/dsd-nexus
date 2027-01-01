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

#include "sa_path.h"
#include "bprint.h"
#include "macros.h"
#include "mem.h"
#include "sastring.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>

#ifdef _WIN32
#include "win_utf8_io.h"
#include <direct.h>
#include <io.h>
#else
#include <unistd.h>
#endif

int sa_stat(const char *path, struct stat *buf)
{
    if (!path || !buf)
        return -1;

#ifdef _WIN32
    struct __stat64 wbuf;
    int ret;

    ret = stat64_utf8(path, &wbuf);
    if (ret == 0) {
        /* Copy relevant fields to struct stat */
        buf->st_dev = wbuf.st_dev;
        buf->st_ino = wbuf.st_ino;
        buf->st_mode = wbuf.st_mode;
        buf->st_nlink = wbuf.st_nlink;
        buf->st_uid = wbuf.st_uid;
        buf->st_gid = wbuf.st_gid;
        buf->st_rdev = wbuf.st_rdev;
        buf->st_size = (off_t)wbuf.st_size;
        buf->st_atime = wbuf.st_atime;
        buf->st_mtime = wbuf.st_mtime;
        buf->st_ctime = wbuf.st_ctime;
    }

    return ret;
#else
    return stat(path, buf);
#endif
}

int sa_path_exists(const char *path)
{
    struct stat st;
    return sa_stat(path, &st) == 0;
}

int sa_dir_exists(const char *path)
{
    struct stat st;

    if (sa_stat(path, &st) != 0)
        return 0;

#ifdef _WIN32
    return (st.st_mode & _S_IFMT) == _S_IFDIR;
#else
    return S_ISDIR(st.st_mode);
#endif
}

int sa_file_exists(const char *path)
{
    struct stat st;

    if (sa_stat(path, &st) != 0)
        return 0;

#ifdef _WIN32
    return (st.st_mode & _S_IFMT) == _S_IFREG;
#else
    return S_ISREG(st.st_mode);
#endif
}

#ifdef _WIN32
/**
 * Read the identity of an existing file. Returns 0 on failure.
 */
static int get_file_info(const char *path, BY_HANDLE_FILE_INFORMATION *info)
{
    HANDLE file;
    BOOL ok;

    file = CreateFile_utf8(path, 0,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE)
        return 0;

    ok = GetFileInformationByHandle(file, info);
    CloseHandle(file);
    return ok != 0;
}
#endif

int sa_same_file(const char *a, const char *b)
{
    if (!a || !b)
        return 0;

#ifdef _WIN32
    BY_HANDLE_FILE_INFORMATION ia, ib;

    return get_file_info(a, &ia) && get_file_info(b, &ib) &&
           ia.dwVolumeSerialNumber == ib.dwVolumeSerialNumber &&
           ia.nFileIndexHigh == ib.nFileIndexHigh &&
           ia.nFileIndexLow == ib.nFileIndexLow;
#else
    struct stat sa, sb;

    return stat(a, &sa) == 0 && stat(b, &sb) == 0 &&
           sa.st_dev == sb.st_dev && sa.st_ino == sb.st_ino;
#endif
}

/**
 * Append one path component, sanitized and cut to max_len bytes.
 */
static void append_component(AVBPrint *bp, const char *name, size_t max_len)
{
    char component[SA_FILENAME_MAX + 1];

    sa_utf8_strlcpy(component, name, SAMIN(max_len, SA_FILENAME_MAX) + 1);
    sa_sanitize_filename(component, sizeof(component));
    sa_bprintf(bp, "%s", component);
}

char *sa_make_path(const char *base, const char *subdir,
                   const char *filename, const char *extension)
{
    AVBPrint bp;
    char *result = NULL;
    char sep = sa_path_separator();

    sa_bprint_init(&bp, SA_PATH_MAX, SA_BPRINT_SIZE_UNLIMITED);

    /* The caller chose the base directory, so it is used as is */
    if (base && *base) {
        sa_bprintf(&bp, "%s", base);
        if (!sa_is_path_separator(base[strlen(base) - 1]))
            sa_bprintf(&bp, "%c", sep);
    }

    if (subdir && *subdir) {
        append_component(&bp, subdir, SA_FILENAME_MAX);
        sa_bprintf(&bp, "%c", sep);
    }

    if (filename && *filename) {
        size_t ext_len = extension && *extension ? strlen(extension) + 1 : 0;

        if (ext_len >= SA_FILENAME_MAX) {
            sa_bprint_finalize(&bp, NULL);
            return NULL;
        }
        append_component(&bp, filename, SA_FILENAME_MAX - ext_len);
    }

    if (extension && *extension)
        sa_bprintf(&bp, ".%s", extension);

    if (!sa_bprint_is_complete(&bp)) {
        sa_bprint_finalize(&bp, NULL);
        return NULL;
    }

    if (sa_bprint_finalize(&bp, &result) < 0)
        return NULL;

    return result;
}

/**
 * Create a single directory with UTF-8 path support.
 */
static int mkdir_single(const char *path, sa_mode_t mode)
{
    int ret;

#ifdef _WIN32
    wchar_t *wpath;
    (void)mode;  /* Mode is ignored on Windows */

    wpath = wchar_from_utf8(path);
    if (!wpath) {
        errno = EINVAL;
        return -1;
    }

    ret = _wmkdir(wpath);
    sa_free(wpath);
#else
    ret = mkdir(path, mode);
#endif

    return ret;
}

/**
 * Check that a directory exists, also for a bare drive such as "D:".
 */
static int is_existing_dir(const char *path)
{
#ifdef _WIN32
    if (path[0] && path[1] == ':' && !path[2]) {
        const char root[] = { path[0], ':', '\\', '\0' };
        return sa_dir_exists(root);
    }
#endif
    return sa_dir_exists(path);
}

int sa_mkdir_p(const char *path, const char *base_dir, sa_mode_t mode)
{
    char *path_copy;
    char *pos;
    int err;

    if (!path || !*path)
        return -1;

    path_copy = sa_strdup(path);
    if (!path_copy)
        return -1;

    pos = path_copy;
    if (base_dir && !strncmp(path, base_dir, strlen(base_dir)))
        pos += strlen(base_dir);

    /* Skip leading separators for absolute paths */
    while (*pos && sa_is_path_separator(*pos))
        pos++;

    while (*pos) {
        while (*pos && !sa_is_path_separator(*pos))
            pos++;

        if (*pos) {
            char saved = *pos;
            *pos = '\0';

            /* A parent on a read-only or protected location may already exist */
            if (mkdir_single(path_copy, mode) != 0 && errno != EEXIST &&
                errno != EISDIR && errno != EACCES && errno != EROFS) {
                sa_free(path_copy);
                return -1;
            }

            *pos = saved;
            pos++;
        }
    }

    if (mkdir_single(path_copy, mode) != 0) {
        err = errno;
        if (!is_existing_dir(path_copy)) {
            sa_free(path_copy);
            errno = err;
            return -1;
        }
    }

    sa_free(path_copy);
    return 0;
}

char *sa_unique_path(const char *dir, const char *filename, const char *extension)
{
    char *path = NULL;
    char numbered_name[SA_FILENAME_MAX + 1];
    char suffix[16];
    size_t ext_len = extension && *extension ? strlen(extension) + 1 : 0;
    int i;

    if (!filename || !*filename)
        return NULL;

    /* Try original name first */
    path = sa_make_path(dir, NULL, filename, extension);
    if (!path)
        return NULL;

    if (!sa_path_exists(path))
        return path;

    sa_free(path);

    if (ext_len + sizeof(suffix) > SA_FILENAME_MAX)
        return NULL;

    /* Try numbered variants */
    for (i = 1; i <= 64; i++) {
        int suffix_len = snprintf(suffix, sizeof(suffix), " (%d)", i);

        /* Shorten the name rather than the number that makes it unique */
        sa_utf8_strlcpy(numbered_name, filename,
                        SA_FILENAME_MAX + 1 - ext_len - suffix_len);
        sa_strlcat(numbered_name, suffix, sizeof(numbered_name));

        path = sa_make_path(dir, NULL, numbered_name, extension);
        if (!path)
            return NULL;

        if (!sa_path_exists(path))
            return path;

        sa_free(path);
    }

    return NULL;
}

char *sa_unique_folder(const char *dir, const char *folder)
{
    char *parent = sa_strdup(dir && *dir ? dir : ".");
    char *path;
    const char *slash;

    while (parent && folder && (slash = strchr(folder, '/')) != NULL) {
        char *name = sa_strndup(folder, (size_t)(slash - folder));
        char *next = name ? sa_make_path(parent, NULL, name, NULL) : NULL;

        sa_free(name);
        sa_free(parent);
        parent = next;
        folder = slash + 1;
    }
    path = parent ? sa_unique_path(parent, folder, NULL) : NULL;
    sa_free(parent);
    return path;
}

/** Trim spaces and dots around one component, except in "." and "..". Returns its new length. */
static size_t trim_component(char *s, size_t len)
{
    size_t start = 0;

    if ((len == 1 && s[0] == '.') || (len == 2 && s[0] == '.' && s[1] == '.'))
        return len;

    while (start < len && (s[start] == '.' || sa_isspace((unsigned char)s[start])))
        start++;
    while (len > start && (s[len - 1] == '.' || sa_isspace((unsigned char)s[len - 1])))
        len--;

    memmove(s, s + start, len - start);
    return len - start;
}

void sa_sanitize_filepath(char *path, size_t size)
{
    char *in = path;
    char *out = path;

    if (!path || size == 0)
        return;

    while (*in) {
        char *name = in;
        size_t len;

        for (; *in && !sa_is_path_separator(*in); in++) {
            if ((unsigned char)*in < 0x20 || *in == 0x7f || strchr("\"*<>?|", *in))
                *in = '_';
        }

        len = trim_component(name, (size_t)(in - name));
        /* A name of only dots or spaces must not turn "a/.../b" into "a//b" */
        if (len == 0 && in > name)
            name[len++] = '_';

        memmove(out, name, len);
        out += len;
        if (*in)
            *out++ = *in++;
    }
    *out = '\0';
}
