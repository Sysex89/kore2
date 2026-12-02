# kore2-midi: loads fw-B into the KORE 2's RAM at every plug-in (B5, ../MILESTONES.md).
#   make -C firmware/loader                 build/kore2-midi with ../build/b4.ihx built in
#   make -C firmware/loader IMAGE=../build/b3.ihx   another image
#   make -C firmware/loader test           the program against no device: version, status, once
# Needs libusb-1.0 (Debian: libusb-1.0-0-dev, Fedora: libusb1-devel; macOS: brew install libusb).
# Install on Linux: sudo ./install-linux.sh (systemd + udev); macOS and Windows: README.md.
CC      ?= cc
CFLAGS  ?= -Wall -Wextra -O2
VERSION := $(shell cat VERSION)
IMAGE   ?= ../build/b4.ihx
LIBUSB  := $(shell pkg-config --cflags --libs libusb-1.0 2>/dev/null || echo -lusb-1.0)
K2      := ../../libkore2
K2SRC   := $(K2)/src/kore2_fx2.c $(K2)/src/kore2_ihex.c

all: build/kore2-midi

build:
	mkdir -p $@

build/bin2c: bin2c.c | build
	$(CC) $(CFLAGS) -o $@ $<

# The image is rebuilt by make -C firmware; this only copies it in.
build/image.c: $(IMAGE) build/bin2c
	build/bin2c $(notdir $(IMAGE)) $(IMAGE) > $@

build/kore2-midi: kore2-midi.c autoload.c autoload.h build/image.c $(K2SRC) $(K2)/include/kore2_fx2.h VERSION
	$(CC) $(CFLAGS) -DKORE2_MIDI_VERSION='"$(VERSION)"' -I. -I$(K2)/include -o $@ kore2-midi.c autoload.c \
		build/image.c $(K2SRC) $(LIBUSB)

# No device needed: the built-in image parses, and with no KORE 2 on the bus
# once and status say so and exit 2. (With a KORE 2 plugged in, once loads it:
# this target refuses to run then.)
test: build/kore2-midi
	./build/kore2-midi --version
	@./build/kore2-midi status >/dev/null 2>&1; rc=$$?; if [ $$rc -ne 2 ]; then \
		echo "a KORE 2 is on the bus (or listing failed, $$rc): make test needs none"; exit 1; fi
	@./build/kore2-midi once; rc=$$?; [ $$rc -eq 2 ] && echo "once with no KORE 2: exit 2, as it should"
	@./build/kore2-midi once --at 1-200 >/dev/null 2>&1; [ $$? -eq 1 ] && echo "once --at 1-200: usage, as it should"
	@./build/kore2-midi bogus >/dev/null 2>&1; [ $$? -eq 1 ] && echo "an unknown command: usage, as it should"

clean:
	rm -rf build

.PHONY: all test clean
