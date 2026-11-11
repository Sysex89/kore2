#include "map.h"

#define N MAP_NONE
/* IO bit:                              0   1   2   3   4   5   6   7 */
const __code uint8_t map_note[24] = {47, N, 44, 48, 46, 49, 45, N,
                                     /* 8   9  10  11  12  13  14  15 */
                                     53, 51, 50, 52, 57, 56, 55, 54,
                                     /* 16  17  18  19  20  21  22  23 */
                                     39, 38, 37, 36, 40, 41, 42, 43};
#undef N
const __code uint8_t map_touch_knob[8] = {3, 7, 2, 6, 1, 5, 0, 4};
const __code uint8_t map_cc_analog[4] = {64, 66, 11, 4};
