# Goodix 27c6:521d fingerprint on Linux, without breaking Windows Hello

Fingerprint support for the Goodix `27c6:521d` reader (firmware
`GFUSB_GM168SEC_APP_10019`), found in the power button of the ASUS ROG Zephyrus
G15 GA503QR and other laptops. libfprint lists it as unsupported.

The community driver for it only works after re-provisioning the sensor with
the all-zero TLS key, which breaks Windows Hello and can brick the sensor. This
work uses **the key the sensor already has** instead, so both operating systems
keep working, and it never writes to the sensor's key storage.

Enrol and verify now work through stock `fprintd`, using Goodix's own matcher
run on Linux without Wine. Everything is opt-in and needs files copied from
your own Windows install; nothing of Goodix's is redistributed. Maintainers
evaluating this for Omarchy: see **[docs/for-omarchy.md](docs/for-omarchy.md)**.

## Status

| Part | State |
|---|---|
| libfprint driver (`goodixtls52xd`) ported to current libfprint | ✅ builds, libfprint's 130 tests pass |
| Device-key support: key matched by the sensor's SHA-256, PSK-write command removed | ✅ |
| Sensor detected by fprintd on the GA503QR | ✅ |
| Refuses cleanly without the right key (no writes) | ✅ tested on hardware |
| Key import, sealed to the TPM (`goodix-psk-import`) | ✅ key imported on the GA503QR |
| TLS session with the device key; images captured | ✅ |
| Two 2021 driver bugs fixed (register `0x022c`, OTP calibration bytes) | ✅ |
| Per-touch image pipeline (replaces swipe stitching) | ✅ ridges visible |
| Matching with open methods (NBIS etc.) | ❌ best case ~50% of genuine touches at ~1-in-200 false accepts; see [docs/image-quality.md](docs/image-quality.md) |
| Matching with Goodix's own algorithm, loaded from this machine's Windows install by our own PE loader (no Wine) | ✅ enrol and verify through fprintd on the GA503QR; 0 of 198 impostor attempts accepted offline. See [docs/goodix-engine.md](docs/goodix-engine.md) |
| Fingerprint login (sudo, polkit, lock screen) | ⏳ not enabled yet: in daily-use testing first |
| Power-button touch → automatic sign-in | ⏳ design in [docs/boot-touch.md](docs/boot-touch.md) |

## Layout

| Path | What |
|---|---|
| [libfprint/goodixtls-52xd-device-psk.patch](libfprint/goodixtls-52xd-device-psk.patch) | The driver, as a patch on libfprint `6f9479c` (Omarchy's pin) |
| [libfprint/PKGBUILD](libfprint/PKGBUILD) | Omarchy's `libfprint-git` recipe plus that patch |
| [linux/goodix-psk/goodix-psk-import](linux/goodix-psk/goodix-psk-import) | Installs a sensor key, sealed to the TPM |
| [docs/key-from-windows.md](docs/key-from-windows.md) | Getting the key out of Windows, and installing it |
| [docs/fingerprint.md](docs/fingerprint.md) | Protocol and sensor findings |
| [docs/windows-matcher.md](docs/windows-matcher.md) | What the Windows matcher is (Goodix Milan_Flat, SGX) and why it can't be shipped |
| [docs/goodix-engine.md](docs/goodix-engine.md) | Running that matcher on Linux: loader, helper, libfprint hook, setup |
| [linux/goodix-engine/](linux/goodix-engine/) | The PE loader, the Windows API it provides, the helper, and offline test tools |
| [docs/fingerprint-key-recovery.md](docs/fingerprint-key-recovery.md) | How the GA503QR key was recovered |
| [docs/image-quality.md](docs/image-quality.md) | Why open matchers fall short on this sensor's images |
| [docs/for-omarchy.md](docs/for-omarchy.md) | Maintainer-facing summary: upstreaming, security, open questions |
| [goodix-protocol/](goodix-protocol/) | Rust crate for the wire protocol, tested against captured bytes |
| [windows/](windows/) | Windows-side key recovery (`fp-recover-key.ps1`) and capture scripts |
| [tools/linux/](tools/linux/) | Setup/test scripts and research tools ([its README](tools/linux/README.md) maps which is which) |

## Install (Arch / Omarchy)

```bash
cd libfprint && makepkg -si
```

Then follow [docs/key-from-windows.md](docs/key-from-windows.md) for the sensor
key, copy Goodix's engine from your own Windows partition (read-only mount;
these files are never redistributed), and enroll:

```bash
sudo tools/linux/fetch-goodix-engine.sh   # installs into /var/lib/fprint/goodix-engine
fprintd-enroll
fprintd-verify
```

Fingerprint login (sudo, polkit, lock screen) is left off until you trust it;
turn it on with `omarchy setup security fingerprint`.

## Build and test

```bash
cd libfprint && makepkg -si          # build + install libfprint-git with the patch
meson test -C build                  # libfprint's own suite (run in the makepkg build dir)
```

The matcher can be exercised offline, with no sensor, against a captured touch
set using `linux/goodix-engine/gxeval.c` (genuine/impostor accept rates per
strategy) — see [docs/goodix-engine.md](docs/goodix-engine.md). To try driver
changes from the build tree without installing, use
`tools/linux/live-engine-test.sh`.

## What the patch changes in the community driver

Based on `goodixtls` from [infinytum/libfprint](https://github.com/infinytum/libfprint)
(branch `unstable`, from goodix-fp-linux-dev), LGPL-2.1-or-later like libfprint:

- **Key lookup by hash.** The driver reads the sensor's PSK hash, then uses the
  key whose SHA-256 matches, from the `goodix-psk` systemd credential, then
  `/etc/fprint/goodix-psk`, then the all-zero key. The TLS handshake uses that
  key instead of a hard-coded one.
- **No way to write a key.** `goodix_send_preset_psk_write` and its reply handler
  are deleted, so no code path can change the sensor's key.
- **Per-sensor settings.** Exposure, timing and finger detection come from the
  sensor's factory calibration (OTP), as in the Windows driver, instead of one
  sample sensor's values.
- Builds against libfprint 1.94.100+ and GCC 15, with `27c6:521d` moved from the
  unsupported list into the autosuspend hwdb.

What the driver does send: firmware version, PSK hash read, reset, OTP read,
MCU config upload and sensor-register writes. The register writes set the
sensor's volatile capture settings at every start, as the Windows driver does.

## License

LGPL-2.1-or-later ([LICENSE](LICENSE)). The driver patch derives from
libfprint and stays LGPL-2.1-or-later; the original code here (the
`goodix-engine` PE loader and helper, the tools, and the scripts) is under the
same license. Goodix's Windows DLL and calibration are **not** part of this
repository and are never redistributed — each user supplies their own copy
from their own machine.
