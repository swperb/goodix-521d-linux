# For Omarchy maintainers

A summary of what this is, what upstreaming it into Omarchy would involve, and
the open questions — so a maintainer can judge it without reading the whole
repo. Discussion: omacom/omarchy #17938.

## What it enables

Working fingerprint enrol/verify through stock `fprintd` for the Goodix
`27c6:521d` reader (power-button sensor on the ASUS ROG Zephyrus G15 GA503QR
and relatives), which upstream libfprint lists as unsupported. It never
re-provisions the sensor, so **Windows Hello keeps working**.

Status: enrol + verify work on the GA503QR; 0 false accepts across ~187
impostor attempts offline; sensor-reset recovery proven on hardware. Login
(PAM/polkit/lock) is left for the user to switch on with the existing
`omarchy setup security fingerprint` once they trust it.

## The three pieces

1. **Driver** — `goodixtls52xd` in libfprint, changed to use the key the sensor
   already has (matched by its SHA-256) instead of writing the all-zero key,
   with the PSK-write command removed entirely. This is the safe core and is
   useful on its own (capture works without any of the below).
2. **libfprint core hook** — a small addition letting an image driver supply
   its own matcher instead of NBIS (`ext_enroll_image` / `ext_identify_image`).
   Upstream libfprint is unlikely to accept this, because the matcher it
   enables is proprietary; Omarchy would carry it as part of the patch.
3. **`goodix-engine-helper`** — runs Goodix's own matcher, loaded from the
   user's **own** Windows install (`GoodixEngineAdapter.dll` + `goodix.dat`),
   with a small W^X PE loader (no Wine). Open source, but inert without those
   files, which the user copies from their own machine.

## Packaging

The repo's `libfprint/PKGBUILD` is Omarchy's own `libfprint-git` recipe plus
one patch (`goodixtls-52xd-device-psk.patch`). Folding it in is a patch add
plus a `pkgrel` bump. The helper builds from the patch (x86_64 only) and
installs to `/usr/libexec/goodix-engine-helper`. libfprint's own test suite
passes (130/130).

## Security posture

- The sensor's TLS key is never written; Windows Hello is untouched.
- The helper runs in its own process; fprintd never maps Goodix's code.
- It works under fprintd's existing systemd sandbox, `MemoryDenyWriteExecute`
  included (the loader maps code read+execute, never write+execute).
- The helper refuses any engine version other than the one it was
  reverse-engineered against, so a different DLL can't silently misbehave.
- Everything is opt-in: with no Windows files installed, the driver still
  captures but enrol fails with a clear message, and nothing else changes.

## Open questions for maintainers

1. **Vendor-DLL policy.** The matcher needs the user's own copy of a
   closed-source Windows DLL (never redistributed). Is loading it, from files
   the user supplies, acceptable in an Omarchy package? This is the gating
   decision; everything else follows from it.
2. **Key setup.** Recovering the sensor key needs a one-time step in Windows
   (`windows/fp-recover-key.ps1`; fully-offline recovery was investigated and
   is not possible — see [goodix-engine.md](goodix-engine.md)). A setup wizard
   can't fully automate a Windows-side memory dump, so onboarding would point
   the user at that script.
3. **Breadth.** Tested on one GA503QR with one DLL version. Needs a second
   `27c6:521d` machine before wide rollout; the version guard already fails
   safe on anything unverified.

## If the answer is no

The driver alone (piece 1) is still worth carrying: it makes the sensor
capture-safe without breaking Windows Hello, and needs none of the engine
machinery. The matcher can stay a separate opt-in install.
