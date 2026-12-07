#!/bin/bash
# Sweep the image DAC with no finger, then with a finger. Run as root (sudo).
set -u
B=/home/swp/.cache/fingerprint-work/libfprint-up/build
OUT=/home/swp/.cache/fingerprint-work/cap/dac
rm -rf "$OUT"; mkdir -p "$OUT"
offsets=(-48 -32 -16 0 16 32 48 64)
cap() { # dir offset
  mkdir -p "$1"
  timeout 15 systemd-run --pipe --wait --quiet \
    -p LoadCredentialEncrypted=goodix-psk -p WorkingDirectory="$1" \
    -E LD_LIBRARY_PATH=$B/libfprint -E GOODIX_DUMP_DIR="$1" -E GOODIX_DAC_OFFSET="$2" \
    $B/examples/img-capture >"$1/log" 2>&1
}
echo ">>> Part 1: do NOT touch the sensor (about 15 s)."
for o in "${offsets[@]}"; do cap "$OUT/empty_$o" "$o"; echo -n "."; done
echo
echo ">>> Part 2: put your right index finger on the sensor and KEEP IT THERE until told (about 15 s)."
sleep 3
for o in "${offsets[@]}"; do cap "$OUT/finger_$o" "$o"; echo -n "."; done
echo
chown -R swp:swp "$OUT"
echo "Done, lift your finger. Tell Claude."
