# Fingerprint driver (Goodix 27c6:521d) — plan & status

> **Historical — early plan, pre-implementation.** Kept for the design record.
> The current, accurate picture is in the [README](../README.md) and
> [goodix-engine.md](goodix-engine.md). Some names and paths below (e.g.
> `newos`, `system/crates/…`) predate this repo's layout, and matching is now
> done by Goodix's engine, not libfprint's matcher.

The driver that turns the recovered device key + the sensor protocol into
working fingerprint login. Milestone 4.

## Layers

```
┌───────────────────────────────────────────────────────────────┐
│ newosd users subsystem  → enroll/verify (hard limit: human present) │
├───────────────────────────────────────────────────────────────┤
│ fingerprint driver (to build)                                   │
│   • USB bulk transport (EP 0x01 out / 0x83 in, 64-byte packets) │
│   • TLS-PSK channel, keyed with the recovered device PSK        │
│   • image capture (80×64) → match with libfprint's matcher      │
├───────────────────────────────────────────────────────────────┤
│ goodix-protocol crate  ✅ (system/crates/goodix-protocol)       │
│   • message framing + commands, verified vs captured bytes      │
├───────────────────────────────────────────────────────────────┤
│ Linux kernel usbfs (/dev/bus/usb) — already works on the laptop │
└───────────────────────────────────────────────────────────────┘
```

## Status

- ✅ **Protocol core** (`goodix-protocol`): message pack/unpack, command
  encode/decode, and request/reply parsers (firmware, OTP, PSK hash), each
  checked against **real bytes captured from the sensor**. 7 tests.
- ✅ **Device key**: recovered and sealed (`docs/fingerprint-key-recovery.md`).
- ✅ **Hardware reachable**: our boot stick already talks to the sensor over
  usbfs (`recipes/fpprobe`).
- ⬜ **TLS-PSK channel**: open the encrypted session with the recovered key.
  goodix-fp-dump drives this with `openssl s_server -psk`; newos will use a Rust
  TLS library (e.g. rustls with a PSK cipher, or a vetted binding) so there is
  no `unsafe`/openssl process.
- ⬜ **Image capture**: the reset → OTP → config-upload → finger-detect →
  `mcu_get_image` sequence (reference: goodix-fp-dump `driver_52xd.py`),
  producing a 80×64 frame.
- ⬜ **Matching**: feed frames to libfprint's matcher, or its template store.
- ⬜ **One-touch login**: the boot-time flow in `docs/fingerprint.md`.

## Hardware bring-up (next, on the laptop)

The sensor lives on the Windows laptop; Linux reaches it either from a boot
stick (as the probe does) or after the milestone-4 install. The next concrete
step is a coordinated laptop session:

1. Extend the probe/driver with the TLS-PSK handshake, keyed with the recovered
   PSK **passed in at runtime** (never baked into an image or the repo).
2. Open the channel and confirm `mcu_get_image` returns a frame.
3. Verify a live finger matches an enrolled template.

Because the PSK is a device secret, it is supplied to the driver at run time
(from `C:\newos-fp\psk.dpapi` via `windows/fp-key-unseal.ps1`, or re-extracted),
and TPM-sealed once newos is installed. Nothing is ever written to the sensor,
so Windows Hello keeps working throughout.

## Why our own protocol crate (not just reuse goodix-fp-dump)

goodix-fp-dump is an invaluable reference, but it is Python, GPL, and oriented
to *re-provisioning* the device (it rewrites the PSK). newos needs a FOSS Rust
implementation that uses the **existing** device key non-destructively and fits
the agent-friendly system layer. The protocol crate is that foundation, and its
correctness is pinned to real captured bytes rather than trust.
