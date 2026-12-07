#!/bin/bash
# Second, cleaner touch dataset for tuning the matcher offline. Run with sudo.
# One finger per block; before each block you type the finger's short code,
# so touches can't land under the wrong label. Touches that show no finger
# are retaken automatically. Resumable: rerun to continue where it stopped.
# Output: ~/.cache/fingerprint-work/dataset2/<finger>/<nn>/frame-000N.pgm
set -u
B=/home/swp/.cache/fingerprint-work/libfprint-up/build
OUT=/home/swp/.cache/fingerprint-work/dataset2
plan=(
  "right-index ri 25"
  "right-middle rm 15"
  "left-index li 15"
  "right-thumb rt 10"
)
mean_of() { # mean of the 6th frame, 0-4095
  python3 -c 'import sys;d=open(sys.argv[1],"rb").read()[-10240:];print(sum((d[i]<<8)|d[i+1] for i in range(0,len(d),2))//5120)' "$1"
}
total=0; for p in "${plan[@]}"; do total=$((total + ${p##* })); done
n=0
for p in "${plan[@]}"; do
  read -r finger code count <<<"$p"
  done_here=0
  for ((i = 0; i < count; i++)); do [[ -f $OUT/$finger/$(printf '%02d' "$i")/frame-0009.pgm ]] && done_here=$((done_here + 1)); done
  if ((done_here < count)); then
    echo
    echo "=================================================="
    echo "  NEXT FINGER: ${finger/-/ }   ($count touches)"
    echo "=================================================="
    while true; do
      read -rp "Type '$code' to confirm you're using your ${finger/-/ } finger: " ans
      [[ $ans == "$code" ]] && break
    done
  fi
  for ((i = 0; i < count; i++)); do
    n=$((n + 1))
    d=$OUT/$finger/$(printf '%02d' "$i")
    [[ -f $d/frame-0009.pgm ]] && continue
    while true; do
      rm -rf "$d"; mkdir -p "$d"
      read -rp "[$n/$total] ${finger/-/ }: lift, place it again (a little shifted or turned), keep it there, press Enter... " _
      timeout 15 systemd-run --pipe --wait --quiet \
        -p LoadCredentialEncrypted=goodix-psk -p WorkingDirectory="$d" \
        -E LD_LIBRARY_PATH=$B/libfprint -E GOODIX_DUMP_DIR="$d" \
        $B/examples/img-capture >"$d/log" 2>&1
      if [[ -f $d/frame-0009.pgm ]] && (($(mean_of "$d/frame-0005.pgm") < 3000)); then
        echo "    ok."
        break
      fi
      echo "    no finger in that capture; again."
    done
  done
done
chown -R swp:swp "$OUT"
echo
echo "All done. Tell Claude."
