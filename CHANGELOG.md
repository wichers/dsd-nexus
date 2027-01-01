# Changelog

## Unreleased

### Added

- The names of folders and files can be made from variables, such as `%albumartist%/%album% (%year%)`. **Nexus Forge** has them
  in *Output Settings*, with an example of each name. **dsdctl** has `--album-format`, `--track-format` and `--em-format`; the
  short formats of `--track-format` still work.
- **libdsdpipe** makes these names, see `dsdpipe_make_name()`.
- **WavPack files** (`.wv`) with DSD as it is in the source, in about half the space of a DSF file, or with 32-bit floating point
  PCM. They have tags and the cover. Choose *WavPack* in **Nexus Forge**, or `--wavpack` and `--wavpack-audio` in **dsdctl**.
- **libdsdpipe** has `dsdpipe_add_sink_wavpack()`.

### Changed

- **Nexus Forge** and **dsdctl:** a disc of a set goes to the folder `Artist - Title (disc 1-2)`, without a folder `Disc 1` in
  it. With the mask `%albumartist% - %album%/Disc %disc%`, each disc has its folder in the folder of the album.
- **Nexus Forge:** the CUE sheet, the XML file and the disc log have the name of the Edit Master. If the album folder was *Title
  only*, they now have the artist too.
- **Nexus Forge** has a new program icon, which is also sharp in small sizes and on screens with a high resolution.

## 0.5.4

### Changed

- **Nexus Forge** has the licence of the rest of DSD-Nexus, LGPL 2.1 or later. Up to 0.5.3 it was under the GPL 3.0.

### Fixed

- **Nexus Forge:** the progress of the queue and of a copy in the sidebar is shown while it goes on. Before, it stood still
  until the mouse moved over it.
- **Nexus Forge:** on Windows, the playing track and the progress in the queue have the colour of the system instead of grey.
- **Nexus Forge:** with the dark colours of Windows, check boxes and radio buttons show whether they are chosen. Before, all of
  them were filled.

## 0.5.3

### Added

- **Nexus Forge** plays discs and files, with everything that Nexus Player could do, such as DSD without conversion. It also
  plays a disc that is in a PS3 drive or on a network player, and one that is still being copied.
- **Nexus Forge** shows the cover of an album.
- The tracks of a task that waits in the queue can still be changed.

### Changed

- **Nexus Forge** has a new window. The discs that you open stay in a list next to the page of the selected one, where its
  tracks can be heard, ticked and converted. There is no window for adding files any more: drop files anywhere, and choose
  **Convert** or **Add to Queue**. The queue has a page of its own.
- **Extract SACD** is now *File > Open Disc*, and then **Copy to ISO** on the page of the disc.
- *Output Settings* has all options of the conversion, and keeps them for the next discs.
- Loose DSF and DSDIFF files of an album are shown as one album, and converted into one folder. Before, each file got its own.
- The program asks before it adds a disc that is already in the queue.
- Nexus Forge follows the light or dark colours of the system, also while it runs, and has new icons. On macOS it has the
  controls of the system.
- The Linux package `nexus-forge` needs the library of Qt Multimedia. The AppImage contains it.

### Removed

- **Nexus Player** is no longer a program of its own. An update removes it.

### Fixed

- A DSF file, or a DSDIFF file with one track, keeps the track number of its tag in file names and tags of the output. Before,
  it became track 1. This applies to `dsdctl` and libdsdpipe too.
- **Nexus Forge:** the CUE sheet of an Edit Master has the right file name if albums are named after their title only.
- libsacd: a source of `sacd_copy_open_input()` can be read on after the function of `sacd_input_set_interrupt()` ended a
  wait. Before, every later read failed. With libdsdpipe, the source of a pipe works again after `dsdpipe_cancel()` and
  `dsdpipe_reset()`.

## 0.5.2

### Added

- **Nexus Player** remembers the *DSD Output*.

### Changed

- **Nexus Player** has the same icon as Nexus Forge.
- **Nexus Player** is built with the same parts of Qt as Nexus Forge. The installers are smaller, and the Linux packages
  need no QML modules.
- The Windows installers no longer contain `dxcompiler.dll` and `dxil.dll`, which no program used.

