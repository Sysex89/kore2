# Firmware for the KORE 2's FX2LP (8051), built with SDCC.
#   Fedora: sudo dnf install sdcc        (tools are installed as sdcc-sdcc etc.)
#   Debian: sudo apt install sdcc
# Images are loaded into RAM only (kore2view's firmware column or tools/kore2_load);
# nothing here writes the EEPROM.
#
# RAM map (16 KB, code and data share it):
#   0x0000..0x2FFF  code and constants (M5: 0x0000..0x37FF)
#   0x3000..0x3DFF  XDATA variables (M5: 0x3800..0x3DFF)
#   0x3E00..0x3FFF  debug block, fixed addresses per image (read with a peek)
#
# No initialised __xdata or __pdata variables: SDCC's startup copies them
# through P2 and MOVX @Ri, and the FX2 has no P2 (SFR 0xA0 is IOC; MOVX @Ri
# addresses through MPAGE), so the copy would write Port C and page 0 of the
# code (common/fx2regs.h, FIRMWARE_NOTES 10.19). no_p2_segments fails a link
# whose map has a non-empty XINIT or PSEG.
define no_p2_segments
awk '($$1=="XINIT"||$$1=="PSEG") && $$2 ~ /^[0-9A-F]+$$/ && length($$3)==8 && $$3!="00000000" {print FILENAME": "$$1" holds "$$3" bytes: SDCC would initialise it through P2, which is IOC on the FX2; set the variable in code instead"; bad=1} END {exit bad}' $(1)
endef
SDCC ?= $(shell command -v sdcc 2>/dev/null || command -v sdcc-sdcc 2>/dev/null)
ifeq ($(SDCC),)
$(error SDCC not found: install the sdcc package)
endif
SDFLAGS = -mmcs51 --model-small --code-loc 0x0000 --code-size 0x3000 --xram-loc 0x3000 --xram-size 0x0E00 --iram-size 256
# M5's splash needs more code and less XDATA (its frame buffer is 1 KB); the
# earlier images keep the split they were tested with.
SDFLAGS5 = -mmcs51 --model-small --code-loc 0x0000 --code-size 0x3800 --xram-loc 0x3800 --xram-size 0x0600 --iram-size 256
# M0 keeps the flags it was tested with on the unit (its image must not change;
# with them, its XDATA would overlap code, which M0 does not use).
SDFLAGS_M0 = -mmcs51 --model-small --code-loc 0x0000 --code-size 0x4000 --xram-loc 0x0000 --xram-size 0x4000 --iram-size 256
CC ?= cc
CFLAGS ?= -Wall -Wextra -O1 -g

COMMON = common/usb.c common/desc.c common/delay.c
COMMON_H = common/fx2regs.h common/usb.h common/desc.h
# From M2 on: EP1 and the shared debug block. M1 does not link them, so its
# tested image stays as it was.
COMMON2 = $(COMMON) common/ep1.c common/debug.c
COMMON2_H = $(COMMON_H) common/ep1.h common/debug.h
# From M3 on: I2C reads and the input reports, switched on in ep1.c and
# debug.c by FWA_INPUTS, so M2's image does not change.
COMMON3 = $(COMMON2) common/i2c.c common/inputs.c
COMMON3_H = $(COMMON2_H) common/i2c.h common/inputs.h
# From M4 on: I2C writes, the LEDs, the config and the startup animation,
# switched on by FWA_OUTPUTS, so M3's image does not change.
COMMON4 = $(COMMON3) common/outputs.c
COMMON4_H = $(COMMON3_H) common/outputs.h
# From M5 on: the LCD bus and command 08 (FWA_LCD), and the splash with its
# drawing kit (FWA_SPLASH), so M4's image does not change.
COMMON5 = $(COMMON4) common/lcd.c common/gfx.c common/splash.c
COMMON5_H = $(COMMON4_H) common/lcd.h common/gfx.h common/splash.h
# From M6 on: the MIDI UART, commands 06 and 07 (FWA_MIDI), so M5's image does
# not change.
COMMON6 = $(COMMON5) common/midi.c
COMMON6_H = $(COMMON5_H) common/midi.h

all: build/m0.ihx build/m1.ihx build/m2.ihx build/m3.ihx build/m4.ihx build/m5.ihx build/m6.ihx build/eedump.ihx build/safemode.ihx

