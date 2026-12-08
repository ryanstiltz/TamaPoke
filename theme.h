#pragma once
#include <stdint.h>
#include "species.h"

// Fork (ryanstiltz): colour themes. The page and card colour (UI_BG_DAY), the
// faded/empty colour (UI_TRACK) and a new ACCENT for buttons and selections
// become runtime values, so Settings can switch them. Status colours (UI_BAR_OK
// green = good/done, WARN, BAD), the ink, sprites and scenery are not themed:
// a red theme must not make a full care bar read as an alarm.
//
// Theme 0 is the original cream and green. The rest are combinations from Sanzo
// Wada's "A Dictionary of Color Combinations" (1933-34), by their number in the
// book, with colour values from mattdesl/dictionary-of-colour-combinations
// (MIT). Each pairs a light page colour from the combination with its boldest
// colour that white text stays readable on (>= 3:1); the track is the page
// colour 16% of the way to the ink.
struct UiTheme {
  const char *bgName, *accentName;
  uint16_t combo;            // Wada's combination number, 0 for the original
  uint16_t bg, accent, track;
};
static const UiTheme UI_THEMES[] = {
  { "CLASSIC", "", 0, 0xF77C, 0x5DCD, 0xDE97 },   // the original: #f2efe1, #58b868, #d8d2bd
  { "PALE LEMON YELLOW", "BENZOL GREEN", 281, 0xFF75, 0x04B1, 0xDE73 },   // #ffefae, #00978d, track #ddcf9b
  { "SEASHELL PINK", "BLUE", 88, 0xFEB7, 0x0377, 0xDDD4 },   // #fdd4bd, #006eb8, track #dbb9a7
  { "NILE BLUE", "PEACH RED", 250, 0xBF3C, 0xF2C6, 0xA639 },   // #bce4e5, #f15a30, track #a5c6c9
  { "HERMOSA PINK", "PANSY PURPLE", 273, 0xFE19, 0x7887, 0xDD56 },   // #f9c1ce, #7d133a, track #d8a9b6
  { "SULPHER YELLOW", "COSSACK GREEN", 135, 0xF778, 0x43A8, 0xD675 },   // #f5ecc2, #437742, track #d5cdac
  { "CINNAMON BUFF", "DEEP LYONS BLUE", 344, 0xFE2F, 0x1A10, 0xDD6E },   // #fdc57e, #1c4286, track #dbac72
  { "NEUTRAL GRAY", "POMPEIAN RED", 324, 0xB5F8, 0xA927, 0xA535 },   // #b6bfc1, #ab2439, track #a0a7ab
  { "PALE KING'S BLUE", "BLUE VIOLET", 196, 0xA6BC, 0x6294, 0x95D9 },   // #a7d4e4, #6450a1, track #93b9c8
  { "TURQUOISE GREEN", "BURNT SIENNA", 285, 0xB6F9, 0xAA84, 0x9E16 },   // #b5decc, #ae5224, track #9fc1b4
  { "FAWN", "DUSKY MADDER VIOLET", 18, 0xD594, 0x48E9, 0xB4D2 },   // #d1b0a7, #4e1d4c, track #b69b95
};
#define UI_THEME_COUNT (uint8_t)(sizeof(UI_THEMES) / sizeof(UI_THEMES[0]))

extern uint8_t gTheme;
extern uint16_t gThemeBg, gThemeAccent, gThemeTrack;

#undef UI_BG_DAY
#define UI_BG_DAY gThemeBg
#undef UI_TRACK
#define UI_TRACK gThemeTrack
#define UI_ACCENT gThemeAccent
// Light text on a coloured fill (a ticked goal, a pressed toggle): the original
// cream, fixed, so it stays readable whatever the page colour is.
#define UI_CREAM 0xF77C
