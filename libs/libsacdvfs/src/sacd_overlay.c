/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 *
 * @brief A directory tree in which SACD images appear as folders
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

#include <libsacdvfs/sacd_overlay.h>

#include <libsacdvfs/sacd_vfs.h>

#include "vfs_image.h"
#include "vfs_source.h"

#include <libsautil/compat.h>
#include <libsautil/cpu.h>
#include <libsautil/log.h>
#include <libsautil/mem.h>
#include <libsautil/sa_threads.h>
#include <libsautil/sa_tpool.h>
#include <libsautil/sastring.h>

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/** An image that was seen. It exists until the context is destroyed. */
typedef struct {
    char *iso_path;
    char *folder;           /* Virtual path of its folder, or NULL if another one took it */
    sacd_vfs_ctx_t *vfs;
} mount_t;

/** The hashes are next to each other, so that a search does not touch the mounts */
typedef struct {
    uint32_t iso_hash;
    uint32_t folder_hash;
    mount_t *mount;
} mount_slot_t;

struct sacd_overlay_ctx {
    char *source_dir;
    int thread_count;
    bool stereo_visible;
    bool multichannel_visible;

    mtx_t lock;             /* Guards everything below, and the folder of all mounts */
    mount_slot_t *slots;
    size_t slot_count;
    size_t slot_capacity;
    sa_tpool *pool;
};

struct sacd_overlay_file {
    sacd_overlay_ctx_t *ctx;
    char *path;
    bool writable;
    sacd_vfs_file_t *vfs_file;  /* NULL for a file of the source directory */
    FILE *fp;
    mtx_t lock;                 /* Keeps seek and transfer on fp together */
};

/* =============================================================================
 * Errors
 * ===========================================================================*/

const char *sacd_overlay_error_string(int error)
{
    switch (error) {
    case SACD_OVERLAY_OK: return "Success";
    case SACD_OVERLAY_ERROR_INVALID_PARAMETER: return "Invalid parameter";
    case SACD_OVERLAY_ERROR_NOT_FOUND: return "Not found";
    case SACD_OVERLAY_ERROR_IO: return "I/O error";
    case SACD_OVERLAY_ERROR_MEMORY: return "Out of memory";
    case SACD_OVERLAY_ERROR_ACCESS: return "Access denied";
    case SACD_OVERLAY_ERROR_NOT_DIR: return "Not a directory";
    case SACD_OVERLAY_ERROR_IS_DIR: return "Is a directory";
    default: return "Unknown error";
    }
}

int sacd_overlay_error_to_errno(int error)
{
    switch (error) {
    case SACD_OVERLAY_OK: return 0;
    case SACD_OVERLAY_ERROR_NOT_FOUND: return ENOENT;
    case SACD_OVERLAY_ERROR_IO: return EIO;
    case SACD_OVERLAY_ERROR_MEMORY: return ENOMEM;
    case SACD_OVERLAY_ERROR_ACCESS: return EACCES;
    case SACD_OVERLAY_ERROR_NOT_DIR: return ENOTDIR;
    case SACD_OVERLAY_ERROR_IS_DIR: return EISDIR;
    default: return EINVAL;
    }
}

static int from_errno(int error)
{
    switch (error) {
    case 0: return SACD_OVERLAY_OK;
    case ENOENT:
    case ENOTDIR:
    case ENAMETOOLONG: return SACD_OVERLAY_ERROR_NOT_FOUND;
    case EACCES:
    case EPERM:
    case EROFS: return SACD_OVERLAY_ERROR_ACCESS;
    case EISDIR: return SACD_OVERLAY_ERROR_IS_DIR;
    case ENOMEM: return SACD_OVERLAY_ERROR_MEMORY;
    default: return SACD_OVERLAY_ERROR_IO;
    }
}

static int from_vfs(int error)
{
    switch (error) {
    case SACD_VFS_OK: return SACD_OVERLAY_OK;
    case SACD_VFS_ERROR_INVALID_PARAMETER: return SACD_OVERLAY_ERROR_INVALID_PARAMETER;
    case SACD_VFS_ERROR_NOT_FOUND:
    case SACD_VFS_ERROR_NOT_OPEN: return SACD_OVERLAY_ERROR_NOT_FOUND;
    case SACD_VFS_ERROR_MEMORY: return SACD_OVERLAY_ERROR_MEMORY;
    case SACD_VFS_ERROR_ACCESS: return SACD_OVERLAY_ERROR_ACCESS;
    default: return SACD_OVERLAY_ERROR_IO;
    }
}

/* =============================================================================
 * Context
 * ===========================================================================*/

