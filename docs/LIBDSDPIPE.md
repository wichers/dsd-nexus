# libdsdpipe - DSD Audio Pipeline Library

A simple, composable pipeline library for processing DSD audio from various sources to multiple output formats.

## Architecture Overview

```
+----------+     +------------+     +----------+
| Sources  | --> | Transforms | --> |  Sinks   |
+----------+     +------------+     +----------+
  - SACD ISO      - DST Decode       - DSF
  - DSDIFF        - DSD->PCM         - DSDIFF
  - DSF                              - DSDIFF Edit Master
                                     - WAV
                                     - FLAC
                                     - WavPack
```

## Key Design Principles

### 1. Pipeline Level Handles Track Selection

Track selection (`"1-3,5,7-9"`, `"all"`) is managed by the pipeline, not by sources or sinks.

- User calls `dsdpipe_select_tracks_str(pipe, "1-3,5")`
- Pipeline stores selection in `pipe->tracks`
- During `dsdpipe_run()`, pipeline iterates over selected tracks
- For each track, pipeline calls `source->seek_track(track_number)`

Sources and sinks only deal with individual track numbers - they don't parse or store track selections.

### 2. Sources Know Track Boundaries

Each source is responsible for:
- Knowing how many tracks exist (`get_track_count`)
- Seeking to a specific track (`seek_track`)
- Reading frames sequentially (`read_frame`)
- Returning `DSDPIPE_END_OF_TRACK` after the last frame. Data that ends early is a read error, not the end of a track

A frame is 1/75 second of audio. Only the last frame of a track may be shorter. A source returns an empty frame for one that is missing or damaged.

Track boundary information comes from the source's native format:
- **SACD**: Master TOC / Area TOC contains track start positions
- **DSDIFF**: `TRACK_START` markers begin a track. It ends at the next `TRACK_STOP` or `TRACK_START`, or at the end of the audio. Without markers the file is one track. A DST file without an index is read from the start to reach a later track
- **DSF**: Single track per file (track count = 1). The padding of the last block is not part of the track

### 3. Sinks Receive Track Notifications

Sinks are notified of track boundaries via callbacks:
- `track_start(ctx, track_number, metadata)` - Before first frame of track
- `write_frame(ctx, buffer)` - For each audio frame
- `track_end(ctx, track_number)` - After last frame of track

This allows sinks to:
- **Per-track mode**: Create new file for each track
- **Edit master mode**: Add markers at track boundaries, write to single file

### 4. Transforms Are Auto-Inserted

When a run starts, the pipeline chooses for each sink where it takes its data from, and creates only the transforms that needs:

| Sink | Input | Transforms |
|------|-------|------------|
| WAV, FLAC, WavPack with `DSDPIPE_WAVPACK_FLOAT` | PCM | DST decoder (DST source), DSD-to-PCM converter |
| DSDIFF with `write_dst`, DST source | DST frames as read | none |
| DSF, other DSDIFF, other WavPack | DSD | DST decoder (DST source) |
| Print, XML, CUE, ID3 | metadata only | none |

