# KORE 2 hardware

What is on the two boards, read from the teardown photos in `reference/kore2teardown/` (untracked) and from the user's continuity checks. Nothing here is a traced schematic: the pinout and the PSoC programming headers are still open. Firmware-side facts (I2C addresses, port use) are in `FIRMWARE_NOTES.md`.

## Inventory

Two boards: the **front panel board** (silkscreen `KORE2 v0.5`, `caiaq`, `XD-102`, `E193079`, `H0329R`) and the **main board** (only partly photographed).

Main board:
- **U100 = Cypress `CY7C68013A-100AXC`**, an EZ-USB FX2LP in a 100-pin TQFP (date code 0707). It is an 8051 core with a USB 2.0 engine and 16 KB on-chip RAM, **no on-chip flash**. Code is loaded from an external I2C EEPROM or downloaded by the host over USB. **U101 is the likely boot EEPROM** (see below). This is the likely target for "bare-metal C/asm": the toolchain would be SDCC or Keil C51 plus 8051 asm.
- **U400 = `CY8C21534-24PVXI`** (PSoC 1, M8C core, SSOP-28) with header `PROG5 (U400)`.
- **U300 = optocoupler** (marking `6N137`, probably MIDI IN) with `R500/R501/C500/D500`. `D500`, `D7`, `D8`, `D13`-`D18` and similar are SOT-23 diodes marked `JSW72`.
- **U101 = Atmel 24C64-class I2C EEPROM** (SOIC-8, top marking `ATMLH706 / 64C 1 / P6H6467`). It sits just left of the USB connector, a few mm from U100, with `C16` next to it. The part number comes from the marking only. Its SDA/SCL pins are **confirmed wired to U100's SDA/SCL** (pins 30/29, see below), so it is the FX2LP's I2C/boot EEPROM. The write-protect pin is **not** yet traced; `multimeter-u101.md` has the tester's steps for it, the address pins and JP2. Read over I2C on 2026-11-08 (`fw/eedump`, FIRMWARE_NOTES 10.24): it answers at 7-bit **`0x51`** with two address bytes, so A2 A1 A0 = 001, and it is an **8 KB** part (addresses wrap at `0x2000`); it holds a `C2` boot image of v8 (4,183 bytes) and is `FF` after that. Photos: `17-41-22-877_002`, `17-47-17-550`, `17-50-22-337`, `crystal`.
- **Q1 = metal-can crystal marked `24DBBJK3`**, almost certainly 24 MHz (the FX2LP's standard clock), with `C13`/`C14` load caps. The frequency is not printed in plain form, so confirm with a scope or counter.
- **Power and USB**: a USB-B connector sits on the board edge. The nearby power section has **U102** (SOT/MSOP-8 marked `LTCNX 7G83 e3`, a Linear Technology-style switcher, part unidentified), inductor `L3` marked `5R6`, diodes `D1`/`D3`, tantalums `C10`/`C11`, and ferrite/inductor parts `L12`/`L13` by the USB connector. In one photo a label reads `U1`, in the others `U102`. Treat the designator as uncertain.
- **`JP2`**: a 2-position header with a **fitted jumper**, between the EEPROM and the USB connector. **Its cap is on the SDA net** (multimeter, received 2026-11-16, `multimeter-u101.md`: it beeps to U101 pin 5, and reads open to SCL and to the USB shell, and as SDA does to WP, A0, VCC and GND). **With the cap off the FX2 does not see U101 at power-up** (2026-11-16, `multimeter-u101.md` "JP2 with the cap off", FIRMWARE_NOTES 10.26): the unit enumerated as Cypress's bare `04b4:8613`, and as the KORE 2 again with the cap back on. So JP2 is the boot-EEPROM disable, the hardware rescue switch. Whether the cap is in series in SDA or carries SDA's pull-up is open (the cap-off readings were not sent); in the second case the PSoCs lose the bus with the cap off too. The cap stays on except for a rescue or a test the owner allows.
- **U101's straps** (same readings): **pin 7 (WP) is tied to GND, so the EEPROM is not write-protected by the board**; A0 is tied to VCC and A1, A2 to GND (address `0x51`). SDA shows about 1 kΩ to VCC, probably its pull-up [inferred]. The USB connector's shell is not joined to the board's ground for DC.
- **U100 pinout (CY7C68013A datasheet Figure 4-3, 100-pin TQFP, shared by the user)**: pins 1-30 on the left, 31-50 on the bottom, 51-80 on the right, 81-100 on the top (datasheet orientation). Key pins: `XTALOUT`=10, `XTALIN`=11, `DPLUS`=17, `DMINUS`=18, `SCL`=29, `SDA`=30, `RD#`=31, `WR#`=32, `RESET#`=77, `WAKEUP#`=79, `CLKOUT`=100. This package has **no `EA`, `PSEN#` or `OE#` pins** (those exist only in the 128-pin package; the user also shared that figure, Figure 4-2, and its numbers such as SCL/SDA = 36/37 do **not** apply to U100).
- **Pin 1 location (`17-54-55-298_002`)**: the package dot is at the lower-left of the body, so pins 1-30 run left to right along the bottom edge (the long side) as seen in that photo, and pins 29/30 (SCL/SDA) are at the bottom edge's right end. The continuity result below is consistent with this.
- **Confirmed by the user's continuity check**: U100 pin 30 (SDA) ↔ U101 pin 5 (SDA), and U100 pin 29 (SCL) ↔ U101 pin 6 (SCL). So U101 is on the FX2LP's I2C bus and is the boot EEPROM. Its address (`0x51`) and contents were read on 2026-11-08 (FIRMWARE_NOTES 10.24). In the photo this is the parallel trace pair running from U101's right side to U100's lower-right corner. A second diagonal pair runs from beside the USB connector (near JP2) to the bottom edge around pins 17/18, which are probably the USB D+/D- pair, not JP2's signals. JP2 disables the boot EEPROM when its cap is off (FIRMWARE_NOTES 10.26).
- **`LED31 (DNP)`** is an unfitted LED footprint near U100's top-left.
- A crystal sits near U100, and there are `+3.3V`/`GND` pads (`SV4`) and a white FFC connector (its destination is not established by this close-up).

Front panel board (all within the `KORE2 v0.5` photos):
- **U203, U204, U205, U206 = four more `CY8C21534-24PVXI`** PSoC 1s. Each has a 5-pin `PROGn (Uxxx)` through-hole header footprint, apparently intended for ISSP programming (`PROG1`=U205, `PROG2`=U206, `PROG3`=U203, `PROG4`=U204). `PROG6 (U600)` is also present, but U600 is **unpopulated** (SSOP pads only).
- **U200, U201, U202 = three `NXP 74HC165D`** 8-bit parallel-in shift registers, probably for button scanning. They sit next to buttons SW9-SW22 and many 10k resistors.
- 8 rotary encoders (`ERP1`-`ERP8`, metal-bodied; exact part and push-switch capability unconfirmed), the large `ALPHADIAL` encoder, about 22 tactile switches (`SW1`-`SW22`), LED designators extending to `LED48` (not a count of fitted LEDs; some footprints are empty), and a `Q3`/`Q5` transistor pair, probably for the backlight.
- `SV1`: a row of about 13 pins with `SDA`/`SCL` silkscreened on two of them. Likely a board-to-board connection with I2C signals; routing and electrical characteristics remain unverified.
- Tantalum caps `C54`, `C55`, `C66`, and `JP1` with a white/red wire pair that feeds the LCD backlight.
- LCD: a white-backlit module marked `BLD840-6U0R 50-20248-0A` with an orange FFC to the board.

Inference to verify on hardware: the FX2LP is the USB device and runs the caiaq protocol, while the PSoCs handle panel input and LED control. The `SV1` I2C bus probably links the two sides, but nothing in the photos or repo confirms this or the real I2C addresses.

## Units

Two units have been measured. Both boot v8 from U101, and their U101 images are the same apart from the serial (`OPEN_QUESTIONS.md` A5).

- **The tester's unit:** every panel control works (FIRMWARE_NOTES 10.6, 10.14, 10.16).
- **The owner's unit** (from 2026-12-02; panel read on the command line with `kore2ctl record`, `captures/owner-*.txt`) has two faults:
  - **F1 is stuck closed.** Bit 4 of IO byte 0 is set from power-up (M4's IO block read at boot: `10 00 00 00 ef 00 00`) and stays set: one drop of about 12 ms in a pass over every button under stock, no change in three presses under M4. The owner confirms the button is broken. A host or firmware sees F1 held for as long as the unit runs.
  - **Knob touch does not reach through this unit's knob caps, which are not NI's (the owner).** IO byte 3 read `00` in every IO report: 123 under stock with every knob turned, 103 under M4 with every knob top touched, 62 with a hand on the case (laptop on mains). M4's power-up touch config reached the PSoC (status 0; 275 I2C writes, 0 failed). With knob 2's cap pulled off, a finger on the bare shaft set knob 2's touch bit (IO byte 3 bit 4) for the five reads the touch lasted (raw reads of I2C `0x24` under stock, `captures/owner-touch-raw-20261202.txt`). So the sensing works and these caps do not couple a finger to the shaft; NI's caps, or caps made conductive to the shaft, should restore touch [inferred]. C11.
  - **LCD contrast:** under fw-B the display was poor at contrast 45 (the `81` command's value, 0..63; OpenKoreBridge's and M5's). Swept 0..63 by eye on a test card, the owner kept 17, now fw-B's default (`midi/MILESTONES.md` B4). The tester's unit has not been judged.
  - Everything else works: the other 21 buttons (one clean edge per press, no bounce), all eight knobs in both directions, the wheel. The four jacks read 0 with nothing plugged in.

## Additional photo observations and probing landmarks (2026-10-28 pass)

These are visual observations, not a traced schematic. Photo references below use the timestamp suffix from the index.

- **Programming access:** front-panel `PROG1`–`PROG4` and `PROG6` are bare five-hole footprints, not fitted pin headers. The silkscreen explicitly names the associated IC. `PROG5 (U400)` is only partly in frame on the main board. No signal order or pin-1 numbering is established; do not assume identical physical orientation between headers.
- **Unfitted circuitry:** `16-57-14-963_003` clearly shows bare U600 pads, an empty `C60` footprint, and empty `LED46`/`LED48` and `R111`/`R112` footprints. A separate six-hole row sits below U600, alongside PROG6; its function is unknown. U600 is a provision for an IC, not evidence of a sixth installed PSoC.
- **SV1 landmarks:** `16-57-14-963_004` places the `SDA` and `SCL` labels at two adjacent joints next to U206/PROG2 and C54/C66. These are useful candidates for bus probing, but the photo does not establish connector numbering, bus voltage, pull-ups, clock rate, or which controllers share those nets. Treat the board-to-board role as provisional until continuity is checked.
- **Power access:** `17-09-17-671` shows SV4 as two large plated holes individually labelled `GND` and `+3.3V`. The front-panel overview (`16-54-52-045_006`) also shows a small pair of holes labelled `GND` near U201/U202. Neither establishes the supply voltage of every IC or programming header.
- **FX2 landmarks:** `17-08-25-196` shows the U100 package orientation dot and nearby C17/C31. The metal-can part beside it is `Q1`, a crystal marked `24DBBJK3` (see `crystal.jpg`). The circular two-hole `(DNP)` footprint is `LED31`, an unfitted LED.
- **Main-board small parts:** `17-08-25-196_002` resolves the top marking of U405 as `JAJR`, with R110/C59 above it and R107/C58/R106 nearby. C57 and R99 footprints appear empty. This is insufficient to identify U405's function. It is not the boot EEPROM: that is U101. U300's body marking in `17-09-17-671` reads `6N137`; MIDI-input use remains an inference from placement next to the rear connectors.
- **Display wiring:** the whole-panel overview shows the orange LCD flex disappearing behind the panel PCB and a separate red/white pair running to the backlight connection. It does not prove which board terminates the flex. The backlight label (`17-01-15-240`) reads `BLD840-6U0R 50-20248-0A` (the `0`/`O` glyph in the first code is ambiguous). This label does not identify the LCD controller chip.
- **Control/LED limits:** the eight metal-shaft controls and the distinct alphadial assembly are visible, but photos alone do not establish quadrature versus analog sensing, touch sensing, or integral push switches. Discrete LEDs are visible beside controls; an LED-ring topology is not established. Physical LED designators must not be equated with the 32 host-protocol LED indices.

The user reports that the reverse side of **neither board has any routed traces** (not photographed, so unverified by Claude). Signals are therefore expected to be traceable from the top side, but a hidden inner layer is still possible when a trace goes into a via and doesn't re-emerge. Next hardware work should **trace U101 to U100's SCL/SDA and check JP2**, trace SV1 and the programming footprints, measure the crystal frequency, and capture bus activity under stock firmware. Before writing anything to U101 or the PSoCs, read out and keep a backup of the stock contents (an in-circuit EEPROM read works with U100 held in reset, or by lifting the chip's pins only if necessary). The current photos do not supply a firmware-ready pin map or a verified boot/recovery path.

Photo index (all in `reference/kore2teardown/`, names are `signal-2026-10-28-HH-MM-SS-mmm[_NNN].jpg`):
- `16-54-52-045` to `_004`: close-ups of the front panel, with encoders, U204, U203/U205, `PROG1/3/6`, the 74HC165s and the alphadial area.
- `16-54-52-045_005`, `_006`: whole front panel board next to the case, with the LCD.
- `16-57-14-963` to `_004`: macro shots of U204, PROG3/PROG1/U203, U600 pads and PROG6, and U206/PROG2/SV1.
- `17-01-15-240`: LCD backlight panel label.
- `17-05-21-088` to `_006`: U200 (74HC165), U205, U206, U204 (CY8C21534), U201/U202 (74HC165), U203.
- `17-08-25-196`, `_002`: **main board**, U100 (FX2LP) and U400 (PSoC) with a white FFC connector.
- `17-09-17-671`: main board optocoupler U300.
- `17-41-22-877_002`, `17-47-17-550`: U101 EEPROM, JP2, power section (U102, L3, D1) and Q1 from different angles.
- `17-50-22-337`: U100 overview with Q1, U101, JP2, `LED31 (DNP)` and the USB connector.
- `17-54-55-298_002`: top-down of U100/Q1/U101/JP2 with the trace routing between them.
- `crystal.jpg`: Q1 `24DBBJK3`, U100, power section, JP2, U101 (finger in frame).
- `2026-11-16-10-15-38-374`, `_002` (sent with the cap-off session): U101 and JP2 with the cap on, from above; JP2's pins sit one above the other, nothing printed beside it but `JP2`.
