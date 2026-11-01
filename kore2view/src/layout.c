#include "layout.h"
#include <string.h>

/*
 * Positions are pixel coordinates in the product photos front.jpg (1024x567) and
 * back.jpg (700x118) in reference/ (untracked), scaled uniformly onto the plates.
 *
 * What the photos settle: the control arrangement and the printed names (4+4
 * softkeys above and below a 4x2 knob grid, LCD in the middle, arrow cross under
 * it, Control/Sound/F1/F2/Enter/Esc round the wheel, Stop/Play/Rec, a speaker
 * button; rear: FS 1-2, PEDAL 1-2, USB, MIDI IN, MIDI OUT).
 *
 * What is still INFERRED (this is what the tool is there to test):
 *  - F1 = IO bit 4 and F2 = IO bit 0. FIRMWARE_NOTES calls them View and Menu (Linux
 *    driver comments); the tester's recorded press order for byte 0 was bits 2 6 4 0 3 5,
 *    which is Control, Sound, F1, F2, Enter, Esc in the device's reading order only if
 *    F1 = bit 4 and F2 = bit 0.
 *  - The speaker button is "Listen" (bit 12); it followed Record in the capture.
 *  - Softkeys: top row left to right is bits 19 18 17 16, bottom row 20 21 22 23
 *    (FIRMWARE_NOTES 5.4 pairing, and "top ones, then the bottom ones" in 10.6).
 *    Knobs K1-K4 are the top row, K5-K8 the bottom row, matching that pairing.
 *  - Arrow bits use the Linux names (bit 8 Right, 9 Down, 10 Up, 11 Left); the capture's
 *    order 11, 10, 8 is Left, Up, Right.
 *  - Rear analog order: FS 1, FS 2, PEDAL 1, PEDAL 2 = analog 0..3 (FIRMWARE_NOTES 5.3).
 */
struct raw {
    wkind kind;
    int id;
    const char *label;
    float px, py;
};

/* Softkey IO bit paired with knob k = 0..7: FIRMWARE_NOTES 5.4, ids 19,18,17,16,20,21,22,23. */
#define SK0 19
#define SK1 18
#define SK2 17
#define SK3 16
#define SK4 20
#define SK5 21
#define SK6 22
#define SK7 23

static const struct raw front_raw[] = {
    {W_SOFTKEY, SK0, "S1", 87, 140}, {W_SOFTKEY, SK1, "S2", 206, 140},
    {W_SOFTKEY, SK2, "S3", 324, 140}, {W_SOFTKEY, SK3, "S4", 443, 140},
    {W_KNOB, 0, "K1", 87, 226}, {W_KNOB, 1, "K2", 206, 226}, {W_KNOB, 2, "K3", 324, 226}, {W_KNOB, 3, "K4", 443, 226},
    {W_KNOB, 4, "K5", 87, 366}, {W_KNOB, 5, "K6", 206, 366}, {W_KNOB, 6, "K7", 324, 366}, {W_KNOB, 7, "K8", 443, 366},
    {W_SOFTKEY, SK4, "S5", 87, 451}, {W_SOFTKEY, SK5, "S6", 206, 451},
    {W_SOFTKEY, SK6, "S7", 324, 451}, {W_SOFTKEY, SK7, "S8", 443, 451},

    {W_LCD, 0, "LCD 128x64", 644, 242},
    {W_BUTTON, 10, "Up", 641, 322}, {W_BUTTON, 11, "Left", 568, 354},
    {W_BUTTON, 8, "Right", 712, 354}, {W_BUTTON, 9, "Down", 641, 385},

    {W_BUTTON, 2, "Control", 780, 208}, {W_BUTTON, 6, "Sound", 975, 208},
    {W_BUTTON, 4, "F1", 772, 296}, {W_BUTTON, 0, "F2", 990, 296},
    {W_BUTTON, 3, "Enter", 780, 381}, {W_BUTTON, 5, "Esc", 990, 381},
    {W_WHEEL, 0, "WHEEL", 880, 296},

    {W_BUTTON, 15, "Stop", 566, 451}, {W_BUTTON, 14, "Play", 642, 451}, {W_BUTTON, 13, "Rec", 715, 451},
    {W_BUTTON, 12, "Listen", 808, 455},
};

/* Rear: back.jpg x positions of the jacks, left to right. */
static const struct raw back_raw[] = {
    {W_FOOT, 0, "FS 1", 68, 0},
    {W_FOOT, 1, "FS 2", 107, 0},
    {W_PEDAL, 2, "PEDAL 1", 145, 0},
    {W_PEDAL, 3, "PEDAL 2", 182, 0},
    {W_JACK, -1, "USB", 400, 0},
    {W_JACK, -2, "MIDI IN", 487, 0},
    {W_JACK, -3, "MIDI OUT", 537, 0},
};

#define FRONT_S 0.94f
#define FRONT_PW 1024.0f
#define FRONT_PH 567.0f
#define BACK_S 1.75f
#define BACK_X0 40.0f
#define BACK_Y 668.0f

#define MAXW 64
static widget w[MAXW];
static int nw;

void layout_init(void)
{
    plate_rect fp = layout_front_plate();
    float fx = fp.x + (fp.w - FRONT_PW * FRONT_S) / 2, fy = fp.y + (fp.h - FRONT_PH * FRONT_S) / 2;
    nw = 0;
    for (size_t i = 0; i < sizeof front_raw / sizeof *front_raw; i++) {
        const struct raw *r = &front_raw[i];
        w[nw++] = (widget){r->kind, r->id, r->label, fx + r->px * FRONT_S, fy + r->py * FRONT_S};
    }
    for (size_t i = 0; i < sizeof back_raw / sizeof *back_raw; i++) {
        const struct raw *r = &back_raw[i];
        w[nw++] = (widget){r->kind, r->id, r->label, BACK_X0 + r->px * BACK_S, BACK_Y};
    }
}

const widget *layout_widgets(int *count)
{
    *count = nw;
    return w;
}

const widget *layout_find(wkind kind, int id)
{
    for (int i = 0; i < nw; i++)
        if (w[i].kind == kind && w[i].id == id)
            return &w[i];
    return NULL;
}

const widget *layout_button(int io_bit)
{
    const widget *b = layout_find(W_BUTTON, io_bit);
    return b ? b : layout_find(W_SOFTKEY, io_bit);
}

int layout_count(wkind kind)
{
    int n = 0;
    for (int i = 0; i < nw; i++)
        if (w[i].kind == kind || (kind == W_BUTTON && w[i].kind == W_SOFTKEY))
            n++;
    return n;
}

plate_rect layout_front_plate(void) { return (plate_rect){20, 44, 1010, 536}; }
plate_rect layout_back_plate(void) { return (plate_rect){20, 600, 1010, 150}; }
