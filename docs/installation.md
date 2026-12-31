# Installation

Download the file for your system from the [latest release](https://github.com/wichers/dsd-nexus/releases/latest).

| System | File |
|---|---|
| Windows 10 or 11, 64-bit | `dsd-nexus-<version>-win64-setup.exe` |
| Windows on Arm | `dsd-nexus-<version>-win-arm64-setup.exe` |
| macOS 13 or later, Intel and Apple Silicon | `dsd-nexus-<version>-macos-universal-setup.dmg` |
| Debian 12 or later, Ubuntu 24.04 or later | `.deb` files, `amd64` or `arm64` |
| Fedora, RHEL 9, Rocky Linux 9 and compatible | `.rpm` files, `x86_64` or `aarch64` |
| Other Linux desktops from 2022 or later | `nexus-forge-<version>-x86_64.AppImage` or `-aarch64.AppImage` |
| Arch Linux | [Build a package](building.md#building-the-arch-package) of `sacd-vfs` |

For other systems, [build it from source](building.md).

## Windows

1. Run the installer. It is not signed, so Windows may show "Windows protected your PC". Choose
   **More info**, then **Run anyway**.
2. Choose **Install for me only**, or for all users. Only the second needs administrator rights.
3. Choose the parts:

| Part | Contents |
|---|---|
| Nexus Forge and Nexus Player | Always installed |
| Command-Line Tools | `dsdctl`, `ps3drive-tool` and `sacd-vfs`, in the `bin` folder of the installation |
| Development Files | Headers and import library, for programmers |

`sacd-vfs` also needs [WinFsp](https://winfsp.dev/rel/).

### Updating

Run the new installer. It updates the existing installation in the same folder, for the same users and
with the same parts. Close the programs first. Settings stay as they are.

Version 0.3.1 and older are removed first. If they are in `Program Files`, Windows asks for administrator
rights. The installer stops if their folder has files of your own, because removing the old version would
delete them.

### Uninstalling

Use *Settings > Apps > Installed apps > DSD Nexus*.

### Without questions

```bat
dsd-nexus-<version>-win64-setup.exe /VERYSILENT /SUPPRESSMSGBOXES /CURRENTUSER
```

Use `/ALLUSERS` to install for everyone, and `/COMPONENTS=dsd_application` to leave the tools out. An
update needs neither. See the [other options](https://jrsoftware.org/ishelp/topic_setupcmdline.htm).

## macOS

1. Open the `.dmg` file and run the installer in it. It is not signed. If macOS refuses to open it, go to
   *System Settings > Privacy & Security* and choose **Open Anyway**.
2. Nexus Forge and Nexus Player appear in *Applications*. The command-line tools are in `/Applications/DSD Nexus/bin`.
   Finder hides that folder; *Go > Go to Folder* opens it.

- `sacd-vfs` also needs [macFUSE](https://macfuse.github.io/).
- PS3 drives do not work on macOS.
- To update or uninstall, first remove the old version with `maintenancetool` in
  `/Applications/DSD Nexus`.

## Linux

| `.deb` | `.rpm` | Contents |
|---|---|---|
| `nexus-forge` | `nexus-forge` | Desktop application for converting and copying |
| `nexus-player` | `nexus-player` | Desktop application for playing |
| `dsd-nexus-tools` | `dsd-nexus-tools` | `dsdctl` and `ps3drive-tool` |
| `libdsd` | `libdsd` | Shared library, needed by the other packages except `sacd-vfs` |
| `libdsd-dev` | `libdsd-devel` | C headers, for programmers |
| `sacd-vfs` | `sacd-vfs` | File system with a systemd service; needs none of the others |

Put the packages you want, and `libdsd`, in one directory. Then install them together. The same command
updates them.

**Debian and Ubuntu:**

```bash
sudo apt install ./*.deb
```

**Fedora:**

```bash
sudo dnf install ./*.rpm
```

**RHEL and compatible** (Qt 6 is in EPEL):

```bash
sudo dnf install epel-release
sudo dnf install ./*.rpm
```

### AppImage

One file with Nexus Forge, without Nexus Player, for Arch Linux, openSUSE and other distributions without a package. There is
nothing to install; to update, replace the file.

```bash
chmod +x nexus-forge-*.AppImage
./nexus-forge-*.AppImage
```

### sacd-vfs as a service

The service mounts the discs in a directory when the computer starts, for a music server for example. The
`.deb` package asks for the settings and starts the service.

| Setting in `/etc/sacd-vfs/sacd-vfs.conf` | Meaning |
|---|---|
| `SOURCE_DIR` | Directory with the SACD images |
| `MOUNT_DIR` | Directory in which they appear as folders |
| `RUN_USER` | User that the service runs as |
| `STEREO`, `MULTICHANNEL` | Areas of the discs to show, `yes` or `no` |

The file describes the other settings. After a change:

```bash
sudo systemctl enable --now sacd-vfs    # The first time
sudo systemctl restart sacd-vfs
```

On Debian and Ubuntu, `sudo dpkg-reconfigure sacd-vfs` asks the questions again.
