#pragma once
#include <stdint.h>
#include <math.h>
#include "dex_height.h"

// How big the pet is drawn (fork, 2026-12-29).
//
// It used to be one whole-number zoom from the sprite's FRAME height (170 / frame h): but a frame's
// size says how the artist boxed the picture, not how big the creature is, and the padding in it
// varies from a third of the frame to a twentieth. The result: drawn size had no relation to real
// size (correlation 0.07 across the whole dex): MEWTWO came out smaller than PIKACHU.
//
// Now the creature's BODY (the rows and columns that are not clear, over its idle frames) is
// measured when it is loaded, and the whole-number zoom is the one that brings that body nearest
// to a size that follows the species' real height (dex_height.h):
//
//     target px = 110 * (height in m / 0.4) ^ 0.216, between 95 and 180
//
// A gentle curve, so Pikachu (0.4 m) is ~110 px, a 1 m creature ~134, a 1.7 m one ~151, Mewtwo ~156,
// a 3 m one ~170 and the giants stop at 180: heights stay in order, the smallest are still a good size
// to enjoy, and the big ones do not leave the glass.
// The zoom stays whole (crisp pixels). Only the big contexts (maxS >= 3: the home screen, the
// gallery, battle, the games) and the room use it, each at its own share of the home screen's size
// (battle 0.8, games 0.6, gallery 1.2, the room 0.5), so a creature is the same size RELATIVE to the others
// wherever it is drawn. Only the decorative wildlife (maxS 1, drawn at a fixed zoom) keeps its own.
struct PmdBody { uint8_t frameH = 0, top = 0, base = 0, left = 0, right = 0; };   // idle frame height; body rows [top, base), columns [left, right]

inline float pmdTargetPx(uint16_t heightDm) {
  const float m = heightDm ? heightDm / 10.0f : 0.8f;
  float t = 110.0f * powf(m / 0.4f, 0.216f);
  return t < 95.0f ? 95.0f : (t > 180.0f ? 180.0f : t);
}

// The zoom for a species' idle body, in percent (300 = three screen pixels to a sprite pixel): the one
// that brings the body to its target. 0: not enough to go on, use the old rule. The zoom is no longer
// whole: whole steps are a third of the target apart, and they were enough to draw MEWTWO no taller
// than a PIKACHU, or a MAGIKARP taller than both. A fractional zoom is a touch less even in its pixels
// (a few are drawn a screen pixel wider) and puts every creature where its height says.
inline uint16_t pmdZoomFor(int16_t dex, const PmdBody &b, uint8_t maxS) {
  if (maxS < 2 || dex < 1 || dex > DEX_COUNT || b.base <= b.top || b.right < b.left) return 0;
  const float bodyH = (float)(b.base - b.top), bodyW = (float)(b.right - b.left + 1);
  const float ctx = maxS <= 2 ? 0.5f : maxS / 5.0f;                // the context's room: home 5, battle 4, game 3, gallery 6, the room 2
  float pct = pmdTargetPx(DEX_HEIGHT_DM[dex]) * ctx * 100.0f / bodyH;
  const float wide = 30000.0f * ctx / bodyW, tall = 25000.0f / bodyH;   // a wide or tall creature stays on the glass
  if (pct > wide) pct = wide;
  if (pct > tall) pct = tall;
  const float lo = maxS <= 2 ? 100.0f : 200.0f;                    // the room may draw a sprite pixel at one to two screen pixels
  return (uint16_t)(pct < lo ? lo : lroundf(pct));
}
