#!/bin/bash
# Install fingerprint matching with Goodix's own algorithm for fprintd:
#   1. the libfprint-git package built from ../../libfprint (7.2 or later),
#   2. the engine files from this machine's Windows install, already copied
#      to the cache by fetch-goodix-engine.sh, into /var/lib/fprint/goodix-engine,
#   3. a restart of fprintd so it loads the new library.
# Run with sudo:  install-goodix-engine.sh [PACKAGE.pkg.tar.zst]
# Afterwards, as your user: fprintd-delete "$USER"; fprintd-enroll; fprintd-verify
# (prints from before 7.2 can't be used by the new matcher).
set -eu
C=$(getent passwd "${SUDO_USER:-$USER}" | cut -d: -f6)/.cache/fingerprint-work
PKG=${1:-$(ls -t "$C"/pkg/libfprint-git-1:*-x86_64.pkg.tar.zst | head -1)}

for f in GoodixEngineAdapter.dll goodix.dat; do
  [[ -f $C/winblob/$f ]] || { echo "Missing $C/winblob/$f: run fetch-goodix-engine.sh first"; exit 1; }
done

pacman -U --noconfirm "$PKG"

ENGINE=/var/lib/fprint/goodix-engine
install -d -m 700 -o root -g root "$ENGINE"
install -m 600 -o root -g root "$C"/winblob/GoodixEngineAdapter.dll "$C"/winblob/goodix.dat "$ENGINE"/
sha256sum "$ENGINE"/GoodixEngineAdapter.dll "$ENGINE"/goodix.dat

# fprintd is started on demand over D-Bus; stopping it is enough.
systemctl stop fprintd.service || true
echo
echo "Installed. Now, as your user (no sudo):"
echo "  fprintd-delete $SUDO_USER     # old prints from the previous matcher"
echo "  fprintd-enroll                # right index, about 18 touches"
echo "  fprintd-verify"
