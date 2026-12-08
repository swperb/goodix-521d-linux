#!/usr/bin/env python3
"""List and extract the records in the Goodix Windows driver's calibration
store, C:\\ProgramData\\Goodix\\goodix.dat (read it from a read-only mount of
the Windows partition: tools/linux/mount-windows-ro.sh).

Format: 4-byte magic "NLVF", then records of
  name (128 bytes, UTF-16LE, NUL-padded) | length (u32 LE) | 4 bytes | data
On the GA503QR: Otp (64), FdtBase (16), NavBase (3200), ImageBase (10240 =
80x64 u16 LE, a no-finger base frame captured in "clear" mode), CaliData.

usage: goodix-dat.py goodix.dat [OUTDIR]   # OUTDIR: write each record, and
                                           # ImageBase as a 16-bit PGM
"""
import os
import struct
import sys


def records(data):
    assert data[:4] == b"NLVF", "not a goodix.dat"
    o = 4
    while o + 132 <= len(data):
        name = data[o:o + 128].decode("utf-16le").split("\x00")[0]
        (ln,) = struct.unpack_from("<I", data, o + 128)
        yield name, data[o + 136:o + 136 + ln]
        o += 132 + ln + 4


def main():
    data = open(sys.argv[1], "rb").read()
    out = sys.argv[2] if len(sys.argv) > 2 else None
    for name, body in records(data):
        print(f"{name:12s} {len(body):7d}  {body[:16].hex()}")
        if out:
            os.makedirs(out, exist_ok=True)
            open(os.path.join(out, name + ".bin"), "wb").write(body)
            if name == "ImageBase" and len(body) == 80 * 64 * 2:
                px = struct.unpack("<%dH" % (80 * 64), body)
                with open(os.path.join(out, "ImageBase.pgm"), "wb") as f:
                    f.write(b"P5\n80 64\n65535\n")
                    f.write(struct.pack(">%dH" % len(px), *px))


if __name__ == "__main__":
    main()
