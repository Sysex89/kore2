# tools: kore2_load and the two tool images

`make -C tools` builds `kore2_load` (needs libusb-1.0) and, in `fx2/`, the tool images EE and SM (needs SDCC). `make -C tools test` runs the tool images' host tests under gcc.

## kore2_load

Puts a firmware image into the KORE 2's RAM, and nowhere else. It works on NI's firmware and on fw-B alike, through the `0xA0` vendor request that the FX2 core answers in hardware whatever firmware runs (`docs/FIRMWARE_NOTES.md` 10.7). It claims no interface, so no driver is detached.

```
kore2_load check FILE.ihx                     parse only, no USB
kore2_load peek <addr> <len> [--out FILE]     hold the 8051, read RAM, always release
kore2_load ramtest --yes-write-ram [addr]     hold, save 256 bytes, write a pattern, read back, restore, release
kore2_load load FILE.ihx --yes-load-ram       hold, clear RAM, write the image, read it all back, release
kore2_load --version
```

For example, fw-B by hand, without the loader service:

```
sudo tools/kore2_load load firmware/build/b4.ihx --yes-load-ram
sudo tools/kore2_load peek 0x3e00 0x120          # fw-B's debug block (firmware/common/debug.h); restarts the image
```

What it can write is RAM below `0x4000` and CPUCS (hold and release), nothing else: never the boot EEPROM U101 and never the PSoCs. All device access goes through `libkore2/src/kore2_fx2.c`, whose header lists exactly what is written and when the 8051 is released. If RAM cannot be verified, the 8051 is left in reset and the tool says so; unplugging restores NI's firmware.

Without the udev rule `70-kore2.rules` (here; the top `README.md` says how to install it), run it with sudo.

## fx2/: EE and SM

Two small RAM-only images for jobs around the boot EEPROM. They are not steps of the MIDI firmware. Both run from kore2view's firmware column or `kore2bench`, which also check what they did; `fx2/README.md` describes them.

- **EE** (`fx2/eedump/`) reads U101 into RAM, so the bench can save a backup, `u101-<date>-<time>.bin`. That file holds the unit's serial number: keep it private.
- **SM** (`fx2/safemode/`) hands USB back to the FX2 core, which then shows its own bare device, and the bench loads NI's firmware into it from that backup. It rehearses the rescue of a unit whose EEPROM held a broken firmware.