void sacd_overlay_config_init(sacd_overlay_config_t *config)
{
    if (config) {
        memset(config, 0, sizeof(*config));
        config->stereo_visible = true;
        config->multichannel_visible = true;
    }
}

static bool is_separator(char c)
{
#ifdef _WIN32
    return c == '/' || c == '\\';
#else
    return c == '/';
#endif
}

sacd_overlay_ctx_t *sacd_overlay_create(const sacd_overlay_config_t *config)
{
    sacd_overlay_ctx_t *ctx;
    vfs_source_info_t info;
    size_t length;

    if (!config || !config->source_dir || !config->source_dir[0]) {
        return NULL;
    }
    ctx = (sacd_overlay_ctx_t *)sa_calloc(1, sizeof(*ctx));
    if (!ctx) {
        return NULL;
    }
    if (mtx_init(&ctx->lock, mtx_plain) != thrd_success) {
        sa_free(ctx);
        return NULL;
    }
    ctx->thread_count = config->thread_pool_size;
    ctx->stereo_visible = config->stereo_visible;
    ctx->multichannel_visible = config->multichannel_visible;
    ctx->source_dir = sa_strdup(config->source_dir);
    if (!ctx->source_dir || vfs_source_stat(ctx->source_dir, &info) != 0 || !info.is_dir) {
        sacd_overlay_destroy(ctx);
        return NULL;
    }
    /* Virtual paths start with a separator, so "/" becomes "" */
    length = strlen(ctx->source_dir);
    while (length > 0 && is_separator(ctx->source_dir[length - 1])) {
        ctx->source_dir[--length] = '\0';
    }
    return ctx;
}

void sacd_overlay_destroy(sacd_overlay_ctx_t *ctx)
{
    if (!ctx) {
        return;
    }
    for (size_t i = 0; i < ctx->slot_count; i++) {
        mount_t *mount = ctx->slots[i].mount;

        sacd_vfs_destroy(mount->vfs);
        sa_free(mount->folder);
        sa_free(mount->iso_path);
        sa_free(mount);
    }
    sa_free(ctx->slots);
    if (ctx->pool) {
        sa_tpool_destroy(ctx->pool);
    }
    sa_free(ctx->source_dir);
    mtx_destroy(&ctx->lock);
    sa_free(ctx);
}

const char *sacd_overlay_get_source_dir(sacd_overlay_ctx_t *ctx)
{
    return ctx ? ctx->source_dir : NULL;
}

/**
 * Return the pool for decoding. It is made for the first file that needs it, because
 * threads made before a program becomes a daemon would not survive that.
 */
static sa_tpool *get_pool(sacd_overlay_ctx_t *ctx)
{
    sa_tpool *pool;

    mtx_lock(&ctx->lock);
    if (!ctx->pool) {
        ctx->pool = sa_tpool_init(ctx->thread_count > 0 ? ctx->thread_count : sa_cpu_count());
    }
    pool = ctx->pool;
    mtx_unlock(&ctx->lock);
    return pool;
}

/* =============================================================================
 * Images
 * ===========================================================================*/

static uint32_t hash_string(const char *text)
{
    uint32_t hash = 2166136261u;

    for (; *text; text++) {
        hash = (hash ^ (uint8_t)*text) * 16777619u;
    }
    return hash;
}

static mount_t *find_folder(sacd_overlay_ctx_t *ctx, const char *folder)
{
    const uint32_t hash = hash_string(folder);
    mount_t *found = NULL;

    mtx_lock(&ctx->lock);
    for (size_t i = 0; i < ctx->slot_count && !found; i++) {
        mount_t *mount = ctx->slots[i].mount;

        if (ctx->slots[i].folder_hash == hash && mount->folder &&
            strcmp(mount->folder, folder) == 0) {
            found = mount;
        }
    }
    mtx_unlock(&ctx->lock);
    return found;
}

static mount_t *create_mount(const sacd_overlay_ctx_t *ctx, const char *iso_path)
{
    mount_t *mount = (mount_t *)sa_calloc(1, sizeof(*mount));

    if (!mount) {
        return NULL;
    }
    mount->iso_path = sa_strdup(iso_path);
    mount->vfs = sacd_vfs_create();
    if (!mount->iso_path || !mount->vfs || vfs_set_image(mount->vfs, iso_path) != SACD_VFS_OK) {
        sacd_vfs_destroy(mount->vfs);
        sa_free(mount->iso_path);
        sa_free(mount);
        return NULL;
    }
    sacd_vfs_set_area_visibility(mount->vfs, SACD_VFS_AREA_STEREO, ctx->stereo_visible);
    sacd_vfs_set_area_visibility(mount->vfs, SACD_VFS_AREA_MULTICHANNEL,
                                 ctx->multichannel_visible);
    return mount;
}

