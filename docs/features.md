# Features

What the applications offer their users. The libraries have documents of their own:
`LIBDSDPIPE.md` and `LIBSACDVFS.md`.

## Nexus Forge

Desktop program that converts SACD images, DSF and DSDIFF files, and copies discs to ISO files.

### Adding files

*File > Add Files*, dropping files or folders on the list, or file names on the command line open
one window for all files.

- Folders are searched for DSD files, including the folders inside.
- Files are read in the background. A file that cannot be read stays in the list with the reason,
  and is skipped.
- The output formats, their options, the naming and the output folder apply to all files. They start
  with the settings of *File > Options*.
- The area (stereo or multichannel) and the tracks are chosen for each file. Only the areas that the
  disc has can be chosen.
- **Add to Queue** is available when nothing is missing; the line at the bottom says what is. That
  line also shows the expected size of the output. With FLAC this is an upper limit.

### Disc information

| Of | Shown, if the source has it |
|---|---|
| Album | Title, artist, label, release date, catalogue number, genre, position in a set, copyright, hybrid disc, size |
| Area | Channels, DSD rate, how far DST compressed the audio, number of tracks, playing time |
| Track | Title, performer, composer (tooltip), playing time, ISRC |

### Queue

- Tasks are converted from top to bottom. Drag a task to give it another place.
- A failed task does not hold up the others. One notification at the end tells how many tasks
  finished and failed.
- **Retry** converts the selected tasks again, **Retry Failed** all failed ones.
- **Stop** ends the running conversion and puts its task back in the queue.
- A running task cannot be changed or removed.
- Double-click a task to change its settings, or to open the album folder of a finished one.
- The status bar shows the progress and the remaining time of the whole queue.
- The queue is not kept when the program closes.

### Details panel

Below the queue; *View > Details Panel* hides it. It follows the selected task, or the running one
when nothing is selected.

| Task | Shows |
|---|---|
| Queued | Disc information and output settings |
| Converting | Track, progress of the track and the album, speed, amount read per second, elapsed and remaining time, and the steps below |
| Finished | Duration, average speed, size and folder of the output |
| Failed | The reason |

For each step of a conversion the panel shows its part of the time, and how fast it would be on its
own, in times real time:

| Step | Meaning |
|---|---|
| Waiting for the source | Reading from the disk or network. A large part means that the source is the limit. |
| DST decoding | Decompressing the audio of the SACD |
| DSD to PCM | Converting for WAV and FLAC |
| Writing ..., FLAC encoding | One for each output |

### Extract SACD

*File > Extract SACD* copies a disc from a PS3 drive, a network player or another image to an ISO
file. The window does not block the queue.

- **Connect** shows the disc information and suggests a file name from the artist and title.
  **Start** does the same first if there is no file name yet.
- The copy shows its current and average speed, and the elapsed and remaining time.
- It does not start if the disk has too little free space. An existing file stays as it is until the
  copy is complete.
- Afterwards the copy can be added to the queue.
- The last sources that worked are remembered.
- **Authenticate Drive** and **Pair Drive** are for a PS3 drive that is connected to the computer.
