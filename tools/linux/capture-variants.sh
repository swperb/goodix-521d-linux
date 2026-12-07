#!/bin/bash
# Raw frames under different capture settings, finger already on the sensor.
# Run as root (sudo). Each round goes in cap/v-<name>/.
set -u
B=/home/swp/.cache/fingerprint-work/libfprint-up/build
OUT=/home/swp/.cache/fingerprint-work/cap
rounds=(
  "new-43     right legacy-no 0x43"
  "legacy-43  right legacy    0x43"
  "new-45     right legacy-no 0x45"
  "new-43b    right legacy-no 0x43"
  "new-left   left  legacy-no 0x43"
  "new-empty  none  legacy-no 0x43"
)
for r in "${rounds[@]}"; do
  read -r name finger cali b0 <<<"$r"
  dir=$OUT/v-$name; rm -rf "$dir"; mkdir -p "$dir"
  echo
  if [[ $finger == none ]]; then
    echo ">>> Round $name: do NOT touch the sensor. Capturing in 3 s..."
    sleep 3
  else
    echo ">>> Round $name: put your $finger index finger on the sensor NOW and keep it there..."
    sleep 3
  fi
  timeout 15 systemd-run --pipe --wait --quiet \
    -p LoadCredentialEncrypted=goodix-psk -p WorkingDirectory="$dir" \
    -E LD_LIBRARY_PATH=$B/libfprint -E GOODIX_DUMP_DIR="$dir" \
    -E GOODIX_CALI=$cali -E GOODIX_IMG_B0=$b0 -E G_MESSAGES_DEBUG=all \
    $B/examples/img-capture >"$dir/log" 2>&1
  echo "    got $(ls "$dir"/frame-*.pgm 2>/dev/null | wc -l) frames. Lift your finger."
  sleep 2
done
chown -R swp:swp "$OUT"
echo
echo "Done. Tell Claude."