build build/m1 build/m2 build/m3 build/m4 build/m5 build/m6 build/eedump build/safemode build/splash:
	mkdir -p $@

# SM, the safe-mode test (safemode/): no USB code of its own; it clears RENUM
# and reconnects, so the FX2 core enumerates by itself. Only delay.c beside it.
SM_SRC = safemode/safemode.c common/delay.c
SM_H = safemode/safemode.h common/fx2regs.h common/usb.h
SM_REL = build/safemode/safemode.rel build/safemode/delay.rel
build/safemode/%.rel: safemode/%.c $(SM_H) | build/safemode
	$(SDCC) $(SDFLAGS) -Icommon -c -o $@ $<
build/safemode/%.rel: common/%.c $(SM_H) | build/safemode
	$(SDCC) $(SDFLAGS) -Icommon -c -o $@ $<
build/safemode.ihx: $(SM_REL)
	$(SDCC) $(SDFLAGS) -o build/safemode/safemode.ihx $(SM_REL)
	$(call no_p2_segments,build/safemode/safemode.map)
	cp build/safemode/safemode.ihx $@

# EE, the U101 dumper (eedump/): no USB, like M0; the I2C driver with the
# EEPROM read (FWA_EEPROM) and delay.c. Code below 0x1000, the 8 KB buffer at
# 0x1800..0x37FF, variables at 0x3800, the status block at 0x3E00.
SDFLAGS_EE = -mmcs51 --model-small --code-loc 0x0000 --code-size 0x1000 --xram-loc 0x3800 --xram-size 0x0600 --iram-size 256 -DFWA_EEPROM
EE_SRC = eedump/eedump.c common/i2c.c common/delay.c
EE_H = eedump/eedump.h common/i2c.h common/fx2regs.h common/usb.h
EE_REL = build/eedump/eedump.rel build/eedump/i2c.rel build/eedump/delay.rel
build/eedump/%.rel: eedump/%.c $(EE_H) | build/eedump
	$(SDCC) $(SDFLAGS_EE) -Icommon -c -o $@ $<
build/eedump/%.rel: common/%.c $(EE_H) | build/eedump
	$(SDCC) $(SDFLAGS_EE) -Icommon -c -o $@ $<
build/eedump.ihx: $(EE_REL)
	$(SDCC) $(SDFLAGS_EE) -o build/eedump/eedump.ihx $(EE_REL)
	$(call no_p2_segments,build/eedump/eedump.map)
	cp build/eedump/eedump.ihx $@

build/m0.ihx: m0/m0.c | build
	$(SDCC) $(SDFLAGS_M0) -o build/ $<
	$(call no_p2_segments,build/m0.map)

# One .rel per source, then link; main's file goes first.
M1_REL = build/m1/m1.rel $(patsubst common/%.c,build/m1/%.rel,$(COMMON))
build/m1/%.rel: m1/%.c $(COMMON_H) | build/m1
	$(SDCC) $(SDFLAGS) -Icommon -c -o $@ $<
build/m1/%.rel: common/%.c $(COMMON_H) | build/m1
	$(SDCC) $(SDFLAGS) -Icommon -c -o $@ $<
build/m1.ihx: $(M1_REL)
	$(SDCC) $(SDFLAGS) -o build/m1/m1.ihx $(M1_REL)
	$(call no_p2_segments,build/m1/m1.map)
	cp build/m1/m1.ihx $@

# Each milestone reports its own bcdDevice (0xA000 + milestone; desc.h).
M2_FLAGS = $(SDFLAGS) -DFWA_BCD=0xA002
M2_REL = build/m2/m2.rel $(patsubst common/%.c,build/m2/%.rel,$(COMMON2))
build/m2/%.rel: m2/%.c $(COMMON2_H) | build/m2
	$(SDCC) $(M2_FLAGS) -Icommon -c -o $@ $<
build/m2/%.rel: common/%.c $(COMMON2_H) | build/m2
	$(SDCC) $(M2_FLAGS) -Icommon -c -o $@ $<
build/m2.ihx: $(M2_REL)
	$(SDCC) $(M2_FLAGS) -o build/m2/m2.ihx $(M2_REL)
	$(call no_p2_segments,build/m2/m2.map)
	cp build/m2/m2.ihx $@

M3_FLAGS = $(SDFLAGS) -DFWA_BCD=0xA003 -DFWA_INPUTS
M3_REL = build/m3/m3.rel $(patsubst common/%.c,build/m3/%.rel,$(COMMON3))
build/m3/%.rel: m3/%.c $(COMMON3_H) | build/m3
	$(SDCC) $(M3_FLAGS) -Icommon -c -o $@ $<
