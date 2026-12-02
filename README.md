# KORE 2 open drivers and firmware

The Native Instruments KORE 2 is a well-built USB controller with eight touch-sensitive knobs, a scroll wheel, an LCD and lit buttons. NI abandoned it: its drivers are closed and old, and they exist only for Windows and older macOS. This project gives the hardware a second life with open-source software, from the host driver down to the firmware inside the controller.

The main result is **a new firmware that turns the KORE 2 into a standard USB-MIDI controller**: plug it in, and any music program sees a MIDI device with two ports, the panel and the 5-pin MIDI jacks. Every button, knob, knob touch, the wheel and the pedal jacks send MIDI; the program can light every button and draw on the display through MIDI. No NI software and no special driver.

Everything known about the device was learned by reading NI's driver installers and testing on two real units. `docs/FIRMWARE_NOTES.md` labels every claim as measured, read from a disassembly, or inferred.

## What is here

```
firmware/          the USB-MIDI firmware (fw-B, C for the FX2LP's 8051, SDCC): full/ and loader/ for
                   Path A, stored/ for Path B (below)
libkore2/          host library (C, libusb): NI's firmware, the USB-MIDI firmware's map, RAM loading; kore2ctl
kore2view/         an on-screen KORE 2 that lights the control you touch, and the firmware test bench;
                   kore2bench, the same bench in a terminal
tools/             kore2_load (an image into RAM by hand), 70-kore2.rules (udev), and in fx2/ two tool
                   images: EE (back up the boot EEPROM) and SM (the safe-mode and rescue test)
docs/              FIRMWARE_NOTES.md (everything learned about the device), hardware.md (the boards)
captures/          recorded panel sessions, replayable with no device
```