### Fixed

- **Nexus Player:** a multichannel file is converted to PCM if the DAC can play its DSD rate only in stereo. Before, it did
  not play.
- **Nexus Player:** a change in the control panel of an ASIO driver no longer ends playback.
- **Nexus Player:** sound devices for which Windows does not allow exclusive control are in the list of *DSD Output*, and a
  message tells what is wrong. Before, they were missing.
- **Nexus Player:** on macOS, *DSD Output* waits a moment after a change of the sample rate, so that a DAC that is silent
  then does not miss the start of a track. The playing time takes all delays of the device into account.
- **Nexus Forge** and the installer have their icon on macOS too.
- **Nexus Forge:** *Extract SACD* could say "Cancelled" for a complete ISO file, if *Cancel* was clicked at the moment
  the copy ended.

## 0.5.0

### Added

- **Nexus Player**, a new application that plays SACD images, DSF and DSDIFF files, in stereo and multichannel.
  *DSD Output* sends DSD to a DAC without conversion: native through ALSA and ASIO, and as DoP through ALSA, ASIO,
  WASAPI and Core Audio.
- libdsdpipe: `dsdpipe_play_start()` and the functions that go with it read a source as PCM from any position,
  for players. `dsdpipe_play_start_dsd()` does the same with DSD.

## 0.4.1

### Added

- **Nexus Forge:** *File > Add Disc* converts the disc in a PS3 drive or on a network player directly, without
  making an ISO file first.
- **Nexus Forge:** a finished task tells which tracks were too loud and cut off, and how much lower the volume
  has to be.
- libsacd: `sacd_get_source_type()` tells whether a path is a file, a drive or the address of a server.

### Fixed

- **dsdctl:** `dsdctl info` accepts the address of a PS3 server, such as `192.168.1.10:2002`, as its help says.
- **dsdctl:** `--version` named the wrong licence. It is LGPL 2.1 or later, as in the `LICENSE` file.

## 0.4.0

### Changed for programs that use the libraries

- libsacd: `sacd_get_sound_data()` and `sacd_get_supplementary_data()` return the new `SACD_SOURCE_LOST`
  instead of `SACD_IO_ERROR` when the network connection is gone, so that no other frame can be read either.
- libsacd: `sacd_copy_start()` copies a disc to an image on a thread. `sacd_copy_open_input()` and
  `sacd_init_input()` read the image while it is still being written.
- libdsdpipe: `dsdpipe_set_source_sacd_input()` converts such an image. A run fails with
  `DSDPIPE_ERROR_READ` when the source is gone; the rest of the track became silence before.
- libdsdpipe: `dsdpipe_metadata_t` has new fields, `pause_seconds` and `picture`. Programs have to be
  compiled again.
- libdsdpipe: the metadata of an SACD image has the edited texts of its sidecar file (`Disc.iso.xml`).
- libdsdpipe: the times in a CUE sheet no longer come from `start_frame`, which is still the position on the
  disc.

### Changed

- **ID3v2.3 tags:** DSF, DSDIFF and ID3 files now get ID3v2.3 tags, because some players and converters cannot
  read ID3v2.4. For ID3v2.4, use `dsdctl convert --id3-version 2.4`, the choice next to *Write ID3 tags* in
  Nexus Forge, or `dsdpipe_set_id3_version()`. `sacd-vfs` still uses ID3v2.4.
- **Louder WAV and FLAC files:** the volume is raised by 6 dB, so that an SACD has the level of a CD. For the
  level of earlier versions, use `dsdctl convert --volume 0`, set *Volume* to 0 dB in *File > Options* of Nexus
  Forge, or call `dsdpipe_set_pcm_volume()`.

### Added

- **Volume:** `dsdctl convert --volume <dB>`, *Volume* in Nexus Forge and `dsdpipe_set_pcm_volume()` change the
  volume of WAV and FLAC files. The disc log shows the peak of each track and names those that are too loud.
- **ReplayGain:** `dsdctl convert --replaygain`, a choice in Nexus Forge and `dsdpipe_set_replaygain()` write
  the loudness of the tracks and the album into FLAC files, so that players can play everything equally loud.
