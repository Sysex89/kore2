# KORE 2 open drivers and firmware

Open-source work on the **Native Instruments KORE 2** controller (USB `17cc:4712`). NI's drivers are old, closed and Windows/macOS only, so this project rebuilds the stack from the device up:

1. **Host driver** for the stock firmware: `libkore2` (C, libusb), cross-platform.
2. **Replacement firmware** for the controller's USB chip (Cypress FX2LP, an 8051), first as a clone of the stock protocol, later class-compliant USB-MIDI.
3. **New functionality** on that firmware, once 2 works.

Everything about the device was learned by reading NI's driver installers and by probing one unit. Every claim in the notes carries a confidence label: measured, read from a disassembly, or inferred.

## Status

| Part | State |
|---|---|
| Protocol notes | Most of the USB protocol, LED map, LCD and input reports are documented in `docs/FIRMWARE_NOTES.md` |
| `libkore2` | Decodes buttons, knobs, wheel and touch, and passes pedal/footswitch values through raw; tested offline against recorded captures |
| `kore2view` | Run on the real device; the input mapping checks out. Also the firmware bench: loads an image into RAM and runs its checks (not yet run on a device) |
| `fw/` | Milestone M0 (a test image loaded into RAM) is built but has not run on a device yet |

There is **one test unit**, owned by a collaborator. The project owner has no device, so every hardware test is shipped as a tarball with exact steps (`tools/README.txt`), run remotely, and the output sent back. Results go into `docs/OPEN_QUESTIONS.md`.

## Directory map

```
README.md          you are here
docs/
  FIRMWARE_NOTES.md   what is known about the stock firmware, protocol and NI's host software
  OPEN_QUESTIONS.md   every open question, grouped, with how to answer it
  hardware.md         board inventory from the teardown photos
libkore2/          host driver library, plus kore2ctl (command-line tool: info, events, LEDs, LCD, record, replay)
kore2view/         SDL3 app: draws the panel and lights the control you press; firmware bench (load + checks)
fw/                replacement firmware for the FX2LP (SDCC); MILESTONES.md is the plan
tools/             probe kit for the test unit: descriptor dump, device info, RAM read, I2C read, RAM loader
analysis/          reverse-engineering scripts (firmware extraction, radare2 labels, knob model)
captures/          recorded input sessions from the test unit, replayable without a device
```

Local only, not in git: `reference/` (third-party inputs: the OpenKoreBridge project, NI's installers, teardown and product photos), `work/` (binaries extracted from those installers, untrusted, never run), `dist/` (tarballs built by the `package.sh` scripts).

## Quick start (no device needed)

```
make -C libkore2 test                                  # protocol and decoder tests
make -C kore2view && kore2view/kore2view --replay captures/buttons.txt
make -C fw                                             # needs SDCC
python3 -I analysis/knob_model.py                      # knob decode model self-test
```

Dependencies: `gcc make pkg-config`, libusb-1.0 dev headers, SDL3 >= 3.2 dev headers for `kore2view`, and SDCC for `fw/`. Per-distro package names are in each directory's README.

With a device, `kore2view/kore2view` (no arguments) shows live input. See `kore2view/README.md` for the udev rule that avoids running it as root.

## Safety rules

The KORE 2 boots its firmware from a small I2C EEPROM on the main board, and the panel uses five PSoC microcontrollers. Overwriting either could brick the unit, and there is no verified recovery path yet. So:

- **Custom firmware is loaded into RAM only.** Unplugging the device restores the stock firmware.
- **Nothing reprograms the EEPROM or the PSoCs' flash** until a verified backup and a recovery path exist (`docs/OPEN_QUESTIONS.md` A6/A7). Routine commands such as LED updates do reach the PSoCs over I2C, as NI's own driver does on every plug-in.
- The tools that write chip memory or hold the 8051 in reset (`kore2_a0 dump-held`, `kore2_load`) refuse to run without an explicit `--yes-...` flag; kore2view's LOAD button needs a second click to confirm. Normal protocol commands (LEDs, LCD, config) need no flag.

## Where to start reading

- Protocol and firmware: `docs/FIRMWARE_NOTES.md`, sections 3 (how firmware reaches the device), 4 (the stock firmware) and 10 (the device test plan and its measured results).
- What to do next: `docs/OPEN_QUESTIONS.md` and `fw/MILESTONES.md`.
- The hardware: `docs/hardware.md`.
