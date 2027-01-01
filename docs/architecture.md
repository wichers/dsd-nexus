# Architecture

Internals of the libraries in `libs/` and the applications in `extras/`. Subsystems with their own design documents:
`LIBDSDPIPE.md` and `LIBSACDVFS.md`.

## Nexus Forge

| Folder | Holds |
|---|---|
| `pipeline/` | Everything that works on discs and audio, without windows |
| `player/` | Playing discs and files, without windows |
| `ui/` | Windows and widgets |
| `services/` | Notifications, the log file, and numbers as text |
| `icons/` | The program icon: `nexus-forge.svg`, `nexus-forge-small.svg` for small sizes, and the files that `make-icons.py` makes from them |
| `icons/lucide/` | The icons of [Lucide](https://lucide.dev) that the window uses, unchanged |

### Session

`Session` owns the parts below and connects them. They do not know each other, and work without a window.

| Part | Responsibility |
|---|---|
| `DiscLibrary` | Model of the open discs: finds and reads them, and keeps the chosen areas and tracks. Loose files of one album become one `Album`. |
| `DiscPlayer` | Makes the playlist of `Player` from one area of an album |
| `SoundDevices` | The choice of audio device and DSD output |
| `DiscCopier` | The copy of a disc; one at a time |
| `ConversionQueue` | Model of the tasks, which it converts one after another |

- An `Album` is identified by its ID, and a `ConversionTask` too. Rows change when others are closed or moved.
- A drive can have another disc since a task was added. `ConversionTask::converts()` compares the source and its contents.
- A file that joins an album can change the rows of its tracks. `DiscPlayer::track()` finds the one that plays by its path.
- **A disc is needed for something else:** before `DiscLibrary` or `ConversionQueue` uses a drive or server, it emits
  `sourceNeeded()`, and `DiscPlayer::stopUsing()` closes it. `Session::copyAlbum()` does the same.
- **A copy takes the place of its disc:** when `DiscCopier::started()` hands over the `DiscCopy`, `DiscLibrary::useCopy()`
  changes the path of the album, and with it that of new tasks and of the playlist. `DiscLibrary::endCopy()` goes back to the
  disc if the copy failed.

### Window

`MainWindow` connects the session with the parts of the window. Pages own their actions and add them to its menus.

| Class | Shows |
|---|---|
| `Sidebar` | The library, and the queue and copy. `EntryLooks` decides what an entry says. |
| `DiscsPage` | The selected albums: an `AlbumPage` or a `SelectionPage`, with the `ConvertStrip` and `CopyStrip` below. Carries out what can be done with them. |
| `QueuePage` | The tasks, with `TaskDetails` of one of them |
| `PlayerBar` | The player |
| `OutputDialog` | `OutputOptionsWidget`, the only place that shows output options, with the `NameFields` for the masks. `OutputSettings` stores them. |

- **Icons:** `Icons::icon()` draws an SVG file in a colour of the palette at the moment it is painted, so that a change between
  light and dark needs no other icons. Add new files of Lucide to `resources.qrc`.
- **Colours** come from the palette, or from `toneColor()` for states such as failed. There are no style sheets.
- **Style:** the one of the system. On Windows, and where Fusion is the system's choice, it is `FusionStyle`, whose check boxes
  can also be seen in dark colours.
- Without PS3 drive support (`SACD_NO_PS3DRIVE`), *Open Disc* is not there.

### Threads

- The window never opens a source. `DsdConverter` runs a `DsdWorker`, `DiscCopier` an `ExtractWorker`, `OpenDiscDialog`
  a `Ps3DriveWorker`, and `DiscLibrary` reads with two thread pools of one thread: one for files and one for discs, so
  that a server that does not answer does not hold up files.
- Workers send values, not pointers: `DiscInfo`, `ConversionProgress`, `DsdPipeParameters`.
- `cancel()` of a worker only sets a flag. The end always arrives as a `finished()` signal, so
  stopping does not block the window. Destructors do wait for the thread.
- Each call of `ExtractWorker` opens and closes its own connection. The PS3 server cannot handle two.
- `DiscSource::Claim` lets one thread at a time use a drive or server. `DiscInfo::read()`, `DsdWorker`,
  `ExtractWorker` and `Ps3DriveWorker` hold one as long as they have the source open, and the decoder one with
  `Use::Listening`. A claim for work waits a moment until the player has let go; one for listening never waits.
- `DiscCopy` holds a [copy that can be converted](#libsacd-converting-a-disc-while-it-is-copied). The
  `ExtractWorker`, the `Album`, the playlist and every task that was added during the copy share it, so it lives
  until the last of them is gone. Tasks keep it after the copy has ended, to know whether that failed.

### Data

| Type | Responsibility |
|---|---|
| `AlbumFolder` | The output folder that the tasks of an album share, one for each area if its mask has `%area%`. The first task decides its name. Files of a completed task are never replaced. |
| `DiscInfo` | What a source contains; read once and then passed along with the task |
| `DiscSource` | Tells drives and servers from files, opens them, and remembers the last ones |
| `AudioProblems` | Tracks of a finished task that are damaged or too loud |
| `DsdPipeParameters` | All choices for one task, and what follows from them such as the output size |
| `OutputSettings` | Saves the output part of these. `migrate()` upgrades the settings of older versions, called by `main()` before anything reads them. |
| `ProgressStats` | Turns the counters of `dsdpipe_progress_t` into speeds, shares and remaining time |

### Playback

`Decoder` reads PCM or DSD through the [playback functions of libdsdpipe](LIBDSDPIPE.md#playback) into the `AudioQueue`.
`DeviceOutput` lets a `QAudioSink` take PCM from there, and a `DsdDevice` DSD.

| Thread | Does |
|---|---|
| Window | `Player` holds the playlist and the state. It never opens a file. |
| Decoder | Keeps the queue filled, and goes to the next item without a gap |
| Sound | Reads the queue. It never waits: without samples it gets silence, and the position stands still. |
| DSD device | Belongs to the backend or the driver. Reads the queue in the same way. |

- **Streams:** every seek, change of track and change of device starts a stream with a new number. Signals and samples
  with an older number are ignored, so nobody has to wait for the decoder to stop.
- **Waiting reads:** a read of a disc that is still being copied can wait for long. `Player` therefore calls
  `Decoder::interrupt()` for every new stream and at a stop. The decoder then uses the same open source again.
- **Other sources:** a `PlaylistItem` with a `Source::Opener` is not opened by its path. The opener also hands over an
  owner, for example of the copy. It is released after the pipe that reads from it.
- **Position:** `AudioQueue` remembers which item was at which byte. What is audible is what the device has read, less
  `AudioQueue::setLatency()`. The end of the list is found in the same way.
- **Format:** one stream has one `StreamFormat`. `Decoder` takes DSD if `OutputCapabilities` has the rate and the
  channels of the source, and PCM otherwise. An item that needs another one gets a stream of its own when
  everything before it was heard (`Decoder::finished()`).
- `Channels` is the only place that knows the speakers of the channels.
- `main()` turns off the media backend of Qt Multimedia, because that loads FFmpeg. `QAudioSink` does not need it. The
  installers leave it out.

### DSD outputs

`DsdBackend` is the interface of a system to its devices: list them, ask one what it can play, and make a `DsdDevice`.

| Backend | File | Interface |
|---|---|---|
| `alsaBackend` | `alsadevice.cpp`, `devicereservation.cpp` | ALSA `hw` devices; D-Bus `org.freedesktop.ReserveDevice1` to get them from a sound server |
| `asioBackend` | `asiodevice.cpp`, `asiodriver.h` | ASIO drivers in `HKLM\SOFTWARE\ASIO` |
| `wasapiBackend` | `wasapidevice.cpp` | WASAPI, exclusive and event-driven |
| `coreAudioBackend` | `coreaudiodevice.cpp` | Core Audio HAL with hog mode |

- **`DsdFeed`** is the only place that knows how devices want DSD (`DsdLayout`): bit order, byte order, and DoP with its
  markers. Backends only choose a layout and pass on buffers.
- **Silence** in DSD is the byte of `StreamFormat::silence()`; zeros are full scale. A pause, a gap and a seek keep sending
  silence, with the DoP markers, so that the DAC stays in DSD mode. `DeviceOutput` therefore keeps the device
  open between streams of the same format, until `AudioOutput::close()`.
- **Channels:** `Channels::route()` connects the channels of the source with the speakers that the device reports.
- `asiodriver.h` declares the binary interface of ASIO itself. The SDK of Steinberg is under GPLv3 or a licence of its
  own.
- What a device can play is asked once for each choice in the menu, because the device has to be free for that.
  `DsdSupport` has the rates for stereo and for more channels apart, because some devices have fewer for the latter.
- **Reset:** a `DsdDevice` that cannot go on with its driver calls `onReset`. `DeviceOutput` then makes a new one for the
  same stream, later and on its own thread, because the call can come from inside the driver. A device that asks for it
  again and again right after it was opened counts as broken.
- **Settings:** `SoundDevices` has the choice of device and DSD output for both menus. It keeps the chosen `DsdOutputInfo` in
  the `QSettings` of the program, with `DsdBackend::name`.

### Tests

`extras/nexus-forge/tests/` uses Qt Test and is built if Qt has that component. The tests link the
object library of the program, use discs from `tests/iso_builder.c`, and run without a screen
(`QT_QPA_PLATFORM=offscreen`). `fixtures.h` gives each test its own settings, so those of the user
are not touched. `FakeOutput` in `fakeoutput.h` takes the place of the sound device, and the test decides how much it plays.
`Fixtures::HeldCopy` is a copy of a disc that waits until the test lets it go on.

- `test_mainwindow` uses the program as a user does, from dropping files on the window to the converted files.
- `test_discsource` reads, plays, copies and converts a disc from the original server, if that can be
  [built](#libsacd-discs-on-a-network-server).
- `test_audiooutput` runs `DeviceOutput` with a backend of its own.
- `test_alsa` (Linux) plays through the `file` plugin of ALSA into a pipe and compares the bytes that a DAC would get.
- `test_asio` (Windows) registers a driver of its own, which plays when the test says so.
- WASAPI and Core Audio have no test without a device.

## Log file

`libs/libsautil/log_file.c` writes the messages of `sa_log()` to a file, next to the console or the callback of
`sa_log_set_callback()`. The level of `sa_log_set_level()` does not apply to it.

- **Opened by the programs only:** `cli_open_log()` in `dsdctl` and `AppLog::open()` in Nexus Forge call
  `sa_log_open_file()`. The libraries never open it.
- **What the libraries add for it** has `SA_LOG_VERBOSE`, which the console leaves out by default: which source is
  opened, the start and end of a conversion, and those of a copy.
- **What a program shows itself** goes to `sa_log_file_only()`: `cli_error()`, `cli_warning()`, `AppLog::error()` and the
  messages of Qt. With `sa_log()` the user would see it twice.
- **A message is one line** and is flushed at once, so the file is complete up to a crash.

The [disc log](LIBDSDPIPE.md#results-and-disc-log) is something else: it belongs to one album and is made from results,
not from messages.

## libsacd: converting a disc while it is copied

`sacd_copy.c` copies a disc on a thread of its own. `sacd_copy_open_input()` gives a conversion a
`sacd_input_t` that reads the image so far; several can be open.

- **Image:** it is `<name>.part` until the copy is complete. A copy that fails or is cancelled removes it and
  leaves an existing image alone.
- **Order:** the disc is copied from the first sector to the last, but the tables of contents of both areas
  are read ahead and kept in memory. Without them a conversion could only start after the stereo area.
- **Waiting:** a read of sectors that are not copied yet waits for them. It ends with
  `SACD_INPUT_ERR_LOST` if the copy ends without them, and the input cannot be used any more. It ends with
  `SACD_INPUT_ERR_INTERRUPTED` if the callback of `sacd_input_set_interrupt()` says so; later reads work
  again. libdsdpipe uses the callback for `dsdpipe_cancel()`, which may run in a signal handler and so
  cannot wake a thread. After `dsdpipe_reset()` the same source can be read on.
- **End:** the disc is closed, and the image renamed or removed, before `sacd_copy_wait()` reports the end.
- **Afterwards:** the image is open only while an input is, so that it can be moved. Close all inputs before
  `sacd_copy_destroy()`.

`tests/gated_input.c` is a disc in memory that holds back a part of its sectors until the test releases
them or lets them fail. Tests of the copy use it instead of delays.

## libsacd: discs on a network server

`sacd_input_network.c` is the client for the daemon of SACD Ripper on a PS3. The daemon serves one client at a
time, so closing the input waits until the daemon has hung up: it would end the connection of a client that
comes earlier.

Two daemons test it, on Linux only:

- `tests/sacd_ripper/` is the original one, built as a separate program. See its `README.md`, also for its
  licence.
- `tests/fake_daemon.c` can misbehave: short, wrong or missing replies and lost connections.
  `test_network_input.c` checks that it otherwise gives the same replies as the original, byte for byte.

## Test discs

- `tests/iso_builder.c` makes small discs in memory. Most tests use it.
- `tests/sadie/` has discs that the authoring software Sadie made of our Edit Masters. Its `README.md` tells how.
- `tests/sacd-spec/` has images from another project with published checksums of their audio. Its `README.md`
  says what is checked with them and what differs from real discs.

## libdst: DST decoding

| Module | Responsibility |
|---|---|
| `decoder.c` | Public single-frame decoder; the reference for every other path |
| `decoder_batch.c` | Public batch decoder: hands groups of frames to a thread pool |
| `dst_error.c` | Descriptions of the `DST_ERROR_*` codes, the only errors that libdst returns |
| `dst_group.c` | Splits one group between the lane decoder and the single-frame decoder |
| `frame_header.c` | Parses a compressed frame up to its arithmetic code; shared by both decoders |
| `dst_lanes.c` | Lane decoder: variant selection and frame eligibility |
| `dst_lanes_template.h` | Lane decoder: the algorithm, in terms of abstract vector operations |
| `dst_lanes_x86.h`, `dst_lanes_arm.h` | Those operations for each architecture |
| `dst_lanes_<variant>.c` | One compiled instance of the template per instruction set |

### Lane decoder

Within a DST frame every bit depends on the previous one, but frames do not depend on
each other. The lane decoder decodes one frame per SIMD lane, in lockstep. The header
comment of `dst_lanes_template.h` explains the arithmetic.

- Output is bit-identical to `dst_decoder_decode()`, also for damaged code.
- `dst_lanes_supports()` decides whether a frame's prediction filter and code fit the
  lane arithmetic. Others, uncompressed frames, frames with header errors and mono go
  through the single-frame decoder.
- A pass takes the same time however many lanes are in use. `dst_group_decode()` fills
  spare lanes with a copy of another frame, or decodes frames singly when too few are
  eligible (`LANE_PASS_COST`).

### Variants

| Variant | Runs on |
|---|---|
| `avx2` | x86 with AVX2; the only one with 256-bit vectors |
| `avx` | x86 with AVX; the `sse41` code in a denser encoding |
| `sse41` | x86 with SSE4.1 |
| `sse2` | Every x86-64 CPU, and 32-bit x86 with SSE2 |
| `neon` | 64-bit ARM, and 32-bit ARM with NEON |

- `dst_lanes_variant()` checks the CPU at run time, so one binary serves them all.
- 32-bit x86 needs GCC or Clang; MSVC builds for it have no lane decoder.
- Other architectures, big-endian ARM included, use the single-frame decoder only.
- `libs/libdst/CMakeLists.txt` sets the compiler flags of each variant's source file.
  Nothing outside those files may be compiled with them.

To add an architecture: write a header with the operations listed in
`dst_lanes_template.h`, add a variant source, and return it from `dst_lanes_variant()`.

### Batch decoding

- A job is one group of consecutive frames, as many as the variant has lanes. Batches
  that are a multiple of that size times the thread count use the CPU best; a batch
  smaller than one group per thread leaves threads idle.
- Group decoders are allocated on first use, one per concurrent job, and reused.
- Frames fail independently: a frame that cannot be decoded gets output size 0, and
  `dst_batch_decode()` returns an error after decoding the others.

### Tests

- `tests/test_dst_lanes.c` compares every variant the CPU supports with the known signal
  and, for damaged code, with the single-frame decoder.
- `tests/dst_encoder.c` produces the frames.
- To cover a variant the build machine lacks, run the test under a CPU emulator, such as
  `qemu-x86_64 -cpu phenom`, `qemu-i386 -cpu n270`, `qemu-aarch64` or `qemu-arm -cpu cortex-a9,neon=off,vfp-d32=off`.

## libdsdpcm: DSD-to-PCM conversion

| Module | Responsibility |
|---|---|
| `libs/libdsdpcm/src/dsdpcm_wrapper.cpp` | Public C API: checks arguments and rates |
| `libs/libdsdpcm/src/channel_workers.cpp` | Threads that convert the channels, on a thread pool of libsautil |
| `external/libdsdpcm/binding/` | Engine: separates the channels, converts them frame by frame and joins them |
| `dsdpcm_converter_<type>.h` | Chain of filters for a pair of rates |
| `dsdpcm_fir.h` | First filter: DSD to PCM, one table lookup per byte |
| `pcmpcm_fir.h` | Later filters: decimate, or resample by 160/147 or 80/147 for multiples of 48 kHz |
| `dsdpcm_simd.h` | Vector type and dot product for `pcmpcm_fir.h` |

- Each filter keeps the end of its input for the next frame, so frames join without a gap.
- A decoder has at most one thread per channel, among them the calling one. Several frames in one
  call wake the threads only once; `transform_dsd2pcm.c` passes a whole batch.
- `dsdpcm_simd.h` has versions for SSE2 and NEON and a general one. They use only what every
  processor of the architecture has, so there is no selection at run time. 32-bit ARM uses the general
  version for double precision, and for everything if the compiler does not target NEON.
- `tests/test_dsdpcm.c` checks that a tone keeps its level and stays undistorted at each output rate.

## Continuous integration

`.github/workflows/build.yml` builds, tests and packages every pull request and every push to
`main`. The packages are artifacts of the run.

| Job | Does |
|---|---|
| `linux` | Builds and tests on the oldest supported Debian and CentOS Stream, and makes the packages |
| `linux-packages` | Installs the packages in clean containers of each supported distribution, starts the programs and mounts a directory |
| `appimage` | Starts the AppImage on distributions without a package, old and new |
| `linux-x86` | Builds and tests for 32-bit x86, without making packages |
| `linux-arm32` | Compiles for 32-bit ARM on x64, without making packages; tests in QEMU, on a processor with NEON and one without |
| `sanitizers` | Tests with AddressSanitizer, which also finds memory leaks, and UndefinedBehaviorSanitizer. The Qt applications are not part of it. |
| `windows` | Builds and tests natively on x64 and Arm64, makes the installers and tests them |
| `macos` | Builds and tests a universal binary on Apple Silicon and makes the installer; builds and tests on Intel, because the DST lane decoder has separate code for it |
| `passed` | Succeeds when all of these did. A pull request to `main` requires it. |
| `release` | Tags only: creates a draft release with all packages |

- `QT_VERSION` is the Qt of Nexus Forge on Windows and macOS.
- The Linux jobs do not install the development packages of libraries that CMake can fetch, and set
  `FUSE_STATIC`. This builds the libraries in. Their versions differ between distributions and releases, so
  packages that depend on them install on one release only.
- CI does not mount anything on Windows and macOS. The installers are not signed.
- `packaging/windows/test-installer.ps1` tests the Windows installer: replacing an installation of the
  Qt Installer Framework, updating, installing for everyone and as a user without administrator
  rights, and uninstalling. It installs on the computer it runs on, so leave it to CI.
- To test Linux packages locally: `.github/scripts/test-linux-packages.sh debian:trixie <directory>`,
  or `.github/scripts/test-appimage.sh ubuntu:22.04 <file>`.

### Website

`website/` is the project page, https://wichers.github.io/dsd-nexus/. It is plain HTML and CSS without a build
step: open `index.html` in a browser to preview it. `.github/workflows/website.yml` publishes the folder to
GitHub Pages when it changes on `main`. The repository setting **Pages > Source** must be **GitHub Actions**.

### Making a release

1. Set the version in `project()` in `CMakeLists.txt`, in `packaging/linux/changelog` and in `packaging/arch/PKGBUILD`.
2. Push a tag that is exactly that version, without a prefix. The `release` job fails if they differ.
3. Check the draft on GitHub and publish it.
