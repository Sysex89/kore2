#!/bin/sh
# Installs kore2-midi on Linux with systemd: the program, a udev rule and a
# systemd unit, so that every plug-in of a KORE 2 loads fw-B into its RAM.
#   sudo ./install-linux.sh              install (build first: make)
#   sudo ./install-linux.sh --uninstall  remove all three; the next plug-in is NI's firmware again
# DESTDIR=/some/dir puts the files under that directory and touches nothing
# else (no udevadm, no systemctl, no load): for a look at what would go where.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
dest=${DESTDIR:-}
bin=$dest/usr/local/bin/kore2-midi
rule=$dest/etc/udev/rules.d/60-kore2-midi.rules
unit=$dest/etc/systemd/system/kore2-midi@.service

live() { [ -z "$dest" ]; }

if [ "${1:-}" = "--uninstall" ]; then
    rm -f "$rule" "$unit" "$bin"
    if live; then
        udevadm control --reload
        systemctl daemon-reload
    fi
    echo "kore2-midi removed. Unplug the KORE 2 and plug it in again: it starts NI's firmware."
    exit 0
fi
[ $# -eq 0 ] || { echo "usage: $0 [--uninstall]" >&2; exit 1; }

[ -x "$here/build/kore2-midi" ] || { echo "build it first: make -C $here" >&2; exit 1; }
if live && [ "$(id -u)" -ne 0 ]; then
    echo "run it as root: sudo $0" >&2
    exit 1
fi
if live && ! command -v systemctl >/dev/null 2>&1; then
    echo "no systemd here: the rule starts the loader through systemd (README.md, 'Without systemd')" >&2
    exit 1
fi
install -D -m 755 "$here/build/kore2-midi" "$bin"
install -D -m 644 "$here/linux/60-kore2-midi.rules" "$rule"
install -D -m 644 "$here/linux/kore2-midi@.service" "$unit"
"$bin" --version
if live; then
    systemctl daemon-reload
    udevadm control --reload
    echo "installed. A KORE 2 plugged in now loads fw-B; one already plugged in is loaded now:"
    "$bin" once || true
else
    echo "installed under $dest"
fi
