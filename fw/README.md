# fw: clean-room firmware for the KORE 2 (FX2LP, 8051)

Plan `fw-A`: a stock-compatible clone (same caiaq EP1 protocol, so `libkore2` and `kore2view` work unchanged and act as the test oracle), loaded into **RAM only** from kore2view's firmware column or with `tools/kore2_load`. A replug restores the stock firmware from U101. Nothing here writes the EEPROM or the PSoCs.

Build: `make -C fw` (needs SDCC: `sudo dnf install sdcc` / `sudo apt install sdcc`; Fedora installs the tools as `sdcc-sdcc` and the Makefile finds either name). Images land in `fw/build/*.ihx`.

Tests without a device: `make -C fw test` (the USB, EP1, input, output, LCD and MIDI code under gcc against a mock register file) and `make -C fw sim` (the real M1 to M6 images in SDCC's 8051 simulator, `s51`; M5's takes about ten minutes). `make -C fw splash` renders M5's splash scenes to `build/splash/*.pgm` through the host build.

Layout: `common/` is shared by the images from M1 on (registers, USB/EP0, descriptors, delays; from M2 on also EP1 and the debug block; from M3 on I2C reads and the inputs, switched on by `FWA_INPUTS`; from M4 on I2C writes, the LEDs, the config and the startup animation, switched on by `FWA_OUTPUTS`; from M5 on the LCD bus and command `08` (`FWA_LCD`) and the splash with its drawing kit (`FWA_SPLASH`); from M6 on the MIDI UART and commands `06`/`07` (`FWA_MIDI`)); `m0/` to `m6/` are the images; `tests/` the host and simulator tests. Each clone image reports `bcdDevice` `0xA000` + its milestone.

`eedump/` is a tool image, not a clone step: it reads the boot EEPROM U101 into RAM for the bench to peek and save (`make -C fw` builds `build/eedump.ihx`; `make -C fw sim-eedump` runs it alone in ucsim). It links `common/i2c.c` with `FWA_EEPROM`, which adds a random-address read and nothing that writes (MILESTONES.md "EE").

One rule for every image, found on 2026-11-07: **no initialised `__xdata` or `__pdata` variables** (set them in code). SDCC's startup copies initial values through P2 and `MOVX @Ri`, and the FX2 has no P2: SFR `0xA0` is IOC and `MOVX @Ri` addresses through MPAGE, so the copy writes Port C and page 0 of the code instead. The Makefile fails a link whose map has a non-empty `XINIT` or `PSEG` (`docs/FIRMWARE_NOTES.md` 10.19).

`safemode/` is the second tool image: it hands USB back to the FX2 core, so the chip presents its own built-in device, and the bench then loads NI's firmware from the U101 backup into RAM through that device. It is the test of the "safe mode" idea and a rescue rehearsed with no write (MILESTONES.md "SM"; `make -C fw sim-safemode` runs it alone in ucsim).

Detail, acceptance tests, risks and open decisions for each milestone: [`MILESTONES.md`](MILESTONES.md).

| Milestone | Content | Status |
|---|---|---|
| M0 | Loader (`kore2_load`) and a test image that only counts in RAM (`m0/m0.c`) | passed on the tester's unit (2026-11-01) |
| M1 | USB enumeration: renumerates with stock's descriptors, answers EP0 (`m1/m1.c`, `common/`) | passed on the tester's unit (2026-11-02); replug not yet logged |
| M2 | EP1 core: stock's dispatcher, cmds `01`, `05`, `09`, `0b` (`m2/m2.c`, `common/ep1.c`) | passed on the tester's unit (2026-11-03); `snd-usb-caiaq` binds to it |
| M3 | Inputs: I2C reads of `0x24`/`0x23`/`0x27`, reports `04`/`02`/`03`, commands `02`..`04` (`m3/m3.c`, `common/i2c.c`, `common/inputs.c`) | passed on the tester's unit (2026-11-03) |
| M4 | Outputs: LEDs `0c`, config `0f`, power-up config, startup animation; the first PSoC writes (`m4/m4.c`, `common/outputs.c`) | passed on the tester's unit (2026-11-05); the LED map holds for all 32 indices; the 2026-11-07 build passed again |
| M5 | LCD: stock's reset and cmd `08` on Port D / PC0..PC4, plus fw-A's own splash until the host's first `08` (`m5/m5.c`, `common/lcd.c`, `common/gfx.c`, `common/splash.c`) | passed on the tester's unit (2026-11-07, notes 10.20), after a startup fix (notes 10.19); the first build did not come back after the load (2026-11-06, notes 10.18). Since then the splash draws in slices of about 1 ms (MILESTONES M5), not yet on the unit |
| M6 | MIDI: UART0 at 31,250 baud, MIDI in as report `06`, cmds `06`/`07` (`m6/m6.c`, `common/midi.c`) | passed on the tester's unit (2026-11-07, notes 10.22), MIDI looped through a cable |
| EE | Reads U101, the boot EEPROM, into RAM for the bench to peek; no USB code (`eedump/eedump.c`, `common/i2c.c` with `FWA_EEPROM`). Reads only: no write routine is linked | ran on the tester's unit (2026-11-08, notes 10.24): U101 is an 8 KB part at `0x51`, read twice identically with 0 errors; the bench's header check was too strict (fixed in kore2view, the image is unchanged) |
| SM | Hands EP0 back to the FX2 core (RENUM = 0) and reconnects, so the chip presents its own device; the bench finds it by its USB port, peeks through it, and loads NI's v8 from the U101 backup into RAM through it (`safemode/safemode.c`). Writes CPUCS and USBCS only | passed on the owner's unit (2026-12-02) |

