# Builds on Debian/Ubuntu/Raspberry Pi OS and Fedora alike.
#   Debian: sudo apt install build-essential pkg-config libusb-1.0-0-dev
#   Fedora: sudo dnf install gcc make pkgconf-pkg-config libusb1-devel
CC      ?= gcc
CFLAGS  ?= -Wall -Wextra -O2
VERSION := $(shell cat VERSION 2>/dev/null || echo unknown)
CFLAGS  += -DKORE2_VERSION='"$(VERSION)"'
LIBUSB  := $(shell pkg-config --cflags --libs libusb-1.0 2>/dev/null || echo -lusb-1.0)

# kore2_load shares its device code with kore2view (libkore2/src/kore2_fx2.c).
# In the repo it is taken from ../libkore2; in the kore2-probe tarball the
# three files sit next to this Makefile.
FX2DIR  := $(if $(wildcard kore2_fx2.c),.,../libkore2)
FX2SRC  := $(if $(wildcard kore2_fx2.c),kore2_fx2.c kore2_ihex.c,$(FX2DIR)/src/kore2_fx2.c $(FX2DIR)/src/kore2_ihex.c)
FX2INC  := $(if $(wildcard kore2_fx2.c),.,$(FX2DIR)/include)

all: kore2_probe kore2_info kore2_a0 kore2_i2c kore2_load

kore2_probe kore2_info kore2_a0 kore2_i2c: %: %.c VERSION
	$(CC) $(CFLAGS) -o $@ $< $(LIBUSB)

kore2_load: kore2_load.c $(FX2SRC) $(FX2INC)/kore2_fx2.h VERSION
	$(CC) $(CFLAGS) -I$(FX2INC) -o $@ kore2_load.c $(FX2SRC) $(LIBUSB)

clean:
	rm -f kore2_probe kore2_info kore2_a0 kore2_i2c kore2_load kore2_ram.bin

.PHONY: all clean
