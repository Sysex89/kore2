# fw-B: class-compliant USB-MIDI firmware (plan and milestones)

fw-B turns the KORE 2 into a USB-MIDI 1.0 class device, so macOS, Linux and Windows drive it with their own MIDI drivers and no NI software. It is goal 3's first step, started on 2026-11-07, after fw-A (`fw/`, the stock-compatible clone) passed M0..M6 on the tester's unit.

## Decisions (the owner, 2026-11-07)

- **USB ID: pid.codes.** During development the image uses pid.codes' test PID `1209:0001`. A PID of its own needs a public repository with an open licence: the repo is private and has no LICENSE file yet, so that is **open** and the owner's call. NI's `17cc:4712` is out: `snd-usb-caiaq` and NI's drivers would claim the device.
- **Knobs: relative CC.** Each turn sends a signed step as one CC, coded binary offset: 64 = no change, 65 = +1, 63 = −1 (Ableton "Relative (Binary Offset)", Bitwig "Relative 64"). The knob decode moves from the host to the 8051 (a fixed-point port of libkore2's `k2_knob_update`, which needs no floating point).
- **Feedback: the host, with local defaults.** The host sets LEDs with the same CCs the controls send, and writes the LCD with SysEx. Until the host does, the firmware lights pressed buttons and shows the last control moved.
- **Buttons send CCs, not notes (the owner, 2026-11-16).** A DAW that takes the Controls port as a keyboard would play a note on an armed track at every button press. The 22 buttons use MIDI's undefined controllers 102..119 and 85..88: 127 pressed, 0 released (the table in B2). This changed B2 before it reached the unit.
- **The 5-pin MIDI jacks are a second port**, "MIDI DIN": DIN IN to the host on cable 1, the host's cable 1 to DIN OUT. It reuses M6's UART code, which passed on the unit with a cable loop (notes 10.22).

## Why a separate tree

fw-A is finished as a clone of stock, and now serves as the parity baseline and as the known-good image when something goes wrong. fw-B shares none of its protocol: no caiaq EP1 commands, other descriptors, two interfaces, other endpoints. So `midi/` has its own Makefile, tests and milestones, and starts from one-time copies of the drivers fw-A proved on the unit. Each copy names its source commit at the top. From then on the copies are free to diverge, and nothing in `midi/` can change one of fw-A's tested images (fw/README.md, "Tested images").

Copied so far:
- B0, from `adf55b4`: `fx2regs.h` (extended with EP2 and EP6), `delay.c`, and `usb.c`'s EP0 core (adapted: two interfaces, EP2/EP6).
- B1, from `adf55b4`: `fw/common/midi.c`'s UART setup and the receive half of its ISR, in `common/din.c`.
- B2, from `19e6921`: `fw/common/i2c.c`'s read (`common/i2c.c`, with every wait bounded) and `fw/common/inputs.c`'s interrupt handlers, port setup and block reads (in `common/panel.c`). The knob decode (`common/knob.c`) is a fixed-point port of libkore2's `kore2_knob.c` at the same commit.
- B3, from `19e6921`: `fw/common/i2c.c`'s write (`i2c_write`, bounded the same way, behind `FWB_I2C_WRITE` so that B2 links no write) and `fw/common/outputs.c`'s LED writer, power-up touch config and startup animation (in `common/leds.c`).

- B4, from `b3ddb74`: `fw/common/lcd.c`'s reset and byte write (`common/lcd.c`), the 5x7 font and the bit-doubling table of `fw/common/gfx.c`, and the init bytes, waits and column offset of `fw/common/splash.c` (all in `common/screen.c`). The splash and the rest of the drawing kit are not copied.

## What stays as in fw-A

- **RAM only.** An image is loaded through stock's `0xA0` (`tools/kore2_load`), and a power cycle brings stock back. Nothing writes U101 (A6, A7). So "class compliant" means no driver is needed, but a loader still is, at every power-up. On Linux a udev rule can run `kore2_load` when stock appears; for macOS and Windows a small loader is a later milestone.
- **No initialised `__xdata`/`__pdata`** (FIRMWARE_NOTES 10.19); the Makefile rejects such a link.
- **A debug block at `0x3E00`** with a fixed layout (`common/debug.h`), read with `kore2_load peek 0x3e00 0x80` (0x60 bytes in layout 1, B0 as the tester ran it). libkore2's `k2_fx2_open` finds the device as `1209:0001` too, but only with fw-B's bcdDevice `0xB0nn`. The peek holds and releases the 8051, so the image restarts.

## USB design

- **Two interfaces:** 0 AudioControl (no endpoints; the class requires it) and 1 MIDIStreaming. The class-specific descriptors follow the MIDI 1.0 spec's Appendix B: each port has an embedded and an external IN and OUT jack. 133 bytes in all; `tests/test_usb.c` walks them the way a class driver does.
- **Ports and cables:** cable 0 = "Controls", cable 1 = "MIDI DIN" (the order of the jacks in each endpoint's list).
- **Endpoints: EP2 OUT and EP6 IN, not EP1.** EP1's buffers are 64 bytes, and a high-speed bulk endpoint must declare 512. Stock declares 512 on EP1 and gets away with it, because NI's host never sends more than 64. A class driver fills its packets up to the declared size; Linux does, and an LCD SysEx would overflow EP1. EP2 and EP6 have 512-byte buffers, double-buffered, moved by the 8051 (AUTOOUT/AUTOIN off).
- **Packets to the host are at most 64 bytes** (16 events) at either speed. Packets from the host are read event by event, and the buffer goes back only when its last event is taken, so a slow consumer makes the host wait instead of losing data.
- **Both speeds**, with the other-speed descriptor (512 at high speed, 64 at full). MaxPower 400 mA, as stock asks at high speed.
- **bcdDevice `0xB000` + the milestone.**

## Code budget

16 KB of RAM holds code, data and the debug block. M6 used 13.6 KB, of which the splash and its drawing kit were 7.7 KB. fw-B drops the caiaq code and most of fw-A's debug block, and adds the knob decode (with SDCC's 32-bit arithmetic), the DIN parser, the mapping and the SysEx LCD path, roughly 3 KB. **The five splash scenes may not fit**: that is decided at B4, from the measured size, with the owner.

| Image | Code | XDATA |
|---|---|---|
| B0, as tested (`0f7696f`) | 3,036 B | 0 (debug block only) |
| B0, rebuilt with B1's common code | 2,957 B | 0 |
| B1 | 4,413 B | 431 B (the DIN rings) |
| B2, as built 2026-11-11 (notes) | 9,724 B | 711 B |
| B2, buttons as CCs (2026-11-16) | 9,748 B | 711 B |
| B3 | 11,266 B (ends at `0x2C1C`) | 803 B |
| B4 | 14,836 B (ends at `0x3A0E` of `0x3B80`) | 501 B, and the DIN rings' 384 B at `0xE000` |

B2 is larger than the 3 KB guessed above: the panel code is 3.0 KB and the knob decode 1.8 KB, mostly SDCC's code for state kept in XDATA, plus its 32-bit multiply. The Makefile's split gives code 12 KB (`0x0000..0x2FFF`). B3 fitted without moving it and leaves 1,000 bytes.

**B4 has its own split** (`SDFLAGS_B4`): code to `0x3B80` (14,976 bytes), XDATA `0x3B80..0x3DFF`, the debug block from `0x3E00` as always. That alone was not enough (the first link was 540 bytes over at a 14 KB split), so **B4 puts the DIN rings (384 bytes) in the FX2LP's separate 512 bytes of data RAM at `0xE000..0xE1FF`** (`FWB_SCRATCH`, `common/din.c`), which is not part of the 16 KB [the FX2LP's memory map; no image used that RAM on the unit before B4, so B4's DIN loop on the bench is its first test]. **fw-A's splash is dropped** (the owner, 2026-11-16: "we can delete the fancy graphics if necessary"): with its drawing kit it was 7.7 KB, and B3 alone is 11.3 KB. B4 leaves 370 bytes of code.

## Milestones

### B0: enumerate as USB-MIDI and echo (passed on the unit 2026-11-07)

- **Scope.** The descriptors above, the EP0 requests for two interfaces, the EP2/EP6 stream (`common/umidi.c`), and a loopback: every event the host sends comes back on the same cable. Nothing on the panel is touched: no I2C, no PSoC, no LCD, no UART. So B0 writes nothing but USB registers.
- **Code.** `common/desc.c`, `usb.c`, `umidi.c`, `debug.c`, `b0/b0.c`.
- **Offline tests [done].**
  - `make -C midi test`: `tests/test_usb.c` (801 checks) covers both speeds' descriptors as a class driver reads them (lengths, the MS header's total, jack links and kinds, the cable order of both endpoints) and every standard request, including stalls for interface 2, alt 1, absent endpoints and class/vendor requests. It fails on a swapped cable order or a wrong MS length (tried). `tests/test_umidi.c` (175 checks) covers the stream against a model of the core's double buffers: order across cables, zero padding dropped, zero-length and short packets, two 512-byte packets echoed in order with one buffer return each, backpressure when the host stops reading (EP2 kept, nothing lost), the flush, an endpoint reset mid-stream, and the debug block.
  - `make -C midi sim`: `tests/sim_b0.py` runs the real image in ucsim with the script playing the USB core. A breakpoint after each `EP2BCL` and `EP6BCL` write lets the script load the next OUT packet or collect an IN packet at the moment the core would. It checks the endpoint setup (including REVCTL and the FIFO config set to 0 over junk a previous firmware might leave), the descriptors read from code space, configuration, the loopback of 3 events, padding, a 512-byte packet (8 IN packets over 4 passes), backpressure, and the debug block.
