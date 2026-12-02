# kore2-midi: the MIDI firmware at every plug-in

fw-B lives in the KORE 2's RAM, so a power cycle brings NI's firmware back from the boot EEPROM (U101). `kore2-midi` puts fw-B back each time: when a KORE 2 shows up with NI's firmware, it loads the image built into it, and the controller becomes a USB-MIDI device the OS drives with its own MIDI driver. It never writes U101: with the loader removed, the next plug-in is NI's firmware again. This is Path A, which carries the full firmware. Path B keeps a smaller cut of fw-B in U101 itself, behind a starter with a safe mode to recover from a bad write (`../stored/README.md`, `docs/FIRMWARE_NOTES.md` 10.25); the full image does not fit U101's 8 KB.

```
make -C firmware             # the image (sdcc)
make -C firmware/loader      # build/kore2-midi with ../build/b4.ihx built in (IMAGE=... for another)
make -C firmware/loader test # no KORE 2 on the bus: --version, status, once
```

`kore2-midi --version` names the built-in image with its size, bcdDevice and CRC-32. `kore2-midi status` lists each KORE 2 on the bus and what it runs, and changes nothing.

## What it does

The core is `autoload.c` (`autoload.h` has the rules); kore2view's fake bench runs the same file.
- **What it loads:** only `17cc:4712` with a bcdDevice below `0x0100`, which is NI's firmware as U101 booted it (`0x0008` on the tester's unit). It leaves alone a fw-A image (`0xA0nn`), fw-B (`1209:0001`, `0xB0nn`) and the bare chip (`04b4:8613`, JP2's cap off).
- **How:** libkore2's `k2_fx2_load` with the RAM test first in the same hold, the same path kore2view's LOAD takes. It writes RAM below `0x4000` and CPUCS through `0xA0`, nothing else. If the test fails, NI's firmware keeps running. If RAM is not known to be good, the 8051 stays held and the log says to unplug.
- **One try per plug-in:** each device instance (bus and address) gets one attempt. A replug gives a new address, so a failed load is never repeated in a loop.
- **The check afterwards:** the image must come back as `1209:0001` with its own bcdDevice on the same port within 10 s (it takes about 2 s on the unit), and the log says so.

| Command | Use |
|---|---|
| `kore2-midi once [--at BUS-DEV] [--no-wait]` | Load what is there now and wait until fw-B is back. Exit 0 if fw-B runs; 2 if there is no KORE 2; 3 if the load failed and NI's firmware runs on; 4 if the load failed and the KORE 2 is held (unplug it); 5 if fw-B did not come back. |
| `kore2-midi watch` | Look once a second, forever, and load each KORE 2 that arrives with NI's firmware. For macOS (Linux uses `once` from systemd). |
| `kore2-midi status` | List the KORE 2s on the bus. Changes nothing. |

## Linux (systemd)

```
make -C firmware && make -C firmware/loader
sudo firmware/loader/install-linux.sh              # the program, linux/60-kore2-midi.rules, linux/kore2-midi@.service
sudo firmware/loader/install-linux.sh --uninstall  # all three removed; replug for NI's firmware
journalctl -t kore2-midi                           # what it did
```

The udev rule matches NI's firmware only. It asks systemd to start `kore2-midi@BUS-DEV.service` once udev has finished with the device, and that service runs `once --at BUS-DEV`. A loader run straight from udev's `RUN` would run while udev still handles the event, and could miss fw-B's own arrival behind it. The installer loads a KORE 2 that is already plugged in. On the owner's unit (2026-12-02) a plug-in became fw-B in about 2.1 s, and kore2view's LOADER entry passed all seven checks (`docs/FIRMWARE_NOTES.md` 10.32). The unit file hands the instance to the loader as `%i`: `%I` would unescape `3-20` into `3/20`, which the loader refuses. `DESTDIR=/tmp/x ./install-linux.sh` only copies the files under `/tmp/x`.

`snd-usb-caiaq` binds to NI's firmware for the moment before the load and lets go when the device leaves the bus; the load needs no interface, so nothing is detached. **With the loader installed, kore2view's other bench entries cannot see stock after a replug** (their last check waits for it): uninstall first, or run them before.

Without systemd: a rule with `RUN+="/usr/local/bin/kore2-midi once --at $attr{busnum}-$attr{devnum} --no-wait"` in place of the `TAG`/`SYSTEMD_WANTS` part should work, as `fxload` rules do; it is untested.

## macOS, untested

`macos/local.kore2-midi.plist` is a launch agent that runs `kore2-midi watch` from login on and keeps it running. It was written from launchd's documentation and has never run on a Mac.

```
brew install libusb pkg-config && make -C firmware/loader     # make -C firmware needs sdcc; or copy b4.ihx from a Linux build
sudo install -m 755 firmware/loader/build/kore2-midi /usr/local/bin/
cp firmware/loader/macos/local.kore2-midi.plist ~/Library/LaunchAgents/
launchctl load ~/Library/LaunchAgents/local.kore2-midi.plist   # log: /tmp/kore2-midi.log
```

macOS gives a vendor-class device such as NI's firmware to libusb with no driver. NI's own driver, if installed, would load NI's v10 into RAM itself (it does so for any bcdDevice below `0x000A`), so it must be removed first. Open: whether a launch agent, running as the user, may open the device (it should, since libusb needs no privileges for this on macOS).

## Windows: not pursued

The owner does not need Windows (2026-11-18), and the tester is on Linux. The sources are portable C and compile with `x86_64-w64-mingw32-gcc`, but nothing more is done there. For the record: Windows would need WinUSB bound to `17cc:4712` before libusb could load it.
