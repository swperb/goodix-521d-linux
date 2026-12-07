# Image quality on the GA503QR (findings, 2026-12-07)

The driver opens the TLS channel with the device key, captures frames, and
fprintd enrolls and verifies. What isn't solved yet is getting **reliable,
safe matches** from the images. Notes so far, from raw frames captured with
`GOODIX_DUMP_DIR` (tools in [tools/linux/](../tools/linux/)):

## Sensor and OTP

- Frames are 64 × 80, 12-bit (0–4095). Each capture takes 10 frames.
- This unit's OTP:
  `4e4e54544747000071718282b2b22a2a0808f8f8808000eeb0b4b27fa0b080b4ff2f0400989857570729312bacb4ae00…bdbd0000`
  It has the same layout as the second sample OTP in goodix-fp-dump: finger-detect
  values at bytes 41–43 (`29 31 2b`) and image DAC values at 44–46 (`ac b4 ae`).

## Bugs fixed in the 2021 driver

1. **Register `0x022c`** is written `05 03` before each image by the reference
   driver. The C code had `guint16 payload = {0x05, 0x03}`, which sends `0x0005`.
2. **Image calibration bytes.** The reference driver sends `a7 a1 a7 a3` for an
   OTP with `a1 a7 a3` at bytes 44–46, i.e. `otp[45], otp[44], otp[45], otp[46]`.
   The C code used `otp[26] + 6, otp[26], otp[45] + 6, otp[45]`.
   (`GOODIX_CALI=legacy` selects the old mapping, for comparison.)
3. Neither fix alone makes the ridges plain; see below.

## What the frames contain

| Capture | Mean / SD (default DAC) |
|---|---|
| No finger | ~3900 / 780: almost all clipped white |
| Finger | ~1150–1530 / 370–450 |

- Raising the DAC lowers the whole image: with no finger, +32 gives a usable
  mid-range frame (2325 / 621), but a finger then clips to black. No single
  DAC keeps both in range, so a plain "subtract the empty frame" doesn't work.
- Every finger capture, whichever finger, shares a large pattern: a dark
  vertical bar top-left and arcs on the right. It's absent from empty frames, so
  it's the shape of the contact (the power button pressing into the skin), not
  the sensor. Two touches correlate at ~0.95 because of it.
- **The ridges are there**, but small: the difference between two touches, or a
  band-pass filter (Gaussian σ 0.8 − σ 3) on a touch's averaged frames, shows
  them. How clearly varies a lot from touch to touch.
- Every frame has horizontal row striping, which survives the band-pass.

## Why this matters for security

A matcher fed these images unprocessed would see mostly the contact pattern,
which is the same for every finger, so **it could accept the wrong finger**.
libfprint's NBIS matcher found too few minutiae on most captures (dozens of
"retry" results) but did enroll and match once; that match isn't trusted until
other fingers are shown to be rejected.

**Don't enable fingerprint for sudo, polkit or the lock screen with this driver
yet.**

## Driver image pipeline (done)

The 2021 driver ran the 10 frames through libfprint's swipe-sensor assembler,
which is wrong for a press sensor. The patch replaces that with `build_image()`
in `goodix52xd.c`:

1. average frames 2–10 (frame 1 can be mid-press);
2. subtract a per-device background (16-bit 64×80 PGM,
   `/var/lib/fprint/goodixtls52xd-background.pgm`, or `GOODIX_BG`);
3. high-pass (minus a σ 3 Gaussian);
4. subtract each row's median (striping), then blur with σ 0.8;
5. crop 3 px, stretch between the 1st and 99th percentiles, scale by
   `GOODIX_SCALE` (default 1.4).

The output shows ridges clearly (`processed.pgm` when `GOODIX_DUMP_DIR` is set).

## Matching results (offline, 40 touches, 4 fingers)

Measured with [tools/linux/harness/](../tools/linux/harness/). It runs the
driver's exact pipeline and libfprint's own NBIS code over the saved touches.
[tools/linux/fp_eval_pipeline.py](../tools/linux/fp_eval_pipeline.py) scores
other matchers on the same images. Each finger was enrolled with 5 touches;
there were 20 genuine and 120 impostor attempts.

| Matcher | Result |
|---|---|
| libfprint NBIS (bozorth3), any scale 1.0–3.5, inverted or not | **~1 minutia per image**: nothing to match. The sensor covers only about 5.6 × 7 mm, which holds a handful of minutiae, and bozorth needs dozens. |
| Normalised cross-correlation, ±30° rotation | Best impostor 0.84–0.90, above most genuine scores |
| SIFT + RANSAC (rigid) | Best impostor 62 inliers; genuine median 31 |
| Either, with 10 enrollment touches instead of 5 | Still overlapping |

Thumbs separate cleanly from everything. Index and middle fingers don't:
over a 5.6 × 7 mm window their ridges are close to parallel stripes of the same
spacing, so after rotation and shift, different fingers line up.

**Background security note.** A background built from the enrolled finger's own
touches keeps that finger's ridges, because the touches overlap. Subtracting it
then stamps those ridges onto every probe, *including other fingers*, which
pushes impostor scores up. The background must never come from one finger's
enrollment. A mean over many touches of many fingers is safer but still
leaky. A no-finger calibration frame, as the goodix5xx driver uses, would be
right, but on this sensor at the capture DAC an empty frame clips white.

## Conclusion so far

With the current capture settings this sensor's images can't support a safe
match for index or middle fingers with NBIS, correlation or SIFT. **Fingerprint
sign-in stays disabled.** The images, not the matcher, are the limit: they are
low-contrast ridges on a large contact pattern with striping.

