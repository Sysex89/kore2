/*
 * The firmware bench without its window: one loop that feeds the live view's
 * events to the worker (fw.c) and reports, as text, what the window would
 * show: each check as it changes, each request to the person (the prompt, or
 * a running check whose note asks for a replug or a press), the device's
 * state, and the LCD picture the bench sends. kore2bench runs it against the
 * KORE 2. The fake-device harness (tests/bench.c) runs it with its scripted
 * person as the hook, so every one of its runs goes through this code too.
 */
#ifndef CLI_H
#define CLI_H

#include "fw.h"
#include "source.h"
#include <signal.h>
#include <stdint.h>

typedef struct {
    int notify;                  /* also show each request to the person as a desktop notification (notify-send) */
    unsigned timeout_ms;         /* stop with checks still open after this long; 0: never */
    volatile sig_atomic_t *stop; /* set from outside (SIGINT) to stop early; may be NULL */
} cli_opts;

/* Called once a frame after the status is read. Returns nonzero while it
 * still has actions pending: the run is not over until it returns 0. */
typedef int (*cli_hook)(void *ctx, const fw_status *st, source *src);

/* Runs until the job started on fw has ended with no check waiting or
 * running, the timeout passes, or *o->stop is set. st holds the last status.
 * Returns 1 if every check ended. hook may be NULL. */
int cli_loop(fw_worker *fw, source *src, const cli_opts *o, fw_status *st, cli_hook hook, void *ctx);

/* Prints the checklist. Returns how many checks FAILED. */
int cli_print_checks(const fw_status *st);

/* The 128x64 LCD picture (the LCD's page layout, 1024 bytes) in ASCII, two
 * pixel rows per character line, inside a frame. */
void cli_print_lcd(const uint8_t *fb);

#endif
