#!/bin/sh
# touch_scan.sh: read-only PSoC snapshot sequence for the KORE 2 (FIRMWARE_NOTES.md 10.5).
#
# Run from the kore2-probe directory, after `make`:
#   sudo ./touch_scan.sh
# It only calls ./kore2_i2c read/snapshot (reads of I2C 0x23..0x27, no writes),
# and writes everything it prints to touch_scan-<date>.log. Send that file back.
#
# Hands off the knobs during the "rest" steps. For the touch steps, put a
# fingertip on the TOP of the named knob and keep it there without turning it.
# Knobs are numbered 1..8 left to right, top row first if there are two rows;
# if your numbering differs, say so in your reply.
set -u

here=$(cd "$(dirname "$0")" && pwd)
tool="$here/kore2_i2c"
log="touch_scan-$(date +%Y%m%d-%H%M%S).log"

if [ ! -x "$tool" ]; then
    echo "kore2_i2c not found next to this script; run make first" >&2
    exit 1
fi

# Everything printed is also appended to the log file.
say() { printf '%s\n' "$*" | tee -a "$log"; }
run() {
    # run <args...>: show the command, then its output, on screen and in the log.
    { printf '$ kore2_i2c --detach %s\n' "$*"; "$tool" --detach "$@" 2>&1; } | tee -a "$log"
}
pause() {
    printf '%s  [Enter to continue] ' "$1"
    read -r _
    printf '(%s)\n' "$1" >> "$log"
}

say "touch_scan started $(date -Is) on $(uname -sr)"
"$tool" --version 2>&1 | tee -a "$log"

say ""
say "== 1. Rest: hands off everything =="
pause "Hands off all knobs and buttons."
run snapshot
for i in 1 2 3; do run read 0x24 32; done
for i in 1 2 3; do run read 0x27 32; done
run read 0x23 32

say ""
say "== 2. Touch each knob (do not turn) =="
n=1
while [ "$n" -le 8 ]; do
    pause "Put a fingertip on the TOP of knob $n and hold it there, no turning."
    say "-- knob $n touched --"
    for i in 1 2 3; do run read 0x24 32; done
    pause "Release knob $n."
    say "-- knob $n released --"
    run read 0x24 32
    n=$((n + 1))
done

say ""
say "== 3. Rest again =="
pause "Hands off everything again."
for i in 1 2 3; do run read 0x24 32; done
for i in 1 2 3; do run read 0x27 32; done

say ""
say "Done. Please send back: $log"
