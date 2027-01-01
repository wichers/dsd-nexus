# DSD Nexus

Play SACD images straight from your music player, without converting them. Or convert them, and other DSD
music, to DSF, DSDIFF, WAV and FLAC. For Windows, macOS and Linux.

**[Download](https://github.com/wichers/dsd-nexus/releases/latest)** ·
[Installation guide](docs/installation.md) ·
[Features](docs/features.md) ·
[Changelog](CHANGELOG.md) ·
[Website](https://wichers.github.io/dsd-nexus/)

| Application | Use it to |
|---|---|
| [sacd-vfs](#sacd-vfs) | Play SACD images in Roon or any other player that reads DSF, without converting them |
| [Nexus Forge](#nexus-forge) | Play, convert and copy discs in a window |
| [dsdctl](#dsdctl) | Convert, copy and inspect on the command line |
| [ps3drive-tool](#ps3drive-tool) | Prepare a PS3 Blu-ray drive for reading SACDs |

## sacd-vfs

Shows every SACD image in a folder as a folder of DSF files. Point Roon, another music server or any player
that reads DSF at it, and press play.

![Three SACD images, opened through sacd-vfs in a music player](docs/images/sacd-vfs.png)

- **Nothing to convert:** the tracks are made while your player reads them, and take no disk space.
- **The images stay as they are.** Tags can be edited in your usual tag editor; the changes are kept in a
  small file next to the image.
- **Stereo and multichannel:** each disc shows both areas, or only the one you want.
- **Always there:** on Linux it can [run as a service](docs/installation.md#sacd-vfs-as-a-service), for
  example on a music server.

```bash
sacd-vfs /media/sacd /mnt/sacd      # Linux and macOS
sacd-vfs D:\SACD S:                 # Windows
```

```
/media/sacd                      /mnt/sacd
└── Evening Light.iso     →      └── Evening Light
                                     └── Evening Light
                                         ├── Stereo
                                         │   ├── 01. Evening Light.dsf
                                         │   └── 02. Paper Boats.dsf
                                         └── Multi-channel
                                             └── …
```

It needs WinFsp on Windows and macFUSE on macOS. It is tested on Linux and Windows, but not yet on macOS;
[reports](https://github.com/wichers/dsd-nexus/issues) are welcome.

## Nexus Forge

The desktop application. Open your discs, listen to them, and convert the tracks you want.

![An album in Nexus Forge, with its tracks and the player](docs/images/nexus-forge.png)

- **Plays** SACD images, DSF and DSDIFF without a gap, in stereo and multichannel. A DAC that supports it gets the DSD
  [without conversion](docs/features.md#dsd-without-conversion).
- **Converts** them to **DSF, DSDIFF, WAV and FLAC**, to several of them at once, also when they are compressed with DST.
- **Shows what is on a disc:** cover, titles, performers, label, catalogue number, ISRC and playing times.
- **Copies a disc** from a PS3 Blu-ray drive or a network player to an ISO file. You can listen to it and convert it while it
  is copied.

### The queue

Convert one disc or a whole folder. The queue shows how fast each step goes, and how long it still takes.

![The queue of Nexus Forge, with the progress of the running conversion](docs/images/nexus-forge-queue.png)

The [guide](docs/features.md#nexus-forge) describes everything it can do.

## dsdctl

```bash
dsdctl info album.iso                                         # What is on the disc
dsdctl convert --flac -q high album.iso ./output              # To FLAC
dsdctl convert --dsf --wav -a multichannel album.iso ./output # Two formats at once
dsdctl extract -n 192.168.1.100:2002 -o album.iso             # Copy a disc from a network player
```

`dsdctl convert --help` lists all options.

## ps3drive-tool

Finds a PS3 Blu-ray drive that is connected to the computer, authenticates with it and pairs it, so that
Nexus Forge and `dsdctl` can read SACDs with it. For Windows and Linux.

```bash
ps3drive-tool detect
ps3drive-tool info /dev/sr0
```

`pair` and `fw` write to the drive and can damage it. Read `ps3drive-tool --help` first.

## For developers

The applications are built on C libraries that you can use in your own software. Link against `libdsd` and
include the headers of the library you need, such as `<libsacd/sacd.h>`.

| Start here | For |
|---|---|
| [docs/LIBDSDPIPE.md](docs/LIBDSDPIPE.md) | Converting SACD, DSDIFF and DSF to one or more formats |
| [docs/LIBSACDVFS.md](docs/LIBSACDVFS.md) | Reading the tracks of an SACD image as DSF files, for example in a player |
| [examples/](examples) | Small programs that use the libraries |
| [docs/building.md](docs/building.md) | Building from source, making packages, and a list of the libraries |
| [docs/architecture.md](docs/architecture.md) | How the parts work inside |

## License

All components are licensed under LGPL-2.1, except for Nexus Forge -- see [LICENSE](LICENSE) for details.

Nexus Forge is licensed under the GPL and was originally derived from [MystiQ](https://github.com/swl-x/MystiQ).

Its playback is based on [QtAVPlayer](https://github.com/valbok/QtAVPlayer), which has the
[MIT license](extras/nexus-forge/LICENSE.QtAVPlayer).

## Support my work
Thank you for thinking about supporting my work.

<a href="https://www.buymeacoffee.com/wichers"><img src="https://cdn.buymeacoffee.com/buttons/v2/default-orange.png" alt="Buy Me a Coffee" height="48"></a>
