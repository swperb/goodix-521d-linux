#!/bin/bash
# One capture with full libfprint debug output in cap/debug.log.
B=/home/swp/.cache/fingerprint-work/libfprint-up/build
D=/home/swp/.cache/fingerprint-work/cap/debug
mkdir -p $D && rm -f $D/*
systemd-run --pipe --wait --quiet \
  -p LoadCredentialEncrypted=goodix-psk -p WorkingDirectory=$D \
  -E LD_LIBRARY_PATH=$B/libfprint -E G_MESSAGES_DEBUG=all -E GOODIX_DUMP_DIR=$D \
  $B/examples/img-capture > $D/debug.log 2>&1
chown -R swp:swp $D
echo "Done: $(grep -c . $D/debug.log) log lines, $(ls $D/frame-*.pgm 2>/dev/null | wc -l) frames. Tell Claude."
