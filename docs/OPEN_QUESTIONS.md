# KORE 2: open questions from the probe work

State as of tools 0.5.0 / libkore2 0.1.0. Everything measured so far came from **one unit** (the tester's, stock firmware v8). "Offline" means it can be answered from the files we already have (`work/fw/kore2_v8_ram.bin`, the v10 image, the NI binaries); "Device" means it needs the hardware and the tester. Facts and evidence live in `FIRMWARE_NOTES.md`; this file only lists what is still unknown and how to find out.

## A. Firmware loading and recovery (goal 2)

| # | Question | Why it matters | How to answer |
|---|---|---|---|
| A1 | **Partly answered (notes 10.5):** after `dump-held` the unit enumerates and answers EP1 `01` correctly (fw 8). Still unreported: what LEDs, LCD and knobs did right after the release, and whether the kernel driver re-attached. | Stage 4 depends on the same hold and release. | Device: ask the tester. |
| A2 | **Mostly answered (notes 10.8):** `0xA0` RAM writes work on v8, M0 loads, verifies and runs, and peeks work while it runs. The replug restores stock (M0 rerun 2026-11-02, notes 10.8). **Open:** loading v10 (stage 4) and whether it re-enumerates as `0x000A` is still untested. | The only safe way to run test firmware. | Device: stage 4 via `kore2_load load` with the v10 image (the tester agreed to it). |
| A3 | **Answered offline (notes 10.7):** v8's code stalls every request `>= 0x0C`, yet `0xA0` worked, so the FX2 core answers `0xA0` in hardware; a custom firmware need not implement it. | Closed. |
| A4 | **Answered (notes 10.8, 10.9):** an `0xA0` read of CPUCS does not return the register: `0x00` under v8 and M0 (v8 sets `0x0A`, the M0 count rate shows 24 MHz), `0x22` under M1 and `0x24` under M2, M3 and M4, each the bLength of the last string sent over EP0, so the read returns stale `EP0BUF[0]` (10.12). Not usable to confirm a hold or read the clock. | Closed. |
| A5 | Do other units also report `bcdDevice 0x0008` (and the same serial format)? Notes 10.7 argue a unit at `0x000A` should still take a RAM load (the core answers `0xA0`), untested. | Device: `kore2_probe` on a second unit; a v10 unit would test the claim. |
| A6 | EEPROM U101: I2C address (expected `0x50..0x57`), contents, what JP2 does, write-protect pin. | Needed for any permanent firmware and for a recovery path. | Device + bench. **Deferred by decision ("we won't dump yet").** Cmd `0x00` in v8 can read it (no address filter) once approved. |
| A7 | Is there a boot-mode recovery if a bad image is written to U101 (e.g. strap, JP2)? | Safety prerequisite for goal 2. | Bench. |
| A8 | **Answered offline (notes 10.7):** 94% of v8's code matches v10. v10 adds the touch debounce/tick block, a touch-bit table init, a copy loop and a small EP0 range check; descriptors differ in bcdDevice, MaxPower (HS 400 vs 210 mA, FS 476 vs 80 mA) and the FS descriptor type byte. | Closed. |
| A9 | **Answered offline (notes 10.7):** identical in v8 and v10 (`ff/ff/00` high speed, `ff/ff/ff` full speed). | Closed. |
| A10 | **Answered (notes 10.20):** SDCC's startup (10.19) was the cause. The fixed M5 (commit `8e67c31`) came back as `0xA005` and passed all sixteen bench checks on 2026-11-07; the kernel log shows every clone enumeration taking one address on its first try. The code bytes landed in a loop that never runs, so the likely culprit is PC5..PC7 driven high; what those pins connect to is open (hardware trace). | Closed. |

## B. PSoC protocol (the blocker for goal 2, helpful for goal 1)

| # | Question | How to answer |
|---|---|---|
| B1 | **Partly answered (notes 10.5):** `0x23` is a fixed 16-byte block, zeros after (no wrap or ID). `0x24` has eight u16 values at offsets 16..31 (guess: touch-sensor data). `0x27` has a lone `0xd0` at offset 15. **Next:** repeat `read 0x24 32` and `read 0x27 32` several times at rest, then with one knob top touched, to see which values move (also settles C4). Then reads past 32 need a tool change (0.6.0). | Device: `kore2_i2c` reads, read-only. |
| B2 | Which physical PSoC (U203–U206, U400) answers at which address? | Bench continuity or logic-analyzer capture of SV1 SDA/SCL. |
| B3 | Write-side register map (stock's power-up write to `0x24` is `10 6e×7` plus two uninitialised bytes, notes 10.15): the `0x10` register byte, the 10-byte touch/config block to `0x24`, the 4-byte block to `0x27`, the LED chips' `0x20` register byte. What does each byte do? All four addresses ACK writes (279 under M4, 0 failed, notes 10.16). | Offline for the data flow (done); Device for effects, but writes change live chips: do after a plan. |
| B4 | **Answered (notes 10.5):** 32-byte reads of `0x25` and `0x26` return status 0 and all zeros; reads are harmless and the LED chips look write-only. | Closed. |
| B5 | Do bare reads have any side effect on the PSoCs (clearing an interrupt flag, advancing a pointer)? | Device: compare repeated reads; check that `02` reports still arrive. |
| B6 | Can the PSoC firmware be read via ISSP (code protection)? | Bench; not now. |
| B7 | **Partly answered (notes 10.14):** PC3 sorts INT0's two sources as v8's code says (8 IO and 7 analog interrupts in the heartbeats' ratio). At the peek PC3 read low under M3 (last report `03`) and high under M4 (last report `04`, 10.16), so it seems to hold the level of the last source [inferred from two samples]. PA0/PA1 were high at the clone's boot and at the peek, so nothing was waiting, but that does not tell a pulse from a hold-until-read. **Open:** pulse or hold; what PE7 (high from the IO interrupt until the IO block is read; a handshake?) and PE0 (toggled by v8's main loop every 4096 passes) are wired to. | Device: a scope on PA0/PA1/PE7/PE0 settles it. Bench: trace PE0/PE7 on the board. |
| B8 | **Answered (notes 10.14):** I2CTL reads `00` under M3, so the bus runs at 100 kHz with no errors. Neither v8 nor fw-A writes it and a CPUCS reset leaves it alone, so U101's config byte does not ask for 400 kHz and stock runs at 100 kHz too [inferred]. | Closed. |

## C. Input behaviour (host driver, goal 1)

| # | Question | How to answer |
|---|---|---|
| C1 | **Mostly answered (notes 10.6).** Pair table confirmed for all 8 knobs; decode and filter work on real data; raw range is 0..254. **Sign settled:** clockwise = positive in libkore2. **Open:** steps per physical turn. The slow clockwise turn gave about 750 steps on six of eight knobs, so one turn may be about 2 decode units, not 1. | Device: ask whether the slow turn was exactly one full rotation; or record one clockwise rotation, counted by marking the knob, on one knob. |
| C2 | **Answered (notes 10.6):** jitter is 1, rarely 2 counts; threshold 9 gives zero events at rest. | Closed. |
| C3 | **Mostly answered (notes 10.6).** 21 bits fired; the tester's order (top, bottom, arrows, then stop/play/rec) confirms Stop/Play/Record = byte 1 bits 7/6/5 and fits the rest. Not seen: byte 1 bit 1 (Down) and byte 0 bits 1 and 7. Bit 1 ("lcd backlight") probably has no physical button; bit 7 is a placeholder. One press bounced (about 20 ms), so the host should debounce. | Device: ask the tester to press Down alone, and for the order of the six remaining buttons (Control, Sound, View, Menu, Enter, Esc). The device prints **F1/F2**, not View/Menu: the recorded order `2 6 4 0 3 5` fits Control, Sound, F1, F2, Enter, Esc only if F1 = bit 4 and F2 = bit 0 (inferred; `kore2view` shows which widget lights). **kore2view run on the device: the user reports the mapping checks out** (no per-bit record kept; Down, F1/F2 and the speaker button were not itemised). |
| C4 | **Answered (notes 10.6):** knob 1..8 are IO byte 3 bits 6, 4, 2, 0, 7, 5, 3, 1. Latency not measured. | Closed. libkore2 0.2.0 has the table (`k2_touch_bit`, `k2_touch_knob`). |
| C5 | **Mostly answered (notes 10.6):** one count per click; right (first direction) decrements the byte; value persists across sessions. **Open:** counts per report at speed, and 9/8 clicks seen vs 10/10 asked. | Device: record a fast spin and a counted run. |
| C6 | Analog: 3 items in device info, 4 in NI's service. Which jack is which (two footswitch ports, two pedals?), raw range (12-bit?), polarity, reading with nothing plugged in (all zero now). | Device: plug in pedals / footswitches. |
| C7 | **Partly answered (notes 10.6, 10.13, 10.14):** `04` about every 1.0 s and `03` about every 1.18 s as heartbeats plus on-change; `02` only on change. v8 has no timer, so the heartbeats come from the PSoCs. Read in v8: each AUTO_MSG flag only gates its own report kind, and a disabled kind stays pending. **Measured under M3 (10.14):** the clone has no timer either and gets the same heartbeats at rest (5 s: stock `04` ×5 `03` ×4, clone ×6 ×4), so they come from the PSoCs. Still open: each flag alone, and the rates while a knob turns under the clone. | Device: `kore2ctl record` on the clone; try each flag alone. |
| C8 | The `01 01 02` / stale-tail behaviour is understood for reports, but do multi-report bursts ever lose data? | Device: stress run, compare against polled reads. |
| C9 | The knob flag at `+0x2c` and the analog flag `+7`: what sets them in NI's service? | Offline: more disassembly of `NIHardwareService.exe`. |
| C10 | Does stock drop the first EP1 IN packet after a host's `SET_INTERFACE`? Its handler does not reset EP1's data toggles (notes 10.10), and on the bench stock usually drains nothing after the first `AUTO_MSG off`, where its echo is expected, while the clone (which resets them) always drains it (10.20). If so, a host driver must not rely on the first reply after claiming, and should send a throwaway command first, or `CLEAR_FEATURE(halt)` if v8 resets the toggle there. | Device: after a claim, send `01` twice and record both replies; repeat 20 times. Offline: read v8's `CLEAR_FEATURE` handler for a toggle reset. |

## D. Outputs

| # | Question | How to answer |
|---|---|---|
| D1 | **Answered (notes 10.16):** M4's LED walk lit each of the 32 indices alone at 63 with the expected control marked on screen, and the person pressed PLAY: every index lights what libkore2's tables say, 25 = the wheel ring, 30 = the LCD backlight. One unit, one person's judgement, no per-index record. | Closed. |
| D2 | Brightness: linear 0..63 or curved (NI has seven curves at `0x4adc70`)? Does value 63 clip? Value 63 lights every LED visibly (10.16). | Device + offline (decode the curves). |
| D3 | **Answered from the code (notes 10.15):** v8 has the animation too, and a host `0c` does not stop it. Every pass sends all 32 LEDs, so a host write during it is overwritten, and it ends by itself after 137 passes (about 0.5 s, inferred). Its arithmetic is read: a triangle `0 → 64 → 0` per step, peak `0x40`. **Measured under M4 (10.16):** it ran to its end on the unit in 137 passes (phase 274, step 2), every frame acknowledged. **Open:** its real length, whether it looks like stock's, and what the LED chips do with `0x40`. | Device: M4 plays it at each clone start; a phone video gives the length. |
| D4 | **Partly answered (notes 10.20):** NI's init (`E2 A1 C8 A2 2C …`) works through v8's `08` path as the clone copies it, and column offset 4 and the orientation are right: the splash showed, and libkore2's test picture matched the one drawn on screen (one person's judgement, no photo). **Open:** a missing or extra edge column (a photo settles it), the contrast range and NI's default (45 used, OpenKoreBridge's), the controller's part number, pacing (12 ms assumed, NI's not measured; v8 itself needs none, 10.17), and whether the display is readable with the backlight off. | Device: a photo of the display with the test picture; a photo of the module for the part; contrast sweep. |
| D5 | Touch sensitivity: effect of the config block, sensible range (default `0x6e`), and what `buf[8] = 2`, `buf[9]`, `buf[10]` do. | Device: send `0f` with varied values and read IO byte 3. Changes PSoC config in RAM only? Unknown; decide before running. |
| D6 | MIDI: commands `06` / `07`, one port, 31250 baud, running status. Never exercised. | Device: loop MIDI out to MIDI in with a cable. |
| D7 | Commands v8 or v10 handle that NI's service also sends (`05` WRITE_IO acknowledge only, `0e`, `13`, `14`)? | Offline for v8 dispatch table (`0x7fd`: entries 0xa, 0xd, 0xe go to the default). |

## E. Environment and process

- E1: After the tools run with `--detach`, does `snd-usb-caiaq` re-attach cleanly? Not reported.
- E2: Only the tester's machine and unit have been used. Anything user-visible (permissions, udev, libusb versions) is tested only there.
- E3: The device-side tools (`kore2_info`, `kore2_a0`, `kore2_i2c`) were compiled but never run by me; all results came from the tester's runs.
- E4: The owner has no device of their own for now (the unit is the tester's), so every test above goes through the tester.
- E5: **Answered (notes 10.12):** `snd-usb-caiaq` binds to the M2 clone. The clone's own trace shows caiaq's whole probe: alt 1, `01`, the two strings, then AUTO_MSG `01 0a 05`.
