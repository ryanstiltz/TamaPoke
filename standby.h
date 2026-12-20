#pragma once
#include <stdint.h>
#include <stdio.h>

// The standby clock (fork). Plugged in and left alone on the home screen, the
// pet screen gives way to a big clock on black: the time, the weekday and the
// date, and the creature underneath. An AMOLED draws nothing for black, so it
// is the kindest thing to leave on a desk all day; the picture also moves a few
// pixels every minute so nothing sits on the same pixels for hours. A touch
// brings the pet screen back, and that touch does nothing else.
//
// The idea is botero50's TamaPoke "funpack" standby clock (MIT); this is this
// fork's own code. PURE LOGIC: the sketch draws it (renderStandby).

#define STANDBY_IDLE_MS 90000UL   // untouched this long, on USB: the clock (the dim's own threshold)

struct StandbyCtx {
  bool enabled;     // the setting
  bool usb;         // on USB power
  bool screenOn;    // not put dark with PWR
  bool home;        // the pet screen with nothing open on it
  bool busy;        // a ceremony, an evolution, the starter choice...
  uint32_t idleMs;  // since the last touch
};

inline bool standbyDue(const StandbyCtx &c) {
  return c.enabled && c.usb && c.screenOn && c.home && !c.busy && c.idleMs > STANDBY_IDLE_MS;
}

// 0 = Sunday .. 6 = Saturday, from days since 1 Jan 1970 (a Thursday).
inline uint8_t standbyWeekday(uint32_t day) { return (uint8_t)((day + 4) % 7); }

// Days since 1 Jan 1970 -> year, month (1..12), day (1..31): the proleptic
// Gregorian calendar, by the usual era arithmetic.
inline void standbyCivil(uint32_t days, int *y, int *m, int *d) {
  const int32_t z = (int32_t)days + 719468;
  const int32_t era = z / 146097;
  const uint32_t doe = (uint32_t)(z - era * 146097);
  const uint32_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  const uint32_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  const uint32_t mp = (5 * doy + 2) / 153;
  const int dd = (int)(doy - (153 * mp + 2) / 5 + 1);
  const int mm = (int)(mp < 10 ? mp + 3 : mp - 9);
  *y = (int)yoe + era * 400 + (mm <= 2 ? 1 : 0);
  *m = mm;
  *d = dd;
}

// The time as the setting wants it: "13:05" (24 h) or "1:05" with *pm set
// (12 h: midnight is 12:xx AM, noon 12:xx PM).
inline void clockText(char *out, size_t n, int hour, int minute, bool h24, bool *pm) {
  hour %= 24;
  if (pm) *pm = hour >= 12;
  if (h24) snprintf(out, n, "%02d:%02d", hour, minute % 60);
  else snprintf(out, n, "%d:%02d", hour % 12 ? hour % 12 : 12, minute % 60);
}

// Where the picture sits this minute: one of nine spots in a 3x3 grid, STANDBY_SHIFT_PX
// apart, visited in an order that never repeats a neighbour twice running.
#define STANDBY_SHIFT_PX 6
inline void standbyShift(uint32_t minute, int *dx, int *dy) {
  static const uint8_t ORDER[9] = { 4, 0, 8, 2, 6, 1, 7, 3, 5 };
  const uint8_t k = ORDER[minute % 9];
  *dx = ((int)(k % 3) - 1) * STANDBY_SHIFT_PX;
  *dy = ((int)(k / 3) - 1) * STANDBY_SHIFT_PX;
}

// The big digits: 5 wide x 7 tall cells, one row per byte, the left cell in
// bit 4. Each lit cell is drawn as a rounded square, like dots on an old
// station clock.
#define STANDBY_GLYPH_W 5
#define STANDBY_GLYPH_H 7
static const uint8_t STANDBY_GLYPH[10][STANDBY_GLYPH_H] = {
  { 0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E },  // 0
  { 0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E },  // 1
  { 0x0E, 0x11, 0x01, 0x06, 0x08, 0x10, 0x1F },  // 2
  { 0x0E, 0x11, 0x01, 0x06, 0x01, 0x11, 0x0E },  // 3
  { 0x03, 0x05, 0x09, 0x11, 0x1F, 0x01, 0x01 },  // 4
  { 0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E },  // 5
  { 0x0E, 0x10, 0x10, 0x1E, 0x11, 0x11, 0x0E },  // 6
  { 0x1F, 0x01, 0x02, 0x04, 0x04, 0x04, 0x04 },  // 7
  { 0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E },  // 8
  { 0x0E, 0x11, 0x11, 0x0F, 0x01, 0x01, 0x0E },  // 9
};
// Width in cells of a run of digits and colons: a digit is 5 and a colon 1,
// with one empty cell between glyphs.
inline int standbyTextCells(const char *t) {
  int w = 0, n = 0;
  for (; *t; t++, n++) w += (*t == ':') ? 1 : STANDBY_GLYPH_W;
  return n ? w + n - 1 : 0;
}

// ---------- the faces (Settings > CLOCK > STYLE) ----------
// Six ways to show the time, each with the creature in it, and six inks to
// draw them in. Both are append-only: they are saved by number (sbface,
// sbink).
//   DOTS      the first face: dot-matrix digits, the date, the creature under
//   DIAL      hands on a round dial (the round screen is the dial), creature in the middle
//   ORBIT     the creature walks the rim, one step a minute: it IS the minute hand
//   SKY       the sun (or the moon) crosses an arc over the creature's horizon
//   LCD       seven-segment digits over their own unlit ghosts, the weekday lit in a row
//   PORTRAIT  the creature, big, the time small above it
enum : uint8_t { SB_FACE_DOTS = 0, SB_FACE_DIAL, SB_FACE_ORBIT, SB_FACE_SKY, SB_FACE_LCD, SB_FACE_PORTRAIT };
#define SB_FACE_COUNT 6
// TYPE is the creature's first type's colour (white for an egg).
enum : uint8_t { SB_INK_WHITE = 0, SB_INK_TYPE, SB_INK_AMBER, SB_INK_MINT, SB_INK_BLUE, SB_INK_ROSE };
#define SB_INK_COUNT 6

// DIAL: the hands, in degrees clockwise from 12. The hour hand creeps with the minutes.
inline void standbyHandsDeg(int hour, int minute, int *hDeg, int *mDeg) {
  minute %= 60;
  *mDeg = minute * 6;
  *hDeg = ((hour % 12) * 60 + minute) / 2;
}

// SKY: true by day (6:00 to 18:00, the sun), false by night (the moon); *permille
// is how far along its arc it is: 0 rising on the left, 1000 setting on the right.
inline bool standbySkyPos(int hour, int minute, int *permille) {
  const int m = (hour % 24) * 60 + minute % 60;
  const bool day = m >= 360 && m < 1080;
  const int t = day ? m - 360 : (m >= 1080 ? m - 1080 : m + 360);
  *permille = t * 1000 / 720;
  return day;
}

// LCD: segments a (top), b (top right), c (bottom right), d (bottom), e (bottom
// left), f (top left), g (middle) in bits 0..6.
static const uint8_t STANDBY_SEG7[10] = { 0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F };

// One frame's worth of what every face needs: the time, the burn-in shift, and
// the ink in three strengths (full, dim for the date, faint for the unlit).
// Here and not in the sketch, so Arduino's generated prototypes can see it.
struct SbFrame {
  uint32_t e, now, day;
  int dx, dy, hour, minute;
  bool have;   // the clock is set
  uint16_t ink, dim, faint;
};
