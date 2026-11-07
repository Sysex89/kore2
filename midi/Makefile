# fw-B: class-compliant USB-MIDI firmware for the KORE 2's FX2LP (8051), built
# with SDCC. Plan and milestones: MILESTONES.md.
#   Fedora: sudo dnf install sdcc        (tools are installed as sdcc-sdcc etc.)
#   Debian: sudo apt install sdcc
# Images are loaded into RAM only (tools/kore2_load, from stock's 0xA0); nothing
# here writes the EEPROM. A power cycle brings stock back.
#
# RAM map (16 KB, code and data share it):
#   0x0000..0x2FFF  code and constants
#   0x3000..0x3DFF  XDATA variables
#   0x3E00..0x3FFF  debug block (common/debug.h), read with a peek
#
# No initialised __xdata or __pdata variables: SDCC's startup copies them
# through P2 and MOVX @Ri, and the FX2 has no P2 (SFR 0xA0 is IOC; MOVX @Ri
# addresses through MPAGE), so the copy would write Port C and page 0 of the
# code (FIRMWARE_NOTES 10.19). no_p2_segments fails a link whose map has a
# non-empty XINIT or PSEG.
define no_p2_segments
awk '($$1=="XINIT"||$$1=="PSEG") && $$2 ~ /^[0-9A-F]+$$/ && length($$3)==8 && $$3!="00000000" {print FILENAME": "$$1" holds "$$3" bytes: SDCC would initialise it through P2, which is IOC on the FX2; set the variable in code instead"; bad=1} END {exit bad}' $(1)
endef
SDCC ?= $(shell command -v sdcc 2>/dev/null || command -v sdcc-sdcc 2>/dev/null)
ifeq ($(SDCC),)
$(error SDCC not found: install the sdcc package)
endif
SDFLAGS = -mmcs51 --model-small --code-loc 0x0000 --code-size 0x3000 --xram-loc 0x3000 --xram-size 0x0E00 --iram-size 256
CC ?= cc
CFLAGS ?= -Wall -Wextra -O1 -g

COMMON_B0 = common/usb.c common/desc.c common/delay.c common/umidi.c common/debug.c
COMMON_H = $(wildcard common/*.h)

all: build/b0.ihx

build build/b0:
	mkdir -p $@

# Each milestone reports bcdDevice 0xB000 + its number (common/desc.h).
B0_FLAGS = $(SDFLAGS) -DFWB_BCD=0xB000
B0_REL = build/b0/b0.rel $(patsubst common/%.c,build/b0/%.rel,$(COMMON_B0))
build/b0/%.rel: b0/%.c $(COMMON_H) | build/b0
	$(SDCC) $(B0_FLAGS) -Icommon -c -o $@ $<
build/b0/%.rel: common/%.c $(COMMON_H) | build/b0
	$(SDCC) $(B0_FLAGS) -Icommon -c -o $@ $<
build/b0.ihx: $(B0_REL)
	$(SDCC) $(B0_FLAGS) -o build/b0/b0.ihx $(B0_REL)
	$(call no_p2_segments,build/b0/b0.map)
	cp build/b0/b0.ihx $@

# Host tests: the C under gcc against a mock register file (FX2_HOST_TEST).
build/test_usb: tests/test_usb.c common/usb.c common/desc.c $(COMMON_H) | build
	$(CC) $(CFLAGS) -DFX2_HOST_TEST -Icommon -o $@ tests/test_usb.c common/usb.c common/desc.c
build/test_umidi: tests/test_umidi.c common/umidi.c common/usb.c common/desc.c common/debug.c $(COMMON_H) | build
	$(CC) $(CFLAGS) -DFX2_HOST_TEST -Icommon -o $@ tests/test_umidi.c common/umidi.c common/usb.c common/desc.c common/debug.c

test: build/test_usb build/test_umidi
	./build/test_usb
	./build/test_umidi

# The real image in SDCC's 8051 simulator (needs s51 from the sdcc package).
sim: build/b0.ihx
	python3 -I tests/sim_b0.py build/b0.ihx build/b0/b0.rst

clean:
	rm -f build/*.ihx build/test_* build/b0/*

.PHONY: all test sim clean
