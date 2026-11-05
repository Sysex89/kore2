# KORE 2: stock firmware and host protocol, reverse notes

Static analysis only. Nothing here was run on hardware, and no vendor binary was executed. Each claim carries a label:

- **[read]**: read directly from bytes or disassembly.
- **[inferred]**: my reading of what the code is for.
- **[unverified]**: needs a hardware test.
- **[open]**: not known.

## 1. Overview

```
 NIHardwareService.exe        screens, modes, mapping, LED logic, LCD pages (PC)
        |  DeviceIoControl, IOCTL 0x80892018
 kore2usb.sys / NIUSBAudioDriver.kext      (Linux: snd-usb-caiaq)
        |  USB, vendor-specific class, interface 0 alt 1, bulk EP1 OUT 0x01 / IN 0x81
 FX2LP (U100) running firmware v10         a thin I/O device, no UI logic
        |-- I2C master --> five PSoC1 slaves 0x23..0x27 (encoders, buttons+touch, 2x LED, analog)
        |-- Port D + Port C GPIO --> 8-bit parallel LCD bus
        |-- UART0 @ 31250 baud --> DIN MIDI in/out
        '-- I2C --> U101 boot EEPROM (address unknown)
```

- The device is **not class compliant**: class/subclass/protocol are `ff/ff/ff` and it needs a driver. All behaviour goes through one proprietary EP1 command protocol (section 4.2).
- Everything user-visible (menus, MIDI mode switching, fonts, knob pages) runs on the PC. The firmware is a bridge between USB, the PSoCs, the LCD bus and a MIDI UART.
- The firmware analysed here is **v10, the RAM image NI's drivers upload**. The firmware stored in the EEPROM (older, accepts the RAM-load request) is not in any file. Section 3 explains why.

## 2. Sources and tools

| File (`reference/drivers/`) | SHA-256 |
|---|---|
| `Kore_2_Controller_300_PC_p.zip` (driver 3.0.0 R625, built 2011-04-11) | `255376e6…bcc81` |
| `Kore_2_Controller_260_Mac_p.dmg` (driver 2.6.0 R82) | `5d7d1790…8b62` |
| Controller Editor installer, inside the PC package at `mFileBagIDE.dll/bag/Controller Editor Setup PC.exe` | `b7c99270…98959` |

- Extracted copies are in `work/` and are **untrusted vendor binaries**: don't run them. Documents from the Controller Editor are in `work/ce_txt/`.
- Scripts in `analysis/`: `fx2parse.py` (find FX2 record chains in a binary), `fx2extract.py` (write flat images to `work/fw/`), `kore2_names.r2` (radare2 flags for the firmware), `knob_model.py` (reference model of the knob decode and noise filter, with self-tests: run `python3 -I analysis/knob_model.py`).
- Disassembly: `r2 -a 8051 -b 8 -N -i analysis/kore2_names.r2 work/fw/kore2_4712.bin`. A labelled listing is at `work/fw/kore2_4712.dis`. The service is read as raw x86 from `work/drv/nihs32_text.bin` (`-a x86 -b 32 -m 0x401000`).

## 3. How firmware reaches the device

### 3.1 The embedded images [read]
The host drivers embed **8051 firmware images** in the FX2 RAM-download record format `[len16][addr16][data]…`, ending with a record that writes `0x00` to `CPUCS` (`0xE600`), which releases the 8051 from reset. A blob is preceded by a 24-byte driver header `[VID][PID][version][size]` (little-endian dwords) and an 8-byte `c2 …` header. That `c2` header has VID/PID byte pairs swapped compared with the datasheet's boot-EEPROM format, so **it is not a raw EEPROM image**.

| Image | PID | Version | Size | In |
|---|---|---|---|---|
| KORE Controller (original) | `0x4711` | `0x2d` | 5,645 B | PC, Mac |
| **KORE 2** | **`0x4712`** | **`0x0a` (10)** | **4,840 B** | PC, Mac |
| Audio Kontrol 1 | `0x0815` | `0x18` | 5,582 B | Mac only |

The KORE 2 image is byte-identical in PC 3.0.0 and both Mac kext builds (flat-image SHA-256 `709bc693…ada98`). It is at file offset `0xd228` in the x64 `kore2usb.sys` and `0x17608` in the Mac 10.9 kext.

### 3.2 How the host loads it [read for Mac and Windows]
From the symbolised Mac kext. `updateFirmware()` (`0x1ed0`) reads the device's vendor ID, product ID and **`bcdDevice`**, and walks `_firmware_list` (structs `[vendor][product][version][size][image…]`). It downloads **only if the bundled version (10) is greater than the device's `bcdDevice`**. `downloadFirmware()` (`0x2580`):
1. Vendor request `bmRequestType 0x40, bRequest 0xA0, wValue 0xE600, wLength 1`, data `01`: **hold the 8051 in reset**.
2. Each record as `0xA0` requests with `wValue = RAM address`, **at most 16 bytes each**.
3. `0xA0`, `wValue 0xE600`, data `00`: **release reset**.

`replaceSerial()` first patches the image's serial-number string (placeholder `SN-XXXXXXXXXXXXX`) with the serial it read from the device.

The **Windows** `kore2usb.sys` does the same: its `uploadFirmware` (code around `0x14d20`) widens the serial into the image, writes `1` to `0xE600` through a control-request helper at `0x15384` (which sets `bRequest = 0xA0`), loops over the records in chunks of at most `0x10` bytes with `wValue = address`, and releases the 8051 with a final `0xE600` write. The version comparison before it was not read on Windows. [read]

### 3.3 What that means
- **The stock device carries an older firmware (version < 10) that accepts the `0xA0` request.** NI's drivers upgrade it in RAM at every plug-in, and the Linux driver talks to the older one. It is probably what the EEPROM U101 holds. Its contents, its serial number storage, and whether it has command `0x00` are unknown. [inferred]
- **v10 cannot be reloaded the same way.** It sets `RENUM = 1` and stalls every vendor request (section 4.1).
- **A RAM-load test of a custom image needs the device in its stock state, and only works if `bcdDevice` is below `0x000A`.** Check with `lsusb -v -d 17cc:4712` (read-only). [unverified]

## 4. Firmware v10 (`work/fw/kore2_4712.bin`)

