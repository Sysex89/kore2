# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Project goals

The device is the Native Instruments KORE 2 controller (USB VID `0x17cc`, PID `0x4712`). The owner's goals, in dependency order:

1. **Open-source host drivers** for NI's firmware: `libkore2`. Done as far as the protocol goes; it runs under kore2view on the units.
2. **Class-compliant replacement firmware** on the FX2LP (8051): fw-B in `firmware/`, a USB-MIDI 1.0 device. It passes every bench check on the tester's unit, and loads itself at every plug-in through `kore2-midi`.
3. **New functionality** on that firmware; scope deliberately left open.

**End target (the owner, 2026-11-08): non-technical consumers who revive dead KORE 2 hardware**, so plug-and-play with the firmware stored in the EEPROM U101 is the finish line.

**Two paths, both worked on (the owner, 2026-12-02);** `firmware/README.md`, "Two paths":
- **Path A, loaded:** the full fw-B (`firmware/full/b4.c`, about 15 KB of code) is too big for U101 (a 24C64, 8 KB) even compressed, so `kore2-midi` (`firmware/loader/`), installed on the host like a driver, loads it into RAM at every plug-in. Works on Linux.
- **Path B, stored:** a cut of fw-B for U101 (`firmware/stored/`), stored compressed behind a starter of about 0.5 KB that the boot ROM loads, unpacks it, and offers the safe mode of `docs/FIRMWARE_NOTES.md` 10.25 (SM tested that on the owner's unit). The first cut, S1 (`stored/s1.c`: controls and DIN, no LEDs or LCD), builds and passes the host tests, and `make -C firmware budget` estimates 65 bytes to spare. The starter, packer, bench entry and writer are to do; what S1 keeps, the safe-mode buttons and writing U101 at all are the owner's decisions (`firmware/stored/README.md`). A 24C256 in U101's place is not one of the paths: it needs soldering on every unit.

The owner wants the bench kept as the test path, not hand-run commands: kore2view's window for the tester, `kore2bench` from Claude's shell for the owner's unit. Linux only: Windows is out of scope (the owner, 2026-11-18), and the macOS loader is written but untested.

## Safety rules

- **RAM only.** Every image is loaded into the FX2's RAM through `0xA0`; a power cycle brings NI's firmware back from U101. All device writes go through `libkore2/src/kore2_fx2.c`, whose header lists what it may write (RAM below `0x4000` and CPUCS).
- **U101 is never written without the owner's explicit word**, and never before that unit's own backup is verified. It may be read (the EE image does it). The board does not protect it: its WP pin is tied to GND, so an I2C write from any firmware would change it. JP2's cap disables U101 when pulled (the hardware rescue, `docs/FIRMWARE_NOTES.md` 10.26, 10.27); the cap stays on otherwise.
- **No PSoC reprogramming.** Firmware may write the LED and config PSoCs with the same kinds of bytes NI's host and firmware send.
- **`work/` holds untrusted vendor binaries: never run any of it.** Disassemble with `r2 -a 8051 -b 8 -N`.
- **Serials stay out of git.** `u101-*.bin` backups and `kore2view-log-*.txt` hold a unit's serial; `.gitignore` excludes them. Never put a serial in a tracked file.

## Repository layout

`README.md` is the human entry point. A whitelist `.gitignore` tracks only our own work.

Tracked:
- `firmware/`: fw-B (SDCC), two images from one `common/` (USB, USB-MIDI, DIN UART, panel I2C, knob decode, map, LEDs, LCD, debug block): `full/b4.c` → `build/b4.ihx` (Path A) with `loader/` (`kore2-midi`), and `stored/s1.c` → `build/s1.ihx` (Path B) with `stored/budget.py` and `stored/README.md`. `tests/` (gcc host tests on models, ucsim scripts, B1's and B3's main-loop passes as fixtures; `test_panel` drives S1's pass, `test_screen` B4's). `README.md` (the two paths, use, MIDI map, SysEx, how to change it, tested images), `MILESTONES.md` (decisions and the record of B0..B5 and of Path B).
- `libkore2/`: the host library (`kore2.h` NI's firmware, `kore2_midi.h` fw-B's client and map, `kore2_fx2.h` RAM loading) and `kore2ctl`.
- `kore2view/`: the SDL3 panel view and firmware bench, `kore2bench` (the bench in a terminal), and `tests/` (the fake KORE 2).
- `tools/`: `kore2_load`, `70-kore2.rules` (udev), and `fx2/` with the tool images EE (`eedump/`, dumps U101) and SM (`safemode/`, the safe-mode and rescue test). `fx2/common/` is fw-A's code, which the fake bench also runs as its model of NI's firmware.
- `docs/`: `FIRMWARE_NOTES.md` (everything learned, numbered sections, confidence labels), `hardware.md` (boards, units).
- `captures/`: `kore2ctl record` sessions from both units (no serial inside), replay input for kore2view and the tests.

**The tag `research-2026-12`** holds the full research tree as of 2026-12-02: fw-A (the stock-compatible clone, milestones M0..M6 in `fw/`), fw-B's B0..B3 images, the tester's probe kit (`tools/kore2_probe` and others, `package.sh`), `analysis/` (`fx2extract.py`, `fx2parse.py`, `kore2_names.r2`, `knob_model.py`), `docs/OPEN_QUESTIONS.md` and `docs/multimeter-u101.md`. FIRMWARE_NOTES cites paths and question IDs (A7, B10, C6 ...) from that tag. Main keeps what someone needs to build, run and change the firmware. New open questions go into the FIRMWARE_NOTES or MILESTONES section they belong to.

Local only (untracked): `reference/` (OpenKoreBridge, NI's installers, teardown and product photos), `work/` (binaries extracted from NI's installers), `dist/`.

## Commands

```
make -C firmware [test|sim|budget]     # fw-B's two images; host tests; B4 in ucsim (some minutes); S1 against U101
make -C firmware/loader [test]         # kore2-midi with b4.ihx built in; its test needs no KORE 2 on the bus
make -C tools [test]                   # kore2_load, EE and SM; their host tests
make -C tools/fx2 sim                  # EE and SM in ucsim
make -C libkore2 test
make -C kore2view                      # kore2view and kore2bench
make -C kore2view -j10 bench           # 17 runs of the bench against the fake device: run after changing src/fw.c
```

SDCC is `sdcc-sdcc` on Fedora (the Makefiles find it). Cap parallel jobs at 10.

## The units and the bench

- **The tester's unit** (v8, Linux): every fw-B check passed there (B4 15/15, 2026-11-18). The tester runs kore2view's window and sends back the SAVE LOG file.
- **The owner's unit**, on this laptop since 2026-12-02 (v8): F1 is stuck closed, and its knob caps are not NI's, so knob touch does not register. The udev rule `tools/70-kore2.rules` is installed, and so is **the loader**, so the unit becomes fw-B at every plug-in. The other bench entries' last check waits for NI's firmware after a replug, so `sudo firmware/loader/install-linux.sh --uninstall` first (and reinstall after).
- **Run tests from Claude's shell** with `kore2view/kore2bench [--notify] IMAGE` (`b4`, `eedump`, `safemode`, `loader`, `rescue`; `s1` only as a plain load so far; `--list`). It prints `>>>` requests to the person, who answers on the KORE 2 (PLAY/STOP, replugs). sudo goes through the KDE popup: `SUDO_ASKPASS=/usr/bin/ksshaskpass sudo -A ...`. Don't paste commands for the owner to run or open GUI windows.
- `make -C kore2view bench` runs the same checks against a fake libusb whose KORE 2 runs `tools/fx2/common` as NI's firmware and the image under test under gcc, with a scripted person (`kore2view/tests/README.md`).

## fw-B facts to keep in mind

- **USB:** `1209:0001` (pid.codes' test PID; the project's own `1209:4B32`, "K2", is requested from pid.codes in their PR #1420, opened 2026-12-02 and not yet merged: switch the image, libkore2, the loader, the udev rule and kore2view to it only once it is merged), bcdDevice `0xB004` (B4) and `0xB081` (S1; `0xB080` + the version marks the stored line, inside the `0xB0nn` range every host tool takes as fw-B), two interfaces (AudioControl, MIDIStreaming), EP2 OUT and EP6 IN (a high-speed bulk endpoint must declare 512 bytes; EP1 has 64).
- **The owner's decisions:** knobs as relative CCs decoded on the 8051; buttons as CCs (127/0), not notes, so a DAW playing the port as a keyboard stays silent; host-driven LEDs and LCD with local defaults; the DIN jacks as port 2. The CC numbers, CC 15 for the wheel, CC 89 for the backlight, the jacks' controllers and the SysEx format `F0 7D 4B 32 <cmd>` are Claude's choices. The map exists twice (`firmware/common/map.c`, `libkore2/src/kore2_map.c`); a test holds them equal.
- **Space:** B4 uses 15,047 of the 15,232 bytes of code room (185 left); internal RAM is full; the DIN rings live in the FX2LP's 512-byte data RAM at `0xE000`. S1's limit is U101 instead: `make -C firmware budget` (LZSS estimate against 8,192 − a 512-byte starter − an 8-byte header). A change to `common/` reaches both images.
- **No initialised `__xdata`/`__pdata`:** SDCC's start-up would write them through P2, which is IOC on the FX2; the Makefiles reject such a link (FIRMWARE_NOTES 10.19).
- **INT1 (the encoder PSoC's interrupt) never fires under fw-B**, cause unknown (B10); `panel.c` reads the encoder block at the start and every 100 ms instead, and that is how the knobs work.
- **Contrast** defaults to 17 (the owner's choice on their unit, 2026-12-02); the host can set it with SysEx `04`.

## Conventions

- **Tested images:** `firmware/README.md` and `tools/fx2/README.md` list each image that ran on a unit, with commit and md5. A change to shared code may alter a tested image; say so in the commit message, and add a row once the new build has run on a unit.
- **FIRMWARE_NOTES** has numbered sections and a confidence label on every claim ([measured], [read], [inferred], [open]); add a section for each result from a unit.
- **OpenKoreBridge** (`reference/OpenKoreBridge-main/`, a Raspberry Pi project that drives NI's firmware) is a protocol reference, not a model: the owner considers it sloppy. Verify its claims against `driver/module_src/*.c` and its C/Python sources, extract facts, don't clean it up, and don't run its `install.sh` (it reboots the host).

## Hardware (summary; detail in `docs/hardware.md`)

Main board: U100 = Cypress CY7C68013A-100AXC (FX2LP, 8051 + USB 2.0, 16 KB RAM, no flash, 24 MHz); U101 = 24C64 boot EEPROM at `0x51` (WP to GND), holding a `C2` image of NI's v8 (4,183 bytes); JP2 = the boot-EEPROM disable; U400 = CY8C21534 PSoC; U300 = 6N137 (MIDI IN). Front panel: four more CY8C21534 PSoCs (U203..U206) with bare ISSP footprints, three 74HC165s, 8 knobs, the wheel, 22 buttons and a 128x64 ST7565-class LCD. The panel's PSoCs sit at 7-bit I2C `0x23`..`0x27`. NI's drivers carry firmware v10 (extracted to `work/fw/kore2_4712.bin`); both units boot v8 from U101, and the FX2 core answers `0xA0` itself whatever runs (FIRMWARE_NOTES 10.7). Next hardware work: SV1 and the programming footprints, measure the crystal.