/** Find or add the slot of an image. The caller holds the lock. */
static mount_slot_t *get_slot(sacd_overlay_ctx_t *ctx, const char *iso_path)
{
    const uint32_t hash = hash_string(iso_path);
    mount_slot_t *slot;

    for (size_t i = 0; i < ctx->slot_count; i++) {
        slot = &ctx->slots[i];
        if (slot->iso_hash == hash && strcmp(slot->mount->iso_path, iso_path) == 0) {
            return slot;
        }
    }
    if (ctx->slot_count == ctx->slot_capacity) {
        const size_t capacity = ctx->slot_capacity ? ctx->slot_capacity * 2 : 64;
        mount_slot_t *slots =
            (mount_slot_t *)sa_realloc_array(ctx->slots, capacity, sizeof(*slots));

        if (!slots) {
            return NULL;
        }
        ctx->slots = slots;
        ctx->slot_capacity = capacity;
    }
    slot = &ctx->slots[ctx->slot_count];
    memset(slot, 0, sizeof(*slot));
    slot->iso_hash = hash;
    slot->mount = create_mount(ctx, iso_path);
    if (!slot->mount) {
        return NULL;
    }
    ctx->slot_count++;
    return slot;
}

/** Return the mount of an image after giving it a folder. */
static mount_t *assign_folder(sacd_overlay_ctx_t *ctx, const char *iso_path, const char *folder)
{
    const uint32_t hash = hash_string(folder);
    mount_slot_t *slot;
    mount_t *mount = NULL;

    mtx_lock(&ctx->lock);
    slot = get_slot(ctx, iso_path);
    if (slot) {
        mount = slot->mount;
    }
    if (mount && (!mount->folder || strcmp(mount->folder, folder) != 0)) {
        char *copy = sa_strdup(folder);

        for (size_t i = 0; i < ctx->slot_count; i++) {
            mount_t *other = ctx->slots[i].mount;

            if (ctx->slots[i].folder_hash == hash && other->folder &&
                strcmp(other->folder, folder) == 0) {
                sa_freep(&other->folder);
            }
        }
        sa_free(mount->folder);
        mount->folder = copy;
        slot->folder_hash = hash;
    }
    mtx_unlock(&ctx->lock);
    return mount;
}

/* =============================================================================
 * Names in a directory
 * ===========================================================================*/

static bool ends_with(const char *name, const char *suffix)
{
    const size_t length = strlen(name);
    const size_t suffix_length = strlen(suffix);

    return length > suffix_length && sa_strcasecmp(name + length - suffix_length, suffix) == 0;
}

static bool is_iso_name(const char *name)
{
    return ends_with(name, ".iso");
}

static bool is_sidecar_name(const char *name)
{
    return ends_with(name, ".iso.xml") || ends_with(name, ".iso.xml.tmp");
}

/** An entry as it appears in the overlay */
typedef struct {
    char shown[SACD_OVERLAY_MAX_FILENAME];
    const char *source;     /* Name in the source directory */
    bool is_iso;
} name_t;

typedef struct {
    vfs_source_entry_t *entries;
    size_t entry_count;
    name_t *names;
    size_t count;
} listing_t;

static int compare_with_entry(const void *key, const void *entry)
{
    return strcmp((const char *)key, ((const vfs_source_entry_t *)entry)->name);
}

/** The images before this one are the only others whose names can be the same */
static bool is_taken(const listing_t *listing, const uint32_t *hashes, const char *name)
{
    const uint32_t hash = hash_string(name);

    if (bsearch(name, listing->entries, listing->entry_count, sizeof(*listing->entries),
                compare_with_entry)) {
        return true;
    }
    for (size_t i = 0; i < listing->count; i++) {
        if (hashes[i] == hash && strcmp(listing->names[i].shown, name) == 0) {
            return true;
        }
    }
    return false;
}

static void free_listing(listing_t *listing)
{
    sa_free(listing->names);
    vfs_source_list_free(listing->entries, listing->entry_count);
}

/**
 * List a source directory with images under the names of their folders. The names
 * depend on nothing but the names in the directory.
 */
