# kore2view

An SDL3 desktop app that draws the KORE 2 front and rear plate and lights up the control you operate, so the IO-bit → button mapping in `libkore2` can be checked by eye. Press a physical button: the widget that lights is the one our mapping says it is. If it's the wrong widget, the mapping (or the layout) is wrong.

It is also the bench for the replacement firmware: a column on the right loads a RAM image into the device and runs that image's checks (see "Firmware bench" below).

Status: the mapping checks out on the live device, under NI's firmware and under fw-B; it was first developed against recorded captures (`captures/*.txt`).

## Build

```
# Fedora
sudo dnf install gcc make SDL3-devel libusb1-devel
# Debian
sudo apt install gcc make pkg-config libsdl3-dev libusb-1.0-0-dev     # SDL3 >= 3.2

make            # also builds ../libkore2/libkore2.a
```

Build on the machine you run it on: the binary links SDL3 and libusb dynamically, so a binary built on one distribution is not expected to load on another (`libSDL3.so.0: cannot open shared object file`). The runtime package is `libsdl3-0` (pulled in by `libsdl3-dev`); there is no package called `libsdl3`. Releases that do not package SDL3 at all (check `apt-cache policy libsdl3-dev`) need SDL3 built from source (`release-3.2.x` from github.com/libsdl-org/SDL, `cmake`, `sudo cmake --install`, `sudo ldconfig`); the Makefile finds it through pkg-config under `/usr/local`.

Text uses SDL3's built-in debug font (`SDL_RenderDebugText`), so there is no SDL_ttf or font-file dependency.

## Run

```
./kore2view                       # live device 17cc:4712
./kore2view --detach              # live, detaching snd-usb-caiaq first (Linux)
./kore2view --replay ../captures/buttons.txt [--speed 4]   # no device needed
./kore2view --ids                 # show raw IO bit / knob / analog ids on every widget (key I toggles)
./kore2view --fw-dir DIR          # where the firmware dropdown looks for *.ihx (default ../tools/fx2/build, then ../firmware/build)
./kore2view --backup FILE         # the U101 backup SM and RESCUE load from (or a directory; default: the newest u101-*.bin here)
```

Keys: `Esc`/`Q` quit, `R` clear the "seen" ticks, `I` toggle raw ids.

Live mode needs USB permission. If the header says "not found or no permission", add a udev rule and replug:

```
# /etc/udev/rules.d/70-kore2.rules
SUBSYSTEM=="usb", ATTR{idVendor}=="17cc", ATTR{idProduct}=="4712", MODE="0660", TAG+="uaccess"
```

## Firmware bench (live mode)

The right-hand column loads a firmware image into the KORE 2's **RAM only** and checks it. A replug always brings NI's firmware back from the EEPROM.

1. Pick an entry in the dropdown. It lists the `*.ihx` files in `../tools/fx2/build` (EE and SM, `make -C ../tools/fx2`) and then those in `../firmware/build` (fw-B, `make -C ../firmware`); both need SDCC. `--fw-dir` gives one other directory instead. After them come **LOADER** and **RESCUE**, which load no file of the list. Opening the list rescans it.
2. Click **LOAD**, then **CONFIRM LOAD** within 4 seconds. In one hold of the 8051 it runs the RAM write test (256 bytes at `0x3E00`: pattern, read back, restore, verify), and only if that passed clears all 16 KB, writes the image, reads all 16 KB back and releases. If the write test fails, NI's firmware keeps running. An image is loaded only through NI's firmware: if the device already runs one of ours, the bench asks for a replug first.
3. The image's checks run, and the header asks the person for anything only they can do (keep off the panel, answer a question with PLAY or STOP on the KORE 2, try the controls, replug).
4. Most entries end with **Replug: stock is back**: unplug, plug back in, press a button. It passes on input from a device that reports NI's `bcdDevice` after the device left the bus. This needs the live view, so use `--detach` (or no kernel driver).