- **Subwoofer channel:** `dsdctl convert --lfe <dB>`, *Subwoofer (LFE)* in Nexus Forge and
  `dsdpipe_set_pcm_lfe_volume()` make it up to 10 dB louder or quieter in WAV and FLAC files.
- **Own filters:** `dsdctl convert --filter <file>`, *Filter* in Nexus Forge and `dsdpipe_set_pcm_filter()`
  convert to WAV and FLAC with a low-pass filter from a file. It has the format of the filters for the SACD
  plugin of foobar2000.
- **Sample rates in Nexus Forge:** 44.1, 48, 96, 192 and 352.8 kHz can be chosen too.
- **Preferred area in Nexus Forge:** *File > Options* sets whether a disc with both areas starts with stereo,
  multichannel or both.
- **Both areas at once:** `dsdctl convert --area both`, and *Both* in Nexus Forge, also as *Preferred area*,
  convert stereo and multichannel into their own folders of one album folder.
- **Hybrid discs:** `dsdctl info` shows whether a disc also has a CD layer; `--json` has it as `hybrid`.
- **Area in the queue of Nexus Forge:** the *Tracks* column names the area if the disc has both.
- **Converting while copying:** a disc in a PS3 drive or on a network server can be converted while it is
  still being copied. `dsdctl convert --save-iso album.iso` does both. In Nexus Forge, *Add to Queue* in the
  extract window is available during the copy.
- **Network input:** `dsdctl convert` accepts the address of a PS3 server, such as `192.168.1.10:2002`.
- **Disc log:** `dsdctl convert --disc-log`, *Write a disc log* in Nexus Forge and `dsdpipe_set_disc_log()`
  write a text file next to the tracks that names the damaged and missing ones.
- **Log file:** `dsdctl convert --log <file>` and `dsdctl extract --log <file>` write all messages to a file.
  Nexus Forge always does; *Help > Open Log File* shows it. Other programs call `sa_log_open_file()` of
  libsautil.
- **Damaged tracks:** Nexus Forge shows which tracks of a finished task have silent spots.
  `dsdpipe_get_track_result()` tells the same to other programs.
- **Keep pauses:** `dsdctl convert --pauses`, *Keep pauses between tracks* in Nexus Forge and
  `dsdpipe_set_keep_pauses()` keep what is between two tracks, such as applause. It becomes the end of the
  track before it. In an Edit Master the track markers leave the pause out.
- **Edited tags:** converting an SACD image uses the tags that were edited through `sacd-vfs`, also for the
  names of files and folders. Nexus Forge shows the edited texts.
- **Cover art:** the cover in the tag of a DSF or DSDIFF file, in an edited tag or in an image file next to
  the source is written to DSF, DSDIFF, FLAC and ID3 files. `dsdpipe_metadata_set_picture()` sets another.
- **More texts:** text frames without a field of their own, such as the conductor, are copied to DSF, DSDIFF
  and ID3 files. Custom texts (`TXXX`) are copied to FLAC files too.
- **DSF without padding:** `dsdctl convert --dsf-nopad`, *No padding between DSF tracks* in Nexus Forge and
  `dsdpipe_set_dsf_no_padding()` avoid the clicks that some players make between tracks. The last
  milliseconds of a track move to the start of the next one instead of being filled up with zeros.

### Fixed

- **PS3 server:** opening the disc failed now and then right after it was closed, which `dsdctl` and Nexus
  Forge do several times for one album. The server ended the new connection instead of the old one.
- **Tags:** the day and month in an ID3v2.3 tag were lost; only the year was read.
- **CUE:** the times were positions on the disc. Next to an Edit Master they were wrong if the disc has
  pauses or if only some tracks were converted.
- **CUE:** without an Edit Master it named an audio file that does not exist. It now lists the file of each
  track; programs that use libdsdpipe call `dsdpipe_add_sink_cue_tracks()` for this.
- **Names of tracks in Nexus Forge:** the choice under *Track* had no effect, and files were always named
  "number - title". The default, "number - artist - title", is the same as in `dsdctl`. For the old names,
  choose *Number - Title* in *File > Options*.
- **WAV and FLAC:** the audio was up to 1 ms late, and the end of the last track was missing for as long. A
  track that was converted on its own also had a wrong start. It is now the same as when the whole album is
  converted.
