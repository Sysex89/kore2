# firmware: the KORE 2 as a USB-MIDI device (fw-B)

A firmware for the KORE 2's USB chip (a Cypress FX2LP, an 8051) that makes the controller a USB-MIDI 1.0 class device. The operating system's own MIDI driver runs it: no NI software, no caiaq driver. It shows up as `KORE 2 MIDI` on USB ID `1209:0001` (pid.codes' test PID, for now) with two ports:

- **Controls**: the panel. The buttons, knobs, knob touches, the wheel and the rear pedal jacks send controllers; the host sets the lights with the same controllers and draws on the display with SysEx.
- **MIDI DIN**: the 5-pin jacks. What the host sends to it goes out of MIDI OUT, and what comes in on MIDI IN goes to the host.

It runs from RAM only. NI's firmware still boots from the controller's EEPROM at every power-up, and the firmware here is loaded on top of it through the FX2's `0xA0` request; unplugging brings NI's firmware back. Nothing here writes the EEPROM. `MILESTONES.md` has the design decisions and the record of each step (B0..B5).

## Two paths

The FX2 has no flash. At power-up its boot ROM copies a firmware from the 8 KB EEPROM U101 into RAM, and U101 holds NI's. fw-B can take over in two ways, and this directory builds an image for each from the same `common/` code:

| | Path A: loaded | Path B: stored |
|---|---|---|
| Image | `full/b4.c` → `build/b4.ihx`: everything (controls, lights, display, DIN), 15,021 bytes of code | `stored/s1.c` → `build/s1.ihx`: a cut that can fit U101 (first cut: controls and DIN), 9,915 bytes of code |
| Gets in by | `loader/kore2-midi`, a program installed on the host like a driver, which loads it into RAM whenever NI's firmware appears | the boot ROM, from U101: a small starter there unpacks the image into RAM (`stored/README.md`) |
| The person needs | the loader installed (Linux; the macOS one is untested) | nothing |
| U101 | untouched | written once, on the owner's word, after that unit's backup |
| State | works: B4 passed every bench check, the loader 7 of 7 | S1 builds and passes the host tests; the starter, the packer, the bench and the writer are still to come |

Both images speak the same MIDI map and run from RAM, so Path B's image is developed and tested like Path A's: loaded through `0xA0`, nothing written. Under either, the FX2 core still answers `0xA0`, so a unit running S1 from U101 could still take the full image from a host; the loader does not do that, since it acts only when NI's firmware appears.

## Build and test

```
make -C firmware           # build/b4.ihx and build/s1.ihx (needs sdcc)
make -C firmware test      # host tests under gcc; the knob and panel tests read ../captures and link libkore2's sources
make -C firmware sim       # B4 in ucsim (s51, from the sdcc package): timing, the init, SysEx through USB packets
make -C firmware budget    # Path B: does S1 fit U101 beside the starter (estimates; stored/README.md)
make -C firmware/loader    # kore2-midi, with build/b4.ihx built in
```

`make -C kore2view bench` then runs kore2view's whole firmware bench against a fake KORE 2 that runs this code under gcc (`kore2view/tests/README.md`).

## Load it

These are for B4, the full image. S1 loads the same ways by hand (`stored/README.md`).

- **Every plug-in, on Linux:** `sudo firmware/loader/install-linux.sh`, then replug. A udev rule and a systemd unit run `kore2-midi`, which loads the image whenever NI's firmware appears; `journalctl -t kore2-midi` shows each load. `--uninstall` removes it. See `loader/README.md`; the macOS launch agent there is written but untested.
- **Once, with checks:** `kore2view/kore2view --detach` (pick `b4.ihx`, click LOAD twice) or `kore2view/kore2bench b4`. That loads it, checks it against the image, and asks the person a few questions on the controller.
- **Once, by hand:** `sudo tools/kore2_load load firmware/build/b4.ihx --yes-load-ram`.

Then `amidi -l` lists the two ports, and `aseqdump -p "KORE 2 MIDI"` prints what the controls send.

## What it sends (Controls, channel 1)

| Control | Message |
|---|---|
| Knob 1..8 turned | CC 16..23, relative (binary offset): 64 + steps, clockwise above 64, at most 63 a message |
| Knob 1..8 touched | CC 24..31: 127 on touch, 0 on release |
| Wheel | CC 15, relative: 65 one click right, 63 one left |
| S1..S8 | CC 102..109 |
| Control, Sound, F1, F2, Enter, Esc | CC 110..115 |
| Up, Down, Left, Right | CC 116..119 |
| Stop, Play, Rec, Listen | CC 85..88 |
| FS 1, FS 2 | CC 64, 66: the jack's raw reading as 0..127 |
| PEDAL 1, PEDAL 2 | CC 11, 4: likewise |

Buttons send 127 when pressed and 0 when released. The knobs are decoded on the 8051 (`common/knob.c`, a fixed-point copy of libkore2's decode); a knob step is 1/400 of a decode turn. Which rear jack is which, their range and their polarity are not yet measured. The table lives twice, in `common/map.c` and `libkore2/src/kore2_map.c`, and `make -C firmware test` fails if the two differ.

## What it takes

- **Lights.** Each light follows its own control until the host sends that control's CC back on Controls: value / 2 is the brightness, 0..63. The display's backlight is CC 89. From then on that light is the host's until the firmware restarts (or SysEx `06`). Before that: NI's start-up sweep, then each button lit while held, each knob's ring lit while touched, the wheel's light and the backlight on.
- **The display** (128x64, 1 bit a pixel). Until the host writes to it, the firmware shows the last control moved: its name, its CC and its value. The host takes it with SysEx on Controls, `F0 7D 4B 32 <cmd> ... F7`:

  | cmd | arguments | does |
  |---|---|---|
  | `01` | page, column, pixel bytes packed 7 in 8 | draws columns of 8 pixels |
  | `02` | page, column, size (0 small, 1 big), ASCII | text in the firmware's 5x7 font |
  | `03` | | clears |
  | `04` | contrast 0..63 | sets the contrast (default 17) |
  | `05` | | gives the display back to the firmware's view |
  | `06` | | gives every light back to the panel |

  `common/screen.h` is the reference; libkore2 builds the messages (`k2m_lcd_pixels`, `k2m_lcd_text`, `k2m_lcd_cmd` in `kore2_midi.h`). `7D` is MIDI's non-commercial ID.

For example, `amidi -p hw:N,0,0 -S "F0 7D 4B 32 02 03 00 01 48 49 F7"` writes `HI` in big letters on pages 3-4.

## The tree

```
common/usb.c desc.c        EP0, the descriptors (two interfaces, EP2 OUT and EP6 IN, both speeds)
common/umidi.c             the USB-MIDI event stream on EP2/EP6
common/din.c               the UART at 31,250 baud, its rings, and the parser to USB-MIDI events
common/i2c.c panel.c       the panel PSoCs over I2C: interrupts, block reads, the encoder poll, the decode
common/knob.c map.c        the knob decode and the control map
common/leds.c              the LED PSoCs: NI's touch config, the start-up sweep, who owns each light
common/lcd.c screen.c      the LCD's bus and init, the firmware's view, the SysEx commands
common/debug.c debug.h     the debug block at 0x3E00
common/fx2regs.h           FX2LP registers (and the host-test hooks)
full/b4.c                  Path A's image: start-up and the main loop of the full firmware
loader/                    Path A's host side: kore2-midi, the loader
stored/s1.c                Path B's image: start-up and the main loop of the stored cut
stored/budget.py           Path B's size check against U101 (make budget)
stored/README.md           Path B's design, budget, pieces and open decisions
tests/                     host tests (gcc, a model of the registers, the PSoCs and the LCD), ucsim scripts
tests/fixtures/            B1's and B3's main-loop passes, which their host tests still drive
```

## Changing it

- **Space is the constraint, a different one on each path.** For S1 it is U101: run `make -C firmware budget` after a change (`stored/README.md`). For B4 it is RAM: code and data share 16 KB, and B4 uses 15,047 of the 15,232 bytes its split gives code (185 left), its XDATA ends at `0x3D77`, the 8051's internal RAM is full, and the DIN rings already sit in the FX2LP's separate 512-byte RAM at `0xE000`. `build/b4/b4.mem` and `build/s1/s1.mem` show the numbers after each build. SDCC's code for 32-bit arithmetic and for state in XDATA is large; the knob decode and the panel are the biggest parts.
- **No initialised `__xdata` or `__pdata` variables.** SDCC's start-up would initialise them through P2, which on the FX2 is IOC; the Makefile rejects such a link (`docs/FIRMWARE_NOTES.md` 10.19). Set them in code instead.
- **bcdDevice** is `0xB000` + the milestone for the full image (`0xB004`) and `0xB080` + the version for the stored one (`0xB081`). libkore2 opens `1209:0001` only with a bcdDevice of `0xB0nn`, which covers both, and the loader loads only over NI's firmware, never over these.
- **A change to `common/`** reaches both images: `make -C firmware` builds both, and `test` covers both (`test_panel` drives S1's pass, `test_screen` B4's).
- **Main-loop passes stay short**, so MIDI keeps flowing while the display redraws: the view draws one page a pass, at most about 1.5 ms, and the longest pass while it draws is about 3.1 ms on the unit's clock. `tests/sim_b4.py` measures both; the bench's peek logs the longest page draw.
- **Run** `make -C firmware test`, `make -C firmware sim` and `make -C kore2view bench` after a change. A change to `common/map.c` needs the same change in `libkore2/src/kore2_map.c`.
- **A change that alters the image** gets a row in the table below once it has run on a unit.

## Tested images

An image that ran on a unit, as it was built then. Check out the commit and `make -C midi` (before the tag `research-2026-12`) or `make -C firmware` (after it) rebuilds it.

| Image | Commit | md5 | On the unit |
|---|---|---|---|
| B0 | `0f7696f` | `d557ad41175d8dcaeb349cdcbd03d451` | 2026-11-07, passed (MILESTONES.md B0) |
| B1 | `b8e4743` | `777ccf8e1015690824d93c72f076e587` | 2026-11-08, passed (MILESTONES.md B1) |
| B3 | `2393000` | `90b6782fd5ad525d98d1c5ed7904ec2d` | 2026-11-16, 12 of 13: no knob turn (MILESTONES.md B3, notes 10.28) |
| B4 | `367278f` | `68c3a7304139027b834562bc5e2af6a4` | 2026-11-16, 14 of 15: no knob turn (MILESTONES.md B4, notes 10.28) |
| B4 | `255315f` | `e40a4c13ac2bf8dca1bea35f50b13518` | 2026-11-17, 14 of 15: the knobs work through the encoder poll; one knob event at rest, taken by the bench for echo (MILESTONES.md B4, notes 10.29) |
| B4 | `255315f` | `e40a4c13ac2bf8dca1bea35f50b13518` | 2026-11-18, 15 of 15, with `d64a7af`'s bench: no event at rest (MILESTONES.md B4, notes 10.30) |
| B4 in `kore2-midi` 0.1.0 | `8748413` | `e40a4c13ac2bf8dca1bea35f50b13518` | 2026-12-02, the owner's unit: the loader check, 7 of 7 (MILESTONES.md B5, notes 10.32) |

The B4 this tree builds, md5 `3b3cbfe9391f7fc487d6c15c7f5379e1`, is built from the last row's source with one change, the default contrast 17 instead of 45 (`SCREEN_CONTRAST`, `531b15e`). This build has not run through the bench on a unit yet. S1 has not run on a unit.
