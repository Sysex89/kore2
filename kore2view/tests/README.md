# kore2view's firmware bench against a fake KORE 2

`make -C kore2view -j10 bench` builds the images and runs the bench's checks (`src/fw.c`) for every dropdown entry with no device: fw-B's `b4.ihx`, the loader entry, the tool images `eedump.ihx` and `safemode.ihx`, and the rescue entry. That is seventeen runs, about a minute in all, side by side, in real time. Each run prints its checklist and must end as expected. Every check must PASS, except in the negative runs:
- `bench-b4-stop`: the person answers STOP, so the three questions must FAIL.
- `bench-b4-nocable`: no MIDI cable, so the two port 2 loop checks must be skipped; the controls check must still pass.
- `bench-b4-fidget`: the person presses a button while the bench asks for hands off, so "Controls port: at rest" must FAIL, and the peek must still find the firmware's event count equal to what the bench read.
- `bench-b4-fidget-early`: the same press 100 ms in, while the bench still waits for an echo of its note: it must be named a control's event, not taken for echo.
- `bench-b4-nodriver`: an OS with no MIDI class driver, so "OS MIDI driver bound" must FAIL and the rest still pass.
- `bench-loader-none`: no loader runs, so "Loads by itself" must FAIL and the rest be skipped.
- `bench-loader-stale`: the loader's image differs from `b4.ihx` in one byte, so "RAM = the image" must FAIL.
- `bench-sm-nobackup`: no backup of U101 to load from, so SM's three rescue checks must be skipped.
- `bench-rescue-buscap`: JP2's cap carries the I2C bus's pull-up, so with it off the PSoCs do not answer and "Panel answers: PLAY" must FAIL.
- `bench-rescue-nobackup`: no backup, so everything after "Bare chip" must be skipped.

The output and the whole bench log, as SAVE LOG writes it, are in `kore2view/build/bench-*.out` and `*.log`. To run one: `make -C kore2view bench-b4`.

`bench-cli` runs `kore2bench` itself (`src/kore2bench.c`, unchanged) linked against the fake by `tests/kb_fake.c`, which starts the fake before `main`, with EE's image and no person: it must stop at its timeout with exit code 3, every check but the replug passed, the checklist printed and the log saved. The other runs go through kore2bench's loop too: `bench.c` calls `cli_loop` (`src/cli.c`) with the scripted person as its hook, so their output has kore2bench's report in it (check changes, `>>>` requests, the LCD picture).

## The runs

