# Multimeter check: the boot chip U101 and the jumper JP2

For the tester. About 15 minutes, with the controller **unplugged**. Nothing is soldered, removed or powered. The result answers two open questions (`OPEN_QUESTIONS.md` A6 and A7):

- Can the boot chip U101 be written at all, as the board is built?
- What does the jumper JP2 do, and could it serve as a rescue switch?

## Before you start

1. Unplug the USB cable and everything else (MIDI cables, pedals). Wait 10 seconds.
2. Open the controller as you did for the photos, so the main board is in reach.
3. Touch the metal shell of the USB socket once with your hand, to discharge yourself.
4. Set the multimeter to **resistance (Ω)**, lowest range or auto. Use the continuity beeper too if it has one. Never use a current (A or mA) setting here.
5. **Leave the jumper on JP2 where it is.** Do not pull it off.

While the controller is unplugged, a probe that slips onto a neighbouring pin does no harm. Just measure again.

## Finding the pins

**U101** is the small black chip with 8 legs, marked `ATMLH706 / 64C 1 / P6H6467`. It sits beside the jumper JP2, close to the USB socket. Its label on the board is `U101`, and the small part `C16` is next to it.

Its legs are numbered like this, seen from above with the dot on the chip at the top left:

```
        dot
         o
   1 A0  [|‾‾‾‾‾‾|]  8 VCC  (supply)
   2 A1  [|      |]  7 WP   (write protect)
   3 A2  [|      |]  6 SCL
   4 GND [|______|]  5 SDA
```

You already know two of them: in your earlier check, **pin 5 (SDA)** was the leg that connects to pin 30 of the big chip U100, and **pin 6 (SCL)** the one that connects to its pin 29. Use those to be sure of the numbering:

- pins 5 and 6 are neighbours on one side, with pin 5 at the corner;
- next to pin 6 on the same side is **pin 7**, and then **pin 8** at the other corner;
- **pin 4** is straight across from pin 5, and **pin 1** straight across from pin 8.

**JP2** is the two-pin header with the black jumper cap, between U101 and the USB socket. The cap has an open top: you can see a strip of gold metal through it. **Touch that metal with the probe.** Both pins of JP2 are joined by the cap, so one touch covers both.

## The readings

Hold one probe on the first point and the other on the second. Write down the number the meter shows, or `OL` (or whatever your meter shows for "no connection"). If the number keeps climbing, write what it shows after about 3 seconds and add "rising". If the beeper sounds, add "beep".

| # | From | To | Reading |
|---|---|---|---|
| 1 | U101 pin 4 (GND) | U101 pin 8 (VCC) | |
| 2 | U101 pin 7 (WP) | U101 pin 4 (GND) | |
| 3 | U101 pin 7 (WP) | U101 pin 8 (VCC) | |
| 4 | U101 pin 1 (A0) | U101 pin 4 (GND) | |
| 5 | U101 pin 1 (A0) | U101 pin 8 (VCC) | |
| 6 | U101 pin 2 (A1) | U101 pin 4 (GND) | |
| 7 | U101 pin 2 (A1) | U101 pin 8 (VCC) | |
| 8 | U101 pin 3 (A2) | U101 pin 4 (GND) | |
| 9 | U101 pin 3 (A2) | U101 pin 8 (VCC) | |
| 10 | JP2 (the gold metal in the cap) | U101 pin 4 (GND) | |
| 11 | JP2 | U101 pin 8 (VCC) | |
| 12 | JP2 | U101 pin 7 (WP) | |
| 13 | JP2 | U101 pin 1 (A0) | |
| 14 | JP2 | U101 pin 5 (SDA) | |
| 15 | JP2 | U101 pin 6 (SCL) | |
| 16 | JP2 | the metal shell of the USB socket | |
| 17 | the metal shell of the USB socket | U101 pin 4 (GND) | |

Reading 1 is a check on the pin numbering: it must **not** be a dead short (0 Ω, a steady beep). If it is, the pins are counted from the wrong corner: stop and send a photo.

If you can find the pads labelled `+3.3V` and `GND` on the board (`SV4`), two more readings confirm the numbering: U101 pin 8 to `+3.3V`, and U101 pin 4 to `GND`. Both should be 0 Ω or close.

## What to send back

- The table with all 17 readings (a photo of your notes is fine).
- One sharp photo of U101 and JP2 from straight above, in good light, so the dot on U101 and the print around JP2 are readable.
- Anything printed on the board next to JP2 besides its name.

## What the readings will tell us

