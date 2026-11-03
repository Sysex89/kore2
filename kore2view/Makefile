# kore2view: SDL3 front end for libkore2.
#   Fedora: sudo dnf install gcc make sdl3-devel libusb1-devel
#   Debian: sudo apt install gcc make libsdl3-dev libusb-1.0-0-dev   (SDL3 >= 3.2 for SDL_RenderDebugText)
CC      ?= gcc
CFLAGS  ?= -Wall -Wextra -O2
CFLAGS  += -I../libkore2/include $(shell pkg-config --cflags sdl3)
LIBS    := ../libkore2/libkore2.a $(shell pkg-config --libs sdl3) $(shell pkg-config --libs libusb-1.0 2>/dev/null || echo -lusb-1.0) -lm
SRC     := src/main.c src/source.c src/layout.c src/ui.c src/draw.c src/fw.c src/fwpanel.c src/x11guard.c
HDR     := $(wildcard src/*.h) ../libkore2/include/kore2.h ../libkore2/include/kore2_fx2.h

all: kore2view

# Always ask libkore2's own Makefile, so edits to its sources are picked up.
../libkore2/libkore2.a: FORCE
	$(MAKE) -C ../libkore2 libkore2.a

FORCE:

kore2view: $(SRC) $(HDR) ../libkore2/libkore2.a
	$(CC) $(CFLAGS) -o $@ $(SRC) $(LIBS)

clean:
	rm -f kore2view

.PHONY: all clean FORCE