### 4.1 USB [read]
- **Device descriptor** (image offset `0x160`): USB 2.0, class/sub/proto `ff/ff/ff`, EP0 64, VID `0x17cc`, PID `0x4712`, `bcdDevice 0x000a`, strings mfr 1, product 2, serial 5, one configuration.
- **High-speed config** (55 bytes, bus-powered, 210 mA): interface 0 with **alt 0 and alt 1**, each with EP `0x01` OUT and `0x81` IN, bulk, **wMaxPacketSize 512**. **Full-speed config** (32 bytes, 80 mA): interface 0 alt 0, bulk 64. The 512 is odd for the FX2LP's 64-byte EP1; the dispatcher only handles single packets of up to 64 bytes, so 64 is the real limit. [inferred]
- **Strings:** LANGID `0x0409`; 1 `Native Instruments`; 2 **`Kore controller 2`**; 3 `Highspeed`; 4 `Fullspeed`; 5 serial placeholder **`SN-XXXXXXXXXXXXX`**. The real serial therefore lives in the stock firmware.
- **Stock firmware v8, as enumerated on a real unit** (`tools/kore2_probe`, run on the tester's machine; the same unit as the earlier `bcdDevice` photo, which is the only unit measured so far, so whether `0x0008` and the serial are typical of other units is untested). [measured]
  `bcdDevice 0x0008`, USB 2.00, `ff/ff/ff`, EP0 64, high speed, one configuration, bus-powered (`0x80`), **MaxPower 400 mA** (v10 image: 210 mA), interface 0 alt 0 **and** alt 1, each class `ff/ff/00` with bulk `0x01` OUT / `0x81` IN, wMaxPacketSize 512. Strings: `Native Instruments`, `Kore controller 2`, serial idx 5 = `SN-7357mwh0` followed by 5 spaces (16-char field; the stock firmware stores the real serial, v10's is a patched placeholder).
  So the endpoint layout and strings match v10; the descriptor differs in power draw (and the interface protocol byte is read as `00` here; not checked in the v10 image). Strings 3/4 (`Highspeed`/`Fullspeed`) were not read. EP1 command set of v8 is still unknown.
- **v8 EP1 traffic, first capture** (`kore2_info`, tester's unit, kernel driver detached, controls untouched). [measured; readings marked inferred]
  - GET_DEVICE_INFO (`01`) was sent but no `01` reply appeared in the 8 packets the tool then read; the device was streaming unsolicited reports instead. Resolved by the second run below.
  - Report cmd bytes and lengths match the v10 table exactly: `02` = 33 bytes, `03` = 33 bytes, `04` = 9 bytes. So the v8 report layouts are probably the same as v10's.
  - The IN buffer is shared and not cleared between unsolicited reports, as in v10: the `04` packet's last byte `b1` equals byte 8 of the preceding `02` packet, and bytes 10..16 of each `03` packet equal the same bytes of the `02` packet. Stale tails are not data.
  - Idle encoder report: `02 | 2e 66 | c3 f8 | 42 26 | d2 b1 | e7 d1 | ca 3f | 01 e8 | 84 c5` (eight byte pairs, one per knob; pairing is an assumption from 4.3). A second `02` shows three pairs jittering by 1 to 2 counts at rest: `ca 3f`→`c9 3f`, `01 e8`→`00 e8`, `84 c5`→`82 c5`, which is the noise the host filter in 5.3 (threshold about 9) exists to reject.
  - The first `03` packet carries `01 01 02` at buffer bytes 12..14, which is the tail of a v10-style device-info reply (`num_midi_out 1, num_midi_in 1, data_alignment 2`). It is probably left over from the driver's own GET_DEVICE_INFO at plug-in. [inferred]
  - All analog bytes read 0 (nothing plugged in, or analog items idle).
- **v8 GET_DEVICE_INFO, second capture** (`kore2_info 0.2.0 --detach --quiet`: AUTO_MSG off, 0 packets left to drain, then `01`). [measured]
  - **v8 answers `0x01`** with 15 bytes: `01 08 00 02 08 03 20 00 00 00 00 00 01 01 02`.
  - Decoded: fw_version 8, hw_subtype 2, num_erp 8, num_analog_in 3, num_digital_in 32, digital_out 0, audio 0/0/0/0, midi out/in 1/1, data_alignment 2. **Identical to v10 except fw_version (8 vs 10).**
  - So the earlier missing reply was the report flood, as suspected. It also confirms the `01 01 02` tail seen earlier was a leftover device-info reply, and that `0b 00 00 00` (AUTO_MSG off) works on v8 (the 0-packet drain suggests it silenced the stream, or the stream had stopped).
  - Still untested: `0xA0` acceptance on v8.
- **EP0:** `usb_init` (`0x2ca`) sets `RENUM` (`USBCS |= 2`) around a `DISCON` pulse, so the 8051 owns all of EP0. The SUDAV ISR (`0x05c2`) only sets a flag. The main loop's `setup_handler` (`0x30b`) reads `bRequest`: **if `bRequest >= 0x0C` it goes to `0x05ac`, which sets the EP0 STALL bit, so every vendor request including `0xA0` is stalled.** Requests 0–11 use a jump table: GET_STATUS `0x461`, CLEAR_FEATURE `0x4f0`, SET_FEATURE `0x560`, GET_DESCRIPTOR `0x348` (types 1, 2, 3, 6, 7), GET_CONFIGURATION `0x447`, SET_CONFIGURATION `0x42a`, GET_INTERFACE `0x3f3`, SET_INTERFACE `0x40d`. The USB-RESET and HIGH-SPEED ISRs (`0x0600`, `0x0653`) point IRAM `0x23–0x26` at the high-speed (`0x17c`) or full-speed (`0x1b4`) config descriptor.
- **Suspend/resume:** the SUSPEND ISR (`0x05e1`) sets a flag; `0x6f3`/`0x6a6` enable wake-up sources, write `SUSPEND`, set `PCON.IDLE`, and on wake signal remote resume with `SIGRSUME` for a short delay.
- **Interrupts:** only SUDAV, SUSPEND, USB-RESET and HIGH-SPEED have real handlers in the autovector table at `0x1f00`; the rest are a bare `reti` (`0x0d59`). **EP1 is polled, not interrupt-driven.**

### 4.2 EP1 command protocol [read]
`EP1OUT[0]` is the command; it is echoed into `EP1IN[0]`. Commands `>= 0x10` take the default path. A 16-entry `ljmp` table at `0x0817` dispatches (dispatcher at `0x080b`). The reply length goes to `EP1INBC` (`0` = no reply).

| Cmd | Handler | Format and behaviour |
|---|---|---|
| `0x00` | `0x0847` | **Raw I2C passthrough** (not in the Linux driver): `00 <addr8> <len> <nostop> [data…]`; `addr8` bit 0 set = read. Reply `00 <status> [data…]`; `len` < `0x3e`. Status 0 = OK, 2/3 = NACK or bus error. |
| `0x01` | `0x08ae` | GET_DEVICE_INFO (hard-coded reply, below). |
| `0x02` | `0x08fe` | READ_ERP: reads 16 bytes from I2C `0x23` (4.3). |
| `0x03` | `0x0908` | READ_ANALOG: reads 9 bytes from I2C `0x27`. |
| `0x04` | `0x0917` | READ_IO: reads 7 bytes from I2C `0x24`. |
| `0x05` | `0x0912` | WRITE_IO: acknowledges only (reply length 1). |
| `0x06` | `0x0957` | MIDI_READ: `06 <port> <count> <data…>`, up to 61 bytes. |
| `0x07` | `0x0967` | MIDI_WRITE: `07 <port> <n> <bytes…>`, port 0 only, replies with the count written. |
| `0x08` | `0x0921` | **LCD**: `08 <type> <n> <n bytes>`, type 0 = command, type 1 = data (matches the OpenKoreBridge packets). |
| `0x09` | `0x0952` | AUDIO_PARAMS: no reply. |
| `0x0b` | `0x09d0` | AUTO_MSG: `0b <io_en> <analog_en> <erp_en>`, stored in IRAM `0x18`/`0x19`/`0x1a`. Each nonzero byte allows the matching unsolicited report (below). MIDI-in reports are always on. |
| `0x0c` | `0x09af` | **DIMM_LEDS**: 32 LED bytes sent as two 17-byte writes to I2C `0x25` and `0x26` (4.3). |
| `0x0f` | `0x09e6` | **Device config**: `0f` + 32-byte block `buf[0..31]`, only `buf[0..10]` used. **I2C `0x24` gets `10 buf[0..8]`** (10 bytes), then **I2C `0x27` gets `10 buf[8] buf[9] buf[10]`** (4 bytes): each routine overwrites the byte in front of its block with the register byte `0x10`, so `buf[8]` goes to both. Field meanings in section 5. |

**GET_DEVICE_INFO reply**, decoded with the Linux `struct caiaq_device_spec`: `fw_version 10, hw_subtype 2, num_erp 8, num_analog_in 3, num_digital_in 32, num_digital_out 0, audio 0/0/0/0, num_midi_out 1, num_midi_in 1, data_alignment 2`. [read]

**Service loop** (`ep1_service`, `0x7a4`, once per main-loop pass):
1. If EP1 IN is busy, nothing is sent.
2. Otherwise at most **one unsolicited report** goes out, in this priority: MIDI input (IRAM `0x1b` set by the UART ISR) as cmd `0x06`; then the IO block (INT0 flag `0x20.3` and `0x18` nonzero) as cmd `0x04`; then encoders (INT1 flag `0x20.5` and `0x1a`) as cmd `0x02`; then analog (INT0 flag `0x20.4` and `0x19`) as cmd `0x03`. Each does its I2C read first.
3. If both EP1 endpoints are idle and a command is waiting, the 64-byte IN buffer is **zeroed**, then the dispatcher runs. So **command replies are zero-padded**; unsolicited reports are not cleared first.

Reply sizes (`EP1INBC`): cmd `0x01` 15; `0x02`/`0x03` 33; `0x04` 9; `0x06` 3 + n; `0x07` 3; LED/LCD replies 1.

### 4.3 Peripherals
**I2C.** The FX2LP is the only I2C master; U101 (boot EEPROM) is on the same bus. Five slaves, matching the **five `CY8C21534` PSoCs** in the photos (U203–U206, U400). Which address is which chip is **not determined**. Roles come from the firmware plus how the Linux driver parses each reply. [read for the data flow, inferred for the role names]

| 7-bit | Writes | Reads | Role |
|---|---|---|---|
| `0x23` | `0x46`, 1 byte (init, `0x0cf1`) | `0x47`, 16 bytes (`0x0c79`), INT1 | **Encoders**: 8 endless analog pots, 2 bytes each |
| `0x24` | `0x48`, 10 bytes (cmd `0x0f`) | `0x49`, 7 bytes (`0x0c9d`), INT0 with PC3 high | **Buttons, softkeys, knob-touch, wheel** (IO block) + touch config |
| `0x25` | `0x4a`, 17 bytes (cmd `0x0c`) | | LED PWM, LED 0–15 |
| `0x26` | `0x4c`, 17 bytes (cmd `0x0c`) | | LED PWM, LED 16–31 |
| `0x27` | `0x4e`, 4 bytes (cmd `0x0f`) | `0x4f`, 9 bytes (`0x0c8b`), INT0 with PC3 low | **Analog inputs** (pedals) + config |

The PSoCs signal "new data" through interrupt lines: **INT1 (PA1)** means encoders ready; **INT0 (PA0)** with Port C bit 3 selecting which of two sources (`0x24` or `0x27`). The FX2LP then fetches over I2C. [read for the flags, inferred for the pin roles]

**Input data formats** (from the firmware and the Linux driver `input.c`):
- **Encoders (cmd `0x02`):** 16 bytes. The Linux driver decodes `decode_erp(buf[7],buf[5])`, `(12,14)`, `(15,13)`, `(0,2)`, `(3,1)`, `(8,10)`, `(11,9)`, `(4,6)` for the 8 encoders. Each pair is two **90°-phase-shifted analog tapers** of an endless-rotation potentiometer, combined into 0–999. The knobs are **analog**, not digital quadrature (`LOW_PEAK -7`, `HIGH_PEAK 268`).
- **IO block (cmd `0x04`):** 7 bytes, bit *i* = `keycode_kore[i]`. Byte 0 (Linux key codes F1, F7, F2..F6, F8; the driver comments name them): Menu, "lcd backlight", Control, Enter, View, Esc, Sound, (spacer). The "lcd backlight" name comes from the Linux comment and from the same index being LED 30 in NI's service; there is probably no such physical button (not verified). Byte 1: Right, Down, Up, Left, Listen, Record, Play, Stop. Byte 2: the 8 softkeys. **Byte 3: the 8 knob-touch sensors** (the firmware debounces this byte). Byte 4: `255 - buf[4]` is reported as `ABS_MISC`, an 8-bit analog value, probably the scrollwheel. Bytes 5–6: unused by Linux. Together the bit bytes are the 32 "digital inputs".
- **Analog (cmd `0x03`):** the Linux driver reads only `buf[0..2]` as X, Y, Z, each a **16-bit big-endian** value. The Windows service reads **four** 16-bit big-endian values (8 bytes of the 9-byte read), one per pedal/footswitch input, each a **12-bit ADC value** (full scale `0xFFF`); see 5.3. The firmware's `num_analog_in = 3` matches the KORE 1 layout (1 pedal + 2 footswitches), while the KORE 2 has 4 inputs. [read for the host side, inferred for the 3-vs-4 explanation]

**Touch debounce** (`touch_debounce` `0xad3` on each I2C read of `0x24`; `input_tick_report` `0xa08` every 16th main-loop pass) [read]. It works on the eight knob-touch bits (byte 3 of the XDATA input block at `0x3600`; bit positions in IRAM table `0x45-0x4c`, in the order 1,3,5,7,0,2,4,6). Each channel *n* has a **press timer** `P` (IRAM `0x35+n`) and a **release timer** `R` (IRAM `0x3d+n`). When a fresh 7-byte block arrives from I2C:
- Reported state 1 and new reading 0: the bit is **forced back to 1** in the data, `R` is armed to `0xFF` and `P` cleared. The release is held back.
- Reported state 0 and new reading 1: the bit is **masked out** of the data, `P` is armed to `0xFF` and `R` cleared. The press is held back.
- Otherwise the data passes through unchanged.

Every 16th main-loop pass `input_tick_report` decrements each nonzero timer; when `P` reaches zero the touch bit is set, when `R` reaches zero it is cleared, and a cmd `0x04` report is queued. So **both touch and release are delayed by up to 255 timer ticks (255 x 16 main-loop passes)**. A new block arriving during a held-back state re-arms the timer. The real-time length of a tick was not measured. [read for the logic; timing unknown]

**Touch config defaults.** At power-up (`ports_int_init`, `0x0c2d`) the firmware stores `0x6e` into XDATA `0x3607–0x360e` and calls `0x0d20` on `0x3607`, which overwrites the first byte with the register byte `0x10`. The packet to I2C `0x24` is therefore `10 6e×7 xx yy` (`xx yy` from the I2C read buffer), so the **firmware's default touch sensitivity is `0x6e` (110)** but only seven of eight values are sent: a latent off-by-one. The host sends the real values on connect. [read]

**LEDs.** The device has **32 LED indices, 6-bit brightness (0-63)**; the host scales a float 0-1 by the bank maximum (63). Cmd `0x0c` sends the whole state: first call sends `0x20` (register) + LED 0-15 to `0x25`, second sends `0x20` + LED 16-31 to `0x26`. The full index map comes from the service's tables (5.4):
- **Knob rings** (knob 0-7): LED `10, 14, 2, 6, 9, 13, 1, 5`.
- **Softkey LEDs** (the 8 "Controller Buttons", one per knob): knob 0-7 -> LED `8, 12, 0, 4, 11, 15, 3, 7`.
- **Other buttons** (IO bits 0-15 in order): `28 (menu), 30, 26 (control), 24 (enter), 27 (view), 29 (esc), 31 (sound), 25` then `22 (right), 20 (down), 16 (up), 18 (left), 17 (listen), 19 (record), 21 (play), 23 (stop)`. Bit 1 maps to **LED 30, which is also the LCD backlight**; bit 7 is the "spacer" bit, LED 25 is the scrollwheel ring.
- The Linux names "F1" (8) and "F2" (12) are ordinary softkey LEDs and "touch1..8" are the knob rings; the six unnamed indices `0, 3, 4, 7, 11, 15` are softkey LEDs too. [read from the service tables]

**Startup LED animation** (`led_anim_tick`, `0x10ed`) runs every pass until IRAM `0x5a` is 1. A 16-bit phase counter (IRAM `0x58/0x59`, step `0x5b`, 2 by default and 1 if IO byte 2 bit 4 is set at power-up) drives **10 steps**. Brightness comes from the phase (the arithmetic, read in v8, is in 10.15: a triangle 0 → 64 → 0 per step) and goes into a shadow buffer at XDATA `0x36ec–0x370b` (LED *i* at `0x36ec + i`), which is sent each pass with the cmd `0x0c` writer. It stops when no step is still ramping. [read]

| Step | LEDs (with their role) |
|---|---|
| 0 | 8 softkey k0, 10 ring k0, 9 ring k4, 11 softkey k4 |
| 1 | 12 softkey k1, 14 ring k1, 13 ring k5, 15 softkey k5 |
| 2 | 0 softkey k2, 2 ring k2, 1 ring k6, 3 softkey k6 |
| 3 | 4 softkey k3, 6 ring k3, 5 ring k7, 7 softkey k7 |
| 4 | 18 left, 23 stop |
| 5 | 30 backlight/button, 16 up, 20 down, 21 play |
| 6 | 22 right, 19 record |
| 7 | 26 control, 27 view, 24 enter, 17 listen |
| 8 | 25 scrollwheel ring |
| 9 | 31 sound, 28 menu, 29 esc |

The first four steps sweep the knob **columns** (knobs 0 and 4, then 1 and 5, 2 and 6, 3 and 7), which also confirms that knobs 0-3 and 4-7 are the two rows of the panel. [read]

**LCD wiring** [read; pin roles inferred]. `lcd_write_byte` (`0x109f`) puts the byte on **Port D** (`IOD 0xB0`) and pulses **PC1**: clear, write data, set. **PC0 is command/data select.** `lcd_reset` (`0x10b6`) pulls **PC4** low, waits through a run of NOPs, then raises PC2, PC1, PC4. So the display is an **8-bit parallel (8080-style) bus: D0–D7 = Port D, PC0 = A0/RS, PC1 = WR strobe, PC2 = probably CS, PC4 = RESET**. It fits an ST7565-class controller (unconfirmed). These are FX2LP GPIO pins, so a replacement firmware can drive the LCD directly, with no PSoC involved.

**UART / MIDI** [read; baud arithmetic inferred]. `uart_init` (`0xf50`): Timer 2 as baud generator (`T2CON 0x34`, `RCAP2 0xFFE8` = reload 24), `SCON0 0x50` (8-bit mode 1, receive on), serial interrupt at high priority. With a 24 MHz CPU clock and `CKCON 0xF7` that is **31,250 baud (MIDI)**. RX bytes go into a **200-byte ring buffer** at XDATA `0x3617` (write index `0x36e1`, read index `0x36e0`). TX writes `SBUF0` after waiting on a busy flag at `0x36e2`. **The firmware does no MIDI parsing**; running status and framing are the host's job. One port only.

### 4.4 Boot and main loop [read]
- **Vectors:** reset `0x0000` → `0x0059`; INT0 `0x0003` → `0x0bef`; INT1 `0x0013` → `0x0c16`; UART `0x0023` → `0x1046`; USB autovector `0x0043`/`0x0053` → `0x1f00`.
- **`reset_entry` (`0x59`):** `SP = 0x60`, startup helper `0x11f7`, clear IRAM, load constants (including the touch-bit table), jump to `main`.
- **`hw_init` (`0xec`):** port directions `OEA 0x08` (only PA3 out), `OEB 0xFF`, **`OEC 0xF7`** (all out except **PC3, an input**), `OED 0xFF`, `OEE 0xFF`. `CPUCS = (CPUCS & 0x18) | 0x0A` keeps the clock bits, enables **`CLKOUT`** (pin 100) and forces `CLKSPD0` (24 MHz). Then `usb_init`, `ep_config` (EP1 IN/OUT config `0xA0`, bulk), `uart_init`, `lcd_reset`, `ports_int_init`, `poll_input_i2c`.
- **`main` (`0x12d`):** forever: `setup_handler`, `ep1_service`, `suspend_handler`, `led_anim_tick`, and every 16th pass `input_tick_report`.

## 5. Host side

### 5.1 Control set (Controller Editor package) [read]
The installer holds **no firmware**: `NIHardwareService.exe` (x86 3.8 MB, x64 5.3 MB), `Controller Editor.exe`, the manual (5 languages), default maps and templates; the `.ndd` device files are empty stubs. `Kore2.ncs` names every control the host exposes:
- **8 "Controller Buttons"** (softkeys) and **8 "Controller Knobs"** (with LED rings), in up to 7 knob pages per map.
- A **scrollwheel** with its own LED ring; `Control`, `Sound`, `Esc`, `Enter`; transport `Stop`, `Start`, `Record`, `Prehear`; `F1`/`F2` and four arrow keys (fixed functions).
- **2 pedal inputs and 2 footswitch ports** (no LEDs). These rear jacks are not yet located in the photos. The firmware's device info says 3 analog inputs (a KORE 1 value); the host handles 4 on the KORE 2 (5.3).

F1+Control toggles "MIDI mode" and "KORE mode"; F2 opens an overview of display modes (Control, Knob Pages, Setup, Options; F1 = Templates). The Setup screen has exactly three parameters: **Contrast, Backlight, Touch Sens** ("touch-sensitivity of the eight Controller Knobs").

### 5.2 `NIHardwareService.exe` (x86) [read]
Classes (from RTTI): `NI::NHL2::SERVER::Kore2Kontrol`, `Kore1Kontrol`, `Controller@KORE`, `LCDDisplay`, `KORE::PictureFont`. Kore1 and Kore2 share nearly all methods through `Controller`; only one vtable slot (the name string) differs.

**Transport.** Each sender builds `buf[0] = EP1 command; buf[1..] = payload` and calls `DeviceIoControl` (wrapper `0x4a4840`) with **IOCTL `0x80892018`**, an input of `1 + payload` bytes and a `0x200`-byte output buffer. The driver puts it on EP1 OUT (`NI::Caiaq::USBDevice::ioctlUSBMessage`).

| Sender | EP1 command and payload |
|---|---|
| `0x4a7360` | cmd `0x0c` + 32-byte LED array (10 call sites) |
| `0x4a73d0` | cmd `0x05` WRITE_IO |
| `0x4a7440` | cmd `0x0f` + 32-byte config block (single caller `0x437ff0`, `sendConfig`) |
| `0x4a74f0` | `08 00 01 b`: one LCD command byte |
| `0x4a7550` | `08 00 02 b0 b1`: two-byte LCD command (e.g. contrast) |
| `0x4a75c0` | `08 01 n data…`: LCD data block |
| `0x4a7640` | cmd `0x08` variant, not fully read |
| `0x4a7730` | cmd `0x01` GET_DEVICE_INFO |
| `0x4a7b00` | cmd `0x0b` AUTO_MSG |
| `0x4a74a0`, `0x4a77d0`, `0x4a78a0` | cmds `0x0e`, `0x14`, `0x13`: not handled by v10, presumably for other NI devices |

**Config block** (`sendConfig` → `fillConfig` `0x440b90`; block zeroed first):
- `buf[0..7]`: per knob, `max(touch_sensitivity, 1)` (helper `0x438310`; the value lives at `+0x1c` of each knob object).
- `buf[8] = 2`: a constant.
- `buf[9]`, `buf[10]` (helper `0x4382b0`): one bit per analog input object. Bit *i* of `buf[9]` is set if object *i*'s byte at `+7` is zero; bit *i* of `buf[10]` is set if its byte at `+0xc` is nonzero. In the KORE 2 setup code (5.3) objects 0 and 1 (the two **footswitch** inputs) are created with `+7 = 0` and `+0xc = 1`, and objects 2 and 3 (the pedals) keep the defaults `+7 = 1`, `+0xc = 0`. So in practice **`buf[9] = buf[10] = 0x03`**: both masks mark the first two inputs as switches. What the firmware or PSoC does with them is unknown. [read for the values, open for the use]

**Settings and ranges.** Persisted as `Kore 2 Controller Backlight`, `… Display Contrast`, `… TouchSensivity 1` (and the same for Kore 1):
- **Backlight:** 0–63 (default `0x3f`). Written into **element `0x1e` (30) of the 32-byte LED array**, which sets a dirty flag; the flush (`0x441090`) sends the **whole array** as cmd `0x0c`.
- **Contrast:** stored as a float scaled by **1/63**, so the raw value is **0–63**, the range of an ST7565-style `0x81` "electronic volume" register; fits the `E2 A2 A1 81 <contrast> …` init OpenKoreBridge sends. [read for scaling, inferred for the register]
- **Touch sensitivity:** one byte per knob, at least 1 when sent. The **host default is `0x6e` (110)**, set in the knob constructor, the same value the firmware uses.

At least one drawing method (`0x440be0`) renders a **128 × 64** bitmap. Two other methods (`0x4420b0`, `0x442750`) pack bits into WRITE_IO (cmd `0x05`) messages that v10 only acknowledges, probably for other devices or an older protocol.

### 5.3 Input decoding in the service [read]
**Event receive path.** A thread (`0x4a7fa0`) loops on `DeviceIoControl` with **IOCTL `0x8089200c`** (a second variant `0x80892044` is used in another mode), a `0x400`-byte output buffer and no timeout. The driver completes it with a count followed by records `{u32 length; u32 p1; u32 p2; u8 data[length]}`, one per device report. Each record goes to `0x4a7da0`, which switches on `data[0]` (the EP1 command) and calls a registered `boost::function` listener with `(data + 1, context)`: cmd `2` encoders, cmd `3` analog, cmd `4` IO block, cmds `6`/`7` MIDI, cmd `0xe0` (special); all other commands are dropped. At session start (`0x4a7b00`) the service sends IOCTL `0x80892008` with value `10`, then **AUTO_MSG `0b ff 02 05`** (IO enable `0xff`, analog `2`, encoders `5` by default, overridable by two settings; v10 only checks "nonzero"). Other IOCTLs seen: `0x80892004` string descriptor query, `0x80892024`/`0x80892040` MIDI out, `0x80892804` read a 3-byte version/ID, `0x80892018` EP1 command (section 5.2).

**Encoders (cmd `0x02`, `Controller::onERP` `0x4386a0`).** For each of 8 knobs the service picks two bytes of the 16-byte payload, `a = data[idxA]` and `b = data[idxB]`, with the knob → byte-pair table from `0x440ed0`:

| Knob | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|---|---|---|---|---|---|---|---|---|
| (a, b) | (7,5) | (12,14) | (15,13) | (0,2) | (3,1) | (8,10) | (11,9) | (4,6) |

This is the same order as the Linux driver. Each pair goes through `Knob::update` (`0x401480`):
1. **Noise / plausibility filter** (`0x401020`, adaptive hysteresis). The knob object keeps the last **accepted** pair `(Aa, Ab)`, the last **received** pair `(Pa, Pb)`, a counter, and direction states. For a new pair `(a, b)`:
   - The first sample just initialises both pairs. Every later call adds **10** to the counter (`int(1000.0 / 100.0)`).
   - `s = |a - Aa| + |b - Ab|`. If `s == 0` the sample is rejected.
   - The threshold `t` starts at **9** (the controller's virtual method at slot 33 is `mov al, 9`). Then: `-1` if the counter is below 5000 and another `-1` if below 1000 (recent movement makes it easier to move again); if the counter is below 10000, `-1` for each of `a`, `b` that continues the direction of the last accepted move.
   - **Geometry check** with the band `110..150` around the mid-point: if `a` and `b` are both outside the band, let `flag = 0` when they are on the same side (both below 110, or both above 150) and `flag = 1` when on opposite sides. If both values moved in the *same* direction: `t += 3` for `flag = 0`, `t -= 1` for `flag = 1`. If they moved in *opposite* directions: `t -= 1` for `flag = 0`, `t += 3` for `flag = 1`. (If one value did not move, or either lies inside the band, nothing is added.) This penalises changes that don't fit two signals 90 degrees apart.
   - A saturated value (`0` or `0xFF`) gives `-1` and resets that value's trend.
   - **Trend** against the last *received* sample: moving the same way as the previous trend gives `-1`, reversing gives `+1` (per value).
   - A knob flag at `+0x2c` (zero from the constructor, no setter found) would give `-3`.
   - If `s >= t` the pair is **accepted**: the direction of the move is stored, `(Aa, Ab) = (Pa, Pb) = (a, b)` and the counter resets. Otherwise `(Pa, Pb) = (a, b)` and the caller **keeps using the last accepted pair**, so no motion is reported.
   In practice a stationary knob needs `|da| + |db|` of roughly **7 to 9 ADC counts** to move, less during continuous motion. A reference model with synthetic tests is in `analysis/knob_model.py` (it reproduces the decode within 0.33 degrees on clean signals, rejects +/-2-count jitter, and tracks a slow turn). It is reconstructed from the code and **not validated on hardware**. [read; model unvalidated]
2. **Decode** (`0x401250`), identical to Linux `decode_erp` but in floating point. With `H = 268`, `L = -7`, `R = H - L = 275`, `M = (H + L)/2 = 130`: `weight_b = clamp(|M - a| - (R/2 - 100)/2, 0, 100)`, `weight_a = 100 - weight_b`; `pos_b = (b - L) + 1.5R` (wrapped at `2R`) if `a < M`, else `H - b + R/2`; `pos_a = a - L` if `b > M`, else `H - a + R`. The result is `(pos_a*weight_a + pos_b*weight_b)` normalised to a 0–1 fraction of a turn. [read; the final normalisation inferred from the stack code]
3. **First sample** is only stored (sentinel `-999.0`).
4. **Unwrap** (`0x401390`): if the position jumped by more than ±0.5 since the last sample it counts a turn up or down, and returns `turns + position - offset`.
5. **Quantise and report:** the change is rounded to steps of **1/400 turn** (resolution `0x190` set on every knob), ignored below one step (`0.0025`) and capped at **200 steps per report**; the result is the **negated** delta. The knob object also holds `low = -7`, `high = 268`, and `touch_sensitivity = 0x6e`. [read]

**IO block (cmd `0x04`, `Controller::onIO` `0x441390`).**
- **Wheel = `data[4]`**, an 8-bit absolute counter. The first value is stored. After that `d = new - old`, wrapped into `-128..127` (`d > 128 → d - 256`, `d < -128 → d + 256`), and an event of type `0x18` carrying **`-d`** is raised. [read]
- **Buttons and touch** (`0x4385b0`): for every bit *i* of the block (byte `i >> 3`, mask `1 << (i & 7)`) it compares with the stored previous state and raises an `(index, newState)` event on change (up to 128 per report). There is no debounce on the host: the firmware debounces the knob-touch byte. [read]

**Analog (cmd `0x03`, `Controller::onAnalog` `0x438500`).** For each of the KORE 2's **4 analog items** the service reads one **16-bit big-endian value** (`data[2i]*256 + data[2i+1]`) and runs `AnalogInput::process` (`0x426c30`):
- The item holds a **12-bit full scale** (`0xFFF`), a learned `min`/`max` range (doubles at `+0x30`/`+0x28`, both initialised to `-1.0` = unset), and flags `+5` (learning range, default 1), `+6` (calibration finished), `+7` (see 5.2), `+0xc` (switch mode).
- The raw value is normalised (`raw / max_raw`). While learning (`+5`/`+6`) it only updates `min`/`max`. This is the "Recalibrate" feature of the Controller Editor (move the pedal up, down and to the middle).
- It then ignores the input if the learned range is smaller than **0.05**, and otherwise branches on `+0xc`:
  - **Switch mode** (`0x426b30`): threshold = `(max - min) * 0.5`. The first reading is used to **learn the polarity** (a switch that is already "on" at start is treated as off). An event with value `1.0` or `0.0` is raised only when the state changes.
  - **Pedal mode** (`0x426aa0`): `t = (norm - (min + 0.025·range)) / (range·(1 - 0.05))`, clamped to 0–1, reported only when it has moved by more than the item's step (`+0x20`, default `0.005`). A further comparison against `0.1` (constant at `0x63e910`) was not worked out.
- **Which input is which:** the KORE 2 setup code makes **items 0 and 1 switches** (`+0xc = 1`, `+7 = 0`) and items 2 and 3 pedals. So the report order is **two footswitch ports, then two pedals** (which footswitch is "1" is not determined). The Kore 1 has 3 items (two switches, one pedal). [read for the flags, inferred for the jack names]

**Event sizes:** up to 48 knob events (`0x30`), 128 button events, and 4 analog events per report. After building the list the handler calls a virtual method on the controller (`+0xa8` knobs, `+0xa0` buttons, `+0xa4` analog, `+0xac` wheel).

### 5.4 LED and control-id mapping in the service [read]
The service addresses controls by id: **buttons `0x1000000k`**, **knobs `0x2000000k`**. The LED refresh for the KORE 2 (`0x451860`, helper `0x4517c0`, brightness writer `0x4adc20`) works as follows:
- **Button id -> LED:** a 16-entry table at `0x6508c0` (`28,30,26,24,27,29,31,25` then `22,20,16,18,17,19,21,23`) for ids 0-15, continued by a third block at `0x650900` (`4,0,12,8,11,15,3,7`) for ids 16-23. Ids 0-15 follow the IO-block bit order; **ids 16-23 are the 8 softkeys**.
- **Knob *i*:** the ring LED is `ring[i] = 10,14,2,6,9,13,1,5` (table `0x650940`), set to the knob's value (float 0-1 at `+0x88`) if the knob is assigned, else off. The knob's paired softkey has id `19,18,17,16,20,21,22,23` (table `0x6508a0`), so knob 0 pairs with softkey id 19, knob 3 with id 16, knob 4 with id 20, and so on. An LED is lit with `1.0` when the control is assigned and "on", `0` otherwise.
- `0x4adc20` clamps a float to 0-1, multiplies by the LED bank maximum (63) and calls the byte-level `setLED(index, value)` (virtual slot 0). Another function (`0x4adc70`) shapes the value with one of seven brightness curves (not read in detail).
- Two further tables are unused by this routine: `0x650860` (0..7, identity) and `0x650880` (`30,28,26,24,31,29,27,25`), and a second ring order `0x650920` (`6,5,2,1,14,13,10,9`); the first two are referenced from a second code cluster (`0x4677xx`) and probably serve the KORE 1 layout. [inferred]
- A display-mode field (`+0x13c`) changes which LEDs are lit while the overview/setup screens are shown (for example the softkeys that select a display mode are lit). Not read in detail.

### 5.5 LCD protocol as the service uses it [read]
The LCD class (`0x4aaa00-0x4aaf00`) keeps a **1,024-byte shadow framebuffer** (128 columns x 8 pages) at `+9` of the object and a contrast byte at `+4`, an invert flag at `+8`.

**Init sequence** (`0x4aadf0`), each item sent as a one-byte command `08 00 01 xx` unless noted:
`E2` (reset, only if requested) -> `A1` -> `C8` -> `A2` -> `2C` -> wait 100 ms -> `2E` -> wait 100 ms -> `2F` -> `27` -> **`81 <contrast>`** (two-byte command `08 00 02 81 c`, `c` = 0-63) -> `A6` normal or `A7` inverted -> `88` -> `EF` -> `AF` (display on). The buffer is then zeroed. This is the usual ST7565-class sequence (software reset, ADC select, COM direction, bias, three-step power-up, regulator ratio, electronic volume, display mode, display on). `88` and `EF` are not standard ST7565 commands, so the controller may be a compatible part. [read for the bytes, inferred for the meanings]

The `kore2usb.sys` driver has its own table with `E2 A2 A1 81 c 2C 2E 2F 27 88 CC EF B0 00 10` (the one OpenKoreBridge replays). The differences (`CC` vs `C8`, order) suggest the controller ignores the low bits of those commands. [inferred]

**Frame update** (`blit(x0, page0, x1, page1, src)`, `0x4aabf0`; full-screen wrapper `0x4aada0` calls it for columns 0-127, pages 0-7):
1. For each page, the row is processed in **32-column chunks**. A chunk is compared with the shadow buffer; **only changed chunks are sent**.
2. For a changed chunk: command `B0 | (page & 0x0F)` (`08 00 01 B0+p`), then a **two-byte column command** `0x10 | ((col >> 4) & 0x0F)`, `col & 0x0F` (`08 00 02 hi lo`), where **`col = x + 4`**: the controller RAM is wider than the 128 visible columns and the first visible column is RAM column 4.
3. The pixel data follows as `08 01 n data...` blocks of **at most 32 bytes** (cmd `0x08`, type 1).
4. The shadow buffer is updated and invert-fill uses `0x00`/`0xFF`.

OpenKoreBridge's page packet is `08 00 03 B<page> 00 10` (page then a column address of 0, one three-byte command) followed by four 32-byte data packets. That addresses RAM column 0, while NI addresses RAM column 4, so the two differ by a 4-column offset. Whether that shifts the picture on this panel depends on the ADC/COM settings and was not tested. [read; effect unverified]

## 6. What this means for the project

- **Custom firmware can reuse everything in 4.3:** the LCD parallel bus, the I2C writes (LED, config), the I2C reads (`0x23`, `0x24`, `0x27`) and the UART MIDI are all visible in v10. The **PSoC side is known only from the host side**: what each I2C byte means at the bit level is inferred, and the PSoC firmware itself is not available (ISSP read, likely code-protected). [open]
- **RAM-loading a test image** is the safe first experiment (no EEPROM write, a power cycle restores stock behaviour), subject to the `bcdDevice` check in 3.3. [unverified]
- **Dumping U101 over USB** would need cmd `0x00`, which exists in v10 but may not exist in the stock older firmware; it can also write the EEPROM if misused. If `bcdDevice < 0x000A`, one would RAM-load v10 first (read-only on the EEPROM) and then use cmd `0x00`. Untried. The EEPROM's I2C address is unknown (probably `0x50–0x57`). [unverified]
- **A host driver** only needs the EP1 protocol in section 4.2, which is almost fully known. It does not need the PSoC protocol.

## 7. Open items

- **Windows version check:** the decision to upload (the `bcdDevice` comparison) was read only on the Mac kext; the Windows upload itself matches the Mac one.
- **Stock EEPROM firmware** is in no file here.
- **Input decoding in the service** is now read (5.3). Still open there: what sets the knob flag `+0x2c`, the meaning of the analog item flag `+7`, what the config masks `buf[9]`/`buf[10]` do in the device, which footswitch jack is item 0, and the x64 build / `Controller Editor.exe`.
- **Firmware code not read in detail:** `0x461–0x5ac` (GET_STATUS and feature requests), the I2C read-buffer handling in `0xad3` beyond debounce, the UART ISR body (`0x1046`).
- **`kore2avs.sys`** and the Mac `NIUSBMIDIDriver` / prefpane not analysed (unlikely to add device facts).
- **Hardware:** which PSoC (U203–U206, U400) holds which I2C address; where the pedal/footswitch jacks are; the LCD controller part number.

## 8. Corrections made during analysis

- The 8 "Controller Buttons" are ordinary softkeys. It is the **8 knobs** that are touch-sensitive (Linux `keycode_kore[]`: "8 softkeys" in IO byte 2, "touch sensitive knobs" in byte 3; manual: "touch-sensitivity of the eight Controller Knobs"). An earlier note had this backwards.
- The firmware is **not** reloaded by `0xA0` once running (it stalls vendor requests). The `0xA0` upload applies to the *older* stock firmware. An earlier note assumed v10 itself accepted it.
- The power-up touch default sends seven `0x6e` values, not eight (register-byte overwrite). An earlier note said eight.

## 9. Ideas and planned work (not started)

- **Protocol specification for the host driver (goal 1).** A standalone document that collects, without needing the disassembly: the EP1 command set and reply layouts (4.2), the report formats and decode rules (4.3, 5.3), the LED and LCD models, and the config block (5.2). It would be the input for an open-source driver and for a test tool. Waiting on more disassembly so it can be written once.
- **Read-only bring-up tool** (libusb): print `bcdDevice`, send GET_DEVICE_INFO, enable AUTO_MSG and dump decoded reports. No writes. Needs a device and the `lsusb` check in 3.3.
- **Reference decoder**: started. `analysis/knob_model.py` covers the knob decode and noise filter (synthetic tests only). Still to do: `Knob::update` unwrap/quantise, the wheel, buttons and the analog items, and a test against recorded real reports once a device is available.
- **PSoC protocol capture**: a logic-analyzer capture of `SV1` SDA/SCL during normal use would give the I2C bytes for 4.3 without touching the PSoC firmware.

## 10. Test plan: does v8 accept `0xA0`? (draft, nothing run)

Goal: find out whether the stock v8 firmware takes Cypress-style `0xA0` vendor requests, in stages that each stop at the first failure. The EEPROM (U101) and the PSoCs are never written at any stage. Everything is on the tester's unit, run by the tester, via a new tool (`kore2_a0`, not written yet) that is read-only unless given an explicit flag.

**Why this is mostly safe.** `0xA0` only touches 8051 RAM and CPUCS. The EEPROM is written only by `0xA2` (and `0xA9`-style helpers) or by firmware code driving I2C; **the tool must never send `0xA2`, `0xA3`, `0xA8` or `0xA9`**. A stalled request is an ordinary EP0 STALL with no side effect. A power cycle resets RAM and restores the stock firmware from U101. [inferred from the FX2 TRM, not tested]

**Stage 0: already done.** Descriptors, `bcdDevice 0x0008`, EP1 `0x01` reply (v8 = v10 apart from fw version).

**Stage 1: stall check, read only.** Control IN `bmRequestType 0xC0, bRequest 0xA0, wValue 0xE600, wLength 1` reads CPUCS.
- STALL: v8 does not implement `0xA0` (like v10). Stop. RAM loading is not possible without the EEPROM.
- Returns a byte: `0xA0` is implemented. Expect bit 0 (8051RES) = 0 and bits 4:3 = clock speed (`0x08`-ish for 48 MHz or `0x00` for 12 MHz, plus CLKOE).
- Record the byte.

**Stage 2: read code RAM (possible firmware dump with no EEPROM access).** If stage 1 works, read `0xA0` with `wValue` = address, 16 bytes at a time (the driver's chunk size), over `0x0000..0x1FFF` and compare against the v10 image layout. This would give the v8 binary for disassembly. Reading is side-effect free on RAM. Reads of the `0xE000+` register space are limited to CPUCS and the buffer RAM; skip it. If any read stalls, stop. This also answers the "contents of U101 firmware" question without touching U101, so it does not conflict with the "we won't dump yet" rule (that rule is about the EEPROM); confirm with the user before running it anyway.

**Stage 3: write-and-read-back in unused RAM.** Pick an address inside the 16 KB RAM that stage 2 shows is zero/unused and far above v8's code (candidate `0x3000..0x3BFF`; confirm from the stage 2 dump). Write 16 bytes of a pattern, read them back, restore zeros. Needs the flag `--yes-write-ram`. Never write `0xE600` here. Proves the write path with no effect on running code.

**Stage 4: RAM-load v10, the real test.** Exactly the NI sequence: write `01` to CPUCS (8051 held in reset), upload `work/fw/kore2_4712.bin` records in at most 16-byte chunks, write `00` to CPUCS. Expected result: the device drops off the bus and returns with `bcdDevice 0x000A` (v10 does its own RENUM). Checks:
- `kore2_probe` shows `0x000A`; `kore2_info` shows fw 10.
- **Unplug and replug.** Must return to `0x0008`. This proves nothing persistent changed.
- Use `--quiet`-style behaviour: send only `01` and read reports. Do **not** send `0x00` (raw I2C), `0x0c` or `0x0f` in this stage. Raw I2C could address U101 or the PSoCs, and `0x0f` writes PSoC registers whose persistence is unknown.

**Risks and mitigations.**
- Holding the 8051 in reset (stage 4) with a failed upload leaves the device silent. Recovery is a power cycle (unplug USB). No PSoC or EEPROM state changed.
- v10 `hw_init` configures ports, LCD reset and PSoC reads at start. These are what NI's drivers cause on every plug-in, so they are known-benign. [read, from NI driver behaviour]
- The v8 image differs from v10 in unknown ways. If v8 treats `0xA0` unusually (for example a vendor request that is partly handled), stage 1 tells us before any write.
- Linux's `snd-usb-caiaq` must be detached or unloaded during these stages, since it will bind the new descriptors.

**Tool shape.** `kore2_a0 read-cpucs | read-ram <addr> <len> | write-ram <addr> <hex> --yes-write-ram | load <file> --yes-load-ram`. Default is read-only, prints the version, refuses any address >= `0xE000`, and has no code path for `0xA2`/`0xA9`. Version it as `0.3.0` with a CHANGELOG line and a new tarball.

**Decisions needed before building:** whether stage 2 (dumping v8 code RAM) should be included, and whether the tester is willing to run stage 4.

### 10.1 Results: stages 1 and 2 (tester's unit, `kore2_a0 0.3.0`, 2026-10-29) [measured]
- **Stage 1:** `0xA0` read of CPUCS (`0xE600`) **succeeded**: `CPUCS = 0x00` (8051RES 0, CLKSPD 0, CLKOE 0). So v8 does not stall `0xA0`, unlike v10. (v10's `hw_init` sets CPUCS to `0x0A`; v8 evidently leaves it at 0.) **Corrected in 10.8:** v8's `hw_init` makes the same write as v10 and the core runs at 24 MHz; an `0xA0` read of CPUCS returns `0x00` whatever the register holds.
- **Stage 2:** all 16384 bytes read without a stall, saved as `kore2_ram.bin` (untracked). **It is not a flat RAM image.** Observed: no 0xFF, only 465 zero bytes, 55 distinct byte values, no `02 xx xx` LJMP at 0x0000; it is a stream of 2-byte units, each repeated 1 to 11 times (8192 pairs collapse to 1399 runs, most runs 2, 4, 6 or 8 long), e.g. `0b 80 ×4, c0 02 ×4, 00 ba ×8, 12 03 ×2, 17 d0 ×6`. 79% of the distinct pairs occur somewhere in the v10 image and the values look like 8051 code (`e0 fc`, `60 01`, `22`, `d0 03`), but collapsed runs match v10 for at most 11 bytes in a row. So the bytes are probably real code, delivered stuttered or out of order. Cause unknown. [inferred]
- **Open:** is it deterministic (same bytes on a second read), does it depend on `wLength`, and does `wValue` select the address? Not yet tested; do not trust the file as firmware. Next probes with `kore2_a0 read`: `0 16` three times, `1 16`, `2 16`, `0 1`, `0 2`, `0 4`, `0x10 16`.
- **Follow-up reads (same unit):** `read 0 16` three times gave `eb 30 eb 30 eb 30 eb 30 0a ba …`, then `02 c0 ×8`, then `17 d0 aa 20 aa 20 …`; `read 1 16` gave `fb 90 ×8`, `read 2 16` gave `01 20 ×8`; `read 0 1` = `c0`, `read 0 2` = `12 03`, `read 0 4` = `22 c2 22 c2`; `read 0x10 16` = `0a ba ×3, 00 ba ×5`. **Conclusion: the result is not deterministic and does not follow `wValue`**, so stage 2 as built cannot dump the firmware. The values look like opcodes the running 8051 is fetching (`0b 80` = `inc r3; sjmp`, `22` = `ret`), arriving as 2-byte units. Working guess: while the 8051 runs, the `0xA0` read returns whatever is on the code bus at that moment (RAM is contended), not the addressed byte. [inferred, untested]
- **Idea (not run, needs sign-off):** hold the 8051 in reset first (`CPUCS = 0x01`, the same write NI's loader does as its first step, RAM-only), read `0x0000..0x3FFF`, then release (`CPUCS = 0x00`). With the core idle the read should be a clean, deterministic copy of the firmware the EEPROM loaded. Releasing reset restarts the firmware from `0x0000`, which should re-enumerate; a power cycle is the fallback.

### 10.2 Result: stage 2b, `dump-held` (tester's unit, `kore2_a0 0.4.0`) [measured]
- Hold write, two 16 KB passes and release all succeeded. **The two passes are identical.** Reads are stable once the 8051 is held, so 10.1's explanation stands (running 8051 contends for RAM). Quirk: after writing `CPUCS = 1`, reading CPUCS back gave `0x00`; bit 0 apparently does not read back, but the hold clearly took effect. No device-side problems reported after release.
- **The dump is the real v8 firmware**, saved as `work/fw/kore2_v8_ram.bin` (untracked: it embeds this unit's serial). Bytes the loader never wrote hold power-up garbage, not zeros (zero count about 30 per KB, no 0xFF), so addresses outside the image are not usable as padding. Do not compare byte for byte with v10 across gaps.
- **Layout matches v10** (same toolchain, same structure, code shifted): interrupt vectors at `0x00..0x5b` (`02 00 56` reset; `02 09 f0` INT0; `02 0a 17`; `02 0e 04`; `02 1f 00` autovector table at `0x1f00` as in v10; `32` reti elsewhere). Device descriptor at **`0x166`** (v10: `0x160`); strings: `Native Instruments` `0x1e0`, `Kore controller 2` `0x206`, `Highspeed` `0x22a`, `Fullspeed` `0x23e`, serial field `0x252`.
- **EP0 request jump table at `0x330`, 12 entries** (requests 0..11); entries 2, 4, 5, 7 go to a common stall at `0x58e`; others `0x454, 0x4e5, 0x553, 0x354, 0x43a, 0x41d, 0x400, 0x41a`. Matches v10's shape (v10 stalls everything `>= 0x0C`; not yet checked for v8).
- **EP1 command dispatch table at `0x7fd`, 16 entries**: 0 `0x82d`, 1 `0x894`, 2 `0x8e4`, 3 `0x8ee`, 4 `0x8fd`, 5 `0x8f8`, 6 `0x93d`, 7 `0x94e`, 8 `0x907`, 9 `0x938`, 0xb `0x9b8`, 0xc `0x997`, 0xf `0x9ce`; 0xa, 0xd, 0xe, `0x9dc` (default). **Cmd 0 exists in v8** (handler `0x82d` starts by reading EP1 OUT bytes 1 and 2 at `0xe781..0xe783` and the `addr8` pattern looks like v10's raw I2C). That means the raw I2C command is available on the stock firmware, so no RAM load is needed to use it. Not yet read in detail or tested. [inferred]
- Since a full copy of the stock firmware is now in hand, the EEPROM dump is no longer needed to know what v8 does. The "no EEPROM dump yet" rule is unchanged.

### 10.3 v8 EP1 cmd `0x00` read in full [read]
v8 `0x82d` is the same routine as v10 `0x847` (same instructions, different scratch IRAM and call targets): `r3 = EP1OUT[1]` (addr8), `r4 = [2]` (len), `r5 = [3]` (nostop). If `len >= 0x3e` the reply is `00 01` (length 2, status 1). If `addr8` bit 0 is set (read), it calls the I2C read helper `0x0c34` with the reply buffer at `0xe7c2` (status goes to `0xe7c1`, reply length `2 + len`); otherwise the write helper `0x0be3` sends `[4..]` from `0xe784` (`len` bytes, `nostop` flag). The helpers drive the FX2 I2C registers directly (`I2CS 0xe678`, with the `0x80` START bit, polling `DONE` bit 0 and `ACK` bit 6). **There is no address filter: any 8-bit address goes out on the bus, including the EEPROM's.** So the stock v8 can be asked to read or write U101 with a 4-byte packet; that is the way to read it later (still not now). Status codes seen in code: 1 (len too long), 0 (ok), else the helper's failure code.
`tools/kore2_i2c` (0.5.0) uses only reads of `0x23..0x27`.

### 10.4 Result: `kore2_i2c 0.5.0` on the tester's unit (v8, controls untouched) [measured]
- **The raw I2C passthrough works on stock v8.** `scan` (1-byte read of each address): `0x23`..`0x27` all returned status 0 (ACK). So all five panel PSoCs answer at 7-bit `0x23..0x27`, confirming the addresses from the v10 image.
- `snapshot`: **a bare read (no register write first) from `0x23` x16 returned exactly the payload of the device's own `02 READ_ERP` reply**: `4d 95 df fc 30 21 c2 ac fc cd 8f 38 00 e8 8a c5`. So `02` is a plain 16-byte read from `0x23`, as the v10 disassembly said, and the encoder report is 16 bytes (eight pairs). The 33-byte `02` reply carries those 16 bytes followed by 16 stale/zero bytes. Encoder values differ from the first capture (`2e 66 c3 f8 ...`), so the raw positions are not fixed across sessions (they are relative to power-up or free-running).
- `0x24` x7 (`READ_IO`) and `0x27` x9 (`READ_ANALOG`) read all zeros with nothing pressed or plugged in, matching `04` and `03`. `0x25` and `0x26` (the LED chips, written by `0c`) read `00` on a 1-byte read.
- **A 1-byte read from `0x23` returned `4d`, the same first byte as the long read**, so the chip streams from a register pointer that resets to 0 on a new transaction (or the read starts at register 0 by default). [inferred]
- Not yet known: whether registers beyond 16 bytes exist on each chip, what the PSoCs report as identity/version, and the write-side register map (config via `0f`, LEDs via `0c`).

### 10.5 Result: `kore2_info` after `dump-held`, and 32-byte reads (`kore2_i2c 0.5.0`, tester's unit, 2026-10-31) [measured]
- **`kore2_info` after the earlier `dump-held`:** enumerates, answers EP1 `01` with the same 15 bytes as before (`01 08 00 02 08 03 20 00 00 00 00 00 01 01 02`, fw 8). So the hold/release left the 8051 and the EP1 path working. What the LEDs, LCD and knobs did afterwards was not reported, and neither was whether `snd-usb-caiaq` re-attached.
- **`read 0x23 32`:** status 0; bytes 0..15 are the encoder block (`fc f2 8e bb 39 42 4d d0 fb d0 a9 3d 39 b0 ca fa`), **bytes 16..31 are all zero**. So the encoder PSoC exposes a fixed 16-byte block and returns zeros past it: no wrap, no repeat, no ID or version bytes in this range. Values differ again from both earlier captures (free-running positions; whether any knob was touched during this run was not stated).
- **`read 0x24 32`:** status 0; **bytes 0..15 are zero**, bytes 16..31 are `00 07 00 06 00 04 00 05 1b 89 1c 69 19 71 1a 7a`. So the IO PSoC has data well beyond the 7 bytes the firmware reads. Read as **eight big-endian u16**: `0x0007 0x0006 0x0004 0x0005` then `0x1b89 0x1c69 0x1971 0x1a7a` (7049, 7273, 6513, 6778). Eight values is the number of knob-touch sensors, and the second group has the look of capacitive raw counts (similar high bytes, varying low bytes), so the **working guess is per-channel touch-sensor data** (raw counts, baselines or deltas). Which group is which, the byte order, and the channel-to-knob mapping are untested; BE is chosen only because the high bytes of each group line up. [inferred]
- **Not a mirror of the config write** [inferred]: the firmware's power-up write to `0x24` is `10 6e×7 …` (register `0x10` onwards), but offsets 16.. read back `00 07 …`, not `6e`. Either the read stream is a different map from the write registers, or v8's defaults differ from v10's; I have not checked v8's default.
- **`read 0x25 32` and `read 0x26 32`:** status 0, all 32 bytes zero. Reading the LED chips is harmless and returns nothing useful (they look write-only).
- **`read 0x27 32`:** status 0; all zero **except byte 15 = `0xd0`**. Earlier 9-byte reads were all zero, which is consistent (offset 15 is past the 9 bytes). A single constant byte this far in could be an ID, a version or a calibration value, or a changing reading. One sample cannot tell; repeat reads are needed.

### 10.6 Results: `kore2ctl record` captures (tester's unit, v8, `captures/*.txt`, 2026-10-31) [measured]
Twelve files in `captures/`: idle, buttons, wheel, touch, knob1..8. Every file stops well before its nominal length (e.g. touch 12 s of 40, buttons 30 s of 60) because `record` ends on Ctrl-C and the tester stopped it once done; the idle file runs the full 60 s. Decoded two ways that agree: `analysis/knob_model.py` and the libkore2 C code (a replay harness linking `kore2_proto.c` and `kore2_knob.c`, no libusb).
- **Report triggers (C7).** `04` (IO) arrives about every **1.0 s** and `03` (analog) about every **1.18 s** even at rest, so they are timer heartbeats as well as on-change reports. `02` (encoders) is sent only when a raw byte changes: 16 reports in 60 s at rest, 20 to 45 per second while a knob moves (knob 4: median gap 22 ms, 90th percentile 60 ms, max 878 ms). Button and touch changes arrive immediately as `04`.
- **Stale tails confirmed.** The last byte of a `04` reply equals byte 7 of the previous `02` payload, and `03` bytes 10..15 equal `02` payload bytes 10..15. A parser must ignore bytes past the real block (IO 7 bytes, analog 9, encoders 16).
- **Idle jitter (C2).** Encoder bytes move by 1, rarely 2, counts at rest; 16 reports in 60 s. The libkore2 filter turns all of that into **zero knob events** (threshold 9 is fine). The 4 `ANALOG` events seen in the replay are the one-off first sample, all zeros.
- **Knob pairs (C1).** In each knob file exactly the two bytes the table `(7,5) (12,14) (15,13) (0,2) (3,1) (8,10) (11,9) (4,6)` predicts move, in order knob 1..8, so **`k2_knob_pair` is right for all eight**. Each pair is two triangle waves a quarter period apart. **The raw range is 0..254, never 255**: the top is rounded off at 253 (369 samples at 253, 76 each at 252 and 254), the bottom reaches 0. So the NI-code test for a pinned byte (`0xFF`) would not fire at the top rail on this unit.
- **Decode agrees with the waveform.** For each knob, the decoded path length in turns matches half the number of times byte `a` crosses 127, within 0.5 (e.g. knob 1: 4.71 vs 5.0). So one triangle period is one unit of `decode`. The two decoders agree: knob 1 net +0.94 turns in Python is -375 steps in C, i.e. 400 steps per decode unit with the NI negation. Largest single report about 40 steps, so the +-200 cap was never reached.
- **Sign (settled by the tester):** the slow turn was clockwise and the fast return counter-clockwise. libkore2 (with NI's negation) reports the slow phase as positive steps, so **clockwise = positive** as the library stands, and no sign change is needed. [measured]
- **Steps per physical turn (open, with a lead).** Clockwise slow phase, summed positive libkore2 steps per knob 1..8: 753, 728, 727, 1174, 746, 780, 745, 874 (events 266 to 419). Six of eight lie within 727 to 780, which looks like the same physical motion each time (knob 4 and 8 overshot, knob 4 also had a finger on its neighbour). If that motion was one full 360 degree turn, then **one physical turn is about 1.9 decode units (about 750 steps), not 1.0 (400 steps)**: the pot may have two triangle periods per turn, or NI's 400 may be per half turn. The counter-clockwise return was 1093 to 2254 steps, so more than one turn. Unconfirmed until the tester says how far the slow turn really went. [inferred]
- **Touch mapping (C4), measured twice.** IO byte 3 bit for knob 1..8 (touched in order): **6, 4, 2, 0, 7, 5, 3, 1** (masks `0x40 0x10 0x04 0x01 0x80 0x20 0x08 0x02`). The knob captures show the same bit while each knob is turned, and the touch capture agrees. (Knob 3's file also shows bit 0 briefly and small movement on knob 4's bytes: a finger on the neighbour.) Press and release reach the host in about 0.4 to 0.9 s of a touch; real latency is not measured (no reference event).
- **Buttons (C3).** 21 distinct bits fired, each press 0.29 to 0.45 s long. Order of bits: byte 2 `3 2 1 0 4 5 6 7`; byte 1 `3 2 0 7 6 5 4`; byte 0 `2 6 4 0 3 5`. **Never seen: byte 1 bit 1 and byte 0 bit 1 (and byte 0 bit 7, the expected spacer).** The tester's description of the press order (chat, translated from Greek): "all the buttons starting from the top, then the bottom ones, then I think the arrows, then stop play rec". That fits byte 2 as two rows of four (the eight softkeys, `3 2 1 0` then `4 5 6 7`), byte 1 bits `3 2 0` as three arrow presses (Left, Up, Right in the notes' naming; **Down, bit 1, did not register or was not pressed**, the tester was unsure about the arrows), and byte 1 bits `7 6 5` as **Stop, Play, Record, which matches the notes' table exactly**. Bit 4 (Listen) follows Record in the data and is the one that bounced; the tester did not name it. The six byte 0 presses (`2 6 4 0 3 5`: Control, Sound, View, Menu, Enter, Esc by the Linux comments; the F1/F2 names elsewhere are only key codes) are not covered by that description; the order for them is still to be asked. Byte 0 bit 1 ("lcd backlight") probably has no physical button behind it, so its silence is expected. Mapping is confirmed for the transport trio and consistent for the rest. **Contact bounce on one press** (byte 1 bit 4): on 19318, off 19332, on 19334, off 19395, on 19397, off 19578 ms, with 2 ms gaps. The firmware does not debounce buttons, so a host debounce of about 20 ms on release edges would merge it. All other presses were clean.
- **Wheel (C5).** IO byte 4 is an 8-bit counter that changes by exactly 1 per click (one report per click at about 1 click per second). First direction (presumably right) **decrements** the byte (00 to ff to f7, 9 clicks), the return increments it (f7 to ff, 8 clicks). With libkore2's negated delta, right = +1. The counter keeps its value between sessions (the touch capture starts at `ff` where the wheel capture ended), so the host must take the first value as a reference, not as zero. Clicks per report at speed, and the 9/8 vs 10/10 click count, are open: the tester should say how many clicks they made.
- **libkore2 0.2.0 follows from these captures** (offline, `make -C libkore2 test` replays `libkore2/tests/data/`): touch events now carry the knob index through the measured bit table; button releases are debounced (20 ms, with a poll API so a release is not held until the next 1 s IO heartbeat); the wheel already used its first sample only as a reference. A trial of the knob filter with 253/254 treated as the top rail changed only 2 to 4 accepted samples per knob and no totals, so the filter is **unchanged**. Not changed: steps per turn (open).

### 10.7 Offline: v8 vs v10 comparison, and who answers `0xA0` [read]
Both images disassembled with radare2 (`-a 8051`) and compared as streams of instruction shapes (numbers masked), v8 `0..0x0fe4` against v10 `0..0x1225`. Bytes beyond v8's `0x0fe4` up to the `0x1f00` vector table are power-up garbage, not code.
- **94% of v8's code (2052 of 2179 instructions) matches v10's.** What v10 adds (v8 has none of it): the **touch debounce and tick** block (`0x0a08..0x0bec`, about 294 instructions, plus the 8-entry touch-bit table init at `0x00b7` and a 7-byte copy loop at `0x0cb6`), and a small EP0 check at `0x040d` (index range test on a request, stalls if out of range). So **v8 passes the knob-touch bits straight through, with no firmware press/release timers**; the long delays described in section 4.3 are a v10 property. The 20 ms to 0.9 s touch timings in the captures (10.6) come from v8 and have no firmware debounce. [read; the touch inference rests on v8 having no matching block, not on tracing every v8 path]
- **Descriptors:** device descriptor `bcdDevice` 8 vs 10, otherwise identical. High-speed config identical except MaxPower (v8 `0xc8` = 400 mA, v10 `0x69` = 210 mA). **Full-speed config** (v8 at `0x1ba`, v10 at `0x1b4`): v10 MaxPower `0x28` = 80 mA; v8 `0xee` = **476 mA**, and v8 stores it with descriptor type `07` (other-speed) where v10 stores `02`. ~~Endpoints identical.~~ **Corrected during M1:** the full-speed endpoints differ in wMaxPacketSize: v8 declares **512** (`00 02`), v10 **64** (`40 00`). 512 is not allowed for bulk at full speed, so v8 on a USB 1.1 port is probably broken there and v10 fixed it; the clone uses 64. Also, v8 keeps every descriptor at an even address (a pad byte at `0x1b9` before the full-speed config), which the FX2's SUDPTR auto-transfer requires, so stock most likely answers GET_DESCRIPTOR through SUDPTR. [read]
- **A9 (interface protocol byte):** identical in v8 and v10: high-speed interface class/sub/protocol `ff/ff/00` (both alternate settings), full-speed `ff/ff/ff`. A driver can match on `ff/ff/ff` at the device level and ignore the protocol byte.
- **A3: who answers `0xA0`?** v8's setup handler (`0x0317`) reads `bRequest` from `0xe6b9` and, for any value `>= 0x0c` (`add a,#0xf4 / jnc / ljmp 0x058e`), jumps to the common stall at `0x058e` (sets EP0CS STALL). `0xA0` is `160`, so **v8's own code would stall it, yet the unit answered `0xA0` reads and writes of CPUCS (10.1, 10.2). So the FX2 core answers `0xA0` in hardware, never reaching the 8051's handler.** That matches Cypress's design (the firmware-load request is built into the core), and it is why the read returned live bus data while the 8051 ran. Consequences: (1) a replacement firmware does not need to implement `0xA0`, and the core keeps answering it while any firmware runs; (2) **v10's stall of all vendor requests does not block `0xA0` either**, so NI's "load only when `bcdDevice < 0x0A`" is the driver's policy, not a hardware limit, and a unit that reads `0x000A` should still accept a RAM load. The second point is expected from the same mechanism but has not been tested. [read for the v8 path; hardware behaviour inferred]

### 10.8 Result: M0 runs from RAM, and the core clock is 24 MHz (tester's unit, `kore2view` bench, libkore2 0.3.0, 2026-11-01) [measured]
Saved bench log `kore2view-log-20261101-213952.txt` (local, not in git). Device opened as `bcdDevice 0x0008`.
- **Every M0 check passed.** 256-byte pattern write and readback at `0x3E00` OK, original restored. `m0.ihx` (308 bytes at `0x0000..0x0138`) loaded, all 16,384 bytes read back identical; hold to verified release took 282 ms. Peek 1 (1 s later): `4b 32 4d 30 01 00 00 00 88 6f 01 00`, magic `K2M0`, boots 1, counter 94,088. Peek 2 (1 s later): boots 2, counter 188,037. A peek (hold, read 16 bytes, release) takes about 1 ms.
- **So, on v8:** `0xA0` RAM writes work (A2); the core runs our image from `0x0000` after the release; `CPUCS` hold and release restart it from `0x0000` while XDATA survives (the magic stays, boots counts up); and `0xA0` keeps answering while a non-stock image runs (the peeks), which 10.7 predicted.
- **Replug (rerun, 2026-11-02, log `kore2view-log-20261102-213942.txt`):** the first log was saved before the replug, so M0 was run again. Every check passed again (peek 1: boots 1, counter 93,923; peek 2: boots 2, counter 187,843, about 93,700/s), and after the replug the device reported input. Only stock can do that (M0 has no USB code), so **a replug restores the EEPROM firmware**. The bench judges this from input events, not from `bcdDevice`. [measured]
- **Core clock = 24 MHz.** M0's loop (`spin++` on a 32-bit XDATA variable, `fw/build/m0.rst` `0x00F9..0x011B`) is 64 instruction cycles on the FX2 core: 2× `MOV DPTR,#` (3), 8× `MOVX` (3 each with CKCON's reset stretch of 1), 6× `INC DPTR` (3), 4× `MOV Rn,A`, `ADD`, 3× `ADDC`, 3× `CLR A` (1 each), `MOV A,#` (2), `SJMP` (3). At 4 clocks per cycle that is 256 clocks per count. Measured: 94,088 counts in the 1,003 ms from release to the next hold (93,806/s), then 93,949 in 1,002 ms (93,762/s), i.e. **24.0 MHz to within the 1 ms log resolution**. [measured rate; cycle table from the FX2 TRM, inferred] 12 MHz is ruled out whatever the exact table: it would need at most 32 cycles per count, and the 8 `MOVX` and 6 `INC DPTR` alone take at least 34. 48 MHz would need 128.
- **Why 24 MHz, and what was wrong in 10.1.** v8's `hw_init` at `0x00EA` does `CPUCS = (CPUCS & 0x18) | 0x0A`, the same write as v10 (section 4.3): 24 MHz, `CLKOUT` on [read]. M0 never touches CPUCS, so it inherits that. Two consequences [inferred from the measurement]: (1) the host's `0xA0` write `CPUCS = 0x00` at release does **not** clear the clock bits (else M0 would count at about 47,000/s), and an 8051 reset does not reset them either; (2) an `0xA0` **read** of `0xE600` does not return the register: it gave `0x00` in stage 1 under v8 (which had set `0x0A`), after writing `01` (10.2), and before every hold in this log. That answers A4: do not use it to confirm a hold or to read the clock. The MIDI baud constants (31,250 at 24 MHz, section 4.3) fit.

### 10.9 Result: M1 enumerates as the clone (tester's unit, `kore2view` bench, libkore2 0.4.0, 2026-11-02) [measured]
Saved bench log `kore2view-log-20261102-214801.txt` (local, not in git; no serial inside). Stock read first as `bcdDevice 0x0008`, then `m1.ihx` (2,258 bytes at `0x0000..0x08D6`) loaded and verified.
- **Every M1 check passed except the replug, which was not done before the log was saved.** The device came back as `bcdDevice 0xA001` on a new address (5 → 6) **2,899 ms** after the release. Device, config, qualifier and strings 0–4 were byte-identical to stock apart from `bcdDevice`. The other-speed config differed only in the four wMaxPacketSize bytes (64 instead of v8's 512). The serial had the same length as stock's (34 B) and held the placeholder.
- **So the FX2 parts nothing offline could test work:** DISCON/RENUM hand EP0 to our code; the polled SUDAV/HSNAK handshake answers the host; a **high-speed** link was negotiated (flags `07`: high speed, configured, reconnected); **0 stalls in 23 SETUPs**; 2 bus resets (the normal pair for a Linux high-speed enumeration).
- **`0xA0` works while our USB code runs.** The peek (hold, read 146 bytes, release) read the debug block, and the release restarted M1, which renumerated again. So reloading without a replug should work. It was not tried, because the bench refuses to load while the clone is running.
- **Who sent the 23 SETUPs.** The trace holds the last 16. In order they are: the kernel's serial read (string 5), `SET_CONFIGURATION 1`, string 3 (alt 0's iInterface), `SET_INTERFACE 0/1`, string 4 (alt 1's iInterface), `SET_INTERFACE 0/1` again, and then the bench's own reads (device, config, qualifier, other-speed, strings 0–5). [measured] The likely senders [inferred]: the first `SET_INTERFACE` comes from `snd-usb-caiaq`, which matches on VID/PID, not `bcdDevice`. Its `init_card` sets alt 1, sends EP1 `01` and waits up to 1 s for the reply. M1 does not service EP1, so that probe should fail with `-ENODEV`, and the 1 s wait accounts for much of the 2.9 s return (1.5 s DISCON + enumeration + ~1 s + the bench's 200 ms polling). The second comes from kore2view's live source reopening the device (`k2_open` claims interface 0 and sets alt 1). A `dmesg` from the tester's run would confirm it. From M2 on, the clone answers `01`, so caiaq will bind to it.
- **A4, refined: an `0xA0` read of CPUCS returned `0x22` this time.** It returned `0x00` under v8 and M0. `0x22` is not the register: it would mean 12 MHz, and the 1.5 s `delay_ms` (calibrated for 24 MHz) would then take 3 s, longer than the measured 2.9 s return. `0x22` is the first byte of the last EP0 IN data M1 sent through `EP0BUF`: string 5's bLength (34). So the read most likely returns stale `EP0BUF[0]`, not CPUCS. [inferred] That fits the earlier `0x00`s if stock sends descriptors through SUDPTR, which does not use `EP0BUF` (10.7 argued SUDPTR from the even alignment). Whatever the source, a CPUCS read over `0xA0` is meaningless.

### 10.10 v8's EP1 dispatcher read in full, for M2 [read]
Read from the v8 dump (`work/fw/kore2_v8_ram.bin`, `r2 -a 8051`) to clone it; v10's (4.2) has the same shape.
- **`ep1_service` (`0x0788`, called from the main loop at `0x012B`).** The reply length (`r2`) starts at 0. If EP1 IN is free (`EP1INCS` bit 1 clear), at most one unsolicited report goes out, in the order MIDI (IRAM `0x42`) `0x071C`, IO (`0x20.3` and IRAM `0x34`) `0x075C`, encoders (`0x20.5` and `0x36`) `0x0772`, analog (`0x20.4` and `0x35`) `0x0746`. Each is reached by `ljmp`, so the pass ends there and no command is handled in it. Then, if `(EP1INCS | EP1OUTCS) & 0x02` (IN busy or OUT still armed and empty), it returns. Otherwise it zeroes `0xE7C0..0xE7FF`, copies `EP1OUTBUF[0]` to `EP1INBUF[0]`, sends commands `>= 0x10` to the exit, and jumps through the table at `0x07FD`.
- **Handlers.** `01` (`0x0894`) writes the 14 bytes after the echo, length 15. `02`/`03`/`04` (`0x08E4`, `0x08EE`, `0x08FD`) call the report routines, which write `EP1INBC` themselves (`0x21`, `0x21`, `0x09`); the exit then writes nothing more. `05` (`0x08F8`) sets length 1 and does nothing else. `09` (`0x0938`) sets length 0. `0b` (`0x09B8`) stores `EP1OUTBUF[1..3]` in IRAM `0x34` (IO), `0x35` (analog) and `0x36` (encoders) whatever the packet length, length 1 (v10 uses `0x18..0x1A`). `0f` (`0x09CE`) runs the two I2C config writes, length 1. `0a`, `0d`, `0e` and `0x10..0xFF` go straight to the exit.
- **Exit (`0x09DC`).** If the length is non-zero it is written to `EP1INBC`, then `EP1OUTBC = 0` re-arms OUT. Both writes are followed by three `nop`s, as are stock's EP0 byte-count writes. So every command, answered or not, frees OUT for the next one, and **commands with no reply still zero the IN buffer**, which is where the stale tails of later reports come from (4.1).
- **Setup (`ep_config`, `0x0704`).** `EP1INCFG = EP1OUTCFG = 0xA0` (valid, bulk), then `EP1OUTBC = 0`. OUT is armed once at boot and never again outside the exit above.
- **EP0 details met on the way.** `SET_CONFIGURATION` (`0x041D`) stalls values `>= 2` and keeps the value in IRAM `0x27`. **`SET_INTERFACE` (`0x041A`) only acknowledges:** it stores nothing and does not reset EP1's data toggles, and `GET_INTERFACE` (`0x0400`) returns IRAM `0x26`, which `SET_INTERFACE` never writes. The clone resets the toggles on `SET_CONFIGURATION`, `SET_INTERFACE` and `CLEAR_FEATURE(halt)`, as USB 2.0 asks. Whether stock's omission ever costs a host a packet has not been seen. [the omission read; any effect inferred]
- **Safe to send to stock:** `05`, `09`, `0a`, `0d`, `0e` and anything from `0x10` change no state. With `01` and `0b` they make up kore2view's M2 comparison script (fw/MILESTONES.md M2).

### 10.11 Result: first M2 run, stopped by a kore2view crash (tester's unit, `kore2view` bench under `sudo`, 2026-11-03) [measured, cause inferred]
Terminal output pasted by the tester; no log was saved because kore2view exited.
- **Stock v8's EP1 replies, measured, match 10.10's reading.** `0b 00 00 00` gives 1 byte (`0b`); `01` gives the 15 bytes `01 08 00 02 08 03 20 00 00 00 00 00 01 01 02` (as in 10.5); `05` gives 1 byte (`05`); `09`, `0a`, `0d`, `0e`, `10` and `ff` give nothing. `01` and `05` sent back to back give both replies, in order. 20 back-to-back `01`s all came back, in 12 ms. No reports were waiting after AUTO_MSG off. This is the reference the clone is compared with.
- **M2 loaded, verified and came back as `0xA002` after 2,106 ms** (M1: 2,899 ms). The descriptor dumps show stock's bytes with the agreed differences (`bcdDevice`, other-speed wMaxPacketSize 64).
- **Then kore2view exited** with Xlib's default error handler: `XI_BadDevice`, major opcode 131 (XInputExtension), minor 48 (`XIQueryDevice`), device id 13. It happened at the step where the bench opens EP1 on the clone, which detaches `snd-usb-caiaq`, so the clone's EP1 results were never printed.
- **Cause [mechanism reproduced offline; sequence inferred].** caiaq bound to the clone and registered its input device; the X server added it and SDL went to query it (SDL 3.2's X11 pen code calls `XIQueryDevice` on every new device); the bench's detach removed it first, the server answered BadDevice, and with no X error handler of SDL's in place Xlib exited. A scratch program querying a missing device id reproduced the same message and exit. Under M1 caiaq gave up (no `01` reply), registered nothing, and nothing crashed.
- **So caiaq most likely accepted M2's `01` reply** [inferred]: the input device only exists after `init_card` succeeds. The 0.8 s faster return than M1 fits caiaq no longer waiting 1 s for that reply. A `dmesg | grep -i caiaq` from the tester would confirm it.
- **Fix:** kore2view now installs an X error handler (`kore2view/src/x11guard.c`) that drops XInput's BadDevice and passes every other error on. SDL handles the failed query (it gets NULL and skips the device). The same race could have hit any replug, where the live source detaches caiaq from the returning stock firmware. The M2 run was repeated: 10.12.

### 10.12 Result: M2 passes, and `snd-usb-caiaq` binds to the clone (tester's unit, `kore2view` bench with the X11 guard, 2026-11-03) [measured]
Saved bench log `kore2view-log-20261103-222925.txt` (local, not in git; no serial inside).
- **All ten M2 checks passed, replug included.** Stock's replies to the script were the same as in 10.11. M2 came back as `0xA002` after **1,898 ms** at high speed (flags `07`, config 1, alt 1, 0 stalls in 30 SETUPs, 2 bus resets), with descriptors equal to stock apart from the agreed bytes. **Every one of the clone's EP1 replies equalled stock's byte for byte** (`0b`, the 15-byte `01`, `05`, silence for `09`/`0a`/`0d`/`0e`/`10`/`ff`, and `01` + `05` queued). 20 back-to-back `01`s all came back, in 10 ms (stock: 12 ms). After the replug the device reported input, so stock was back.
- **So the parts nothing offline could test work:** the EP1 BUSY rules, re-arming OUT after every command, and the data toggles across the host's `SET_INTERFACE` calls. No packet was lost or doubled.
- **caiaq binds to the clone [measured, from the clone's own trace; caiaq's code read].** The debug block counted 36 EP1 commands with 30 replies. The bench sent 32 commands, expecting 26 replies. The 4 extra commands, each answered, are two caiaq probes, one before the bench and one after it. caiaq's `init_card` (`module_src/device.c`) sets alt 1, sends `01`, waits for the reply, then reads the manufacturer and product strings. Its Kore 2 input setup (`input.c`) then sends `snd_usb_caiaq_set_auto_msg(1, 10, 5)`, i.e. `0b 01 0a 05`. The clone's trace ends exactly so. Its last SETUPs are `SET_INTERFACE` 0, 1, 0, 1 (unbind for the bench, the bench's claim, its release, caiaq's probe), then string 1 and string 2. Its last EP1 command is `0b` with 4 bytes `01 0a ..`, and its AUTO_MSG flags read io `01`, analog `0a`, erp `05`. caiaq only reaches that call after the `01` reply passes its checks. E5 answered.
- **The 1 packet drained** at the start of the clone's session is most likely the reply to the first probe's `0b`, left on EP1 IN when the bench detached caiaq [inferred].
- **A4 again: CPUCS read `0x24` before the peek.** That is 36, the bLength of string 2, which caiaq's re-probe read last over EP0. This is the third time the "CPUCS" read has matched the first byte of the last EP0 IN transfer (10.9), which confirms that the read returns stale `EP0BUF[0]`.
- The bench log does not show stderr, so it cannot tell whether the X11 guard (10.11) caught a BadDevice this time.

### 10.13 v8's input path read in full, for M3 [read]
Read from the v8 dump (`work/fw/kore2_v8_ram.bin`, `r2 -a 8051`) to clone it. v10's (4.3) is the same apart from the touch debounce, which v8 does not have (10.7).
- **Vectors.** INT0 `0x0003` → `0x09F0`; INT1 `0x0013` → `0x0A17`; UART `0x0023` → `0x0E04`; USB `0x0043`/`0x0053` → `0x1F00`. **Timer 0, Timer 1 and Timer 2 are `reti`**, and nothing else in the main loop keeps time. So **the heartbeats a host sees at rest (04 about every 1.0 s, 03 every 1.18 s, 10.6) come from the PSoCs** pulling their interrupt lines, not from the firmware. [read; the PSoC side inferred]
- **INT0 ISR (`0x09F0`).** Reads IOC. If **PC3 is high** it sets the IO flag (bit `0x20.3`) and **raises PE7** (`orl IOE,#0x80`); otherwise it sets the analog flag (`0x20.4`). Clears IE0. **INT1 ISR (`0x0A17`)** sets the encoder flag (`0x20.5`) and clears IE1. Both run in register bank 2 with interrupts briefly off.
- **`ports_int_init` (`0x0A2E`).** `PORTACFG |= 0x03` (PA0 = INT0#, PA1 = INT1#), IT0 = IT1 = 1 (falling edge), EX0 = EX1 = 1, PE7 low, both flags clear; then the touch config write to `0x24` (`10 6e×7 xx yy`, as in v10, 4.3), which is M4's. `hw_init` before it set `OEA 0x08`, `OEB 0xFF`, `OEC 0xF7` (PC3 the only input), `OED 0xFF`, `OEE 0xFF`, `INTSETUP 0`, EA on. After `ports_int_init`, `0x0E95` reads the IO block once (into `0x36D5`) and, if IO byte 2 bit 4 is set, picks the slow LED animation (4.3).
- **Block reads.** `0x0A7B`: `0x23`, 16 bytes, then clears the encoder flag. `0x0A8D`: `0x27`, 9 bytes, clears the analog flag. `0x0A9F`: `0x24`, 7 bytes, clears the IO flag, **then lowers PE7**. Each flag is cleared after the read, and the status the read returns is ignored. So an edge that arrives during a read is lost, and a report goes out even when the read failed. PE7 is high from the IO interrupt until the IO block has been read: most likely a handshake that tells the IO PSoC its data was taken. [read; the meaning of PE7 inferred]
- **Reports (`0x0746`, `0x075C`, `0x0772`) and commands 02, 03, 04.** Byte 0 is the code, the block is read straight into `EP1INBUF + 1`, and `EP1INBC` is set to 9 for `04`, 33 for `03` and `02`, each with three nops. The buffer is not cleared first, which is where the stale tails of 10.6 come from. Commands `02`/`03`/`04` call the same routines after the dispatcher zeroed the buffer, so their tails are zero. `ep1_service` (`0x0788`) sends at most one report per pass, and only when EP1 IN is free: MIDI, then IO (if `0x34` is set), then encoders (`0x36`), then analog (`0x35`). It reaches each one by `ljmp`, so that pass handles no command. A disabled kind keeps its flag.
- **I2C (`0x0C34` read, `0x0BE3` write, byte helpers `0x0B9C`/`0x0BC0`).** The FX2's own I2C controller (`I2CS`, `I2DAT`), in the TRM's read sequence: START, the address byte (NACK → status 2, bus error → 3), LASTRD for a 1-byte read, a dummy read of I2DAT, then each read returning a byte and clocking the next, with LASTRD before the second-last. Then interrupts off, STOP, the last byte read, interrupts restored, and a wait for STOP to clear. On an error it sets STOP and returns without waiting. **I2CTL is never written**, so the bus runs at whatever the boot left there: 100 kHz from reset, unless the EEPROM's config byte asked the boot loader for 400 kHz (U101 is unread; M3's debug block reports I2CTL). The dummy read lands at XDATA `0x0FB7`, a byte in v8's code area. ~~inside its startup helper~~ **Corrected in 10.15:** it is the pad byte between the 4-byte startup helper at `0x0FB3` and the animation table at `0x0FB8`, so nothing executes or reads it. Harmless, but still a bug. [read]
- **PE0 (main loop `0x0148`).** A 16-bit pass counter drives PE0: when the low 12 bits are 0, PE0 = NOT bit 12. So PE0 is high for 4096 passes and low for 4096. What it is wired to is not known (a board LED, or a keep-alive for a PSoC). [read; function unknown]
- **Not read here:** the UART ISR and MIDI-in report (M6), the USB ISR at `0x1F00` and the suspend handler `0x06D7` (fw-A polls USB and has no suspend handling yet).

### 10.14 Result: M3 passes; the clone reads the panel over I2C and reports it like stock (tester's unit, `kore2view` bench, libkore2 0.5.0, 2026-11-03) [measured]
Saved bench log `kore2view-log-20261103-235211.txt` (local, not in git; no serial inside). Image `m3.ihx`, 3,785 B, from commit `856d4ed`.
- **All twelve M3 checks passed, replug included.** M3 came back as `0xA003` after **1,898 ms** (as M2), at high speed (flags `07`, config 1, alt 1, 0 stalls in 30 SETUPs, 2 bus resets), and its replies to M2's EP1 script equalled stock's byte for byte again.
- **Stock's input reads, measured (AUTO_MSG off, panel untouched).** `04` gives 9 bytes, all zero after the code (no button or touch). `03` gives 33 bytes, all zero after the code (nothing plugged in, and the dispatcher's zeroed tail). `02` gives 33 bytes: the 16-byte encoder block `59 f7 28 67 00 5d 97 ed e2 cd cf 3a 24 9e 5e 07`, then zeros. **The clone's `04` and `03` equal stock's.** Its `02` has the same block except one byte: payload byte 10 is `d0` instead of `cf`, 11 s later. That is the idle jitter of 10.6 (1 count), on knob 6's pair `(8,10)`. **So the encoder positions survive the RAM load** [measured]: the PSoCs keep running through it and the clone reads the same absolute values.
- **Reports at rest, 5 s with AUTO_MSG `01 0a 05`:** stock `04` ×5, `03` ×4, `02` ×1; clone `04` ×6, `03` ×4, `02` ×2. Both fit the 1.0 s and 1.18 s heartbeats of 10.6, and the `02`s fit the jitter. **The clone has no timer, and it gets the same heartbeats, so they come from the PSoCs** [measured; 10.13 had it from the code only]. C7.
- **Debug block (peeked 9.7 s after the release, 7.8 s after the clone enumerated).** Interrupts: INT0 with PC3 high (IO) 8, INT0 with PC3 low (analog) 7, INT1 (encoders) 5. 8 : 7 is the ratio of the two heartbeats (1.18 : 1), and the counts fit the 8 to 10 s the clone ran, so **PC3 does sort INT0's two sources as v8's code says** [measured]. Sent (reports plus command replies): IO 8, analog 6, encoders 5. **I2C errors 0** (last status 0). Nothing pending. Last report `03`. The IO block read at boot was all zero. EP1: 41 commands, 35 replies, and AUTO_MSG io `01` analog `0a` erp `05`, which is caiaq's call again (10.12).
- **Pins: PA0 and PA1 high, PC3 low, both at boot and at the peek** (`03`). So no PSoC was waiting to be read when the clone started, and the pins-low rule of `inputs_init` did not act. PC3 was low (but see 10.16: it read high under M4, after an IO interrupt). Pulse or hold-until-read (B7) is still open: both look the same in a snapshot taken when nothing is pending.
- **I2CTL read `00`: the bus runs at 100 kHz** (`400KHZ` clear), with no errors. A CPUCS reset restarts only the 8051, not the I2C controller [TRM; not tested here], and neither v8 nor fw-A writes I2CTL, so this is the value the EEPROM boot left: **U101's config byte does not ask for 400 kHz, and stock runs at 100 kHz too** [inferred]. B8.
- **IOE `01`:** PE0 high (it toggles; this is one sample), PE7 low (no IO block waiting). What they drive is still unknown (B7).
- **Controls:** 26 s after the prompt the live view had decoded a button, a touch, a knob and the wheel from the clone (`bcdDevice 0xA003`). So libkore2 decodes the clone's reports. **Each control lit its own widget** (the tester's word, 2026-11-04; not in the log). After the replug the device came back as `0x0008` and reported input.
- **A4 again:** CPUCS read `0x24` before the peek (bLength of string 2, caiaq's last EP0 read).
- **The 1 packet drained** at the start of the clone's session is, as in 10.12, most likely left over from caiaq's session [inferred].

### 10.15 v8's output path read in full, for M4 [read]
Read from the v8 dump (`work/fw/kore2_v8_ram.bin`, `r2 -a 8051`) to clone it. v10's (4.2, 4.3) has the same shape at other addresses.
- **I2C write (`0x0BE3`).** `I2CS = START`, the address byte, then the data bytes from a pointer in IRAM `0x39/0x3A`, count `0x3B`, each through the byte helper `0x0B9C` (write `I2DAT`, wait for DONE, no ACK → status 2, bus error → 3). It stops at the first byte that fails. Then, unless the flag in IRAM `0x3C` is set, `I2CS = STOP` and a wait until STOP clears, after a failure too. Interrupts stay on. Only command `00` (`0x0885`) sets the no-STOP flag. Every caller ignores the status.
- **The writers put the register byte in the buffer themselves.** `0x0AFA` (LEDs) writes `0x20` at `ptr[0]` and sends 17 bytes to `(0x25 + n) << 1`. `0x0AE3` writes `0x10` at `ptr[0]` and sends 10 bytes to `0x24`. `0x0ACC` writes `0x10` at `ptr[0]` and sends 4 bytes to `0x27`.
- **`0c` (`0x0997`)** calls `0x0AFA` on `EP1OUTBUF` (n = 0), then on `EP1OUTBUF + 16` (n = 1). The second call overwrites LED 15's byte with `0x20` after the first write has sent it. On the wire that is `20` + LED 0..15 to `0x25`, then `20` + LED 16..31 to `0x26`. Reply length 1.
- **`0f` (`0x09CE`)** calls `0x0AE3` on `EP1OUTBUF` and `0x0ACC` on `EP1OUTBUF + 8`. On the wire: `10 buf[0..8]` to `0x24`, then `10 buf[8] buf[9] buf[10]` to `0x27` (4.2). Reply length 1.
- **Power-up touch config (`ports_int_init`, `0x0A45..0x0A78`).** It stores `0x6E` into XDATA `0x3600..0x3607` and jumps to `0x0AE3` with `0x3600`. The writer then puts `0x10` at `0x3600` and sends `0x3600..0x3609`: `10`, seven `6e`, and two bytes nothing initialised. No code writes `0x3609`. The only code that writes `0x3608` is a 1-byte write to `0x23` at `0x0AB4`, which nothing calls (v10's "init write to `0x23`", 4.3, is just as dead in v8). In the dump these two bytes are `8e de`, so on that boot knob 8's sensitivity was `0x8e` and `buf[8]` was `0xde` instead of NI's `02`. This happens at every power-up, before the host sends its own `0f`. NI's service sends `0f` on connect; Linux's `snd-usb-caiaq` never does.
- **Animation speed (`0x0E95`, after the boot read of the IO block into `0x36D5`).** IRAM `0x47` (the phase step) is `2` from `reset_entry` (`0x00CB`). It becomes `1` if IO byte 2 bit 4 (a softkey) is set at power-up. IRAM `0x44/0x45` (the phase) and `0x46` (done) start at 0.
- **Animation (`0x0EA7`, called once per main-loop pass from `0x0141`, after EP1 and the suspend check).** It returns at once when done. Otherwise, for each step *i* = 0..9, it computes `t = phase - 16 i` as a signed 16-bit value; v8 does this as `((phase >> 4) - i) << 4 + (phase & 15)`. If `t > 64` then `t = 128 - t`; if `t < 0` then `t = 0`. It writes `t` to the step's LEDs (table `0x0FB8`, four per step, `0xFF` = none; the table in 4.3) in a buffer at `0x36DD` (register byte, then LED *i* at `0x36DE + i`). A flag at `0x36DC` records whether any `t` was above 0. Then it sends the whole buffer with the `0c` writer (both chips) **on every pass**. After the send, if nothing was lit and the phase is not 0, it sets done. Then it adds the step to the phase. So each step's LEDs ramp `0 → 64 → 0` over 128 phase units, each step starting 16 units after the one before. **The peak value is 64 (`0x40`), one above the 6-bit range NI's host uses (0..63).** The run ends at phase 274 after **137 passes** (273 at step 1), with every LED at 0. [read; the pass counts computed, and checked against a byte-level model of this code in `fw/tests/test_outputs.c`]
- **D3 from the code.** The animation runs in v8 as in v10. A host `0c` during it is overwritten on the next pass, since every pass sends all 32 LEDs (the table covers all 32 indices). It ends by itself and never runs again until the next power-up. How long it lasts depends on the pass time, which is dominated by the two 17-byte writes: about 3.5 ms at 100 kHz (B8), so roughly 0.5 s. [read; the time inferred]
- **LCD reset (`0x0E70`, called from `hw_init`), for M5.** PC4 low, 12 nops, PC2 high, PC1 high, 12 nops, PC4 high. M3 and M4 do not call it; M5 does (10.17).
- **What fw-A changes (M4).** The power-up config is sent as NI's host would send it with the default sensitivity, `10 6e 6e 6e 6e 6e 6e 6e 6e 02`, instead of stock's seven `6e` and two stray bytes (fw/MILESTONES.md M4). Everything else is copied, including the `0x40` peak and the overwriting of a host `0c` during the animation. Command `00` stays unimplemented: it is the one path in stock that can write any address, U101 included.

### 10.16 Result: M4 passes; the clone drives the panel's LEDs and config like stock, and the LED map holds for all 32 indices (tester's unit, `kore2view` bench, libkore2 0.5.0, 2026-11-05) [measured]
Saved bench log `kore2view-log-20261105-174633.txt` (local, not in git; no serial inside). Image `m4.ihx`, 4,793 B of code and data in `0x0000..0x12C6`, from commit `fc62827`.
- **All fourteen M4 checks passed, replug included.** M4 came back as `0xA004` at high speed (flags `07`, config 1, alt 1, 0 stalls in 30 SETUPs, 2 bus resets). Its replies to M2's EP1 script equalled stock's byte for byte. Its `04` and `03` reads equalled stock's. Its reports at rest matched M3's exactly: stock `04` ×5 `03` ×5, clone `04` ×6 `03` ×4.
- **`0c` and `0f` on stock (v8) and on the clone:** each echoed one byte (`0c`, `0f`), as 10.15 read. That is the first time either command was measured on a device. NI's service sends both on every connect.
- **Every write was acknowledged.** The debug block counts 279 I2C writes and 0 failures: the power-up config (1), the animation (137 passes × 2), the bench's `0c` (2) and its `0f` (2). So `0x24`, `0x25`, `0x26` and `0x27` all ACK writes, address and every data byte, and the power-up config to `0x24` returned status 0. The clone's copy of the last `0c` (32 × `00`) and `0f` (`6e`×8 `02 03 03`) equals what the bench sent.
- **The startup animation ran to its end as read:** 137 passes, phase 274, step 2 (no softkey held), ended. This measures the pass count, not the time (D3). Whether it looked like stock's power-up sweep is not in the log.
- **The LED walk: the person pressed PLAY**, meaning that each of the 32 indices, set alone to 63, lit the control the screen marked. The marks come from libkore2's tables (the knob rings, the softkeys, the buttons, 25 = the wheel ring, 30 = the LCD backlight). **So D1 is answered: the LED map is right for all 32 indices**, on this unit. This rests on one person's judgement, with no per-index record in the log. The answer itself travelled through the clone's input reports (PLAY = IO bit 14).
- **Value 63 lights every LED visibly** (D2: the curve and what `0x40` does are still open).
- **The clone came back after 2,136 ms, and after 2,131 ms when the peek restarted it.** M2 and M3 both took 1,898 ms. **The ~235 ms more is most likely the animation** [inferred]. M4's main loop sends two 17-byte writes per pass (about 3.5 ms at 100 kHz, B8), and EP0 is polled between passes, so each stage of each control transfer during enumeration can wait up to one pass. Stock's main loop has the same order, so stock would enumerate just as slowly at power-up.
- **Pins at the peek: `0b`, PC3 high** (at boot `03`). Under M3 it read `03`, PC3 low, so "PC3 rests low" in 10.14 was one sample. Both times PC3 matched the source of the last interrupt: the last report was `04` (IO, PC3 high) here and `03` (analog, PC3 low) under M3. **So PC3 seems to hold the level of the last source until the next one** [inferred from two samples]. Nothing was pending, and PA0/PA1 were high. Interrupts this run: INT0 IO 9, INT0 analog 7, INT1 7. I2C read errors 0, I2CTL `00`, IOE `01`. The IO block at boot was all zero.
- **Encoders:** the clone's `02` differs from stock's by one count in payload bytes 1, 2, 8 and 10: idle jitter, as in 10.14.
- **A4 again:** CPUCS read `0x24` before the peek. **2 packets drained** at the start of the clone's session (1 under M3), again most likely left over from caiaq's session [inferred].
- **Controls:** 7 s after the prompt the live view had decoded a button, a touch, a knob and the wheel from the clone. After the replug the device came back as `0x0008` and reported input.

### 10.17 v8's LCD path read in full, for M5; and what M5 adds [read]
Read from the v8 dump (`work/fw/kore2_v8_ram.bin`, `r2 -a 8051`). v10's (4.3) has the same shape at other addresses (`lcd_write_byte` `0x109f`, `lcd_reset` `0x10b6`).
- **Command `08` (`0x0907`, table entry `0x0815`).** For `i` = 0 .. `EP1OUTBUF[2]` − 1 it takes `EP1OUTBUF[3 + i]` into IRAM `0x48`, puts `EP1OUTBUF[1]` (the type, read again for every byte) in DPL and calls the byte write. Reply length 1, the echo. **`n` is not checked:** above 61 it reads past the 64-byte OUT buffer into EP1 IN's buffer (`0xE7C0`, zeroed and holding the echo) and on into reserved space up to `0xE882`. NI's service sends at most 32 data bytes or 2 command bytes per packet (5.5).
- **Byte write (`0x0E59`).** Type non-zero: `orl IOC,#1` (PC0 high, data), else `anl IOC,#0xFE` (command). Then `anl IOC,#0xFD` (PC1 low), `mov IOD,0x48` (Port D = the byte), `orl IOC,#2` (PC1 high). So the byte is driven while the strobe is low and latched on its rising edge: an 8080-style write, PC1 = /WR, PC0 = A0. No delay, no busy check.
- **Reset (`0x0E70`, called once from `hw_init` at `0x0105`).** PC4 low, 12 nops, PC2 high, PC1 high, 12 nops, PC4 high. At 24 MHz each nop is 4 clocks, so the low pulse is about 2 µs. PC2 stays high for good, so if it is a chip select it is active high, or the panel ties it some other way [inferred]. Nothing else in v8 touches PC2 or PC4.
- **Stock never draws.** After the reset the controller holds whatever its power-up gives (display off, as far as a reset ST7565-class part goes), until the host sends NI's init through `08`. Under Linux's `snd-usb-caiaq`, which never sends `08`, the display stays dark.
- **What fw-A copies (M5, `fw/common/lcd.c`):** the reset in the same place (before the interrupts and the PSoC reads), the port directions, the byte write instruction for instruction, and `08` with its reply. **One change:** `08` stops at the packet's end (61 bytes) instead of reading on.
- **What fw-A adds (M5, `fw/common/splash.c`, its first feature stock does not have).** At each start the clone sends NI's init itself, from the host's table in 5.5: `E2 A1 C8 A2 2C`, 131 ms, `2E`, 131 ms, `2F 27 81 2D A6 88 EF` (contrast 45, OpenKoreBridge's default; NI's is not known). It then clears all 132 columns of the controller's 8 pages and switches the display on (`AF`, NI's last command, moved after the clear). Then it draws five animated scenes with messages, about 15 frames a second, at NI's column offset (visible x = controller column x + 4), until the host sends its first `08`; from then on the LCD is the host's, as on stock. Timer 0, polled with no interrupt (16 bits at CLKOUT/12 = 2 MHz, so a tick every 32.768 ms), paces it. A frame is drawn in one main-loop pass and sent one page (131 bytes) per pass. Once the startup animation has ended it also lights the backlight (LED 30 at `3f`, one write to `0x26`), unless the host has sent a `0c` by then.
- **The 8051's limits met on the way.** M4 leaves 41 of the 128 directly addressable bytes free, and SDCC's small model gives every function's parameters and locals their own bytes there. The drawing code therefore passes its arguments through one shared block in indirect RAM, keeps its scenes' variables in XDATA, avoids the library's multiply, divide and modulo in the drawing routines (tables, shifts and counters instead), and keeps every drawing routine a leaf so their locals overlay. M5's image is 11.7 KB, so it gets its own memory split (code to `0x37FF`, XDATA `0x3800..0x3DFF`); M0–M4 keep theirs.
- **A host-side consequence: every `08` must have its echo read before the next one is sent.** Stock's dispatcher (10.10) handles no command while EP1 IN still holds a reply, so an unread echo blocks the next OUT packet until it times out. `snd-usb-caiaq` and NI's service always keep an IN read pending; libkore2's LCD sender did not, and from 0.6.0 reads each echo. [read; the stall itself not seen on the unit]
