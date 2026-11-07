# midi/: fw-B, class-compliant USB-MIDI firmware for the KORE 2

A firmware for the KORE 2's FX2LP that makes it a USB-MIDI 1.0 class device on USB ID `1209:0001` (pid.codes' test PID, for now), so the OS's own MIDI driver runs it. It has two ports: "Controls" (the panel) and "MIDI DIN" (the 5-pin jacks). Plan, decisions and milestones are in [MILESTONES.md](MILESTONES.md). It runs from RAM only: it is loaded through the stock firmware, and a power cycle brings stock back. Nothing here writes the EEPROM.

This tree is separate from `fw/` (fw-A, the stock-compatible clone). It started from copies of fw-A's proven drivers, each naming its source commit.

## Build and test

```
make -C midi          # build/b0.ihx (needs sdcc)
make -C midi test     # host tests under gcc
make -C midi sim      # the real image in ucsim (s51, from the sdcc package)
```

## Running B0 on the unit

B0 enumerates as USB-MIDI and sends every event back on the port it came in on. It does not touch the panel: no LEDs, no LCD, no PSoC.

1. Build the loader: `make -C tools`. Plug the KORE 2 in, so stock is running (`lsusb -d 17cc:4712`).
2. Load: `sudo tools/kore2_load load midi/build/b0.ihx --yes-load-ram`.
3. After about 2 s: `lsusb -d 1209:0001 -v` shows the device with bcdDevice `b0.00`, and `journalctl -k | tail -20` shows `snd-usb-audio` binding to it.
4. `amidi -l` lists the device (`KORE 2 MIDI`) with two ports: `hw:N,0,0` (Controls) and `hw:N,0,1` (MIDI DIN).
5. Echo, on each port:
   ```
   amidi -p hw:N,0,0 -S "90 3C 7F" -d -t 1
   amidi -p hw:N,0,1 -S "F0 7D 01 02 03 04 05 F7" -d -t 1
   ```
   Each prints back what it sent.
6. Optional, the debug block: `sudo tools/kore2_load peek 0x3e00 0x60` (it restarts the image, which re-enumerates). Layout: `common/debug.h`.
7. Unplug and replug: stock is back.

Send back: the output of steps 3 to 6, and the kernel log from the load to the replug.