static int list_directory(const char *source, listing_t *listing)
{
    uint32_t *hashes;
    int result;

    memset(listing, 0, sizeof(*listing));
    result = vfs_source_list(source, &listing->entries, &listing->entry_count);
    if (result != 0) {
        return from_errno(result);
    }
    listing->names = (name_t *)sa_calloc(listing->entry_count + 1, sizeof(*listing->names));
    hashes = (uint32_t *)sa_calloc(listing->entry_count + 1, sizeof(*hashes));
    if (!listing->names || !hashes) {
        sa_free(hashes);
        free_listing(listing);
        return SACD_OVERLAY_ERROR_MEMORY;
    }
    for (size_t i = 0; i < listing->entry_count; i++) {
        const vfs_source_entry_t *entry = &listing->entries[i];
        name_t *name = &listing->names[listing->count];

        if (!entry->is_dir && is_sidecar_name(entry->name)) {
            continue;
        }
        name->source = entry->name;
        name->is_iso = !entry->is_dir && is_iso_name(entry->name);
        sa_strlcpy(name->shown, entry->name, sizeof(name->shown));
        if (name->is_iso) {
            char base[SACD_OVERLAY_MAX_FILENAME - 16];

            name->shown[strlen(name->shown) - strlen(".iso")] = '\0';
            sa_utf8_strlcpy(base, name->shown, sizeof(base));
            for (int n = 1; is_taken(listing, hashes, name->shown); n++) {
                snprintf(name->shown, sizeof(name->shown), "%s (%d)", base, n);
            }
        }
        hashes[listing->count++] = hash_string(name->shown);
    }
    sa_free(hashes);
    return SACD_OVERLAY_OK;
}

/* =============================================================================
 * Paths
 * ===========================================================================*/

/** Where a virtual path leads to */
typedef struct {
    char *path;             /* Without separators at the end; "" for the root */
    char *source;           /* In the source directory */
    vfs_source_info_t info; /* Of source */
    mount_t *mount;         /* Set if the path is in an image */
    const char *inner;      /* Path in the image, a part of path */
} location_t;

static void free_location(location_t *location)
{
    sa_free(location->path);
    sa_free(location->source);
}

/** Return a copy with single separators and none at the end, or NULL. */
static char *clean_path(const char *path)
{
    char *clean = (char *)sa_malloc(strlen(path) + 2);
    size_t length = 0;

    if (!clean) {
        return NULL;
    }
    while (*path) {
        while (is_separator(*path)) {
            path++;
        }
        if (*path) {
            clean[length++] = '/';
        }
        while (*path && !is_separator(*path)) {
            clean[length++] = *path++;
        }
    }
    clean[length] = '\0';
    return clean;
}

static bool leaves_directory(const char *clean)
{
    const char *found = clean;

    while ((found = strstr(found, "/..")) != NULL) {
        found += 3;
        if (*found == '/' || *found == '\0') {
            return true;
        }
    }
    return false;
}

/**
 * Bring a mount up to date. A file that is no usable image does not exist in the overlay; one that
 * cannot be read now does.
 */
static int refresh_mount(mount_t *mount)
{
    const int result = sacd_vfs_refresh(mount->vfs);

    return result == SACD_VFS_ERROR_FORMAT ? SACD_OVERLAY_ERROR_NOT_FOUND : from_vfs(result);
}

/** Find the image whose folder is folder; its parent directory is known to exist. */
static int find_image(sacd_overlay_ctx_t *ctx, const char *folder, mount_t **mount)
{
    const char *name = strrchr(folder, '/') + 1;
    char *directory;
    listing_t listing;
    int result;

    *mount = find_folder(ctx, folder);
    if (*mount && refresh_mount(*mount) == SACD_OVERLAY_OK) {
        return SACD_OVERLAY_OK;
    }
    *mount = NULL;
    directory = sa_asprintf("%s%.*s/", ctx->source_dir, (int)(name - folder - 1), folder);
    if (!directory) {
        return SACD_OVERLAY_ERROR_MEMORY;
    }
    result = list_directory(directory, &listing);
    if (result == SACD_OVERLAY_OK) {
        result = SACD_OVERLAY_ERROR_NOT_FOUND;
        for (size_t i = 0; i < listing.count; i++) {
            if (listing.names[i].is_iso && strcmp(listing.names[i].shown, name) == 0) {
                char *iso_path = sa_asprintf("%s%s", directory, listing.names[i].source);
                mount_t *found = iso_path ? assign_folder(ctx, iso_path, folder) : NULL;

                result = found ? refresh_mount(found) : SACD_OVERLAY_ERROR_MEMORY;
                *mount = result == SACD_OVERLAY_OK ? found : NULL;
                sa_free(iso_path);
                break;
            }
        }
        free_listing(&listing);
    }
    sa_free(directory);
    return result;
}

