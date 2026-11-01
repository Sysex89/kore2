#!/bin/sh
# Build ../dist/kore2-libkore2-<version>.tar.gz (sources, tests, README) for sending.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
v=$(cat "$here/VERSION")
mkdir -p "$here/../dist"
out="$here/../dist/kore2-libkore2-$v.tar.gz"
if [ -e "$out" ]; then echo "$out exists; bump VERSION (a sent tarball must not change)" >&2; exit 1; fi
d=$(mktemp -d)
mkdir "$d/kore2-libkore2-$v"
cp -r "$here"/include "$here"/src "$here"/tests "$here"/tools "$here"/Makefile \
      "$here"/README.md "$here"/VERSION "$d/kore2-libkore2-$v/"
tar -C "$d" -czf "$out" "kore2-libkore2-$v"
rm -rf "$d"
echo "$out"
