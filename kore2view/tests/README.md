# kore2view's firmware bench against a fake KORE 2

`make -C kore2view -j8 bench` runs the bench's checks (`src/fw.c`) for `fw/build/m2.ihx` to `m6.ihx` and for `eedump.ihx` with no device. The runs take about a minute in all, side by side, in real time. Each run prints its checklist and must end as expected. Every check must PASS, except in the two negative scenarios:
- `bench-m5-stop`: the person answers STOP, so the three questions must FAIL.
- `bench-m6-nocable`: no MIDI cable, so M6's loop must be skipped.

`bench-ee` runs the EE image (the U101 dump) against the fake's EEPROM: a 24C64 at `0x51` holding a made-up `C2` image with a serial that is no unit's. `fake_dev.c` runs `eedump_run()` as the image's boot and recognises the image by its id string, since it has no USB descriptor; the dump file it saves lands in `build/`.

The output and the whole bench log, as SAVE LOG writes it, are in `kore2view/build/bench-*.out` and `*.log`. To run one: `make -C kore2view bench-m6`.

What runs:
- **`bench.c`** is the app without its window. It uses the same worker (`src/fw.c`), live view (`src/source.c`) and event state (`src/ui.c`). A scripted person replaces the tester and answers from what the model shows, not blindly:
  - **LED walk:** PLAY only if every LED the screen named was the one lit.
  - **Splash:** PLAY only if the display is on, the backlight is up, and the picture has pixels and moves.
  - **Host picture:** PLAY only if the display holds it byte for byte.
  - **Controls:** the person presses a button, touches and turns a knob, and turns the wheel, once the live view has the clone.
  - **Replug:** the person replugs, and presses a button on stock.
- **`fake_usb.c`** replaces libusb, with exactly the 14 calls libkore2 and kore2view make. One handle at a time may claim interface 0, as the kernel enforces.
- **`fake_dev.c`** is the device. `fake_dev.h` describes it.
  - **FX2 core:** `0xA0` and CPUCS are handled in "hardware", even with the 8051 held. A release starts whatever image RAM holds, recognised by the bcdDevice in the device descriptor in RAM.
  - **USB:** EP0 and EP1 go through the registers `fw/common` polls, and the host's enumeration runs on each new address.
  - **Panel PSoCs:** I2C blocks, with heartbeats as measured on stock and an edge for every change.
  - **LCD:** an ST7565-class controller, 132 columns, the visible 128 from column 4.
  - **MIDI:** the UART, with or without a cable from OUT to IN.
  - **U101:** a 24C64 at `0x51`, read-only, for the EE image (`i2c_read` at its address and `i2c_read_at`).
  - **Timer 0:** runs from the clock.
  - **Firmware:** `fw/common` itself, compiled with gcc (`FX2_HOST_TEST`):
    - **The clone** is the milestone under test.
    - **Stock** is `fw/common` at M6 level with bcdDevice `0x0008`, renamed `stock_*` (Makefile) so both copies link into one program.
    - **On every restart**, each copy's zero-initialised globals are cleared, as SDCC's startup clears RAM below the debug block. The debug block itself lives in the mock RAM at `0x3E00` (`fw/common/debug.c`, host build only), where the bench's peek finds it.

What it does not tell you:
- **Stock's fidelity.** Stock here is what `fw/common` copied from v8, so "= stock" checks compare the clone with the code it came from. Only the unit says whether that is v8.
- **The real hardware's behaviour.** Timing, the USB core's corner cases and the SDCC build are untested here; `make -C fw sim` and the unit cover those.

What it does tell you is whether the bench's own logic works from start to finish: the check list, the questions, the replug watch, and every peek decoder against a debug block of the right layout. It caught the 17-check overflow in `1f7315a`'s parent: built from `fa488ab`'s `fw.c`, `bench_m6` dies with SIGSEGV.
