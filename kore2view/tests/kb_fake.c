/*
 * Links kore2bench itself (src/kore2bench.c, unchanged) against the fake
 * KORE 2: this starts the fake before main(), with a MIDI cable, so the real
 * program's main, image choice, loop, log saving and exit code run against it
 * (`make bench-cli`). No scripted person: the run ends by its timeout with
 * the replug still to do, which is exit 3.
 */
#include "fake_dev.h"

__attribute__((constructor)) static void kb_fake_start(void)
{
    fdev_start(1);
}
