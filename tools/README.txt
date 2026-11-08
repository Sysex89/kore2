kore2-probe: small libusb tools for the NI KORE 2 (17cc:4712)
Version: see VERSION (each tool prints it on its first line). Changes: CHANGELOG.
Please quote the version when you send output back.

Build (Debian/Ubuntu/Raspberry Pi OS):
  sudo apt install build-essential pkg-config libusb-1.0-0-dev
  make
Build (Fedora):
  sudo dnf install gcc make pkgconf-pkg-config libusb1-devel
  make

1) ./kore2_probe        (sudo if it says "open failed")
   Read-only. Reads standard USB descriptors and strings only.
   Does not claim an interface or send anything else.

2) sudo ./kore2_info --detach --quiet
   Sends EP1 commands: first AUTO_MSG off (0b 00 00 00, a RAM-only setting
   that stops the device streaming reports; a power cycle resets it), then
   GET_DEVICE_INFO (01), and prints the replies. It claims interface 0 and
   selects alt setting 1. It sends no vendor request (no firmware upload), no
   reset, and does not touch the EEPROM or the panel chips.
   --detach unbinds the Linux driver for the run and re-attaches it after.
   Without --quiet, the device may flood with 02/03/04 packets; that is also
   useful to see, but the 01 reply can get lost in them. A timeout is a
   useful result too.

3) sudo ./kore2_a0 cpucs
   READ-ONLY. Sends one standard Cypress vendor read (request 0xA0) to see
   whether the stock firmware implements it. A "failed ... STALL" result is
   a normal, useful answer. Then, only if that worked:
   sudo ./kore2_a0 dump
   Reads the device's code RAM (0x0000-0x3FFF) in 16-byte chunks and saves it
   to kore2_ram.bin in the current directory. Please send that file back too.
   The tool has no write path and never touches the EEPROM, the panel chips
   or the running firmware. Unplugging the device resets everything.

4) sudo ./kore2_a0 dump-held --yes-hold-reset
   Needed because the plain dump returned unstable data. This one WRITES the
   CPUCS register: it holds the device's 8051 in reset (the same first step NI's
   own driver does on every plug-in), reads all 16 KB twice, then releases
   the reset. RAM only; nothing is written to the EEPROM or panel chips.
   While held, the LEDs/knobs/LCD stop responding; they come back after the
   release as the firmware restarts (a few seconds). If anything looks stuck,
   unplug the device for 5 seconds and replug; that restores everything.
   Run it once. Send back the full output and kore2_ram.bin.
   Close any program using the KORE (e.g. unload snd-usb-caiaq first if needed:
   sudo modprobe -r snd-usb-caiaq).

5) sudo ./kore2_i2c --detach scan
   sudo ./kore2_i2c --detach snapshot
   READ-ONLY. Uses the firmware's raw I2C command to read from the five panel
   chips (addresses 0x23-0x27) and compares with the device's own reports.
   It cannot write and refuses any other address (the EEPROM is out of reach).
   For `snapshot` please do not touch any knob or button while it runs, then
   run it a second time while holding one knob turned slightly if you like
   (say which one). Send back both outputs.

6) (kore2_load 0.6.0 and fw/build/m0.ihx; first test of loading our own code.)
   Writes RAM only. Never touches U101 (the EEPROM) or the PSoCs. Unplugging
   restores the stock firmware. Do these in order and stop at the first failure.
   a) sudo ./kore2_load peek 0x3e00 16
      Holds the 8051 for about a second, reads, releases. Expect garbage bytes.
   b) sudo ./kore2_load ramtest --yes-write-ram
      Holds the 8051, saves 256 bytes of RAM, writes a pattern, reads it back,
      restores the original, verifies, releases. Expect "pattern write +
      readback ... OK" and "original bytes restored and verified: yes".
   c) sudo ./kore2_load load m0.ihx --yes-load-ram
      Replaces the stock firmware in RAM with a 308-byte test program that
      only counts. The KORE then stops answering (lights and knobs stop; that
      is expected, the real firmware is gone from RAM).
   d) sleep 1; sudo ./kore2_load peek 0x3e00 16
      Expect 4b 32 4d 30 (the text K2M0), then 01 (boots), and a non-zero
      counter at offset 8. Run it once more: boots should read 02 and the
      counter should be larger.
   e) Unplug the KORE for 5 seconds and replug. It must behave as before
      (bcdDevice 0x0008 in `./kore2_probe`).
   If any step prints "8051 LEFT IN RESET", just unplug and replug and send
   the output. Send back the full output of every step.

7) (kore2_load 0.8.0 and fw/build/eedump.ihx: a backup of the boot EEPROM, read only.)
   Easiest from kore2view (README.md "Test firmware EE"). By hand:
     sudo ./kore2_load load eedump.ihx --yes-load-ram
     sleep 3
     sudo ./kore2_load peek 0x1800 0x2638 --out u101-raw.bin
   The first 8192 bytes of the file are the EEPROM, the last 56 the image's
   status block (fw/eedump/eedump.h). The image reads the chip and nothing
   else; it contains no code that can write it. Then unplug and replug.
   The file holds the unit's serial number: send it to the owner only.

Send back the full output of everything you ran (and kore2_ram.bin if it was made).
