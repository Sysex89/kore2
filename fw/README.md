# fw: clean-room firmware for the KORE 2 (FX2LP, 8051)

Plan `fw-A`: a stock-compatible clone (same caiaq EP1 protocol, so `libkore2` and `kore2view` work unchanged and act as the test oracle), loaded into **RAM only** with `tools/kore2_load`. A replug restores the stock firmware from U101. Nothing here writes the EEPROM or the PSoCs.

Build: `make -C fw` (needs SDCC: `sudo dnf install sdcc` / `sudo apt install sdcc`; Fedora installs the tools as `sdcc-sdcc` and the Makefile finds either name). Images land in `fw/build/*.ihx`.

Detail, acceptance tests, risks and open decisions for each milestone: [`MILESTONES.md`](MILESTONES.md).

| Milestone | Content | Status |
|---|---|---|
| M0 | Loader (`kore2_load`) and a test image that only counts in RAM (`m0/m0.c`) | passed on the tester's unit (2026-11-01) |
| M1 | USB: descriptors copied from v8/v10, RENUM, EP0 | not started |
| M2 | EP1 core: dispatcher, cmds `01` and `0b` | not started |
| M3 | Inputs: I2C master, read `0x24`/`0x23`/`0x27`, reports `04`/`02`/`03`, touch debounce | not started |
| M4 | Outputs: LEDs `0c`, config `0f`, startup animation (first PSoC writes) | not started |
| M5 | LCD on Port D / PC0..PC4, cmd `08` | not started |
| M6 | MIDI UART, cmds `06`/`07` | not started |

## M0 run order (on the unit)

Easiest: `kore2view --detach`, pick `m0.ihx`, LOAD twice, wait for the checks, replug, press a button (`kore2view/README.md`, "Firmware bench"). Or by hand with the CLI (`tools/README.txt` step 6):

`kore2_load peek` -> `kore2_load ramtest --yes-write-ram` -> `kore2_load load build/m0.ihx --yes-load-ram` -> `kore2_load peek 0x3e00 16` (expect `K2M0`, boots 1, counter above 0) -> replug.

M0 touches no port and no peripheral. SDCC's startup code contains a write to SFR `0xA0` (IOC on the FX2), but only inside init loops whose length is the constant 0, so it is never executed; this was checked in the listing, not on hardware. M0 does not touch CPUCS, so it runs at the clock stock left: 24 MHz on the tester's unit (measured from the count rate, `docs/FIRMWARE_NOTES.md` 10.8). Later milestones set the clock themselves.
