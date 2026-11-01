# libkore2: pure protocol layer builds with no dependencies; the USB layer and
# kore2ctl need libusb-1.0 (Debian: libusb-1.0-0-dev, Fedora: libusb1-devel).
CC      ?= gcc
CFLAGS  ?= -Wall -Wextra -O2
CFLAGS  += -Iinclude
LIBUSB  := $(shell pkg-config --cflags --libs libusb-1.0 2>/dev/null || echo -lusb-1.0)
PURE    := src/kore2_proto.c src/kore2_knob.c src/kore2_lcd.c src/kore2_ihex.c
USB     := src/kore2_usb.c src/kore2_fx2.c

all: libkore2.a kore2ctl

libkore2.a: $(PURE) $(USB) include/kore2.h include/kore2_fx2.h
	$(CC) $(CFLAGS) -c $(PURE) $(USB) $(shell pkg-config --cflags libusb-1.0 2>/dev/null)
	ar rcs $@ $(notdir $(PURE:.c=.o) $(USB:.c=.o))
	rm -f *.o

kore2ctl: tools/kore2ctl.c libkore2.a
	$(CC) $(CFLAGS) -o $@ $< libkore2.a $(LIBUSB) -lm

# Tests need only the pure layer (no libusb, no device).
test: tests/test_proto.c tests/test_ihex.c $(PURE) include/kore2.h include/kore2_fx2.h
	$(CC) $(CFLAGS) -o test_proto tests/test_proto.c $(PURE) -lm
	$(CC) $(CFLAGS) -o test_ihex tests/test_ihex.c src/kore2_ihex.c
	./test_proto
	./test_ihex

clean:
	rm -f *.o libkore2.a kore2ctl test_proto test_ihex

.PHONY: all test clean
