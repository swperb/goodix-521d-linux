# Fingerprint key recovery (ASUS GA503QR, Goodix 27c6:521d)

## ✅ Recovered (2026-11-17) — Approach A1 worked

The device TLS-PSK was recovered by dumping the Goodix driver host (`WUDFHost.exe` hosting
`wbdi.dll`) **while the sensor was in active use** and scanning for the 32-byte window whose
`SHA256 == 4679f425…`. Found on the first dump of a tap round; verified: `SHA256(key)` equals
the sensor's stored hash exactly.

- **The key value is NOT stored in this repository** (it's a device secret). A copy is saved
  **encrypted at rest on the laptop** at `C:\newos-fp\psk.dpapi` using Windows DPAPI
  (CurrentUser scope + app entropy): decryptable only as user `swp` on this laptop, never
  readable from the file alone or off-box. Retrieve it with `windows/fp-key-unseal.ps1`
  (`-Verify` to check without printing). Re-extraction from the live driver also remains
  repeatable via `windows/fp-dumploop.ps1` + `windows/fp-keyscan.ps1`. It will be TPM-sealed inside
  newos when the driver is built.
- Windows Hello is untouched — nothing was written to the sensor; all dumps were deleted.
- Key fact learned: once the Goodix driver has established a session (after the first touch
  post-boot), the PSK stays resident in `WUDFHost`'s memory. An idle dump *before* any touch
  did **not** contain it.

**What this unblocks:** our libfprint driver can open the sensor's TLS-PSK channel with this
key, so newos gets fingerprint login on this laptop **while Windows Hello keeps working**.

---

# (Original plan, for reference)

# Fingerprint key recovery plan (ASUS GA503QR, Goodix 27c6:521d)

**Goal:** recover this sensor's device-specific TLS-PSK so newos can talk to it **without
re-provisioning**, keeping Windows Hello working too. This is interoperability work on the
user's own hardware. Everything runs on the user's own laptop; see the safety rules below.

## What we know

- The sensor is match-on-host with a **device-specific** TLS-PSK (hash
  `4679f425a738f7d6bd759d46ffc0ff6aab1f3fb5713c521b4aac38722c0d8897`, not the public key).
- The key is **not** in a plain or DPAPI-sealed file; it's handled inside Goodix's proprietary
  code (`wbdi.dll`, `GoodixEngineAdapter.dll`), i.e. white-box style.
- At runtime the handshake happens in **`WUDFHost.exe`** (hosts `wbdi.dll`; was pid 1860) and
  Goodix **`SessionService.exe`** (service `SessionSvc`, auto/running).
- **Definitive check:** in this protocol the device's stored hash is `SHA256(TLS-PSK)`. So any
  32-byte value whose SHA-256 equals the hash above **is** the key — a zero-false-positive test.

## Approach A1 — memory dump + offline preimage search (try first)

For TLS-PSK the client must materialize the 32-byte PSK to run the handshake, so it should be
present in the handshaking process's memory, at least transiently.

1. Trigger one fingerprint operation (lock + finger) so the PSK is freshly in memory.
2. Full-dump the Goodix driver-host process on the laptop (admin). Prefer **ProcDump**
   (Microsoft-signed, Sysinternals): `procdump -ma <pid> goodix.dmp`. Targets: `WUDFHost`
   hosting `wbdi.dll`, then `SessionService`.
3. **On the laptop**, scan the dump for a 32-byte window with
   `SHA256(window) == 4679f425…`. Found → that window is the TLS-PSK.
4. Hand the key to the newos driver; store it sealed in newos (TPM). Nothing is ever written to
   the sensor, so Windows Hello is untouched.

If not found (white-box may keep the key split/masked and only assemble it inside a crypto
routine), fall back to:

## Approach A2 — capture at the handshake (fallback)

Attach a debugger to the handshaking process and read the PSK where the TLS/PSK routine uses
it (module `geneva`/`mcuimpl` per the driver logs). More effort; needs light RE of the DLL.

## Approach B — re-provision to a key we choose (last resort)

Write a new PSK to the sensor (no secret needed). newos works; **Windows Hello breaks** until
re-enrolled. Only if the user accepts losing Hello on this unit.

## Safety rules (binding)

- Runs only on the user's own laptop, for the user's own sensor; this is interop, not
  credential theft.
- **Target only the Goodix driver host / SessionService.** Never LSASS, never any credential
  store, never another process.
- The full memory dump **never leaves the laptop**. The preimage scan runs on the laptop and
  surfaces **only** the 32-byte device key (or "not found"). The dump is deleted afterward.
- A System Restore point already exists from earlier. Nothing is written to the sensor in
  Approach A.
- Each invasive step (installing ProcDump, dumping a system process) needs the user's explicit
  go-ahead.
