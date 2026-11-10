# fw-B: class-compliant USB-MIDI firmware (plan and milestones)

fw-B turns the KORE 2 into a USB-MIDI 1.0 class device, so macOS, Linux and Windows drive it with their own MIDI drivers and no NI software. It is goal 3's first step, started on 2026-11-07, after fw-A (`fw/`, the stock-compatible clone) passed M0..M6 on the tester's unit.

## Decisions (the owner, 2026-11-07)

- **USB ID: pid.codes.** During development the image uses pid.codes' test PID `1209:0001`. A PID of its own needs a public repository with an open licence: the repo is private and has no LICENSE file yet, so that is **open** and the owner's call. NI's `17cc:4712` is out: `snd-usb-caiaq` and NI's drivers would claim the device.
- **Knobs: relative CC.** Each turn sends a signed step as one CC, coded binary offset: 64 = no change, 65 = +1, 63 = −1 (Ableton "Relative (Binary Offset)", Bitwig "Relative 64"). The knob decode moves from the host to the 8051 (a fixed-point port of libkore2's `k2_knob_update`, which needs no floating point).
- **Feedback: the host, with local defaults.** The host sets LEDs with the same notes and CCs the controls send, and writes the LCD with SysEx. Until the host does, the firmware lights pressed buttons and shows the last control moved.
- **The 5-pin MIDI jacks are a second port**, "MIDI DIN": DIN IN to the host on cable 1, the host's cable 1 to DIN OUT. It reuses M6's UART code, which passed on the unit with a cable loop (notes 10.22).

## Why a separate tree

fw-A is finished as a clone of stock, and now serves as the parity baseline and as the known-good image when something goes wrong. fw-B shares none of its protocol: no caiaq EP1 commands, other descriptors, two interfaces, other endpoints. So `midi/` has its own Makefile, tests and milestones, and starts from one-time copies of the drivers fw-A proved on the unit. Each copy names its source commit at the top. From then on the copies are free to diverge, and nothing in `midi/` can change one of fw-A's tested images (fw/README.md, "Tested images").

Copied so far:
- B0, from `adf55b4`: `fx2regs.h` (extended with EP2 and EP6), `delay.c`, and `usb.c`'s EP0 core (adapted: two interfaces, EP2/EP6).
- B1, from `adf55b4`: `fw/common/midi.c`'s UART setup and the receive half of its ISR, in `common/din.c`.

Later milestones copy the I2C, input, output, LCD and drawing code when they need it.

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

### The bench for fw-B (pieces 1 and 2 built and tested offline 2026-11-10, not yet on the unit; piece 3 planned, before B2; the owner, 2026-11-08)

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

### B2: the controls send MIDI (planned)

Copy the I2C and input code (`fw/common/i2c.c`, `inputs.c`, M3) with the I2C waits bounded (A11's candidate: count the error and carry on). Port the knob decode to fixed point, tested against libkore2's double version on the recorded captures (`captures/`). A first map, for the owner's review at this milestone (channel 1):

| Control | Message |
|---|---|
| Knobs 1..8 | CC 16..23, relative (binary offset) |
| Knob touches 1..8 | CC 24..31, 127 on touch, 0 on release |
| Buttons | notes, one per button, velocity 127 on press, note off on release |
| Wheel | one CC, relative |
| Pedals and footswitches | CCs (which jack is which is C6, open) |

### B3: LEDs (planned)

Copy the output code (M4). The host's notes and CCs to the same numbers set the LEDs' brightness (0..127 to 0..63). Until the host sends any, a pressed button lights its own LED. The backlight comes on at start.

### B4: the LCD (planned)

Copy the LCD and drawing code (M5). A SysEx to write the display (manufacturer `7D` during development), with 8-bit pixel bytes packed into 7-bit data. Until the host writes it, the display shows the last control moved and its value. The splash is decided here, from the code budget.

### B5: loading (planned)

A udev rule that runs `kore2_load` when stock appears on Linux, and a small loader for macOS and Windows. Until A6/A7, every power-up needs it.
