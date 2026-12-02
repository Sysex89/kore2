# midi/: fw-B, class-compliant USB-MIDI firmware for the KORE 2

A firmware for the KORE 2's FX2LP that makes it a USB-MIDI 1.0 class device on USB ID `1209:0001` (pid.codes' test PID, for now), so the OS's own MIDI driver runs it. It has two ports: "Controls" (the panel) and "MIDI DIN" (the 5-pin jacks). Plan, decisions and milestones are in [MILESTONES.md](MILESTONES.md). It runs from RAM only: it is loaded through the stock firmware, and a power cycle brings stock back. Nothing here writes the EEPROM.

This tree is separate from `fw/` (fw-A, the stock-compatible clone). It started from copies of fw-A's proven drivers, each naming its source commit.

## Build and test

```
make -C midi          # build/b0.ihx .. build/b4.ihx (needs sdcc)
make -C midi test     # host tests under gcc (the knob and panel tests read ../captures and link libkore2's sources)
make -C midi/loader   # kore2-midi, the loader (B5), with build/b4.ihx built in
make -C midi sim      # the real images in ucsim (s51, from the sdcc package); B2's to B4's runs take some minutes
```

## On the bench (kore2view), from 2026-11-10

`kore2view` lists `midi/build/*.ihx` in its firmware dropdown and runs each image's checks, as it does for fw-A: `sudo kore2view/kore2view --detach`, pick `b0.ihx` .. `b4.ihx`, LOAD twice, wait about 15 s, replug, press a button, SAVE LOG. For B1 on, plug the cable from MIDI OUT to MIDI IN first. The checks and what they send are in `kore2view/README.md` ("Firmware bench"); the log decodes the debug block with every counter named. `b1.ihx` passed on the unit this way on 2026-11-11 (MILESTONES.md, "The bench for fw-B"). The hand-run commands below are the earlier way, kept because they also show the OS's own MIDI ports (`amidi -l`) at work.

## B5: the loader

`loader/` holds `kore2-midi`, which puts fw-B into the KORE 2's RAM at every plug-in, so nobody has to click LOAD (MILESTONES.md B5, `loader/README.md`). On Linux: `make -C midi && make -C midi/loader && sudo midi/loader/install-linux.sh`, then replug; `journalctl -t kore2-midi` shows each load, and `sudo midi/loader/install-linux.sh --uninstall` brings NI's firmware back at the next plug-in. kore2view's dropdown entry "LOADER (b4.ihx)" checks it.

## B4: the display

B4 is B3 plus the LCD. After NI's init it shows `KORE 2`, then the last control sent: its name, its CC and its value. The host takes the display with SysEx on the Controls port, `F0 7D 4B 32 <cmd> ... F7`: `01` pixels (packed 7 into 8), `02` text in the firmware's font, `03` clear, `04` contrast, `05` back to the firmware's view, `06` every LED back to the panel. `common/screen.h` has the protocol, MILESTONES.md (B4) the rest; libkore2 builds the messages (`k2m_lcd_*`).

By hand, after `sudo tools/kore2_load load midi/build/b4.ihx --yes-load-ram`: `amidi -p $CTL -S "F0 7D 4B 32 02 03 00 01 48 49 F7"` writes `HI` in big letters on pages 3-4, `amidi -p $CTL -S "F0 7D 4B 32 03 F7"` clears the display, `amidi -p $CTL -S "F0 7D 4B 32 05 F7"` gives it back.

## B3: the LEDs

B3 is B2 plus the 32 LEDs. After NI's startup sweep each LED follows its own control (a button while held, a ring while its knob is touched; the wheel's LED and the backlight on) until the host sets it by sending that control's CC back on the Controls port, channel 1, value 0..127 for brightness 0..63; the backlight's CC is 89. From then on that LED is the host's until the firmware restarts. MILESTONES.md (B3) has the rules; the tester's steps are in the top README ("Test firmware B3").

By hand, after `sudo tools/kore2_load load midi/build/b3.ihx --yes-load-ram`: `amidi -p $CTL -S "B0 56 7F"` lights Play (CC 86), `amidi -p $CTL -S "B0 59 00"` turns the backlight off (CC 89), `amidi -p $CTL -S "B0 10 40"` sets knob 1's ring to half.

## B2: the controls send MIDI

B2 makes port 1, "Controls", the panel: the buttons, the knobs, their touch sensors, the wheel and the rear jacks are controllers, all on channel 1 (until 2026-11-16 the buttons were notes). The table is in MILESTONES.md (B2) and in `libkore2/include/kore2_midi.h`. Port 2 is the 5-pin jacks, as in B1. It only reads the panel: nothing is written to the LEDs, the display or any PSoC, so the panel stays dark.

On the bench: plug the cable from MIDI OUT to MIDI IN, pick `b2.ihx`, LOAD twice, and keep your hands off the controller while the header says so (about 15 s in all). When the header asks, press a button, touch a knob, turn it, and turn the wheel; then try every control and watch that each lights its own widget in the picture, as under the stock firmware. Then replug, press a button, SAVE LOG.

By hand, after `sudo tools/kore2_load load midi/build/b2.ihx --yes-load-ram`: `aseqdump -p "KORE 2 MIDI"` (or `amidi -p $CTL -d`) prints a line for every control moved, for example `Control change 0, controller 102, value 127` for S1 pressed and `Control change 0, controller 16, value 65` for one step of knob 1 clockwise.

## Running B0 on the unit

B0 enumerates as USB-MIDI and sends every event back on the port it came in on. It does not touch the panel: no LEDs, no LCD, no PSoC.