/** Find the image that contains a path which doesn't exist in the source directory. */
static int locate_in_image(sacd_overlay_ctx_t *ctx, location_t *location)
{
    const size_t root_length = strlen(ctx->source_dir);
    char *end = location->path;

    while (*end) {
        vfs_source_info_t info;
        int result, found = SACD_OVERLAY_ERROR_NOT_FOUND;
        const char saved = *(end = end + 1 + strcspn(end + 1, "/"));
        const size_t length = (size_t)(end - location->path);
        const char saved_source = location->source[root_length + length];

        /* Cut both paths after this part */
        *end = '\0';
        location->source[root_length + length] = '\0';
        result = from_errno(vfs_source_stat(location->source, &info));
        if (result == SACD_OVERLAY_ERROR_NOT_FOUND) {
            found = find_image(ctx, location->path, &location->mount);
        }
        location->source[root_length + length] = saved_source;
        *end = saved;

        if (location->mount) {
            location->inner = end;
            return SACD_OVERLAY_OK;
        }
        if (result != SACD_OVERLAY_OK) {
            return result == SACD_OVERLAY_ERROR_NOT_FOUND ? found : result;
        }
        if (!info.is_dir) {
            break;
        }
    }
    return SACD_OVERLAY_ERROR_NOT_FOUND;
}

/** Look up a virtual path. Release the location, also after a failure. */
static int locate(sacd_overlay_ctx_t *ctx, const char *path, location_t *location)
{
    const char *name;
    int result;

    memset(location, 0, sizeof(*location));
    location->path = clean_path(path);
    if (!location->path) {
        return SACD_OVERLAY_ERROR_MEMORY;
    }
    if (leaves_directory(location->path)) {
        return SACD_OVERLAY_ERROR_NOT_FOUND;
    }
    location->source = sa_asprintf("%s%s", ctx->source_dir,
                                   location->path[0] ? location->path : "/");
    if (!location->source) {
        return SACD_OVERLAY_ERROR_MEMORY;
    }
    result = from_errno(vfs_source_stat(location->source, &location->info));
    if (result == SACD_OVERLAY_ERROR_NOT_FOUND) {
        return locate_in_image(ctx, location);
    }
    name = location->path[0] ? strrchr(location->path, '/') + 1 : "/";
    if (result == SACD_OVERLAY_OK && !location->info.is_dir &&
        (is_iso_name(name) || is_sidecar_name(name))) {
        return SACD_OVERLAY_ERROR_NOT_FOUND;
    }
    return result;
}

/* =============================================================================
 * Entries
 * ===========================================================================*/

static void describe_source(const char *name, const vfs_source_info_t *info,
                            sacd_overlay_entry_t *entry)
{
    memset(entry, 0, sizeof(*entry));
    sa_strlcpy(entry->name, name, sizeof(entry->name));
    entry->type = info->is_dir ? SACD_OVERLAY_ENTRY_DIRECTORY : SACD_OVERLAY_ENTRY_FILE;
    entry->source = SACD_OVERLAY_SOURCE_PASSTHROUGH;
    entry->size = info->size;
    entry->mtime = info->mtime;
    entry->atime = info->atime;
    entry->ctime = info->ctime;
    entry->mode = info->mode;
    entry->writable = !info->is_dir;
}

static void describe_virtual(const sacd_vfs_entry_t *found, sacd_overlay_entry_t *entry)
{
    const bool is_dir = found->type == SACD_VFS_ENTRY_DIRECTORY;

    memset(entry, 0, sizeof(*entry));
    sa_strlcpy(entry->name, found->name, sizeof(entry->name));
    entry->type = is_dir ? SACD_OVERLAY_ENTRY_DIRECTORY : SACD_OVERLAY_ENTRY_FILE;
    entry->source = SACD_OVERLAY_SOURCE_VIRTUAL;
    entry->size = found->size;
    entry->mtime = found->mtime;
    entry->atime = found->atime;
    entry->ctime = found->ctime;
    entry->mode = is_dir ? 0755 : 0666;
    entry->writable = !is_dir;
}

/** Describe the folder that stands for an image. */
static int describe_image(sacd_vfs_ctx_t *vfs, const char *name, sacd_overlay_entry_t *entry)
{
    sacd_vfs_entry_t root;
    const int result = sacd_vfs_stat(vfs, "/", &root);

    if (result != SACD_VFS_OK) {
        return from_vfs(result);
    }
    describe_virtual(&root, entry);
    sa_strlcpy(entry->name, name, sizeof(entry->name));
    entry->type = SACD_OVERLAY_ENTRY_ISO_FOLDER;
    return SACD_OVERLAY_OK;
}

