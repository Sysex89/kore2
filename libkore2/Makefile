# libkore2: pure protocol layer builds with no dependencies; the USB layer and
# kore2ctl need libusb-1.0 (Debian: libusb-1.0-0-dev, Fedora: libusb1-devel).
CC      ?= gcc
CFLAGS  ?= -Wall -Wextra -O2
CFLAGS  += -Iinclude
LIBUSB  := $(shell pkg-config --cflags --libs libusb-1.0 2>/dev/null || echo -lusb-1.0)
PURE    := src/kore2_proto.c src/kore2_knob.c src/kore2_lcd.c

all: libkore2.a kore2ctl

libkore2.a: $(PURE) src/kore2_usb.c include/kore2.h
	$(CC) $(CFLAGS) -c $(PURE) src/kore2_usb.c $(shell pkg-config --cflags libusb-1.0 2>/dev/null)
	ar rcs $@ kore2_proto.o kore2_knob.o kore2_lcd.o kore2_usb.o
	rm -f *.o

kore2ctl: tools/kore2ctl.c libkore2.a
	$(CC) $(CFLAGS) -o $@ $< libkore2.a $(LIBUSB) -lm

# Tests need only the pure layer (no libusb, no device).
test: tests/test_proto.c $(PURE) include/kore2.h
	$(CC) $(CFLAGS) -o test_proto tests/test_proto.c $(PURE) -lm
	./test_proto

clean:
	rm -f *.o libkore2.a kore2ctl test_proto

.PHONY: all test clean