| If | Then |
|---|---|
| WP to GND is about 0 Ω (reading 2) | U101 can be written as the board is built. |
| WP to VCC is about 0 Ω (reading 3) | U101 is write-protected by its wiring. Writing it would need a change on the board, and the plan changes. |
| WP shows some kΩ to one side and nothing to the other | A resistor holds it there, and something else can move it. Readings 10 to 12 say whether that is JP2. |
| JP2 connects to WP and to GND or VCC (readings 10 to 12) | JP2 is the write-protect jumper. |
| JP2 connects to A0 (reading 13) | JP2 sets the chip's address. Pulling it would hide U101 from the USB chip at power-up, which is the rescue switch we are looking for. |
| JP2 connects to SDA or SCL (readings 14, 15) | JP2 sits in the line between U101 and the USB chip. Also a rescue switch. |
| JP2 connects only to GND and the USB shell (readings 10, 16) | JP2 is about grounding the cable's shield and has nothing to do with U101. |

Readings 4 to 9 are expected to show A0 at VCC and A1 and A2 at GND: the chip answered at address `0x51`, which is that pattern. If they show something else, that is worth knowing too.

## Not yet: the jumper off

With the cap on, the two pins of JP2 read as one. If the readings above leave open which pin goes where, the next step would be to pull the cap off with the controller unplugged, measure each pin by itself, and push the cap back on before plugging in. **Do not do this until the project owner says so.** The standing rule is that JP2 stays as it is until we know what it does.

**The owner said so on 2026-11-16**, after the results below showed that JP2 is on SDA, a signal line, and not a power strap. The steps are at the end of this page: "JP2 with the cap off".

## Results (received 2026-11-16, a photo of the filled-in table)

| # | From | To | Reading |
|---|---|---|---|
| 1 | U101 pin 4 (GND) | U101 pin 8 (VCC) | 113 |
| 2 | U101 pin 7 (WP) | U101 pin 4 (GND) | beep |
| 3 | U101 pin 7 (WP) | U101 pin 8 (VCC) | 113 |
| 4 | U101 pin 1 (A0) | U101 pin 4 (GND) | 113 |
| 5 | U101 pin 1 (A0) | U101 pin 8 (VCC) | beep |
| 6 | U101 pin 2 (A1) | U101 pin 4 (GND) | beep |
| 7 | U101 pin 2 (A1) | U101 pin 8 (VCC) | 767 |
| 8 | U101 pin 3 (A2) | U101 pin 4 (GND) | beep |
| 9 | U101 pin 3 (A2) | U101 pin 8 (VCC) | 767 |
| 10 | JP2 | U101 pin 4 (GND) | 1804 |
| 11 | JP2 | U101 pin 8 (VCC) | 935 |
| 12 | JP2 | U101 pin 7 (WP) | 1802 |
| 13 | JP2 | U101 pin 1 (A0) | 934 |
| 14 | JP2 | U101 pin 5 (SDA) | beep |
| 15 | JP2 | U101 pin 6 (SCL) | 1 |
| 16 | JP2 | the metal shell of the USB socket | 1 |
| 17 | the metal shell of the USB socket | U101 pin 4 (GND) | 1 |

The two extra readings at `SV4` (pin 8 to `+3.3V`, pin 4 to `GND`): "Yes they are" 0 Ω or close. So the pin numbering is confirmed.

**How the numbers are read here.** The tester gave no units and no meter setting. A lone `1` is the meter's over-range display (a 2000-count meter shows a `1` at the left for "no connection"), not 1 Ω, and the table itself shows it: were readings 16 and 17 each 1 Ω, JP2 would be 2 Ω from GND through the USB shell, and reading 10 has it at 1804. A 1 Ω path would also have beeped, and the tester wrote "beep" for those. The other numbers are ohms, or millivolts if the beeper sits on the meter's diode setting; either way they are in-circuit values between nets with chips and capacitors on them, and only their size and which pairs agree are used. The units are not confirmed with the tester, and no conclusion below needs them.