int sacd_overlay_stat(sacd_overlay_ctx_t *ctx, const char *path, sacd_overlay_entry_t *entry)
{
    location_t location;
    int result;

    if (!ctx || !path || !entry) {
        return SACD_OVERLAY_ERROR_INVALID_PARAMETER;
    }
    result = locate(ctx, path, &location);
    if (result == SACD_OVERLAY_OK) {
        const char *name = location.path[0] ? strrchr(location.path, '/') + 1 : "/";

        if (!location.mount) {
            describe_source(name, &location.info, entry);
        } else if (!location.inner[0]) {
            result = describe_image(location.mount->vfs, name, entry);
        } else {
            sacd_vfs_entry_t found;

            result = from_vfs(sacd_vfs_stat(location.mount->vfs, location.inner, &found));
            if (result == SACD_OVERLAY_OK) {
                describe_virtual(&found, entry);
            }
        }
    }
    free_location(&location);
    return result;
}

int sacd_overlay_get_source_path(sacd_overlay_ctx_t *ctx, const char *path, char *source_path,
                                 size_t size)
{
    location_t location;
    int result;

    if (!ctx || !path || !source_path || size == 0) {
        return SACD_OVERLAY_ERROR_INVALID_PARAMETER;
    }
    result = locate(ctx, path, &location);
    if (location.source) {
        /* A path that leads nowhere can still be of a file to create */
        const bool fits = !location.mount && strlen(location.source) < size;

        result = fits ? SACD_OVERLAY_OK : SACD_OVERLAY_ERROR_INVALID_PARAMETER;
        if (fits) {
            sa_strlcpy(source_path, location.source, size);
        }
    }
    free_location(&location);
    return result;
}

bool sacd_overlay_is_virtual_path(sacd_overlay_ctx_t *ctx, const char *path)
{
    location_t location;
    bool is_virtual;

    if (!ctx || !path) {
        return false;
    }
    locate(ctx, path, &location);
    is_virtual = location.mount != NULL;
    free_location(&location);
    return is_virtual;
}

int sacd_overlay_get_mounted_iso_count(sacd_overlay_ctx_t *ctx)
{
    int count = 0;

    if (!ctx) {
        return 0;
    }
    mtx_lock(&ctx->lock);
    for (size_t i = 0; i < ctx->slot_count; i++) {
        count += sacd_vfs_refresh(ctx->slots[i].mount->vfs) == SACD_VFS_OK;
    }
    mtx_unlock(&ctx->lock);
    return count;
}

typedef struct {
    sacd_overlay_readdir_cb callback;
    void *userdata;
} forward_t;

static int forward_entry(const sacd_vfs_entry_t *found, void *userdata)
{
    const forward_t *forward = (const forward_t *)userdata;
    sacd_overlay_entry_t entry;

    describe_virtual(found, &entry);
    return forward->callback(&entry, forward->userdata);
}

/**
 * Describe the folder of an image in a directory. One that can't be read now is listed too: a
 * folder that disappears looks deleted.
 */
static int describe_listed_image(sacd_overlay_ctx_t *ctx, const char *iso_path, const char *folder,
                                 const char *name, sacd_overlay_entry_t *entry)
{
    mount_t *mount = assign_folder(ctx, iso_path, folder);
    vfs_source_info_t info;
    int result;

    if (!mount) {
        return SACD_OVERLAY_ERROR_MEMORY;
    }
    result = refresh_mount(mount);
    if (result == SACD_OVERLAY_OK) {
        result = describe_image(mount->vfs, name, entry);
    }
    if (result != SACD_OVERLAY_ERROR_IO) {
        return result;
    }
    result = from_errno(vfs_source_stat(iso_path, &info));
    if (result == SACD_OVERLAY_OK) {
        describe_source(name, &info, entry);
        entry->type = SACD_OVERLAY_ENTRY_ISO_FOLDER;
        entry->source = SACD_OVERLAY_SOURCE_VIRTUAL;
        entry->size = 0;
        entry->mode = 0755;
        entry->writable = false;
    }
    return result;
}

static int read_source_directory(sacd_overlay_ctx_t *ctx, const location_t *location,
                                 sacd_overlay_readdir_cb callback, void *userdata)
{
    listing_t listing;
    int result = list_directory(location->source, &listing);
    int count = 0;
    bool stopped = false;

    if (result != SACD_OVERLAY_OK) {
        return result;
    }
    for (size_t i = 0; i < listing.count && !stopped; i++) {
        const name_t *name = &listing.names[i];
        char *source = sa_asprintf("%s/%s", location->source, name->source);
        sacd_overlay_entry_t entry;

        result = SACD_OVERLAY_ERROR_MEMORY;
        if (source && name->is_iso) {
            char *iso_path = sa_asprintf("%s%s/%s", ctx->source_dir, location->path, name->source);
            char *folder = sa_asprintf("%s/%s", location->path, name->shown);

            if (iso_path && folder) {
                result = describe_listed_image(ctx, iso_path, folder, name->shown, &entry);
            }
            sa_free(iso_path);
            sa_free(folder);
        } else if (source) {
            vfs_source_info_t info;

            result = from_errno(vfs_source_stat(source, &info));
            describe_source(name->shown, &info, &entry);
        }
        sa_free(source);
        if (result == SACD_OVERLAY_ERROR_MEMORY) {
            free_listing(&listing);
            return result;
        }
        if (result == SACD_OVERLAY_OK) {
            stopped = callback(&entry, userdata) != 0;
            count += !stopped;
        }
    }
    free_listing(&listing);
    return count;
}

