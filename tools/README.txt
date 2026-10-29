kore2-probe: two small libusb tools for the NI KORE 2 (17cc:4712)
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

Send back the full output of both.
