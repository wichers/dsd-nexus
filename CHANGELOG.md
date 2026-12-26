# Changelog

## Unreleased

### Changed for programs that use the libraries

- libdsdpcm: the audio comes out up to one output sample earlier than in builds with Intel IPP.

### Faster

- DSD-to-PCM conversion uses SIMD on every x86-64 processor and on ARM. Intel IPP and TBB are no longer
  used.

### Fixed

- **Conversion to 48 and 96 kHz:** the output was distorted in builds without Intel IPP.

## 0.2.0

### Changed for programs that use the libraries

Programs have to be compiled again, because structures and constants changed size.

- `sacd_overlay.h`: images are only open while one of their tracks is, so what managed them is gone:
  - `sacd_overlay_flush_all()` and `sacd_overlay_cleanup_idle()`. Changed tags are saved by
    `sacd_overlay_flush()` and `sacd_overlay_close()`.
  - `max_open_isos` and `cache_timeout_seconds` in the configuration, and
    `SACD_OVERLAY_DEFAULT_MAX_ISOS` and `SACD_OVERLAY_DEFAULT_CACHE_TIMEOUT`.
  - `SACD_OVERLAY_ERROR_TOO_MANY_OPEN`, `SACD_OVERLAY_ERROR_NOT_SACD` and
    `SACD_OVERLAY_ERROR_ALREADY_MOUNTED`.
- `sacd_overlay.h`: `iso_extensions` and the `SACD_OVERLAY_EXT_*` flags are gone. `.iso` is recognized
  in upper and lower case.
- `sacd_vfs.h`: `DST_LOOKAHEAD_FRAMES` is gone, and `SACD_VFS_MAX_PATH` is larger.
- `sacd.h`: `SACD_MAX_DST_SIZE` is larger. Buffers for frames need this size.
- `decoder.h`: `dst_decoder_decode()` takes its input as `const`.

### Added

- `sacd_vfs.h`: `sacd_vfs_file_pread()` reads at a position without a seek. Tags can be changed with
  `sacd_vfs_file_write()`, `sacd_vfs_file_truncate()` and `sacd_vfs_file_flush()`, and
  `sacd_vfs_refresh()` notices a changed image.
- `sacd_overlay_truncate()`, `sacd_genre_string()` and `sa_same_file()`.
- A guide to libsacdvfs in `docs/LIBSACDVFS.md`.

### Faster

- DST decoding uses SIMD on every x86-64 processor and on ARM, and is several times faster.

### Fixed

- **Network players:** `dsdctl` and Nexus Forge crashed on Windows when connecting to a player, and
  rejected valid replies.
- **sacd-vfs:** Roon and other music servers saw every track as changed on every scan.
- **sacd-vfs on Windows:** the program did not start, because it could not find WinFsp.
- **DST:** valid frames with long codes were silent, as was the rest of a track after one damaged frame.
- **Damaged files:** broken SACD images, DSDIFF, DSF and XML files could crash programs or make them hang.
- **Conversion:** write errors are reported, and outputs get all audio of a track.
- **Extraction:** `dsdctl extract` no longer destroys an existing image when it fails.
- **WAV on Windows:** files were closed twice.
- **Nexus Forge:** cancelling, or closing a dialog during an extraction, could crash the program.