int sacd_overlay_readdir(sacd_overlay_ctx_t *ctx, const char *path,
                         sacd_overlay_readdir_cb callback, void *userdata)
{
    location_t location;
    int result;

    if (!ctx || !path || !callback) {
        return SACD_OVERLAY_ERROR_INVALID_PARAMETER;
    }
    result = locate(ctx, path, &location);
    if (result == SACD_OVERLAY_OK) {
        if (location.mount) {
            forward_t forward = {callback, userdata};
            sacd_vfs_entry_t found;

            result = sacd_vfs_stat(location.mount->vfs, location.inner, &found);
            if (result == SACD_VFS_OK && found.type == SACD_VFS_ENTRY_FILE) {
                result = SACD_OVERLAY_ERROR_NOT_DIR;
            } else {
                result = sacd_vfs_readdir(location.mount->vfs, location.inner, forward_entry,
                                          &forward);
                result = result < 0 ? from_vfs(result) : result;
            }
        } else if (!location.info.is_dir) {
            result = SACD_OVERLAY_ERROR_NOT_DIR;
        } else {
            result = read_source_directory(ctx, &location, callback, userdata);
        }
    }
    free_location(&location);
    return result;
}

/* =============================================================================
 * Files
 * ===========================================================================*/

static int open_virtual(sacd_overlay_ctx_t *ctx, const location_t *location,
                        sacd_overlay_file_t *file)
{
    sacd_vfs_entry_t entry;
    int result = sacd_vfs_stat(location->mount->vfs, location->inner, &entry);

    if (result != SACD_VFS_OK) {
        return from_vfs(result);
    }
    if (entry.type == SACD_VFS_ENTRY_DIRECTORY) {
        return SACD_OVERLAY_ERROR_IS_DIR;
    }
    return from_vfs(sacd_vfs_file_open_mt(location->mount->vfs, location->inner, get_pool(ctx),
                                          &file->vfs_file));
}

static int open_source(const location_t *location, sacd_overlay_file_t *file)
{
    if (location->info.is_dir) {
        return SACD_OVERLAY_ERROR_IS_DIR;
    }
    errno = 0;
    file->fp = sa_fopen(location->source, file->writable ? "r+b" : "rb");
    if (!file->fp) {
        return from_errno(errno ? errno : EIO);
    }
    /* Other handles and programs must see writes at once, and the other way round */
    setvbuf(file->fp, NULL, _IONBF, 0);
    return SACD_OVERLAY_OK;
}

int sacd_overlay_open(sacd_overlay_ctx_t *ctx, const char *path, int flags,
                      sacd_overlay_file_t **file)
{
    location_t location;
    sacd_overlay_file_t *f;
    int result;

    if (!ctx || !path || !file) {
        return SACD_OVERLAY_ERROR_INVALID_PARAMETER;
    }
    *file = NULL;
    f = (sacd_overlay_file_t *)sa_calloc(1, sizeof(*f));
    if (!f) {
        return SACD_OVERLAY_ERROR_MEMORY;
    }
    if (mtx_init(&f->lock, mtx_plain) != thrd_success) {
        sa_free(f);
        return SACD_OVERLAY_ERROR_MEMORY;
    }
    f->ctx = ctx;
    f->writable = (flags & SACD_OVERLAY_OPEN_WRITE) != 0;

    result = locate(ctx, path, &location);
    if (result == SACD_OVERLAY_OK) {
        result = location.mount ? open_virtual(ctx, &location, f) : open_source(&location, f);
    }
    f->path = location.path;
    location.path = NULL;
    free_location(&location);
    if (result != SACD_OVERLAY_OK) {
        sacd_overlay_close(f);
        return result;
    }
    *file = f;
    return SACD_OVERLAY_OK;
}

int sacd_overlay_close(sacd_overlay_file_t *file)
{
    int result = SACD_OVERLAY_OK;

    if (!file) {
        return SACD_OVERLAY_ERROR_INVALID_PARAMETER;
    }
    if (file->vfs_file) {
        result = from_vfs(sacd_vfs_file_close(file->vfs_file));
    }
    if (file->fp && fclose(file->fp) != 0) {
        result = SACD_OVERLAY_ERROR_IO;
    }
    mtx_destroy(&file->lock);
    sa_free(file->path);
    sa_free(file);
    return result;
}

