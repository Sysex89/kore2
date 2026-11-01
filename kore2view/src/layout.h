/*
 * Widget table for the on-screen KORE 2.
 *
 * Every widget is a HYPOTHESIS about the device: "IO bit N is the button drawn
 * here". Checking that hypothesis is the whole point of kore2view, so the
 * bit -> widget table lives in layout.c as plain data and is meant to be edited.
 */
#ifndef LAYOUT_H
#define LAYOUT_H

/* Logical canvas; SDL scales it to the window (letterboxed). */
#define CANVAS_W 1600 /* 1280 for the panel and log, then the firmware column */
#define CANVAS_H 780

typedef enum {
    W_BUTTON,  /* id = IO bit 0..15 (kore2 FIRMWARE_NOTES 4.3) */
    W_SOFTKEY, /* id = IO bit 16..23 */
    W_KNOB,    /* id = knob 0..7 (rotation and touch) */
    W_WHEEL,   /* the alphadial */
    W_FOOT,    /* rear footswitch port, id = analog index 0..1 */
    W_PEDAL,   /* rear pedal port, id = analog index 2..3 */
    W_LCD,     /* the display (not driven by this tool) */
    W_JACK,    /* rear connector this tool cannot observe */
} wkind;

typedef struct {
    wkind kind;
    int id;
    const char *label;
    float x, y; /* centre, in canvas pixels */
} widget;

typedef struct {
    float x, y, w, h;
} plate_rect;

void layout_init(void);
const widget *layout_widgets(int *count);
/* Button lookup by IO bit; matches both W_BUTTON and W_SOFTKEY. NULL if the bit has no widget. */
const widget *layout_button(int io_bit);
const widget *layout_find(wkind kind, int id);
int layout_count(wkind kind); /* W_BUTTON counts softkeys too */
plate_rect layout_front_plate(void);
plate_rect layout_back_plate(void);

#endif
