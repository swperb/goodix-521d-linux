#!/bin/bash
# Verify the sensor auto-reset recovery on real hardware (build tree, nothing
# installed). GOODIX_TEST_FAIL_ACTIVATION makes the driver's first activation
# fail once; the driver should then reset the sensor over USB, retry, and the
# verify should still match. Reuses the last build-tree enrolment. Run with sudo.
set -eu
C=$(getent passwd "${SUDO_USER:-$USER}" | cut -d: -f6)/.cache/fingerprint-work
B=$C/libfprint-up/build
W=$C/live-engine
echo "=============================================================="
echo " When it prints 'Scan your finger now', touch the sensor with"
echo " your enrolled right-index finger."
echo " Watch for: 'resetting it and retrying'  then  'verify-match'."
echo "=============================================================="
echo
stdbuf -oL -eL systemd-run --pipe --wait --quiet \
  -p LoadCredentialEncrypted=goodix-psk -p WorkingDirectory="$W" \
  -E LD_LIBRARY_PATH="$B/libfprint" \
  -E GOODIX_ENGINE_HELPER="$B/libfprint/goodix-engine-helper" \
  -E GOODIX_ENGINE_ROOT="$W/engine" \
  -E GOODIX_TEST_FAIL_ACTIVATION=1 \
  -E G_MESSAGES_DEBUG=libfprint-goodixtls52xd \
  "$B/examples/verify"