int sacd_overlay_read(sacd_overlay_file_t *file, void *buffer, size_t size, uint64_t offset,
                      size_t *bytes_read)
{
    int result = SACD_OVERLAY_OK;

    if (!file || !buffer || !bytes_read || offset > INT64_MAX) {
        return SACD_OVERLAY_ERROR_INVALID_PARAMETER;
    }
    if (file->vfs_file) {
        return from_vfs(sacd_vfs_file_pread(file->vfs_file, (uint8_t *)buffer, size, offset,
                                            bytes_read));
    }
    *bytes_read = 0;
    mtx_lock(&file->lock);
    clearerr(file->fp);
    if (sa_fseek64(file->fp, (int64_t)offset, SEEK_SET) == 0) {
        *bytes_read = fread(buffer, 1, size, file->fp);
        result = ferror(file->fp) ? SACD_OVERLAY_ERROR_IO : SACD_OVERLAY_OK;
    } else {
        result = SACD_OVERLAY_ERROR_IO;
    }
    mtx_unlock(&file->lock);
    return result;
}

int sacd_overlay_write(sacd_overlay_file_t *file, const void *buffer, size_t size,
                       uint64_t offset, size_t *bytes_written)
{
    int result;

    if (!file || !buffer || !bytes_written || offset > INT64_MAX) {
        return SACD_OVERLAY_ERROR_INVALID_PARAMETER;
    }
    *bytes_written = 0;
    if (!file->writable) {
        return SACD_OVERLAY_ERROR_ACCESS;
    }
    if (file->vfs_file) {
        result = from_vfs(sacd_vfs_file_write(file->vfs_file, (const uint8_t *)buffer, size,
                                              offset));
        *bytes_written = result == SACD_OVERLAY_OK ? size : 0;
        return result;
    }
    mtx_lock(&file->lock);
    if (sa_fseek64(file->fp, (int64_t)offset, SEEK_SET) == 0) {
        *bytes_written = fwrite(buffer, 1, size, file->fp);
    }
    mtx_unlock(&file->lock);
    return *bytes_written == size ? SACD_OVERLAY_OK : SACD_OVERLAY_ERROR_IO;
}

int sacd_overlay_truncate(sacd_overlay_file_t *file, uint64_t size)
{
    int result;

    if (!file || size > INT64_MAX) {
        return SACD_OVERLAY_ERROR_INVALID_PARAMETER;
    }
    if (!file->writable) {
        return SACD_OVERLAY_ERROR_ACCESS;
    }
    if (file->vfs_file) {
        return from_vfs(sacd_vfs_file_truncate(file->vfs_file, size));
    }
    mtx_lock(&file->lock);
    result = sa_chsize(sa_fileno(file->fp), (int64_t)size) == 0 ? SACD_OVERLAY_OK
                                                                : SACD_OVERLAY_ERROR_IO;
    mtx_unlock(&file->lock);
    return result;
}

int sacd_overlay_flush(sacd_overlay_file_t *file)
{
    if (!file) {
        return SACD_OVERLAY_ERROR_INVALID_PARAMETER;
    }
    return file->vfs_file ? from_vfs(sacd_vfs_file_flush(file->vfs_file)) : SACD_OVERLAY_OK;
}

int sacd_overlay_fstat(sacd_overlay_file_t *file, sacd_overlay_entry_t *entry)
{
    int result;

    if (!file || !entry) {
        return SACD_OVERLAY_ERROR_INVALID_PARAMETER;
    }
    if (file->fp) {
        vfs_source_info_t source;

        result = from_errno(vfs_source_stat_open(file->fp, &source));
        if (result == SACD_OVERLAY_OK) {
            describe_source(strrchr(file->path, '/') + 1, &source, entry);
        }
        return result;
    }
    result = sacd_overlay_stat(file->ctx, file->path, entry);
    if (result == SACD_OVERLAY_OK) {
        sacd_vfs_file_info_t info;

        /* A tag that is being changed has its new size only in this handle */
        result = from_vfs(sacd_vfs_file_get_info(file->vfs_file, &info));
        entry->size = info.total_size;
    }
    return result;
}

int sacd_overlay_file_size(sacd_overlay_file_t *file, uint64_t *size)
{
    sacd_overlay_entry_t entry;
    int result;

    if (!size) {
        return SACD_OVERLAY_ERROR_INVALID_PARAMETER;
    }
    result = sacd_overlay_fstat(file, &entry);
    if (result == SACD_OVERLAY_OK) {
        *size = entry.size;
    }
    return result;
}
