/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief Access to the directory tree that holds the disc images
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

#include "vfs_source.h"

#include <libsautil/compat.h>
#include <libsautil/mem.h>
#include <libsautil/sastring.h>

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>

#ifdef _WIN32
#include <windows.h>
#else
#include <dirent.h>
#endif

#ifdef _WIN32
typedef struct __stat64 native_stat_t;
#else
typedef struct stat native_stat_t;
#endif

/** Translate the result of a lookup that set errno if it failed. */
static int set_info(vfs_source_info_t *info, int result, const native_stat_t *native)
{
    const int error = errno;

    memset(info, 0, sizeof(*info));
    if (result != 0) {
        return error ? error : EIO;
    }

    const native_stat_t st = *native;
#ifdef _WIN32
    info->is_dir = (st.st_mode & _S_IFMT) == _S_IFDIR;
    info->is_file = (st.st_mode & _S_IFMT) == _S_IFREG;
#else
    info->is_dir = S_ISDIR(st.st_mode);
    info->is_file = S_ISREG(st.st_mode);
#endif
    info->mode = st.st_mode & 0777;
    info->size = info->is_file ? (uint64_t)st.st_size : 0;
    info->inode = st.st_ino;
    info->mtime = st.st_mtime;
    info->atime = st.st_atime;
    info->ctime = st.st_ctime;
#if defined(__APPLE__)
    info->mtime_ns = (uint32_t)st.st_mtimespec.tv_nsec;
    info->ctime_ns = (uint32_t)st.st_ctimespec.tv_nsec;
#elif !defined(_WIN32)
    info->mtime_ns = (uint32_t)st.st_mtim.tv_nsec;
    info->ctime_ns = (uint32_t)st.st_ctim.tv_nsec;
#endif
    return 0;
}

int vfs_source_stat(const char *path, vfs_source_info_t *info)
{
    native_stat_t st;
#ifdef _WIN32
    const int result = stat64_utf8(path, &st);
#else
    const int result = stat(path, &st);
#endif

    return set_info(info, result, &st);
}

int vfs_source_stat_open(FILE *file, vfs_source_info_t *info)
{
    native_stat_t st;
#ifdef _WIN32
    const int result = _fstat64(_fileno(file), &st);
#else
    const int result = fstat(fileno(file), &st);
#endif

    return set_info(info, result, &st);
}

bool vfs_source_unchanged(const vfs_source_info_t *a, const vfs_source_info_t *b)
{
    return a->is_file == b->is_file && a->is_dir == b->is_dir && a->size == b->size &&
           a->inode == b->inode && a->mtime == b->mtime && a->mtime_ns == b->mtime_ns &&
           a->ctime == b->ctime && a->ctime_ns == b->ctime_ns;
}

typedef struct {
    vfs_source_entry_t *entries;
    size_t count;
    size_t capacity;
} entry_list_t;

static int add_entry(entry_list_t *list, const char *name, bool is_dir)
{
    if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0) {
        return 0;
    }
    if (list->count == list->capacity) {
        const size_t capacity = list->capacity ? list->capacity * 2 : 64;
        vfs_source_entry_t *entries =
            (vfs_source_entry_t *)sa_realloc_array(list->entries, capacity, sizeof(*entries));

        if (!entries) {
            return ENOMEM;
        }
        list->entries = entries;
        list->capacity = capacity;
    }
    list->entries[list->count].name = sa_strdup(name);
    if (!list->entries[list->count].name) {
        return ENOMEM;
    }
    list->entries[list->count++].is_dir = is_dir;
    return 0;
}

#ifdef _WIN32
static int find_error(DWORD error)
{
    switch (error) {
    case ERROR_FILE_NOT_FOUND:
    case ERROR_PATH_NOT_FOUND: return ENOENT;
    case ERROR_ACCESS_DENIED: return EACCES;
    default: return EIO;
    }
}

static int read_directory(const char *path, entry_list_t *list)
{
    char *pattern = sa_asprintf("%s\\*", path);
    wchar_t *wide = pattern ? wchar_from_utf8(pattern) : NULL;
    WIN32_FIND_DATAW data;
    HANDLE find;
    int result = 0;

    sa_free(pattern);
    if (!wide) {
        return ENOMEM;
    }
    find = FindFirstFileW(wide, &data);
    sa_free(wide);
    if (find == INVALID_HANDLE_VALUE) {
        return find_error(GetLastError());
    }
    do {
        char *name = utf8_from_wchar(data.cFileName);

        result = name ? add_entry(list, name,
                                  (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0)
                      : ENOMEM;
        sa_free(name);
    } while (result == 0 && FindNextFileW(find, &data));
    if (result == 0) {
        const DWORD error = GetLastError();
        result = error == ERROR_NO_MORE_FILES ? 0 : find_error(error);
    }
    FindClose(find);
    return result;
}
#else
static bool entry_is_dir(const char *path, const struct dirent *entry)
{
    vfs_source_info_t info;
    char *full;

#ifdef DT_DIR
    if (entry->d_type != DT_UNKNOWN && entry->d_type != DT_LNK) {
        return entry->d_type == DT_DIR;
    }
#endif
    full = sa_asprintf("%s/%s", path, entry->d_name);
    if (!full) {
        return false;
    }
    vfs_source_stat(full, &info);
    sa_free(full);
    return info.is_dir;
}

static int read_directory(const char *path, entry_list_t *list)
{
    DIR *dir = opendir(path);
    int result = 0;

    if (!dir) {
        return errno;
    }
    while (result == 0) {
        const struct dirent *entry;

        errno = 0;
        entry = readdir(dir);
        if (!entry) {
            result = errno;
            break;
        }
        result = add_entry(list, entry->d_name, entry_is_dir(path, entry));
    }
    closedir(dir);
    return result;
}
#endif

static int compare_entries(const void *a, const void *b)
{
    return strcmp(((const vfs_source_entry_t *)a)->name, ((const vfs_source_entry_t *)b)->name);
}

int vfs_source_list(const char *path, vfs_source_entry_t **entries, size_t *count)
{
    entry_list_t list = {0};
    const int result = read_directory(path, &list);

    *entries = NULL;
    *count = 0;
    if (result != 0) {
        vfs_source_list_free(list.entries, list.count);
        return result;
    }
    if (list.count > 1) {
        qsort(list.entries, list.count, sizeof(*list.entries), compare_entries);
    }
    *entries = list.entries;
    *count = list.count;
    return 0;
}

void vfs_source_list_free(vfs_source_entry_t *entries, size_t count)
{
    for (size_t i = 0; i < count; i++) {
        sa_free(entries[i].name);
    }
    sa_free(entries);
}
