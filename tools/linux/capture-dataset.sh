#!/bin/bash
# Collect a labelled set of touches for tuning the matcher offline. Run as root
# (sudo). Each touch is one img-capture run, its raw frames saved to
# ~/.cache/fingerprint-work/dataset/<finger>/<n>/. Lift and shift your finger a
# little between touches, as you would in normal use.
set -u
B=/home/swp/.cache/fingerprint-work/libfprint-up/build
OUT=/home/swp/.cache/fingerprint-work/dataset
plan=(
  "right-index 16"
  "left-index 8"
  "right-thumb 8"
  "right-middle 8"
)
total=0; for p in "${plan[@]}"; do total=$((total + ${p#* })); done
n=0
for p in "${plan[@]}"; do
  finger=${p% *}; count=${p#* }
  echo
  echo "=== ${finger/-/ } finger, $count touches ==="
  for ((i = 0; i < count; i++)); do
    n=$((n + 1))
    d=$OUT/$finger/$(printf '%02d' "$i")
    [[ -f $d/frame-0009.pgm ]] && continue # already captured: resume
    rm -rf "$d"; mkdir -p "$d"
    read -rp "[$n/$total] Put your ${finger/-/ } finger on the sensor, keep it there, press Enter... " _
    timeout 15 systemd-run --pipe --wait --quiet \
      -p LoadCredentialEncrypted=goodix-psk -p WorkingDirectory="$d" \
      -E LD_LIBRARY_PATH=$B/libfprint -E GOODIX_DUMP_DIR="$d" \
      $B/examples/img-capture >"$d/log" 2>&1
    echo "    captured. Lift your finger."
  done
done
chown -R swp:swp "$OUT"
echo
echo "Done. Tell Claude."
