# Features

What the applications offer their users. The libraries have documents of their own:
`LIBDSDPIPE.md` and `LIBSACDVFS.md`.

## sacd-vfs

Shows the SACD images in a folder as folders of DSF files, for any program that reads DSF.
[LIBSACDVFS.md](LIBSACDVFS.md) describes the paths and files exactly.

- The tracks are made while they are read. Nothing is extracted or stored.
- Folders inside the source folder keep their place, and other files in it are shown unchanged.
- New, replaced and removed images show up without a restart.
- Titles, artists and other texts of the disc are in the tag of each track. Edits of a tag are saved in
  `<image>.xml` next to the image, so that folder must be writable. The image is never changed.
- The stereo or the multichannel area can be hidden. The only area of a disc is always shown.
- A damaged part of a disc plays as silence.
- `sacd-vfs --help` lists the options, and `sacd-vfs /help` on Windows. On Linux it can also
  [run as a service](installation.md#sacd-vfs-as-a-service).

## WAV and FLAC

Both programs convert DSD to PCM with the same settings, which are in *File > Output Settings* in Nexus Forge.

| Setting | `dsdctl convert` | Meaning |
|---|---|---|
| Bit depth | `--bits` | 16, 24 (default) or 32. A 32-bit WAV file has floating point samples; FLAC gets 24 bits instead. 16 bits have dither. |
| Quality | `--quality` | `high` converts with double precision and takes longer than `normal`. `fast` has fewer filter steps. |
| Sample rate | `--rate` | Without one it is 88.2 kHz for DSD64, twice that for DSD128, and so on. |
| Volume | `--volume` | Change in dB, from `DSDPIPE_PCM_MIN_VOLUME` to `DSDPIPE_PCM_MAX_VOLUME`. The default of +6 dB gives an SACD the level of a CD; 0 keeps the level of the source. |
| Subwoofer (LFE) | `--lfe` | Extra change for the subwoofer channel of a source with six channels, up to `DSDPIPE_PCM_MAX_LFE_VOLUME` in both directions. |
| Filter | `--filter` | A file with [your own low-pass filter](#your-own-filter). |
| ReplayGain | `--replaygain` | Write [ReplayGain values](#replaygain) into FLAC files. |

- **Too loud:** a disc that was made louder than the reference level can go above full scale at +6 dB. What
  is above it is cut off in 16-bit and 24-bit files. `dsdctl` warns about it, and the [disc log](#disc-log)
  shows the peak of every track, also in Nexus Forge. Lower the volume by the peak to avoid it.
- A track is the same whether it is converted alone or with the whole album, and tracks that follow each
  other play without a gap.
- A WAV file with more than two channels names the speaker of each channel.
- All settings except the bit depth, ReplayGain and the FLAC compression also apply to
  [WavPack with PCM](#wavpack).

### Your own filter

DSD has noise above the audible range, which the conversion has to filter out. Your own filter takes the
place of the built-in one, for example to keep more or less of the range above 20 kHz.

- It is a text file with one coefficient of a FIR filter per line. Lines that start with `#` are comments.
  The installable filters of the SACD plugin of foobar2000 have this format.
- The coefficients are for the sample rate of the source, which is 2822400 Hz for DSD64. With a sum of 1 the
  volume stays the same.
- The filter also reduces the sample rate. A line such as `# Decimation: 32` says how far, as a power of two
  from 8 to 1024. Without one it depends on the number of coefficients. If the output rate is still lower,
  built-in filters do the rest.
- Its limit should be below half of the output sample rate. Otherwise the noise above that comes back as
  audible noise.
- *High* quality calculates with double precision here too; *Fast* and *Normal* are the same.

### ReplayGain

Players use these values to play all tracks or all albums equally loud. The audio in the file does not change.

- FLAC files get `REPLAYGAIN_TRACK_GAIN` and `REPLAYGAIN_TRACK_PEAK`, and the same two for `ALBUM`. The
  reference is -18 LUFS (ReplayGain 2.0), measured as in ITU-R BS.1770 at the volume that you chose.
- The album values are only there if all tracks of a disc or an Edit Master are converted together. A DSF file
  is one track, so it gets track values only.
- They are written when the last track is done. If a conversion fails or is stopped, the files have none.
- Silent tracks, and those shorter than 0.4 seconds, have none either.
- Other files do not get any. Values in the tags of a DSF or DSDIFF source are copied to files with DSD, but
  not to files with PCM, which have another volume.

## WavPack

WavPack files (`.wv`) hold DSD as it is in the source, without conversion, in about half the space of a DSF
file. Choose *WavPack* in Nexus Forge, or `dsdctl convert --wavpack`. What the files contain is *WavPack audio*
under *More options*, or `--wavpack-audio`:

| Audio | `--wavpack-audio` | Contents |
|---|---|---|
| DSD | `dsd` (default) | The DSD of the source, bit for bit |
| DSD, faster | `dsd-fast` | The same in larger files, which take a player less work |
| 32-bit float PCM | `float` | The samples of a 32-bit WAV file, in a smaller file with tags. Nothing is cut off, however loud it is. |

- **The player has to support DSD in WavPack.** MPD and foobar2000 do. Others can play such a file as PCM, or not at all.
- All files have tags (APEv2) and the cover. *Write ID3 tags* does not apply to them.
- Files with PCM have no [ReplayGain values](#replaygain).
- DST is decoded first. A DSDIFF file with DST is a little smaller, but fewer players can play it.
- A run makes one kind of WavPack files, because all have the same extension.
- The programs cannot read WavPack files.

## Disc log

`dsdctl convert --disc-log` and *Write a disc log* in Nexus Forge write a `.log` file in the album
folder, next to the tracks. It tells for each track whether it is complete:

```
Nexus Forge 0.4.0, 2026-12-31 14:05
Source:   album.iso (SACD, stereo, DSD64, DST)
Album:    Artist - Title, TEST-0001
Output:   DSF, FLAC 24-bit
PCM:      88200 Hz, volume +6.0 dB

 Track  Length    Frames   Result
 01     04:12.40  18930    complete; peak -0.32 dB
 02     05:03.12  22734    3 frames silent, cannot be read: 01:14.20; 118 samples too loud; peak +0.74 dB
 03     03:58.00  17850    12 frames silent, cannot be decoded: 00:10.05, 02:31.44; peak -1.05 dB

Result: finished, 2 of 3 tracks with silent spots, 1 of 3 tracks too loud
```

- A frame is 1/75 second. The times are the places in the track where a silent spot starts; after the
  first few only their number is given.
- The peak is there if there are PCM files. 0 dB is full scale. The line *PCM* also names a change of
  the subwoofer channel and your own filter.
- The log is also written when a conversion fails or is stopped. Tracks are then *incomplete* or *not
  converted*.
- It has the file name of the source, but no folder and no network address.
- With **Keep DST compression** and no other output, nothing decodes the audio. Damage inside a frame is
  not noticed then, and the log says so.
- Copying a disc to an ISO file makes no disc log: a copy is complete, or there is no file.

## Log file

For bug reports: what a program did, with date and time, down to messages that are not shown otherwise.

| Program | File |
|---|---|
| `dsdctl convert` and `extract` | The one of `--log <file>`. New messages are added at the end. |
| Nexus Forge | `nexus-forge.log` in the folder of the settings; *Help > Open Log File* shows it. If it is larger than 1 MB at the start of the program, it becomes `nexus-forge.old.log`. |

It contains paths of files and addresses of servers, so look through it before you share it.

## Names of folders and files

A mask is text with variables. `%albumartist%/%album% (%year%)` makes a folder for the artist, and a folder such as
`Title (2004)` in it. In Nexus Forge the masks are in *Output Settings*, where each has an example, and buttons that add a
variable at the cursor.

| Mask | `dsdctl convert` | Standard |
|---|---|---|
| Album folder | `--album-format <mask>` | `%albumartist% - %album%` |
| Track names | `--track-format <mask>` | `%track% - %artist% - %title%` |
| Edit Master, which also names the CUE sheet, the XML file and the disc log | `--em-format <mask>` | `%albumartist% - %album%` |

| Variable | Value | In |
|---|---|---|
| `%albumartist%`, `%album%` | Artist and title of the album | All masks |
| `%year%` | Year of the tags; for an SACD, of the date on the disc | All masks |
| `%catalog%`, `%genre%`, `%publisher%` | Catalogue number, genre, publisher | All masks |
| `%disc%` | Number of the disc in a set. Empty for an album of one disc. | All masks |
| `%area%` | `Stereo` or `Multi-channel`. Empty for mono. | All masks |
| `%track%`, `%totaltracks%` | Track number, with two digits, and the number of tracks | Track names |
| `%title%`, `%artist%`, `%composer%`, `%lyricist%`, `%isrc%` | Texts of the track. Without a performer, `%artist%` is the artist of the album. | Track names |

- **Empty variables:** a folder, a pair of brackets, or a piece between ` - ` with nothing but empty variables is left out.
  `%album% (%year%)` is just the title if there is no year.
- **Folders:** `/` or `\` makes a folder in a folder, only in the mask of the album folder. In a title, these and other characters
  that a file name cannot have become `_`.
- **`%track%`** has to be in the mask for tracks, so that tracks with the same title do not replace each other.
- **Several artists:** only the first one is used. The same goes for composers and lyricists.
- **Disc of a set:** its album folder and Edit Master get an addition such as ` (disc 1-2)`, unless the mask has `%disc%`. For
  one folder for all discs, use a mask such as `%albumartist% - %album%/Disc %disc%`.
- **Both areas:** they go to the folders `Stereo` and `Multi-channel` in the album folder, unless its mask has `%area%`.
- **Folder that exists:** the album folder gets a number, such as `Artist/Title (1)`. The folders above it are shared.
- Long texts are shortened. A percent sign that belongs to no variable is ordinary text.
- `dsdctl` also takes `number`, `title` (number and title) and `artist` (the standard) as `--track-format`. Put a mask in quotes.
  In a Windows batch file, write `%%` for each `%`.

## Nexus Forge

Desktop program that plays and converts SACD images (`.iso`), DSF and DSDIFF files (`.dsf`, `.dff`, `.dsdiff`), and copies
discs to ISO files. It also handles files that are compressed with DST.

| Part of the window | Shows |
|---|---|
| Sidebar | The discs that are open, each with its state. Below them the queue, and the copy of a disc while there is one. |
| Page | The selected disc, a list if several are selected, or the [queue](#queue) |
| Line below the page | How the selected discs are converted, the expected size, and the buttons for it |
| Player | What is played, its position, the volume and the sound device |

The colours follow the system, light or dark.

### Opening discs

- *File > Open Files* or *Open Folder*, dropping files or folders anywhere on the window, or file names on the command line.
  Folders inside a folder are searched too.
- Loose DSF and DSDIFF files become one album if they are in the same folder and their tags have the same album title.
- Files are read in the background. A file that cannot be read stays in the sidebar; its page has the reason and **Try Again**.
- Tags of an SACD image that were edited through `sacd-vfs` are shown and used.
- **Close** (Del) takes a disc out of the sidebar. It changes no files, and tasks in the queue go on. The list of discs is not
  kept when the program closes.

| Of | Shown, if the source has it |
|---|---|
| Album | Cover, title, artist, label, release date, catalogue number, genre, position in a set, copyright, hybrid disc, size |
| Area | Channels, DSD rate, how far DST compressed the audio, number of tracks, playing time; in a tooltip if the disc has both areas |
| Track | Title, performer, playing time, and in a tooltip the composer and ISRC |

The cover is the one in the tags, or else an image next to the source: with the name of the source, `cover` or `folder`, as
`.jpg`, `.jpeg` or `.png`.

### Discs in a drive or on a server

*File > Open Disc* opens the disc in a PS3 drive or on a network player. It can be played, converted and
[copied](#copying-a-disc). `dsdctl convert` accepts the same sources. This does not work on macOS.

| Source | Example |
|---|---|
| Network player | `192.168.1.100:2002`; the port is needed |
| PS3 drive | `D:` on Windows, `/dev/sr0` on Linux |

- The last sources that worked are remembered.
- **Authenticate Drive** and **Pair Drive** are for a PS3 drive that is connected to the computer.
- Leave the disc in until its tasks have finished. A task converts the disc that is there when it starts, also with
  **Retry**. After a change of the disc, open the source again.
- A drive or player does one thing at a time. Converting and copying go before listening: they stop the player, and the disc
  cannot be played until they are done. While a conversion or a copy uses a disc, it is not read again, and another task
  that needs it fails; **Retry** it afterwards.

### Listening

- **Double-click** a track, or press Enter, to play it. Tracks follow each other without a gap, with the pauses of the disc.
  Whether a track is ticked makes no difference.
- **Stereo** and **Multichannel** choose the area of a disc that has both. The same track goes on at the same place. With
  **Both**, a track plays from the area in its row.
- Playing goes on while other discs are opened, and while the queue runs.
- The button at the right of the player has *Audio Device* and *DSD Output*. *System Default* follows the setting of the system.

| Key | Does |
|---|---|
| Ctrl+P | Play or pause |
| Ctrl+Left, Ctrl+Right | Previous or next track. *Previous* first goes back to the start of the track. |
| Ctrl+O, Ctrl+Q | Open files, quit |
| F5 | Start the queue |
| Del | Close the disc, or remove the selected task |

On a Mac, use Cmd instead of Ctrl.

#### Sound

- Unless a *DSD Output* is chosen, the audio is converted to PCM as 32-bit floating point, with the same conversion and the
  default volume of a [WAV file](#wav-and-flac). The *Output Settings* do not change what you hear.
- The sample rate is the one that the system prefers for the device, or else another rate of the device that the file
  can be converted to. The player shows it.
- Multichannel audio is mixed down to stereo if the device has fewer speakers than the disc has channels. The player
  says so. The mix leaves out the bass effects channel, and is softer so that loud passages are not cut off.
- Damaged parts of a file are silent.
- The volume and the audio device are not kept when the program closes. The *DSD Output* is, also while the DAC is switched off.

#### DSD without conversion

*DSD Output* lists the outputs that can take DSD as it is on the disc. The list is made each time the menu opens.
*Convert to PCM* is the default.

| System | Interface | Native DSD | DoP |
|---|---|---|---|
| Linux | ALSA | Yes, if the driver of the device has a DSD format | Yes |
| Windows | ASIO driver of the DAC | Yes | Yes |
| Windows | WASAPI, exclusive mode | No | Yes |
| macOS | Core Audio, hog mode | No | Yes |

- **Native DSD** sends the bits as they are. **DoP** (DSD over PCM) packs them in 24-bit PCM samples, for DACs and systems
  without native DSD. A DAC that supports DoP plays the same bits.
- **DoP needs a DAC that supports it.** The computer cannot find that out, so every device with a high enough sample
  rate is in the list, such as HDMI outputs. A device without DoP plays soft noise.
- **ASIO:** all installed drivers are listed. Whether one can play DSD shows when it plays. After a change in the control
  panel of the driver, such as another buffer size, the sound stops for a moment and goes on at the same place.
- **WASAPI** needs *Allow applications to take exclusive control of this device* in the sound settings of Windows. A
  device without it stays in the list, and a message tells so when it plays.
- DSD64 to DSD512 are supported, as far as the device has the rate: DoP needs 176.4 kHz for DSD64, and twice that for
  each step up.
- **A file that the output cannot play is converted to PCM** and goes to the *Audio Device*, for example when its DSD rate
  is too high or the file has more channels than the DAC can play at that rate. The player shows how a file plays:
  *DSD64 (native)*, *DSD64 (DoP)* or a sample rate in kHz.
- **The volume has no effect**, because any change would need a conversion. Use the volume of the DAC or amplifier.
- **Nothing else can use the device** while a file plays or is paused. *Stop* gives it back. On Linux, PipeWire,
  PulseAudio and JACK are asked to let go of it.

### Converting

- Tick the tracks to convert. The box above them ticks all tracks, or none.
- **Convert** adds the selected discs to the queue and starts it. **Add to Queue** only adds them.
- Several discs at once: open or select them together (Ctrl or Shift, *Edit > Select All Discs*). The ones that cannot be read
  are left out, and the ticks and areas of each disc stay as they are.
- The line next to the buttons says what is missing, or how large the output becomes. With FLAC and WavPack that is an upper limit,
  and the pauses are not counted.
- If a disc is already in the queue and is not converted yet, the program asks what to do.

#### Output settings

*Change* next to the formats, or *File > Output Settings*, has the formats, their options, the names and the output folder. They
apply to everything that is converted from then on. Tasks in the queue keep the settings that they have; select them on the
queue page to change those.

- **Album folder**, **Track names** and **Edit Master** are [masks with variables](#names-of-folders-and-files). The example
  below each of them is the selected disc, or the first of the selected tasks. An empty field is the standard mask. A mistake is
  shown at the bottom, and has to be corrected before *OK*.
- **Keep pauses between tracks** adds the pause after a track to its end.
- **No padding between DSF tracks** is for players that click between tracks. The last milliseconds of
  a track move to the start of the next one. The last track, and one whose next track is not chosen,
  stay as they are.
- The tags are **ID3v2.3**, because some players and converters cannot read ID3v2.4. A few texts that
  only ID3v2.4 has, such as the mood, are left out, and an original release date becomes a year. Choose
  *ID3v2.4* next to *Write ID3 tags*, or `dsdctl convert --id3-version 2.4`, to keep them. The files in
  `sacd-vfs` always have ID3v2.4 tags.
- **Write a disc log** makes a [text file](#disc-log) in the album folder.
- WAV files get no cover.
- **Discs with both areas** says which area such a disc starts with when it is opened.

#### Album folder

Each album gets a new folder in the output folder, with a [name that is made from its tags](#names-of-folders-and-files). If the
name is taken, a number follows it, such as `Artist - Title (1)`. This is also the case for an album that is converted again.

| Case | Folder of the files |
|---|---|
| Both areas | `Stereo` and `Multi-channel` in one album folder, each with its own CUE sheet, XML file and disc log. With `%area%` in the mask of the album folder, each area has its own album folder. |
| Discs of a set | One album folder for each disc |
| One area, or a disc that has only one | The album folder itself |
| Loose files of an album | One album folder for all. Each has its own CUE sheet, XML file and disc log, with the name of the track |

- A DSF file, or a DSDIFF file with one track, keeps the track number of its tag, in Nexus Forge and `dsdctl`. Without one it
  is track 1.
- Loose files that would get the same name, such as their Edit Masters, go to different album folders.
- After **Retry**, a file that failed goes to the folder with the others.

#### Both areas of a disc

**Both** adds a task for each area. `dsdctl convert --area both` converts one after the other.

- `--tracks` of `dsdctl` applies to both areas. In Nexus Forge the tracks are chosen for each area.
- If one area fails, the other is still converted. `dsdctl` then ends with an error status.

### Queue

- Tasks are converted from top to bottom. Drag a task to give it another place.
- A failed task does not hold up the others. One notification at the end tells how many tasks
  finished, failed, have silent spots and are too loud.
- **Finished, silent spots** means that a part of the source is damaged. That part is silent in the
  output, and everything behind it keeps its place.
- **Finished, too loud** means that peaks were cut off in a FLAC file, or in a WAV file of 16 or 24 bits.
  The details tell how much lower the volume has to be.
- **Retry** converts the selected tasks again, **Retry Failed** all failed ones.
- **Stop** ends the running conversion and puts its task back in the queue. A copy of its disc goes on.
- A task whose disc is still being copied is as fast as the copy, and says so. If the copy fails or is
  cancelled, the task fails, also with **Retry**: copy the disc and add it again.
- A task fails if the network connection to its source is lost.
- A running task cannot be changed or removed. If a task starts while its settings are open, a message tells that it keeps the
  settings that it had.
- **Remove Task** (Del) removes the tasks that are selected.
- Double-click a task to change its settings, or to open the album folder of a finished one.
- The sidebar shows the progress and the remaining time of the whole queue.
- The queue is not kept when the program closes.

The details below the tasks follow the selected task. If none is selected, they show the running one.

| Task | Details |
|---|---|
| Queued | Its tracks, which can still be changed, and the output settings |
| Converting | Track, progress of the track and the album, speed, amount read per second, elapsed and remaining time, and the steps below |
| Finished | Duration, average speed, size and folder of the output, and the tracks with silent spots or that are too loud |
| Failed | The reason |

For each step of a conversion they show its part of the time, and how fast it would be on its own, in times real time. *View >
Steps of the Conversion* hides them.

| Step | Meaning |
|---|---|
| Waiting for the source | Reading from the disk or network. A large part means that the source is the limit. |
| DST decoding | Decompressing the audio of the SACD |
| DSD to PCM | Converting for WAV, FLAC and WavPack with PCM |
| Writing ..., FLAC encoding, WavPack encoding | One for each output |

### Copying a disc

**Copy to ISO** on the page of a disc from a drive or server makes an ISO file of it. *File > Copy to ISO File* also does
that for an SACD image.

- The file name is suggested from the artist and title. It always gets the extension `.iso`.
- The copy does not start if the disk has too little free space. An existing file stays as it is until the copy is complete.
- As soon as the copy has started, the disc can be played and converted from it. Before that part is copied, the player and the
  queue wait for it.
- When the copy is complete, the disc in the sidebar is the ISO file, and the drive is free. If the copy fails or is cancelled, it
  is the disc in the drive again.
- There is one copy at a time. It does not hold up the queue, apart from tasks that need the same drive.
