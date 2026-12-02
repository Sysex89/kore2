# kore2view

An SDL3 desktop app that draws the KORE 2 front and rear plate and lights up the control you operate, so the IO-bit → button mapping in `libkore2` can be checked by eye. Press a physical button: the widget that lights is the one our mapping says it is. If it's the wrong widget, the mapping (or the layout) is wrong.

It is also the bench for the replacement firmware: a column on the right loads a RAM image into the device and runs that image's checks (see "Firmware bench" below).

Status: developed against recorded captures (`captures/*.txt`, headless). The user has since run it on the live device and reports the mapping checks out; no per-bit log was kept.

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
./kore2view --fw-dir DIR          # where the firmware dropdown looks for *.ihx (default ../fw/build, then ../midi/build)
./kore2view --backup FILE         # the U101 backup SM and RESCUE load from (or a directory; default: the newest u101-*.bin here)
```

Keys: `Esc`/`Q` quit, `R` clear the "seen" ticks, `I` toggle raw ids.

Live mode needs USB permission. If the header says "not found or no permission", add a udev rule and replug:

```
# /etc/udev/rules.d/70-kore2.rules
SUBSYSTEM=="usb", ATTR{idVendor}=="17cc", ATTR{idProduct}=="4712", MODE="0660", TAG+="uaccess"
```

## Firmware bench (live mode)

The right-hand column loads a firmware image into the KORE 2's **RAM only** and checks it. A replug always brings the stock firmware back from the EEPROM.

1. Pick an image in the dropdown. It lists the `*.ihx` files in `../fw/build` (fw-A; build them with `make -C ../fw`, which needs SDCC, or copy a ready `m0.ihx` there) and then those in `../midi/build` (fw-B, `make -C ../midi`); `--fw-dir` gives one other directory instead. Opening the list rescans them.
2. Click **LOAD**, then **CONFIRM LOAD** within 4 seconds. In one hold of the 8051 it runs the RAM write test (256 bytes at `0x3E00`: pattern, read back, restore, verify), and only if that passed clears all 16 KB, writes the image, reads all 16 KB back and releases. If the write test fails, the stock firmware keeps running.
3. For **M0** (`fw/m0`), the checks then run by themselves: after 1 s a peek must show `K2M0`, boots 1 and a counter above 0; after another second, boots 2 and a larger counter. The counter's rate is printed too (a clock reading: M0 inherits the stock clock, and about 93,800 counts/s means 24 MHz, `docs/FIRMWARE_NOTES.md` 10.8).
   For **M1** (`fw/m1`), the bench reads stock's descriptors before the load (and refuses if the device already reports the clone's `bcdDevice`: replug first). After the load it waits up to 10 s for the device to come back on a new USB address with the clone's `bcdDevice` (`a0.01`, taken from the image), reads the same descriptors from the clone and compares them: device = stock except `bcdDevice`; config and qualifier identical; other-speed = stock except 64-byte packets; strings 1 to 4 identical, serial present. Then a peek must show `K2M1` and that the host configured the device, and the log lists the SETUP packets M1 saw. The serial string itself is never logged. While M1 runs the view may say connected but shows no input: M1 has no EP1 yet.
   For **M2** (`fw/m2`), the bench first pauses the live view (it holds the USB interface the bench needs) and plays a short EP1 script at the stock firmware: AUTO_MSG off, `01`, `05`, `09`, `0a`, `0d`, `0e`, `10`, `ff`, then `01` and `05` queued back to back. Every one of these is a no-op on stock v8 (`docs/FIRMWARE_NOTES.md` 10.10). Then it loads, waits for `a0.02`, runs M1's descriptor comparison as one check, plays the same script at the clone and compares every reply with stock's byte for byte, sends 20 `01`s back to back, and peeks the debug block (`K2M2`, the commands it counted). The live view resumes at the end; it shows no input, because M2 has no reports yet.

   For **M3** (`fw/m3`), the stock part adds the three input reads (`04`, `03`, `02` as commands, AUTO_MSG off) and 5 s of listening with AUTO_MSG `01 0a 05`, counting the reports by kind. The clone gets the same after the load. `04` must equal stock's (the panel is untouched), `03` and `02` must have stock's shape (the encoder bytes drift), and the `04`/`03` counts at rest must be within a quarter of stock's. The peek (`K2M3`) must show interrupts and no I2C errors. Then **Controls on the clone** waits for a button, a touch, a knob and the wheel from the clone, which it tells apart from stock by `bcdDevice` (libkore2's `k2_bcd_device`, through `source_bcd`). The replug check, for every image, now passes only on input from a device that reports a stock `bcdDevice`.

   For **M4** (`fw/m4`), stock and the clone also get `0c` with every LED off and NI's default `0f` (libkore2's `k2_cmd_config`), the two commands NI's service sends on every connect; each must echo one byte, as on stock. The peek (`K2M4`) must show the startup animation ended, the power-up config write acknowledged, no failed writes, and the clone's copy of the last `0c` and `0f` equal to what the bench sent. The peek restarts the clone, which plays the animation again. Then the **LED walk**: each of the 32 LEDs alone at 63 for 0.6 s, then all for 2 s. Meanwhile the screen marks in amber the control each LED belongs to (libkore2's ring, softkey and button tables; 25 = wheel ring, 30 = LCD backlight), and the header names it. The person then answers on the KORE 2: **PLAY** if every LED matched, **STOP** if not. The answer reaches the bench through the clone's own input reports. Then the controls and the replug, as for M3.

For **M5** (`fw/m5`), stock and the clone also get `08 00 00` (an LCD command with no bytes), which must echo one byte on both. The peek (`K2M5`) must also show that `08` as the clone's only one, a splash that had drawn frames before it ended it, the backlight write's status 0, and no splash drawing pass longer than 4.0 ms (the first M5 drew a whole frame in one pass, up to 26.9 ms, which held up EP1). After the LED walk the bench asks its question and two more, each answered with **PLAY** or **STOP** on the KORE 2: it lights the backlight and asks whether the display shows the firmware's splash (moving shapes and messages), then sends NI's LCD init and a test picture through libkore2 (`k2_lcd_init`, `k2_lcd_blit`), draws the same picture on screen where the display is, and asks whether the two match (a frame on the outermost pixels, a square of a different size in each corner). These questions wait in the worker, with the live view running so the answer comes in; the bench waits for PLAY/STOP to be let go before it takes the device again. Then the controls and the replug.

For **M6** (`fw/m6`), stock and the clone also get `06 00` (MIDI read, nothing waiting: `06 00 00` on both) and then `07 00 05 F0 7D 4B 32 F7` (a SysEx for manufacturer `7D`, non-commercial, which any instrument ignores; reply `07 00 05`). With a MIDI cable from the KORE 2's MIDI OUT to its own MIDI IN the five bytes come straight back as reports `06` while the bench reads the `07`'s reply; check **MIDI loop: OUT -> IN** passes if the clone's carry exactly those bytes, is skipped if nothing came back on either side (no cable), and fails otherwise. The peek (`K2M6`) must also show the clone's MIDI counters (5 bytes out, nothing dropped, no send given up, in = what came back) and its UART set up as stock's (`SCON0 50`, `T2CON 34`, reload `ffe8`, the UART interrupt on at high priority). The rest is M5's.

   For **EE** (`fw/eedump`, the U101 EEPROM read; not a clone step), there is no stock half and the panel goes dark as for M0, since the image has no USB code. After the load the bench waits 3 s for the image to read the part, then reads the 8 KB buffer and the status block in one hold. Checks: the status says done (`K2EE`, boots, I2C errors); which chip answered (expected `0x51`, two address bytes, an 8 KB part); the host's checksum of the buffer equals the image's; the boot header decodes (`C0` with VID/PID `17cc:4712`, or `C2` with its records walked to the one that writes `00` to CPUCS; a `C2` header's IDs are logged but not required, since a `C2` load does not use them and the tester's unit has `0000:0000` there; the log gives the offset of the serial string, never its bytes); a second dump 3 s later is byte for byte the same; the dump is saved as `u101-<date>-<time>.bin` next to the app (**it holds the unit's serial number: for the project owner only**); then the replug. `fw/MILESTONES.md` "EE" lists exactly what the image puts on the I2C bus and why it cannot write the part.

   For **SM** (`fw/safemode`, the safe-mode test; not a clone step), the image hands USB back to the chip: it leaves the bus, clears RENUM and reconnects, so the FX2 core presents its own built-in device. The panel goes dark. The device must be running stock when LOAD is clicked. Then:
   - **Chip's own USB device.** A vendor-class device must appear at a new address on the USB port the KORE 2 was on. The bench finds it by that port, since its IDs are the chip's or the boot EEPROM header's and not ours, and logs its descriptors. The note gives the IDs.
   - **Peek through it: K2SM.** A hold, read and release through that device must return the image's status block (`fw/safemode/safemode.h`): boots 1, reconnected, DISCON and RENUM clear. This shows the chip's device takes `0xA0`.
   - **Chip's device, again.** The peek restarted the image, so the same device must come back.
   - **Backup file.** The newest `u101-*.bin` next to the app (what `eedump.ihx`'s check saved), or the file or directory given with `--backup`, must parse as a `C2` boot image holding firmware for `17cc:4712`. Nothing of the file is logged but counts, sizes and the header: it holds the unit's serial. With no file, this and the next two checks are skipped.
   - **Load v8 from the backup.** That firmware is loaded into RAM through the chip's device, with the same RAM test, clear, write and 16 KB verify as any image.
   - **v8 runs: press a button.** It must come back on the same port as `17cc:4712` with the backup's bcdDevice, and the live view must see input from it. This is NI's firmware running from RAM, put there by us from the backup: a rescue, with nothing written.

   **RESCUE (JP2 cap off)** is the last entry of the dropdown, always there, and loads no image of ours. Plugged in with JP2's cap off, the KORE 2 does not see its boot EEPROM and is the FX2's bare device, Cypress's `04b4:8613` (`../docs/FIRMWARE_NOTES.md` 10.26). Run it with sudo, unless a udev rule covers those IDs too. Checks:
   - **Bare chip: 04b4:8613.** Exactly one such vendor-class device must be on the bus (libkore2's `k2_fx2_open_bare`: those are any blank FX2's IDs, so a second one is refused). Its descriptors, whether an OS driver holds it (Linux's `usbtest` does; the load needs no interface) and 16 bytes of its RAM at `0x0000` are logged. That read is the first contact, and it does not release the 8051: on a bare handle libkore2 releases it only after a verified load, since the chip powers up with its 8051 in reset over RAM that holds no firmware. If the KORE 2 shows up as `17cc:4712` instead, the note says the cap is still on.
   - **Backup file**, as SM's.
   - **RAM write test** and **Load v8 from the backup**: the backup's firmware into RAM through the bare chip, with the same test, clear, write and 16 KB verify as any image. A failure leaves the 8051 in reset; the log says to put the cap back and replug.
   - **v8 on the bus: 17cc:4712.** It must come back on the same port with the backup's bcdDevice.
   - **Panel answers: PLAY.** The live view must see PLAY go down with no other button held, then come back up, within 60 s. Any input is not enough: stock sends its report whatever its I2C read returned, so a panel cut off from the bus still gives input of stale bytes. A failure here, with the checks above passed, says the cap takes the I2C bus's pull-up with it and not U101 alone.
   - **Cap on, replug: stock.** The person unplugs, puts the cap back, plugs in and presses a button: input from stock's bcdDevice after the device left the bus, as every replug check.

   **LOADER (b4.ihx)** sits just before RESCUE whenever `midi/build` has a fw-B image, and is named after the latest one. It checks B5, the loader `kore2-midi` (`../midi/loader`): the bench loads nothing, and the installed loader must load fw-B at each plug-in. Install the loader first (`midi/loader/README.md`), then pick the entry and LOAD. Checks:
   - **Unplug, plug in.** The prompt asks for a replug. The bench waits until no KORE 2 is on the bus, then for one to come back (2 minutes).
   - **Loads by itself.** Within 15 s of the plug-in, `1209:0001` must be on the bus with the image's bcdDevice. The log follows the bus meanwhile: NI's firmware, its leaving, fw-B. The note says why it fails: NI's firmware stayed (no loader, or it is not running: `journalctl -t kore2-midi`), or another fw-B image runs (the installed loader holds another milestone).
   - **OS MIDI driver bound**, as for B0.
   - **RAM = the image.** A peek of the code range, compared byte for byte with the file in the dropdown. SDCC's code and constants are never written at run time, so a difference means the installed loader holds another build: rebuild and reinstall it.
   - **Restarts after the peek.** fw-B back as before (only a power cycle starts NI's firmware).
   - **Plug in again: loads.** A second replug must load again, since the loader tries each plug-in once.
   - **Controls send MIDI**, as for B2, through the live view.

   There is no "stock is back" check: with the loader installed, stock never stays. The other entries' last check waits for stock after a replug, so remove the loader before running them (`install-linux.sh --uninstall`).

   For **B0** and **B1** (`midi/`, fw-B: the KORE 2 as a USB-MIDI class device on `1209:0001`), there is no stock half: fw-B has no stock to compare with, and nothing on the panel moves (no LEDs, no display). The device must be running stock when LOAD is clicked. After the load the bench waits for `1209:0001` with the image's `bcdDevice` (`b0.00`, `b0.01`), then:
   - **Descriptors = the image's.** The device, configuration, other-speed and string descriptors the device answers with are the bytes in the image it was loaded from (the strings as the ASCII the firmware widens). The note gives the endpoints' packet size: 512 means high speed. What a class driver makes of them is `midi/tests/test_usb.c`'s job.
   - **OS MIDI driver bound.** Within 3 s a driver of the OS must hold both interfaces (on Linux `snd-usb-audio`: it binds the AudioControl interface and holds the MIDIStreaming one through it). This replaces reading the kernel log. An OS that does not say gets a skip.
   - **Port 1 echo.** The bench takes the MIDI interface from the OS's driver (libkore2's `k2m_open`; no other MIDI program sees the KORE 2 meanwhile) and sends a note on and off (`90 3C 7F 80 3C 40`) and a SysEx (`F0 7D 01 02 03 04 05 F7`, the ID for development) to port 1, "Controls". Both must come back unchanged.
   - **Port 2.** B0 echoes it as port 1. In B1 it is the 5-pin jacks: with a cable from MIDI OUT to MIDI IN the same bytes go out of the jack and come back, and then a SysEx of 2,003 bytes does (about 0.7 s on the wire), compared byte for byte. If nothing at all comes back, the two loop checks are skipped: no cable.
   - **Peek.** After giving the interface back and waiting 1 s, the bench reads the debug block (`K2B0`/`K2B1`, layout 2, `midi/common/debug.h`) and logs every counter by name. The events the device counted each way must equal what the bench sent and read. For B1 the bytes and events it counted out of MIDI OUT and in at MIDI IN must equal the bench's, and the dropped, stray, cut-SysEx and framing-error counts must all be 0. The note gives the receive ring's peak.
   - **Restarts after the peek.** The peek's release restarts the image, which must enumerate again; the log says whether the OS's driver bound again.

   **B2** (`b2.ihx`, bcdDevice `b0.02`: the controls send MIDI) has B1's checks with two changed and one more, twelve in all. The live view is paused from the load to the end of the job, because from B2 on it reads fw-B's MIDI itself and would take the interface the bench needs.
   - **Controls port: at rest** stands where the port 1 echo was. The bench sends a note on and off to port 1, which must not come back (B2 does not echo), and then reads for 3 s with the header asking for hands off: no event may come. The PSoCs' heartbeats and the encoders' jitter reach the firmware all the while, and none of it may become MIDI. Every event that comes, in the echo's wait or after it, is logged byte for byte and named by libkore2's map. Only events that are no control's message count as echo; a control's event fails the check as "events with nobody at it". On the unit on 2026-11-17 a knob's event in the echo's wait was counted as echo, and it was not named until this change.
   - **Peek: K2B2, panel reads.** Layout 3 (`midi/common/panel.h` has the panel's part, to `0xD0`). On top of B1's comparisons: no I2C read failed and no wait for STOP ran out; the IO block was read at least twice and the analog block once (the heartbeats arrived); the encoder block at least twice (the read at the start and the 100 ms poll; B3 and B4 read it never and heard no knob, `docs/FIRMWARE_NOTES.md` 10.28), with the polled reads and those that found news logged; the events the firmware queued for the controls equal what the bench read on port 1; what the bench sent to port 1 was counted; no movement cut, no change of an IO bit with no button. The log names every counter and prints the last IO, encoder and analog blocks.
   - **Controls send MIDI.** After the peek's restart the job ends, the live view takes the device (`1209:0001`, `b0.02`) and reads its MIDI through libkore2's map (`k2m_map_event`), and the header asks for a button, a touch, a knob and the wheel. The check passes on one event of each kind, as M3's does. **Whether each control lights its own widget is for the person to judge**, by trying them all: the picture, the names and the event log are the same as under stock, so a wrong light means a wrong controller in the map or the firmware.

   **B3** (`b3.ihx`, bcdDevice `b0.03`: the LEDs) has B2's checks, the peek's grown, and one more, thirteen in all:
   - **Peek: K2B3, LED writes.** Layout 4 (`midi/common/leds.h` has the LEDs' part, to `0x100`). On top of B2's: no LED write failed and the touch config was acknowledged; the startup sweep is over after 137 passes (273 with S5 held at the start); every CC of the walk below was taken as an LED and the rest check's note on and off were dropped; after the walk the host owns every LED. The log names the counters and prints each LED's last written value.
   - **LEDs: panel = screen.** M4's walk, sent as MIDI: during the session, before the peek, the bench sets every LED dark through its CC (`k2m_led_make`), then lights each alone at 63 for 0.6 s while the screen marks its control, then all 32, then all dark. The firmware keeps host-set LEDs until it restarts, so the walk runs before the peek, whose restart gives them back to the panel for the controls check. Then the person answers PLAY (every LED matched) or STOP, read from fw-B's MIDI by the live view.
   - **Controls send MIDI**, as B2's; and while trying every control the person also watches that each held button lights its own LED and each touched knob its ring.

   **B4** (`b4.ihx`, bcdDevice `b0.04`: the display) has B3's checks, the peek's grown, and two more, fifteen in all. After the peek's restart the job asks its questions from the worker with the live view running, as M5's do (`b4_display`); the live view reads fw-B's PLAY and STOP over MIDI, so `ask()` and the answer watch take fw-B's bcdDevice too.
   - **Peek: K2B4, LEDs, display.** Layout 5 (`midi/common/screen.h`, to `0x120`): on top of B3's, the display's init done after 7 to 12 overflows of timer 0, the RAM cleared and the view drawn, no SysEx counted.
   - **LEDs: panel = screen**: the walk as in B3, answered after the restart.
   - **Display: host picture.** M5's test card sent as eight fw-B SysExes (`k2m_lcd_pixels`, one a page) through a session of its own, while the screen shows it; PLAY if the display matches.
   - **Display: last control.** `F0 7D 4B 32 05 F7` gives the display back to the firmware; the person presses S1, and answers PLAY if the display shows S1 in big letters.

   Because caiaq binds to M2 and registers an input device that the bench then removes, kore2view under X11 ignores XInput's BadDevice error (`src/x11guard.c`); before that fix, the first M2 run exited at this point (notes 10.11).
4. Unplug the KORE 2 and plug it back in, then press any button. The last check passes when input arrives again from a device reporting stock's `bcdDevice` (M3 reports input too, so input alone is not enough). This needs the live view itself to work, so use `--detach` (or no kernel driver).

**PEEK 0x3E00** holds the 8051, reads 308 bytes (the whole M6 debug block; M5's is the first 292, M4's 276, M3's 216, M2's 186, M1's 146, EE's status block the first 56; the panel shows the first 16) and releases. It restarts whatever runs, including the stock firmware. The log decodes the block by its magic (`K2M<n>`, `K2B<n>` for fw-B, whose block is the first 128 bytes, from B2 on the first 208, from B3 on the first 256 and from B4 on the first 288, `K2SM` (the first 20), `K2EE`).

The column shows only the newest log lines. **SAVE LOG** writes the whole session to `kore2view-log-<date>-<time>.txt` next to the app (or the current directory if that is not writable): the device state, the checklist as it stands, and every log line since the app started, with the time of each. That file is what to send back after a test run. Every log line is also printed to the terminal with a `fw:` prefix.

What it writes: for SM, a second RAM image (NI's firmware from the backup file) through the chip's own device; for RESCUE, that image through the bare chip and nothing else; for fw-B, MIDI on EP2 OUT (the note and SysExes above; with B1 and no loop cable they reach whatever is plugged into MIDI OUT, hence the note off and the development ID). Otherwise FX2 RAM below `0x4000` and CPUCS = 0/1, through the `0xA0` request, nothing else; for M1 to M3 it also reads standard descriptors, for M2 to M4 it sends the EP1 script above to stock and to the clone, for M3 and M4 the read commands `02`..`04` and AUTO_MSG (reads of the PSoCs, done by whichever firmware runs), and for M4 `0c` and `0f` as NI's service sends them, plus the LED walk to the clone (writes to the LED and config PSoCs, done by the firmware; the exact bytes are in `fw/MILESTONES.md` M4); for M5 also `08 00 00` to both, and to the clone the backlight, NI's LCD init and one test picture through `08` (`fw/MILESTONES.md` M5). Never the EEPROM: the EE image *reads* U101 (the image's own I2C reads, listed in `fw/MILESTONES.md` "EE"; it links nothing that writes), and the bench only peeks the result out of RAM. The code is `libkore2/src/kore2_fx2.c`, the same file `tools/kore2_load` uses. If RAM cannot be verified, the 8051 is left held and the header turns red: unplug and replug. Until the device has been replugged, LOAD and PEEK refuse to touch it (a replug changes its USB address, which is how this is detected). Apart from this column, kore2view only reads (and sends the AUTO_MSG enable at connect).

## The bench in a terminal: kore2bench

`kore2bench` (built with `make`) runs the same jobs and checks as the column above, with no window. Naming the image stands for the second LOAD click.

```
./kore2bench --list                      # the images, plus the loader and rescue entries
./kore2bench m4                          # load m4.ihx into RAM and run its checks (m4.ihx works too)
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

