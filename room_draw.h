#pragma once
#include <stdint.h>

// The room's drawing types (fork), in a header so the sketch's generated
// prototypes can see them. See renderRoom in TamaPoke.ino.

// Where art pixels go: a buffer of w x h screen pixels, `s` of them an art
// pixel, art (0, 0) at screen (ox, oy), nothing outside the clip.
struct RoomDst {
  uint16_t *p; int w, h, s, ox, oy;
  int cx0, cy0, cx1, cy1;
};

// A doll's thumbnail, trimmed to what is drawn.
struct DollArt { const uint8_t *pal, *idx; int w, x0, y0, x1, y1; };
