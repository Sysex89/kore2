# Firmware for the KORE 2's FX2LP (8051), built with SDCC.
#   Fedora: sudo dnf install sdcc        (tools are installed as sdcc-sdcc etc.)
#   Debian: sudo apt install sdcc
# Images are loaded into RAM only (kore2view's firmware column or tools/kore2_load);
# nothing here writes the EEPROM.
#
# RAM map (16 KB, code and data share it):
#   0x0000..0x2FFF  code and constants
#   0x3000..0x3DFF  XDATA variables
#   0x3E00..0x3FFF  debug block, fixed addresses per image (read with a peek)
SDCC ?= $(shell command -v sdcc 2>/dev/null || command -v sdcc-sdcc 2>/dev/null)
ifeq ($(SDCC),)
$(error SDCC not found: install the sdcc package)
endif
SDFLAGS = -mmcs51 --model-small --code-loc 0x0000 --code-size 0x3000 --xram-loc 0x3000 --xram-size 0x0E00 --iram-size 256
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

all: build/m0.ihx build/m1.ihx build/m2.ihx build/m3.ihx build/m4.ihx

build build/m1 build/m2 build/m3 build/m4:
	mkdir -p $@

build/m0.ihx: m0/m0.c | build
	$(SDCC) $(SDFLAGS_M0) -o build/ $<

# One .rel per source, then link; main's file goes first.
M1_REL = build/m1/m1.rel $(patsubst common/%.c,build/m1/%.rel,$(COMMON))
build/m1/%.rel: m1/%.c $(COMMON_H) | build/m1
	$(SDCC) $(SDFLAGS) -Icommon -c -o $@ $<
build/m1/%.rel: common/%.c $(COMMON_H) | build/m1
	$(SDCC) $(SDFLAGS) -Icommon -c -o $@ $<
build/m1.ihx: $(M1_REL)
	$(SDCC) $(SDFLAGS) -o build/m1/m1.ihx $(M1_REL)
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
	cp build/m2/m2.ihx $@

M3_FLAGS = $(SDFLAGS) -DFWA_BCD=0xA003 -DFWA_INPUTS
M3_REL = build/m3/m3.rel $(patsubst common/%.c,build/m3/%.rel,$(COMMON3))
build/m3/%.rel: m3/%.c $(COMMON3_H) | build/m3
	$(SDCC) $(M3_FLAGS) -Icommon -c -o $@ $<
build/m3/%.rel: common/%.c $(COMMON3_H) | build/m3
	$(SDCC) $(M3_FLAGS) -Icommon -c -o $@ $<
build/m3.ihx: $(M3_REL)
	$(SDCC) $(M3_FLAGS) -o build/m3/m3.ihx $(M3_REL)
	cp build/m3/m3.ihx $@

M4_FLAGS = $(SDFLAGS) -DFWA_BCD=0xA004 -DFWA_INPUTS -DFWA_OUTPUTS
M4_REL = build/m4/m4.rel $(patsubst common/%.c,build/m4/%.rel,$(COMMON4))
build/m4/%.rel: m4/%.c $(COMMON4_H) | build/m4
	$(SDCC) $(M4_FLAGS) -Icommon -c -o $@ $<
build/m4/%.rel: common/%.c $(COMMON4_H) | build/m4
	$(SDCC) $(M4_FLAGS) -Icommon -c -o $@ $<
build/m4.ihx: $(M4_REL)
	$(SDCC) $(M4_FLAGS) -o build/m4/m4.ihx $(M4_REL)
	cp build/m4/m4.ihx $@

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

test: build/test_usb build/test_ep1 build/test_inputs build/test_outputs
	./build/test_usb
	./build/test_ep1
	./build/test_inputs
	./build/test_outputs

# The real images in SDCC's 8051 simulator (needs s51 from the sdcc package).
sim: build/m1.ihx build/m2.ihx build/m3.ihx build/m4.ihx
	python3 -I tests/sim_m1.py build/m1.ihx build/m1/m1.rst
	python3 -I tests/sim_m2.py build/m2.ihx build/m2/m2.rst
	python3 -I tests/sim_m3.py build/m3.ihx build/m3
	python3 -I tests/sim_m4.py build/m4.ihx build/m4

clean:
	rm -rf build

.PHONY: all clean test sim
