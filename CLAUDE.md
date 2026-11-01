# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Project goals

The device is the Native Instruments KORE 2 controller (USB VID `0x17cc`, PID `0x4712`). The user's goals, in dependency order:

1. **New open-source host drivers** for the stock firmware (cross-platform; Linux has `snd-usb-caiaq`, Windows and macOS have only NI's old closed drivers). Needs only the EP1 protocol, which is largely known (see `FIRMWARE_NOTES.md`). Not blocked.
2. **Class-compliant replacement firmware**, bare-metal C/asm on the FX2LP (8051). Blocked on the PSoC I2C protocol and on a safe boot/recovery path.
3. **New functionality** on that firmware. Depends on goal 2; scope deliberately left open.

Suggested order: use goal 1's tooling to learn the PSoC protocol (v10's EP1 command `0x00` is a raw I2C passthrough, untested), then build the driver, then load a custom firmware **into RAM only** first so a power cycle restores stock behaviour. No EEPROM or PSoC write before a verified backup. The user has said not to dump the EEPROM yet.

RAM loading: NI's own drivers load firmware v10 into RAM with `0xA0` vendor requests (Mac kext `downloadFirmware`, disassembled), and only when the device's `bcdDevice` is below `0x000A`. So the stock EEPROM firmware is older and accepts `0xA0`, while v10 itself stalls every vendor request. **First check (done, read-only): `lsusb -v -d 17cc:4712` → `bcdDevice` = `0x0008`** (the user's buddy's unit, the only one measured so far and the one the tools are run on; serial string `SN-7357mwh0`, vendor class `ff/ff/ff`, bMaxPacketSize0 64). So the EEPROM firmware is v8, older than v10, and NI's driver would reload it. This is consistent with `0xA0` being accepted, but that is not yet tested on the device. If a unit ever reads `0x000A`, RAM loading should still work, because v8's own code stalls `0xA0` yet it was answered, so the FX2 core handles `0xA0` in hardware (`FIRMWARE_NOTES.md` 10.7; not tested on a v10 unit). Details in `FIRMWARE_NOTES.md`. `tools/kore2_probe.c` (read-only libusb descriptor dump, `make -C tools`) confirmed the v8 descriptors match v10 apart from MaxPower (400 vs 210 mA).

## Goal and layout

The firmware target is **bare-metal C/asm for the KORE 2**. Nothing of that firmware exists yet. This directory is a git repo (branch `main`, tag `v0.2.0`; a whitelist `.gitignore` tracks only `CLAUDE.md`, `FIRMWARE_NOTES.md`, `OPEN_QUESTIONS.md`, `tools/` and `libkore2/`, so `work/`, `drivers/` and the reference sources stay untracked). It has no build system of its own except `tools/Makefile`. It holds two reference sources:

- `OpenKoreBridge-main/` is a third-party project (v0.9.0 Beta) that runs the *stock* KORE 2 firmware from a Raspberry Pi over USB. It is reference material for the device's USB protocol, LED map, LCD init sequence and input map. It is **not** firmware and does not run on the KORE 2's MCU.
- `kore2teardown/` holds 25 unannotated teardown photos (JPEGs, all reviewed). Hardware inventory read from them is in the next section. The pinout, clock, EEPROM contents and bootloader behaviour are **not** documented anywhere here.

## Hardware inventory (from the teardown photos, not from the repo's docs)

Two boards: the **front panel board** (silkscreen `KORE2 v0.5`, `caiaq`, `XD-102`, `E193079`, `H0329R`) and the **main board** (only partly photographed).

