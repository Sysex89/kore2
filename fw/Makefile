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

all: build/m0.ihx build/m1.ihx

build build/m1:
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

# Host tests: the EP0 code under gcc against a mock register file.
build/test_usb: tests/test_usb.c common/usb.c common/desc.c $(COMMON_H) | build
	$(CC) $(CFLAGS) -DFX2_HOST_TEST -Icommon -o $@ tests/test_usb.c common/usb.c common/desc.c

test: build/test_usb
	./build/test_usb

# The real M1 image in SDCC's 8051 simulator (needs s51 from the sdcc package).
sim: build/m1.ihx
	python3 -I tests/sim_m1.py build/m1.ihx build/m1/m1.rst

clean:
	rm -rf build

.PHONY: all clean test sim
