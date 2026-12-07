#!/bin/bash
# Build the offline harness against a built libfprint tree with the goodixtls
# patch applied: LIBFPRINT=/path/to/libfprint (with build/ inside).
# It reuses the driver's own image pipeline (cut out of goodix52xd.c), so it
# tests exactly what the driver sends to the matcher.
set -eu
cd "$(dirname "$0")"
L=${LIBFPRINT:-$HOME/.cache/fingerprint-work/libfprint-up}
sed -n '/^#define GOODIX52XD_BACKGROUND_FILE/,/^static void scan_on_read_img/p' \
  "$L/libfprint/drivers/goodixtls/goodix52xd.c" | head -n -1 >pipeline.inc
I="-I. -I$L/libfprint -I$L/build/libfprint -I$L/build $(find "$L/libfprint/nbis" -name '*.h' -printf '-I%h\n' | sort -u | tr '\n' ' ')"
gcc -O2 -o harness harness.c $I $(pkg-config --cflags glib-2.0 gobject-2.0 gio-2.0 gusb) \
  -Wl,--start-group "$L"/build/libfprint/libfprint-2.so.2.0.0.p/*.o \
  "$L/build/libfprint/libfprint-private.a" "$L/build/libfprint/libfprint-drivers.a" \
  "$L/build/libfprint/libnbis.a" -Wl,--end-group \
  $(pkg-config --libs glib-2.0 gobject-2.0 gio-2.0 gmodule-2.0 gusb gudev-1.0 openssl pixman-1 nss cairo 2>/dev/null) -lm -lpthread
echo "built $(pwd)/harness"
