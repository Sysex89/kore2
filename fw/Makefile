# Firmware for the KORE 2's FX2LP (8051), built with SDCC.
#   Fedora: sudo dnf install sdcc        (tools are installed as sdcc-sdcc etc.)
#   Debian: sudo apt install sdcc
# Images are loaded into RAM only, with tools/kore2_load; nothing here writes the EEPROM.
SDCC ?= $(shell command -v sdcc 2>/dev/null || command -v sdcc-sdcc 2>/dev/null)
ifeq ($(SDCC),)
$(error SDCC not found: install the sdcc package)
endif
SDFLAGS = -mmcs51 --model-small --code-loc 0x0000 --code-size 0x4000 --xram-loc 0x0000 --xram-size 0x4000 --iram-size 256

all: build/m0.ihx

build:
	mkdir -p build

build/m0.ihx: m0/m0.c | build
	$(SDCC) $(SDFLAGS) -o build/ $<

clean:
	rm -rf build

.PHONY: all clean
