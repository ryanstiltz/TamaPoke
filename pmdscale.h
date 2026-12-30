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
// (games 0.6, gallery 1.2, the room 0.5; battle has a squeezed curve of its own, below), so a creature is the same size RELATIVE to the others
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
// Battle (maxS 4) is not a share of the home size: its two creatures stand in slots of their own (the
// foe's top right, under the glass's rim and beside its name plate: about 104 px tall and 160 wide; yours
// at the bottom left). So its sizes are the same curve squeezed into what a slot holds, 80 to 104 px, which
// keeps the order (a Wailord still dwarfs a Pikachu) and keeps the giants on the glass. It may zoom below
// two screen pixels to a sprite pixel, as the room does.
#define PMD_BATTLE_S 4
inline float pmdBattleFromHome(float t) { return 80.0f + (t - 95.0f) * (104.0f - 80.0f) / (180.0f - 95.0f); }   // home target px -> battle target px
inline uint32_t pmdTallCap(uint8_t maxS) { return maxS == PMD_BATTLE_S ? 10600 : 25000; }   // rows * zoom%, the most a body may reach
inline uint16_t pmdMinZoom(uint8_t maxS) { return (maxS <= 2 || maxS == PMD_BATTLE_S) ? 100 : 200; }
inline uint16_t pmdZoomFor(int16_t dex, const PmdBody &b, uint8_t maxS) {
  if (maxS < 2 || dex < 1 || dex > DEX_COUNT || b.base <= b.top || b.right < b.left) return 0;
  const float bodyH = (float)(b.base - b.top), bodyW = (float)(b.right - b.left + 1);
  const float ctx = maxS <= 2 ? 0.5f : maxS / 5.0f;                // the context's room: home 5, battle 4, game 3, gallery 6, the room 2
  const bool battle = maxS == PMD_BATTLE_S;
  float pct = (battle ? pmdBattleFromHome(pmdTargetPx(DEX_HEIGHT_DM[dex])) : pmdTargetPx(DEX_HEIGHT_DM[dex]) * ctx) * 100.0f / bodyH;
  const float wide = (battle ? 16000.0f : 30000.0f * ctx) / bodyW, tall = pmdTallCap(maxS) / bodyH;   // a wide or tall creature stays on the glass
  if (pct > wide) pct = wide;
  if (pct > tall) pct = tall;
  const float lo = (float)pmdMinZoom(maxS);                        // the room and battle may draw a sprite pixel at one to two screen pixels
  return (uint16_t)(pct < lo ? lo : lroundf(pct));
}