- **On the unit (the tester; README.md has the commands).** Load from stock; the device comes back as `1209:0001`, and `snd-usb-audio` binds. `amidi -l` lists "KORE 2 MIDI" with two ports; a note and a SysEx sent to each port come back on the same port; the peek shows the counters.
- **Done when** it enumerates on the unit, the class driver binds without errors in the kernel log, and both ports echo. A second OS (macOS or Windows) is welcome but not required for B0.
- **On the unit, 2026-11-07 [passed].** The tester loaded `b0.ihx` (built from `0f7696f`) from stock twice, once before and once after a replug; both times the device left the bus and came back in 1 to 2 s as `1209:0001`, bcdDevice `b0.00`, at high speed.
  - `lsusb -v` showed every descriptor as `desc.c` builds it: config 133 bytes, MS part 97, jacks 1..8 linked as designed, EP2 OUT and EP6 IN at 512 bytes. (`lsusb` labels the class-specific endpoint descriptor's subtype 1 "Invalid"; 1 is MS_GENERAL, as the class requires.)
  - The kernel log shows no errors: `snd-usb-audio` registered on the first load, and `amidi -l` listed `hw:0,0,0` "KORE 2 MIDI Controls" and `hw:0,0,1` "KORE 2 MIDI MIDI DIN", ALSA's names from the device name and each embedded jack's string.
  - Echo: `90 3C 7F` on port 1 and `F0 7D 01 02 03 04 05 F7` on port 2 each came back unchanged.
  - The debug block: `K2B0`, version 1, 1 boot; flags `03` (high speed, configured); 2 bus resets (Linux resets twice while enumerating); 14 SETUPs, 0 stalls; 2 endpoint resets (start and SET_CONFIGURATION; no SET_INTERFACE came); 2 OUT and 2 IN packets, 4 events each way (the note is 1 event, the SysEx 3: CIN 4, 4, 6); 0 skipped. The trace ends with SET_CONFIGURATION 1 and then the string reads for the jack names (strings 1 to 4).
  - A replug brought stock back (`17cc:4712`, `0.08`).

### B1: the DIN port (passed on the unit 2026-11-08)

- **Scope.** Port 2, "MIDI DIN" (cable 1), becomes the 5-pin jacks; port 1, "Controls", still echoes as in B0. Still no I2C, no PSoC, no LCD: B1 writes USB registers and the UART's SFRs, the same ones fw-A's M6 wrote on the unit.
- **Code.** `common/din.c` and `din.h`, `b1/b1.c`; `umidi_get` split into `umidi_peek` and `umidi_next`.
  - The UART is fw-A's: UART0 in mode 1 at 31,250 baud on timer 2, interrupt at high priority, stock's register values. The ISR is the only interrupt fw-B enables.
  - DIN IN: the ISR puts each byte in a 256-byte ring. The main loop runs up to 32 bytes per pass through a parser and queues the events on cable 1. The parser handles running status, SysEx in 3-byte chunks (CIN 4, then 5/6/7), real-time bytes anywhere (sent at once, even from inside a message), and system common (F1/F3 CIN 2, F2 CIN 3, F6 CIN 5). When EP6 is full the bytes wait in the ring; a full ring drops the newest byte and counts it.
  - DIN OUT: each cable 1 event's bytes (by CIN, table 4-1) go into a 128-byte send ring, which the ISR empties one byte per TI. The main loop starts a byte by setting TI itself, so only the ISR writes SBUF0. An event is taken from EP2 only when all its bytes fit, so the host waits (EP2 not given back) instead of losing data. Messages go out as the host wrote them, with no running status added.
  - What can differ between the wire and the host: running status on the wire comes to the host as whole messages; a real-time byte inside a message arrives before it; data bytes with no status are dropped (counted); a SysEx cut short by a status byte ends without its F7 (counted).
  - Events for a cable with no port are dropped and counted.
  - The debug block grows to 0x80 bytes, layout 2, with the DIN counters, a framing-error count (RB8, the stop bit), the receive ring's peak, and the last 8 bytes each way (`common/debug.h`).
- **B0's image changes.** It shares `umidi.c` and `debug.c`, so the peek/next split and the 0x80 layout rebuild it: md5 `5435cc89…` instead of the tested `d557ad41…` (`README.md`, "Tested images"). It behaves the same; its debug block now reads layout 2 with the DIN half zero.
- **Offline tests [done].**
  - `make -C midi test`: `tests/test_din.c` (5,047 checks) links `b1/b1.c` itself, so it runs the real main loop. It plays the UART, including a cable from MIDI OUT to MIDI IN. It covers:
    - the UART setup;
    - 26 parser cases;
    - a round trip of about 9,000 random messages (59 KB) through the parser and back to bytes;
    - the send ring's exact capacity;
    - a note on Controls with a SysEx and a note on DIN, through the cable;
    - a 1,002-byte SysEx in three packets through the cable, with EP2 held while the ring is full;
    - DIN IN while the host does not read, and a full receive ring;
    - bytes before configuration thrown away, framing errors, cables with no port, the debug block.
  - It fails on a ring one byte too large, on running status lost, and on `F8` taken as a status byte (each tried). `test_umidi.c` gains the peek/next contract (215 checks).
  - `make -C midi sim`: `tests/sim_b1.py` runs the real image in ucsim, with the UART wired to a FIFO and a file. It checks:
    - the vector and the UART registers;
    - the Controls echo;
    - DIN IN of notes with running status, `F8` and B0's SysEx, as cable 1 events;
    - DIN OUT of a note, `F8`, a 512-byte packet of SysEx (384 bytes) and a note behind it. The packet was held until 258 of its bytes had left, and all 391 bytes came out in order;
    - the debug block.
  - ucsim does not latch the stop bit in RB8, so there every byte counts as a framing error; on the unit SCON0 read `54` after M6's loop (notes 10.22). The core's model moved to `tests/usbsim.py`, shared with `sim_b0.py`.
- **On the unit (the tester; README.md has the commands).** With the cable from MIDI OUT to MIDI IN (as for M6): load from stock; `amidi -l` lists the two ports; a note and a SysEx sent to port 2 come back on port 2, through the cable; port 1 still echoes; the peek shows the DIN counters. A long SysEx (`amidi -s` of a file, a few KB) comes back whole. Without the cable, port 2 sends nothing back.
- **Done when** port 2 carries a note and a SysEx out and back through the cable, port 1 still echoes, the kernel log shows no errors, and the debug block shows 0 dropped and 0 framing errors.
- **On the unit, 2026-11-08 [passed].** The tester loaded `b1.ihx` (built from `b8e4743`, md5 `777ccf8e…`) from stock with the cable from MIDI OUT to MIDI IN. The device came back as `1209:0001`, bcdDevice `b0.01`, product string "KORE 2 MIDI"; `amidi -l` listed `hw:0,0,0` Controls and `hw:0,0,1` MIDI DIN.
  - Through the cable on port 2: `90 3C 7F` came back as 3 bytes and `F0 7D 01 02 03 04 05 F7` as 8, each unchanged. So the host's events left DIN OUT as MIDI bytes and came back in through the UART, the parser and cable 1.
  - The long SysEx (`amidi -s`, 2,003 bytes: `F0 7D`, the 2000-byte ramp, `F7`) came back as a file identical to the one sent (`cmp`, and both equal the generator's output byte for byte). That exercises the backpressure end to end: the host's 512-byte packets were held at EP2 while the 128-byte send ring drained at 31,250 baud, and the 256-byte receive ring fed EP6 without losing a byte.
  - Port 1 still echoed `90 3C 7F`.
  - Steps 7 to 9 (no cable: nothing back; the debug block; the replug) were reported as passed by the owner without their output, so the DIN counters (dropped, stray, cut, framing, the ring's peak and the wait count) were not seen on the unit. The bench for fw-B (kore2view) should read them next time.
  - Found while recording: README.md gave the long SysEx as 2,002 bytes; it is 2,003.

### The bench for fw-B (pieces 1 and 2 passed on the unit 2026-11-11 with B1; piece 3 built with B2 on 2026-11-11; the owner, 2026-11-08)

B0 and B1 were tested with hand-run `amidi` commands (README.md), and it showed: of B1's nine steps, three were accepted without output and the DIN counters were never read. fw-A had kore2view's bench for all of this, and the owner wants the same for fw-B. B2's acceptance test ("every control sends the right message") is kore2view's picture lighting the right widget, so the bench comes first. Three pieces:

1. **A USB-MIDI client in libkore2** over libusb: open `1209:0001` with bcdDevice `0xB0nn`, note whether the OS's class driver had claimed interface 1 (`libusb_kernel_driver_active`: the portable replacement for reading `journalctl`), detach it, claim, and move 4-byte USB-MIDI events on EP2 OUT and EP6 IN. The same code a mapping-editor app would later use.
2. **fw-B checks in `kore2view/src/fw.c`**: recognise `K2B` images, load, wait for `1209:0001`, run B0's echoes on both ports, B1's cable loop (note, SysEx, the 2,003-byte SysEx), decode the 0x80-byte debug block with every counter named (dropped, stray, cut, framing, the ring's peak, the waits), and the replug. Reusing the check, prompt and log machinery; SAVE LOG as the tester's report.
3. **A MIDI source for the live view**: a table from fw-B's notes and CCs back to buttons, touches, knob steps and wheel clicks, so the panel picture lights from MIDI as it does from caiaq reports. The table is the one B2 puts in the 8051, so writing it on the host first fixes the map for the owner's review and gives the bench an oracle (fw-B has no stock to compare with).

The fake-device harness (`make -C kore2view bench`) grows the same way: fw-B's `common/` under gcc as a second fake, so the bench logic is tested before the tester sees it, as it was for M6.

**Built 2026-11-10: pieces 1 and 2, and the fake.**
- **Piece 1, libkore2 0.7.0** (`kore2_midi.h`). `k2m_pack` and `k2m_unpack` turn MIDI bytes into USB-MIDI events and back (pure; `libkore2/tests/test_umidi.c`, 99 checks, which fail on each of four deliberate breaks). `k2m_open` takes the MIDIStreaming interface, `k2m_send` and `k2m_recv` move events on EP2 and EP6, `k2m_close` gives the device back. `k2_fx2_driver_active` asks whether the OS's driver holds an interface, without taking anything.
- **One change from the plan: the driver is detached from both interfaces, not only interface 1.** On Linux `snd-usb-audio` binds the AudioControl interface (0) and holds the MIDIStreaming one (1) through it. Taking only interface 1 would leave a sound card whose ports are dead until the next enumeration. Detaching interface 0 takes the card down cleanly, and `k2m_close` asks the OS to probe interface 0 again, which brings card and ports back [from reading the kernel's `sound/usb/card.c` and usbfs; not measured].
- **A caveat for later.** Taking a class device from the OS's driver works on Linux (and needs root or the udev rule), is restricted on macOS, and is not possible on Windows, where libusb cannot open a device `usbaudio.sys` holds. That is fine for the bench, whose tester is on Linux. A mapping editor for end users should talk to the KORE 2 through the OS's MIDI API instead. What carries over to it is the pure layer and the map of piece 3.
- **Piece 2, kore2view.** The dropdown lists `midi/build/*.ihx` after `fw/build`'s. `b0.ihx` has ten checks and `b1.ihx` eleven (`kore2view/README.md`, "Firmware bench"): the load through stock; the device back as `1209:0001`; the descriptors it answers with against the bytes in the image; the OS's driver bound to both interfaces within 3 s; port 1's echo of a note on and off and a SysEx; port 2's echo (B0) or its loop through the cable (B1), then the 2,003-byte SysEx; the debug block, with every counter named in the log and compared with what the bench sent and read (events each way; for B1 bytes and events at both jacks, and dropped, stray, cut and framing all 0); the restart after the peek; the replug. With no cable B1's loop checks are skipped, as M6's. The note is followed by its note off, so that a synth on MIDI OUT is not left sounding.
- **The bench reads on a thread of its own.** Its first version read between sends. Against the fake, the receive ring filled during the long SysEx and 325 of 2,003 bytes were lost (dropped 255, the ring's peak 255): a send blocks while the 128-byte send ring drains, and nothing read what came round the cable meanwhile. A MIDI driver reads all the time, and so does the bench now: 2,003 bytes back in about 0.73 s, peak 1.
- **The peek waits 1 s after the interface is given back.** `k2m_close` makes the OS's driver probe the device again, and a hold in the middle of a probe is A11's suspect (FIRMWARE_NOTES 10.22).
- **The fake** (`kore2view/tests/`): `midi/common` under gcc as the clone, EP2 and EP6 double-buffered, the UART at 320 µs a byte in real time with or without the cable, and a class driver that binds 300 ms after each enumeration and reads every IN packet while it holds interface 1 (a run fails if it read any). `make -C kore2view -j8 bench` now has twelve runs, all as expected: fw-A's eight, `bench-b0`, `bench-b1`, `bench-b1-nocable` (loop skipped) and `bench-b0-nodriver` (the driver check must fail).
- **What only the unit can say.** Whether Linux reports a driver on interface 1 as well as 0; whether the detach and the attach behave as read; and the counters themselves (dropped, stray, cut, framing, the ring's peak, the waits), which no one has seen from the unit yet. The tester's steps are in the top README ("Test firmware B1"): `b1.ihx` with the cable, and once more without it.
- **Piece 3 is next**, and its table is the owner's to review: fw-B's notes and CCs for every control, written on the host first.

**On the unit, 2026-11-11 [passed]: `b1.ihx` on the bench, with the cable.** Saved log `kore2view-log-20261111-215449.txt` (local, not in git; the time is the tester's clock). All eleven checks passed, from stock (`0x0008`):
- **Load and enumeration.** 4,383 bytes loaded and all 16 KB read back; back as `1209:0001`, `b0.01`, after 1,909 ms; the descriptors it answered with (18 + 133 bytes, 512-byte packets, four strings) equal the image's.
- **The OS's driver: answered for the bind.** 100 ms after the enumeration Linux reported a driver on interface 0 and on interface 1, so `k2_fx2_driver_active` sees `snd-usb-audio` on both. The bench then took the interface and both ports worked, so the detach works as read. **Not shown:** that the attach in `k2m_close` brings the driver back. The log has the request, and the peek restarted the device a second later; the driver seen after that (0 ms on) bound to a fresh enumeration.
- **Port 1** echoed the note on and off and the SysEx (6 + 8 bytes). **Port 2** carried the same round the cable, and the 2,003-byte SysEx came back unchanged in 665 ms, which is 3,010 bytes a second against the wire's 3,125.
- **The DIN counters, seen for the first time.** Out of MIDI OUT 2,017 bytes in 673 events, in at MIDI IN 2,017 bytes in 673 events; dropped 0, stray 0, SysEx cut 0, framing errors 0; the receive ring's peak 7 of 255; an event waited for room in the send ring 1,918 times. The stream counted 678 events each way (5 on port 1, 673 on port 2), as the bench did. 29 SETUPs, 0 stalled, 2 bus resets, high speed.
- **After the peek** it came back in 1,907 ms with the driver bound, and the replug brought stock back.
- The run without the cable was not sent.

**Piece 3, built 2026-11-11 with B2 (below).** The map is in libkore2 0.9.0 (`kore2_map.c`, in `kore2_midi.h`): the table, `k2m_map_event` from a USB-MIDI event to the libkore2 event the same control gives under stock, and its inverse `k2m_map_make`. kore2view's live view (`source.c`) now reads fw-B from B2 on (`bcdDevice` `b0.02` and up) through `k2m_open` and that map, so the panel picture lights from MIDI as it does from caiaq reports. B0 and B1 are left alone: they only echo.

### B2: the controls send MIDI (built and tested offline 2026-11-11, buttons as CCs 2026-11-16; not yet on the unit)

- **Scope.** Port 1, "Controls" (cable 0), carries the panel: every button, knob, touch, the wheel and the four rear jacks. It no longer echoes; what the host sends to it is counted and dropped until B3. Port 2 is the 5-pin jacks, as in B1. **The panel is only read:** B2 has no I2C write routine, and sends nothing to the LEDs, the config PSoC or the LCD. What it writes besides USB and the UART: the port directions and interrupt setup stock writes at its start, PE7 and PE0 as stock drives them, and timer 0.
- **The map, for the owner's review** (channel 1; `libkore2/include/kore2_midi.h`, and the firmware's copy `common/map.c`):

  | Control | Message |
  |---|---|
  | Knob 1..8 turned | CC 16..23, relative (binary offset): 64 + steps, clockwise above 64, at most 63 a message |
  | Knob 1..8 touched | CC 24..31: 127 on touch, 0 on release |
  | Wheel | CC 15, relative: 65 one click right, 63 one left |
  | S1..S8 (the softkeys) | CC 102..109 |
  | Control, Sound, F1, F2, Enter, Esc | CC 110..115 |
  | Up, Down, Left, Right | CC 116..119 |
  | Stop, Play, Rec, Listen | CC 85..88 |
  | FS 1, FS 2 | CC 64, CC 66: the jack's raw reading as 0..127 |
  | PEDAL 1, PEDAL 2 | CC 11, CC 4: likewise |

  A button sends its CC at 127 when pressed and at 0 when released. Until 2026-11-16 the buttons were notes 36..57 (note on 127, note off); the owner moved them to CCs so that a DAW playing the Controls port as a keyboard makes no sound (Decisions). The button CCs are all MIDI's undefined ones (85..90, 102..119), none another control's; `libkore2/tests/test_map.c` checks both. IO bits 1 and 7 have no button behind them and send nothing; a change of either is counted. The choices that are mine and easy to change: the CC numbers and their order, CC 15 for the wheel (undefined in MIDI, next to the knobs), and the standard pedal controllers for the jacks (sustain, sostenuto, expression, foot), which act on a synth without mapping. The jacks are raw: which is which, their range and their polarity are OPEN_QUESTIONS C6, and with nothing plugged in they read 0 and send nothing.
- **Steps.** A knob step is libkore2's: 1/400 of a decode turn, clockwise positive on the unit (notes 10.6); about 750 steps a physical turn, if 10.6's lead holds. A fast turn is several messages (150 steps go as 63, 63, 24). A host that wants coarser steps divides.
- **Code.** `common/i2c.c`, `knob.c`, `map.c`, `panel.c`, `b2/b2.c`.
  - **The input path is fw-A's**, which is stock's: the PSoCs raise INT0 (IO block with PC3 high, analog with PC3 low) and INT1 (encoders), the handlers set flags, and the main loop reads one block per pass over I2C. Stock sends the block to the host raw; B2 decodes it.
  - **Three changes from fw-A's path.** Every I2C wait is bounded: 10,000 polls, 24 ms in ucsim on the unit's clock, then STOP and `I2C_TIMEOUT`, counted (A11's candidate was an unbounded wait). A block whose read failed is not used. A block's flag is cleared before its read instead of after, so a change the PSoC signals during the read is read on the next pass; stock and fw-A lose that edge until the PSoC's next heartbeat, up to a second later, which for a note off would be a hanging note.
  - **Buttons.** A press goes out at once. A release waits until the bit has stayed low for 20 ms, as libkore2 does on the host: one press in the captures bounced three times (notes 10.6). The clock is timer 0, free-running, read from TH0 (128 µs a step), as fw-A's splash clock.
  - **Knobs.** NI's filter is integer and is copied. The decode is exact in integers: libkore2's terms have quarters and halves over a denominator of 55,000, so times 8 the position is an integer below 440,000 a turn, and a step is 1,100 units. The movement owed is kept as an exact sum. A knob whose pair has not changed takes a short path, and so does one whose change the filter turned down (the encoders' jitter), which were most of a block's cost when profiled in ucsim.
  - **One difference from libkore2, at a tie.** When the sum owed is exactly half a step, libkore2 rounds a double that lies a hair to either side; B2 takes no step until the knob moves on. The two then differ by one step for a while and meet again.
  - **A host that does not read.** While no program has the port open, EP6's two buffers fill and nothing more can be queued. Buttons, touches and jacks keep their state and send the difference when there is room, so a note on always gets its note off. Knob and wheel movement is kept only up to one message's worth meanwhile. While the device is not configured nothing is kept.
  - **The first IO block and the first analog block are the baseline**: what is held or plugged in at the start sends nothing.
  - **The debug block is layout 3**: the 0x80 bytes of layout 2, then the panel's part to 0xD0 (`common/panel.h`): interrupts and reads per block, I2C failures and timeouts, events queued per kind, bounces merged, the pins, and the last block of each kind.
- **B0's and B1's images do not change**: md5 `5435cc89…` and `777ccf8e…` as before. `debug.c` and `umidi.c` are untouched; the panel's part of the debug block is `panel.c`'s own.
- **RAM.** The 8051 has 120 directly addressed bytes and SDCC gives every function that calls another its own, so B2's first link failed for 21 bytes. The knob and panel state is in XDATA now, with the knob in hand copied to a fixed address. 157 bytes are left for the stack.
- **Offline tests [done].**
  - `make -C midi test`:
    - `tests/test_knob.c` (407,145 checks). `knob_pos` equals libkore2's `k2_knob_decode` for all 65,536 raw pairs. Every encoder report of all twelve captures goes through both decoders, and so do synthetic turns (slow, fast, reversing, at rest with jitter, fast enough for the 200-step cap): the running totals are equal, or one apart with the firmware's sum at exactly half a step (90 of 138,008 samples). A knob resting on a tie sends nothing in 100 reports.
    - `tests/test_panel.c` (12,845 checks) links `b2/b2.c` itself, with a model of the I2C controller and the three PSoCs. The firmware's tables against libkore2's; stock's port setup and the boot read; each of the 24 IO bits; the debounce, with the capture's bouncing press; touches, the wheel through its wrap, the jacks with their hysteresis; a jump split into three messages and eight events a pass; a host that does not read, and a device not configured; a NACK, a bus that never answers (the read gives up after its bound), a STOP that never clears, and an interrupt in the middle of a read; the debug block's offsets. Then **all twelve captures, block by block at their recorded times, through the firmware and through libkore2**: the same button, touch and wheel events in the same order, and the same steps per knob.
    - Each of six deliberate breaks fails them: two notes swapped, no debounce, no unwrap through zero, the knob's sign, the wheel's sign, and the IO flag cleared after the read as stock does.
  - `make -C libkore2 test`: `tests/test_map.c` (88 checks) holds the table once more, by the names printed on the panel.
  - `make -C midi sim`: `tests/sim_b2.py` runs the real image in ucsim, the script playing the panel as `fw/tests/sim_m3.py` does (interrupts by TCON's flags, I2C stubbed at `i2c_read`'s entry). The three vectors; stock's port and interrupt setup; a press, and its release 159 steps of TH0 later (20 ms is 156); a touch and the wheel; 80 encoder blocks of `knob1.txt` against `analysis/knob_model.py`; the jacks; one read let through to the real code against a controller that never answers; the debug block. 38 checks. **Times, on the unit's clock:** a pass at rest takes 149 µs. The pass that handles an encoder block took 2.8 ms for the first block, where all eight knobs are decoded, and after that a median of 1.4 ms (longest 1.7 ms): a knob that turned costs about 450 µs, one whose bytes only jittered about 160 µs, one whose bytes are as they were 37 µs. The I2C read is stubbed there; on the unit 16 bytes at 100 kHz add about 1.7 ms to such a pass [computed, not measured]. The dead-bus read gave up after 24 ms.
  - `make -C kore2view -j8 bench`: `bench-b2`, `bench-b2-nocable` and `bench-b2-fidget`, where the scripted person presses a button while asked to keep off: "Controls port: at rest" must fail, and the peek must still find the firmware's event count equal to what the bench read (eighteen runs in all). The fake's clone is `midi/common` at B2 with `b2.c`'s pass, on the fake's PSoCs and their heartbeats.
- **On the bench (kore2view), twelve checks.** B1's, with two changes and one more:
  - **Controls port: at rest** replaces the port 1 echo. A note on and off sent to port 1 must not come back, and for 3 s with nobody at the panel the port must stay silent: the PSoCs' heartbeats and the encoders' jitter must not become MIDI.
  - **Peek: K2B2, panel reads** adds: 0 I2C failures; the IO block read at least twice and the analog block once (the heartbeats); the events the firmware queued equal to what the bench read on port 1; none cut, none for a bit with no button.
  - **Controls send MIDI.** After the peek's restart the live view takes the device and reads its MIDI, and the tester presses a button, touches a knob, turns it and turns the wheel. As for M3, the check passes on one of each kind, and **the judgement that each control lights its own widget is the tester's**: that is B2's acceptance, and the same picture, table and names as under stock.
- **Done when** the twelve checks pass on the unit and the tester reports each control lighting its own widget, clockwise turning the pointer clockwise, and the wheel's direction right.
- **What only the unit can say.** Whether the 20 ms debounce and the earlier flag clear behave on the real PSoCs; whether anything is sent at rest (the captures say the filter holds the jitter); how the knobs feel at 400 steps a turn; and the I2C counters under fw-B.

### B3: LEDs (built and tested offline 2026-11-16, not yet on the unit)

- **Scope.** B2, plus the panel's 32 LEDs. The first fw-B image that writes over I2C: the two LED PSoCs (`0x25`, `0x26`) and, once at the start, the touch config to `0x24`, the same kinds of bytes as fw-A's M4 and stock's power-up (M4 passed on the unit with 279 writes and 0 failures, notes 10.16). Nothing else is written; U101 is not addressed.
- **At the start**, as M4: the touch config (NI's default bytes `10`, eight `6e`, `02`; stock sends seven `6e` and two uninitialised bytes, 10.15), before the boot read of the IO block, where stock has it; then NI's startup sweep (M4's `outputs_anim_tick`, v8 `0x0EA7`), both banks every main-loop pass, 137 passes (273 with S5 held at the start, as v8).
- **Then each LED shows one of two things** (`common/leds.h`):
  - **its own control, until the host sets it**: a button's or softkey's LED while it is held (the debounced state, so it goes dark 20 ms after the release), a knob's ring while the knob is touched; the wheel's LED (25) and the LCD backlight (30) lit;
  - **the host's value, once the host has sent that LED's CC**, until the firmware restarts. The CC is the one the LED's own control sends: a button's or softkey's CC, a knob's turn CC (16..23) for its ring, the wheel's CC 15 for its LED; the backlight has **CC 89** (undefined in MIDI, a spare; Claude's choice, no control sends it). Value 0..127 is brightness value / 2 (0..63, the PSoCs' range). Channel 1 of the Controls port only; any other event there (a note, a touch's CC, another channel) is counted and dropped.
  - The host takes the LEDs one at a time, so a DAW that lights only the transport leaves the rest showing the panel, the backlight included. Giving an LED back to the panel without a restart is not offered; that is open if a host needs it.
  - The table, LED by LED: `common/map.c` (`map_led_cc`, `map_led_local`) and libkore2's `k2m_led_cc` (0.11.0); `tests/test_leds.c` derives both from libkore2's LED tables (`k2_button_led`, `k2_softkey_led`, `k2_ring_led`, confirmed LED by LED on the unit, notes 10.16).
- **Writes.** A bank (16 LEDs, 17 bytes with the register byte) is written when one of its LEDs changes, at most one bank a main-loop pass, so a burst of 32 CCs costs two writes. A write that fails is tried again on the next passes, three tries in all, and then given up until the next change; the bank is then marked unknown, so that next change rewrites all of it (stock ignores the status). Every wait is bounded as in B2's read: a dead bus costs about 24 ms a try.
- **Debug block layout 4**: layouts 3's 0xD0 bytes, then the LEDs' part to 0x100 (`common/leds.h`): writes and failures, the last status and failed address, the touch config's status, the sweep's passes and flags, the host's CCs that set an LED and the events that set none, which LEDs the host has set, and each LED's last written value.
- **B0's, B1's images are unchanged** (md5 `5435cc89…`, `777ccf8e…`). **B2's changes** (buttons as CCs, and `panel.c` now exports the debounced buttons and touches for the LEDs); it has not been on the unit, so no tested image is lost.
- **Offline tests [done].**
  - `make -C midi test` adds `tests/test_leds.c` (234 checks), which links `b3/b3.c` and plays the PSoCs with `tests/psoc.h` (test_panel's I2C model, moved to a header and taught writes): the tables against libkore2's; the touch config as the first transfer; the sweep pass by pass against M4's arithmetic, 137 passes, 273 with S5 held; one write after it (the backlight and the wheel's LED); every button's and softkey's LED while held and dark after the debounce, every ring while touched, with no host configured at all; the host's CCs (Play's LED, a ring at half, the wheel's LED, the backlight off), a press under the host leaving its LED alone, the panel still lighting the LEDs the host has not set, five kinds of event that set none, Play's CC on the DIN port going out of MIDI OUT and not to the LEDs, 32 LEDs in one packet as two writes, CCs during the sweep applied when it ends; a missing LED PSoC (three tries, then quiet, then the next change goes through), a data byte refused, a dead bus (bounded, and the controls still work), the touch config refused; the debug block's offsets. Each of three deliberate breaks fails it: the host's ownership ignored, two rings' touch bits swapped, the sweep's speed fixed.
  - `make -C libkore2 test`: `tests/test_map.c` (266 checks) adds the LED map, derived again from kore2.h's LED tables, and `k2m_led_make`.
  - `make -C midi sim` adds `tests/sim_b3.py` (16 checks), the real image in ucsim with `i2c_read` and `i2c_write` stubbed at their entries: the touch config before the boot read; all 137 sweep passes as two writes each, every LED of every frame equal to M4's arithmetic; the panel's LEDs after it; Play lit while held and dark after the debounce; the host's CCs; 32 CCs in one packet as two writes; the debug block. **Times, on the unit's clock:** a sweep pass takes at most 0.8 ms of 8051 time plus its two 17-byte writes (about 3.2 ms at 100 kHz [computed]); the pass that takes 32 CCs at once takes 3.9 ms (each CC looks its LED up in a 32-entry table), plus one write.
  - `make -C kore2view -j8 bench`: `bench-b3` and `bench-b3-stop` (the person answers STOP: the walk's check must fail); with two LEDs swapped in `map.c` the scripted person sees the panel differ from the screen and `bench-b3` fails (tried).
- **On the bench (kore2view), thirteen checks.** B2's, plus:
  - **Peek: K2B3, LED writes** adds to B2's: no failed write, the touch config acknowledged, the sweep over after 137 passes (273 with S5 held), the walk's CCs all taken as LEDs, the rest check's note on and off dropped, every LED set by the host after the walk.
  - **LEDs: panel = screen.** During the MIDI session, before the peek: every LED is set dark through its CC, then each alone at 63 for 0.6 s while the screen marks the control it belongs to, then all 32, then all dark. After the peek's restart (which gives the LEDs back to the panel) the tester answers PLAY if every LED matched and STOP if not, as for M4.
  - **Controls send MIDI**, as B2's; and the tester's judgement that each button lights its own LED while held, and each ring while its knob is touched.
- **Done when** the thirteen checks pass on the unit and the tester reports each held button and touched knob lighting its own LED, and the backlight and the wheel's LED on after the sweep.
- **What only the unit can say.** Whether LED writes in the passes between the panel's reads cost those reads anything with knobs turning while the host sets LEDs (stock's own sweep writes both banks every pass, so the PSoCs take writes that often); whether a touched ring lighting at once is pleasant or the touch sensors flicker it; and the write counters under fw-B.

### B4: the display (built and tested offline 2026-11-16, not yet on the unit)

- **Scope.** B3, plus the 128x64 LCD on the FX2's own pins (no PSoC, no I2C). No frame buffer: every byte goes straight to the controller, which keeps the picture. The splash is not copied (Code budget).
- **At the start**, as M5 did on the unit: the LCD's reset pulse (v8 `0x0E70`), then NI's init `E2 A1 C8 A2 2C`, 100 ms, `2E`, 100 ms, `2F 27 81 2D A6 88 EF` (contrast 45), the RAM cleared a page a pass (all 132 columns), then display on (`AF`); the waits are four overflows of timer 0 each (at least 98 ms). Visible column x is the controller's x + 4 (NI's blit). The backlight is B3's LED 30.
- **The firmware's own view**, until the host writes the display: the last control the panel sent. Pages 0-1 its name in big letters (`KNOB 3`, `PLAY`, `S1`, `WHEEL`, `PEDAL 1`), page 3 the CC and what kind (`CC 18 TURN`, `CC 26 TOUCH`), pages 4-5 the value in big letters (the steps of a turn, `+5` or `-63`; `ON`/`OFF` for a button or a touch; 0..127 for a jack), page 7 a bar for the jacks only. Before the first control: `KORE 2` and `USB MIDI  FW-B B4`. One page is redrawn a main-loop pass, and only a page whose text changed. It shows what was sent, not a position: a relative knob has no value the firmware could know.
- **The host's SysEx** on the Controls port, `F0 7D 4B 32 <cmd> <args> F7` (7D: MIDI's non-commercial ID; `4B 32` "K2" marks it as fw-B's; `common/screen.h` has the full text):

  | cmd | arguments | does |
  |---|---|---|
  | `01` | page, x, data | pixel columns from x, 8-bit bytes packed 7 into 8 (a byte of top bits, then up to 7 low parts); a page is 147 packed bytes |
  | `02` | page, x, flags, text | text in the firmware's 5x7 font; flags bit 0 big (12 columns, two pages) |
  | `03` | | clear the display |
  | `04` | 0..63 | contrast |
  | `05` | | the display back to the firmware's view |
  | `06` | | every LED back to the panel (B3 had no way back short of a restart) |

  `01`, `02` and `03` take the display until `05` or a restart; `01` and `02` draw as their bytes arrive, `03`..`06` act at their F7, so a message cut short does nothing. Unknown commands, arguments out of range, foreign and cut SysExes are counted and dropped. While the init runs (about 0.3 s), SysEx waits in EP2. Claude's choices, all easy to change: the header, the command numbers, the 7-in-8 packing (the usual one for MIDI), the text command, and the view's layout. libkore2 0.12.0 builds the messages (`k2m_lcd_pixels`, `k2m_lcd_text`, `k2m_lcd_cmd`).
- **Code:** `common/lcd.c` (fw-A's, plus `LCD_PUT`, the data write inlined: a call per byte made a page three times as slow), `common/screen.c`, `b4/b4.c`; `panel.c` calls `screen_sent` for each event it queues and `leds.c` gains `leds_release`, both behind `FWB_SCREEN`, so **B0..B3's images are unchanged** (same md5s as at `2393000`).
- **Debug block layout 5**: layout 4's 0x100 bytes, then the display's part to 0x120 (`common/screen.h`): fw-B's SysExes and their bytes, foreign, bad and cut ones, ready and who has the display, data bytes on the bus, pages of the view drawn and the longest, each command's count, the contrast, the last control shown, and the init's length in overflows.
- **Offline tests [done].**
  - `make -C midi test` adds `tests/test_screen.c` (214 checks), which links `b4/b4.c` and models the LCD controller as kore2view's fake does: the init bytes in order with both waits, SysEx held back until it ends, display on only after the RAM is cleared; the idle view, Play, S1, a touch, the wheel, a jack's value and bar, a knob's steps, read back off the model's RAM with the font; only changed pages redrawn; small and big text, text and pixels cut at the edge, a page of pixels with every top bit, all eight pages sent through libkore2's builder, contrast, clear, the view given back and redrawn whole, the LEDs given back; foreign, unknown, out-of-range, short and cut messages. Each of three deliberate breaks fails it (the column offset, the packing's bit order, the view drawing under the host).
  - `make -C libkore2 test`: `tests/test_map.c` (274) adds the builders.
  - `make -C midi sim` adds `tests/sim_b4.py`, the real image in ucsim: the rings at `0xE000` and `0xE100` and the split; the init on the real timer 0 (10 overflows, about 330 ms on the unit); the RAM cleared (1,056 bytes); a clear sent during the init done after it; text and a page of pixels through real USB-MIDI packets, contrast, a foreign SysEx, the view given back; a control on the view. **Times, on the unit's clock:** a page of the view takes at most about 1.5 ms of 8051 time; the longest pass seen while it draws, 3.1 ms; the pass that takes 32 events of a pixel page, 5.2 ms (each byte unpacked and sent on).
  - `make -C kore2view -j8 bench`: `bench-b4` and `bench-b4-stop`.
- **On the bench (kore2view), fifteen checks.** B3's, the peek's grown, and two more questions:
  - **Peek: K2B4, LEDs, display** adds: the init done after 7 to 12 overflows, the RAM cleared and the view drawn, no SysEx counted (the bench sends none before the peek).
  - **LEDs: panel = screen**, the walk as in B3, now asked after the restart through the live view, as M5 asks.
  - **Display: host picture.** M5's test card (frame, corner squares, circle, arrow) sent as eight `01` messages, one a page, while the screen shows it: PLAY if the display matches.
  - **Display: last control.** The display given back (`05`); the person presses S1: PLAY if the display shows S1 in big letters. The fake's person reads it back with the firmware's font.
  - **Controls send MIDI** and the replug as before.
- **Done when** the fifteen checks pass on the unit, and the tester reports the view following every control.
- **What only the unit can say.** Whether the RAM at `0xE000` is there (B4's DIN loop on the bench is its first use: if the long SysEx comes back wrong only under B4, it is not); whether the inlined data write is too fast for the LCD controller (the same three bus steps as stock's and M5's write, back to back; a garbled picture would say so); whether 45 is a good contrast on this panel.

### B5: loading (planned)

A udev rule that runs `kore2_load` when stock appears on Linux, and a small loader for macOS and Windows. Until A6/A7, every power-up needs it.