- **ReplayGain values** in the tag of a DSF or DSDIFF file are no longer copied to FLAC files, which have
  another volume.
- **Quality "High":** it was the same as "Normal". It now converts with double precision, which takes longer.
- **WAV and FLAC with 16 or 24 bits:** samples were cut off instead of rounded, and 16-bit files had no
  dither, which distorts quiet passages.
- **WAV with more than two channels:** the file did not say which speaker a channel belongs to, so that
  players had to guess.
- **Edit Master:** Sadie and other SACD authoring software refused the file, because it had no Edited Master
  ID and two markers at the same time between tracks. It now follows the DSDIFF specification.
- **Edit Master:** a text in the tag of a track is no longer hidden by the same text in the tag of the album.

## 0.3.3

### Changed for programs that use the libraries

- libps3drive: the messages of `ps3drive_set_verbose()` go to the log of libsautil, so
  `sa_log_set_callback()` receives them. By default they still go to stderr.
- libps3drive: `ps3drive_open()` returns `PS3DRIVE_ERR_NOT_PS3_DRIVE` for a drive that is not a known PS3
  drive. The information and the type of the drive are available as soon as it is open.
- libsacd: `sacd_init()` returns `SACD_IO_ERROR` if the contents of an area cannot be read. The disc was
  opened as if it did not have that area.
- libsacd: `sacd_read_raw_sectors()` fails for an area with damaged contents on a PS3 drive, instead of
  returning sectors that are still encrypted.
- libsacdvfs: while there are unsaved tags, a context keeps the contents of an image that
  `sacd_vfs_refresh()` cannot read.
- libdsdpipe: a run fails with `DSDPIPE_ERROR_DST_DECODE` if no frame of a track can be decoded.
- libdst: the functions return the `DST_ERROR_*` codes of the new `libdst/dst_error.h` instead of the codes
  of FFmpeg. 0 is still success and errors are still negative.
- libsacd: after an error, `sacd_get_sound_data()` and `sacd_get_supplementary_data()` set the number of
  frames to 0, and `sacd_read_raw_sectors()` the number of sectors.
- libdsdiff: after `DSDIFF_ERROR_WRITE_FAILED`, a file being created cannot be completed any more. Trying
  again reported success for a file with a gap in its audio.
- libdsdiff: the functions for DSD data return an error for a DST file.
- libdsf: `dsf_read_metadata()` tells why a tag could not be loaded, instead of `DSF_ERROR_NO_METADATA`.
- libdsdpcm: unknown conversion types and damaged filter files are refused.
- libsacdvfs: the overlay lists an image that cannot be read, and returns `SACD_OVERLAY_ERROR_IO` for the
  paths in it. They did not exist before.
- libsacdvfs: `sacd_vfs_set_id3_overlay()` returns `SACD_VFS_ERROR_ACCESS` for a tag that is too large.
- libps3drive: `ps3drive_select_sacd_layer()` returns `PS3DRIVE_ERR_NOT_HYBRID` for a disc without a
  separate SACD layer, as documented, and an error if the layers cannot be read.
- libps3drive: `ps3drive_eject()` drops the key of the disc, so the next disc needs a new key exchange.
- libps3drive: `ps3drive_update_firmware()` refuses more than 16 MiB, returns `PS3DRIVE_ERR_TIMEOUT` after
  the time limit, and fails if the drive does not answer after the update.
- libdsdpipe: the texts of an ID3v2.2 tag have their ID3v2.3 names in the tag list, for example `TIT2`
  instead of `TT2`.

### Fixed

- **WAV files over 4 GiB:** the size in the file was wrong, so programs played only a part or refused it.
  They are now written as RF64.
- **DSDIFF with several tracks:** a track was lost if two tracks had the same number in their tags, because
  the second one replaced the file of the first.
- **DSDIFF with several tracks:** if a track or the album had no tag, the tags of the tracks after it
  moved to the wrong track.
- **FLAC:** titles and names that are not UTF-8 in the source were left out.
- A track of which nothing can be decoded was converted to silence, without an error.
- **SACD:** an area that could not be read was missing without an error. When copying a disc with damaged
  contents of an area from a PS3 drive, that area was still encrypted in the image.
