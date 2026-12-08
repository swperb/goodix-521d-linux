# Getting the sensor's key from Windows

Goodix match-on-host sensors such as `27c6:521d` talk to the computer over TLS
with a 32-byte pre-shared key (PSK). The sensor stores only the key's SHA-256,
which any driver can read. Some sensors ship with the all-zero key
(hash `66687aad…`), and libfprint's goodixtls driver uses that by itself. Others
were given a key of their own by the Windows driver at the factory, like the
ASUS GA503QR's (hash `4679f425…`). Those need that key on Linux.

The community tools "fix" this by writing the zero key to the sensor. That
breaks Windows Hello and risks bricking the sensor if the reflash fails. The
driver here never writes a key: it uses the one the sensor already has.

## 1. Check which kind your sensor has

With the patched libfprint installed (see the README):

```bash
fprintd-list "$USER"
```

- Lists the device, and enrolling works: the zero key. Nothing more to do.
- Enrolling fails with "This sensor uses a device-specific TLS key (SHA-256 …)":
  a key of its own. Note the hash and carry on.

## 2. Recover the key in Windows

The key exists only inside the Goodix Windows driver, and only while the sensor
is in use. (Fully-offline recovery from Linux was investigated and is not
possible for this sensor — see [goodix-engine.md](goodix-engine.md) — so this
one step on Windows is required.)

**One step (recommended).** Boot Windows, then in an **Administrator**
PowerShell on the laptop:

```powershell
powershell -ExecutionPolicy Bypass -File windows\fp-recover-key.ps1 -Hash <sensor-sha256>
```

`<sensor-sha256>` is the hash your Linux driver printed when enrolment failed
("This sensor uses a device-specific TLS key (SHA-256 …)"); it defaults to the
GA503QR's. Tap the sensor repeatedly while it runs. It full-dumps the Goodix
driver host with the built-in `comsvcs` MiniDump (no downloads), finds the
32-byte value whose SHA-256 matches, writes it to `C:\newos-fp\psk.hex`, and
deletes the dumps. Copy `psk.hex` to Linux and run
`sudo linux/goodix-psk/goodix-psk-import --file psk.hex`.

The manual sequence below is what that script automates, kept for reference
(details in [fingerprint-key-recovery.md](fingerprint-key-recovery.md)):

1. Boot Windows and sign in with your fingerprint, so the driver has opened its
   TLS session.
2. As Administrator, dump the Goodix driver host: the `WUDFHost.exe` that has
   `wbdi.dll` loaded ([windows/fp-dumploop.ps1](../windows/fp-dumploop.ps1),
   using Microsoft's ProcDump).
3. Scan the dump for the 32 bytes whose SHA-256 equals the sensor's hash
   ([windows/fp-keyscan.ps1](../windows/fp-keyscan.ps1)). A match is the key:
   the hash makes a false positive practically impossible.
4. Delete the dump. Only touch the Goodix driver host, never any other process.

If you saved the key with DPAPI as the GA503QR run did, print it again with
[windows/fp-key-unseal.ps1](../windows/fp-key-unseal.ps1) (`-Verify` checks it
without printing).

## 3. Install it on Linux

Bring the 64 hex digits over without leaving them lying around: type them, or
put them on a USB stick and delete the file afterwards. Then:

```bash
sudo linux/goodix-psk/goodix-psk-import
```

It checks the input, prints its SHA-256 (compare it with the sensor's hash),
seals it to this machine's TPM with `systemd-creds` (`host+tpm2`), and gives it
to fprintd through `LoadCredentialEncrypted=`. Without a TPM it falls back to
`/etc/fprint/goodix-psk`, readable by root only. `--file <path>` reads the key
from a file; `--remove` deletes it.

The driver checks the key against the sensor's hash on every start, so a wrong
key is refused, never used.

## Notes

- Windows and Linux use the same key, so Windows Hello and Linux fingerprint
  login both keep working. Fingerprints are enrolled separately in each.
- Clearing the TPM (or resetting the BIOS's fTPM) makes the sealed copy
  unreadable. Import the key again.
- Never run `driver_52xd.main()` from goodix-fp-dump on a sensor with a key of
  its own: it erases the sensor and writes the zero key.