build/m3/%.rel: common/%.c $(COMMON3_H) | build/m3
	$(SDCC) $(M3_FLAGS) -Icommon -c -o $@ $<
build/m3.ihx: $(M3_REL)
	$(SDCC) $(M3_FLAGS) -o build/m3/m3.ihx $(M3_REL)
	$(call no_p2_segments,build/m3/m3.map)
	cp build/m3/m3.ihx $@

M4_FLAGS = $(SDFLAGS) -DFWA_BCD=0xA004 -DFWA_INPUTS -DFWA_OUTPUTS
M4_REL = build/m4/m4.rel $(patsubst common/%.c,build/m4/%.rel,$(COMMON4))
build/m4/%.rel: m4/%.c $(COMMON4_H) | build/m4
	$(SDCC) $(M4_FLAGS) -Icommon -c -o $@ $<
build/m4/%.rel: common/%.c $(COMMON4_H) | build/m4
	$(SDCC) $(M4_FLAGS) -Icommon -c -o $@ $<
build/m4.ihx: $(M4_REL)
	$(SDCC) $(M4_FLAGS) -o build/m4/m4.ihx $(M4_REL)
	$(call no_p2_segments,build/m4/m4.map)
	cp build/m4/m4.ihx $@

M5_FLAGS = $(SDFLAGS5) -DFWA_BCD=0xA005 -DFWA_INPUTS -DFWA_OUTPUTS -DFWA_LCD -DFWA_SPLASH
M5_REL = build/m5/m5.rel $(patsubst common/%.c,build/m5/%.rel,$(COMMON5))
build/m5/%.rel: m5/%.c $(COMMON5_H) | build/m5
	$(SDCC) $(M5_FLAGS) -Icommon -c -o $@ $<
build/m5/%.rel: common/%.c $(COMMON5_H) | build/m5
	$(SDCC) $(M5_FLAGS) -Icommon -c -o $@ $<
build/m5.ihx: $(M5_REL)
	$(SDCC) $(M5_FLAGS) -o build/m5/m5.ihx $(M5_REL)
	$(call no_p2_segments,build/m5/m5.map)
	cp build/m5/m5.ihx $@

# M6 keeps M5's memory split.
M6_FLAGS = $(SDFLAGS5) -DFWA_BCD=0xA006 -DFWA_INPUTS -DFWA_OUTPUTS -DFWA_LCD -DFWA_SPLASH -DFWA_MIDI
M6_REL = build/m6/m6.rel $(patsubst common/%.c,build/m6/%.rel,$(COMMON6))
build/m6/%.rel: m6/%.c $(COMMON6_H) | build/m6
	$(SDCC) $(M6_FLAGS) -Icommon -c -o $@ $<
build/m6/%.rel: common/%.c $(COMMON6_H) | build/m6
	$(SDCC) $(M6_FLAGS) -Icommon -c -o $@ $<
build/m6.ihx: $(M6_REL)
	$(SDCC) $(M6_FLAGS) -o build/m6/m6.ihx $(M6_REL)
	$(call no_p2_segments,build/m6/m6.map)
	cp build/m6/m6.ihx $@

# Host tests: the EP0 code under gcc against a mock register file.
build/test_usb: tests/test_usb.c common/usb.c common/desc.c $(COMMON_H) | build
	$(CC) $(CFLAGS) -DFX2_HOST_TEST -Icommon -o $@ tests/test_usb.c common/usb.c common/desc.c

build/test_ep1: tests/test_ep1.c common/ep1.c common/ep1.h common/fx2regs.h | build
	$(CC) $(CFLAGS) -DFX2_HOST_TEST -Icommon -o $@ tests/test_ep1.c common/ep1.c

# M3's input path: i2c.c against a model of the I2C controller, inputs.c, and
# ep1.c with FWA_INPUTS.
build/test_inputs: tests/test_inputs.c common/i2c.c common/inputs.c common/ep1.c $(COMMON3_H) | build
	$(CC) $(CFLAGS) -DFX2_HOST_TEST -DFWA_INPUTS -Icommon -o $@ tests/test_inputs.c common/i2c.c common/inputs.c common/ep1.c

