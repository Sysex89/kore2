#!/bin/sh
# Build ../kore2-probe-<version>.tar.gz from tools/. Bump tools/VERSION and
# tools/CHANGELOG first.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
v=$(cat "$here/VERSION")
d=$(mktemp -d)
mkdir "$d/kore2-probe-$v"
make -C "$here/../fw" >/dev/null
cp "$here/../fw/build/m0.ihx" "$d/kore2-probe-$v/"
cp "$here"/kore2_probe.c "$here"/kore2_info.c "$here"/kore2_a0.c "$here"/kore2_i2c.c "$here"/kore2_load.c "$here"/Makefile "$here"/VERSION \
   "$here"/CHANGELOG "$here"/README.txt "$d/kore2-probe-$v/"
tar -C "$d" -czf "$here/../kore2-probe-$v.tar.gz" "kore2-probe-$v"
rm -rf "$d"
echo "$here/../kore2-probe-$v.tar.gz"
