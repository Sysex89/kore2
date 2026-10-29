#!/bin/sh
# Build ../kore2-libkore2-<version>.tar.gz (sources, tests, README) for sending.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
v=$(cat "$here/VERSION")
d=$(mktemp -d)
mkdir "$d/kore2-libkore2-$v"
cp -r "$here"/include "$here"/src "$here"/tests "$here"/tools "$here"/Makefile \
      "$here"/README.md "$here"/VERSION "$d/kore2-libkore2-$v/"
tar -C "$d" -czf "$here/../kore2-libkore2-$v.tar.gz" "kore2-libkore2-$v"
rm -rf "$d"
echo "$here/../kore2-libkore2-$v.tar.gz"
