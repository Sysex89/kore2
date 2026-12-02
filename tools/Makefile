# kore2_load (a firmware image into the KORE 2's RAM, a peek, a RAM test) and,
# in fx2/, the two tool images EE and SM. README.md has the use.
CC      ?= gcc
CFLAGS  ?= -Wall -Wextra -O2
VERSION := 0.9.0
CFLAGS  += -DKORE2_VERSION='"$(VERSION)"'
LIBUSB  := $(shell pkg-config --cflags --libs libusb-1.0 2>/dev/null || echo -lusb-1.0)
K2      := ../libkore2
FX2SRC  := $(K2)/src/kore2_fx2.c $(K2)/src/kore2_ihex.c

all: kore2_load images

kore2_load: kore2_load.c $(FX2SRC) $(K2)/include/kore2_fx2.h
	$(CC) $(CFLAGS) -I$(K2)/include -o $@ kore2_load.c $(FX2SRC) $(LIBUSB)

images:
	$(MAKE) -C fx2

test:
	$(MAKE) -C fx2 test

clean:
	rm -f kore2_load
	$(MAKE) -C fx2 clean

.PHONY: all images test clean