## What the Windows driver does (from its own logs)

Goodix's Windows driver keeps, in `C:\ProgramData\Goodix\`:

- `goodix.dat`, a calibration store
  ([tools/linux/goodix-dat.py](../tools/linux/goodix-dat.py) parses it) with
  records `Otp` (the same OTP our driver reads), `FdtBase` (finger-detect
  base), `NavBase`, `ImageBase` (a 80 × 64 16-bit no-finger frame, mean ~2100,
  unclipped) and `CaliData` (140 KB, format unknown);
- `wbdi-new.log` and `engineadapter-new.log` (UTF-16), trace logs that record
  every capture step with its DAC values.

From the logs, one Windows Hello touch is:

1. finger down → **one** image (cmd `0x20`) at DAC `b2 ac b4 ae` =
   `{otp[44]+6, otp[44], otp[45], otp[46]}`. Our driver sends
   `{otp[45], otp[44], otp[45], otp[46]}`, so only the first value differs
   (`b4` vs `b2`);
2. `press_mean` (1832 for a logged touch) drives a dynamic DAC adjustment: all
   four values +6 for the next touch (`b8 b2 ba b4`);
3. finger up → no-finger "base" images at 9-bit DACs (`0x12f 0x129 0x131
   0x12b`, then `0x122 0x11c 0x124 0x11e`), stored as `ImageBase`.

goodix-fp-dump's `driver_52xd.py`, recorded from the Windows driver, shows how
the base ("clear") frames are taken: register `0x022c` = `0a 03` (vs `05 03`
for a finger), payload byte 0 `0x01`/`0x81`, DACs `0x127 0x121 0x127 0x123`,
then `0x022c` = `0a 02`. That explains why our empty frames clip: they're
taken in finger mode.

**Using `ImageBase` doesn't help the matcher.** Subtracting or dividing by it
(every orientation; it's 80 × 64, transposed relative to our frames) left the
offline scores unchanged, as expected for a frame from a different capture
mode. And Windows' finger captures use essentially our settings (`press_mean`
1832 vs our ~1500 at nearly the same DAC). So **Windows Hello matches images
much like ours**. The gap is Goodix's proprietary matcher, not the sensor
setup.

Dropping three left-index touches that look like they may have been taken
with the right index finger lowers the worst impostor score (correlation 90 → 75,
SIFT 62 → 49), but genuine and impostor scores still overlap.

## Round 2: clean dataset, fixed pattern, flat-field (2026-12-07)

**Dataset 2** ([tools/linux/capture-dataset2.sh](../tools/linux/capture-dataset2.sh)):
65 touches, one finger per block with a typed confirmation, so labels can't mix
(right index 25, right middle 15, left index 15, right thumb 10), captured
with the Windows DAC mapping.

**The sensor has a strong fixed per-pixel pattern.** Temporal noise is ~6
counts per frame (~2 after averaging 9) against ~77 of ridge-band signal, but
two *different* fingers' processed images correlate 0.57–0.66 pixel for pixel,
because every image carries the same pattern. The "ridges" in early images
were partly this pattern.

- No-finger frames at DAC +16…+48 (unclipped) contain it: hp(empty at +40)
  correlates 0.79 with the touch mean. A per-pixel linear fit (offset + gain)
  over those levels is a **flat-field** the driver can measure itself with no
  finger on the sensor, so nothing about a finger leaks into it. After it,
  touches show clean ridges, and loops and cores are visible.
- What's left in common is the contact geometry (a dark bar top left, an arc
  top right), plus pattern the flat-field misses. A background built only from
  *other* fingers removes most of it (others' mean correlates 0.56–0.86 with a
  finger's touches) without the leak.

**Results on dataset 2** (genuine accepted at the threshold where no impostor
passes; ~200 impostor attempts, so that's a false-accept rate of only ~0.5%):

| Method | 5 enrolled | 10 enrolled |
|---|---|---|
| Flat-field + correlation | 9% | 16% |
| Flat-field + Gabor + SIFT/RANSAC | 0% | |
| Flat-field + Gabor + libfprint NBIS (3–8 minutiae per image) | 0% | |
| Flat-field + Gabor + masked correlation | 20% | |
| Flat-field + other-fingers background + correlation (best) | 29% | 52% |
| … + Gabor | 27% | 40% |
| Score = mean/top-3 over enrolled touches instead of best | worse | worse |

Wrong-finger high scores are spread over many pairs, not a few bad touches, so
a quality gate wouldn't fix it.

**Bottom line:** the best method accepts about half your genuine touches while
still accepting roughly 1 in 200 wrong-finger attempts. A login-grade setting
needs about 1 in 50,000, so the gap is about two orders of magnitude, and not
a tuning matter.

## Next

The sensor side is understood well enough. What's missing is a matcher that
works on a 5.6 × 7 mm window. Options, roughly by effort:

1. **A cleaner dataset.** Recapture, one finger per session with a pause in
   between, so labels can't be mixed up, and with more touches (Windows Hello
   enrolls 10–20).
2. **A better small-area matcher.** Ridge-feature or local-descriptor methods
   for partial prints. The SIGFM approach (SIFT + geometry, which we
   approximated) didn't separate fingers here.
3. **Match on Windows' terms.** `CaliData` and the engine log
   (`cali_len is 197772`, `PreProcessorUnify`) show Goodix's own
   preprocessing. Documenting what it does, from its logs, could guide ours.

Until one of these gives genuine scores clearly above every impostor on a much
larger set (and a test with other people's fingers), the driver stays
capture-only and fingerprint sign-in stays off.
