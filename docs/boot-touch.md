# Power-button touch → signed in (design)

**Goal:** on a laptop whose fingerprint reader is in the power button, pressing
the button with your finger, and picking Omarchy in the boot menu, lands you on
the desktop with no password. Picking Windows gives you Windows Hello, which
does the same thing on its own.

## What stands in the way on Omarchy today

Found on the GA503QR running Omarchy (December 2026):

1. **The disk asks first.** The root disk is LUKS-encrypted, and its passphrase
   is typed at the boot splash, before any fingerprint code could run (the
   fingerprints themselves live on that disk). A fingerprint can't unlock a disk:
   a match-on-host sensor holds no secret to release.
2. **After the passphrase, Omarchy signs you in by itself** (greetd
   `initial_session`). So today the passphrase *is* the boot sign-in, and there's
   nothing for a fingerprint to replace.
3. **The login screen only knows passwords.** `ui/greeter.qml` opens a PAM
   session only when a password is submitted, so `pam_fprintd` never gets to run.
4. **The touch on the power button is over before the sensor is driven.** The
   sensor is a USB device with no power while the laptop is off. Whether its
   firmware keeps the power-on touch for the driver to collect is still to be
   tested (step 3 below); if not, you touch it once more during boot.

## The design

```
power button (finger on it) ─► boot menu: Omarchy
   │
   ▼
TPM unlocks the disk         ← replaces typing the passphrase (option B below)
   │
   ▼
fp-boot-touch.service        ← starts with fprintd as early as possible, runs one
   │                            verify for the login user, ~20 s window
   ├─ match ─► /run/fp-boot-touch/<user>: boot id + time, root-only, tmpfs
   ▼
login screen starts PAM at once (greeter change, upstream Omarchy)
   │
   ├─ pam_exec fp-boot-touch-consume: a fresh match from this boot? ─► signed in
   ├─ pam_fprintd: touch the sensor                                 ─► signed in
   └─ password                                                       ─► signed in
```

Rules for the cache (the same as Windows Hello's, in effect):

- It holds a match result only: never an image or template.
- Root-only, in `/run` (memory), never written to disk.
- Single use, valid for the current boot ID and for a few seconds only.
- Any failure falls through to an ordinary fingerprint or password prompt.

## Disk unlock: the choice this depends on

| Option | At power-on | Protects a stolen, powered-off laptop? |
|---|---|---|
| **A. Keep the passphrase** (today) | Type the passphrase; Omarchy signs you in | Yes, fully |
| **B. TPM unlock, fingerprint at login** | Touch only; password as fallback | Like BitLocker on Windows: the disk only opens on this laptop booting this Omarchy, and the login screen is the guard. Needs Secure Boot on (it's off now) to be worth having; otherwise a USB-booted OS can ask the TPM for the key. |
| **C. Omarchy's passwordless boot** | Nothing | No: the disk key sits in the unencrypted boot image. Not suitable as a guard. |

With **A**, the fingerprint still signs you in to the lock screen, `sudo` and
admin prompts; the boot cache isn't needed. **B** is what the power-button flow
requires.

## Steps

1. Get the key from Windows and enroll a finger ([key-from-windows.md](key-from-windows.md)).
2. Greeter: start PAM at load when the user has fingerprints enrolled, and show
   `pam_fprintd`'s prompts. A change to Omarchy's `default/splash/ui/greeter.qml`,
   proposed upstream.
3. Test whether the sensor keeps the power-on touch: power on with a finger on
   the button, then capture straight after the driver starts, before its reset.
4. `fp-boot-touch.service` and `fp-boot-touch-consume`, then Option B with
   `systemd-cryptenroll --tpm2-device=auto` (PCR 7 with Secure Boot on), keeping
   the passphrase as a fallback key slot.