`source.c` runs one thread (live USB or file replay) and fills a queue; live, it reads the stock firmware's and fw-A's caiaq reports, or, when a fw-B image from B2 on is on the bus instead, its USB-MIDI events turned into the same events by libkore2's map (it takes the MIDI interface from the OS's driver while it runs, and hands it back); `ui.c` turns events into state and log lines; `layout.c` is the widget table; `draw.c` renders; `main.c` is the SDL loop. `fw.c` lists the images and runs load/peek jobs and their checks on a worker thread; `fwpanel.c` draws the firmware column and handles its clicks. `cli.c` is the bench's loop without the window (feed the live view's events to the worker, print what changes, notify), shared by `kore2bench.c` and the fake-device harness. Replay drives libkore2's debounce with a file-time clock, so releases behave as they did live.

`make -j8 bench` runs the firmware bench's checks for every entry with no device, against a fake libusb whose KORE 2 runs `fw/common` under gcc, with a scripted person answering from what the fake's LEDs and LCD show (`tests/README.md`). Run it after any change to `fw.c`; the M6 crash on the unit (17 checks in a 16-entry table, fixed in `1f7315a`) is what it is there to catch.

`--screenshot OUT.bmp [--after SECONDS]` saves one frame and exits; with `SDL_VIDEO_DRIVER=offscreen` it runs without a window, which is how the replay checks above were done.
