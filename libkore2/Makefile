# libkore2: pure protocol layer builds with no dependencies; the USB layer and
# kore2ctl need libusb-1.0 (Debian: libusb-1.0-0-dev, Fedora: libusb1-devel).
CC      ?= gcc
CFLAGS  ?= -Wall -Wextra -O2
CFLAGS  += -Iinclude
LIBUSB  := $(shell pkg-config --cflags --libs libusb-1.0 2>/dev/null || echo -lusb-1.0)
PURE    := src/kore2_proto.c src/kore2_knob.c src/kore2_lcd.c src/kore2_ihex.c src/kore2_c2.c src/kore2_umidi.c src/kore2_map.c
USB     := src/kore2_usb.c src/kore2_fx2.c src/kore2_midi.c
HDR     := include/kore2.h include/kore2_fx2.h include/kore2_midi.h

all: libkore2.a kore2ctl

libkore2.a: $(PURE) $(USB) $(HDR)
	$(CC) $(CFLAGS) -c $(PURE) $(USB) $(shell pkg-config --cflags libusb-1.0 2>/dev/null)
	ar rcs $@ $(notdir $(PURE:.c=.o) $(USB:.c=.o))
	rm -f *.o

kore2ctl: tools/kore2ctl.c libkore2.a
	$(CC) $(CFLAGS) -o $@ $< libkore2.a $(LIBUSB) -lm

# Tests need only the pure layer (no libusb, no device).
test: tests/test_proto.c tests/test_ihex.c tests/test_c2.c tests/test_umidi.c tests/test_map.c $(PURE) $(HDR)
	$(CC) $(CFLAGS) -o test_proto tests/test_proto.c $(PURE) -lm
	$(CC) $(CFLAGS) -o test_ihex tests/test_ihex.c src/kore2_ihex.c
	$(CC) $(CFLAGS) -o test_umidi tests/test_umidi.c src/kore2_umidi.c
	$(CC) $(CFLAGS) -o test_c2 tests/test_c2.c src/kore2_c2.c src/kore2_ihex.c
	$(CC) $(CFLAGS) -o test_map tests/test_map.c src/kore2_map.c src/kore2_proto.c src/kore2_knob.c -lm
	./test_proto
	./test_ihex
	./test_c2
	./test_umidi
	./test_map

clean:
	rm -f *.o libkore2.a kore2ctl test_proto test_ihex test_c2 test_umidi test_map

.PHONY: all test clean
