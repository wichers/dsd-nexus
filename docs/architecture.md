# Architecture

Internals of the libraries in `libs/` and the applications in `extras/`. Subsystems with their own design documents:
`LIBDSDPIPE.md` and `LIBSACDVFS.md`.

## Nexus Forge

| Folder | Holds |
|---|---|
| `pipeline/` | Everything that works on discs and audio, without windows |
| `ui/` | Windows and widgets |
| `services/` | Constants, notifications, paths, and numbers as text |

### Threads

- The window never opens a source. `DsdConverter` runs a `DsdWorker`, `ExtractDialog` an
  `ExtractWorker` or `Ps3DriveWorker`, and `AddTaskDialog` reads with a thread pool of one thread.
- Workers send values, not pointers: `DiscInfo`, `ConversionProgress`, `DsdPipeParameters`.
- `cancel()` of a worker only sets a flag. The end always arrives as a `finished()` signal, so
  stopping does not block the window. Destructors do wait for the thread.
- Each call of `ExtractWorker` opens and closes its own connection. The PS3 server cannot handle two.

### Data

| Type | Responsibility |
|---|---|
| `DiscInfo` | What a source contains; read once and then passed along with the task |
| `DsdPipeParameters` | All choices for one task, and what follows from them such as the output size |
| `ProgressStats` | Turns the counters of `dsdpipe_progress_t` into speeds, shares and remaining time |
| `ConversionTask` | A task in the queue with its state; owned by `ConvertList` |

`OutputOptionsWidget` is the only place that shows output options and stores their defaults.
`MainWindow` connects the parts: any change in the queue ends in `MainWindow::refresh()`.

### Tests

`extras/nexus-forge/tests/` uses Qt Test and is built if Qt has that component. The tests link the
object library of the program, use discs from `tests/iso_builder.c`, and run without a screen
(`QT_QPA_PLATFORM=offscreen`). `fixtures.h` gives each test its own settings, so those of the user
are not touched.

## libdst: DST decoding

| Module | Responsibility |
|---|---|
| `decoder.c` | Public single-frame decoder; the reference for every other path |
| `decoder_batch.c` | Public batch decoder: hands groups of frames to a thread pool |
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
| `avx2` | x86-64 with AVX2; the only one with 256-bit vectors |
| `avx` | x86-64 with AVX; the `sse41` code in a denser encoding |
| `sse41` | x86-64 with SSE4.1 |
| `sse2` | Every x86-64 CPU |
| `neon` | 64-bit ARM, and 32-bit ARM with NEON |

- `dst_lanes_variant()` checks the CPU at run time, so one binary serves them all.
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
  `qemu-x86_64 -cpu phenom` or `qemu-aarch64`.
