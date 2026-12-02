# kore2view: SDL3 front end for libkore2.
#   Fedora: sudo dnf install gcc make sdl3-devel libusb1-devel
#   Debian: sudo apt install gcc make libsdl3-dev libusb-1.0-0-dev   (SDL3 >= 3.2 for SDL_RenderDebugText)
CC      ?= gcc
CFLAGS  ?= -Wall -Wextra -O2
CFLAGS  += -I../libkore2/include $(shell pkg-config --cflags sdl3)
LIBS    := ../libkore2/libkore2.a $(shell pkg-config --libs sdl3) $(shell pkg-config --libs libusb-1.0 2>/dev/null || echo -lusb-1.0) -lm
SRC     := src/main.c src/source.c src/layout.c src/ui.c src/draw.c src/fw.c src/fwpanel.c src/x11guard.c
HDR     := $(wildcard src/*.h) ../libkore2/include/kore2.h ../libkore2/include/kore2_fx2.h ../libkore2/include/kore2_midi.h

all: kore2view kore2bench

# Always ask libkore2's own Makefile, so edits to its sources are picked up.
../libkore2/libkore2.a: FORCE
	$(MAKE) -C ../libkore2 libkore2.a

FORCE:

kore2view: $(SRC) $(HDR) ../libkore2/libkore2.a
	$(CC) $(CFLAGS) -o $@ $(SRC) $(LIBS)

# The bench in a terminal: the same worker, live view and checks, no window (src/kore2bench.c).
CLI_SRC := src/kore2bench.c src/cli.c src/source.c src/layout.c src/ui.c src/fw.c

kore2bench: $(CLI_SRC) $(HDR) ../libkore2/libkore2.a
	$(CC) $(CFLAGS) -o $@ $(CLI_SRC) $(LIBS)

# ---- the bench against a fake KORE 2 (tests/README.md) ----
# build/bench_<x> runs src/fw.c's checks for one image with libusb replaced by
# tests/fake_usb.c and the device by tests/fake_dev.c. The fake's stock
# firmware is tools/fx2/common (fw-A's clean-room copy of v8, at its last
# milestone, bcdDevice 0x0008) under gcc, renamed stock_* so it links into one
# program with the image under test: EE, SM or fw-B's B4.
FWC        := ../tools/fx2/common
FAKE_FLAGS := -std=gnu11 -O1 -g -Wall -Wextra -DFX2_HOST_TEST -I$(FWC)
FWC_H      := $(wildcard $(FWC)/*.h)
STOCK_SRC  := usb desc ep1 inputs outputs lcd midi
STOCK_DEF  := -DFWA_BCD=0x0008 -DFWA_INPUTS -DFWA_OUTPUTS -DFWA_LCD -DFWA_MIDI
BENCH_SRC  := src/fw.c src/source.c src/ui.c src/layout.c src/cli.c tests/bench.c tests/fake_usb.c ../firmware/loader/autoload.c
FAKE_DEPS  := tests/fake_dev.c tests/fake_dev.h $(FWC_H) ../libkore2/include/kore2.h
FAKE_LIBS   = build/fake/stock.o ../libkore2/libkore2.a $(shell pkg-config --libs sdl3) -lpthread -lm

# One object per copy of the firmware. Its zero-initialised globals go into a
# section of their own (fw_*_bss), which fake_dev.c clears at every restart as
# SDCC's startup clears RAM. Stock's symbols get the prefix stock_, except the
# ones it only refers to (the model's hooks, libc), which keep their names.
build/fake/stock.o: $(addprefix $(FWC)/,$(addsuffix .c,$(STOCK_SRC))) $(FWC_H)
	mkdir -p build/fake/stock
	for f in $(STOCK_SRC); do $(CC) $(FAKE_FLAGS) $(STOCK_DEF) -c -o build/fake/stock/$$f.o $(FWC)/$$f.c || exit 1; done
	ld -r -o build/fake/stock/all.o $(patsubst %,build/fake/stock/%.o,$(STOCK_SRC))
	nm -u build/fake/stock/all.o | awk '{print "stock_" $$2 " " $$2}' > build/fake/stock/keep
	objcopy --prefix-symbols=stock_ build/fake/stock/all.o build/fake/stock/prefixed.o
	objcopy --redefine-syms=build/fake/stock/keep --rename-section .bss=fw_stock_bss build/fake/stock/prefixed.o $@

# One run of a bench program: prints the checklist, keeps the output and the whole log in build/.
# $(call RUN,program,run name,options)
RUN = @./build/$(1) $(3) --log build/$(2).log > build/$(2).out 2>&1; rc=$$?; sed -n '/^checks:/,$$p' build/$(2).out; exit $$rc

# EE, the U101 dumper (tools/fx2/eedump): the fake's U101 is a 24C64 at 0x51
# with a made-up C2 image, and fake_dev.c runs eedump_run() as the image's boot.
EED := ../tools/fx2/eedump
build/fake/cloneEE.o: $(EED)/eedump.c $(EED)/eedump.h $(FWC_H)
	mkdir -p build/fake/cloneEE
	$(CC) $(FAKE_FLAGS) -DFWA_EEPROM -I$(EED) -c -o build/fake/cloneEE/eedump.o $(EED)/eedump.c
	objcopy --rename-section .bss=fw_clone_bss build/fake/cloneEE/eedump.o $@

build/bench_ee: $(BENCH_SRC) $(HDR) $(FAKE_DEPS) $(EED)/eedump.h build/fake/cloneEE.o build/fake/stock.o ../libkore2/libkore2.a
	$(CC) $(FAKE_FLAGS) -DEEDUMP -I$(EED) -I../libkore2/include -c -o build/fake/fake_devEE.o tests/fake_dev.c
	$(CC) $(CFLAGS) -DEEDUMP -o $@ $(BENCH_SRC) build/fake/fake_devEE.o build/fake/cloneEE.o $(FAKE_LIBS)

bench-ee: build/bench_ee
	$(call RUN,bench_ee,bench-ee)

# SM, the safe-mode test (tools/fx2/safemode): the image hands EP0 back to the
# fake's core, which then presents its own device; the bench finds it by its
# port, and loads the stock copy back from a backup file the bench program
# writes from the fake's U101.
SMD := ../tools/fx2/safemode
build/fake/cloneSM.o: $(SMD)/safemode.c $(SMD)/safemode.h $(FWC_H)
	mkdir -p build/fake
	$(CC) $(FAKE_FLAGS) -I$(SMD) -c -o $@ $(SMD)/safemode.c

build/bench_sm: $(BENCH_SRC) $(HDR) $(FAKE_DEPS) $(SMD)/safemode.h build/fake/cloneSM.o build/fake/stock.o ../libkore2/libkore2.a
	$(CC) $(FAKE_FLAGS) -DSAFEMODE -I$(SMD) -I../libkore2/include -c -o build/fake/fake_devSM.o tests/fake_dev.c
	$(CC) $(CFLAGS) -DSAFEMODE -o $@ $(BENCH_SRC) build/fake/fake_devSM.o build/fake/cloneSM.o $(FAKE_LIBS)

bench-sm: build/bench_sm
	$(call RUN,bench_sm,bench-sm)
# The core presenting Cypress's IDs instead of the EEPROM header's: the bench must not care which.
bench-sm-cypress: build/bench_sm
	$(call RUN,bench_sm,bench-sm-cypress,--cypress-ids)
# No backup file: the three rescue checks must be skipped, the rest pass.
bench-sm-nobackup: build/bench_sm
	$(call RUN,bench_sm,bench-sm-nobackup,--no-backup)

# The rescue through the bare chip (notes 10.26), with the SM build's fake:
# plugged in with JP2's cap off it is Cypress's 04b4:8613, the bench's rescue
# entry loads v8 from the backup through it, and the person puts the cap back
# at the replug. -buscap: the cap carries the I2C pull-up too, so the panel
# check must FAIL; -nobackup: everything after the bare chip is skipped.
bench-rescue: build/bench_sm
	$(call RUN,bench_sm,bench-rescue,--rescue)
bench-rescue-buscap: build/bench_sm
	$(call RUN,bench_sm,bench-rescue-buscap,--rescue --bus-needs-cap)
bench-rescue-nobackup: build/bench_sm
	$(call RUN,bench_sm,bench-rescue-nobackup,--rescue --no-backup)

# fw-B (firmware/): firmware/common and full/b4.c under gcc, a USB-MIDI device
# on 1209:0001 that the fake's class driver binds to; stock is the same copy
# as above, for the load and the replug. firmware/common's headers go first on
# the include path: they carry the names of tools/fx2/common's. Not its i2c.c:
# fake_dev.c is the I2C bus, and the LCD's bus goes to fake_dev.c's model.
MIDC      := ../firmware/common
MIDC_H    := $(wildcard $(MIDC)/*.h)
FWB_FLAGS := -std=gnu11 -O1 -g -Wall -Wextra -DFX2_HOST_TEST -I$(MIDC) -DFWB_I2C_WRITE -DFWB_SCREEN -DFWB_BCD=0xB004
FWB_SRC   := $(addprefix $(MIDC)/,usb.c desc.c umidi.c debug.c din.c panel.c knob.c map.c leds.c lcd.c screen.c) \
	../firmware/full/b4.c

build/fake/cloneB4.o: $(FWB_SRC) $(MIDC_H)
	mkdir -p build/fake/cloneB4
	for f in $(FWB_SRC); do $(CC) $(FWB_FLAGS) -c -o build/fake/cloneB4/$$(basename $$f .c).o $$f || exit 1; done
	ld -r -o build/fake/cloneB4/all.o $(patsubst %.c,build/fake/cloneB4/%.o,$(notdir $(FWB_SRC)))
	objcopy --rename-section .bss=fw_clone_bss build/fake/cloneB4/all.o $@

build/bench_b4: $(BENCH_SRC) $(HDR) $(FAKE_DEPS) $(MIDC_H) build/fake/cloneB4.o build/fake/stock.o ../libkore2/libkore2.a
	$(CC) $(FWB_FLAGS) -DFWB -I$(FWC) -I../libkore2/include -c -o build/fake/fake_devB4.o tests/fake_dev.c
	$(CC) $(CFLAGS) -DFWB -o $@ $(BENCH_SRC) build/fake/fake_devB4.o build/fake/cloneB4.o $(FAKE_LIBS)

bench-b4: build/bench_b4
	$(call RUN,bench_b4,bench-b4)
# A person who answers STOP: the LED walk's and the display's two checks must fail.
bench-b4-stop: build/bench_b4
	$(call RUN,bench_b4,bench-b4-stop,--stop)
# No cable from MIDI OUT to MIDI IN: port 2's loop checks are skipped, and the rest still pass.
bench-b4-nocable: build/bench_b4
	$(call RUN,bench_b4,bench-b4-nocable,--no-cable)
# A person who presses a button while asked to keep off: "Controls port: at rest" must fail, and
# the peek must still find the firmware's event counts equal to what the bench read.
bench-b4-fidget: build/bench_b4
	$(call RUN,bench_b4,bench-b4-fidget,--fidget)
# The same press 100 ms in, while the bench still waits for an echo of its note: it must be named
# a control's event, not taken for echo (a knob on the unit, 2026-11-17).
bench-b4-fidget-early: build/bench_b4
	$(call RUN,bench_b4,bench-b4-fidget-early,--fidget-early)
# An OS with no MIDI class driver: "OS MIDI driver bound" must fail, and the rest still pass.
bench-b4-nodriver: build/bench_b4
	$(call RUN,bench_b4,bench-b4-nodriver,--no-driver)

# The loader: no load by the bench. A loader thread runs firmware/loader/autoload.c (kore2-midi's
# core) with b4.ihx against the fake, as the installed loader would; the person replugs when asked.
# -none: no loader runs, so "Loads by itself" must fail; -stale: the loader's image differs from
# b4.ihx in one byte, so "RAM = the image" must fail.
bench-loader: build/bench_b4
	$(call RUN,bench_b4,bench-loader,--autoload)
bench-loader-none: build/bench_b4
	$(call RUN,bench_b4,bench-loader-none,--autoload --no-loader)
bench-loader-stale: build/bench_b4
	$(call RUN,bench_b4,bench-loader-stale,--autoload --stale-loader)

images: FORCE
	$(MAKE) -C ../tools/fx2 all
	$(MAKE) -C ../firmware all

# kore2bench itself (src/kore2bench.c) against the fake, with EE's image: no
# person, so it must stop at its timeout (exit 3) with every check passed but
# the replug, its checklist printed and its log saved.
build/kore2bench_fake_ee: $(CLI_SRC) tests/kb_fake.c tests/fake_usb.c build/bench_ee
	$(CC) $(CFLAGS) -DEEDUMP -o $@ $(CLI_SRC) tests/kb_fake.c tests/fake_usb.c build/fake/fake_devEE.o \
		build/fake/cloneEE.o $(FAKE_LIBS)

bench-cli: build/kore2bench_fake_ee
	./build/kore2bench_fake_ee --fw-dir ../tools/fx2/build --log build/bench-cli.log --timeout 0.4 eedump \
		> build/bench-cli.out 2>&1; test $$? -eq 3 || { cat build/bench-cli.out; echo 'bench-cli: exit code not 3'; exit 1; }
	grep -q '^  \[ .. \] Replug: stock is back' build/bench-cli.out && ! grep -q '^  \[FAIL\]' build/bench-cli.out \
		&& test $$(grep -c '^  \[PASS\]' build/bench-cli.out) -ge 5 && grep -q '^log: build/bench-cli.log' build/bench-cli.out \
		&& test -s build/bench-cli.log || { cat build/bench-cli.out; echo 'bench-cli: NOT as expected'; exit 1; }
	@echo 'bench-cli: kore2bench ran EE against the fake, as expected'

# Every run; a minute or two of real time each, so run them side by side: make -j10 bench
BENCH_RUNS := bench-ee bench-sm bench-sm-cypress bench-sm-nobackup bench-rescue bench-rescue-buscap bench-rescue-nobackup \
	bench-b4 bench-b4-stop bench-b4-nocable bench-b4-fidget bench-b4-fidget-early bench-b4-nodriver \
	bench-loader bench-loader-none bench-loader-stale bench-cli

bench: images
	$(MAKE) $(BENCH_RUNS)

clean:
	rm -f kore2view kore2bench build/kore2bench_fake_ee build/bench_ee build/bench_sm build/bench_b4 \
		build/bench-*.log build/bench-*.out build/bench-*.backups/* build/fake/*.o build/fake/stock/* build/fake/clone*/*

.PHONY: all clean FORCE images bench $(BENCH_RUNS)