**`bench-b4`** and its variants run fw-B. The fake's image is then `firmware/common` and `firmware/full/b4.c` under gcc, on `1209:0001`. It reads the fake's PSoCs, with `fake_dev.c` as the I2C bus (so `firmware/common/i2c.c` itself is `firmware/tests/test_panel.c`'s to test), and drives the fake's LCD. The scripted person keeps off the panel while asked, answers the LED walk, the test card and the view, then presses a button, touches and turns knob 1 and turns the wheel once the live view has the device over MIDI. The model adds:
- **EP2 OUT and EP6 IN**, double-buffered as the FX2 core does it, through the hooks `firmware/common/fx2regs.h` names. A host packet waits while both of EP2's buffers are full.
- **The UART in real time.** A byte takes 320 µs on the wire, then TI is raised, and with the cable the byte arrives at MIDI IN with its stop bit. So the 2,003-byte SysEx takes about 0.7 s, and the send ring's backpressure and the receive ring fill as on the unit.
- **The OS's MIDI class driver.** It binds 300 ms after each enumeration, holds both interfaces as `snd-usb-audio` does, and reads every IN packet while it holds the MIDIStreaming one. The run fails if the driver read any packet, which is what would happen to a bench that talked without detaching it. Detach and attach follow Linux as far as it is known here: detaching interface 0 leaves interface 1 claimed, an attach probes from interface 0, and nothing binds interface 1 alone.
- **The encoder PSoC** holds INT1 until a read arms it and starts unarmed, as fw-B on the unit found it; the firmware's encoder poll is what reads it.

This model caught a bug in the bench's first version before it reached the unit: it read the device only between sends, the device's receive ring filled during the long SysEx, and 325 bytes were lost. The bench now reads on a thread of its own.

**`bench-loader`** runs the loader entry (`bench_b4 --autoload`). The bench loads nothing: a thread of the bench program runs `firmware/loader/autoload.c`, the core of `kore2-midi`, against the fake with `b4.ihx`, polled as the installed program polls it. It loads the fake as soon as the bench starts, as an installed loader would when the KORE 2 is already plugged in. The person replugs at each prompt, and works the controls at the end. The run also fails if the loader counted a failed load. In the fake a load takes milliseconds, so the bench often sees fw-B and never NI's firmware ("at once (stock not seen)"); on the unit a load takes 0.4 s. This run caught a race: after the second plug-in a first version handed the device to the live view before the OS's driver had bound, the driver bound after the live view's detach, and it took the controls' packets. The job now waits for the driver after each plug-in.

**`bench-ee`** runs the EE image (the U101 dump) against the fake's EEPROM: a 24C64 at `0x51` holding a made-up `C2` image with a serial that is no unit's. `fake_dev.c` runs `eedump_run()` as the image's boot and recognises the image by its id string, since it has no USB descriptor; the dump file it saves lands in `build/`.

**`bench-sm`** runs the safe-mode test (`tools/fx2/safemode`). The fake's core then answers for itself while RENUM is clear: a vendor-class device with no strings, whose IDs are U101's header's (`0000:0000`, as on the units) or, in `bench-sm-cypress`, Cypress's `04b4:8613`, which the bench must take as well. A release of the 8051 keeps RENUM, as the chip does. The bench program writes the fake's U101 to a directory of the run's own as the newest of two `u101-*.bin` files (the older one is no boot image), and the worker must pick it, load it through the core's device, and see it run as stock: the fake's U101 image carries v8's device descriptor, so that loaded into RAM it is the stock firmware to the fake.

**`bench-rescue`** runs the dropdown's rescue entry with the SM build (`bench_sm --rescue`). The fake is plugged in with JP2's cap off (`fdev_jumper`): the core does not see U101 and presents the bare device, Cypress's `04b4:8613`, at once, its 8051 held in reset over RAM filled with junk. A release of that junk makes the fake complain ("RAM holds no KORE 2 device descriptor"), and a rescue run counts any complaint as a failure. So the run fails if libkore2 ever releases a bare chip before a verified load. The person presses PLAY alone when asked, and at the replug puts the cap back on first. With `--bus-needs-cap` every I2C transfer fails while the cap is off. Stock then still sends its reports with stale bytes, as v8 does, which is why the panel check asks for PLAY alone and not for any input: a first version that took any input passed this run, which it must not.

## What runs

- **`bench.c`** is the app without its window. It uses the same worker (`src/fw.c`), live view (`src/source.c`) and event state (`src/ui.c`). A scripted person replaces the human and answers from what the model shows, not blindly:
  - **LED walk:** PLAY only if every LED the screen named was the one lit.
  - **Host picture:** PLAY only if the display holds it byte for byte.
  - **The view:** after pressing S1, PLAY only if the display reads `S1` in the firmware's own font.
  - **Controls:** the person presses a button, touches and turns a knob, and turns the wheel, once the live view has the image.
  - **Replug:** the person replugs, and presses a button on stock.
- **`fake_usb.c`** replaces libusb, with exactly the calls libkore2 and kore2view make, the device list and port path among them (the one device sits on bus 2, port 3). One handle at a time may claim an interface, as the kernel enforces, and fw-B's MIDI endpoints are refused to a handle that has not claimed their interface.
- **`fake_dev.c`** is the device. `fake_dev.h` describes it.
  - **FX2 core:** `0xA0` and CPUCS are handled in "hardware", even with the 8051 held. A release starts whatever image RAM holds, recognised by the device descriptor in RAM (or EE's and SM's id strings).
  - **USB:** EP0 and EP1 go through the registers the firmware polls, and the host's enumeration runs on each new address.
  - **Panel PSoCs:** I2C blocks, with heartbeats as measured on stock and an edge for every change; the LED PSoCs keep what is written to them.
  - **LCD:** an ST7565-class controller, 132 columns, the visible 128 from column 4.
  - **MIDI:** the UART, with or without a cable from OUT to IN.
  - **U101:** a 24C64 at `0x51`, read-only, for the EE image.
  - **Timer 0:** runs from the clock.
  - **Firmware**, compiled with gcc (`FX2_HOST_TEST`):
    - **Stock** is `tools/fx2/common`, fw-A's clean-room copy of NI's v8 at its last milestone, with bcdDevice `0x0008`, renamed `stock_*` (Makefile) so it links into one program with the image under test.
    - **The image** is EE, SM or fw-B, one per bench program.
    - **On every restart**, each copy's zero-initialised globals are cleared, as SDCC's start-up clears RAM below the debug block. The debug block lives in the mock RAM at `0x3E00`, where the bench's peek finds it.

## What it does not tell you

- **Stock's fidelity.** Stock here is what fw-A copied from v8; only the unit says whether that is v8.
- **The real hardware's behaviour.** Timing, the USB core's corner cases and the SDCC build are untested here; `make -C firmware sim`, `make -C tools/fx2 sim` and the unit cover those.
- **The real OS's class driver.** How `snd-usb-audio` answers a detach and an attach is modelled from reading; whether the attach at close brings the driver back has not been seen on the unit.

What it does tell you is whether the bench's own logic works from start to finish: the check list, the questions, the replug watch, and every peek decoder against a debug block of the right layout. It once caught a bench that put 17 checks into a 16-entry table, which crashed on the unit.
