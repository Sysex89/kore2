# fw-B: class-compliant USB-MIDI firmware for the KORE 2's FX2LP (8051), built
# with SDCC. Two images from the same common/ code (README.md, "Two paths"):
#   build/b4.ihx  Path A, the full firmware (full/b4.c), about 15 KB: too big
#                 for the boot EEPROM, so loader/kore2-midi loads it into RAM
#                 at every plug-in.
#   build/s1.ihx  Path B, the stored image (stored/s1.c): the cut of fw-B
#                 meant to live in the 8 KB boot EEPROM U101 beside a starter
#                 (stored/README.md). make budget says whether it fits.
# Design and history: MILESTONES.md.
#   Fedora: sudo dnf install sdcc        (tools are installed as sdcc-sdcc etc.)
#   Debian: sudo apt install sdcc
# Both images are loaded into RAM only (loader/kore2-midi, kore2view, or
# tools/kore2_load, all through the FX2 core's 0xA0); nothing here writes the
# EEPROM. A power cycle brings NI's firmware back.
#
# RAM map of both (16 KB, code and data share it):
#   0x0000..0x3B7F  code and constants
#   0x3B80..0x3DFF  XDATA variables
#   0x3E00..0x3FFF  debug block (common/debug.h), read with a peek
#   0xE000..0xE17F  the DIN rings, in the FX2LP's separate 512-byte data RAM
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
CC ?= cc
CFLAGS ?= -Wall -Wextra -O1 -g