# M4's output path: i2c.c's write against a model that records each
# transfer, outputs.c, and ep1.c and inputs.c with FWA_OUTPUTS.
build/test_outputs: tests/test_outputs.c common/i2c.c common/inputs.c common/outputs.c common/ep1.c $(COMMON4_H) | build
	$(CC) $(CFLAGS) -DFX2_HOST_TEST -DFWA_INPUTS -DFWA_OUTPUTS -Icommon -o $@ tests/test_outputs.c common/i2c.c common/inputs.c common/outputs.c common/ep1.c

# M5's LCD path: lcd.c against a model of the controller that decodes the bus,
# the splash's init and frames through it, gfx.c, and ep1.c with FWA_LCD.
M5_TEST_SRC = tests/test_lcd.c common/i2c.c common/inputs.c common/outputs.c common/ep1.c common/lcd.c common/gfx.c common/splash.c
build/test_lcd: $(M5_TEST_SRC) $(COMMON5_H) | build
	$(CC) $(CFLAGS) -DFX2_HOST_TEST -DFWA_INPUTS -DFWA_OUTPUTS -DFWA_LCD -DFWA_SPLASH -Icommon -o $@ $(M5_TEST_SRC)

# M6's MIDI path: midi.c against a model of the UART, and ep1.c with FWA_MIDI
# (the input reports stubbed, to check MIDI goes first).
build/test_midi: tests/test_midi.c common/midi.c common/ep1.c $(COMMON6_H) | build
	$(CC) $(CFLAGS) -DFX2_HOST_TEST -DFWA_INPUTS -DFWA_MIDI -Icommon -o $@ tests/test_midi.c common/midi.c common/ep1.c

# EE: eedump.c and i2c.c's EEPROM read against a model of the controller with
# 24Cxx parts on the bus, which also checks that no data byte is ever written.
build/test_eedump: tests/test_eedump.c eedump/eedump.c common/i2c.c eedump/eedump.h common/i2c.h common/fx2regs.h | build
	$(CC) $(CFLAGS) -DFX2_HOST_TEST -DFWA_EEPROM -Icommon -Ieedump -o $@ tests/test_eedump.c eedump/eedump.c common/i2c.c

# SM: safemode.c against the mock registers: the order of its two USBCS
# writes around the wait, and that it writes no other register.
build/test_safemode: tests/test_safemode.c safemode/safemode.c safemode/safemode.h common/fx2regs.h common/usb.h | build
	$(CC) $(CFLAGS) -DFX2_HOST_TEST -Icommon -Isafemode -o $@ tests/test_safemode.c safemode/safemode.c

test: build/test_usb build/test_ep1 build/test_inputs build/test_outputs build/test_lcd build/test_midi build/test_eedump build/test_safemode
	./build/test_usb
	./build/test_ep1
	./build/test_inputs
	./build/test_outputs
	./build/test_lcd
	./build/test_midi
	./build/test_eedump
	./build/test_safemode

# The splash's scenes as pictures (PGM, 4x scale), rendered by the host build
# through the controller model: build/splash/scene<s>-<frame>.pgm.
splash: build/test_lcd | build/splash
	./build/test_lcd --render build/splash

# The real images in SDCC's 8051 simulator (needs s51 from the sdcc package).
sim: build/m1.ihx build/m2.ihx build/m3.ihx build/m4.ihx build/m5.ihx build/m6.ihx build/eedump.ihx build/safemode.ihx
	python3 -I tests/sim_eedump.py build/eedump.ihx build/eedump
	python3 -I tests/sim_safemode.py build/safemode.ihx build/safemode
	python3 -I tests/sim_m1.py build/m1.ihx build/m1/m1.rst
	python3 -I tests/sim_m2.py build/m2.ihx build/m2/m2.rst
	python3 -I tests/sim_m3.py build/m3.ihx build/m3
	python3 -I tests/sim_m4.py build/m4.ihx build/m4
	python3 -I tests/sim_m5.py build/m5.ihx build/m5
	python3 -I tests/sim_m6.py build/m6.ihx build/m6

clean:
	rm -rf build

# EE alone (the whole sim takes ten minutes because of M5)
sim-eedump: build/eedump.ihx
	python3 -I tests/sim_eedump.py build/eedump.ihx build/eedump

# SM alone
sim-safemode: build/safemode.ihx
	python3 -I tests/sim_safemode.py build/safemode.ihx build/safemode

.PHONY: all clean test sim sim-eedump sim-safemode splash
