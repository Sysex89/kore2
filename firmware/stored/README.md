# stored: fw-B kept in the boot EEPROM (Path B)

Path B makes the KORE 2 a USB-MIDI controller by itself: the firmware lives in the controller's boot EEPROM U101, so it works on any computer with nothing installed. That is the project's end target: non-technical owners reviving dead KORE 2s. Path A (`../full/` and `../loader/`) gets the full firmware in from the host at every plug-in instead; `../README.md`, "Two paths", compares them.

**Nothing here writes U101.** Writing it needs the owner's explicit word, and that unit's own backup verified first (the EE image, `tools/fx2/README.md`). Until then everything on this path runs from RAM, like every image in the project.

## Why a cut of fw-B

U101 is a 24C64: 8,192 bytes. The full firmware has 15,021 bytes of code, and even compressed it needs about 11.4 KB (LZSS estimate; xz gets 9.1 KB), so it cannot be stored whatever the packing. A 24C256 in U101's place would hold it, but that means soldering on every unit. This path keeps the board as it is and stores a smaller image.

## What U101 would hold

The design is `docs/FIRMWARE_NOTES.md` 10.25:

```
0x0000   the starter: a C2 boot image (header, records, the record that starts the 8051).
         The only part the FX2's boot ROM loads. About 0.5 KB, written once, never updated.
then     the main firmware: a header (length, checksum, version), then the image compressed.
0x1FFF   the end of the 24C64.
```

At power-up the boot ROM copies the starter into RAM and starts it. The starter:

1. reads the main firmware's header and data over I2C, as EE reads U101;
2. enters **safe mode** if the checksum is wrong (an interrupted update) or a chosen pair of buttons is held: it clears RENUM and reconnects, so the FX2 core's own device appears and takes a `0xA0` load. SM rehearsed exactly this on the owner's unit (10.31);
3. otherwise unpacks the image into RAM from `0x0000` and jumps to it.

The starter can sit high in RAM while it unpacks: S1's code ends at `0x26D5`, and XDATA starts at `0x3B80`. In safe mode the core shows the IDs in the starter's C2 header (10.31: NI's header gives `0000:0000`), so ours would carry IDs of our own.

A fault in the starter itself is not covered by this; JP2's cap is the way back then (10.26, 10.27).

## The budget

```
make -C firmware budget
```

prints each image's code against the room U101 leaves for the main firmware: 8,192 bytes, less 512 for the starter (an estimate) and 8 for the main header, so 7,672 bytes compressed. The compression is an estimate too: greedy LZSS with a 2 KB window (`budget.py`), the kind of format a decoder of about a hundred bytes of 8051 code unpacks. The exit status is 1 when S1 does not fit.

| Image | Code | LZSS estimate | Deflate, for comparison | U101 |
|---|---|---|---|---|
| S1: controls and DIN | 9,915 | 7,607 | 6,556 | fits, 65 to spare |
| S1 plus the LEDs (B3's set) | 11,403 | 8,637 | 7,420 | over by 965 |
| B4: everything | 15,021 | 11,392 | 9,790 | over by 3,720 |

The three ways to more room: a stronger format than LZSS (deflate-class formats get about 1 KB more out of S1, but need a bigger decoder in the starter), a starter smaller than 512 bytes, and smaller code. The biggest modules are `panel.c` (3,153 bytes), `knob.c` (1,857) and `usb.c` (1,543). SDCC's `--opt-code-size` saves nothing on this code.

## S1, the first cut

`s1.c` is fw-B in B2's configuration: the buttons, touches, knobs, wheel and pedals send the MIDI map on port 1 (`../README.md`), and port 2 is the DIN jacks. The host's LED and LCD messages on port 1 are counted and dropped. It links the same `common/` code as B4, less `leds.c`, `lcd.c` and `screen.c`, and without I2C writes.

- **bcdDevice `0xB081`**: inside the `0xB0nn` range that libkore2, the loader and kore2view take as fw-B, with the low byte's top bit marking the stored line (`common/desc.h`). The debug block's magic is `K2B8`, which kore2view's peek decodes as fw-B's.
- **Tested:** `make -C firmware test` drives its main-loop pass in `tests/test_panel.c` (the controls against libkore2's decode, on the recorded captures). It has not run on a unit, and neither did B2.
- **Load it:** `kore2view/kore2bench s1`, or pick `s1.ihx` in kore2view's firmware column. The bench knows it only as a plain image so far: a RAM write test, the load with a 16 KB read-back, and NI's firmware back after the replug. By hand: `sudo tools/kore2_load load firmware/build/s1.ihx --yes-load-ram`, then `amidi -l`. Unplugging brings NI's firmware back.

## The pieces

| Piece | Where | State |
|---|---|---|
| The main firmware | `s1.c` | Builds; host tests pass; not run on a unit |
| The size check | `budget.py`, `make budget` | Done; both of its numbers are estimates |
| The starter | | To write: I2C read (EE's), checksum, the unpacker, the button read, safe mode |
| The packer | | To write: host-side, S1 compressed with its header after the starter's C2 image, one 8 KB file; libkore2's `k2_c2_parse` reads the C2 part back |
| The bench | | To write: S1's checks (as B4's, without lights and display), and the starter tested from RAM before anything is stored |
| The writer | | Waits on the owner's word: the 8 KB file into U101, after that unit's backup is verified |

## Open decisions (the owner's)

- **What the stored image keeps.** Controls and DIN fit; the LEDs do not yet (965 bytes over); the display is out of reach. What the LCD shows when nothing initialises it is not known.
- **The touch config.** From B3 on, fw-B writes NI's touch config to the PSoC at `0x24` once at the start (`leds_boot_config` in `common/leds.c`). S1, like B2, writes nothing over I2C, so whether the knob touches register without that write is not known.
- **The safe-mode buttons.** Not F1: it reads closed on the owner's unit.
- **The IDs in the starter's C2 header**, which only safe mode shows.
- **Whether and when U101 is written**, and on which unit first.
