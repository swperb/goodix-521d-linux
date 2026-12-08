#!/bin/bash
# Live test of matching with Goodix's own engine through libfprint (build
# tree, nothing installed): enrol one finger, then verify it. With
# --verify-only, reuse the last enrolment. Run with sudo. Uses the device key credential (goodix-psk) like the
# capture scripts, and the engine files copied by fetch-goodix-engine.sh.
set -eu -o pipefail
C=$(getent passwd "${SUDO_USER:-$USER}" | cut -d: -f6)/.cache/fingerprint-work
B=$C/libfprint-up/build
W=$C/live-engine
mkdir -p "$W/engine"
trap 'chown -R "${SUDO_USER:-root}": "$W"' EXIT
cp -u "$C/winblob/GoodixEngineAdapter.dll" "$C/winblob/goodix.dat" "$W/engine/"
chmod 700 "$W"
echo "=== $(date)" | tee -a "$W/out" >>"$W/log"

# Reset the sensor first: if an earlier run was killed mid-scan its firmware
# can stop answering ("Command timed out" during activation).
usb_reset() {
  for d in /sys/bus/usb/devices/*; do
    [[ -f $d/idVendor && $(<"$d/idVendor"):$(<"$d/idProduct") == 27c6:521d ]] || continue
    echo 0 >"$d/authorized"; sleep 1; echo 1 >"$d/authorized"; sleep 2
    return
  done
}
usb_reset

run() {
  systemd-run --pipe --wait --quiet \
    -p LoadCredentialEncrypted=goodix-psk -p WorkingDirectory="$W" \
    -E LD_LIBRARY_PATH="$B/libfprint" \
    -E GOODIX_ENGINE_HELPER="$B/libfprint/goodix-engine-helper" \
    -E GOODIX_ENGINE_ROOT="$W/engine" \
    -E G_MESSAGES_DEBUG=libfprint-goodixtls52xd \
    stdbuf -oL "$B/examples/$1" 2> >(tee -a "$W/log" | grep --line-buffered -oE "(failed with error|Verify|MATCH).*" >&2) | tee -a "$W/out" | grep --line-buffered -v -e DEBUG -e '^$'
}

# Menu answers are fed in so the sensor is activated right after it is
# opened (finger 6 = right index; "n" = replace, don't update).
answers() { printf '6\n'; for ((i = 1; i < $1; i++)); do printf '%s\n' "${2:-y}"; done; printf 'n\n'; }

if [[ ${1:-} != --verify-only ]]; then
  echo "== Enrol your RIGHT INDEX finger: touch the power button 16 times,"
  echo "   lifting and shifting a little between touches."
  printf '6\nn\n' | run enroll || { echo "Enrol failed; see $W/log"; exit 1; }
fi
echo
echo "== Verify with the SAME finger (right index): 6 touches."
answers 6 | run verify || true
echo
echo "== Now verify with a DIFFERENT finger (any other): 4 touches."
answers 4 | run verify || true
echo
echo "Done. Log: $W/log"