### Tested images

Later milestones may change `common/`, and with it the images of milestones already tested. The tested image stays in git: check out the commit below and `make -C fw` rebuilds it. A commit that changes a tested image says so.

Commit `8e67c31` (2026-11-07) changed every image from M1 on: `common/usb.c` puts stock's sync delay after EP0's byte count, and `common/inputs.c` and `common/splash.c` write TCON's bits one at a time (notes 10.19). M4 and M5 were run on the unit from that commit (the last two rows); M1, M2 and M3 have not been run since and differ from their tested builds. After it, the splash drawn in slices changed M5's image again (MILESTONES M5). M6 includes the sliced splash; its tested image is the one built at `fa488ab` (the last row).

| Image | Tested on the unit | Built from commit | Size | md5 of the `.ihx` |
|---|---|---|---|---|
| `m0.ihx` | 2026-11-01 | `18e5def` | | `f673bd8ab9cb3e4a6340f3a3926cabd6` |
| `m1.ihx` | 2026-11-02 | `bc40814` | 2,258 B | `10807aad42502c0090ff57a5374b41e2` |
| `m2.ihx` | 2026-11-03 | `3ffa103` | 2,727 B | `fad44b3add536880c1d0c5e4936565e6` |
| `m3.ihx` | 2026-11-03 | `856d4ed` | 3,785 B | `8249c27c47096213f441395fed3f6f49` |
| `m4.ihx` | 2026-11-05 | `fc62827` | 4,793 B | `89db1758b2d6fba154bfd8d3e31dce83` |
| `m4.ihx` | 2026-11-07 | `8e67c31` | 4,805 B | `61665ac166646f851ccefee23f79a0db` |
| `m5.ihx` | 2026-11-07 | `8e67c31` | 11,766 B | `2d8a6c4194ba35442ca6d43c08adc6fd` |
| `m6.ihx` | 2026-11-07 | `fa488ab` | 13,623 B | `bae633ec109f632dfe69d967c5537d32` |
| `eedump.ihx` | 2026-11-08 | `29a0692` | 1,311 B | `d00a7935b8df97a12c5bd52b55d65d2d` |
| `safemode.ihx` | 2026-12-02 (owner's unit) | `8748413` | 462 B | `ffbf4cfcee5f5ab0128a891d47bbe4e9` |

## M0 run order (on the unit)

Easiest: `kore2view --detach`, pick `m0.ihx`, LOAD twice, wait for the checks, replug, press a button (`kore2view/README.md`, "Firmware bench"). Or by hand with the CLI (`tools/README.txt` step 6):

`kore2_load peek` -> `kore2_load ramtest --yes-write-ram` -> `kore2_load load build/m0.ihx --yes-load-ram` -> `kore2_load peek 0x3e00 16` (expect `K2M0`, boots 1, counter above 0) -> replug.

M0 touches no port and no peripheral. SDCC's startup code contains a write to SFR `0xA0` (IOC on the FX2), but only inside init loops whose length is the constant 0, so it is never executed; this was checked in the listing, not on hardware. M0 does not touch CPUCS, so it runs at the clock stock left: 24 MHz on the tester's unit (measured from the count rate, `docs/FIRMWARE_NOTES.md` 10.8). Later milestones set the clock themselves.

## M1 run order (on the unit)

`kore2view --detach`, pick `m1.ihx`, LOAD twice. The KORE 2 drops off the bus for about 1.5 s and comes back as `bcdDevice a0.01` with the panel dark (no EP1 yet); the bench compares its descriptors with the stock ones it read before the load, peeks the debug block, then asks for a replug. By hand: `kore2_load load build/m1.ihx --yes-load-ram`, then `lsusb -v -d 17cc:4712` (expect `bcdDevice a0.01`, the serial placeholder, everything else as stock), `kore2_load peek 0x3e00 146`, replug.

## M2 run order (on the unit)

`kore2view --detach`, pick `m2.ihx`, LOAD twice. Before the load the bench pauses the live view and plays a short EP1 script at the stock firmware (all no-ops on v8), then loads, waits for `bcdDevice a0.02`, plays the same script at the clone and compares every reply; then 20 `01`s back to back, then a peek. The panel stays dark (no input before M3). By hand: `kore2_load load build/m2.ihx --yes-load-ram`, then `kore2_info --detach` (expect the same 15-byte `01` reply as stock), `kore2_load peek 0x3e00 186`, replug.

## M3 run order (on the unit)

`kore2view --detach`, pick `m3.ihx`, LOAD twice, and do not touch the controls until the bench asks. Before the load it plays M2's EP1 script at stock, reads stock's three input blocks and listens to its reports at rest for 5 s. Then it loads, waits for `bcdDevice a0.03`, does the same at the clone and compares, and peeks the debug block (which restarts the clone). Once the live view shows the clone, press a button, touch and turn a knob, and turn the wheel; the panel should light as it does under stock. Then replug and press a button. By hand: `kore2_load load build/m3.ihx --yes-load-ram`, `kore2ctl record` (expect `04` about every second at rest), `kore2_load peek 0x3e00 216`, replug.

## M4 run order (on the unit)

`kore2view --detach`, pick `m4.ihx`, LOAD twice, hands off. As M3, plus `0c` all off and NI's default `0f` sent to stock and to the clone. Then, after the peek, a walk through the 32 LEDs while the screen marks the control each should light. The person answers with PLAY (all matched) or STOP on the KORE 2, then does the controls, then replugs. The panel plays the startup animation each time the clone starts. The exact bytes written are listed in MILESTONES.md M4. By hand: `kore2_load load build/m4.ihx --yes-load-ram` (watch the animation), `kore2ctl --detach led <i> 63` for one LED (all others off), `kore2_load peek 0x3e00 276`, replug.

## M5 run order (on the unit)

`kore2view --detach`, pick `m5.ihx`, LOAD twice, hands off. As M4, plus `08 00 00` sent to stock and to the clone. At each start the clone plays the light sweep, then lights the display's backlight and shows its splash (animated scenes and messages); the bench's `08 00 00` ends the splash, and the peek's restart starts it again. After the LED walk and its answer, the bench lights the backlight and asks whether the splash shows (PLAY or STOP), then sends NI's LCD init and a test picture, draws the same picture on screen, and asks whether they match. Then the controls and the replug. The exact bytes written are listed in MILESTONES.md M5. By hand: `kore2_load load build/m5.ihx --yes-load-ram` (watch the sweep, then the splash; under `snd-usb-caiaq` it keeps playing), `kore2_load peek 0x3e00 292`, replug.

## SM run order (on the unit)

`kore2view --detach`, pick `safemode.ihx`, LOAD twice, hands off until the bench asks. The panel goes dark. The bench waits for the chip's own device on the same USB port, peeks through it (which restarts the image, so it comes back once more), reads the newest `u101-*.bin` next to the app (the backup `eedump.ihx` saved; `--backup FILE` names another), loads the firmware in it into RAM, and asks for a button press once that firmware is on the bus as `17cc:4712`: the panel should behave as after a plug-in, startup lights and all. Then the replug. MILESTONES.md "SM" has what each check means.

## EE run order (on the unit)

`kore2view --detach`, pick `eedump.ihx`, LOAD twice, hands off. The panel goes dark (no USB code, like M0). After 3 s the bench peeks the 8 KB buffer and the status block in one hold, checks the chip (expected `0x51`, two address bytes, an 8 KB part), the checksum and the `C2` boot header, peeks again 3 s later and compares, writes `u101-<date>-<time>.bin` next to the app, then asks for a replug. **The file holds the unit's serial number: send it to the project owner only.** By hand: `kore2_load load build/eedump.ihx --yes-load-ram`, wait 3 s, `kore2_load peek 0x1800 0x2638 --out u101-raw.bin` (the first 8 KB are the EEPROM, the last 0x38 bytes the status block, `eedump/eedump.h`), replug. MILESTONES.md "EE" lists exactly what goes on the I2C bus.

## M6 run order (on the unit)

If there is a MIDI cable, plug it from the KORE 2's MIDI OUT into its own MIDI IN first; nothing else on either port. `kore2view --detach`, pick `m6.ihx`, LOAD twice, hands off. As M5, plus `06 00` and then `07 00 05 F0 7D 4B 32 F7` (a SysEx for nobody, manufacturer `7D`) sent to stock and to the clone. With the cable the five bytes come straight back as MIDI in, which is the "MIDI loop" check; without it that check is skipped and everything else still runs. The exact bytes written are listed in MILESTONES.md M6. By hand: `kore2_load load build/m6.ihx --yes-load-ram`, `kore2_load peek 0x3e00 308`, replug.
