# fw-B: class-compliant USB-MIDI firmware (plan and milestones)

fw-B turns the KORE 2 into a USB-MIDI 1.0 class device, so macOS, Linux and Windows drive it with their own MIDI drivers and no NI software. It is goal 3's first step, started on 2026-11-07, after fw-A (`fw/`, the stock-compatible clone) passed M0..M6 on the tester's unit.

## Decisions (the owner, 2026-11-07)

- **USB ID: pid.codes.** During development the image uses pid.codes' test PID `1209:0001`. A PID of its own needs a public repository with an open licence: the repo is private and has no LICENSE file yet, so that is **open** and the owner's call. NI's `17cc:4712` is out: `snd-usb-caiaq` and NI's drivers would claim the device.
- **Knobs: relative CC.** Each turn sends a signed step as one CC, coded binary offset: 64 = no change, 65 = +1, 63 = −1 (Ableton "Relative (Binary Offset)", Bitwig "Relative 64"). The knob decode moves from the host to the 8051 (a fixed-point port of libkore2's `k2_knob_update`, which needs no floating point).
- **Feedback: the host, with local defaults.** The host sets LEDs with the same notes and CCs the controls send, and writes the LCD with SysEx. Until the host does, the firmware lights pressed buttons and shows the last control moved.
- **The 5-pin MIDI jacks are a second port**, "MIDI DIN": DIN IN to the host on cable 1, the host's cable 1 to DIN OUT. It reuses M6's UART code, which passed on the unit with a cable loop (notes 10.22).

## Why a separate tree

fw-A is finished as a clone of stock, and now serves as the parity baseline and as the known-good image when something goes wrong. fw-B shares none of its protocol: no caiaq EP1 commands, other descriptors, two interfaces, other endpoints. So `midi/` has its own Makefile, tests and milestones, and starts from one-time copies of the drivers fw-A proved on the unit. Each copy names its source commit at the top. From then on the copies are free to diverge, and nothing in `midi/` can change one of fw-A's tested images (fw/README.md, "Tested images").

Copied so far (B0, from `adf55b4`): `fx2regs.h` (extended with EP2 and EP6), `delay.c`, and `usb.c`'s EP0 core (adapted: two interfaces, EP2/EP6). Later milestones copy the I2C, input, output, LCD, MIDI UART and drawing code when they need it.

## What stays as in fw-A

- **RAM only.** An image is loaded through stock's `0xA0` (`tools/kore2_load`), and a power cycle brings stock back. Nothing writes U101 (A6, A7). So "class compliant" means no driver is needed, but a loader still is, at every power-up. On Linux a udev rule can run `kore2_load` when stock appears; for macOS and Windows a small loader is a later milestone.
- **No initialised `__xdata`/`__pdata`** (FIRMWARE_NOTES 10.19); the Makefile rejects such a link.
- **A debug block at `0x3E00`** with a fixed layout (`common/debug.h`), read with `kore2_load peek 0x3e00 0x60`. libkore2's `k2_fx2_open` finds the device as `1209:0001` too, but only with fw-B's bcdDevice `0xB0nn`. The peek holds and releases the 8051, so the image restarts.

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
| B0 | 3,036 B | 0 (debug block only) |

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

### B1: the DIN port (planned)

Copy M6's UART code (`fw/common/midi.c`). DIN IN: a byte parser that turns the stream into USB-MIDI events (running status, SysEx in 3-byte chunks, real-time bytes interleaved). Host to DIN OUT: a buffer, emptied at 31,250 baud; when it is full, EP2 is not given back, so the host waits. Controls' events still echo, as in B0. Test: the tester's cable from MIDI OUT to MIDI IN, through `amidi` on port 2.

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
