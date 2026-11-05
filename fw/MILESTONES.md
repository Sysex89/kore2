# fw-A milestones

Plan: a clean-room, stock-compatible firmware for the KORE 2's FX2LP, loaded into **RAM only**, so `libkore2` and `kore2view` can test every step. Confidence labels follow [`docs/FIRMWARE_NOTES.md`](../docs/FIRMWARE_NOTES.md): **[measured]** on the tester's unit, **[read]** from a disassembly, **[inferred]**, **[open]**. Section numbers refer to that file.

## Rules for every milestone

- **RAM only.** No write to U101 (EEPROM) and no PSoC write before M4. A replug restores the stock firmware. The EEPROM stays untouched until a verified backup exists (A6, A7).
- **Each milestone ends with** a tarball from `tools/package.sh`, exact steps for the tester, and the results written into `docs/OPEN_QUESTIONS.md` / `docs/FIRMWARE_NOTES.md`. The owner has no unit of their own (E4), so one device run is one round trip. Keep steps small and ordered, each stopping at the first failure.
- **Oracle.** Where possible a milestone is judged by comparing the clone against stock v8 with the same tool and the same inputs, not by eye.
- **Reload without replug** should work once M1 exists, because the FX2 core answers `0xA0` itself (10.7). Confirm it in M1; it makes later iterations cheaper.
- **Image budget.** Code and data share the 16 KB RAM. v10 is 4,840 bytes, so there is room. Stock's data lives around XDATA `0x3600`; keep ours at fixed, documented addresses so `kore2_load peek` can inspect them.
- **Toolchain:** SDCC, small model, `--code-loc 0x0000`, built by `make -C fw`.

## M0: loader and a program that only counts (passed on the device 2026-11-01; replug confirmed 2026-11-02)

- `tools/kore2_load` (hold, clear, write, read back, release) and `m0/m0.c`. The same steps and checks run from `kore2view`'s firmware column (both use `libkore2/src/kore2_fx2.c`).
- **Done when** the tester's run (`tools/README.txt` item 6) shows: `ramtest` OK and restored, `load` verified, `peek 0x3e00 16` shows `K2M0`, boots 1, counter above 0, a second `peek` shows boots 2 and a larger counter, and a replug restores `bcdDevice 0x0008`.
- **Answers:** A2 (does a RAM write and load work on v8). Everything below depends on it.
- **If it fails:** stop and look at where. A refused write points at the `0xA0` path, a hang at the hold or release. Do not start M1.
- **Result [measured, notes 10.8]:** every check passed from `kore2view` (counter about 93,800/s, which puts the core at 24 MHz, inherited from v8). A rerun on 2026-11-02 (log `kore2view-log-20261102-213942.txt`) passed every check again, replug included: after the replug the device reported input, which only stock can do (M0 has no USB code).

## M1: USB enumeration (passed on the device 2026-11-02 except the replug, not yet logged)

- **Scope.** RENUM with a DISCON pulse. EP0 setup handling for GET_DESCRIPTOR (types 1, 2, 3, 6, 7), SET/GET_CONFIGURATION, SET/GET_INTERFACE, GET_STATUS, CLEAR/SET_FEATURE (endpoint halt). Stall everything else: vendor and class requests, SET_DESCRIPTOR, SYNCH_FRAME, remote wakeup and test mode. No interrupts: the main loop polls SUDAV and bus reset, and reads the speed from `USBCS.HSM` when a descriptor is asked for. No EP1 service yet.
- **Descriptors** [read, 4.1; v8 measured]: `17cc:4712`, class `ff/ff/ff`, EP0 64, one configuration, interface 0 with alt 0 and alt 1 (bulk `0x01` OUT / `0x81` IN, 512 in HS), strings `Native Instruments`, `Kore controller 2`, `Highspeed`, `Fullspeed`, serial. v8's copy is at `0x166` of `work/fw/kore2_v8_ram.bin`.
- **Decisions (taken 2026-11-01 when M1 was built; each is one line to change):**
  - `bcdDevice` **`0xA001`** ("fw-A, milestone 1"; `FWA_BCD` in `common/desc.h`), distinct from stock's `0x0008`/`0x000A`.
  - Serial: placeholder **`SN-FWA00000`** plus 5 spaces, the same 16-character shape as stock's. The bench already reads stock's descriptors before a load, so it could later patch the unit's own serial into the image in memory, keeping the real serial out of git.
  - MaxPower: v8's (400 mA high speed, 476 mA full speed).
  - Full-speed config: bulk wMaxPacketSize **64**, as v10 has it; v8's 512 is not allowed at full speed (10.7, corrected). At high speed this difference shows only in the other-speed descriptor. The type byte is set per request (2 for the active config, 7 for other-speed), so the v8 quirk of storing `07` does not carry over.
  - Clock: M1 writes `CPUCS = 0x0A` (24 MHz, CLKOUT on, as stock; 10.8) instead of inheriting it.
  - Suspend is not handled (stock idles the core). A suspended bus-powered device should draw under 2.5 mA; this only matters if the host suspends it.