**What they say.**
- **Write protect (readings 2, 3): U101's pin 7 is tied to GND.** It beeps to GND, and to VCC it reads the same 113 as GND itself does (reading 1). So the chip is **not write-protected by the board**: any firmware that sends it an I2C write would change it. [measured]
- **Address (4 to 9): A0 is tied to VCC, A1 and A2 to GND**, which is address `0x51`, as the chip answered (notes 10.24). [measured]
- **JP2 is on SDA (14).** The cap's metal beeps to U101's pin 5. It is not on SCL (15, over range), not on WP (12 reads as JP2 to GND does, 10) and not on A0 (13 reads as JP2 to VCC does, 11), and not on the USB shell (16). [measured]
- **SDA has about 935 to VCC and twice that to GND (10, 11)**, which fits a pull-up resistor of about 1 kΩ from SDA to 3.3 V, with the path to GND going through it. [inferred]
- **The USB socket's shell is not joined to the board's ground for DC (17).** [measured]
- Readings 7 and 9 (767) should equal reading 1 (113), since A1 and A2 are on GND. They were taken later, and a reading across the supply rails climbs while the meter charges the rail's capacitors; that is the likely reason [inferred]. Nothing above depends on those two values.

**What they do not say.** With the cap on, JP2's two pins are one net, and that net is SDA. So the cap either sits **in** the SDA line between U101 and the rest of the bus, or joins SDA to something that is not in this table. In the first case pulling the cap hides U101 from the USB chip at power-up, and the chip starts as its own bare device, which takes a firmware load into RAM: the rescue switch A7 is looking for, and what a jumper next to an FX2's boot EEPROM is usually for [inferred from common practice; not shown by these readings]. One more session settles it: "JP2 with the cap off", below.

**Not sent:** the photo of U101 and JP2 from above, and what is printed next to JP2.

## JP2 with the cap off (the owner's word given 2026-11-16)

For the tester. About ten minutes. One session: measure JP2's two pins with the cap off, then plug in once with the cap still off to see how the controller starts, then put the cap back. Nothing in it writes anything. If anything looks wrong at any point, unplug, put the cap back on, and plug in again: that returns the controller to normal.

### Before you start

1. Unplug the USB cable and everything else. Wait 10 seconds.
2. Open the controller so the main board is in reach, and touch the USB socket's metal shell once to discharge yourself.
3. Take one sharp photo of U101 and JP2 from straight above, with the cap still on.
4. Set the multimeter as last time (the setting that beeps).

### Part 1: measure, unplugged

5. Pull the black cap straight up off JP2 and put it somewhere safe.
6. Call the JP2 pin nearer to U101 **A** and the other one **B**. If neither is clearly nearer, A is the left one in your photo; say so.
7. Take these seven readings and write down the number, or "beep":

| # | From | To | Reading |
|---|---|---|---|
| 1 | JP2 pin A | JP2 pin B | |
| 2 | JP2 pin A | U101 pin 5 (SDA) | |
| 3 | JP2 pin B | U101 pin 5 (SDA) | |
| 4 | JP2 pin A | U100 pin 30 (the leg of the big chip you found in your first check) | |
| 5 | JP2 pin B | U100 pin 30 | |
| 6 | JP2 pin A | U101 pin 8 (VCC) | |
| 7 | JP2 pin B | U101 pin 8 (VCC) | |

### Part 2: plug in with the cap still off

8. Check that no probe, screw or tool is touching the board.
9. Plug the USB cable into the same port as always. Wait 5 seconds.
10. Note what the panel does: lights sweeping as usual, or dark.
11. In a terminal, run these and copy the whole output of each:
    ```
    lsusb
    sudo dmesg | tail -20
    ```
12. Unplug the USB cable. Wait 10 seconds.

### Part 3: put it back

13. Push the cap back onto both pins of JP2, the way it was in your photo.
14. Plug in. Run `lsusb` again and copy the output. It should show `17cc:4712`, as before.
15. Start `sudo ./kore2view --detach`, press a button, and check that it lights in the picture.

### What to send back

The photo, the seven readings (and which pin is A), what the panel did in step 10, and the outputs of steps 11 and 14.

### What the results will tell us

| In step 11, `lsusb` shows | Then |
|---|---|
| `04b4:8613` (Cypress), and the panel is dark | The cap sits between the boot chip and the USB chip, and pulling it is the rescue switch: the USB chip starts alone and takes a firmware load into RAM. |
| `17cc:4712`, as usual | The boot chip is still seen with the cap off. JP2 is something else on SDA, and step 10 says whether the panel still works without it. |
| Nothing new | The USB chip did not start without the cap. The `dmesg` lines say how far it got. |

Readings 2 to 5 should agree: in the first case one pin beeps only to U101 and the other only to U100. Readings 6 and 7 say which side of the cap SDA's pull-up resistor is on.

