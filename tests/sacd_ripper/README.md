# The original daemon of SACD Ripper

`sacd_ripper_daemon` is the server that runs on a PS3, built as a program for this computer. It serves an image
file, so that tests can check our network client against the real thing.

```bash
sacd_ripper_daemon disc.iso      # Prints its address, 127.0.0.1:<port>, and runs until it is killed
```

- `upstream/`: the files it needs from [SACD Ripper](https://github.com/sacd-ripper/sacd-ripper), commit
  6354ea2, not changed.
- `daemon.c`: starts the listener of `upstream/src/server.c`, with the image instead of the disc in the drive
  and any free port of this computer instead of port 2002 of the network.
- `ps3/`: stand-ins for the headers of the PS3 toolchain. Threads become POSIX threads.

It is only built with `BUILD_TESTS` and `BUILD_PS3DRIVE`, not on Windows, and is never installed.

Nothing decrypts here: the original does that with the PS3's hardware, and an image is not encrypted.

## Licence

This folder is licensed under the **GPL, version 2 or later** (`upstream/COPYING`), other than the rest of
DSD-Nexus. It is a program of its own: do not link its code into a library or program of DSD-Nexus.
