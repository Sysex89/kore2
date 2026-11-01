# Builds on Debian/Ubuntu/Raspberry Pi OS and Fedora alike.
#   Debian: sudo apt install build-essential pkg-config libusb-1.0-0-dev
#   Fedora: sudo dnf install gcc make pkgconf-pkg-config libusb1-devel
CC      ?= gcc
CFLAGS  ?= -Wall -Wextra -O2
VERSION := $(shell cat VERSION 2>/dev/null || echo unknown)
CFLAGS  += -DKORE2_VERSION='"$(VERSION)"'
LIBUSB  := $(shell pkg-config --cflags --libs libusb-1.0 2>/dev/null || echo -lusb-1.0)

all: kore2_probe kore2_info kore2_a0 kore2_i2c kore2_load

kore2_probe kore2_info kore2_a0 kore2_i2c kore2_load: %: %.c
	$(CC) $(CFLAGS) -o $@ $< $(LIBUSB)

clean:
	rm -f kore2_probe kore2_info kore2_a0 kore2_i2c kore2_load kore2_ram.bin

.PHONY: all clean
