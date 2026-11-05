# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Project goals

The device is the Native Instruments KORE 2 controller (USB VID `0x17cc`, PID `0x4712`). The user's goals, in dependency order:

1. **New open-source host drivers** for the stock firmware (cross-platform; Linux has `snd-usb-caiaq`, Windows and macOS have only NI's old closed drivers). Needs only the EP1 protocol, which is largely known (see `docs/FIRMWARE_NOTES.md`). Not blocked.
2. **Class-compliant replacement firmware**, bare-metal C/asm on the FX2LP (8051). Blocked on the PSoC I2C protocol and on a safe boot/recovery path.
3. **New functionality** on that firmware. Depends on goal 2; scope deliberately left open.

Suggested order: use goal 1's tooling to learn the PSoC protocol (v10's EP1 command `0x00` is a raw I2C passthrough, untested), then build the driver, then load a custom firmware **into RAM only** first so a power cycle restores stock behaviour. No EEPROM or PSoC write before a verified backup. The user has said not to dump the EEPROM yet.

RAM loading: NI's own drivers load firmware v10 into RAM with `0xA0` vendor requests (Mac kext `downloadFirmware`, disassembled), and only when the device's `bcdDevice` is below `0x000A`. So the stock EEPROM firmware is older and accepts `0xA0`, while v10 itself stalls every vendor request. **First check (done, read-only): `lsusb -v -d 17cc:4712` → `bcdDevice` = `0x0008`** (the tester's unit, the only one measured so far and the one the tools are run on; serial string `SN-7357mwh0`, vendor class `ff/ff/ff`, bMaxPacketSize0 64). So the EEPROM firmware is v8, older than v10, and NI's driver would reload it. This is consistent with `0xA0` being accepted, but that is not yet tested on the device. If a unit ever reads `0x000A`, RAM loading should still work, because v8's own code stalls `0xA0` yet it was answered, so the FX2 core handles `0xA0` in hardware (`FIRMWARE_NOTES.md` 10.7; not tested on a v10 unit). Details in `docs/FIRMWARE_NOTES.md`. `tools/kore2_probe.c` (read-only libusb descriptor dump, `make -C tools`) confirmed the v8 descriptors match v10 apart from MaxPower (400 vs 210 mA).

## Repository layout

`README.md` is the human entry point. A whitelist `.gitignore` tracks only our own work; everything else stays local.

Tracked:
- `docs/`: `FIRMWARE_NOTES.md` (everything learned about the stock firmware and protocol, numbered sections, confidence labels), `OPEN_QUESTIONS.md` (every unanswered probe question and how to answer it), `hardware.md` (board inventory, teardown photo index).
- `libkore2/`: host driver library and `kore2ctl`.
- `kore2view/`: SDL3 mapping checker.
- `fw/`: the clean-room firmware (SDCC) and its milestones.
- `tools/`: the probe kit sent to the tester as `kore2-probe-<ver>.tar.gz` (`package.sh`; C tools, `README.txt` with run steps).
- `analysis/`: reverse-engineering scripts that run here, never on the device (`fx2extract.py`, `fx2parse.py`, `kore2_names.r2`, `knob_model.py`).
- `captures/`: `kore2ctl record` captures from the tester's unit (no serial inside); replay input for `kore2view` and libkore2.

Local only (untracked):
- `reference/`: third-party inputs. `OpenKoreBridge-main/` (a Pi project that drives the *stock* firmware; reference for the USB protocol, LED map, LCD init and input map, **not** firmware), `drivers/` (NI installers), `kore2teardown/` (25 teardown photos), `front.jpg`/`back.jpg` (product photos behind `kore2view`'s layout).
- `work/`: binaries extracted from the NI installers. **Untrusted: don't run any of it.**
- `dist/`: tarballs from the `package.sh` scripts; `dist/archive/` holds superseded handouts.

## Hardware (summary; detail in `docs/hardware.md`)

Main board: U100 = Cypress CY7C68013A-100AXC (FX2LP, 8051 + USB 2.0, 16 KB RAM, no flash), U101 = 24C64-class I2C boot EEPROM (SDA/SCL confirmed wired to U100 pins 30/29; contents unread), Q1 = crystal `24DBBJK3` (almost certainly 24 MHz), U400 = CY8C21534 PSoC, U300 = 6N137 (probably MIDI IN), JP2 = fitted jumper of unknown function (don't remove it). Front panel board: four more CY8C21534 PSoCs (U203–U206) with bare `PROGn` ISSP footprints, three 74HC165s, 8 knobs, the alphadial, ~22 switches and the LCD (`BLD840-6U0R`). Next hardware work: trace JP2, SV1 and the programming footprints, measure the crystal, and back up U101 before any write.

## Stock firmware (reverse pass on the NI drivers)

`reference/drivers/` holds NI's PC (3.0.0) and Mac (2.6.0) driver installers. Both embed the **KORE 2's 8051 firmware** (v10, 4,840 bytes, byte-identical in both) in FX2LP RAM-download format. It is extracted to `work/fw/kore2_4712.bin` by `analysis/fx2extract.py`. Everything found is in **`docs/FIRMWARE_NOTES.md`** (numbered sections, confidence labels on every claim): the EP1 command table, USB descriptors, the five I2C slaves at 7-bit `0x23`–`0x27`, the raw I2C command, plus the **host side** from `NIHardwareService.exe`: report decoding (encoders, wheel, buttons, pedals/footswitches), the full LED map, the LCD init and frame-update protocol, and the config packet. The NI Controller Editor installer (also unpacked) holds no firmware, but its manual and `Kore2.ncs` list the full control set (8 buttons, 8 knobs with LED rings, scrollwheel, 2 pedal + 2 footswitch jacks) and confirm that fonts, menus and mode switching run on the PC, not in the device. `work/` is full of untrusted vendor binaries: don't run any of it. Disassemble with `r2 -a 8051 -b 8 -N`.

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

All paths are relative to `reference/OpenKoreBridge-main/`. These target a Raspberry Pi running Debian, not this machine, and `install.sh` reboots the host. Don't run it here.

- Install on a Pi: `./install.sh`. It builds the patched kernel module, `rtpmidid` (from `third_party/rtpmidid`) and the Python venv.
- Build only the LCD test tool: `make -C openkorebridge/lcd` (needs `libusb-1.0` dev headers). It produces `openkore_lcd_init_test`, which detaches the kernel driver via libusb.
- Run: `openkorebridge/start_all.sh` uses the sysfs LCD bridge if the patched driver is present (`/sys/bus/usb/devices/*/openkore_lcd_packet`) and otherwise falls back to `start_all_legacy.sh`. The service unit is `openkorebridge/systemd/openkorebridge.service`.
- Single LCD frame: `sudo python3 openkorebridge/lcd/openkore_lcd_sysfs.py --frame {boot,init,midi,rtp,wait,connected} --contrast 45`.
- There is no test suite or linter. `TESTS_R7_*.md` are manual checklists.

## Architecture of the reference stack

KORE 2 → USB → patched `snd-usb-caiaq` (adds the `openkore_lcd_packet` sysfs endpoint via `kernel_patch/0001-caiaq-add-openkore-lcd-sysfs-bridge.patch`, or an out-of-tree rebuild in `driver/module_src`, with kernel-6.18 compatibility shims noted in `driver/COMPATIBILITY.md`) → ALSA/evdev → `controller/openkorebridge_v2.py` (reads inputs, drives LEDs through ALSA, emits MIDI CC) → `rtpmidid` → network MIDI to the Mac. `midi_v04/` and `controller/openkorebridge_beta_v0_4_rc8.py` are older generations. `KNOWN_ISSUES.md` says real host-connection detection is not implemented, so the "Connected" LCD frame is shown on a timer or heuristic rather than from real state.

## kore2view (GUI check of the input mapping)

`kore2view/` is an SDL3 app (`make -C kore2view`) that draws the front and rear plate and lights the widget for each decoded event, so a person pressing the real buttons can see whether libkore2's IO-bit mapping is right. `--replay captures/<file>.txt` runs it without a device. Widget positions in `kore2view/src/layout.c` come from the product photos `reference/front.jpg`/`back.jpg` (real arrangement and printed names); the bit-to-printed-name assignment is partly inferred (notably F1 = bit 4, F2 = bit 0, speaker button = Listen), so a wrong light is evidence about that inference as much as about libkore2. Run on the live device by the user, who reports the mapping checks out (no per-bit log kept). It is also the firmware bench: a right-hand column lists `fw/build/*.ihx`, loads one into RAM (LOAD clicked twice) and runs its checks (M0's peeks; M1's descriptor comparison against stock read before the load; M2's EP1 script played at stock and at the clone and compared, with the live view paused through `source_hold` because both need the interface; M3 adds the input reads and 5 s of reports at rest on both, then waits for a button, touch, knob and wheel from the clone, told apart from stock by `bcdDevice` via `source_bcd`; M4 adds `0c`/`0f` to both and, after the peek, an LED walk with the expected control marked on screen, answered with PLAY/STOP on the clone; M5 adds `08 00 00` to both and two more PLAY/STOP questions, asked from the worker with the live view running: the splash (after the bench lights the backlight), and a test picture sent through libkore2's LCD calls and drawn on screen in place of the display; then "replug and press a button", which passes only on input from a stock `bcdDevice`); SAVE LOG writes the checklist and the whole session log to `kore2view/kore2view-log-<date>-<time>.txt`, which is what the tester sends back. Device writes go only through `libkore2/src/kore2_fx2.c`, shared with `tools/kore2_load`. See `kore2view/README.md`.

## fw (clean-room firmware, plan fw-A)

`fw/` holds the SDCC firmware for the FX2LP (`make -C fw`; Fedora installs the tools as `sdcc-sdcc`). Plan `fw-A`: a stock-compatible clone (same caiaq EP1 protocol) loaded into RAM only with `tools/kore2_load`, so `libkore2` and `kore2view` are the test oracle. Milestones M0..M6 are in `fw/MILESTONES.md`. M0 (a counting test image) ran on the tester's unit on 2026-11-01 with every check passing and showed the core runs at 24 MHz (`docs/FIRMWARE_NOTES.md` 10.8). M1 (USB enumeration with stock's descriptors, polled EP0, `fw/common/` + `fw/m1/`) passes `make -C fw test` (gcc, mock registers) and `make -C fw sim` (the real image in SDCC's `s51`), and on 2026-11-02 enumerated on the tester's unit at high speed with every bench check passing (replug not yet logged; notes 10.9). M2 (EP1 dispatcher copied from v8, `fw/common/ep1.c`, `fw/m2/`) is built and passes `make -C fw test` and `make -C fw sim`; its first run on 2026-11-03 matched stock's half of the EP1 comparison and came back as `0xA002`, then kore2view exited on an X11 `XI_BadDevice` when the bench detached caiaq from the clone (notes 10.11; fixed by `kore2view/src/x11guard.c`). The rerun the same day passed every check: the clone's replies to the whole script equalled stock's byte for byte, and its trace shows `snd-usb-caiaq` binding to it (notes 10.12). M3 (inputs: v8's INT0/INT1 ISRs, I2C block reads on the FX2's controller, reports `04`/`02`/`03` and commands `02`..`04`, `fw/common/i2c.c` + `inputs.c` behind `FWA_INPUTS`, `fw/m3/`; v8 has no touch debounce, notes 10.13) passes `make -C fw test` and `make -C fw sim`, and on 2026-11-03 passed every bench check on the tester's unit: the clone's reads and reports matched stock's, 0 I2C errors, I2CTL `00` (100 kHz), and the heartbeats at rest come from the PSoCs since the clone has no timer (notes 10.14). The tester confirmed that each control lit its own widget under the clone. M4 (outputs: `0c`, `0f`, the power-up touch config and the startup LED animation, whose arithmetic is now read, notes 10.15; `fw/common/outputs.c` and `i2c_write` behind `FWA_OUTPUTS`, `fw/m4/`) passes `make -C fw test`, `make -C fw sim` and kore2view's checks against a fake device; the one deliberate change from stock is the power-up config (NI's default bytes instead of stock's two uninitialised ones), command `00` stays silent, and the exact bytes it writes are listed in `fw/MILESTONES.md` M4. On 2026-11-05 it passed every bench check on the tester's unit: `0c`/`0f` echo as on stock, 279 PSoC writes with 0 failures, the animation ended after 137 passes as read, and in the LED walk every one of the 32 indices lit the control libkore2's tables name (D1 answered; notes 10.16). M5 (the LCD: v8's reset and `08` copied, notes 10.17, `fw/common/lcd.c` behind `FWA_LCD`; plus fw-A's first feature of its own, asked for by the owner: a splash of five animated scenes with messages, `fw/common/gfx.c` + `splash.c` behind `FWA_SPLASH`, drawn by the firmware after it sends NI's init itself, until the host's first `08`; it also lights the backlight once the startup animation ends unless a host `0c` came first; paced by timer 0, polled; `fw/m5/`, its own memory split because the image is 11.7 KB) passes `make -C fw test`, `make -C fw sim` and kore2view's sixteen checks against a fake device; `make -C fw splash` renders the scenes to images. The bytes it writes are listed in `fw/MILESTONES.md` M5 for the owner to review before the tester runs it. Each clone image reports `bcdDevice` `0xA000` + milestone. Changes to `fw/common/` are allowed even when they change an already tested image: the tested images are in git (table "Tested images" in `fw/README.md`: commit and md5 for each). Say so in the commit message and the milestone notes whenever a change alters a tested image. Nothing there writes U101; from M4 on the images write the LED and config PSoCs, with the same kinds of bytes NI's host and stock's power-up send.

## Host driver and open questions

`libkore2/` is the in-progress open-source host driver (C, libusb; `make -C libkore2 test` runs the device-free tests). It runs on hardware inside kore2view's live view, which has decoded the tester's unit under stock v8 and under the M3 and M4 clones. Its `0c` and `0f` packets (`k2_cmd_leds`, `k2_cmd_config`) have run on the unit through the M4 bench: stock and the clone each echoed both, and the walk under the clone lit every LED where libkore2's tables put it (notes 10.16). Its LCD calls are not yet tested on a device (M5's bench uses them); from 0.6.0 its LCD sender reads each `08`'s echo, without which the firmware (stock or clone) takes no further command (notes 10.17). `docs/OPEN_QUESTIONS.md` lists every unanswered probe question, grouped, with how to answer each; update it when a result arrives instead of scattering questions through `FIRMWARE_NOTES.md`.
