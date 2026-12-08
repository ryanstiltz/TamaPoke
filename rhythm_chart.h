#pragma once
#include <stdint.h>
#include "music.h"

// Fork (ryanstiltz): the rhythm trainer's notes, charted from a jukebox tune.
//
// Walk both channels in time order exactly as the audio task plays them (each
// loops back past its own intro) and take a note onset whenever it falls far
// enough after the last one taken. Rests are not notes. The first `easy` notes
// are at least `gapEasy` ms apart, the next `mid` at least `gapMid`, the rest at
// least `gapHard`: a steady start that gets busier, but always on the song's own
// notes. Nothing lands before `firstMs`, so the first ring has time to close.
// A tune that runs dry (it cannot, looping, but a broken table could) is
// finished with steady beats. Returns how many notes came from the tune.
// `freq`, if given, gets each note's Game Boy frequency register (higher is a
// higher pitch; 0 for a filler beat), so the game can put it in a lane.
struct RhyGaps { uint8_t easy, mid; uint16_t gapEasy, gapMid, gapHard; };
static const RhyGaps RHY_GAPS = { 12, 8, 480, 360, 280 };

inline uint8_t rhythmChart(const MusicTrack &t, uint32_t *at, uint8_t count,
                           uint32_t firstMs, const RhyGaps &g = RHY_GAPS,
                           uint16_t *freq = nullptr) {
  uint16_t i1 = 0, i2 = 0;
  uint32_t t1 = 0, t2 = 0, last = 0;
  uint8_t n = 0;
  for (int guard = 0; n < count && guard < 8000; guard++) {
    if (!t.n1 && !t.n2) break;
    const bool one = !t.n2 || (t.n1 && t1 <= t2);
    const MusicNote *e;
    uint32_t when;
    if (one) { if (i1 >= t.n1) i1 = t.loop1; e = &t.ch1[i1++]; when = t1; t1 += e->ms; }
    else { if (i2 >= t.n2) i2 = t.loop2; e = &t.ch2[i2++]; when = t2; t2 += e->ms; }
    if (!e->freq || when < firstMs) continue;
    const uint16_t gap = n < g.easy ? g.gapEasy : n < g.easy + g.mid ? g.gapMid : g.gapHard;
    if (n && when < last + gap) continue;
    if (freq) freq[n] = e->freq;
    at[n++] = when;
    last = when;
  }
  const uint8_t fromTune = n;
  if (!n) last = firstMs > 600 ? firstMs - 600 : 0;
  while (n < count) { last += 600; if (freq) freq[n] = 0; at[n++] = last; }
  return fromTune;
}
