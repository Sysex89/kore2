#include "map.h"

#define N MAP_NONE
/* IO bit:                                 0   1    2    3    4    5    6  7 */
const __code uint8_t map_cc_button[24] = {113, N, 110, 114, 112, 115, 111, N,
                                          /* 8    9   10   11  12  13  14  15 */
                                          119, 117, 116, 118, 88, 87, 86, 85,
                                          /* 16   17   18   19   20   21   22   23 */
                                          105, 104, 103, 102, 106, 107, 108, 109};
#undef N
const __code uint8_t map_touch_knob[8] = {3, 7, 2, 6, 1, 5, 0, 4};
const __code uint8_t map_cc_analog[4] = {64, 66, 11, 4};

/* B3. The LED map is NI's (FIRMWARE_NOTES 5.4), confirmed LED by LED on the
 * unit (10.16): libkore2's k2_button_led, k2_softkey_led and k2_ring_led.
 * Each LED is set by the CC its own control sends: a button's or softkey's
 * CC, a knob's turn CC for its ring, the wheel's CC 15 for LED 25, and
 * MAP_CC_BACKLIGHT for LED 30. tests/test_leds.c holds both tables against
 * libkore2's. */
/* LED:                              0    1    2    3    4    5    6    7 */
const __code uint8_t map_led_cc[32] = {104, 22, 18, 108, 105, 23, 19, 109,
                                       /* 8    9   10   11   12   13   14   15 */
                                       102, 20, 16, 106, 103, 21, 17, 107,
                                       /* 16  17   18  19   20  21   22  23 */
                                       116, 88, 118, 87, 117, 86, 119, 85,
                                       /* 24  25   26   27   28   29  30   31 */
                                       114, 15, 110, 112, 113, 115, 89, 111};
#define T LOCAL_TOUCH
/* LED:                                 0      1      2   3   4      5      6   7 */
const __code uint8_t map_led_local[32] = {17, T | 3, T | 2, 22, 16, T | 1, T | 0, 23,
                                          /* 8      9     10  11  12     13     14  15 */
                                          19, T | 7, T | 6, 20, 18, T | 5, T | 4, 21,
                                          /* 16 17  18  19 20  21 22  23 */
                                          10, 12, 11, 13, 9, 14, 8, 15,
                                          /* 24        25 26 27 28 29        30 31 */
                                          3, LOCAL_ON, 2, 4, 0, 5, LOCAL_ON, 6};
#undef T