1. Build the loader: `make -C tools`. Plug the KORE 2 in, so stock is running (`lsusb -d 17cc:4712`).
2. Load: `sudo tools/kore2_load load midi/build/b0.ihx --yes-load-ram`.
3. After about 2 s: `lsusb -d 1209:0001 -v` shows the device with bcdDevice `b0.00`, and `journalctl -k | tail -20` shows `snd-usb-audio` binding to it.
4. `amidi -l` lists the device (`KORE 2 MIDI`) with two ports: `hw:N,0,0` (Controls) and `hw:N,0,1` (MIDI DIN), where N is the card number. Store the two port names in the shell:
   ```
   CTL=$(amidi -l | awk '/KORE 2 MIDI Controls/ {print $2}')
   DIN=$(amidi -l | awk '/KORE 2 MIDI MIDI DIN/ {print $2}')
   ```
5. Echo, on each port:
   ```
   amidi -p $CTL -S "90 3C 7F" -d -t 1
   amidi -p $DIN -S "F0 7D 01 02 03 04 05 F7" -d -t 1
   ```
   Each prints back what it sent.
6. Optional, the debug block: `sudo tools/kore2_load peek 0x3e00 0x80` (it restarts the image, which re-enumerates). Layout: `common/debug.h`.
7. Unplug and replug: stock is back.

Send back: the output of steps 3 to 6, and the kernel log from the load to the replug.

## Running B1 on the unit

B1 makes port 2 the 5-pin jacks: what the host sends to port 2 goes out of MIDI OUT, and what comes in on MIDI IN goes to the host on port 2. Port 1 still echoes, as in B0. It does not touch the panel. You need the cable from MIDI OUT to MIDI IN, as for fw-A's M6.

1. Plug the cable from MIDI OUT to MIDI IN. Plug the KORE 2 in, so stock is running (`lsusb -d 17cc:4712`).
2. Load: `sudo tools/kore2_load load midi/build/b1.ihx --yes-load-ram`.
3. After about 2 s: `lsusb -d 1209:0001 -v | grep -E 'bcdDevice|iProduct'` shows bcdDevice `b0.01`; `amidi -l` lists the two ports as for B0 (`hw:N,0,0` Controls, `hw:N,0,1` MIDI DIN, where N is the card number). Then, in the same shell, store the two port names for the steps below:
   ```
   CTL=$(amidi -l | awk '/KORE 2 MIDI Controls/ {print $2}')
   DIN=$(amidi -l | awk '/KORE 2 MIDI MIDI DIN/ {print $2}')
   echo $CTL $DIN
   ```
   It prints two port names, such as `hw:0,0,0 hw:0,0,1`.
4. Through the cable, on port 2:
   ```
   amidi -p $DIN -S "90 3C 7F" -d -t 1
   amidi -p $DIN -S "F0 7D 01 02 03 04 05 F7" -d -t 1
   ```
   Each prints back what it sent: this time it went out of MIDI OUT and came back in on MIDI IN.
5. A long SysEx through the cable (2,003 bytes, about 0.7 s on the wire):
   ```
   python3 -c 'import sys; sys.stdout.buffer.write(bytes([0xF0, 0x7D]) + bytes(i & 0x7F for i in range(2000)) + bytes([0xF7]))' > /tmp/long.syx
   amidi -p $DIN -s /tmp/long.syx -r /tmp/back.syx -t 2
   cmp /tmp/long.syx /tmp/back.syx && echo same
   ```
6. Port 1 still echoes: `amidi -p $CTL -S "90 3C 7F" -d -t 1`.
7. Unplug the cable from MIDI IN and repeat the note of step 4: nothing comes back.
8. The debug block: `sudo tools/kore2_load peek 0x3e00 0x80` (it restarts the image). From byte 0x60 on: bytes in and out on the jacks, events each way, how often the host waited, then dropped, stray, cut and framing-error counts (all four should be 0), the receive ring's peak, and the last 8 bytes each way. Layout: `common/debug.h`.
9. Unplug and replug: stock is back.

Send back: the output of steps 3 to 8, and the kernel log from the load to the replug (`sudo journalctl -k | tail -60`).

## Tested images

An image that ran on the unit, as it was built then. A later change to `common/` rebuilds it; the source of a tested image is in git.

| Image | Commit | md5 | On the unit |
|---|---|---|---|
| B0 | `0f7696f` | `d557ad41175d8dcaeb349cdcbd03d451` | 2026-11-07, passed (MILESTONES.md B0) |
| B1 | `b8e4743` | `777ccf8e1015690824d93c72f076e587` | 2026-11-08, passed (MILESTONES.md B1) |
| B3 | `2393000` | `90b6782fd5ad525d98d1c5ed7904ec2d` | 2026-11-16, 12 of 13: no knob turn (MILESTONES.md B3, notes 10.28) |
| B4 | `367278f` | `68c3a7304139027b834562bc5e2af6a4` | 2026-11-16, 14 of 15: no knob turn (MILESTONES.md B4, notes 10.28) |
| B4 | `255315f` | `e40a4c13ac2bf8dca1bea35f50b13518` | 2026-11-17, 14 of 15: the knobs work through the encoder poll; one knob event at rest, taken by the bench for echo (MILESTONES.md B4, notes 10.29) |
| B4 | `255315f` | `e40a4c13ac2bf8dca1bea35f50b13518` | 2026-11-18, 15 of 15, with `d64a7af`'s bench: no event at rest (MILESTONES.md B4, notes 10.30) |
| B4 in `kore2-midi` 0.1.0 | `8748413` | `e40a4c13ac2bf8dca1bea35f50b13518` | 2026-12-02, the owner's unit: the loader check (B5), 7 of 7, with the unit file's `%i` fix (MILESTONES.md B5, notes 10.32) |
