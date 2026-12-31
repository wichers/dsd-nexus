# Test images made with Sadie

`images.tar.xz` has small discs that Sadie, a program for making SACDs, made of Edit Masters from `dsdctl`. They
show that Sadie accepts our Edit Masters, and that we can read discs from a program that is not ours. The audio
is the noise of `dst_test_signal()` in `tests/dst_encoder.c`, so they contain no music.

| Image | Stereo area | Multichannel area |
|---|---|---|
| `dsd-3-in-14.iso` | DSD, three frames in 14 sectors | None |
| `dsd-3-in-16-5ch.iso` | DSD, three frames in 16 sectors | DST, 5 channels |
| `dst-6ch.iso` | DST | DST, 6 channels |

- Every area has a track of 80 frames, a pause of 10 and a track of 76. Sadie refuses tracks of less than a second
  (75 frames).
- Frame *n* of an area is `dsf_expected_signal(channels, n % 7, …)`.
- The discs have no texts.

Used by `tests/test_sadie_images.c`:

```bash
ctest --test-dir build -R test_sadie_images --output-on-failure
```

To make such an image, build a disc with `tests/iso_builder.c`, convert each area with
`dsdctl convert --edit-master --pauses` (with `--dst` for a DST area), and load the files in Sadie.
