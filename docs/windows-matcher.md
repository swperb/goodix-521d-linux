# The Windows matcher: what it is, and why it can't be published (2026-12-07)

The question was whether Goodix's Windows matcher could be reverse-engineered
and shipped in Omarchy, so the power-button reader would match as reliably as
Windows Hello. The answer is no, for two independent reasons: it's a large
proprietary binary, and it's legally unpublishable. The investigation below is
clean-room: only Goodix's own files and logs on the Windows partition were
read (mounted read-only), nothing was disassembled into source.

## Where matching happens

From the driver package
`C:\Windows\System32\DriverStore\FileRepository\wbdiusb.inf_amd64_*\`:

- `wbdi.dll` — the WBDI (Windows Biometric Driver Interface) front end: USB
  transport, the TLS session to the sensor, and PSK handling.
- `GoodixEngineAdapter.dll` (1.2 MB, built 2020) — **the fingerprint
  algorithm itself.** It exports the matcher's whole interface:
  `enrolGetTemplate`, `identifyImage`, `identifytemplate`, `templateStudy`,
  `templatePack` / `templateUnPack`, `getAlgorithmVersion`. No separate
  algorithm DLL is imported, so the algorithm is statically linked in: about
  **727 KB of optimized code** (`.text`).
- Algorithm version: **`Milan_Flat_V1.06.03_beta`** (`Milan_v_3.01.09.11`),
  Goodix's area-sensor ("flat") matcher, running match-on-host (it takes the
  same TLS images we capture, not on-chip matching).

## SGX, and why it's bypassed here

Both DLLs are built to run the algorithm inside an **Intel SGX enclave**
(strings and build paths: `common\sgx\enginesgx.c`, `algmoduleunify.c`,
`wbdisgx.c`, `SgxFpParseImage`, "Can't open enclave file", "Please make sure
SGX module is enabled in the BIOS"). SGX would seal the templates and run the
matcher where even the OS can't read it — which is exactly what would make
reverse-engineering impossible.

But this laptop is an **AMD Ryzen 9 5900HS**, and SGX is Intel-only (no `sgx`
CPU flag). The driver binary was even built for an Intel model
(`asus_gu603l`, a Zephyrus M16). So on the GA503QR the enclave never loads and
the matcher runs **as ordinary in-process code** in GoodixEngineAdapter.dll.

> Security aside: on this AMD machine, Goodix fingerprint matching and the
> enrolled templates are handled in normal userspace memory, without the SGX
> protection the driver was designed around. That's a property of the
> hardware mix, not something this project changed.

## The enrolled templates are on disk

Windows Hello stores the enrolled fingerprints at
`C:\Windows\System32\WinBioDatabase\*.DAT` (one 438 KB file here), and the
sensor's calibration at `C:\ProgramData\Goodix\goodix.dat` (the `CaliData`
record, 140 KB, is Goodix's own structured format). Both are readable. But
they're only meaningful to `Milan_Flat`: the template is that algorithm's
packed feature set, not an image or a standard minutiae record.

## Why this can't go into Omarchy

Even though the matcher runs as reachable in-process code here, there is no
publishable path:

1. **Reimplementing it** from the disassembled 727 KB algorithm would be a
   derivative work of Goodix's proprietary code. It could not be licensed
   LGPL-2.1, so it could not enter libfprint or Omarchy. (It's also a
   multi-month expert effort with no guarantee.)
2. **Loading Goodix's DLL on Linux** (via Wine or a PE shim, calling
   `identifyImage` / `enrolGetTemplate`) would mean depending on and
   redistributing a proprietary Windows binary licensed only for use with the
   vendor's Windows stack. Omarchy and libfprint can't ship that, and it
   wouldn't be accepted upstream.
3. The templates and calibration data don't help on their own: they're only
   usable by the proprietary matcher.

So the matcher is a dead end for an open, shippable Linux driver. This isn't a
tuning or effort problem; it's the design (proprietary algorithm, intended to
live inside an enclave).

## What *is* publishable

- The device-key driver that opens the sensor without re-provisioning it, and
  captures clean images (this repo). Useful to anyone with this sensor, and
  honest about its limits.
- This analysis and the image/matching findings
  ([image-quality.md](image-quality.md)), as documentation.

What would be needed for open fingerprint *login* on this sensor is a free
area-sensor matcher good enough on a ~5.6 × 7 mm window — which neither NBIS,
correlation, SIFT, nor the Gabor variants here achieve (two orders of
magnitude short of a login-grade false-accept rate). That's a research
problem, not a packaging one.
