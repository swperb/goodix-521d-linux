# Fingerprint sensor: working out of the box

> **Historical — early goal/status (2026-11-17), before the driver worked.**
> Kept for the record; see the [README](../README.md) and
> [goodix-engine.md](goodix-engine.md) for the current state.

**Goal:** On first boot, the sensor is detected automatically and the setup screen offers
"Add your fingerprint". After that, it unlocks the login screen, the lock screen and
admin prompts, just like Windows Hello.

> In Windows, the fingerprint also can't unlock the disk before boot (BitLocker uses the TPM
> or a PIN). "On boot" here means the login screen, which matches what Windows does.

## Status (2026-11-17)

The chip is a **Goodix, USB `27c6:521d`**, read from the laptop. libfprint's device
database lists it under *"Known unsupported devices"*, and it isn't in the Goodix
match-on-chip driver's list. **We are writing the driver** (Step 3). The capture on Windows
can begin as soon as you're ready: it needs USBPcap + Wireshark installed on the laptop and
you at the keyboard to touch the sensor.

## Breakthrough: firmware identified from our own OS (2026-11-17)

Our OS booted on the laptop from a USB stick and asked the sensor directly (full report:
[probe/ga503qr-2026-11-17.txt](probe/ga503qr-2026-11-17.txt)):

```
OUT a0 06 00 a6 | a8 03 00 00 00 ff                 firmware version query
 IN a0 06 00 a6 | b0 03 00 a8 03 4c                 ACK for a8
 IN a0 1d 00 bd | a8 1a 00 "GFUSB_GM168SEC_APP_10019" 00 6a
```

**Firmware `GFUSB_GM168SEC_APP_10019` is exactly the target of the community driver**
[`driver_52xd.py`](https://github.com/goodix-fp-linux-dev/goodix-fp-dump/blob/master/driver_52xd.py)
(goodix-fp-dump, MIT license; `run_521d.py` runs it for our 27c6:521d). From it we know:

- **Image sensor, 80 × 64**, matching on the computer (fits the 32 KB reads seen on Windows).
- Images travel over a **TLS-PSK channel**: the sensor and driver share a 32-byte key (PSK).
- The full sequence: reset → read chip ID and OTP → TLS handshake → upload config →
  finger-detect mode → capture image.

### What's on the Windows side (read-only survey, 2026-11-17)

| Thing | Location | Notes |
|---|---|---|
| UMDF driver | `DriverStore\...\wbdiusb.inf_amd64_...\wbdi.dll` | Runs under WUDFRd (user-mode), INF `oem35.inf` v3.0.21.260 (2020) |
| Matching engine | same folder, `GoodixEngineAdapter.dll` | Matching on the host, confirming the image-sensor finding |
| Helper | same folder, `SessionService.exe` | |
| Data | `C:\ProgramData\Goodix\goodix.dat` (151 KB) | **Low entropy (2.38/8), so not an encrypted key blob.** Starts `4e 4c 56 46 4f` ("NLVFO"): a structured template/config store, likely the enrolled templates |
| Logs | `C:\ProgramData\Goodix\*.log` | Driver's own logs; left unread (may contain sensitive data) |

The sensor's registry `Device Parameters` hold only power/idle settings, no key. So the TLS-PSK
isn't sitting in an obvious plaintext file; if it's device-specific it's either derived inside
`wbdi.dll` or sealed by Windows. **Reversing the DLL or unsealing Windows secrets is the wrong
first move** — it's invasive and may be unnecessary. Do the cheap sensor-side check first.

### UPDATE: device key recovered, both OSes can work (2026-11-17)

The device-specific key was recovered from Windows' running driver (see
[fingerprint-key-recovery.md](fingerprint-key-recovery.md)). newos can therefore use the sensor
**without re-provisioning**, so Windows Hello keeps working. Remaining work is just building the
libfprint driver + one-touch login around that key (Phase 3 / milestone 4). The key itself is
kept out of version control and will be TPM-sealed in newos.

### Result: this unit has a device-specific key (2026-11-17)

Probe [probe/ga503qr-psk-2026-11-17.txt](probe/ga503qr-psk-2026-11-17.txt): the sensor's key
hash is `4679f425a738f7d6bd759d46ffc0ff6aab1f3fb5713c521b4aac38722c0d8897`, **not** the public
`66687aad…`. So the clean path below is out: this sensor was provisioned (by the OEM/Windows)
with a key unique to this device. Our driver needs that key to open the encrypted channel at
all — even just to capture an image for a fresh enrollment.

This is the honest wall for "fingerprint on every sensor": match-on-host Goodix units with a
**device-specific PSK** hold their key outside FOSS reach. Three ways forward, worst trade-off
last:

