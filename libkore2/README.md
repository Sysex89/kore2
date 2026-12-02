# libkore2

Open-source host driver for the Native Instruments KORE 2 (USB `17cc:4712`) on its stock firmware. C, libusb-1.0, no other dependencies. Written from the reverse-engineering notes in `../docs/FIRMWARE_NOTES.md`, and run on two units through kore2view: the input decode under NI's firmware, the LED and LCD calls, the firmware loader and the fw-B client.

## Layout

- `include/kore2.h`: the whole public API, with the section of the notes each part comes from.
- `src/kore2_proto.c`: EP1 command builders, device-info parse, LED tables, report decoding into events.
- `src/kore2_knob.c`: endless-knob decode, plausibility filter, unwrap and quantise (port of `analysis/knob_model.py`, in the tag `research-2026-12`).
- `src/kore2_lcd.c`: NI's LCD init and the changed-chunks-only blit.
- `src/kore2_usb.c`: libusb open/claim/send/receive. Its LCD sender reads each `08`'s one-byte echo before it returns, since the firmware takes no further command until that echo is read (0.6.0; before that, a second LCD packet in a row waited out its timeout).
- `include/kore2_fx2.h`, `src/kore2_ihex.c`, `src/kore2_fx2.c`: load a firmware image into the FX2's RAM over `0xA0` (Intel HEX parse, hold, ramtest, clear, write, verify, release). Shared by `tools/kore2_load` and `kore2view`. Writes RAM and CPUCS only, never the EEPROM or the PSoCs; also reads standard descriptors (`k2_fx2_get_descriptor`) for the firmware bench. `kore2_usb.c` and `kore2_fx2.c` are the only files that need libusb.
- `src/kore2_c2.c` (0.8.0, declared in `kore2_fx2.h`): `k2_c2_parse` turns an FX2 `C2` boot image, which is what the boot EEPROM U101 holds and what the bench's `u101-*.bin` backup is, into the same 16 KB RAM image the Intel HEX parser makes, so it can be loaded into RAM. It refuses anything but whole records inside RAM that end in the record starting the 8051. Pure. Also 0.8.0: `k2_fx2_open_port` opens whatever vendor-class device sits on the USB port an earlier `k2_fx2_open` reported, whatever its IDs. That is for the FX2's own built-in device, which the KORE 2 is while no firmware answers for it (`../tools/fx2/safemode`); `k2_fx2_info` carries the port path for it. 0.10.0: `k2_fx2_open_bare` opens the FX2's bare device, Cypress's `04b4:8613`, which the KORE 2 is when plugged in with JP2's cap off (`../docs/FIRMWARE_NOTES.md` 10.26). It refuses when more than one is on the bus, since those IDs are any blank FX2's. On such a handle the 8051, held in reset since power-up over RAM with no firmware in it, is released only at the end of a verified load: a peek or a failed RAM test leaves it held. 0.13.0: `k2_fx2_list` lists every KORE 2 on the bus without opening any (`17cc:4712`, and `1209:0001` with fw-B's bcdDevice), and `k2_fx2_open_at` opens the one at a bus and address the list gave, if it is still there with the same IDs; the loader `kore2-midi` (`../firmware/loader`) and the bench's loader check use them.
- `include/kore2_midi.h`, `src/kore2_umidi.c`, `src/kore2_midi.c` (0.7.0): the host side of fw-B (`../firmware/`), the KORE 2 as a USB-MIDI class device on `1209:0001`. `kore2_umidi.c` is pure: `k2m_pack` turns whole MIDI messages into 4-byte USB-MIDI events for a cable (running status, SysEx in 3-byte chunks, real-time bytes anywhere) and refuses what is not whole messages; `k2m_unpack` gives an event's bytes back. `kore2_midi.c` uses libusb: `k2m_open` finds the device (only with fw-B's bcdDevice `b0.nn`), reports whether a driver of the OS held each interface, detaches it from both, and claims the MIDIStreaming interface; `k2m_send` and `k2m_recv` move events on EP2 OUT and EP6 IN; `k2m_close` asks the OS to bind its driver again. `k2_fx2_driver_active` (in `kore2_fx2.h`) asks the same question without taking anything. It is the firmware bench's way to the device. A program that only wants MIDI from the KORE 2 should use the OS's MIDI API: that is the point of a class device, and on Windows libusb cannot open a device the class driver holds. Tested against kore2view's fake device, and on the unit on 2026-11-11 through the bench's B1 run: the driver showed on both interfaces, the detach and both ports worked (whether the attach at close brings the driver back was not shown, `../firmware/MILESTONES.md`).
- `src/kore2_map.c` (0.9.0, declared in `kore2_midi.h`): fw-B's map, the MIDI message each control sends on the Controls port from B2 on (the table is in the header: knobs relative CC 16..23, touches CC 24..31, the wheel CC 15, the 22 buttons CC 102..119 and 85..88 (notes 36..57 until 0.11.0), the rear jacks CC 64, 66, 11, 4; channel 1). `k2m_map_event` turns one USB-MIDI event into the `k2_event` the same control gives under the stock firmware, so a program written against `k2_state_feed` reads fw-B with the same code; `k2m_map_make` is the inverse. Pure. The firmware holds the same numbers (`../firmware/common/map.c`), and `../firmware/tests/test_panel.c` fails if the two differ. kore2view's live view reads fw-B through it. 0.11.0: the buttons as CCs, and B3's LEDs: `k2m_led_cc` (the CC that sets each LED, the CC of the LED's own control, 89 for the backlight), `k2m_cc_led`, and `k2m_led_make` (an LED's brightness 0..63 as that CC); `tests/test_map.c` derives the table again from `kore2.h`'s LED tables. 0.12.0: B4's display SysEx, `k2m_lcd_pixels` (a page's columns, packed 7 into 8), `k2m_lcd_text`, `k2m_lcd_cmd` (clear, contrast, back to the firmware's view, the LEDs back to the panel).
- `tools/kore2ctl.c`: tiny CLI: `info`, `events`, `led`, `backlight`.
- `tests/test_ihex.c`: Intel HEX parser tests (good file, every rejection, and the real `../firmware/build/b4.ihx` if built).
- `tests/test_c2.c`: the boot-image parser (29 checks): an image shaped like the KORE 2's, and every refusal (no `C2`, no last record, a last record that is not CPUCS = 00, a record outside RAM or cut off, an address loaded twice).
- `tests/test_map.c`: fw-B's map (88 checks): the table once more by the names printed on the panel, the decode of each kind of control, and what is not a control's message.
- `tests/test_umidi.c`: the event packing (99 checks): every kind of message, running status, SysEx ends of each length, what is refused, the room given, and 60 KB of random messages packed and unpacked back to the same bytes.
- `tests/test_proto.c`: unit tests for the pure layer. They use values measured on the real unit where we have them (device-info reply, `tests/data/` captures) and synthetic data elsewhere.

## Build and test

    make test          # pure layer only, no libusb, no device
    make               # libkore2.a and kore2ctl (needs libusb headers)

Debian: `sudo apt install build-essential pkg-config libusb-1.0-0-dev`. Fedora: `sudo dnf install gcc make pkgconf-pkg-config libusb1-devel`.

## What it deliberately does not do

The driver for NI's firmware (`kore2_usb.c` and the pure layer) does no firmware upload, no `0xA0`, no raw I2C, no EEPROM access, and no PSoC writes other than the LED and config packets NI's own driver sends. Firmware loading lives apart, in `kore2_fx2.c`, which writes RAM and CPUCS only and is called only by the bench, the loader and `../tools/kore2_load`.

## Known gaps

MIDI in/out (commands `06`/`07`) is not implemented. Analog items are raw 12-bit values with no calibration or switch/pedal logic. LED brightness is linear. Steps per physical knob turn are open: the slow clockwise turn gave about 750 steps, not the 400 the NI constants suggest (open question C1). Clockwise is positive, and the touch bit to knob mapping and the button debounce come from the first real captures (`../docs/FIRMWARE_NOTES.md` 10.6).

## Input events and debounce

`k2_state_feed_at(state, now_ms, report, n, out, max)` decodes one report. Button presses are reported at once; a release is held back `debounce_ms` (default 20) and dropped if the button comes back, because one real press chattered three times in 260 ms. Call `k2_state_poll` after `k2_state_wait_ms` milliseconds without a report so a due release is not delayed until the next IO heartbeat (about 1 s). `k2_state_feed` (no clock) is the undebounced variant. Touch events carry the knob index (0..7), not the raw bit.

`tests/data/` holds trimmed real captures (idle, wheel, touch, buttons, one knob) that `make test` replays.

## Recording raw reports (for the knob and button questions)

`kore2ctl record <file> [seconds]` writes one line per EP1 IN packet, `<ms> <hex bytes>`, so a session can be sent back and decoded offline with `kore2ctl replay <file>` (no device needed). Suggested captures, each in its own file (the first line of each is just a comment):

    sudo ./kore2ctl --detach record idle.txt 60        # hands off everything
    sudo ./kore2ctl --detach record knob1.txt 30       # knob 1 (top-left): one slow full turn, then one fast turn back
    # ... the same for knobs 2..8, then:
    sudo ./kore2ctl --detach record buttons.txt 60     # press each button once, in panel order, say the order
    sudo ./kore2ctl --detach record wheel.txt 30       # scrollwheel: 10 clicks right, 10 clicks left
    sudo ./kore2ctl --detach record touch.txt 40       # touch each knob top in turn, 1 then 2 ... 8

`record` enables reports with AUTO_MSG (`0b ff 02 05`, what NI's driver sends); it writes nothing else.
Build for a friend: `./package.sh` makes `../kore2-libkore2-<version>.tar.gz`.
