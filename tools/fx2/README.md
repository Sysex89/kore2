# tools/fx2: EE and SM, two tool images for the FX2LP

Two small images for the KORE 2's 8051, built with SDCC and loaded into **RAM only**. They are not steps of the MIDI firmware. They exist for the boot EEPROM U101: EE makes the per-unit backup that any write to U101 would depend on, and SM rehearses the rescue of a unit whose U101 held a broken firmware. Neither writes U101 or any PSoC.

```
make -C tools/fx2          # build/eedump.ihx, build/safemode.ihx (needs sdcc)
make -C tools/fx2 test     # host tests under gcc: tests/test_eedump.c (76 checks), tests/test_safemode.c (19)
make -C tools/fx2 sim      # the real images in ucsim (s51, from the sdcc package)
```

Run them from kore2view's firmware column (pick the image, LOAD twice) or with `kore2view/kore2bench eedump` / `kore2bench safemode`. The bench runs the checks below and saves a log. `make -C kore2view bench` runs the same checks against a fake device.

`common/` is fw-A's code: the stock-compatible clone of NI's v8 firmware, whose milestones M0..M6 live in the tag `research-2026-12`. EE links its I2C driver and delay; SM links only the delay. kore2view's fake device compiles the rest as its model of NI's firmware.

## EE: read U101 into RAM

`eedump/eedump.c` has no USB code. At start it probes `0x50..0x57` and reads the first 8 KB of the part that answers into RAM at `0x1800..0x37FF`. Then it reads 32 bytes at EEPROM address `0x2000` to tell an 8 KB part from a larger one (a 24C64 ignores the higher address bits and wraps), sums the buffer, and idles. A status block at `0x3E00` says what happened: magic `K2EE`, state, chip, ack map, address size, bytes done, I2C errors, wrap, sum. Its layout is in `eedump/eedump.h`.

**What goes on the bus, and nothing else.** First, eight 1-byte current-address reads, one per address `0x50..0x57`. Then, for each of 64 chunks of 128 bytes:

1. START;
2. the chip's write address (`0xA2` for `0x51`), then the address high and low bytes;
3. a repeated START, with no STOP before it;
4. the read address (`0xA3`) and 128 bytes, the master NACKing the last;
5. STOP.

Each chunk gets up to 3 tries. Last comes one such read of 32 bytes at `0x2000`.

**Why it cannot write the part.** A 24Cxx starts a write cycle only after a data byte follows the address bytes and a STOP arrives. `i2c_read_at` (in `common/i2c.c`, behind `FWA_EEPROM`) goes from the address bytes straight into a read, and the image links no write routine. `tests/test_eedump.c` models the part and requires 0 data bytes and 0 write cycles in every case, faults included.

**The bench (nine checks).**
- RAM test and load.
- The status block 3 s after the release.
- The chip: address, address size, and the size from the wrap.
- The checksum, the host's against the image's.
- The `C2` boot header, walked record by record to the CPUCS record. The serial's offset is logged, never its bytes.
- A second dump that must be identical.
- The file `u101-<date>-<time>.bin` next to the app.
- The replug.

**The file holds the unit's serial number**; `.gitignore` keeps it out of git.

By hand:

```
sudo tools/kore2_load load tools/fx2/build/eedump.ihx --yes-load-ram
sleep 3
sudo tools/kore2_load peek 0x1800 0x2638 --out u101-raw.bin    # 8 KB of EEPROM, then the 0x38-byte status block
```

Then replug.

**On the units.** On the tester's unit (2026-11-08) and the owner's (2026-12-02), U101 is an 8 KB part at `0x51` with two address bytes. Each holds a `C2` image of NI's v8 firmware: 17 records, 4,183 bytes, then `FF`. The header IDs are `0000:0000`. On the tester's unit two dumps were identical, with 0 I2C errors. The two units' images differ only in the serial number (`docs/FIRMWARE_NOTES.md` 10.24).

## SM: hand USB back to the FX2 core

`safemode/safemode.c` has no USB code of its own. It records REVID, CPUCS and USBCS, sets the clock to 24 MHz, then:

1. writes `USBCS = 08` (DISCON set, RENUM clear);
2. waits 1.5 s;
3. writes `USBCS = 00`, going back on the bus with RENUM still clear;
4. idles.

With RENUM clear, the FX2 core answers the host by itself as its built-in device, and that device takes `0xA0` loads. This is the "safe mode" a firmware stored in U101 would need (`docs/FIRMWARE_NOTES.md` 10.25). The image writes CPUCS and USBCS and nothing else. Its status block is `K2SM` at `0x3E00` (`safemode/safemode.h`).

**The bench (nine checks).**
1. Load through NI's firmware.
2. The core's own device appears on the same USB port. It is found by its port, because its IDs are not ours (`k2_fx2_open_port`).
3. A peek through that device.
4. The device comes back after the peek's restart.
5. The newest `u101-*.bin` next to the app, or `--backup FILE`, parsed as a `C2` image (`k2_c2_parse`).
6. NI's firmware from that backup loaded into RAM through the core's device.
7. That firmware back on the same port as `17cc:4712`, with the person pressing a button.
8. The replug.

It is the rescue, rehearsed with no write.

**On the owner's unit (2026-12-02).** All nine checks passed. The core's own device is `0000:0000`, bcdDevice `0x0000`, class `ff`, at high speed, 2.06 s after the release. v8 loaded from the backup through it, and ran, panel included (`docs/FIRMWARE_NOTES.md` 10.31).

## The rescue (no image)

The bench's RESCUE entry is the hardware half of the same idea. With jumper JP2's cap pulled, U101 is cut off and the FX2 starts as Cypress's bare `04b4:8613`. The bench loads NI's firmware into it from the backup and checks that the panel answers (PLAY alone, down and up). Then it asks for the cap to go back on and the unit to be replugged. It passed on the tester's unit on 2026-11-16 (`docs/FIRMWARE_NOTES.md` 10.26, 10.27). The bare chip's IDs need their own udev rule, or sudo.

## Tested images

The source of a tested image is in git at the commit given; at that commit the images lived in `fw/`, and `make -C fw` rebuilds them.

| Image | On the unit | Built from commit | Size | md5 of the `.ihx` |
|---|---|---|---|---|
| `eedump.ihx` | 2026-11-08, tester's unit | `29a0692` | 1,311 B | `d00a7935b8df97a12c5bd52b55d65d2d` |
| `safemode.ihx` | 2026-12-02, owner's unit | `8748413` | 462 B | `ffbf4cfcee5f5ab0128a891d47bbe4e9` |

Both images build byte-identical from this tree.