| Part | State |
|---|---|
| `firmware/` | Path A: passes every bench check on the tester's unit (B4, 15 of 15, 2026-11-18) and loads itself at every plug-in on the owner's (the loader, 7 of 7, 2026-12-02); Linux tested, the macOS loader written but untried. Path B: the first stored cut (S1) builds and passes the host tests; its starter is still to write. |
| `libkore2` | Decodes NI's firmware's reports (buttons, knobs, wheel, touch; pedals raw), drives its LEDs and LCD, and maps the USB-MIDI firmware's messages back to the same events. |
| `kore2view` | The panel mapping checks out on the tester's unit; its bench runs every image here and has a fake KORE 2 for testing it with no device. |
| `tools/fx2` | EE backed up the boot EEPROM of both units; SM and the rescue through the bare chip (jumper JP2's cap off) brought NI's firmware back from that backup. |

**Safety.** The controller boots NI's firmware from a small EEPROM (U101), and its panel runs on five PSoC chips. Nothing in this project writes the EEPROM or reprograms a PSoC. Our firmware goes into the USB chip's RAM only, so **unplugging the controller always brings NI's firmware back**. That is also why the USB-MIDI firmware needs its loader today: at every plug-in NI's firmware starts first, and `kore2-midi` replaces it in RAM within about 2 seconds.

## Two paths

The controller's USB chip has no flash: at every power-up it copies its firmware from the 8 KB EEPROM into RAM. Our firmware can take over in two ways, and the repository works on both:

- **Path A, loaded** (`firmware/full/`, `firmware/loader/`): the full firmware, with the controls, the lights, the display and the MIDI jacks, has about 15 KB of code: too big for the EEPROM. `kore2-midi`, a small program installed on the computer like a driver, loads it whenever the controller is plugged in. This works today, on Linux.
- **Path B, stored** (`firmware/stored/`): a smaller cut of the same firmware kept in the controller's own EEPROM, so it works on any computer with nothing installed. The EEPROM would hold a starter of about 0.5 KB, which the chip loads at power-up, and the firmware compressed in the rest. The first cut, S1 (controls and MIDI jacks, no lights or display), builds and passes the host tests, and `make -C firmware budget` estimates that it fits with 65 bytes to spare. The starter, and the tools that pack and write the EEPROM, are still to come; writing it waits on the owner's word.

`firmware/README.md` compares the two, and `firmware/stored/README.md` has Path B's design, budget and open decisions.

## Quick start (Linux)

Install the build tools (Debian 13 "trixie" or newer, or Fedora; older Debian lacks SDL3, see `kore2view/README.md`):

```
# Debian
sudo apt install build-essential pkg-config libusb-1.0-0-dev libsdl3-dev sdcc alsa-utils
# Fedora
sudo dnf install gcc make pkgconf-pkg-config libusb1-devel SDL3-devel sdcc alsa-utils
```

Let your user open the controller without sudo, then replug it:

```
sudo cp tools/70-kore2.rules /etc/udev/rules.d/ && sudo udevadm control --reload-rules
```

Build (on the machine you run on):

```
make -C firmware && make -C firmware/loader     # the USB-MIDI firmware and its loader
make -C kore2view                               # the viewer and the bench (builds libkore2 too)
make -C tools                                   # kore2_load and the tool images
```

**Make it a MIDI controller at every plug-in:**

```
sudo firmware/loader/install-linux.sh              # then replug; `amidi -l` lists "KORE 2 MIDI"
sudo firmware/loader/install-linux.sh --uninstall  # back to NI's firmware at the next plug-in
```

`firmware/README.md` has the MIDI map (which control sends which CC), how to set the lights, and the display's SysEx.

**Look at the panel under NI's firmware** (with the loader removed): `kore2view/kore2view --detach`. Press buttons, turn knobs, touch knob tops; the matching control lights up on screen.

**Load the firmware once and check it**, with a person at the controller: `kore2view/kore2bench b4`, or pick `b4.ihx` in kore2view's firmware column and click LOAD twice. Plug a MIDI cable from the KORE 2's MIDI OUT to its own MIDI IN first, and answer the questions with PLAY or STOP on the controller.

## Hacking on it

No device needed for these:

```
make -C libkore2 test           # the host library
make -C firmware test           # the firmware under gcc, against models of the USB core, the PSoCs and the LCD
make -C firmware sim            # the real 8051 image in ucsim (from the sdcc package)
make -C firmware budget         # Path B: would the stored image fit the EEPROM
make -C tools test              # the tool images under gcc
make -C kore2view -j10 bench    # the whole bench against a fake KORE 2, with a scripted person
kore2view/kore2view --replay captures/buttons.txt
```

Where to start:
- **Change what the controls send:** `firmware/common/map.c`, and the same table in `libkore2/src/kore2_map.c`; `make -C firmware test` fails if they differ.
- **Change the display or its SysEx:** `firmware/common/screen.c` and `screen.h`.
- **Mind the space:** the full firmware has 185 bytes of code room left in the 16 KB of RAM, and the stored one has to fit the EEPROM compressed (`firmware/README.md`, "Changing it"). A change in `firmware/common/` reaches both.
- **Understand the hardware:** `docs/FIRMWARE_NOTES.md` sections 3, 4 and 10, and `docs/hardware.md`.

Every write to the device goes through one file, `libkore2/src/kore2_fx2.c`, whose header lists what it may write (RAM below `0x4000` and the 8051's reset, nothing else).

**The way here.** The work went through a stock-compatible clone of NI's firmware (fw-A, milestones M0..M6), the USB-MIDI firmware's earlier steps (B0..B3), a probe kit, reverse-engineering scripts, the list of open questions, and step-by-step test sheets for the tester. All of it is in the git tag `research-2026-12` (`git checkout research-2026-12`). `docs/FIRMWARE_NOTES.md` cites its paths and question IDs.

**Thanks** to [phreneerees](https://github.com/phreneerees), the tester, who ran every hardware test on his own KORE 2, from the first image of our own code on 2026-11-01 to the USB-MIDI firmware passing all fifteen checks, the jumper and multimeter sessions and the rescue among them.

**Licence:** MIT (`LICENSE`). It covers this repository's own code and docs, not NI's firmware, drivers or anything in `reference/` and `work/`.

Not in git: `reference/` (third-party material: NI's installers, photos, OpenKoreBridge), `work/` (binaries extracted from NI's installers: untrusted, never run), `dist/`, and any `u101-*.bin` backup (it holds the unit's serial number).


Made with 🚡 in Berlin and Athens
