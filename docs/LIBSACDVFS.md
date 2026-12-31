# libsacdvfs - SACD Images as DSF Files

Presents the tracks of an SACD image as DSF files that are made while they are read. Nothing is
extracted or stored. It has two layers, and either can be used on its own:

| Layer | Header | Use it for |
|---|---|---|
| Image | `libsacdvfs/sacd_vfs.h` | One image, for example in an audio player |
| Overlay | `libsacdvfs/sacd_overlay.h` | A folder tree in which every image shows up as a folder |

`sacd-vfs` (`extras/sacd-vfs`) mounts the overlay through FUSE or WinFSP. The headers describe every
function. `examples/sacd_vfs_usage.c` is a small program for the image layer.

## Quick Start

```c
#include <libsacdvfs/sacd_vfs.h>

sacd_vfs_ctx_t *vfs = sacd_vfs_create();
sacd_vfs_file_t *file;
uint8_t buffer[65536];
size_t bytes_read;

if (sacd_vfs_open(vfs, "album.iso") == SACD_VFS_OK &&
    sacd_vfs_file_open(vfs, "/Album/Stereo/01. Title.dsf", &file) == SACD_VFS_OK) {
    sacd_vfs_file_pread(file, buffer, sizeof(buffer), 0, &bytes_read);
    sacd_vfs_file_close(file);
}
sacd_vfs_destroy(vfs);
```

- List the paths with `sacd_vfs_readdir()`, or build them from `sacd_vfs_get_album_name()` and
  `sacd_vfs_get_track_filename()`.
- A player that reads DSF can use `sacd_vfs_file_pread()` where it would read a file. There is also a
  `read`/`seek`/`tell` set that keeps a position.
- `sacd_vfs_file_get_info()` gives the format and duration, and the offsets of audio and tag.
- For DST discs, `sacd_vfs_file_open_mt()` decodes on a thread pool that several files can share.

## Paths

| Path in an image | Contents |
|---|---|
| `/<album>` | The only entry of the root |
| `/<album>/Stereo`, `/<album>/Multi-channel` | The areas of the disc |
| `/<album>/<area>/NN. <title>.dsf` | A track |

An area can be hidden with `sacd_vfs_set_area_visibility()`. The only area of a disc is always shown.

The overlay puts the paths of an image below a folder in its place:

| Source directory | Overlay |
|---|---|
| `Disc.iso` | `Disc/<album>/Stereo/01. Title.dsf`, … |
| `Disc.iso` next to a folder `Disc` | `Disc (1)/…`; the folder keeps its name |
| `Disc.iso.xml` | Hidden, see [Sidecar files](#sidecar-files) |
| `.iso` file that is not an SACD | Hidden |
| `.iso` file that cannot be read | `Disc`; everything in it gives `SACD_OVERLAY_ERROR_IO` until it can be read |
| Everything else | Unchanged, read-only |

`.iso` is recognized in upper and lower case.

## Files

- **Layout:** a 92-byte header, blocks of 4096 bytes per channel with the first sample in the lowest bit,
  and an ID3v2.4 tag. The `DSF_*` constants in `sacd_vfs.h` name the parts.
- **Damaged audio:** frames that cannot be read or decoded are silent, for as long as they last. Reads
  succeed, and a warning is logged once per open file.
- **Times:** of the image, or of its sidecar file if that is newer. They stay the same until one of the
  two changes, so programs that index files can rely on them.
- **Changes on disk:** `sacd_vfs_refresh()` notices a replaced image or an edited sidecar. The overlay does
  that by itself. Files that are open keep the contents they had.

## Tags

A tag has the texts of the disc until it is edited. Writing to the tag at the end of a file, or
`sacd_vfs_set_id3_overlay()`, replaces it. The image is never changed.

| Write | Effect |
|---|---|
| In the tag | Kept for this handle, saved by `sacd_vfs_file_flush()` or `_close()` |
| In the header or audio | Accepted without effect, because tag editors also update the header |
| Truncating the file | Changes only the tag |

### Sidecar files

Edits of `Disc.iso` are saved in `Disc.iso.xml`:

```xml
<?xml version="1.0" encoding="UTF-8"?>
<SacdId3Overlay version="1.0" iso="Disc.iso">
  <Area type="stereo">
    <Track number="1">
      <Id3>BASE64_OF_THE_ID3V2_TAG</Id3>
    </Track>
  </Area>
  <Area type="multichannel">
    …
  </Area>
</SacdId3Overlay>
```

- Only edited tracks are listed. An empty `<Id3>` means that the tag was removed.
- The file is replaced as a whole, and deleted when no edit is left.
- A file that cannot be understood, or is cut off, is renamed to `Disc.iso.xml.bad<N>`, not overwritten.
- Saving first takes over the tags that others saved. For a track edited by both, the last to save wins.
- Tags that are not saved yet survive a changed or unreachable image. They are only dropped, with a warning,
  if the image is another disc now.
- libdsdpipe uses the edited tags when it converts the image, see
  [Edited tags of an SACD image](LIBDSDPIPE.md#edited-tags-of-an-sacd-image). It only reads the file.

## Threads

- Functions on a context or file can be called from several threads, except those that open, close or
  destroy it.
- Close all files before their context.
- Reads of one file wait for each other. Reads of different files run in parallel.

## sacd-vfs

```
sacd-vfs [options] <source_dir> <mount_point>
```

`sacd-vfs --help` lists the options, and `sacd-vfs /help` on Windows. The Linux packages set them in `/etc/sacd-vfs/sacd-vfs.conf`; other
options go in `EXTRA_OPTS` there.

## Internals

| Module | Responsibility |
|---|---|
| `sacd_vfs.c` | Image layer: paths, open files, noticing changes |
| `sacd_overlay.c` | Overlay: names, images seen so far, files of the source directory |
| `vfs_disc.c` | Reads all names, sizes and tags of an image at once |
| `vfs_audio.c` | Reads and decodes the audio of an open file |
| `dsf_layout.c` | Offsets and header of a DSF file; no I/O |
| `vfs_sidecar.c` | Loads and saves sidecar files; `libs/libsacdsidecar`, shared with libdsdpipe, parses them |
| `vfs_source.c` | Lookups and listings in the source directory |
| `sacd_id3.c` | Makes a tag from the texts of a disc |

- **Disc table:** an image is parsed once into a read-only `vfs_disc_t` and closed again. The table is
  replaced when the image or sidecar changes. An open file holds a reference to the table it started with.
- **No image stays open** except while the audio of a file is in use, from its first audio read until it is
  closed. Reading tags and headers does not open it.
- **Read windows:** an open file decodes a window of frames at a time (`vfs_audio.c`). It starts at
  `WINDOW_MIN`, so that a seek is answered quickly, and doubles up to `WINDOW_MAX` while the file is read in
  order, which keeps the threads of the pool busy. The window before the last one is kept, because a DSF block
  group can need the end of one window and the start of the next for every channel in turn.

### Tests

- `tests/test_sacd_vfs.c` and `tests/test_overlay.c` run on images made by `tests/iso_builder.c`.
- `tests/bench_overlay.c` measures listing, opening, seeking and reading: `bench_overlay <source_dir> [tracks]`.
