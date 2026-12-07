#!/bin/bash
# Mount the Windows partition read-only at /mnt/win so the Goodix driver's
# files and the registry hives can be read. Read-only: nothing on Windows
# changes. Run with sudo. Unmount with: sudo umount /mnt/win
set -eu
DEV=${1:-/dev/nvme1n1p2}
mkdir -p /mnt/win
mountpoint -q /mnt/win || mount -t ntfs3 -o ro,uid=1000,gid=1000 "$DEV" /mnt/win
ls /mnt/win
echo "Mounted $DEV read-only at /mnt/win. Tell Claude."
