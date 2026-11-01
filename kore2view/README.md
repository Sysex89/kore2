# kore2view

An SDL3 desktop app that draws the KORE 2 front and rear plate and lights up the control you operate, so the IO-bit → button mapping in `libkore2` can be checked by eye. Press a physical button: the widget that lights is the one our mapping says it is. If it's the wrong widget, the mapping (or the layout) is wrong.

Status: developed against recorded captures (`captures/*.txt`, headless). The user has since run it on the live device and reports the mapping checks out; no per-bit log was kept.

## Build

```
# Fedora
sudo dnf install gcc make sdl3-devel libusb1-devel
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
```

Keys: `Esc`/`Q` quit, `R` clear the "seen" ticks, `I` toggle raw ids.

Live mode needs USB permission. If the header says "not found or no permission", add a udev rule and replug:

```
# /etc/udev/rules.d/70-kore2.rules
SUBSYSTEM=="usb", ATTR{idVendor}=="17cc", ATTR{idProduct}=="4712", MODE="0660", TAG+="uaccess"
```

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

`source.c` runs one thread (live USB or file replay) and fills a queue; `ui.c` turns events into state and log lines; `layout.c` is the widget table; `draw.c` renders; `main.c` is the SDL loop. Replay drives libkore2's debounce with a file-time clock, so releases behave as they did live.

`--screenshot OUT.bmp [--after SECONDS]` saves one frame and exits; with `SDL_VIDEO_DRIVER=offscreen` it runs without a window, which is how the replay checks above were done.
