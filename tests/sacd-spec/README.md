# Test images of sacd-spec

`images.tar.xz` has synthetic SACD images from the `corpus/images` folder of
[sacd-spec](https://github.com/dsd-toolbox/sacd-spec) by the dsd-toolbox project. They contain no music and
are in the public domain (CC0 1.0, see `LICENSE`). The files are not changed.

Used by `tests/test_spec_images.c`. CTest unpacks them before that test and removes them after it:

```bash
ctest --test-dir build -R test_spec_images --output-on-failure
```

## What is checked

| Images | Check |
|---|---|
| The table `s_audio` in the test: DSD and DST, 2, 5 and 6 channels, sectors of 2048, 2054 and 2064 bytes | The audio of each channel has the SHA-256 checksum that `manifest.json` of sacd-spec publishes, in converted and in virtual files, and through the daemon of SACD Ripper |
| `charset-1` to `charset-7` | A text in every character set is that of the manifest |
| All, most of them damaged on purpose | They are read or refused without a crash or an endless loop |

## Differences from real discs

- **Order of the tables:** the images have the tables of an area in another order than real discs, so libsacd
  refuses them. `spec_image_order_tables()` in `tests/spec_images.c` puts them in the order of real discs in
  memory. The damaged images are tested in both orders.
- **DST frames with several segments** are not supported; libdst makes them silent. The checksums of tracks
  that have them are left out.

## Images that are left out

- `dsd-*` of the category *valid*: they store plain DSD in packets of any size. Real discs have three frames in
  14 or 16 sectors.
- `dst-features-*` other than `2ch-6ch`, `dst-invalid-frames-5ch` and `-6ch`, `dst-oversized-frames` and
  `audio-mch-random`: large, and much like images that are included.
- `recovery-*` and `rewrite-*`: for programs that repair or change images.