- **PS3 drive:** `ps3drive-tool detect` reported every optical drive as a PS3 drive, and a firmware update
  was also sent to other drives. `ps3drive-tool info` did not show the type of the drive.
- **sacd-vfs:** a tag file that was cut off was overwritten with the tags before the cut. It is now set
  aside like other damaged tag files.
- **sacd-vfs:** tags that two programs saved for the same disc replaced each other.
- **sacd-vfs:** a disc image that could not be read for a moment disappeared from its folder.
- **SACD:** readable audio behind a large damaged part of a disc was lost.
- **Network player:** a signal to the program could end the connection.
- **DSF:** long titles and comments were left out of the tag.
- **DST:** if memory ran out for a moment, the rest of the audio became silence.
- **FLAC:** an error at the very end of writing a file, such as a full disk, was not reported.
- Titles and names that were lost because memory ran out were not reported.
- **PS3 drive:** when the drive returned less than was asked for, the missing part was filled with old data.
- A damaged ID3 tag in a DSF or DSDIFF file could crash the program.
- ID3 tags: UTF-16 text without a byte order mark is read, and empty UTF-16 text no longer shows as "ÿþ".
- ID3v2.2 tags: the publisher, copyright, ISRC, lyricist and arranger are read too.

## 0.3.2

### Added

- **Linux:** an AppImage of Nexus Forge, for distributions without a package.
- **Fedora:** the `.rpm` packages can be installed. `sacd-vfs` needed another version of libfuse.
- **Windows:** the installer can install for the current user only, without administrator rights.
- **Windows:** the installer updates an existing installation, and can make a desktop shortcut.

### Changed

- **Windows:** the installer includes the Visual C++ runtime.
- **Windows:** the options of the installer on the command line are those of Inno Setup.

### Faster

- DST decoding uses SIMD on 32-bit x86 processors too, such as those of older NASes. It is more than three
  times faster there.

## 0.3.1

### Changed for programs that use the libraries

- libdsdpcm: the audio comes out up to one output sample earlier than in builds with Intel IPP.

### Faster

- DSD-to-PCM conversion uses SIMD on every x86-64 processor and on ARM. Intel IPP and TBB are no longer
  used.

### Fixed

- **Conversion to 48 and 96 kHz:** the output was distorted in builds without Intel IPP.

## 0.3.0

Programs that read the progress of libdsdpipe have to be compiled again, because `dsdpipe_progress_t`
has more fields. Nothing was removed.

### Added

- **Linux:** packages for Nexus Forge, the command-line tools, the shared library and its headers, not
  only for `sacd-vfs`. They are made as `.deb` and `.rpm`.
- **Arm64:** packages for Linux and an installer for Windows on Arm.

- `dsdpipe.h`: the progress tells how much of all tracks is done, how much was read, and how much time
  goes to waiting for the source, DST decoding, PCM conversion and each output.
- `dsdpipe_set_pcm_sample_rate()` sets the sample rate of all PCM outputs.
- **Nexus Forge:** a panel below the queue shows the speed, the remaining time and how long each step
  of a conversion takes, and otherwise the disc information, the result or the reason of a failure.
- **Nexus Forge:** more disc information when adding files: label, copyright, catalogue number, genre,
  date, both areas with their compression, and performer and ISRC of each track.
- **Nexus Forge:** one window for adding several files or folders, with the expected output size.
- **Nexus Forge:** the window for copying a disc no longer blocks the queue. It shows the disc and
  suggests a file name before copying, and checks the free disk space.

### Changed

- **Nexus Forge:** a failed task no longer holds up the queue. "Retry All" is now "Retry Failed" and
  leaves finished tasks alone.
- **Nexus Forge:** "Open Output Folder" opens the folder of the album.

### Fixed

- **macOS:** the libraries did not compile, and a full disk was reported as a failed seek.
- The overall progress of a conversion counts the playing time of the tracks, not their number.
- **FLAC:** a chosen sample rate was ignored unless WAV was written too.
- **Nexus Forge:** tasks could not be put in another order by dragging them.
- `dsdctl` and Nexus Forge show the version of the release instead of 1.0.0.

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
