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
# build/bench_m<N> runs src/fw.c's checks for fw/build/m<N>.ihx with libusb
# replaced by tests/fake_usb.c and the device by tests/fake_dev.c, which runs
# fw/common under gcc: the clone at milestone N, and stock (fw/common at M6
# level, bcdDevice 0x0008) renamed stock_* so both link into one program.
FWC        := ../fw/common
FAKE_FLAGS := -std=gnu11 -O1 -g -Wall -Wextra -DFX2_HOST_TEST -I$(FWC)
FWC_H      := $(wildcard $(FWC)/*.h)
STOCK_SRC  := usb desc ep1 inputs outputs lcd midi
STOCK_DEF  := -DFWA_BCD=0x0008 -DFWA_INPUTS -DFWA_OUTPUTS -DFWA_LCD -DFWA_MIDI
CLONE_SRC_2 := usb desc ep1 debug
CLONE_SRC_3 := $(CLONE_SRC_2) inputs
CLONE_SRC_4 := $(CLONE_SRC_3) outputs
CLONE_SRC_5 := $(CLONE_SRC_4) lcd gfx splash
CLONE_SRC_6 := $(CLONE_SRC_5) midi
CLONE_DEF_2 := -DFWA_BCD=0xA002
CLONE_DEF_3 := -DFWA_BCD=0xA003 -DFWA_INPUTS
CLONE_DEF_4 := -DFWA_BCD=0xA004 -DFWA_INPUTS -DFWA_OUTPUTS
CLONE_DEF_5 := -DFWA_BCD=0xA005 -DFWA_INPUTS -DFWA_OUTPUTS -DFWA_LCD -DFWA_SPLASH
CLONE_DEF_6 := -DFWA_BCD=0xA006 -DFWA_INPUTS -DFWA_OUTPUTS -DFWA_LCD -DFWA_SPLASH -DFWA_MIDI
BENCH_MS   := 2 3 4 5 6
BENCH_SRC  := src/fw.c src/source.c src/ui.c src/layout.c src/cli.c tests/bench.c tests/fake_usb.c ../midi/loader/autoload.c
FAKE_DEPS  := tests/fake_dev.c tests/fake_dev.h $(FWC_H) ../libkore2/include/kore2.h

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

define BENCH_template
build/fake/clone$(1).o: $$(addprefix $(FWC)/,$$(addsuffix .c,$$(CLONE_SRC_$(1)))) $(FWC_H)
	mkdir -p build/fake/clone$(1)
	for f in $$(CLONE_SRC_$(1)); do $$(CC) $$(FAKE_FLAGS) $$(CLONE_DEF_$(1)) -c -o build/fake/clone$(1)/$$$$f.o $(FWC)/$$$$f.c || exit 1; done
	ld -r -o build/fake/clone$(1)/all.o $$(patsubst %,build/fake/clone$(1)/%.o,$$(CLONE_SRC_$(1)))
	objcopy --rename-section .bss=fw_clone_bss build/fake/clone$(1)/all.o $$@

build/bench_m$(1): $(BENCH_SRC) $(HDR) $(FAKE_DEPS) build/fake/clone$(1).o build/fake/stock.o ../libkore2/libkore2.a
	$$(CC) $$(FAKE_FLAGS) $$(CLONE_DEF_$(1)) -DMILESTONE=$(1) -I../libkore2/include -c -o build/fake/fake_dev$(1).o tests/fake_dev.c
	$$(CC) $$(CFLAGS) -DMILESTONE=$(1) -o $$@ $(BENCH_SRC) build/fake/fake_dev$(1).o build/fake/clone$(1).o \
		build/fake/stock.o ../libkore2/libkore2.a $$(shell pkg-config --libs sdl3) -lpthread -lm

# bench-m<N>: one run; prints the checklist, keeps the output and the whole log in build/
bench-m$(1): build/bench_m$(1)
	@./build/bench_m$(1) --log build/bench-m$(1).log > build/bench-m$(1).out 2>&1; rc=$$$$?; \
		sed -n '/^checks:/,$$$$p' build/bench-m$(1).out; exit $$$$rc
endef
$(foreach m,$(BENCH_MS),$(eval $(call BENCH_template,$(m))))

# EE, the U101 dumper (fw/eedump): no stock-clone pairing; the fake's U101 is a
# 24C64 at 0x51 with a made-up C2 image, and fake_dev.c runs eedump_run() as
# the image's boot.
EED := ../fw/eedump
build/fake/cloneEE.o: $(EED)/eedump.c $(EED)/eedump.h $(FWC_H)
	mkdir -p build/fake/cloneEE
	$(CC) $(FAKE_FLAGS) -DFWA_EEPROM -I$(EED) -c -o build/fake/cloneEE/eedump.o $(EED)/eedump.c
	objcopy --rename-section .bss=fw_clone_bss build/fake/cloneEE/eedump.o $@

build/bench_ee: $(BENCH_SRC) $(HDR) $(FAKE_DEPS) $(EED)/eedump.h build/fake/cloneEE.o build/fake/stock.o ../libkore2/libkore2.a
	$(CC) $(FAKE_FLAGS) -DEEDUMP -DMILESTONE=0 -DFWA_BCD=0 -I$(EED) -I../libkore2/include -c -o build/fake/fake_devEE.o tests/fake_dev.c
	$(CC) $(CFLAGS) -DEEDUMP -DMILESTONE=0 -o $@ $(BENCH_SRC) build/fake/fake_devEE.o build/fake/cloneEE.o \
		build/fake/stock.o ../libkore2/libkore2.a $(shell pkg-config --libs sdl3) -lpthread -lm

bench-ee: build/bench_ee
	@./build/bench_ee --log build/bench-ee.log > build/bench-ee.out 2>&1; rc=$$?; \
		sed -n '/^checks:/,$$p' build/bench-ee.out; exit $$rc

# SM, the safe-mode test (fw/safemode): the clone hands EP0 back to the fake's
# core, which then presents its own device; the bench finds it by its port,
# and loads the stock copy back from a backup file the bench program writes
# from the fake's U101.
SMD := ../fw/safemode
build/fake/cloneSM.o: $(SMD)/safemode.c $(SMD)/safemode.h $(FWC_H)
	mkdir -p build/fake
	$(CC) $(FAKE_FLAGS) -I$(SMD) -c -o $@ $(SMD)/safemode.c

build/bench_sm: $(BENCH_SRC) $(HDR) $(FAKE_DEPS) $(SMD)/safemode.h build/fake/cloneSM.o build/fake/stock.o ../libkore2/libkore2.a
	$(CC) $(FAKE_FLAGS) -DSAFEMODE -DMILESTONE=0 -DFWA_BCD=0 -I$(SMD) -I../libkore2/include -c -o build/fake/fake_devSM.o tests/fake_dev.c
	$(CC) $(CFLAGS) -DSAFEMODE -DMILESTONE=0 -o $@ $(BENCH_SRC) build/fake/fake_devSM.o build/fake/cloneSM.o \
		build/fake/stock.o ../libkore2/libkore2.a $(shell pkg-config --libs sdl3) -lpthread -lm

bench-sm: build/bench_sm
	@./build/bench_sm --log build/bench-sm.log > build/bench-sm.out 2>&1; rc=$$?; \
		sed -n '/^checks:/,$$p' build/bench-sm.out; exit $$rc
# The core presenting Cypress's IDs instead of the EEPROM header's: the bench must not care which.
bench-sm-cypress: build/bench_sm
	@./build/bench_sm --cypress-ids --log build/bench-sm-cypress.log > build/bench-sm-cypress.out 2>&1; rc=$$?; \
		sed -n '/^checks:/,$$p' build/bench-sm-cypress.out; exit $$rc
# No backup file: the three rescue checks must be skipped, the rest pass.
bench-sm-nobackup: build/bench_sm
	@./build/bench_sm --no-backup --log build/bench-sm-nobackup.log > build/bench-sm-nobackup.out 2>&1; rc=$$?; \
		sed -n '/^checks:/,$$p' build/bench-sm-nobackup.out; exit $$rc

# The rescue through the bare chip (notes 10.26), with the SM build's fake:
# plugged in with JP2's cap off it is Cypress's 04b4:8613, the bench's rescue
# entry loads v8 from the backup through it, and the person puts the cap back
# at the replug. -buscap: the cap carries the I2C pull-up too, so the panel
# check must FAIL; -nobackup: everything after the bare chip is skipped.
bench-rescue: build/bench_sm
	@./build/bench_sm --rescue --log build/bench-rescue.log > build/bench-rescue.out 2>&1; rc=$$?; \
		sed -n '/^checks:/,$$p' build/bench-rescue.out; exit $$rc
bench-rescue-buscap: build/bench_sm
	@./build/bench_sm --rescue --bus-needs-cap --log build/bench-rescue-buscap.log > build/bench-rescue-buscap.out 2>&1; \
		rc=$$?; sed -n '/^checks:/,$$p' build/bench-rescue-buscap.out; exit $$rc
bench-rescue-nobackup: build/bench_sm
	@./build/bench_sm --rescue --no-backup --log build/bench-rescue-nobackup.log > build/bench-rescue-nobackup.out 2>&1; \
		rc=$$?; sed -n '/^checks:/,$$p' build/bench-rescue-nobackup.out; exit $$rc

# fw-B (midi/): no stock-clone pairing either. The clone is midi/common under
# gcc at milestone B<N> (B1 and B2 with their own main-loop pass), a USB-MIDI
# device on 1209:0001 that the fake's class driver binds to; stock is the same
# fw/common copy as above, for the load and the replug. midi/common's headers
# go first on the include path: they carry the names of fw/common's.
MIDC       := ../midi/common
MIDC_H     := $(wildcard $(MIDC)/*.h)
FWB_FLAGS  := -std=gnu11 -O1 -g -Wall -Wextra -DFX2_HOST_TEST -I$(MIDC)
FWB_SRC_0  := $(addprefix $(MIDC)/,usb.c desc.c umidi.c debug.c)
FWB_SRC_1  := $(FWB_SRC_0) $(MIDC)/din.c ../midi/b1/b1.c
# B2: its own main-loop pass, the panel, the knob decode and the map; not
# midi/common/i2c.c, since fake_dev.c is the I2C bus (as it is for fw/common).
FWB_SRC_2  := $(FWB_SRC_0) $(MIDC)/din.c $(MIDC)/panel.c $(MIDC)/knob.c $(MIDC)/map.c ../midi/b2/b2.c
# B3: B2's, the LEDs and its own pass; its I2C writes go to fake_dev.c's i2c_write too.
FWB_SRC_3  := $(FWB_SRC_0) $(MIDC)/din.c $(MIDC)/panel.c $(MIDC)/knob.c $(MIDC)/map.c $(MIDC)/leds.c ../midi/b3/b3.c
FWB_DEFS_3 := -DFWB_I2C_WRITE
# B4: B3's, the LCD's bus and the display, and its own pass; the bus goes to fake_dev.c's LCD model.
FWB_SRC_4  := $(FWB_SRC_0) $(MIDC)/din.c $(MIDC)/panel.c $(MIDC)/knob.c $(MIDC)/map.c $(MIDC)/leds.c $(MIDC)/lcd.c \
	$(MIDC)/screen.c ../midi/b4/b4.c
FWB_DEFS_4 := -DFWB_I2C_WRITE -DFWB_SCREEN
BENCH_BS   := 0 1 2 3 4

define BENCHB_template
build/fake/cloneB$(1).o: $$(FWB_SRC_$(1)) $(MIDC_H)
	mkdir -p build/fake/cloneB$(1)
	for f in $$(FWB_SRC_$(1)); do $$(CC) $$(FWB_FLAGS) $$(FWB_DEFS_$(1)) -DFWB_BCD=0xB00$(1) -c -o build/fake/cloneB$(1)/$$$$(basename $$$$f .c).o $$$$f || exit 1; done
	ld -r -o build/fake/cloneB$(1)/all.o $$(patsubst %.c,build/fake/cloneB$(1)/%.o,$$(notdir $$(FWB_SRC_$(1))))
	objcopy --rename-section .bss=fw_clone_bss build/fake/cloneB$(1)/all.o $$@

build/bench_b$(1): $(BENCH_SRC) $(HDR) $(FAKE_DEPS) $(MIDC_H) build/fake/cloneB$(1).o build/fake/stock.o ../libkore2/libkore2.a
	$$(CC) $$(FWB_FLAGS) $$(FWB_DEFS_$(1)) -DFWB=$(1) -DFWB_BCD=0xB00$(1) -DMILESTONE=0 -I$(FWC) -I../libkore2/include -c -o build/fake/fake_devB$(1).o tests/fake_dev.c
	$$(CC) $$(CFLAGS) -DFWB=$(1) -DMILESTONE=0 -o $$@ $(BENCH_SRC) build/fake/fake_devB$(1).o build/fake/cloneB$(1).o \
		build/fake/stock.o ../libkore2/libkore2.a $$(shell pkg-config --libs sdl3) -lpthread -lm

bench-b$(1): build/bench_b$(1)
	@./build/bench_b$(1) --log build/bench-b$(1).log > build/bench-b$(1).out 2>&1; rc=$$$$?; \
		sed -n '/^checks:/,$$$$p' build/bench-b$(1).out; exit $$$$rc
endef
$(foreach b,$(BENCH_BS),$(eval $(call BENCHB_template,$(b))))

# B2 without the cable: its loop checks are skipped too, and the controls still pass.
bench-b2-nocable: build/bench_b2
	@./build/bench_b2 --no-cable --log build/bench-b2-nocable.log > build/bench-b2-nocable.out 2>&1; rc=$$?; \
		sed -n '/^checks:/,$$p' build/bench-b2-nocable.out; exit $$rc

# B2 with a person who presses a button while asked to keep off: "Controls port: at rest" must fail,
# and the peek must still find the firmware's event counts equal to what the bench read.
bench-b2-fidget: build/bench_b2
	@./build/bench_b2 --fidget --log build/bench-b2-fidget.log > build/bench-b2-fidget.out 2>&1; rc=$$?; \
		sed -n '/^checks:/,$$p' build/bench-b2-fidget.out; exit $$rc

# The same press 100 ms in, while the bench still waits for an echo of its note: it must be named
# a control's event, not taken for echo (a knob on the unit, 2026-11-17).
bench-b2-fidget-early: build/bench_b2
	@./build/bench_b2 --fidget-early --log build/bench-b2-fidget-early.log > build/bench-b2-fidget-early.out 2>&1; rc=$$?; \
		sed -n '/^checks:/,$$p' build/bench-b2-fidget-early.out; exit $$rc

# B3 with a person who answers STOP after the LED walk: "LEDs: panel = screen" must fail.
bench-b3-stop: build/bench_b3
	@./build/bench_b3 --stop --log build/bench-b3-stop.log > build/bench-b3-stop.out 2>&1; rc=$$?; \
		sed -n '/^checks:/,$$p' build/bench-b3-stop.out; exit $$rc

# B4 with a person who answers STOP: the LED walk's and the display's two checks must fail.
bench-b4-stop: build/bench_b4
	@./build/bench_b4 --stop --log build/bench-b4-stop.log > build/bench-b4-stop.out 2>&1; rc=$$?; \
		sed -n '/^checks:/,$$p' build/bench-b4-stop.out; exit $$rc

# B5: no load by the bench. A loader thread runs midi/loader/autoload.c (kore2-midi's core) with
# b4.ihx against the fake, as the installed loader would; the person replugs when asked.
# -noloader: none runs, so "Loads by itself" must fail; -stale: the loader's image differs from
# b4.ihx in one byte, so "RAM = the image" must fail.
bench-b5: build/bench_b4
	@./build/bench_b4 --autoload --log build/bench-b5.log > build/bench-b5.out 2>&1; rc=$$?; \
		sed -n '/^checks:/,$$p' build/bench-b5.out; exit $$rc
bench-b5-noloader: build/bench_b4
	@./build/bench_b4 --autoload --no-loader --log build/bench-b5-noloader.log > build/bench-b5-noloader.out 2>&1; rc=$$?; \
		sed -n '/^checks:/,$$p' build/bench-b5-noloader.out; exit $$rc
bench-b5-stale: build/bench_b4
	@./build/bench_b4 --autoload --stale-loader --log build/bench-b5-stale.log > build/bench-b5-stale.out 2>&1; rc=$$?; \
		sed -n '/^checks:/,$$p' build/bench-b5-stale.out; exit $$rc

# B1 without the cable from MIDI OUT to MIDI IN: port 2's loop must be skipped.
bench-b1-nocable: build/bench_b1
	@./build/bench_b1 --no-cable --log build/bench-b1-nocable.log > build/bench-b1-nocable.out 2>&1; rc=$$?; \
		sed -n '/^checks:/,$$p' build/bench-b1-nocable.out; exit $$rc

# An OS with no MIDI class driver: "OS MIDI driver bound" must fail, and the rest still pass.
bench-b0-nodriver: build/bench_b0
	@./build/bench_b0 --no-driver --log build/bench-b0-nodriver.log > build/bench-b0-nodriver.out 2>&1; rc=$$?; \
		sed -n '/^checks:/,$$p' build/bench-b0-nodriver.out; exit $$rc

midi-images: FORCE
	$(MAKE) -C ../midi all

# The person answering STOP (M5: the three questions must fail), and M6 without the MIDI cable.
bench-m5-stop: build/bench_m5
	@./build/bench_m5 --stop --log build/bench-m5-stop.log > build/bench-m5-stop.out 2>&1; rc=$$?; \
		sed -n '/^checks:/,$$p' build/bench-m5-stop.out; exit $$rc
bench-m6-nocable: build/bench_m6
	@./build/bench_m6 --no-cable --log build/bench-m6-nocable.log > build/bench-m6-nocable.out 2>&1; rc=$$?; \
		sed -n '/^checks:/,$$p' build/bench-m6-nocable.out; exit $$rc

fw-images: FORCE
	$(MAKE) -C ../fw all

# Every run; a minute or two of real time each, so run them side by side: make -j8 bench
# kore2bench itself (src/kore2bench.c) against the fake, with EE's image: no
# person, so it must stop at its timeout (exit 3) with every check passed but
# the replug, its checklist printed and its log saved.
build/kore2bench_fake_ee: $(CLI_SRC) tests/kb_fake.c tests/fake_usb.c build/bench_ee
	$(CC) $(CFLAGS) -DEEDUMP -o $@ $(CLI_SRC) tests/kb_fake.c tests/fake_usb.c build/fake/fake_devEE.o \
		build/fake/cloneEE.o build/fake/stock.o ../libkore2/libkore2.a $(shell pkg-config --libs sdl3) -lpthread -lm

bench-cli: build/kore2bench_fake_ee
	./build/kore2bench_fake_ee --fw-dir ../fw/build --log build/bench-cli.log --timeout 0.4 eedump \
		> build/bench-cli.out 2>&1; test $$? -eq 3 || { cat build/bench-cli.out; echo 'bench-cli: exit code not 3'; exit 1; }
	grep -q '^  \[ .. \] Replug: stock is back' build/bench-cli.out && ! grep -q '^  \[FAIL\]' build/bench-cli.out \
		&& test $$(grep -c '^  \[PASS\]' build/bench-cli.out) -ge 5 && grep -q '^log: build/bench-cli.log' build/bench-cli.out \
		&& test -s build/bench-cli.log || { cat build/bench-cli.out; echo 'bench-cli: NOT as expected'; exit 1; }
	@echo 'bench-cli: kore2bench ran EE against the fake, as expected'

bench: fw-images midi-images
	$(MAKE) $(addprefix bench-m,$(BENCH_MS)) bench-m5-stop bench-m6-nocable bench-ee \
		$(addprefix bench-b,$(BENCH_BS)) bench-b1-nocable bench-b2-nocable bench-b2-fidget bench-b2-fidget-early bench-b3-stop bench-b4-stop bench-b5 bench-b5-noloader bench-b5-stale bench-b0-nodriver bench-sm bench-sm-cypress \
		bench-sm-nobackup bench-rescue bench-rescue-buscap bench-rescue-nobackup bench-cli

clean:
	rm -f kore2view kore2bench build/kore2bench_fake_ee build/bench-cli.* build/bench_m? build/bench_b? build/bench_ee build/bench_sm build/bench-m* build/bench-b* \
		build/bench-ee* build/bench-sm*.log build/bench-sm*.out build/bench-sm*.backups/* \
		build/bench-rescue*.log build/bench-rescue*.out build/bench-rescue*.backups/* \
		build/fake/*.o build/fake/stock/* build/fake/clone*/*

.PHONY: all clean FORCE bench fw-images midi-images $(addprefix bench-m,$(BENCH_MS)) bench-m5-stop bench-m6-nocable \
	bench-ee $(addprefix bench-b,$(BENCH_BS)) bench-b1-nocable bench-b2-nocable bench-b2-fidget bench-b2-fidget-early bench-b3-stop bench-b4-stop bench-b5 bench-b5-noloader bench-b5-stale bench-b0-nodriver bench-sm bench-sm-cypress \
	bench-sm-nobackup bench-rescue bench-rescue-buscap bench-rescue-nobackup bench-cli