This session stops at what the bus shows. Loading NI's firmware from the backup through the bare chip is the step after it, and needs an addition to the bench first: `tools/kore2_load` and kore2view look for the KORE 2's own IDs, and the bench's safe-mode test finds the chip's device only by the port stock was seen on.


## Results of the cap-off session (received 2026-11-16)

What came back: the `lsusb` and `dmesg` output with the cap off and again with it back on, and two photos of U101 and JP2 with the cap on (step 3; `reference/kore2teardown/signal-2026-11-16-10-15-38-374.jpg` and `_002`, untracked). **Not sent:** the seven readings of Part 1, which pin was called A, what the panel did in step 10, and whether a button lit in `kore2view` in step 15.

**Cap off (step 11).** `lsusb` showed `04b4:8613 Cypress Semiconductor Corp. CY7C68013 EZ-USB FX2 USB 2.0 Development Kit` and no `17cc:4712`. `dmesg`:
```
usb 2-1.2: new high-speed USB device number 4 using ehci-pci
usb 2-1.2: New USB device found, idVendor=04b4, idProduct=8613, bcdDevice=a0.01
usb 2-1.2: New USB device strings: Mfr=0, Product=0, SerialNumber=0
usbtest 2-1.2:1.0: FX2 device
usbtest 2-1.2:1.0: high-speed {control bulk-in bulk-out} tests (+alt)
```
The same device came up three times (device numbers 4, 5 and 6, at 1196 s, 1210 s and 1284 s), with disconnects 10 s and 2.5 s after the first two; the third stayed until 1490 s, the unplug before the cap went back on. The steps asked for one plug-in, so the extra two are probably the tester replugging [inferred; to ask].

**Cap back on (step 14).** `lsusb` showed `17cc:4712 Native Instruments Kore Controller 2` again; `dmesg` shows `bcdDevice= 0.08`, the strings `Native Instruments` / `Kore controller 2` / `SN-7357mwh0` with its padding spaces, and `snd-usb-caiaq` binding, twice (device numbers 7 and 8). Between them, `received EP1 urb->status = -71` 0.15 s before the disconnect, which is what an unplug looks like to caiaq [inferred]. U101 was untouched by the session: nothing in it writes, and the unit read it as before.

**What it says.**
- **Pulling JP2's cap hides U101 from the FX2 at power-up.** With the cap off, the chip found no valid boot image and presented its own built-in device, Cypress's `04b4:8613`, with no strings, at high speed: the first row of the table above. With the cap on it boots v8 from U101 as always. [measured]
- **So JP2 is the hardware rescue switch A7 was looking for**: whatever is in U101, cap off at plug-in gives a device that, by the TRM, takes a `0xA0` load into RAM [the load itself not yet tried on this device].
- The bare device's `bcdDevice` is `a0.01` [measured], which is what the FX2LP's built-in descriptor reports, as far as is commonly seen [inferred].
- Linux's `usbtest` driver binds to `04b4:8613` by itself [measured]. It only runs tests when asked, so it does no harm, but a loader on Linux must expect it (a control transfer to EP0 needs no claimed interface; claiming the interface would need it detached) [inferred].
- **Not settled without the seven readings:** whether the cap sits *in* the SDA line between U101 and the FX2, or carries SDA's pull-up (pulling it would then leave SDA with no pull-up, and the FX2's probe also fails). The rescue works the same either way. It matters for the next step: in the second case the panel PSoCs, on the same I2C bus, would also be unreachable with the cap off, so v8 loaded into RAM through the bare device would run with a dead panel. The readings, or that rehearsal, tell which.

**Next:** the rescue itself, through the bare chip, in kore2view (top README, "Test: the rescue with JP2's cap off"; notes 10.26). Its panel check also settles the series-or-pull-up question if the seven readings do not come.

**For the photos.** JP2's two pins sit one above the other in both photos (the label `JP2` under the lower one), and neither is nearer U101. Nothing else is printed next to JP2. If the readings are taken, **A is the upper pin** (towards `L12` and `L3`), **B the lower one** (towards the `JP2` label and the crystal Q1).

## Result of the rescue with the cap off (2026-11-16)

The tester ran kore2view's **RESCUE (JP2 cap off)** the same day (`kore2view-log-20261116-162720.txt`; notes 10.27). All seven checks passed: the bare chip took NI's v8 from the backup into RAM, v8 came back as the KORE 2, and **PLAY, pressed alone, was read with the cap off**. So the panel's chips still answer with the cap off: the cap cuts off U101 alone and is not the bus's pull-up, which settles the question above without the seven readings. With the cap back on the controller started from U101 as always.
