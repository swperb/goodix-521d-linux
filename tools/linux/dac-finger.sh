#!/bin/bash
# Finger half of the DAC sweep: waits for Enter before each capture. Run as root.
set -u
B=/home/swp/.cache/fingerprint-work/libfprint-up/build
OUT=/home/swp/.cache/fingerprint-work/cap/dac
offsets=(0 16 32 40 48)
for o in "${offsets[@]}"; do
  d=$OUT/finger_$o; rm -rf "$d"; mkdir -p "$d"
  read -rp ">>> Put your right index finger on the sensor, keep it there, and press Enter... " _
  timeout 15 systemd-run --pipe --wait --quiet \
    -p LoadCredentialEncrypted=goodix-psk -p WorkingDirectory="$d" \
    -E LD_LIBRARY_PATH=$B/libfprint -E GOODIX_DUMP_DIR="$d" -E GOODIX_DAC_OFFSET="$o" \
    $B/examples/img-capture >"$d/log" 2>&1
  echo "    captured. You can lift your finger."
done
d=$OUT/empty_40; rm -rf "$d"; mkdir -p "$d"
read -rp ">>> Last one with NO finger on the sensor: press Enter... " _
timeout 15 systemd-run --pipe --wait --quiet -p LoadCredentialEncrypted=goodix-psk -p WorkingDirectory="$d" \
  -E LD_LIBRARY_PATH=$B/libfprint -E GOODIX_DUMP_DIR="$d" -E GOODIX_DAC_OFFSET=40 $B/examples/img-capture >"$d/log" 2>&1
chown -R swp:swp "$OUT"
echo "Done. Tell Claude."