COMMON_H = $(wildcard common/*.h)
# Code to 0x3B80 (14,976 bytes), XDATA 0x3B80..0x3DFF, and the DIN rings (384
# bytes) in the FX2LP's separate data RAM at 0xE000 (FWB_SCRATCH, din.c).
SDFLAGS = -mmcs51 --model-small --code-loc 0x0000 --code-size 0x3B80 --xram-loc 0x3B80 --xram-size 0x0280 --iram-size 256

# Each image: its main file, its feature flags, and the common/ modules it
# links, in link order. bcdDevice (common/desc.h): 0xB000 + the milestone for
# the full image, 0xB080 + the version for the stored one.
B4_DIR = full
B4_DEFS = -DFWB_BCD=0xB004 -DFWB_I2C_WRITE -DFWB_SCREEN -DFWB_SCRATCH
B4_COMMON = usb desc delay umidi debug din i2c knob map panel leds lcd screen
S1_DIR = stored
S1_DEFS = -DFWB_BCD=0xB081 -DFWB_SCRATCH
S1_COMMON = usb desc delay umidi debug din i2c knob map panel

# image(name, NAME): build/name.ihx from NAME_DIR/name.c and NAME_COMMON.
define image
$(1)_REL = build/$(1)/$(1).rel $$(patsubst %,build/$(1)/%.rel,$$($(2)_COMMON))
build/$(1):
	mkdir -p $$@
build/$(1)/$(1).rel: $$($(2)_DIR)/$(1).c $$(COMMON_H) | build/$(1)
	$$(SDCC) $$(SDFLAGS) $$($(2)_DEFS) -Icommon -c -o $$@ $$<
build/$(1)/%.rel: common/%.c $$(COMMON_H) | build/$(1)
	$$(SDCC) $$(SDFLAGS) $$($(2)_DEFS) -Icommon -c -o $$@ $$<
build/$(1).ihx: $$($(1)_REL)
	$$(SDCC) $$(SDFLAGS) $$($(2)_DEFS) -o build/$(1)/$(1).ihx $$($(1)_REL)
	$$(call no_p2_segments,build/$(1)/$(1).map)
	cp build/$(1)/$(1).ihx $$@
endef

all: build/b4.ihx build/s1.ihx

build:
	mkdir -p $@

$(eval $(call image,b4,B4))
$(eval $(call image,s1,S1))

# Path B's size check: each image's code, raw and as a compression estimate,
# against what U101 leaves for the main firmware (stored/budget.py).
budget: build/s1.ihx build/b4.ihx
	python3 -I stored/budget.py build/s1.ihx build/b4.ihx

# Host tests: the C under gcc against a mock register file (FX2_HOST_TEST).
build/test_usb: tests/test_usb.c common/usb.c common/desc.c $(COMMON_H) | build
	$(CC) $(CFLAGS) -DFX2_HOST_TEST -Icommon -o $@ tests/test_usb.c common/usb.c common/desc.c
build/test_umidi: tests/test_umidi.c tests/model.h common/umidi.c common/usb.c common/desc.c common/debug.c $(COMMON_H) | build
	$(CC) $(CFLAGS) -DFX2_HOST_TEST -Icommon -o $@ tests/test_umidi.c common/umidi.c common/usb.c common/desc.c common/debug.c
TEST_DIN_C = tests/test_din.c tests/fixtures/b1_pass.c common/din.c common/umidi.c common/usb.c common/desc.c common/debug.c
build/test_din: $(TEST_DIN_C) tests/model.h $(COMMON_H) | build
	$(CC) $(CFLAGS) -DFX2_HOST_TEST -Icommon -o $@ $(TEST_DIN_C)

# The knob decode against libkore2's (the double version, NI's host code) on
# the tester's captures; the panel with the stored image's pass (stored/s1.c), a model of
# the I2C controller and the three PSoC blocks, and libkore2's map.
K2 = ../libkore2
build/test_knob: tests/test_knob.c common/knob.c $(K2)/src/kore2_knob.c $(COMMON_H) | build
	$(CC) $(CFLAGS) -DFX2_HOST_TEST -Icommon -I$(K2)/include -o $@ tests/test_knob.c common/knob.c $(K2)/src/kore2_knob.c -lm
TEST_PANEL_C = tests/test_panel.c stored/s1.c common/panel.c common/i2c.c common/knob.c common/map.c common/din.c \
	common/umidi.c common/usb.c common/desc.c common/debug.c
TEST_PANEL_K2 = $(K2)/src/kore2_map.c $(K2)/src/kore2_proto.c $(K2)/src/kore2_knob.c
build/test_panel: $(TEST_PANEL_C) $(TEST_PANEL_K2) tests/model.h tests/psoc.h $(COMMON_H) $(K2)/include/kore2_midi.h | build
	$(CC) $(CFLAGS) -DFX2_HOST_TEST -Icommon -I$(K2)/include -o $@ $(TEST_PANEL_C) $(TEST_PANEL_K2) -lm
# The LEDs with B3's pass (a fixture), the PSoCs now taking writes, and libkore2's
# LED tables and map.
TEST_LEDS_C = tests/test_leds.c tests/fixtures/b3_pass.c common/leds.c $(filter-out tests/test_panel.c stored/s1.c,$(TEST_PANEL_C))
build/test_leds: $(TEST_LEDS_C) $(TEST_PANEL_K2) tests/model.h tests/psoc.h $(COMMON_H) $(K2)/include/kore2_midi.h | build
	$(CC) $(CFLAGS) -DFX2_HOST_TEST -DFWB_I2C_WRITE -Icommon -I$(K2)/include -o $@ $(TEST_LEDS_C) $(TEST_PANEL_K2) -lm

# The display with full/b4.c's pass, a model of the LCD controller, and the
# LEDs and panel as above.
TEST_SCREEN_C = tests/test_screen.c full/b4.c common/screen.c common/lcd.c $(filter-out tests/test_leds.c tests/fixtures/b3_pass.c,$(TEST_LEDS_C))
build/test_screen: $(TEST_SCREEN_C) $(TEST_PANEL_K2) tests/model.h tests/psoc.h $(COMMON_H) $(K2)/include/kore2_midi.h | build
	$(CC) $(CFLAGS) -DFX2_HOST_TEST -DFWB_I2C_WRITE -DFWB_SCREEN -Icommon -I$(K2)/include -o $@ $(TEST_SCREEN_C) $(TEST_PANEL_K2) -lm

test: build/test_usb build/test_umidi build/test_din build/test_knob build/test_panel build/test_leds build/test_screen
	./build/test_usb
	./build/test_umidi
	./build/test_din
	./build/test_knob ../captures
	./build/test_panel ../captures
	./build/test_leds
	./build/test_screen

# The real image in SDCC's 8051 simulator (needs s51 from the sdcc package).
sim: build/b4.ihx
	python3 -I tests/sim_b4.py build/b4.ihx build/b4/b4.rst

clean:
	rm -rf build

.PHONY: all test sim budget clean
