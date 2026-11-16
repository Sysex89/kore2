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
COMMON_B1 = $(COMMON_B0) common/din.c
COMMON_B2 = $(COMMON_B1) common/i2c.c common/knob.c common/map.c common/panel.c
COMMON_B3 = $(COMMON_B2) common/leds.c
# B3 is the first image with an I2C write (i2c.h); B2 links none
DEFS_B3 = -DFWB_I2C_WRITE
# B4: the display, with its own split: code to 0x3B80 (14,976 bytes), XDATA
# 0x3B80..0x3DFF, and the DIN rings (384 bytes) in the FX2LP's separate data
# RAM at 0xE000 (FWB_SCRATCH, din.c)
COMMON_B4 = $(COMMON_B3) common/lcd.c common/screen.c
DEFS_B4 = -DFWB_I2C_WRITE -DFWB_SCREEN -DFWB_SCRATCH
SDFLAGS_B4 = -mmcs51 --model-small --code-loc 0x0000 --code-size 0x3B80 --xram-loc 0x3B80 --xram-size 0x0280 --iram-size 256
COMMON_H = $(wildcard common/*.h)
MILESTONES = b0 b1 b2 b3 b4

all: $(patsubst %,build/%.ihx,$(MILESTONES))

build:
	mkdir -p $@

# One image per milestone: build/<m>.ihx from <m>/<m>.c and COMMON_<M>, with
# bcdDevice 0xB000 + its number (common/desc.h).
define image
$(1)_FLAGS = $$(or $$(SDFLAGS_$(3)),$$(SDFLAGS)) -DFWB_BCD=0xB00$(2) $$(DEFS_$(3))
$(1)_REL = build/$(1)/$(1).rel $$(patsubst common/%.c,build/$(1)/%.rel,$$(COMMON_$(3)))
build/$(1):
	mkdir -p $$@
build/$(1)/%.rel: $(1)/%.c $$(COMMON_H) | build/$(1)
	$$(SDCC) $$($(1)_FLAGS) -Icommon -c -o $$@ $$<
build/$(1)/%.rel: common/%.c $$(COMMON_H) | build/$(1)
	$$(SDCC) $$($(1)_FLAGS) -Icommon -c -o $$@ $$<
build/$(1).ihx: $$($(1)_REL)
	$$(SDCC) $$($(1)_FLAGS) -o build/$(1)/$(1).ihx $$($(1)_REL)
	$$(call no_p2_segments,build/$(1)/$(1).map)
	cp build/$(1)/$(1).ihx $$@
endef
$(eval $(call image,b0,0,B0))
$(eval $(call image,b1,1,B1))
$(eval $(call image,b2,2,B2))
$(eval $(call image,b3,3,B3))
$(eval $(call image,b4,4,B4))

# Host tests: the C under gcc against a mock register file (FX2_HOST_TEST).
build/test_usb: tests/test_usb.c common/usb.c common/desc.c $(COMMON_H) | build
	$(CC) $(CFLAGS) -DFX2_HOST_TEST -Icommon -o $@ tests/test_usb.c common/usb.c common/desc.c
build/test_umidi: tests/test_umidi.c tests/model.h common/umidi.c common/usb.c common/desc.c common/debug.c $(COMMON_H) | build
	$(CC) $(CFLAGS) -DFX2_HOST_TEST -Icommon -o $@ tests/test_umidi.c common/umidi.c common/usb.c common/desc.c common/debug.c
TEST_DIN_C = tests/test_din.c b1/b1.c common/din.c common/umidi.c common/usb.c common/desc.c common/debug.c
build/test_din: $(TEST_DIN_C) tests/model.h $(COMMON_H) | build
	$(CC) $(CFLAGS) -DFX2_HOST_TEST -Icommon -o $@ $(TEST_DIN_C)

# The knob decode against libkore2's (the double version, NI's host code) on
# the tester's captures; the panel with b2/b2.c's main-loop pass, a model of
# the I2C controller and the three PSoC blocks, and libkore2's map.
K2 = ../libkore2
build/test_knob: tests/test_knob.c common/knob.c $(K2)/src/kore2_knob.c $(COMMON_H) | build
	$(CC) $(CFLAGS) -DFX2_HOST_TEST -Icommon -I$(K2)/include -o $@ tests/test_knob.c common/knob.c $(K2)/src/kore2_knob.c -lm
TEST_PANEL_C = tests/test_panel.c b2/b2.c common/panel.c common/i2c.c common/knob.c common/map.c common/din.c \
	common/umidi.c common/usb.c common/desc.c common/debug.c
TEST_PANEL_K2 = $(K2)/src/kore2_map.c $(K2)/src/kore2_proto.c $(K2)/src/kore2_knob.c
build/test_panel: $(TEST_PANEL_C) $(TEST_PANEL_K2) tests/model.h tests/psoc.h $(COMMON_H) $(K2)/include/kore2_midi.h | build
	$(CC) $(CFLAGS) -DFX2_HOST_TEST -Icommon -I$(K2)/include -o $@ $(TEST_PANEL_C) $(TEST_PANEL_K2) -lm
# The LEDs with b3/b3.c's pass, the PSoCs now taking writes, and libkore2's
# LED tables and map.
TEST_LEDS_C = tests/test_leds.c b3/b3.c common/leds.c $(filter-out tests/test_panel.c b2/b2.c,$(TEST_PANEL_C))
build/test_leds: $(TEST_LEDS_C) $(TEST_PANEL_K2) tests/model.h tests/psoc.h $(COMMON_H) $(K2)/include/kore2_midi.h | build
	$(CC) $(CFLAGS) -DFX2_HOST_TEST -DFWB_I2C_WRITE -Icommon -I$(K2)/include -o $@ $(TEST_LEDS_C) $(TEST_PANEL_K2) -lm

# The display with b4/b4.c's pass, a model of the LCD controller, and the
# LEDs and panel as above.
TEST_SCREEN_C = tests/test_screen.c b4/b4.c common/screen.c common/lcd.c $(filter-out tests/test_leds.c b3/b3.c,$(TEST_LEDS_C))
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
sim: build/b0.ihx build/b1.ihx build/b2.ihx build/b3.ihx build/b4.ihx
	python3 -I tests/sim_b0.py build/b0.ihx build/b0/b0.rst
	python3 -I tests/sim_b1.py build/b1.ihx build/b1/b1.rst
	python3 -I tests/sim_b2.py build/b2.ihx build/b2/b2.rst
	python3 -I tests/sim_b3.py build/b3.ihx build/b3/b3.rst
	python3 -I tests/sim_b4.py build/b4.ihx build/b4/b4.rst

clean:
	rm -f build/*.ihx build/test_* build/b0/* build/b1/* build/b2/* build/b3/* build/b4/*

.PHONY: all test sim clean