- The DST decoder supports 2822400 Hz only
- There is one PCM converter. Its rate is set with `dsdpipe_set_pcm_sample_rate()` or by the `sample_rate` of the WAV sinks, and is 1/32 of the DSD rate if both are 0. Asking for different rates makes the run fail with `DSDPIPE_ERROR_INVALID_ARG`
- The converter supports DSD rates of the 44.1 kHz family. Others fail with `DSDPIPE_ERROR_UNSUPPORTED`, see `dsdpcm_init()` for the exact limits
- The converter gets the frame in front of the track first and the one behind it last (`dsdpipe_frame_role_t`), or silence where there is none. That fills its filters and takes their delay out, so a track has the same samples alone as in an album, is in time, and joins the next one without a gap. No sink gets these frames, and they do not count in the progress or as damage
- `DSDPIPE_PCM_QUALITY_HIGH` converts with double precision, the others with single precision unless `dsdpipe_set_pcm_use_fp64()` asks for double. High takes longer
- `dsdpipe_set_pcm_volume()` changes the volume of all PCM sinks, by `DSDPIPE_PCM_DEFAULT_VOLUME` if it is not called. `peak` and `loud_samples` of the [result of a track](#results-and-disc-log) are measured after that, before samples are limited
- `dsdpipe_set_pcm_lfe_volume()` changes the LFE channel first. `dsdpipe_speaker_mask()` knows which channel that is
- `dsdpipe_set_pcm_filter()` reads a FIR filter from a file, which replaces the first filter of the converter (`DSDPCM_CONV_USER`). Without a decimation in the file, `dsdpipe_choose_decimation()` takes one that suits its length. The cutoff has to suit the output rate; nothing checks that
- `dsdpipe_set_replaygain()` measures the loudness of the PCM audio (`loudness.c`, ITU-R BS.1770 with blocks of 0.4 s and both gates). What is above 24 kHz does not count, because the noise of DSD would. After the last track, sinks with a `write_gains` operation get the values of all tracks, and those of the album if the run has all tracks of a source with more than one. The FLAC sink reserves padding for them (`FLAC_SINK_GAIN_PADDING`), so the audio does not have to move
- `pcm_samples.c` rounds samples to 24 bits, and to 16 bits with triangular dither. The dither starts the same way in every track, so a conversion can be repeated
- A WAV file with more than two channels names its speakers (`WAVE_FORMAT_EXTENSIBLE`, see `speaker_mask()`)
- A WAV file that would not fit in the 32-bit sizes of RIFF is written as RF64. The sink decides this from `duration_seconds` when the track starts, see `WAV_SINK_MAX_RIFF_AUDIO`

### 5. Multiple Simultaneous Sinks

A single pipeline can write to multiple sinks simultaneously:

```c
dsdpipe_add_sink_dsf(pipe, "output", true);                  // DSF with ID3
dsdpipe_add_sink_dsdiff(pipe, "output", false, true, true);  // Edit master
dsdpipe_add_sink_wav(pipe, "output", 24, 88200);             // 24-bit WAV
```

DST passthrough and decoded outputs can be combined in one run.

## Data Flow

```
dsdpipe_run():
    choose the input of each sink, create transforms and buffer pools
    open all sinks

    for each selected track:
        for each sink: track_start(track_number, metadata)

        reader thread:                      calling thread:
            source->seek_track()                while frames are left:
            while not end of track:                 take a batch of frames
                source->read_frame()    -->         decode DST
                queue the frame                     for every DSDPIPE_STEP_SIZE frames:
                                                        write to sinks that keep DST
                                                        write to DSD sinks
                                                        convert to PCM
                                                        write to PCM sinks
                                                        report progress, check for cancel
                                                write the end of the PCM audio

        for each sink: track_end(track_number)

    for each sink that has it: write_gains(), if ReplayGain is on
    for each sink: finalize()
    close all sinks, also after an error
    destroy transforms and buffer pools
```

`track_end()` and `finalize()` complete the output files, so their errors fail the run. After an error or a cancellation the sinks are closed and output files may be incomplete.

A batch is `DSDPIPE_STEP_SIZE` frames, or with a DST decoder `DST_FRAMES_PER_THREAD` frames for each of its threads, so that they decode in groups. Up to three batches are in memory at a time: queued, being decoded, and decoded.

A frame that is missing or damaged in an SACD image, empty in a DST file, or cannot be decoded, is replaced with silence. The audio behind it keeps its place, and a warning and the [result of the track](#results-and-disc-log) tell how many frames this concerns. A track without any readable frame fails the run.

A source that is gone is not damage: after a lost network connection, or a [copy](architecture.md#libsacd-converting-a-disc-while-it-is-copied) that failed or was cancelled, the run fails with `DSDPIPE_ERROR_READ`.

## Progress

The progress callback runs on the calling thread after every step. `dsdpipe_progress_t` is only valid during the call.

| Information | Fields |
|---|---|
| Position | `track_*`, `frames_*` for the current track, `all_frames_*` and `total_percent` for all selected tracks, weighted by playing time |
| Speed | `all_frames_done / frame_rate` seconds of audio were processed; `bytes_read` is their size in the source |
| Where the time goes | `activities`: waiting for the source, DST decoding, PCM conversion, and one entry for each audio sink |

- The activities run one after another on the calling thread, so their `busy_us` add up to nearly the whole run time. Reading overlaps with them; `DSDPIPE_ACTIVITY_SOURCE` only counts the time spent waiting for it
- Encoding is part of its sink: the entry of a FLAC sink is FLAC encoding and writing
- A DST batch is decoded before its first step is reported, so the frames of `DSDPIPE_ACTIVITY_DST_DECODE` are ahead of `all_frames_done`
- Sinks that only take metadata have no entry

## Playback

`dsdpipe_play_start()`, `dsdpipe_play_seek()`, `dsdpipe_play_read()` and `dsdpipe_play_stop()` give a player the
audio as PCM, from any position in a track (`play.c`). With `dsdpipe_play_start_dsd()` instead of the first one, it
is DSD without conversion.

- Playback is a run with one sink that keeps the samples in memory. `dsdpipe_play_read()` takes the place of the
  reader thread and does one step of `DSDPIPE_STEP_SIZE` frames, so decoding and conversion are those of
  `dsdpipe_run()`.
- The converter gets the frame in front of the position first, as at the start of a track. The samples are
  therefore the same as those of a 32-bit WAV file, wherever playback starts.
- Positions are whole frames. Sources find them with `seek_frame`.
- After the end of a track, seek to the start of the next one. The two join without a gap with
  `dsdpipe_set_keep_pauses()`.
- DSD has the byte order of a DSDIFF file: one byte for each channel in turn, with the first bit in the highest place.
  DST is decompressed. The PCM settings have no effect.
- Damaged frames are silent. Reading fails if nothing between the position and the end of the track was usable.
- Playback cannot be combined with sinks. The metadata has to be read before it starts.

## Buffer Management

Buffers use reference counting via `libsautil/buffer.h` (`sa_buffer_pool_t`). The pools are sized for one frame of the source format and of the PCM format:

```c
buffer = dsdpipe_buffer_alloc(pipe->dsd_pool);  // Get from pool
dsdpipe_buffer_unref(buffer);                   // Release (returns to pool automatically)
```

## Error Handling

- Functions return `DSDPIPE_OK` (0) on success, negative error codes on failure
- `dsdpipe_get_error_message(pipe)` returns detailed error string
- `dsdpipe_error_string(code)` converts error code to string

## Results and Disc Log

`dsdpipe_get_track_result()` tells after a run, also a failed one, how far each selected track came and how many of its frames are silent. The results stay until the next run or `dsdpipe_reset()`.

`dsdpipe_set_disc_log()` has `dsdpipe_run()` write them to a [text file](features.md#disc-log) when it ends, whatever its result is. If only the log cannot be written, the run fails with `DSDPIPE_ERROR_FILE_CREATE` or `DSDPIPE_ERROR_FILE_WRITE`; the audio is complete then.

- `reader_thread.c` counts the frames that cannot be read, `dsdpipe.c` those that cannot be decoded. Each has a `dsdpipe_damage_t` of its own in the `dsdpipe_track_log_t`, so the two threads share nothing.
- An unreadable DST frame becomes a valid silent frame, so it is not counted as undecodable too.
- A failed run is logged with `dsdpipe_error_string()`, because `dsdpipe_get_error_message()` can contain a path.

## Metadata

- All text in `dsdpipe_metadata_t` is UTF-8. Text of a DSDIFF file or tag that is not valid UTF-8 is taken as Latin-1
- The track number of a file with one track is that in its ID3 tag, or 1. File names and tags of the output have it too
- Tracks of a DSDIFF file with more tracks are numbered by their position. Track numbers in its ID3 tags are not used
- `start_frame` is the position in the source, `duration_*` the length as converted

### Edited tags of an SACD image

The SACD source reads the tags in `<image>.xml`, the [sidecar file](LIBSACDVFS.md#sidecar-files) of libsacdvfs. It never changes that file.

| Case | Result |
|---|---|
| Edited tag | Replaces all texts of the track, so a text that is not in the tag is empty |
| Removed tag, or a tag without texts | Texts of the disc |
| Album texts | Changed only if all tracks of the area are edited and have the same value |
| Track number and count, times, catalogue number | Always those of the disc |
| Damaged file or tag | A warning; the edits that can be read are used |

### Pictures

`picture` is the front cover: one JPEG, PNG or other image of at most `DSDPIPE_MAX_PICTURE_SIZE` bytes. Copies of the metadata share its data.

1. The tag of the track, then that of the album. A front cover comes before other pictures; links are skipped.
2. For a source that is a regular file, an image next to it: `<name of the source>`, `cover`, `Cover`, `folder` or `Folder`, with `.jpg`, `.jpeg` or `.png`. The contents must be JPEG or PNG. An unusable file gives a warning and the next one is tried.

| Output | Picture |
|---|---|
| DSF, DSDIFF, ID3 files | `APIC` frame |
| Edit Master | In the tag of the album; in that of a track only if it is another one |
| FLAC | `PICTURE` block |
| WavPack | `Cover Art (Front)` item of the APEv2 tag |
| WAV, XML, CUE, print | None |

## Names of Folders and Files

Names come from a mask, text with variables such as `%albumartist%/%album% (%year%)`. `dsdpipe_make_name()` in `dsdpipe.h`
describes the variables and rules.

```c
dsdpipe_metadata_t album = {0};
dsdpipe_format_t format;

dsdpipe_get_album_metadata(pipe, &album);
dsdpipe_get_source_format(pipe, &format);
char *folder = dsdpipe_make_name(DSDPIPE_NAME_ALBUM_FOLDER, "%albumartist%/%album% (%year%)", &album,
                                 dsdpipe_get_area_name(&format));
dsdpipe_metadata_free(&album);

dsdpipe_set_track_name_mask(pipe, "%track%. %title%");       // Files of the outputs that are added next
dsdpipe_set_edit_master_mask(pipe, "%album% [%catalog%]");
```

- The pipeline names the files with one track and the Edit Masters. The application makes the folder, and the paths of the CUE sheet, XML file and disc log
- `dsdpipe_check_name_mask()` tells what is wrong with a mask that a user typed. The other functions refuse such a mask
- `dsdpipe_get_name_variable()` lists the variables, for a menu or a help text
- The formats of `dsdpipe_set_track_filename_format()`, `dsdpipe_get_album_dir()` and `dsdpipe_get_album_path()` are fixed masks
- Every output copies the mask when it is added (`dsdpipe_sink_names_t`), and a CUE sheet has the same names as the files

## Edit Master

`dsdpipe_add_sink_dsdiff()` with `edit_master` writes an Edited Master of the DSDIFF 1.5 specification, chapter 4, which SACD authoring software such as Sadie can load.

| Chunk | Contents |
|---|---|
| `ABSS` | 0:00:00 |
| `EMID` | 16 hexadecimal digits, made from the texts of the album, the audio format and the markers. The same contents give the same ID |
| `MARK` | `ProgramStart` at 0, a `TrackStart` with the title for each track, and a `TrackStop` after the last one and before each kept pause |

- A track without a pause after it has no `TrackStop`: the specification forbids two markers at the same time.
- The time of a marker is one frame (1/75 s) late and its offset is minus one frame. The position is their sum. Sadie asks whether to go on with an "old" Edit Master if all offsets are 0.
- The specification only allows DSD64 and tracks of at least one second. Other input is written too, but authoring software may refuse it.

## Pauses

A pause is what lies between the end of a track and the start of the next one, on a disc or between the markers of a DSDIFF file. It is left out unless `dsdpipe_set_keep_pauses()` is on.

| | Pauses kept |
|---|---|
| Track | Ends with the pause after it, also if the next track is not selected |
| `duration_*`, progress | Include the pause; `pause_seconds` is its length |
| [Edit Master](#edit-master) | `TRACK_STOP` comes before the pause, so converting the file again can keep or drop it |
| CUE sheet | `INDEX 00` at the pause, `INDEX 01` at the track |
| Before the first track, after the last | Never kept |

The times in a CUE sheet are positions in a file with the selected tracks one after the other, as in an Edit Master. They are rounded to 1/75 s. A CUE sheet of `dsdpipe_add_sink_cue_tracks()` has a `FILE` line for each track instead: every track starts at 0 and a kept pause belongs to the file before it, so there is no `INDEX 00`.

## WavPack

`dsdpipe_add_sink_wavpack()` writes files with libwavpack (`sink_wavpack.c`). `dsdpipe_wavpack_audio_t` chooses between DSD, in the high or the fast mode of WavPack, and floating point PCM. `dsdpipe_has_wavpack_support()` tells whether the library was built with it.

- A WavPack sample of DSD is one byte with 8 DSD samples of a channel, the first one in the highest bit.
- The encoder uses a thread for each processor, up to `WAVPACK_SINK_MAX_WORKERS` besides the calling one. The size of a file, but not its audio, depends a little on the number.
- For mono and stereo the threads only share the work if they get several blocks at once, so the sink collects a block for each of them. With more channels, libwavpack uses at most one thread for each pair or single channel.
- The encoder starts with the first audio. `WavpackCloseFile()` can wait forever for threads that never got any. A track without audio becomes a file with only a tag, which players refuse.
- The length is written into the first block when the track ends.
- The texts are those of a FLAC file (`track_texts.c`), with the names that APEv2 has for them (`get_ape_name()`).
- Two sinks with the same path and names would write the same files, whatever audio they have.

## DSF Without Padding

The audio of a DSF file is a number of whole blocks (`DSF_BLOCK_SIZE_PER_CHANNEL`). Zeros fill the last one, which some players make audible as a click. `dsdpipe_set_dsf_no_padding()` avoids that for the DSF sinks that are added after it.

- Audio that does not fill the last block of a track moves to the start of the next one, so tracks start up to 12 ms early at DSD64. Joined together, the tracks have the same audio as with padding.
- Still padded: the last selected track, and a track if the one with the next number is not selected.
- `sink_dsf.c` keeps a file open after `track_end`, until the next track or the end of the run shows where the rest belongs. An error in completing it is an error of the next track.

## Thread Safety

- `dsdpipe_cancel(pipe)` can be called from any thread and from a signal handler
- A cancellation takes effect after the current step or DST batch and lasts until `dsdpipe_reset()`. Until then `dsdpipe_run()` returns `DSDPIPE_ERROR_CANCELLED`
- Progress callback can return non-zero to cancel
- All other functions must be called from one thread at a time. While a run is active, adding, clearing or resetting returns `DSDPIPE_ERROR_ALREADY_RUNNING`

## ID3 Tags

`src/id3_parser.c` reads tags with id3v2lib. The library gets an ID3v2.3 copy of the tag with only the text and comment frames whose sizes were checked, because it does not know ID3v2.2, unsynchronisation, compression or data lengths.

- ID3v2.2 frames are stored under their ID3v2.3 names.
- All four text encodings are converted to UTF-8. Text marked ISO-8859-1 that is valid UTF-8 is read as UTF-8, and the other way around.
- Damaged frames are skipped and do not fail the source.
- The texts of a track's tag come before those of the album's tag.
- `TXXX:Comment` is the track message if the tag has no `COMM`, because libsacdvfs stores it there.

- The date of an ID3v2.3 tag is `TYER` with `TDAT`; it replaces `TDRC` if a tag has both.

`src/id3_render.c` writes tags through `libs/libdsdid3`, which libsacdvfs shares. Text frames without a field in `dsdpipe_metadata_t` are copied, except those that ID3v2.4 dropped or that describe the old file (`s_dropped_keys`). FLAC and WavPack files get the `TXXX` ones under their own name (`track_texts.c`).

`dsdpipe_set_id3_version()` chooses the version for the DSF, DSDIFF and ID3 sinks that are added after it. `dsdpipe_id3_render()` always writes ID3v2.4, and so does libsacdvfs.

| | ID3v2.4 | ID3v2.3 (default) |
|---|---|---|
| Texts | UTF-8 | ISO-8859-1 if they are plain ASCII, otherwise UTF-16 with a byte order mark |
| Date | `TDRC` | `TYER`, and `TDAT` if day and month are known |
| Original date | `TDOR` | `TORY`, only the year |
| Frames that ID3v2.3 does not have (`s_v24_keys`) | Copied | Left out |
| Frames for sorting (`TSOA`, `TSOP`, `TSOT`) | Copied | Copied: not in the standard, but common |

## API Summary

```c
// Lifecycle
dsdpipe_t *dsdpipe_create(void);
void dsdpipe_destroy(dsdpipe_t *pipe);
int dsdpipe_reset(dsdpipe_t *pipe);

// Source
int dsdpipe_set_source_sacd(pipe, path, channel_type);
int dsdpipe_set_source_sacd_input(pipe, input, iso_path, channel_type);  // Takes over the input
int dsdpipe_set_source_dsdiff(pipe, path);
int dsdpipe_set_source_dsf(pipe, path);
int dsdpipe_set_keep_pauses(pipe, keep_pauses);

// Track Selection
int dsdpipe_select_tracks_str(pipe, "1-3,5,7-9");
int dsdpipe_select_all_tracks(pipe);

// Names, before adding the sinks
int dsdpipe_set_track_name_mask(pipe, mask);
int dsdpipe_set_track_filename_format(pipe, format);  // One of the fixed masks
int dsdpipe_set_edit_master_mask(pipe, mask);

// Sinks
int dsdpipe_set_dsf_no_padding(pipe, no_padding);     // before adding the sink
int dsdpipe_set_id3_version(pipe, version);           // 3 or 4, before adding the sink
int dsdpipe_add_sink_dsf(pipe, path, write_id3);
int dsdpipe_add_sink_dsdiff(pipe, path, write_dst, edit_master, write_id3);
int dsdpipe_add_sink_wav(pipe, path, bit_depth, sample_rate);
int dsdpipe_add_sink_flac(pipe, path, bit_depth, compression);
int dsdpipe_add_sink_wavpack(pipe, path, audio);     // DSD or floating point PCM
int dsdpipe_add_sink_print(pipe, path);              // NULL = stdout
int dsdpipe_add_sink_xml(pipe, path);
int dsdpipe_add_sink_cue(pipe, path, audio_filename);       // One file with all tracks
int dsdpipe_add_sink_cue_tracks(pipe, path, extension);     // One file per track

// PCM conversion
int dsdpipe_set_pcm_quality(pipe, quality);
int dsdpipe_set_pcm_sample_rate(pipe, sample_rate);   // 0 = automatic
int dsdpipe_set_pcm_volume(pipe, volume);             // In dB, 0 = as the source
int dsdpipe_set_pcm_lfe_volume(pipe, volume);         // In dB, on top of the volume
int dsdpipe_set_pcm_filter(pipe, path);               // NULL = built-in filters
int dsdpipe_set_replaygain(pipe, enable);             // FLAC only

// Execution
int dsdpipe_set_progress_callback(pipe, callback, userdata);
int dsdpipe_run(pipe);
void dsdpipe_cancel(pipe);
int dsdpipe_get_track_result(pipe, track_number, result);  // After a run
int dsdpipe_set_disc_log(pipe, path, program);        // NULL = none

// Playback, without sinks
int dsdpipe_play_start(pipe, format);                 // Receives the format of the samples
int dsdpipe_play_seek(pipe, track_number, frame);     // In units of 1/75 second
int dsdpipe_play_read(pipe, samples, size);           // Size 0 = end of the track
void dsdpipe_play_stop(pipe);

// Metadata
int dsdpipe_get_album_metadata(pipe, metadata);
int dsdpipe_get_track_metadata(pipe, track_number, metadata);
int dsdpipe_metadata_set_picture(metadata, mime_type, data, size);
void dsdpipe_metadata_free(metadata);

// Masks
char *dsdpipe_make_name(type, mask, metadata, area);  // Free with sa_free()
dsdpipe_mask_problem_t dsdpipe_check_name_mask(type, mask, variable, variable_size);
const char *dsdpipe_get_name_variable(index, track_only);
bool dsdpipe_mask_has_variable(mask, name);
const char *dsdpipe_get_area_name(format);
```

## Example Usage

```c
dsdpipe_t *pipe = dsdpipe_create();

// Configure source
dsdpipe_set_source_sacd(pipe, "album.iso", DSDPIPE_CHANNEL_STEREO);
dsdpipe_select_tracks_str(pipe, "1-5");

// Add outputs
dsdpipe_add_sink_dsf(pipe, "output/album", true);
dsdpipe_add_sink_dsdiff(pipe, "output/album", false, true, true);

// Run
dsdpipe_set_progress_callback(pipe, my_progress_handler, NULL);
int result = dsdpipe_run(pipe);

dsdpipe_destroy(pipe);
```

## File Structure

```
libs/libdsdpipe/
├── include/libdsdpipe/
│   ├── dsdpipe.h          # Public API
│   ├── metadata_tags.h     # Metadata tag storage
│   └── version.h           # Version macros
└── src/
    ├── dsdpipe.c          # Pipeline implementation
    ├── dsdpipe_internal.h # Internal structures
    ├── play.c             # Playback from any position
    ├── reader_thread.c     # Reads one track into the frame queue
    ├── frame_queue.c       # Bounded queue between reader and pipeline
    ├── track_select.c      # Track selection parsing
    ├── metadata.c          # Metadata utilities
    ├── metadata_tags.c     # Metadata tag storage
    ├── names.c             # Names of folders and files from masks
    ├── cover_file.c        # Cover in a file next to the source
    ├── disc_log.c          # Results of the tracks as a text file
    ├── id3_parser.c        # ID3v2 tag to metadata
    ├── id3_render.c        # Metadata to ID3v2 tag
    ├── source_sacd.c       # SACD ISO source
    ├── source_dsdiff.c     # DSDIFF source
    ├── source_dsf.c        # DSF source
    ├── sink_dsf.c          # DSF sink
    ├── sink_dsdiff.c       # DSDIFF sink (+ edit master)
    ├── pcm_samples.c       # Volume, rounding and channels of PCM
    ├── loudness.c          # Loudness for ReplayGain
    ├── wav_file.c          # Writes WAV files
    ├── sink_wav.c          # WAV sink
    ├── track_texts.c       # Texts for the tags of FLAC and WavPack
    ├── sink_flac.c         # FLAC sink
    ├── sink_wavpack.c      # WavPack sink
    ├── sink_print.c        # Text metadata sink
    ├── sink_xml.c          # XML metadata sink
    ├── sink_cuesheet.c     # CUE sheet sink
    ├── sink_id3.c          # ID3 tag file sink
    ├── transform_dst.c     # DST decoder wrapper
    └── transform_dsd2pcm.c # DSD-to-PCM wrapper
```