| Option | Keeps Windows Hello? | Effort / risk | Notes |
|---|---|---|---|
| **A. Non-destructive key recovery** | Yes (writes nothing to sensor) | High RE effort, may fail | Read the sensor OTP (command `0xa6`, read-only) and test whether the per-device key is *derived* from OTP by a known algorithm. If so, newos computes the same key. If the key is a pure random secret only Windows holds, this dead-ends. |
| **B. Re-provision to the public key** | **No** — breaks Windows Hello, re-enroll both; small brick risk during flash | Medium | What the community script does. Only if you're willing to give up fingerprint on the Windows side. |
| **C. Defer this unit** | n/a | Low | Build the driver + one-touch login now against public-key / libfprint-supported sensors (the majority), and treat this exact laptop as a known-hard case to revisit. |

Recommended order: **A first** (it's read-only and could keep both OSes working), fall back to
**C**, and only consider **B** if you decide Windows Hello is expendable here.

### (Superseded) The clean path: ask the sensor, not Windows

goodix-fp-dump treats a device as "provisioned" when `preset_psk_read` returns a specific,
**publicly known** PMK hash (`66687aad…`, the hash of their standard PSK). Many laptops ship
provisioned with that same standard key. So:

1. Add `preset_psk_read` (read-only, flags `0xbb020001`) to fpprobe. It returns a **hash**, not
   the key, so nothing secret leaves the sensor.
2. If the hash matches goodix-fp-dump's known value, our driver can open the TLS channel with
   the **already-public** PSK — no Windows secret needed, and Windows Hello keeps working
   because nothing is written to the sensor.
3. Only if the hash is unknown (a device-specific key) do we consider the harder, invasive
   routes — and we'd weigh them against simply enrolling separately in newos.

### ⚠ Still do NOT run the community script

If the sensor's PSK isn't the all-zeros key the community code uses, `driver_52xd.main()`
**erases the sensor firmware, writes the zero PSK, and reflashes**. Windows has installed its
own PSK, so this would break Windows Hello and could brick the sensor if a flash failed.

**For dual boot, newos must use the same PSK Windows installed.** The Windows Goodix driver
must store that key on the laptop (probably protected with DPAPI under the SYSTEM account) to
open its own TLS channel on every boot. Next steps:

1. **Read-only:** add the PSK-hash query (`preset_psk_read`, flags `0xbb020001`) to fpprobe to
   confirm the sensor's key isn't the zero key.
2. **Read-only:** find where the Windows Goodix driver keeps its sealed PSK (registry
   device parameters, `ProgramData`, driver files) and how it's protected.
3. Unseal it on the laptop (as Administrator/SYSTEM) and give our driver the same key, stored
   protected in newos (TPM-sealed). Nothing is ever written to the sensor.

## Sensor facts (from USB capture, 2026-11-17)

| Field | Value |
|---|---|
| IDs | `27c6:521d`, bcdDevice 1.00, USB 2.0, strings: manufacturer #1, product #2, no serial |
| Class | Vendor-specific (`ff/00/00`): custom protocol |
| Endpoints | `0x01` bulk OUT, `0x83` bulk IN, 64-byte packets |
| Config attributes | `0xa0`: bus-powered, **remote wakeup supported**, 100 mA |
| Windows driver | Goodix 3.0.21.260 |
| Laptop USB | Alone on root hub 2 (`\\.\USBPcap2`), address 1; keyboard and mice are on hub 1 |

The endpoint layout matches the Goodix 51xx/55xx family that the community *goodix-fp-dump*
project has partly reverse-engineered (often a TLS-style secure channel set up with a
pre-shared key). That's the first thing to compare our captures against.

### Wire format (confirmed from the first capture)

The driver's first message after a device restart, and the sensor's reply:

```
OUT a0 0600 a6 | c4 0300 0000 e3      header: type a0, LE16 length, checksum = (a0+len_lo+len_hi) & ff
IN  a0 0600 a6 | b0 0300 c4 01 32     message: cmd, LE16 length, payload, checksum = (0xaa - sum) & ff
                                      b0 = ACK for command c4, status 01
```

Both checksums match goodix-fp-dump's protocol framing, so this is the same family.

> **Don't restart the sensor device (`pnputil /restart-device`) while the Windows Biometric
> Service is running.** On 2026-11-17 that left the service unable to reopen the sensor
> (event 1103, 0x80070005) and broke Windows Hello until `Restart-Service WbioSrvc`.
> To get start-up traffic, restart the service instead: stop `WbioSrvc`, restart the device,
> then start `WbioSrvc`.

> **USBPcap is unreliable for this sensor on Windows 11 build 26200.** It captured descriptors
> but no sensor traffic during enrollment, even with `-A` and after a clean device restart.
> Bulk traffic appeared only once, during the bad restart above. Next options: Windows' own USB
> event tracing (ETW), or Linux on the laptop running Windows in a VM with the sensor passed
> through and captured with `usbmon`, which is the method the goodix-fp-dump project uses.

> **Windows USB tracing (ETW) logs transfers without contents.** Even with FullDataBusTrace,
> the USB 3 stack's events carry only pointers, status and sizes. One fingerprint sign-in
> (16:36:12 → 16:36:20) showed, on the sensor's endpoints (xHCI DCI 2 = EP1 OUT, DCI 7 = EP3 IN):
> **21 × 64-byte commands out, 28 reads with 32 KB buffers in.** Reads that large point to
> image transfer with matching on the computer, not match-on-chip, but this is tentative:
> ETW reports buffer size, not bytes received.
>
> **Remaining reliable route:** Linux on the laptop, either a live USB stick to probe the
> sensor directly (firmware version and similar read-only commands), or at milestone 4,
> Windows in a VM with the sensor passed through and recorded by `usbmon`.

**Capturing:** [tools/fp-capture.ps1](../windows/fp-capture.ps1) on the laptop
(`C:\newos-fp\`). It records the sensor's address only, and strips captures to Goodix traffic
before saving.

## One-touch power-on login (the headline feature)

**What it does:** press the power button with your finger on it, hold for a second, and you
arrive at your desktop with no extra touch and no password. Windows Hello already does this on
this laptop, which proves the Goodix sensor and its protocol support it.

**How it works in newos:**

```
power on ─► sensor wakes and captures the touch ─► our driver (started in early boot)
            (some sensors hold it on-chip)          reads it and matches against enrolled users
                                                     │
                                                     ▼
                                     touch-cache: "user X matched at T" (match result only)
                                                     │
login screen appears ─► asks the cache ─► fresh match (≤ 10 s)? ─► sign in automatically
                                       └─ none / stale / failed? ─► normal fingerprint or password prompt
```

**Security rules (not negotiable):**
- The cache holds a **match result only**: never fingerprint images or templates.
- It lives in memory that only the login service can read; it's never written to disk.
- It's **single-use** and expires after a few seconds. A second login needs a new touch.
- It's only valid for the boot or wake it happened in, which stops replays.
- If the disk is encrypted, the touch can't unlock the disk itself (Windows can't either);
  disk unlock stays with the TPM or a PIN.

## Every sensor, not just this one

| Layer | What we do | Sensors covered |
|---|---|---|
| **libfprint** (FOSS, shared with all of Linux) | Ship it with every driver enabled | Hundreds of devices, list at fprint.freedesktop.org |
| **New drivers** | Write drivers for popular unsupported sensors and send them upstream: first the Goodix 521d, then the most common ones in libfprint's "known unsupported" list | Grows over time |
| **Early-boot start** | Start fingerprint matching inside the initramfs so the touch is read seconds after power-on | Any libfprint sensor, as long as the finger is still on it when USB comes up |
| **Hold-on-chip** | Where a sensor can capture before the OS loads (as yours appears to), read that stored touch | Sensors whose protocol supports it, found per driver |
| **touch-cache + login** | One generic service: the match-result cache plus automatic sign-in, the same for every sensor | All of the above |

Sensors without hold-on-chip still get one-touch login. The finger just has to stay on until
the driver is running, so fast boot matters: the goal is the driver running in under 2 s.

## Step 1: Identify the chip (done)

**Fastest, in Windows right now:**
Device Manager → *Biometric devices* → right-click the sensor → Properties → Details →
*Hardware Ids*. Write down the value that looks like `USB\VID_27C6&PID_521D`.

**Or from a Linux live USB:** `sudo bash tools/hw-survey.sh (in the newos repo)`. This lists the sensor along with
every other device and its driver, which is also the starting point for the driver plan.

## Step 2: Which path?

| Result | What we do | Effort |
|---|---|---|
| Supported by **libfprint** (the FOSS fingerprint library) | Ship libfprint + fprintd, wire them into login with PAM, add auto-detection to first-boot setup | Days |
| Listed as unsupported, or unknown | **Write the driver ourselves** (below) and send it upstream | Weeks to months |

## Step 3 (if needed): Writing our own driver

This is how most libfprint drivers were born, and it's legal reverse engineering for
interoperability:

1. **Capture** what the Windows driver says to the sensor. Install USBPcap + Wireshark on
   Windows and record USB traffic while you enroll and verify a finger.
2. **Decode** the protocol: the init sequence, the commands and the responses. Many modern
   sensors are **match-on-chip**: the chip stores fingerprints and answers "match / no match",
   so we never handle the raw image. That makes them much easier to support.
3. **Check for encryption.** Some sensors (some Goodix and Synaptics models) use a TLS-like
   secure channel with keys set up by the Windows driver. That's harder, but others have
   cracked it before (for example, the open Goodix 53xx/55xx work).
4. **Implement** it as a libfprint driver in C, test enroll/verify/delete, and contribute it
   upstream. That way every Linux user with this laptop benefits, which fits FOSS.

## Step 4: "Detected on boot" in our OS

- A udev rule marks the sensor when it appears, and first-boot setup checks for it.
- If one is found: show "Add your fingerprint" (enrolls through fprintd).
- PAM config makes the fingerprint work for login, lock screen, `sudo` and admin prompts,
  with the password always available as a fallback.
- **Agent-friendly:** agents can see whether fingerprint is set up through the system API,
  but can **never** enroll, read or delete fingerprints. Those actions always need the
  person at the keyboard.
