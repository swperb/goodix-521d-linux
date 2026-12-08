#!/bin/bash
# Copy Goodix's Windows fingerprint engine from this laptop's own Windows
# partition, for local use only (never redistribute these files). Read-only
# mount; nothing on Windows changes. Run with sudo.
# Installs GoodixEngineAdapter.dll and goodix.dat where libfprint's
# goodix-engine-helper looks for them (/var/lib/fprint/goodix-engine, root
# only), and keeps a copy of everything in the user's cache for analysis.
#   fetch-goodix-engine.sh [/dev/WINDOWS_PARTITION] [user]
set -eu
DEV=${1:-/dev/nvme1n1p2}
USER_NAME=${2:-${SUDO_USER:-$USER}}
OUT=$(getent passwd "$USER_NAME" | cut -d: -f6)/.cache/fingerprint-work/winblob
MNT=$(mktemp -d)
mount -t ntfs3 -o ro "$DEV" "$MNT"
trap 'umount "$MNT"; rmdir "$MNT"' EXIT
mkdir -p "$OUT"
PKG=$(ls -d "$MNT"/Windows/System32/DriverStore/FileRepository/wbdiusb.inf_amd64_* | head -1)
cp -v "$PKG"/GoodixEngineAdapter.dll "$PKG"/wbdi.dll "$PKG"/SessionService.exe "$PKG"/wbdiusb.inf "$OUT"/
cp -v "$MNT"/ProgramData/Goodix/goodix.dat "$OUT"/
chown -R "$USER_NAME": "$OUT"
chmod 700 "$OUT"
sha256sum "$OUT"/*
echo "Copied to $OUT"

ENGINE=/var/lib/fprint/goodix-engine
install -d -m 700 -o root -g root /var/lib/fprint "$ENGINE"
install -m 600 -o root -g root "$OUT"/GoodixEngineAdapter.dll "$OUT"/goodix.dat "$ENGINE"/
echo "Installed the engine for fprintd in $ENGINE"
