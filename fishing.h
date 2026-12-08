#pragma once
#include <stdint.h>
#include "items.h"

// Fork (ryanstiltz): FISHING, the happiness page's motion game. Pure rules (no
// hardware, no drawing), so the tests can pin them; the sketch feeds in what
// the motion sensor and the finger did.
//
//   CAST   flick the watch forward. The harder the flick, the further the
//          bobber lands, and further out the fish run bigger. (Or hold a
//          finger down and let go as the power meter peaks.)
//   WAIT   the bobber floats; a nibble or two may tease it. Jerking now
//          spooks the fish and the wait starts over.
//   BITE   the bobber goes under: jerk the wrist up (or tap) in time to hook.
//   REEL   turn the wrist in circles like a reel handle (or circle a finger
//          round the screen). The fish pulls in bursts; reeling hard into a
//          burst runs the line tension into the red, and too long in the red
//          snaps it. Stop reeling and the fish swims back out, and gets away.
//
// A session is FISH_CASTS casts. Each catch is a fish with a size in cm; a
// bigger fish is likelier to come up with something tangled on the line, a
// care item (or rarely a ball). It pays in happiness and bond, like the quiz.

#define FISH_CASTS 3

// ---- motion thresholds (tuned against a wrist on the board; FISHLOG prints
// what the sensor saw so they can be re-tuned) ----
#define FISH_CAST_G 1.8f      // |accel| past this (g) is a cast
#define FISH_CAST_DPS 420.0f  // ...or a wrist turn this fast (deg/s)
#define FISH_JERK_G 1.5f      // a hook: |accel| past this
#define FISH_JERK_DPS 260.0f  // ...or a wrist turn this fast
#define FISH_REEL_DPS 330.0f  // a full-speed reel: this much wrist rotation, smoothed
#define FISH_HOOK_MS 900      // how long the bobber stays under

// How strong a cast was, 0..1, from the peaks the flick reached.
inline float fishCastPower(float peakG, float peakDps) {
  float a = (peakG - 1.3f) / 2.2f;       // 1.3 g barely counts, 3.5 g is a full cast
  float g = (peakDps - 250.0f) / 650.0f; // or 250..900 deg/s of wrist
  float p = a > g ? a : g;
  return p < 0.15f ? 0.15f : p > 1.0f ? 1.0f : p;
}

// The fish on the line: its size from how far out it bit and a 16-bit roll.
// 12 cm close in, up to ~70 cm from a full cast.
inline uint8_t fishSizeCm(float power, uint16_t roll) {
  const int base = 12 + (int)(power * 30.0f);
  const int extra = (int)((uint32_t)(roll % 1000) * (uint32_t)(10 + (int)(power * 18.0f)) / 1000);
  const int lucky = (roll % 97 == 0) ? 12 : 0;   // the odd big one
  const int s = base + extra + lucky;
  return (uint8_t)(s > 99 ? 99 : s);
}

// ---- the fight ----
struct FishFight {
  float progress = 0;   // 0 where it bit .. 1 landed; below FISH_LOST it got away
  float tension = 0;    // 0..~1.3; past 1 is the red
  float redMs = 0;      // time spent in the red without a break
  float pull = 0;       // the fish's pull right now
  uint32_t burstUntil = 0, nextBurst = 0;
  uint8_t sizeCm = 20;
};
#define FISH_LOST -0.3f
#define FISH_SNAP_MS 700.0f
enum : uint8_t { FISH_FIGHTING = 0, FISH_LANDED, FISH_SNAPPED, FISH_ESCAPED };

inline void fishFightBegin(FishFight &f, uint8_t sizeCm, uint32_t now) {
  f = FishFight();
  f.sizeCm = sizeCm;
  f.nextBurst = now + 900;
}

// One step. `reel` is how hard the player reels, 0 (not at all) .. ~1.5
// (flat out); `rnd` any 16-bit random number (for the bursts' timing).
inline uint8_t fishFightStep(FishFight &f, float reel, float dt, uint32_t now, uint16_t rnd) {
  if (reel < 0) reel = 0;
  if (reel > 1.5f) reel = 1.5f;
  const float big = 0.75f + f.sizeCm / 100.0f;   // 0.87 .. 1.74: big fish pull harder
  if (now >= f.nextBurst) {
    f.burstUntil = now + 600 + rnd % 700;
    f.nextBurst = f.burstUntil + 1100 + (rnd >> 4) % 1600;
  }
  const bool burst = now < f.burstUntil;
  f.pull = (burst ? 0.78f : 0.26f) * big;
  // tension follows reeling against the pull, with a little lag
  const float target = reel * 0.55f + f.pull * 0.62f;
  f.tension += (target - f.tension) * (dt * 5.0f > 1 ? 1 : dt * 5.0f);
  // reeling brings it in, the pull takes it back out; a big fish is longer work
  f.progress += (reel * 0.26f - f.pull * 0.12f) / (0.6f + f.sizeCm / 80.0f) * dt;
  if (f.tension > 1.0f) f.redMs += dt * 1000.0f;
  else f.redMs = 0;
  if (f.redMs >= FISH_SNAP_MS) return FISH_SNAPPED;
  if (f.progress >= 1.0f) return FISH_LANDED;
  if (f.progress <= FISH_LOST) return FISH_ESCAPED;
  return FISH_FIGHTING;
}

// What came up tangled on the line with a landed fish, if anything. Bigger fish
// are likelier to bring something: 25% at 12 cm, ~60% at 70 cm. `roll` is any
// 32-bit random number: its low part picks whether, its high half what.
inline ItemKey fishFind(uint8_t sizeCm, uint32_t roll) {
  const uint16_t chance = (uint16_t)(250 + sizeCm * 5);   // per mille
  if (roll % 1000 >= chance) return ITEM_NONE;
  static const struct { ItemKey k; uint8_t w; } T[] = {
    { IT_ORANBERRY, 30 }, { IT_LUMBERRY, 16 }, { IT_SOAP, 16 }, { IT_SPONGE, 16 },
    { IT_SWEETAPPLE, 10 }, { IT_SWEETHEART, 8 }, { IT_GREATBALL, 4 },
  };
  uint16_t total = 0;
  for (const auto &e : T) total += e.w;
  uint16_t r = (uint16_t)((roll >> 16) % total);
  for (const auto &e : T) { if (r < e.w) return e.k; r -= e.w; }
  return ITEM_NONE;
}
