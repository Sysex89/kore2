# KORE 2 open drivers and firmware

The Native Instruments KORE 2 is a well-built USB controller with eight touch-sensitive knobs, a scroll wheel, an LCD and lit buttons. NI abandoned it: its drivers are closed and old, and they exist only for Windows and older macOS. This project gives the hardware a second life with open-source software, from the host driver down to the firmware inside the controller.

## About the project

The work goes in three steps, each building on the last:

1. **A host driver** for the controller as it ships: `libkore2` (C, libusb), cross-platform.
2. **A replacement firmware** for the controller's USB chip (a Cypress FX2LP, an 8051 core). The first goal is a clone of the stock protocol; later, a class-compliant USB-MIDI device that needs no driver at all.
3. **New features** on that firmware.

Everything known about the device was learned by reading NI's driver installers and by testing one real unit. The notes label every claim as measured, read from a disassembly, or inferred.

| Part | State |
|---|---|
| Protocol notes (`docs/`) | USB protocol, LED map, LCD and input reports largely understood |
| `libkore2` | Decodes buttons, knobs, wheel and touch; pedals are passed through raw |
| `kore2view` | Input mapping confirmed on the real unit; firmware test bench ran M0 on the unit |
| `fw/` | First test image (M0) runs on the unit; M1 (USB enumeration) passes on the unit too; M2 (EP1 commands) passes on the unit, and the Linux driver accepts it; M3 (buttons, knobs, wheel, pedals) passes on the unit too: our firmware reads the panel and reports it as stock does; M4 (the panel lights and NI's startup sweep) passes on the unit too, and every light sits where the tables say; M5 (the display, with our firmware's own animated splash until the computer takes the display over) passes on the unit too; M6 (the MIDI jacks) passes on the unit, MIDI looped through a cable on both firmwares. EE, a tool image that reads the controller's boot EEPROM into RAM so each unit's original firmware can be backed up before anything is ever written, ran on the unit: the backup was read twice, identically, with no errors. SM, a test of the "safe mode" a firmware stored in the controller would need, passed on the owner's unit; it also rehearses a rescue by loading NI's firmware from that backup. The rescue itself passed on the unit: with the jumper JP2's cap off the controller starts as the bare USB chip, the app loads NI's firmware from the backup into it, and the controller works, panel included |
| `midi/` | fw-B, a new firmware that makes the controller a standard USB-MIDI device, needing no NI driver: B0 (it enumerates as USB-MIDI and echoes what it receives) passed on the unit; B1 (the 5-pin MIDI jacks as a second port) passed on the unit too, and again on the app's test bench, which read the firmware's own counters: a 2 KB SysEx went out of MIDI OUT and came back in through MIDI IN with no byte lost; B2 (every button, knob, the wheel and the pedal jacks send MIDI controllers) B3 (the panel's lights: each button lights while held, and a music program can set every light through MIDI) and B4 (the display: it names the last control you moved, and a music program can draw on it through MIDI) passed on the unit (B4 all 15 checks on 2026-11-18); B5 (`midi/loader`, a small program that loads the MIDI firmware at every plug-in, so nobody clicks LOAD) passed on the owner's unit: a plug-in becomes the MIDI firmware in about 2 seconds |

**Safety.** The controller boots from a small EEPROM, and its panel runs on five PSoC chips. Nothing in this project writes either of them. Test firmware goes into the USB chip's RAM only, so **unplugging the controller always brings the original firmware back**.

Hardware tests run on two units: the **tester**'s, who runs them with the app and sends the output back, and the owner's own, run from the command line with `kore2view/kore2bench` (the same checks without the window, `kore2view/README.md`). The next section is for the tester.

## For the tester

### One-time setup

Install the build tools (Debian 13 "trixie" or newer, or Fedora; older Debian lacks SDL3, see `kore2view/README.md`):

```
# Debian
sudo apt install build-essential pkg-config libusb-1.0-0-dev libsdl3-dev sdcc
# Fedora
sudo dnf install gcc make pkgconf-pkg-config libusb1-devel SDL3-devel sdcc
```

Allow your user to open the controller without sudo, then unplug it and plug it back in:

```
echo 'SUBSYSTEM=="usb", ATTR{idVendor}=="17cc", ATTR{idProduct}=="4712", MODE="0660", TAG+="uaccess"' \
  | sudo tee /etc/udev/rules.d/70-kore2.rules
sudo udevadm control --reload-rules
```

Build, from the top of this folder (always build on the machine you run on):

```
make -C kore2view        # the app (also builds libkore2)
make -C fw               # the test firmware, fw/build/m0.ihx and m1.ihx
make -C midi             # the USB-MIDI firmware, midi/build/b0.ihx .. b4.ihx
make -C midi/loader      # kore2-midi, which loads it at every plug-in (B5)
```

If `make -C fw` fails, copy the `.ihx` files you were sent into `fw/build/` instead.

### Run the viewer

```
kore2view/kore2view --detach
```

The header should turn green and say the device is connected. Press buttons, turn knobs, touch knob tops: the matching control lights up on screen. `--detach` borrows the controller from the Linux sound driver while the app runs and gives it back on exit.

### Test firmware M0

M0 is a tiny program that does nothing but count. It proves that our own code can run on the controller. While it runs, the controller ignores the knobs and buttons; that is expected.

1. Start the viewer as above. In the **FIRMWARE** column on the right, pick `m0.ihx` in the dropdown.
2. Click **LOAD**, then **CONFIRM LOAD** within 4 seconds. Do not unplug while the progress bar runs.
3. Wait until the progress bar is gone and the checklist stops changing (around 10 seconds). Every line should read **PASS** except the last, which waits for step 4.
4. Unplug the controller, wait 5 seconds, plug it back in, then press any button. The last line turns to **PASS** and the panel reacts normally again.
5. Click **SAVE LOG** at the bottom of the column. It writes a file named like `kore2view-log-20261101-143923.txt` into the `kore2view/` folder. Send back:
   - that file,
   - a screenshot of the window,
   - anything the controller itself did (lights, display) that looked odd.

If anything shows **FAIL**, or the header turns red: click **SAVE LOG** first, then unplug the controller, wait 5 seconds, plug it back in, and send the same things. Nothing in this test can change the controller permanently.

### Test: the rescue with JP2's cap off

**Done on 2026-11-16: every check passed.** Kept here in case it is needed again. If you still have them, the seven cap-off readings and whether the lights swept in step 4 are welcome, but nothing waits on them.

The cap-off check showed that with JP2's cap off the controller starts as the bare USB chip. This test is the rescue that makes possible: the app loads NI's own firmware into the bare chip from the backup file you made with EE (`u101-...bin`, in the `kore2view/` folder; if it is gone, run `eedump.ihx` once more first, with the cap on). It writes nothing permanent: with the cap back on, the controller starts from its boot chip as always.

1. Pull, then `make -C kore2view`.
2. Unplug the controller, open it, and pull JP2's cap off as last time. Check that no probe, screw or tool touches the board. Plug it in. `lsusb` should show `04b4:8613` (Cypress), not the KORE 2.
3. Run `sudo kore2view/kore2view --detach` (sudo: your udev rule covers the KORE 2's IDs, not the bare chip's). In the dropdown pick **RESCUE (JP2 cap off)**, the last entry, and click LOAD twice.
4. Hands off for about 5 seconds while the first five lines run. Watch the panel: say whether the lights do their start-up sweep.
5. When the top line asks, **press PLAY once, alone, and let go**. "Panel answers: PLAY" should turn to **PASS**. If the panel stays dark and PLAY does nothing, just wait: after 60 seconds that line turns to **FAIL**. That is a result, not a fault: it tells us how the jumper is wired.
6. The app then asks you to unplug, **push JP2's cap back on**, plug in, and press a button. The last line should read **PASS**.
7. Click **SAVE LOG** and send the file, a screenshot, and what the panel did in step 4. If you can, also the seven readings from the cap-off sheet (`docs/multimeter-u101.md`, Part 1; pin A is now the upper one).

If anything goes wrong at any point: unplug, put the cap back on, plug in. That returns the controller to normal.

### Test firmware SM (the safe-mode test)

SM tests an idea for later: a "safe mode" that would let a controller be rescued if a firmware update ever went wrong. It writes nothing permanent. It makes the USB chip show itself to the computer in its bare, built-in form, and then the app loads NI's own firmware into it from the backup file you made with EE (`u101-...bin`, in the `kore2view/` folder). If that file is gone, run `eedump.ihx` once more first.

1. Pull, then `make -C kore2view && make -C fw`, run `sudo ./kore2view --detach`, pick `safemode.ihx` and click LOAD twice.
2. Hands off. The panel goes dark for about 15 seconds while the first five lines of the checklist run.
3. Then the controller should come back to life **without being unplugged**, its lights doing their start-up sweep as after a plug-in. When the top line asks, **press any button**. The line "v8 runs" should turn to **PASS**.
4. Unplug, wait 5 seconds, plug back in, press a button, and wait for the last line to read **PASS**.
5. Click **SAVE LOG** and send the file and a screenshot. If the checklist stopped at "Chip's own USB device", also send the output of `sudo journalctl -k | tail -60`, taken before you unplug.

### Hardware check with a multimeter (the boot chip and the jumper JP2)

Separate from the tests above, and done with the controller unplugged: 17 resistance readings on the small boot chip and the jumper next to it. They tell us whether that chip can be written at all and what the jumper is for. The steps, the pin drawing and the table to fill in are in [`docs/multimeter-u101.md`](docs/multimeter-u101.md). The jumper stays on.

That first sheet came back: the boot chip is not write-protected by the board, and the jumper is on one of the boot chip's two signal lines. The second, shorter session is at the end of the same page ("JP2 with the cap off"): seven readings with the cap off, one plug-in with the cap still off to see how the controller starts, and the cap back on. It came back on 2026-11-16: with the cap off the controller starts as the bare USB chip (`04b4:8613`) and ignores its boot chip, so the jumper is a rescue switch. The seven readings were not sent; they are still useful (which pin is which is now spelled out on that page).

### Test B5 (the loader: USB-MIDI at every plug-in)

Until now the app put the MIDI firmware into the controller, and every unplug brought NI's firmware back. B5 is a small program, `kore2-midi`, that does the loading by itself whenever the controller is plugged in, so it behaves like a normal MIDI controller. It writes only the controller's RAM, as the app does: remove the program and replug, and NI's firmware is back. This version is for Linux; a Mac part is written but untried.

1. Pull, then `make -C midi && make -C midi/loader && make -C kore2view`.
2. Install the loader: `sudo midi/loader/install-linux.sh`. It prints the version and the image it carries (`b4.ihx`). If the controller is plugged in, it loads it straight away.
3. Run `sudo ./kore2view --detach`, pick **LOADER (b4.ihx)** in the dropdown (just above RESCUE) and click LOAD twice. The app loads nothing itself.
4. When the top line asks, unplug the controller and plug it back in. The app watches it come back as NI's firmware and turn into the MIDI firmware with nobody touching it. It then checks that the controller's memory holds exactly `b4.ihx`.
5. When asked again, unplug and plug in once more: it must load again.
6. When the top line asks, press a button, touch a knob, turn it, and turn the wheel.
7. Click **SAVE LOG**, then run `journalctl -t kore2-midi --since today > kore2-midi-journal.txt` and send both files.
8. To run the other tests again later, remove the loader first: `sudo midi/loader/install-linux.sh --uninstall`, then replug. Their last step waits for NI's firmware, which the loader would replace.

### Test firmware B4 (the display)

B4 is B3 plus the display. After start-up the display says `KORE 2`; then it names the last control you moved, the MIDI message it sent and its value. A music program can also draw on it. Run B3 first if you have not yet. Close any music program that uses MIDI first.

**Where B4 stands (2026-11-18).** The last run passed all 15 checks (notes 10.30). The stray knob step of 2026-11-17 did not come back, so its cause is still open: if "Controls port: at rest" ever fails again, the log now names the knob. Still welcome: your notes from steps 3 and 6, whether the start-up text was sharp, and whether turning each knob showed `KNOB n` with steps that followed your hand.

1. Plug the MIDI cable from the controller's **MIDI OUT** to its own **MIDI IN**, as for B3.
2. Pull, then `make -C kore2view && make -C midi`, run `sudo ./kore2view --detach`, pick `b4.ihx` in the dropdown and click LOAD twice.
3. Watch the panel as it starts: the lights' sweep, then the display: say whether it shows `KORE 2` and `USB MIDI FW-B B4`, and whether the text is sharp or too faint or too dark.
4. **Hands off** while the top line says so, then the **light walk** as for B3.
5. The top line asks three questions in turn; answer each with **PLAY** (yes) or **STOP** (no):
   - did every light match the picture during the walk;
   - does the display show the same picture as the app's screen (a frame, four corner squares, a circle, an arrow);
   - press **S1** and let go: does the display now show `S1` in big letters.
6. When the top line asks, press a button, touch a knob, turn it, and turn the wheel. Then try every control and watch the display: it should name each one (`KNOB 3`, `PLAY`, `WHEEL`, `PEDAL 1`...) with its CC and value. Write down anything it gets wrong.
7. Unplug, wait 5 seconds, plug back in, press a button, and wait for the last line to read **PASS**.
8. Click **SAVE LOG** and send the file, a screenshot, a photo of the display if you can, and your notes from steps 3 and 6.

### Test firmware B3 (the lights)

B3 is B2 plus the controller's 32 lights. Run B2 first if you have not yet: B3 repeats its checks and adds the lights. After the start-up sweep the display's backlight and the wheel's light come on, each button lights while you hold it, and each knob's ring lights while you touch the knob. The app then takes the lights over through MIDI and walks through them one by one. The display itself stays dark: that is the next firmware. Close any music program that uses MIDI first.

1. Plug the MIDI cable from the controller's **MIDI OUT** to its own **MIDI IN**, as for B2.
2. Pull, then `make -C kore2view && make -C midi`, run `sudo ./kore2view --detach`, pick `b3.ihx` in the dropdown and click LOAD twice.
3. Watch the panel as it starts: say whether the lights do their start-up sweep, and whether the backlight and the wheel's light stay on after it.
4. **Hands off the controller** while the top line says so (about 15 seconds; one check fails if anything moves).
5. **The light walk**, as for M4: each light comes on alone for a moment while the picture marks the control it belongs to, then all of them, then all go dark. Watch both.
6. After a short pause the top line asks: press **PLAY** if every light matched the picture, **STOP** if any did not (then write down which).
7. When the top line asks, press a button, touch a knob, turn it, and turn the wheel. Then try **every** control as for B2, and also watch the panel: each button's light should be on while you hold it and go out when you let go, and each knob's ring should light while you touch it. Write down anything that does not.
8. Unplug, wait 5 seconds, plug back in, press a button, and wait for the last line to read **PASS**.
9. Click **SAVE LOG** and send the file, a screenshot, and your notes from steps 3, 6 and 7.

### Test firmware B2 (the controls send MIDI)

B2 is the first USB-MIDI firmware that does something you can play: every button, knob, the wheel and the pedal jacks send MIDI controllers. The app shows it on the same picture as always. The lights and the display stay dark: this firmware does not drive them yet. Close any music program that uses MIDI first.

1. Plug the MIDI cable from the controller's **MIDI OUT** to its own **MIDI IN**, as for B1.
2. Pull, then `make -C kore2view && make -C midi`, run `sudo ./kore2view --detach`, pick `b2.ihx` in the dropdown and click LOAD twice.
3. **Hands off the controller** for about 15 seconds, while the top line says so. One check listens for 3 seconds and fails if anything moves.
4. When the top line asks, press a button, touch a knob, turn it, and turn the wheel. The line "Controls send MIDI" turns to **PASS**.
5. Now the part only you can judge. Try **every** control, one at a time, and watch the picture:
   - each button lights its own button in the picture, and goes out when you let go (no flicker, none left lit);
   - each knob shows its ring when touched and turns its pointer the way you turn it;
   - the wheel turns the way you turn it.

   Write down anything that lights the wrong widget, turns the wrong way, or does nothing.
6. Unplug, wait 5 seconds, plug back in, press a button, and wait for the last line to read **PASS**.
7. Click **SAVE LOG** and send the file, a screenshot, and your notes from step 5.

If you have a pedal or a footswitch, plug it in before step 2 and move it in step 5: the jack's widget on the rear plate should follow. We do not know yet which jack is which, so say which one you used and what moved.

### Test firmware B1 (the USB-MIDI firmware, on the bench)

B1 belongs to fw-B, the firmware that turns the controller into a standard USB-MIDI device. You ran it once with typed commands; this time the app does the same checks and reads the firmware's own counters, which were never seen last time. Close any music program that uses MIDI first: the app borrows the controller's MIDI ports while it tests.

1. Plug the MIDI cable from the controller's **MIDI OUT** to its own **MIDI IN**, as for M6.
2. Pull, then `make -C kore2view && make -C midi`, run `sudo ./kore2view --detach`, pick `b1.ihx` in the dropdown (it is below the `m...` files) and click LOAD twice.
3. Hands off for about 15 seconds. The panel goes dark and stays dark: this firmware does not drive the lights or the display yet. Every line of the checklist should read **PASS** except the last.
4. Unplug, wait 5 seconds, plug back in, press a button, and wait for the last line to read **PASS**.
5. Click **SAVE LOG** and send the file and a screenshot.

If you have a minute more: pull the cable out of MIDI IN and do steps 2 to 5 again. The two "Port 2 loop" lines should then say **skip**, and the rest **PASS**. If a synthesizer is plugged into MIDI OUT instead of the cable, it gets one short note (middle C) and two messages it ignores.

### Test firmware EE (the EEPROM backup)

EE is not a step of the clone: it reads the small memory chip the controller boots from (U101) into the USB chip's RAM, and the app saves a copy. Nothing is written to that chip, now or by this image ever: it contains no code that could. Pull, then `make -C kore2view && make -C fw`, run `sudo ./kore2view --detach`, pick `eedump.ihx` and click LOAD twice. The panel goes dark (this image has no USB code, like M0). Then:

1. Wait about 10 seconds: the bench reads the copy twice, checks it, and writes a file named like `u101-20261108-194512.bin` into the `kore2view/` folder.
2. Unplug, wait 5 seconds, plug back in, press a button, wait for the last line to read **PASS**.
3. Click **SAVE LOG**. Send back the log, a screenshot, and the `u101-...bin` file. **That file contains your controller's serial number: send it to the project owner directly, not to a public place.**

### Test firmware M5

M5 is the first of our firmwares that drives the display, and the first that does something NI's firmware never does: until the computer takes the display over, it plays its own animated splash (shapes and messages). Pull, then `make -C kore2view && make -C fw` as before, run `sudo ./kore2view --detach`, pick `m5.ihx` and click LOAD twice. **Do not touch the controller** until the bench asks. It runs everything the M4 test did, light walk included, and asks the same question after the walk. Then:

1. The display's backlight comes on. When the top line asks **"Does the display show moving shapes and messages?"**, press **PLAY** if it does, **STOP** if it is blank, garbled or unreadable. Say what you saw either way; a phone video of the display for 40 seconds would be great (it shows five different scenes, about 8 seconds each).
2. The bench then sends a test picture to the display and shows the same picture on screen, where the display is drawn. When asked **"Does the display show the picture on the screen?"**, press **PLAY** if they match: the whole frame round the edge, a square in each corner (big at top left, smaller going clockwise), the arrow at the top, the circle and the cross. Press **STOP** if anything is cut off, shifted, upside down or mirrored. A photo of the display at that moment helps a lot.
3. Do the controls (button, touch, knob, wheel) as for M3, then unplug, wait 5 seconds, plug back in and press a button.
4. Click **SAVE LOG** and send the file, a screenshot, and the video and photo if you have them.

### Test firmware M4

M4 is the first of our firmwares that also drives the panel's lights. Pull, then `make -C kore2view && make -C fw` as before, run `sudo ./kore2view --detach`, pick `m4.ihx` and click LOAD twice. **Do not touch the controller** until the bench asks. It first records NI's firmware as for M3, and sends it "all lights off" and NI's usual settings, which NI's own software sends every time the controller is plugged in. Then it loads M4 and does the same. The controller disconnects twice for about 2 seconds. Each time M4 starts, the panel plays NI's startup light sweep.

1. **The light walk** (about 20 seconds): the panel lights one light at a time, and the picture on screen marks in orange the button, knob ring, wheel ring or display that should be lit. The top line says which one, as "LED walk 9/32: ...". Watch both: does the panel always light what the screen marks? At the end, all lights come on for 2 seconds, then go off.
2. When the top line asks **"Did every LED light as the screen showed?"**, press **PLAY** on the controller if they all matched, or **STOP** if any did not. If one did not, note its number from the top line (or what lit instead).
3. When the line "Controls on the clone" says **do: btn touch knob wheel**: press any button, touch a knob, turn that knob a little, and turn the big wheel a few clicks, as for M3.
4. Then unplug, wait 5 seconds, plug back in, press a button, and wait for the last line to read **PASS**.
5. Click **SAVE LOG** and send the file and a screenshot. Say which lights did not match, if any. A phone video of the walk next to the screen would help too.

### Test firmware M3

M3 is the first of our firmwares that reads the controls: buttons, knobs, touch, the wheel and the pedal jacks. Pull, then `make -C kore2view && make -C fw` as before, run `sudo ./kore2view --detach`, pick `m3.ihx` and click LOAD twice. **Do not touch the controller** until the bench asks: it first records how NI's firmware behaves at rest (about 10 seconds, the picture may say "paused"), loads M3, and records the same from M3. The controller disconnects twice for about 2 seconds, and the panel lights and display go dark as before. When the line "Controls on the clone" says **do: btn touch knob wheel**, and the picture of the controller is back:

1. press any button, touch a knob, turn that knob a little, and turn the big wheel a few clicks. The picture should light the same things it does with NI's firmware; the line turns **PASS** once it has seen all four;
2. then unplug, wait 5 seconds, plug back in, press a button, and wait for the last line to read **PASS**;
3. click **SAVE LOG** and send the file and a screenshot. Say if any control lit the wrong thing or nothing at all.

### Test firmware M2

M2 is M1 plus the first part of the conversation with the computer: it answers "who are you" the way NI's firmware does. Same steps, but pick `m2.ihx`. The checks start by asking the NI firmware a few harmless questions (the picture of the controller may say "paused" for a moment), then load M2 and ask it the same questions. The controller disconnects for about 2 seconds and comes back with the panel dark, as with M1. Wait until every line except the last reads **PASS**. Then, in this order: unplug, wait 5 seconds, plug back in, press a button, wait for the last line to read **PASS**, and only then click **SAVE LOG** and send the file and a screenshot.

### Test firmware M1

M1 makes the controller introduce itself to the computer again, this time as our firmware instead of NI's. Same steps as M0, but pick `m1.ihx`. After the load the controller disconnects for about 2 seconds and comes back; the panel stays dark, because M1 does not read knobs or buttons yet. Wait until every line except the last reads **PASS**, then unplug, wait 5 seconds, plug back in, press a button, click **SAVE LOG** and send the file and a screenshot.

## For developers

```
README.md          this file
docs/              FIRMWARE_NOTES.md (all findings), OPEN_QUESTIONS.md (what is unknown, how to find out), hardware.md
libkore2/          host driver library and kore2ctl (info, events, LEDs, LCD, record, replay)
kore2view/         SDL3 panel view and firmware test bench
fw/                replacement firmware (SDCC); MILESTONES.md is the plan
midi/              fw-B, class-compliant USB-MIDI firmware (SDCC); MILESTONES.md is its plan
tools/             command-line probe kit for the test unit, shipped as a tarball (README.txt has the steps)
analysis/          reverse-engineering scripts (firmware extraction, radare2 labels, knob model)
captures/          recorded sessions from the test unit, replayable without a device
```

Not in git: `reference/` (third-party material: OpenKoreBridge, NI's installers, photos), `work/` (binaries extracted from the installers: untrusted, never run), `dist/` (tarballs from the `package.sh` scripts).

No device needed for these:

```
make -C libkore2 test
kore2view/kore2view --replay captures/buttons.txt
python3 -I analysis/knob_model.py
```

Start reading at `docs/FIRMWARE_NOTES.md` (sections 3, 4 and 10), then `docs/OPEN_QUESTIONS.md` and `fw/MILESTONES.md`.


Made with 🚡 in Berlin and Athens