**b4.ihx** (fw-B, `../firmware`: the KORE 2 as a USB-MIDI class device on `1209:0001`, bcdDevice `b0.04`), fifteen checks. Plug a MIDI cable from the KORE 2's MIDI OUT to its own MIDI IN first; without it the two loop checks are skipped. The live view is held off the device from the load to the end of the job, because it reads fw-B's MIDI itself and would take the interface the bench needs.
- **Comes back as USB-MIDI.** Within 10 s, `1209:0001` with the image's bcdDevice on a new address.
- **Descriptors = the image's.** The device, configuration, other-speed and string descriptors are the bytes in the image (the strings as the ASCII the firmware widens). The note gives the packet size: 512 means high speed.
- **OS MIDI driver bound.** Within 3 s a driver of the OS holds both interfaces (on Linux `snd-usb-audio`). The bench then takes the MIDI interface from it (libkore2's `k2m_open`; no other MIDI program sees the KORE 2 meanwhile).
- **Controls port: at rest.** A note on and off to port 1, which must not come back (fw-B does not echo), then 3 s with the header asking for hands off: no event may come. Every event that does is logged and named by libkore2's map; only non-control messages count as echo.
- **Port 2 loop: note, SysEx** and **long SysEx.** Through the cable: a note on and off, a SysEx with the development ID `7D`, then 2,003 bytes of SysEx, each compared byte for byte.
- **Peek: K2B4, LEDs, display.** After giving the interface back and waiting 1 s, the debug block (`../firmware/common/debug.h`, panel.h, leds.h, screen.h): the events and bytes each way equal the bench's; no DIN byte dropped, stray, cut or framing error; no I2C read failed; the encoder block read at least twice; no LED write failed, the touch config acknowledged, the start-up sweep over after 137 passes; every CC of the LED walk taken as an LED; the display's init done and its view drawn. The log names every counter.
- **Restarts after the peek.** The peek's release restarts the image, which must enumerate again.
- **LEDs: panel = screen.** Sent before the peek, during the MIDI session: every LED dark, then each alone at 63 for 0.6 s while the screen marks its control, then all 32. The firmware keeps host-set LEDs until it restarts, so the walk comes before the peek, and the question after the restart.
- **Display: host picture.** A test card (a frame, a square in each corner, a circle, an arrow) sent as eight SysExes (`k2m_lcd_pixels`), drawn on screen too: PLAY if the display matches.
- **Display: last control.** `F0 7D 4B 32 05 F7` gives the display back; the person presses S1, and answers PLAY if the display shows S1 in big letters.
- **Controls send MIDI.** The live view takes the device and reads its MIDI through libkore2's map; the header asks for a button, a touch, a knob and the wheel. **Whether each control lights its own widget is for the person to judge.**

**eedump.ihx** (EE, `../tools/fx2/eedump`: the U101 EEPROM read into RAM), nine checks. The panel goes dark: the image has no USB code. After 3 s the bench reads the 8 KB buffer and the status block in one hold, checks the chip, the checksum and the boot header, dumps again 3 s later and compares, and saves `u101-<date>-<time>.bin` next to the app. **That file holds the unit's serial number: keep it private.** `../tools/fx2/README.md` lists what the image puts on the I2C bus and why it cannot write the part.

**safemode.ihx** (SM, `../tools/fx2/safemode`), nine checks. The image hands USB back to the chip, so the FX2 core presents its own device. The bench finds it on the same USB port (its IDs are not ours), peeks through it, waits for it again after the peek's restart, reads the newest `u101-*.bin` next to the app (or `--backup`), loads NI's firmware from that backup into RAM through the core's device, and asks for a button once it runs. With no backup file the last three checks are skipped.

**RESCUE (JP2 cap off)**, always the last entry, loads no file. Plugged in with JP2's cap off, the KORE 2 does not see its boot EEPROM and is the FX2's bare device, Cypress's `04b4:8613` (`../docs/FIRMWARE_NOTES.md` 10.26). Run it with sudo, unless a udev rule covers those IDs too. Checks:
- **Bare chip: 04b4:8613.** Exactly one such device on the bus (libkore2's `k2_fx2_open_bare` refuses two). Its descriptors and 16 bytes of its RAM are logged; the 8051 is released only after a verified load, since it powers up in reset over RAM that holds no firmware.
- **Backup file**, as SM's; **RAM write test**; **Load v8 from the backup** through the bare chip. A failure leaves the 8051 in reset; the log says to put the cap back and replug.
- **v8 on the bus: 17cc:4712** on the same port with the backup's bcdDevice.
- **Panel answers: PLAY.** PLAY alone down, then up, within 60 s. Any input is not enough: NI's firmware sends its report whatever its I2C read returned, so a panel cut off from the bus still gives stale input.
- **Cap on, replug: stock.** The person unplugs, puts the cap back, plugs in and presses a button.

**LOADER (b4.ihx)** sits just before RESCUE whenever `../firmware/build` has an image, and is named after it. It checks `kore2-midi` (`../firmware/loader`): the bench loads nothing, and the installed loader must load fw-B at each plug-in. Install the loader first (`../firmware/loader/README.md`). Checks: **Unplug, plug in**; **Loads by itself** (fw-B with the image's bcdDevice within 15 s; the note says whether NI's firmware stayed or another image runs); **OS MIDI driver bound**; **RAM = the image** (a peek of the code range against the file, byte for byte: a difference means the installed loader holds another build); **Restarts after the peek**; **Plug in again: loads**; **Controls send MIDI**. There is no "stock is back" check, since with the loader installed stock never stays; for the same reason, remove the loader (`install-linux.sh --uninstall`) before running the other entries.

**PEEK 0x3E00** holds the 8051, reads 288 bytes (fw-B's whole debug block; EE's status block is the first 56, SM's the first 20; the panel shows the first 16) and releases. It restarts whatever runs, NI's firmware included. The log decodes the block by its magic (`K2B4`, `K2EE`, `K2SM`).

The column shows only the newest log lines. **SAVE LOG** writes the whole session to `kore2view-log-<date>-<time>.txt` next to the app (or the current directory if that is not writable): the device state, the checklist as it stands, and every log line since the app started, with the time of each. Every log line is also printed to the terminal with a `fw:` prefix.

What it writes: FX2 RAM below `0x4000` and CPUCS = 0/1, through the `0xA0` request; for SM and RESCUE a second RAM image (NI's firmware from the backup file) through the core's own or the bare device; for fw-B, MIDI on EP2 OUT (the note, the SysExes, the LED walk's CCs and the test card; without the loop cable the port 2 messages reach whatever is plugged into MIDI OUT, hence the note off and the development ID). Never the EEPROM: the EE image *reads* U101 and links nothing that writes, and the bench only peeks the result out of RAM. The code is `libkore2/src/kore2_fx2.c`, the same file `tools/kore2_load` uses. If RAM cannot be verified, the 8051 is left held and the header turns red: unplug and replug. Until the device has been replugged, LOAD and PEEK refuse to touch it (a replug changes its USB address, which is how this is detected). Apart from this column, kore2view only reads (and sends the AUTO_MSG enable to NI's firmware at connect).

## The bench in a terminal: kore2bench

`kore2bench` (built with `make`) runs the same jobs and checks as the column above, with no window. Naming the image stands for the second LOAD click.

```
./kore2bench --list                      # the images, plus the loader and rescue entries
./kore2bench b4                          # load b4.ihx into RAM and run its checks (b4.ihx works too)
./kore2bench --notify safemode           # also show each request to the person as a desktop notification
./kore2bench --backup ../u101-x.bin rescue   # the backup SM and RESCUE load NI's firmware from
./kore2bench --log FILE --timeout 10 b4  # where the log goes; stop after 10 minutes with checks still open
```

It prints, with seconds since the start: each check when its state changes (and a running check's note at most once a second), the device's state, every request to the person as a line starting with `>>>`, and the LCD picture the bench sends as ASCII art (two pixel rows a line, in a 130-column frame). A request is the prompt the window shows in its header, or, once the worker is idle and only waits for the person, the note of that check ("replug, then press a button"). `--notify` sends each request through `notify-send` as one desktop notification, replaced in place and kept until the next; the LCD question carries the picture as its image. The person answers on the KORE 2 itself, PLAY or STOP, and replugs when asked, as with the window. At the end it prints the checklist and saves the session log as SAVE LOG does (`kore2view-log-<date>-<time>.txt` next to the program, or `--log FILE`). Every log line is printed as it happens with the `fw:` prefix.

It detaches `snd-usb-caiaq` for the live view by itself (`--no-detach` leaves it bound). Exit code: 0 every check passed or was skipped, 1 a check failed, 3 stopped with checks open (the timeout, 20 minutes by default, or Ctrl-C), 2 a setup error. Ctrl-C saves the log and waits for a job in progress, so a load is never left half done.

## What the screen means

| Look | Meaning |
|---|---|
| Green button with glow | held down (IO bit set) |
| Cyan ring on a knob | its touch sensor is active |
| Amber ring / pointer moving | the knob (or wheel) is turning; pointer angle is cumulative |
| Small green dot | this control has fired at least once (coverage; `R` clears) |
| Red `NO WIDGET` in the log | the device reported an IO bit that no widget claims |

The header counts buttons seen out of the 22 that have a widget. IO bits 1 and 7 (the "lcd backlight" and spacer bits) have no widget on purpose. The event log shows the raw bit next to the widget name it resolved to, which is the line to read when something lights up wrongly.

## What is known and what is inferred

Positions come from the product photos `front.jpg` and `back.jpg` in `reference/` (untracked, like the other photos), so the arrangement and printed names are real: 4+4 softkeys around a 4x2 knob grid, LCD, arrow cross, Control/Sound/F1/F2/Enter/Esc round the wheel, Stop/Play/Rec, a speaker button; rear FS 1-2, PEDAL 1-2, USB, MIDI IN/OUT. Coordinates are stored as photo pixels in `src/layout.c`.

**Which IO bit sits under which printed name is what this tool tests**, and part of it is inference (listed in the comment at the top of `layout.c`). The one to watch: **F1 = bit 4 and F2 = bit 0**. `FIRMWARE_NOTES.md` calls them View and Menu (Linux driver comments), but the recorded press order for byte 0 (`2 6 4 0 3 5`) reads Control, Sound, F1, F2, Enter, Esc in the device's reading order only with that assignment. The speaker button as Listen (bit 12) and the top/bottom softkey order (bits 19 18 17 16, then 20..23) are also inferred. If a wrong widget lights, change one row in `front_raw[]`.

Other approximations: the rear plate shows the jacks only in their order (the photo is scaled, not traced); footswitch 1/2 and pedal 1/2 show the raw analog value, and a footswitch lights when it moves more than 25 % of full scale from its first reading, imitating NI's polarity learning. Knob pointers assume libkore2's 400 steps per turn and the wheel assumes 24 clicks per turn; both are cosmetic (`FIRMWARE_NOTES.md` 10.6 lists steps per turn as open).

## Layout of the code

`source.c` runs one thread (live USB or file replay) and fills a queue; live, it reads NI's firmware's caiaq reports, or, when fw-B is on the bus instead, its USB-MIDI events turned into the same events by libkore2's map (it takes the MIDI interface from the OS's driver while it runs, and hands it back); `ui.c` turns events into state and log lines; `layout.c` is the widget table; `draw.c` renders; `main.c` is the SDL loop. `fw.c` lists the images and runs load/peek jobs and their checks on a worker thread; `fwpanel.c` draws the firmware column and handles its clicks. `cli.c` is the bench's loop without the window (feed the live view's events to the worker, print what changes, notify), shared by `kore2bench.c` and the fake-device harness. Replay drives libkore2's debounce with a file-time clock, so releases behave as they did live. `x11guard.c` ignores XInput's BadDevice error, which X11 raises when `snd-usb-caiaq`'s input device disappears under the app (notes 10.11).

`make -j10 bench` runs the firmware bench's checks for every entry with no device, against a fake libusb whose KORE 2 runs our firmware code under gcc, with a scripted person answering from what the fake's LEDs and LCD show (`tests/README.md`). Run it after any change to `fw.c`: a crash of the bench on the unit (17 checks in a 16-entry table) is the kind of fault it is there to catch.

`--screenshot OUT.bmp [--after SECONDS]` saves one frame and exits; with `SDL_VIDEO_DRIVER=offscreen` it runs without a window, which is how the replay checks above were done.