- **Code.** `common/` holds what later milestones reuse: `fx2regs.h` (registers; a host build maps them onto an array), `usb.c` (renumeration and EP0), `desc.c` (descriptors), `delay.c` (Timer 0 milliseconds). `m1/m1.c` is the image: clock, debug block, renumerate, poll. RAM map: code below `0x3000`, variables `0x3000..0x3DFF`, debug block at `0x3E00`. M1's debug block holds `K2M1`, boots, flags (speed, configured), config, alt, SETUP and stall counts, and the last 16 SETUP packets (layout in `m1/m1.c`).
- **Offline tests [done].** `make -C fw test`: `usb.c` and `desc.c` under gcc against a mock register file, 316 checks (every descriptor against v8's bytes, also checked against the local dump if present; truncation to wLength; other-speed with type 7; the state requests; every stall). `make -C fw sim`: the real `build/m1.ihx` in SDCC's 8051 simulator (ucsim) with 16 requests and the debug block, which checks SDCC's code, not just the C. kore2view's M1 checks were run against a fake libusb whose clone answers through the same `usb.c`, and all ten passed. None of these has the FX2's USB core, so RENUM, DISCON, HSNAK, SUDAV timing and real speed negotiation are untested until the device runs it.
- **Done when** after `load` the device re-enumerates; `lsusb -v` and `kore2_probe` differ from stock only in `bcdDevice` and the serial (and the other-speed packet size above); `0xA0` still answers so the image can be reloaded without a replug; a replug returns `0x0008`. kore2view's M1 checks cover all of this except `lsusb`: stock's descriptors read before the load, comparison after, a peek while M1 runs, the replug.
- **Risk.** A bad descriptor leaves a device the host cannot talk to except through `0xA0`; recovery is a replug.
- **Result [measured, notes 10.9]:** every check passed from `kore2view`. The clone was back as `0xA001` after 2.9 s, at high speed, with descriptors equal to stock except the agreed bytes, configured with alt 1, 0 stalls in 23 SETUPs. The peek's hold and release worked while M1 ran, so reload without a replug should work (not tried). The log was saved before the replug, so that last criterion is still open; M0 showed a replug restores stock (10.8). Seen on the way: `snd-usb-caiaq` most likely binds to the clone and gives up after 1 s without an EP1 `01` reply, which M2 provides.

## M2: EP1 core (passed on the device 2026-11-03)

- **Scope.** Poll EP1, dispatch on byte 0, echo the command into EP1 IN byte 0, zero the IN buffer before every command [read, 4.2]. Commands `01` (device info, 15 bytes), `05` and `0b` (1-byte acknowledgement; `0b` stores the three AUTO_MSG flags), `09` (no reply), anything else no reply.
- **v8's dispatcher, read in full for this** [read, notes 10.10]: it does nothing while EP1 IN is busy or EP1 OUT is empty; the reply length starts at 0 and only `01` (15), `05`, `0b`, `0f` (1), the I2C commands and LED/LCD writes set one; a non-zero length is written to `EP1INBC`; `EP1OUTBC` is always written (re-armed). `09`, `0a`, `0d`, `0e` and everything from `0x10` change nothing and send nothing.
- **Decisions (taken 2026-11-02 when M2 was built):**
  - `fw_version` in the `01` reply stays **8**, so the reply is byte-identical to the tester's unit; `bcdDevice` (`0xA002`) is what tells the clone apart. A unit running stock v10 would answer `0a` there and the bench's comparison would flag it.
  - Commands that need a peripheral (`00`, `02`..`04`, `06`..`08`, `0c`, `0f`) get **no reply** until their milestone, rather than a fake acknowledgement. No host waits for those replies (libkore2 and `snd-usb-caiaq` only wait for `01`), so nothing hangs.
  - EP1 OUT is armed after the renumeration, as stock does, and again whenever the host changes the configuration or alternate setting (one register write; it cannot leave OUT unarmed after a reset).
  - Each milestone reports its own `bcdDevice`, `0xA000` + milestone (`-DFWA_BCD` in the Makefile), so M1's image did not change.
- **Code.** `common/ep1.c` (the dispatcher) and `common/debug.c` (the debug block from M2 on: M1's layout for bytes `0x00..0x91`, then EP1 counters, the AUTO_MSG flags and the last 8 commands; `common/debug.h`). `m2/m2.c` is M1's main loop plus `ep1_poll()`. 2,727 bytes.
- **Offline tests [done].** `make -C fw test` adds `tests/test_ep1.c`: 139 checks of the dispatcher under gcc (the busy rules, zeroing, every command's reply or silence, stale bytes on a short `0b`, a zero-length packet). `make -C fw sim` adds `tests/sim_m2.py`: the real image in ucsim, configured over EP0, then 10 EP1 steps including a command that must wait for IN, and 13 debug-block checks. kore2view's M2 checks were run against a fake libusb that plays stock v8 and then runs `fw/common` as the clone: all ten passed, and a fake stock answering `fw_version 10` failed the comparison at step `01` as it should.
- **Conformance [in the bench, not a separate tool].** The planned conformance script is kore2view's M2 check: the same EP1 script (AUTO_MSG off, `01`, `05`, `09`, `0a`, `0d`, `0e`, `10`, `ff`, then `01` and `05` queued back to back) is played at stock before the load and at the clone after it, and every reply is compared byte for byte; then 20 `01`s back to back. Every command in it is a no-op on stock v8 (10.10).
- **Done when** on the unit: the clone's replies equal stock's for the whole script, the 20 back-to-back `01`s all come back, and the debug block counts the commands. Also expected, not checked by the bench: `snd-usb-caiaq` now binds to the clone (it gets its `01` reply), and kore2ctl / kore2_info work against it apart from input, which is M3.
- **Not tested until the device runs it:** the real EP1 buffer handshake (BUSY bits, re-arming, data toggles after `SET_INTERFACE`), and whether a host that sends LED or LCD commands copes with silence.
- **First run (2026-11-03, notes 10.11):** stock's half of the comparison ran and matched the reading of v8; M2 loaded and came back as `0xA002` in 2.1 s; then kore2view exited on an X11 error when the bench detached `snd-usb-caiaq` from the clone (which suggests caiaq had bound to it). Fixed in kore2view; to be run again.
- **Result [measured, notes 10.12]:** the rerun passed every check, replug included. The clone was back as `0xA002` after 1.9 s; all 10 script steps were byte-identical to stock; 20 of 20 back-to-back `01`s in 10 ms; the debug block counted 36 commands. The 4 commands beyond the bench's 32 are `snd-usb-caiaq` probing the clone twice and finishing its setup (`01`, then AUTO_MSG `01 0a 05`), so caiaq accepts the clone. kore2ctl and kore2_info against the clone were not tried.

## M3: inputs (I2C reads only; passed on the device 2026-11-03)

- **Scope.** v8's input path, read in full for this (`docs/FIRMWARE_NOTES.md` 10.13). INT1 (PA1) flags the encoders, and INT0 (PA0) flags the IO block when PC3 is high, the analog block when it is low. The main loop reads the block over the FX2's I2C controller and sends one report per pass while EP1 IN is free: `04` (`0x24`, 7 bytes, 9 sent), then `02` (`0x23`, 16 bytes, 33 sent), then `03` (`0x27`, 9 bytes, 33 sent). Only kinds enabled by AUTO_MSG go out, and the report buffer is not cleared, as stock does. Commands `02`, `03`, `04` read the same blocks into a zeroed reply. PE7 is high from the IO interrupt until the IO block has been read. PE0 follows the pass counter. Port directions are stock's.
- **No touch debounce.** The plan had one, from v10's code (4.3), but **v8 has none** (10.7), and the tester's unit runs v8. The clone passes the touch bits through as v8 does.
- **Decisions (taken 2026-11-03 when M3 was built):**
  - **Copied as stock does it, faults included:** each flag cleared after its read (an edge during the read is lost), reports sent even when the read failed, I2CTL left alone. The one change is stock's dummy read, which writes into its own startup code at `0x0FB7`; fw-A uses a variable.
  - **A clone addition: pins held low count as pending.** After a RAM load, a PSoC may have pulled its line low before the clone started and still be waiting to be read. An edge-triggered pin would never report that, so `inputs_init` checks PA0/PA1 after its boot read. The debug block keeps the pins it found.
  - **The input code is behind `FWA_INPUTS`** (in `common/ep1.c` and `common/debug.c`), so M2's image is unchanged (`fad44b3a…`, checked). The debug block grows to `0xD8` bytes, layout version 3: report and interrupt counters, I2C errors, pins, I2CTL, IOE, the IO block at boot (`common/debug.h`).
  - **Command `00` (raw I2C) stays silent** until M4, because stock also lets it write.
- **Code.** `common/i2c.c` (v8's read sequence), `common/inputs.c` (ISRs, reports, port setup, PE0), `m3/m3.c`. 3,785 bytes.
- **Offline tests [done].** `make -C fw test` adds `tests/test_inputs.c`, 153 checks under gcc. The I2C controller is a model that checks the sequence: exactly the requested bytes clocked in, NACK on the last one only, STOP before the last read, interrupts off around it, the wait for STOP. Seven deliberate bugs in `i2c.c` were each caught. It also checks the ISRs and PE7, report order and stale tails, a report going before a waiting command, a disabled kind kept pending, the commands' zeroed replies, a NACKed read still reported, the pins-low rule and PE0's pattern. `make -C fw sim` adds `tests/sim_m3.py`: the real image in ucsim with the interrupts raised through TCON and `i2c_read` stubbed at its entry. It checks the vectors, the ISRs entered by the core, the reports and their order, the commands and 11 debug-block fields. kore2view's M3 checks ran against a fake libusb whose device runs `fw/common`'s input code with a timed panel: all twelve passed. A stock with a different heartbeat failed "Reports at rest", a replug before the controls failed "Controls on the clone", and a clone that sees no interrupts failed the reports and the peek.
- **Bench checks (kore2view, `m3.ihx`).** The bench reads stock's descriptors, its EP1 replies (M2's script) and its three block reads, then listens 5 s with AUTO_MSG `01 0a 05`. After the load and the clone's return it does the same at the clone. `04` must equal stock's (the panel is untouched). `03` and `02` must have stock's shape, since the encoder bytes drift. The `04` and `03` counts at rest must be within a quarter of stock's. The peek must show interrupts and no I2C errors. Then the person presses a button, touches and turns a knob and turns the wheel on the clone, and finally replugs. The replug check now requires stock's `bcdDevice`, since the clone reports input too.
- **Result on the unit (2026-11-03, `docs/FIRMWARE_NOTES.md` 10.14): all twelve bench checks passed, replug included.** The clone's `04` and `03` equalled stock's, its `02` differed by one count of idle jitter, its reports at rest matched stock's heartbeats (it has no timer, so they come from the PSoCs), INT0 split 8 IO / 7 analog by PC3, 0 I2C errors, I2CTL `00` (100 kHz). The live view decoded a button, a touch, a knob and the wheel from the clone, and each lit its own widget (the tester, 2026-11-04).
- **Done when** on the unit all twelve bench checks pass (done), and the live view lights the same widgets under the clone as under stock (done). Still open after that: `kore2ctl record` from the clone compared with the stock captures (rates while a knob turns, C7), and the touch timing (C4).
- **No PSoC config here.** The PSoCs keep the configuration v8 gave them at power-up, since a RAM load does not power-cycle them. Sending config is M4. A clone flashed to U101 would have to send it, so this is a gap to close before goal 3 persistence.
- **Open:** what PE0 and PE7 are wired to; whether the PSoCs pulse their lines or hold them until read (the pins were high at boot and at the peek, which does not settle it). I2CTL is answered: `00`. C1, C5 and C6 stay host-side questions; the clone just forwards bytes.

## M4: outputs (first PSoC writes; passed on the device 2026-11-05)

- **Scope.** v8's output path, read in full for this (`docs/FIRMWARE_NOTES.md` 10.15): `0c` DIMM_LEDS (`20` + LED 0..15 to `0x25`, `20` + LED 16..31 to `0x26`), `0f` config (`10 buf[0..8]` to `0x24`, `10 buf[8..10]` to `0x27`), the power-up touch config to `0x24`, and the startup LED animation. Its arithmetic, open in 4.3, is now read: a triangle `0 → 64 → 0` per step, 137 passes. The LCD is M5.
- **Decisions (taken 2026-11-04 when M4 was built):**
  - **Copied as stock does it:** the writers' register-byte overwrite (LED 15's byte, `buf[7]`), the write statuses ignored, STOP and its wait after a failed write, the animation's `0x40` peak, and a host `0c` during the animation being overwritten on the next pass.
  - **One change: the power-up config.** Stock sends `10`, seven `6e` and two bytes of memory nothing initialised (`8e de` in the dump), so knob 8's sensitivity and `buf[8]` are whatever was in RAM. fw-A sends `10 6e 6e 6e 6e 6e 6e 6e 6e 02`, which is what NI's host sends to `0x24` in its `0f` with the default sensitivity (5.2). Like stock, nothing goes to `0x27` at power-up.
  - **Command `00` (raw I2C) stays silent.** On stock it reads or writes any address on the bus, U101 included. If it is ever added, it will come with an address filter.
  - **The output code is behind `FWA_OUTPUTS`** (in `common/i2c.c`, `ep1.c`, `inputs.c` and `debug.c`), so M3's image is unchanged (`8249c27c…`, checked; M0..M2 too). The debug block grows to `0x114` bytes, layout version 4 (`common/debug.h`). It holds the animation's passes, phase, step and end flag, the power-up write's status, the write and error counts, the address of the last failed write, and the counts and bytes of the last `0c` and `0f`.
- **The bytes the clone writes to the PSoCs, for the owner's review before the run.** Addresses are 8-bit (7-bit `0x24` = `0x48`, `0x25` = `0x4A`, `0x26` = `0x4C`, `0x27` = `0x4E`); all are constants in `common/outputs.c`. Nothing is ever sent to any other address.
  1. **At each clone start** (after the load, and again after the bench's peek restarts it): `0x24` ← `10 6e 6e 6e 6e 6e 6e 6e 6e 02`. Then the animation, 137 passes of `0x25` ← `20` + LED 0..15 and `0x26` ← `20` + LED 16..31, values `00`..`40`, the same frames stock sends at every power-up, ending with every LED at `00`.
  2. **The bench, to stock first and then to the clone, the same two commands:** `0c` with every LED `00` (`0x25` ← `20` + 16 × `00`, `0x26` ← `20` + 16 × `00`), then NI's default `0f` (`0x24` ← `10 6e 6e 6e 6e 6e 6e 6e 6e 02`, `0x27` ← `10 02 03 03`). NI's service sends both on every connect.
  3. **The LED walk, to the clone only:** 32 `0c` frames each with one LED at `3f` (63) and the rest `00`, index 0..31, 600 ms each, then all 32 at `3f` for 2 s, then all `00`.
  Whether the PSoCs keep any of this past a power cycle (B3, D5) is unknown. The RAM-loaded test does not depend on it, and every value above is one NI's own host or stock's power-up also sends.
- **Code.** `common/outputs.c` (writers, power-up config, animation, commands), `i2c_write` in `common/i2c.c`, `m4/m4.c`. 4,793 bytes.
- **Offline tests [done].**
  - **`make -C fw test`** adds `tests/test_outputs.c` (457 checks under gcc), against a model of the I2C controller that records each transfer. It checks:
    - the write sequence: STOP and its wait, also after an address NACK, a data NACK or a bus error;
    - the power-up write, and that it goes before the boot read;
    - every frame of the animation at both speeds, compared with a second model written byte for byte from the disassembly (the shifts, the 16-bit subtraction, the sign-flip comparisons), and the 137 and 273 pass counts;
    - `0c` and `0f` on the wire, NI's own `0f`, a `0c` with `0x25` absent, and `00` staying silent.
  - **Mutation testing.** Twelve deliberate bugs were planted. The test caught ten; the other two change nothing (at t = 64, `128 - t` is also 64; and swapping two LEDs within the same step).
  - **`make -C fw sim`** adds `tests/sim_m4.py`: the real image in ucsim, with `i2c_read` and `i2c_write` stubbed at their entries. It checks the power-up write, the first frames, the animation run to its end (with `i2c_write` patched to return at once), `0c`, `0f`, a NACKed `0c`, `00`, and 12 debug-block fields.
  - **kore2view against a fake device.** Its M4 checks ran against a fake libusb whose device runs `fw/common`'s code, with a scripted person. All fourteen passed, and the walk lit LEDs 0..31 in order. Pressing STOP failed the LED check, and the controls still ran. A replug before any answer failed it and skipped the controls. M2 and M3 still pass through the same fake.
- **Bench checks (kore2view, `m4.ihx`).**
  - **As M3**, plus `0c` all off and NI's default `0f`, sent to stock and to the clone: both must echo one byte, as stock does.
  - **The peek** must show the animation ended, the power-up write's status `0`, no failed writes, no I2C read errors, and the clone's copy of the last `0c` and `0f` equal to what the bench sent.
  - **The LED walk.** Then the person answers on the KORE 2 itself: **PLAY** if every LED lit as the screen showed, **STOP** if not. The screen marks the control each LED belongs to, from libkore2's tables.
  - **Then the controls and the replug**, as in M3.
- **Result on the unit (2026-11-05, `docs/FIRMWARE_NOTES.md` 10.16): all fourteen bench checks passed, replug included.** Stock and the clone each echoed `0c` and `0f`. The clone made 279 I2C writes with 0 failures (power-up config, 137 animation passes, the bench's `0c` and `0f`), and its copies of the last `0c` and `0f` equalled what the bench sent. The animation ended after 137 passes, as read. In the walk the person pressed PLAY: every one of the 32 LEDs lit the control the screen marked (D1). The clone came back about 235 ms later than M3 did, most likely because the animation's writes slow the polled EP0 during enumeration [inferred].
- **Done when** all fourteen bench checks pass on the unit (done). That also answers D1 (the LED map) for all 32 indices, through the walk (done).
- **Not covered by M4 (questions about the PSoCs, not about the clone, which forwards the bytes unchanged):**
  - D2: brightness curve, and what `0x40` does;
  - D5: what other touch sensitivities do;
  - B3/D5: whether config survives a power cycle.

## M5: LCD

- **Scope.** Port D data, PC0 A0/RS, PC1 WR strobe (clear, write, set), PC2 likely CS, PC4 RESET with the reset pulse [read, 4.3; pin roles inferred]. EP1 cmd `08` type 0 command / type 1 data, up to 32 bytes. The host does the init sequence.
- **Done when** the `libkore2` LCD pattern renders correctly; D4 is answered (column offset 4 vs 0, contrast range, controller part from a photo of the module); no write pacing is needed beyond the host's.

## M6: MIDI

- **Scope.** UART0 mode 1 at 31,250 baud, Timer 2 as baud source, 200-byte RX ring, high-priority serial ISR. `06` MIDI_READ as the highest-priority unsolicited report, `07` MIDI_WRITE on port 0. No MIDI parsing on the device [read, 4.3].
- **Clock [measured, 10.8].** v8 runs at 24 MHz like v10 (its `hw_init` writes `0x0A` into CPUCS; the stage 1 read of `0x00` was the readback, not the register). The 24 MHz baud constants apply. The clone should still set CPUCS itself in M1 rather than inherit it.
- **Done when** a MIDI cable from OUT to IN returns the bytes sent (D6).

## Parity gate

After M6 the clone should replace stock for every feature `libkore2` uses. Record the result as a table of conformance diffs, then decide goal 3.

## After parity (sketch, not scheduled)

- Class-compliant USB-MIDI firmware: new descriptors, knob decode on the 8051 (fixed-point port of `libkore2`'s decode), LED and LCD control over MIDI/SysEx.
- Persistence in U101 only after A6 (read and back up the EEPROM, with owner approval) and A7 (a recovery path if a bad image is written, e.g. JP2 or an FX2 boot-mode strap, unverified).

## kore2view as the bench (proposed)

| With | kore2view gains |
|---|---|
| M1/M2 | Header shows `bcdDevice` and `fw_version` from cmd `01`, so each run states which image it is looking at |
| M3 | An "expect" replay mode: run a recorded stock capture against the live clone and flag the first divergence |
| M4 | An output panel: click a widget to light its LED, a slider for brightness (writes to the device; opt-in flag) |
| M5 | A button that sends the LCD test pattern |
