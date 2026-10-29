# KORE 2: open questions from the probe work

State as of tools 0.5.0 / libkore2 0.1.0. Everything measured so far came from **one unit** (the buddy's, stock firmware v8). "Offline" means it can be answered from the files we already have (`work/fw/kore2_v8_ram.bin`, the v10 image, the NI binaries); "Device" means it needs the hardware and the buddy. Facts and evidence live in `FIRMWARE_NOTES.md`; this file only lists what is still unknown and how to find out.

## A. Firmware loading and recovery (goal 2)

| # | Question | Why it matters | How to answer |
|---|---|---|---|
| A1 | Is the device fully normal after `dump-held` (LEDs, knobs, LCD, enumeration)? The tool printed "release ok" but the buddy did not say what the device did afterwards. | Stage 4 depends on the same hold and release. | Device: ask. Add a `kore2_info` run after `dump-held`. |
| A2 | Does a `0xA0` **write** to RAM work (stage 3) and does loading v10 (stage 4) re-enumerate as `bcdDevice 0x000A` and revert on replug? | The only safe way to run test firmware. | Device: new `kore2_a0` stages, buddy agreed to stage 4. Not built. |
| A3 | Why did plain `0xA0` reads return unstable bus data while the 8051 ran, yet CPUCS read fine? Who answers `0xA0` in v8: firmware or the USB core? | Tells us whether a custom firmware must implement `0xA0` itself. | Offline: look for `0xA0` handling in the v8 EP0 code (`0x330` table, stall path `0x58e`, vendor-request branch). |
| A4 | Why did CPUCS read back `0x00` right after writing `01`? | Is the readback reliable for confirming a hold? | Offline: FX2 TRM; Device: re-read after hold. |
| A5 | Do other units also report `bcdDevice 0x0008` (and the same serial format)? | If a unit shows `0x000A`, RAM loading does not work without the EEPROM. | Device: `kore2_probe` on a second unit. |
| A6 | EEPROM U101: I2C address (expected `0x50..0x57`), contents, what JP2 does, write-protect pin. | Needed for any permanent firmware and for a recovery path. | Device + bench. **Deferred by decision ("we won't dump yet").** Cmd `0x00` in v8 can read it (no address filter) once approved. |
| A7 | Is there a boot-mode recovery if a bad image is written to U101 (e.g. strap, JP2)? | Safety prerequisite for goal 2. | Bench. |
| A8 | Full v8 vs v10 diff: what changed besides `fw_version`, MaxPower (400 vs 210 mA), descriptor offset, and the serial? | Know which behaviours differ between what we can read and what NI loads. | Offline: v8 dump vs `kore2_4712.bin`. |
| A9 | The interface protocol byte (v8 reads `00`); what does the v10 image say? | Tiny, but a descriptor difference could matter to a driver matching on it. | Offline. |

## B. PSoC protocol (the blocker for goal 2, helpful for goal 1)

| # | Question | How to answer |
|---|---|---|
| B1 | What lies beyond the 16 / 7 / 9 bytes the firmware reads from `0x23` / `0x24` / `0x27`? Do registers wrap, repeat, or carry a version/ID? | Device: longer `kore2_i2c` reads (up to 32). Read-only. |
| B2 | Which physical PSoC (U203–U206, U400) answers at which address? | Bench continuity or logic-analyzer capture of SV1 SDA/SCL. |
| B3 | Write-side register map: the `0x10` register byte, the 10-byte touch/config block to `0x24`, the 4-byte block to `0x27`, the LED chips' `0x20` register byte. What does each byte do? | Offline for the data flow (done); Device for effects, but writes change live chips: do after a plan. |
| B4 | What do `0x25` / `0x26` return on a read, and are reads of the LED chips harmless? | Device: `kore2_i2c read 0x25 17`. Read-only. |
| B5 | Do bare reads have any side effect on the PSoCs (clearing an interrupt flag, advancing a pointer)? | Device: compare repeated reads; check that `02` reports still arrive. |
| B6 | Can the PSoC firmware be read via ISSP (code protection)? | Bench; not now. |

## C. Input behaviour (host driver, goal 1)

| # | Question | How to answer |
|---|---|---|
| C1 | **Knob decode on real data.** Are `H = 268`, `L = -7`, the band `110..150`, and the filter thresholds right? Real bytes saturate at 0 and 255, so `H` and `L` lie outside the raw range. Does one detent or one turn give 400 steps, and what is the sign? | Device: record raw `02` payloads while turning one knob slowly through a full turn, then compare with `knob_model.py` / `libkore2` (`kore2ctl record`, see `libkore2/README.md`; decode offline with `kore2ctl replay`). |
| C2 | Idle jitter: how large is it across all eight knobs (earlier seen at 1 to 2 counts)? Does the threshold of 9 suit it? | Device: the same recording at rest for a minute. |
| C3 | Button map: do IO bits 0..15 (names in `FIRMWARE_NOTES.md` 4.3) and softkeys 16..23 match what is pressed? Is bit 7 really a spacer? | Device: press each control, log the IO block. |
| C4 | Knob touch: which bit of IO byte 3 belongs to which knob? (the debounce table order `1,3,5,7,0,2,4,6` suggests it is not 0..7). Delay and release timing. | Device: touch each knob in turn. |
| C5 | Scrollwheel: byte 4 as an absolute counter, direction sign (`255 - buf[4]` in Linux vs `-d` in NI's service), counts per detent. | Device: turn it. |
| C6 | Analog: 3 items in device info, 4 in NI's service. Which jack is which (two footswitch ports, two pedals?), raw range (12-bit?), polarity, reading with nothing plugged in (all zero now). | Device: plug in pedals / footswitches. |
| C7 | Report rate and triggers: are `02`/`03`/`04` sent only on change (INT lines) or continuously? How fast? What is the per-flag meaning of AUTO_MSG (`io`, `analog`, `erp`) in v8 (we only saw `00 00 00` silence everything)? | Device: log timestamps; try each flag alone. |
| C8 | The `01 01 02` / stale-tail behaviour is understood for reports, but do multi-report bursts ever lose data? | Device: stress run, compare against polled reads. |
| C9 | The knob flag at `+0x2c` and the analog flag `+7`: what sets them in NI's service? | Offline: more disassembly of `NIHardwareService.exe`. |

## D. Outputs

| # | Question | How to answer |
|---|---|---|
| D1 | LED map: does each of the 32 indices light what the tables say (ring, softkey, button, 25 = wheel ring, 30 = backlight)? Is 25 the wheel ring? | Device: `kore2ctl led <i> <v>` one at a time. Writes the same packet NI sends. |
| D2 | Brightness: linear 0..63 or curved (NI has seven curves at `0x4adc70`)? Does value 63 clip? | Device + offline (decode the curves). |
| D3 | Startup animation: does it run with v8 as with v10, and does a host LED write stop it? | Device: watch at plug-in. |
| D4 | LCD: does NI's init (`E2 A1 C8 A2 2C …`) work on v8? Column offset 4 vs OpenKoreBridge's 0. Contrast range. Controller part number. Pacing (12 ms assumed, NI's not measured). | Device: `libkore2` LCD test pattern (no CLI command yet), plus a photo of the module. |
| D5 | Touch sensitivity: effect of the config block, sensible range (default `0x6e`), and what `buf[8] = 2`, `buf[9]`, `buf[10]` do. | Device: send `0f` with varied values and read IO byte 3. Changes PSoC config in RAM only? Unknown; decide before running. |
| D6 | MIDI: commands `06` / `07`, one port, 31250 baud, running status. Never exercised. | Device: loop MIDI out to MIDI in with a cable. |
| D7 | Commands v8 or v10 handle that NI's service also sends (`05` WRITE_IO acknowledge only, `0e`, `13`, `14`)? | Offline for v8 dispatch table (`0x7fd`: entries 0xa, 0xd, 0xe go to the default). |

## E. Environment and process

- E1: After the tools run with `--detach`, does `snd-usb-caiaq` re-attach cleanly? Not reported.
- E2: Only the buddy's machine and unit have been used. Anything user-visible (permissions, udev, libusb versions) is tested only there.
- E3: The device-side tools (`kore2_info`, `kore2_a0`, `kore2_i2c`) were compiled but never run by me; all results came from the buddy's runs.
- E4: The owner has no device of their own for now (the unit is the buddy's), so every test above goes through the buddy.
