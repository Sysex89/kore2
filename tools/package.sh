#!/bin/sh
# Build ../dist/kore2-probe-<version>.tar.gz from tools/. Bump tools/VERSION and
# tools/CHANGELOG first.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
v=$(cat "$here/VERSION")
mkdir -p "$here/../dist"
out="$here/../dist/kore2-probe-$v.tar.gz"
if [ -e "$out" ]; then echo "$out exists; bump VERSION (a sent tarball must not change)" >&2; exit 1; fi
d=$(mktemp -d)
mkdir "$d/kore2-probe-$v"
make -C "$here/../fw" >/dev/null
cp "$here/../fw/build/m0.ihx" "$d/kore2-probe-$v/"
cp "$here"/kore2_probe.c "$here"/kore2_info.c "$here"/kore2_a0.c "$here"/kore2_i2c.c "$here"/kore2_load.c "$here"/Makefile "$here"/VERSION \
   "$here"/CHANGELOG "$here"/README.txt "$d/kore2-probe-$v/"
cp "$here"/../libkore2/include/kore2_fx2.h "$here"/../libkore2/src/kore2_fx2.c "$here"/../libkore2/src/kore2_ihex.c \
   "$d/kore2-probe-$v/"
tar -C "$d" -czf "$out" "kore2-probe-$v"
rm -rf "$d"
echo "$out"
