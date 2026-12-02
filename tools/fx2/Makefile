# Two tool images for the KORE 2's FX2LP (8051), built with SDCC: EE dumps the
# boot EEPROM U101 into RAM for a backup, SM hands USB back to the FX2 core
# (the safe mode a firmware in U101 needs). README.md says what each does.
#   Fedora: sudo dnf install sdcc        (tools are installed as sdcc-sdcc etc.)
#   Debian: sudo apt install sdcc
# They are loaded into RAM only (kore2view's firmware column, kore2bench, or
# ../kore2_load); nothing here writes the EEPROM. common/ is fw-A's code, the
# stock-compatible clone (tag research-2026-12): EE and SM use a few of its
# files, and kore2view's fake device runs the rest as NI's firmware.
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
CC ?= cc
CFLAGS ?= -Wall -Wextra -O1 -g

all: build/eedump.ihx build/safemode.ihx

build build/eedump build/safemode:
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

# EE, the U101 dumper (eedump/): no USB code; the I2C driver with the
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

# EE: eedump.c and i2c.c's EEPROM read against a model of the controller with
# 24Cxx parts on the bus, which also checks that no data byte is ever written.
build/test_eedump: tests/test_eedump.c eedump/eedump.c common/i2c.c eedump/eedump.h common/i2c.h common/fx2regs.h | build
	$(CC) $(CFLAGS) -DFX2_HOST_TEST -DFWA_EEPROM -Icommon -Ieedump -o $@ tests/test_eedump.c eedump/eedump.c common/i2c.c

# SM: safemode.c against the mock registers: the order of its two USBCS
# writes around the wait, and that it writes no other register.
build/test_safemode: tests/test_safemode.c safemode/safemode.c safemode/safemode.h common/fx2regs.h common/usb.h | build
	$(CC) $(CFLAGS) -DFX2_HOST_TEST -Icommon -Isafemode -o $@ tests/test_safemode.c safemode/safemode.c

test: build/test_eedump build/test_safemode
	./build/test_eedump
	./build/test_safemode

# The real images in SDCC's 8051 simulator (needs s51 from the sdcc package).
sim: build/eedump.ihx build/safemode.ihx
	python3 -I tests/sim_eedump.py build/eedump.ihx build/eedump
	python3 -I tests/sim_safemode.py build/safemode.ihx build/safemode

clean:
	rm -rf build

.PHONY: all clean test sim