Main board:
- **U100 = Cypress `CY7C68013A-100AXC`**, an EZ-USB FX2LP in a 100-pin TQFP (date code 0707). It is an 8051 core with a USB 2.0 engine and 16 KB on-chip RAM, **no on-chip flash**. Code is loaded from an external I2C EEPROM or downloaded by the host over USB. **U101 is the likely boot EEPROM** (see below). This is the likely target for "bare-metal C/asm": the toolchain would be SDCC or Keil C51 plus 8051 asm.
- **U400 = `CY8C21534-24PVXI`** (PSoC 1, M8C core, SSOP-28) with header `PROG5 (U400)`.
- **U300 = optocoupler** (marking `6N137`, probably MIDI IN) with `R500/R501/C500/D500`. `D500`, `D7`, `D8`, `D13`-`D18` and similar are SOT-23 diodes marked `JSW72`.
- **U101 = Atmel 24C64-class I2C EEPROM** (SOIC-8, top marking `ATMLH706 / 64C 1 / P6H6467`). It sits just left of the USB connector, a few mm from U100, with `C16` next to it. The part number comes from the marking only. Its SDA/SCL pins are **confirmed wired to U100's SDA/SCL** (pins 30/29, see below), so it is the FX2LP's I2C/boot EEPROM. The I2C address pins (A0-A2), the write-protect pin and the contents are **not** yet traced or read. Photos: `17-41-22-877_002`, `17-47-17-550`, `17-50-22-337`, `crystal`.
- **Q1 = metal-can crystal marked `24DBBJK3`**, almost certainly 24 MHz (the FX2LP's standard clock), with `C13`/`C14` load caps. The frequency is not printed in plain form, so confirm with a scope or counter.
- **Power and USB**: a USB-B connector sits on the board edge. The nearby power section has **U102** (SOT/MSOP-8 marked `LTCNX 7G83 e3`, a Linear Technology-style switcher, part unidentified), inductor `L3` marked `5R6`, diodes `D1`/`D3`, tantalums `C10`/`C11`, and ferrite/inductor parts `L12`/`L13` by the USB connector. In one photo a label reads `U1`, in the others `U102`. Treat the designator as uncertain.
- **`JP2`**: a 2-position header with a **fitted jumper**, between the EEPROM and the USB connector. Its function is unknown. Don't remove it or assume it's a boot/write-protect strap until you trace it.
- **U100 pinout (CY7C68013A datasheet Figure 4-3, 100-pin TQFP, shared by the user)**: pins 1-30 on the left, 31-50 on the bottom, 51-80 on the right, 81-100 on the top (datasheet orientation). Key pins: `XTALOUT`=10, `XTALIN`=11, `DPLUS`=17, `DMINUS`=18, `SCL`=29, `SDA`=30, `RD#`=31, `WR#`=32, `RESET#`=77, `WAKEUP#`=79, `CLKOUT`=100. This package has **no `EA`, `PSEN#` or `OE#` pins** (those exist only in the 128-pin package; the user also shared that figure, Figure 4-2, and its numbers such as SCL/SDA = 36/37 do **not** apply to U100).
- **Pin 1 location (`17-54-55-298_002`)**: the package dot is at the lower-left of the body, so pins 1-30 run left to right along the bottom edge (the long side) as seen in that photo, and pins 29/30 (SCL/SDA) are at the bottom edge's right end. The continuity result below is consistent with this.
- **Confirmed by the user's continuity check**: U100 pin 30 (SDA) ↔ U101 pin 5 (SDA), and U100 pin 29 (SCL) ↔ U101 pin 6 (SCL). So U101 is on the FX2LP's I2C bus and is the boot EEPROM. The I2C address (expected `0x51`) and the contents are still unread. In the photo this is the parallel trace pair running from U101's right side to U100's lower-right corner. A second diagonal pair runs from beside the USB connector (near JP2) to the bottom edge around pins 17/18, which are probably the USB D+/D- pair, not JP2's signals. JP2's function is still **unknown**.
- **`LED31 (DNP)`** is an unfitted LED footprint near U100's top-left.
- A crystal sits near U100, and there are `+3.3V`/`GND` pads (`SV4`) and a white FFC connector (its destination is not established by this close-up).

Front panel board (all within the `KORE2 v0.5` photos):
- **U203, U204, U205, U206 = four more `CY8C21534-24PVXI`** PSoC 1s. Each has a 5-pin `PROGn (Uxxx)` through-hole header footprint, apparently intended for ISSP programming (`PROG1`=U205, `PROG2`=U206, `PROG3`=U203, `PROG4`=U204). `PROG6 (U600)` is also present, but U600 is **unpopulated** (SSOP pads only).
- **U200, U201, U202 = three `NXP 74HC165D`** 8-bit parallel-in shift registers, probably for button scanning. They sit next to buttons SW9-SW22 and many 10k resistors.
- 8 rotary encoders (`ERP1`-`ERP8`, metal-bodied; exact part and push-switch capability unconfirmed), the large `ALPHADIAL` encoder, about 22 tactile switches (`SW1`-`SW22`), LED designators extending to `LED48` (not a count of fitted LEDs; some footprints are empty), and a `Q3`/`Q5` transistor pair, probably for the backlight.
- `SV1`: a row of about 13 pins with `SDA`/`SCL` silkscreened on two of them. Likely a board-to-board connection with I2C signals; routing and electrical characteristics remain unverified.
- Tantalum caps `C54`, `C55`, `C66`, and `JP1` with a white/red wire pair that feeds the LCD backlight.
- LCD: a white-backlit module marked `BLD840-6U0R 50-20248-0A` with an orange FFC to the board.

Inference to verify on hardware: the FX2LP is the USB device and runs the caiaq protocol, while the PSoCs handle panel input and LED control. The `SV1` I2C bus probably links the two sides, but nothing in the photos or repo confirms this or the real I2C addresses.

### Additional photo observations and probing landmarks (2026-10-28 pass)

These are visual observations, not a traced schematic. Photo references below use the timestamp suffix from the index.

- **Programming access:** front-panel `PROG1`–`PROG4` and `PROG6` are bare five-hole footprints, not fitted pin headers. The silkscreen explicitly names the associated IC. `PROG5 (U400)` is only partly in frame on the main board. No signal order or pin-1 numbering is established; do not assume identical physical orientation between headers.
- **Unfitted circuitry:** `16-57-14-963_003` clearly shows bare U600 pads, an empty `C60` footprint, and empty `LED46`/`LED48` and `R111`/`R112` footprints. A separate six-hole row sits below U600, alongside PROG6; its function is unknown. U600 is a provision for an IC, not evidence of a sixth installed PSoC.
- **SV1 landmarks:** `16-57-14-963_004` places the `SDA` and `SCL` labels at two adjacent joints next to U206/PROG2 and C54/C66. These are useful candidates for bus probing, but the photo does not establish connector numbering, bus voltage, pull-ups, clock rate, or which controllers share those nets. Treat the board-to-board role as provisional until continuity is checked.
- **Power access:** `17-09-17-671` shows SV4 as two large plated holes individually labelled `GND` and `+3.3V`. The front-panel overview (`16-54-52-045_006`) also shows a small pair of holes labelled `GND` near U201/U202. Neither establishes the supply voltage of every IC or programming header.
- **FX2 landmarks:** `17-08-25-196` shows the U100 package orientation dot and nearby C17/C31. The metal-can part beside it is `Q1`, a crystal marked `24DBBJK3` (see `crystal.jpg`). The circular two-hole `(DNP)` footprint is `LED31`, an unfitted LED.
- **Main-board small parts:** `17-08-25-196_002` resolves the top marking of U405 as `JAJR`, with R110/C59 above it and R107/C58/R106 nearby. C57 and R99 footprints appear empty. This is insufficient to identify U405's function. It is not the boot EEPROM: that is U101. U300's body marking in `17-09-17-671` reads `6N137`; MIDI-input use remains an inference from placement next to the rear connectors.
- **Display wiring:** the whole-panel overview shows the orange LCD flex disappearing behind the panel PCB and a separate red/white pair running to the backlight connection. It does not prove which board terminates the flex. The backlight label (`17-01-15-240`) reads `BLD840-6U0R 50-20248-0A` (the `0`/`O` glyph in the first code is ambiguous). This label does not identify the LCD controller chip.
- **Control/LED limits:** the eight metal-shaft controls and the distinct alphadial assembly are visible, but photos alone do not establish quadrature versus analog sensing, touch sensing, or integral push switches. Discrete LEDs are visible beside controls; an LED-ring topology is not established. Physical LED designators must not be equated with the 32 host-protocol LED indices.

The user reports that the reverse side of **neither board has any routed traces** (not photographed, so unverified by Claude). Signals are therefore expected to be traceable from the top side, but a hidden inner layer is still possible when a trace goes into a via and doesn't re-emerge. Next hardware work should **trace U101 to U100's SCL/SDA and check JP2**, trace SV1 and the programming footprints, measure the crystal frequency, and capture bus activity under stock firmware. Before writing anything to U101 or the PSoCs, read out and keep a backup of the stock contents (an in-circuit EEPROM read works with U100 held in reset, or by lifting the chip's pins only if necessary). The current photos do not supply a firmware-ready pin map or a verified boot/recovery path.

Photo index (all in `kore2teardown/`, names are `signal-2026-10-28-HH-MM-SS-mmm[_NNN].jpg`):
- `16-54-52-045` to `_004`: close-ups of the front panel, with encoders, U204, U203/U205, `PROG1/3/6`, the 74HC165s and the alphadial area.
- `16-54-52-045_005`, `_006`: whole front panel board next to the case, with the LCD.
- `16-57-14-963` to `_004`: macro shots of U204, PROG3/PROG1/U203, U600 pads and PROG6, and U206/PROG2/SV1.
- `17-01-15-240`: LCD backlight panel label.
- `17-05-21-088` to `_006`: U200 (74HC165), U205, U206, U204 (CY8C21534), U201/U202 (74HC165), U203.
- `17-08-25-196`, `_002`: **main board**, U100 (FX2LP) and U400 (PSoC) with a white FFC connector.
- `17-09-17-671`: main board optocoupler U300.
- `17-41-22-877_002`, `17-47-17-550`: U101 EEPROM, JP2, power section (U102, L3, D1) and Q1 from different angles.
- `17-50-22-337`: U100 overview with Q1, U101, JP2, `LED31 (DNP)` and the USB connector.
- `17-54-55-298_002`: top-down of U100/Q1/U101/JP2 with the trace routing between them.
- `crystal.jpg`: Q1 `24DBBJK3`, U100, power section, JP2, U101 (finger in frame).

## Stock firmware (reverse pass on the NI drivers)

`drivers/` holds NI's PC (3.0.0) and Mac (2.6.0) driver installers. Both embed the **KORE 2's 8051 firmware** (v10, 4,840 bytes, byte-identical in both) in FX2LP RAM-download format. It is extracted to `work/fw/kore2_4712.bin` by `tools/fx2extract.py`. Everything found is in **`FIRMWARE_NOTES.md`** (numbered sections, confidence labels on every claim): the EP1 command table, USB descriptors, the five I2C slaves at 7-bit `0x23`–`0x27`, the raw I2C command, plus the **host side** from `NIHardwareService.exe`: report decoding (encoders, wheel, buttons, pedals/footswitches), the full LED map, the LCD init and frame-update protocol, and the config packet. The NI Controller Editor installer (also unpacked) holds no firmware, but its manual and `Kore2.ncs` list the full control set (8 buttons, 8 knobs with LED rings, scrollwheel, 2 pedal + 2 footswitch jacks) and confirm that fonts, menus and mode switching run on the PC, not in the device. `work/` is full of untrusted vendor binaries: don't run any of it. Disassemble with `r2 -a 8051 -b 8 -N`.

## Treat OpenKoreBridge as a protocol reference, not a model to copy

The user considers it sloppy, and it shows: dozens of `start_all_*.sh`/`README_R*`/`CHANGELOG_*` variants from successive release candidates, French and English mixed, a vendored `__pycache__`, a driver build log, and 40 KB of pre-rendered frame bytes pasted into both `lcd/openkore_lcd_init_test.c` and `lcd/openkore_lcd_sysfs.py`. Its prose docs (`SOURCE_ANALYSIS.md`, `LINUX_DRIVER_REFERENCE.md`) are accurate but terse. Verify against `driver/module_src/*.c` and the C/Python sources before relying on any claim. Don't refactor or "clean up" it unless asked. Extract facts from it.

## Device facts recovered so far (what the firmware must reproduce or replace)

These come from the Linux `snd-usb-caiaq` driver (`openkorebridge/driver/module_src/`) and Windows-driver USB captures cited in `SOURCE_ANALYSIS.md`. The captures themselves are not in this repo.

- **USB**: interface 0, altsetting 1, EP1 OUT `0x01` / EP1 IN `0x81`, 64-byte buffers (`EP1_BUFSIZE`). The device speaks the NI "caiaq" protocol. Command IDs are in `driver/module_src/device.h` (`EP1_CMD_*`).
- **LEDs**: one `EP1_CMD_DIMM_LEDS` (`0x0c`) packet carries the **complete 32-byte LED state**. There are no per-LED writes. The index map is in `LINUX_DRIVER_REFERENCE.md` and `module_src/control.c` (`kore_controller[]`). Index 30 is the LCD backlight and index 25 is the big-encoder LED. The upstream Linux table omits 25, and the captures show it at full intensity in the normal lit state.
- **Inputs**: the key and pad codes are in `module_src/input.c` (`keycode_kore[]`). Encoder handling, including the relative/acceleration logic, is host-side Python in `controller/openkorebridge_v2.py`, so it won't tell you how the MCU reports encoder positions.
- **LCD**: 128x64 monochrome, 1 bpp, 1024-byte framebuffer in 8 pages of 128 bytes with one byte per 8 vertical pixels. It uses EP1 command `0x08`:
  - Init, one grouped packet: `08 00 0F E2 A2 A1 81 <contrast 0..63> 2C 2E 2F 27 88 CC EF B0 00 10`. These bytes look like an ST7565-class controller command stream (reset, bias, ADC select, electronic volume, power control), but that is an inference. Confirm it on the hardware.
  - Per page: `08 00 03 B<page> 00 10`, then four `08 01 20 <32 bytes>` data packets.
  - The host paces writes at about 12 ms per packet.
- **Boot sequence on real hardware**: LED animation on USB enumeration, LCD stays black briefly, then the host initializes it.

The USB-protocol facts above describe the device's *host-facing* behaviour under the stock firmware. Bare-metal firmware replaces the device side, so use them to decide what a custom firmware should expose (or whether to drop the caiaq protocol and present plain USB-MIDI).

## OpenKoreBridge commands (only if you need to exercise the reference stack)

All paths are relative to `OpenKoreBridge-main/`. These target a Raspberry Pi running Debian, not this machine, and `install.sh` reboots the host. Don't run it here.

- Install on a Pi: `./install.sh`. It builds the patched kernel module, `rtpmidid` (from `third_party/rtpmidid`) and the Python venv.
- Build only the LCD test tool: `make -C openkorebridge/lcd` (needs `libusb-1.0` dev headers). It produces `openkore_lcd_init_test`, which detaches the kernel driver via libusb.
- Run: `openkorebridge/start_all.sh` uses the sysfs LCD bridge if the patched driver is present (`/sys/bus/usb/devices/*/openkore_lcd_packet`) and otherwise falls back to `start_all_legacy.sh`. The service unit is `openkorebridge/systemd/openkorebridge.service`.
- Single LCD frame: `sudo python3 openkorebridge/lcd/openkore_lcd_sysfs.py --frame {boot,init,midi,rtp,wait,connected} --contrast 45`.
- There is no test suite or linter. `TESTS_R7_*.md` are manual checklists.

## Architecture of the reference stack

KORE 2 → USB → patched `snd-usb-caiaq` (adds the `openkore_lcd_packet` sysfs endpoint via `kernel_patch/0001-caiaq-add-openkore-lcd-sysfs-bridge.patch`, or an out-of-tree rebuild in `driver/module_src`, with kernel-6.18 compatibility shims noted in `driver/COMPATIBILITY.md`) → ALSA/evdev → `controller/openkorebridge_v2.py` (reads inputs, drives LEDs through ALSA, emits MIDI CC) → `rtpmidid` → network MIDI to the Mac. `midi_v04/` and `controller/openkorebridge_beta_v0_4_rc8.py` are older generations. `KNOWN_ISSUES.md` says real host-connection detection is not implemented, so the "Connected" LCD frame is shown on a timer or heuristic rather than from real state.

## kore2view (GUI check of the input mapping)

`kore2view/` is an SDL3 app (`make -C kore2view`) that draws the front and rear plate and lights the widget for each decoded event, so a person pressing the real buttons can see whether libkore2's IO-bit mapping is right. `--replay records/<file>.txt` runs it without a device. Widget positions in `kore2view/src/layout.c` come from the product photos `front.jpg`/`back.jpg` (real arrangement and printed names); the bit-to-printed-name assignment is partly inferred (notably F1 = bit 4, F2 = bit 0, speaker button = Listen), so a wrong light is evidence about that inference as much as about libkore2. Run on the live device by the user, who reports the mapping checks out (no per-bit log kept). See `kore2view/README.md`.

## fw (clean-room firmware, plan fw-A)

`fw/` holds the SDCC firmware for the FX2LP (`make -C fw`; Fedora installs the tools as `sdcc-sdcc`). Plan `fw-A`: a stock-compatible clone (same caiaq EP1 protocol) loaded into RAM only with `tools/kore2_load`, so `libkore2` and `kore2view` are the test oracle. Milestones M0..M6 are in `fw/README.md`; only M0 (a counting test image) exists and it has not run on a device yet. Nothing there writes U101 or the PSoCs.

## Host driver and open questions

`libkore2/` is the in-progress open-source host driver (C, libusb; `make -C libkore2 test` runs the device-free tests). It has never been run on hardware. `OPEN_QUESTIONS.md` lists every unanswered probe question, grouped, with how to answer each; update it when a result arrives instead of scattering questions through `FIRMWARE_NOTES.md`.
