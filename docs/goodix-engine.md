# Matching with Goodix's own algorithm on Linux

Open matchers can't match this sensor's 64×80 images well enough for login
(see [image-quality.md](image-quality.md)). The Windows driver can. Its matcher
lives in `GoodixEngineAdapter.dll` (Goodix "Milan", built for an SGX enclave
that AMD machines don't have, so it runs as plain user-mode code; see
[windows-matcher.md](windows-matcher.md)). This work runs that DLL on Linux.

**Nothing of Goodix's is shipped.** You copy the DLL and the sensor's
calibration (`goodix.dat`) from your own Windows partition with
`tools/linux/fetch-goodix-engine.sh`, which mounts it read-only.

## Pieces

| Piece | Where | What |
|---|---|---|
| PE loader | `linux/goodix-engine/peloader.c` | Maps the x64 DLL, applies relocations, binds imports to our functions, sets up a minimal TEB/PEB through `%gs` and static TLS. Memory is never writable and executable at once: the image is built in ordinary memory, then mapped from a memfd (code read+execute), so it runs under fprintd's `MemoryDenyWriteExecute`. |
| Windows API | `linux/goodix-engine/winapi.c` | The ~165 functions the DLL imports (CRT, threads, events, files, registry stubs), in the Windows x64 calling convention. Files are confined to the engine's directory. |
| Algorithm interface | `linux/goodix-engine/goodix_alg.h` | Our declarations of the exported algorithm calls (`preprocessor`, `enrolStartEx`, `enrolAddImage`, `identifyImage`, …), worked out from the code and the Windows driver's logs. |
| Helper | `linux/goodix-engine/gx-helper.c` | `goodix-engine-helper`, a separate process speaking a small length-prefixed protocol on stdin/stdout. fprintd never maps Goodix's code. |
| libfprint hook | the patch: `fpi-image-device.c/.h` | Image drivers may supply their own matcher (`ext_enroll_image`, `ext_identify_image`) instead of NBIS; their prints are `FPI_PRINT_RAW`. |
| Driver | the patch: `goodix52xd.c`, `goodix52xd-engine.c` | Sends each touch's raw frames to the helper; finger-lift detection from frame brightness; ignores false finger-detect triggers. |

## Facts that had to be right

- Sensor type 12 for `ppp_param_init` (64 rows × 80 columns).
- Our frames are dumped 64 wide × 80 tall; the engine wants them transposed.
  Transposed, our empty frame matches Windows' stored base frame at r = 0.988.
- `goodix.dat` records are `name[128 UTF-16] | u32 len | u32 crc | data`.
- Init order: `ppp_param_init(12)`, `preprocess_load_calidata(CaliData)`, then
  `preprocess_set_mode(1)` to use the base frame stored with the calibration.
- Capture DAC must match Windows'; at the wrong DAC the engine rejects frames.
- Enrolment: 16 touches; a touch overlapping the template by more than 85% is
  refused (later, only if it also repeats the previous touch), as Windows does.

## Results

- Offline (dataset of 105 touches, enrol from one session, probe another):
  66–80% of single genuine touches accepted, 0 of 198 impostor attempts
  accepted. Windows' decision threshold is the one certified for Windows Hello.
- Live, through libfprint: 6/6 genuine matches, 4/4 other-finger rejections.
- Installed, through fprintd: enrolment completes, `verify-match`.

## Setup

```bash
cd libfprint && makepkg -si                 # libfprint-git with the helper
sudo tools/linux/fetch-goodix-engine.sh     # DLL + goodix.dat into /var/lib/fprint/goodix-engine
fprintd-enroll && fprintd-verify
```

Prints from earlier versions (NBIS) can't be used: delete and re-enrol.

## Testing tools

- `tools/linux/live-engine-test.sh`: enrol and verify from the build tree, no install.
- `linux/goodix-engine/gxlab.c`: offline evaluation on captured touches.
- `linux/goodix-engine/engine-test.c`, `cali-test.c`: load the DLL, load calibration.
