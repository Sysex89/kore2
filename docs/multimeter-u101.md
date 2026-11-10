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
