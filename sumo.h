#pragma once
#include <stdint.h>
#include <math.h>

// Fork (ryanstiltz): SUMO's rules, pure (no hardware, no drawing), so the tests
// can play whole bouts. The sketch feeds in taps, the held finger and time.
//
// Both sides play by the same rules:
//   PUSH    a tap shoves the contact point toward the other's edge by `push`,
//           and costs SUMO_PUSH_COST stamina. Nothing drains between taps.
//   BRACE   a finger held down (past SUMO_HOLD_MS) digs in: the other side's
//           pushes move it only SUMO_BRACE_TAKE (15%) as far, but stamina drains
//           SUMO_BRACE_COST a second while it is held, and a braced side does
//           not push.
//   SPENT   a side that runs dry refills from empty in SUMO_REFILL_MS and can
//           neither push nor brace meanwhile. The other side carries on: you
//           do not wait for each other.
//   REST    a side that is fresh and has done nothing for SUMO_REST_AFTER_MS
//           gets SUMO_REST_PER_S back a second, so pacing yourself pays.
//
// How far a push goes comes from ATTACK, and how much stamina from HP, each
// against the other side's (the fourth root of the ratio, clamped 0.5..2, so
// 0.84x..1.19x each side and at most 1.41x between them). An equal opponent is
// an even fight; a stronger one has to be out-played.
//
// The opponent pushes three to five times a second at a pace of its own each
// round, surges now and then (a burst of fast pushes, best met by bracing),
// digs in when it is near its own edge, and when it runs low it sometimes
// stops to get its breath back: a chance to drive it out. A round ends with someone off the ring, or after SUMO_ROUND_MS with
// whoever is ahead. Best of three.

#define SUMO_PUSH_BASE 0.075f     // contact moved per push, between equals
#define SUMO_STAM_BASE 16.0f      // pushes in a full meter, between equals
#define SUMO_PUSH_COST 1.0f
#define SUMO_BRACE_COST 2.5f      // per second held
#define SUMO_BRACE_TAKE 0.15f     // a braced side feels this much of a push
#define SUMO_REFILL_MS 1800       // a spent side refills from empty in this long
#define SUMO_REST_PER_S 2.5f
#define SUMO_REST_AFTER_MS 500
#define SUMO_HOLD_MS 200          // a finger down this long is bracing
#define SUMO_ROUND_MS 20000UL
#define SUMO_FOE_GAP_MS 180       // the opponent's push every pace..pace+GAP_RND ms,
#define SUMO_FOE_GAP_RND 140      //   its pace set each round, SUMO_FOE_GAP_MS +-SUMO_FOE_PACE_RND
#define SUMO_FOE_PACE_RND 40
#define SUMO_FOE_BREATHER 40      // % chance, when low, that it stops to get its breath back
#define SUMO_FOE_BREATHE_TO 0.6f  // ...until its meter is this full
#define SUMO_SURGE_MS 900         // a surge: this long at a push every
#define SUMO_SURGE_GAP_MS 80
// what a bout is worth (Pet::trainSumo turns points into training)
#define SUMO_WIN_PTS 14.0f        // a round won, times the opponent's worth
#define SUMO_LOSE_PTS 5.0f        // a round lost still wore your creature out
#define SUMO_BOUT_PTS 10.0f       // winning the bout, times the worth

// One side's edge from a stat against the other side's: 0.84..1.19.
inline float sumoEdge(uint16_t self, uint16_t other) {
  if (!self) self = 1;
  if (!other) other = 1;
  float r = (float)self / other;
  r = r < 0.5f ? 0.5f : r > 2.0f ? 2.0f : r;
  return sqrtf(sqrtf(r));
}

// How hard the opponent is, 0.5..2: the geometric mean of its ATTACK and HP
// over yours. Scales what winning is worth.
inline float sumoWorth(uint16_t atk, uint16_t foeAtk, uint16_t hp, uint16_t foeHp) {
  if (!atk) atk = 1;
  if (!hp) hp = 1;
  float w = sqrtf(((float)foeAtk / atk) * ((float)foeHp / hp));
  return w < 0.5f ? 0.5f : w > 2.0f ? 2.0f : w;
}

struct SumoSide {
  float push = SUMO_PUSH_BASE;
  float stamMax = SUMO_STAM_BASE, stam = SUMO_STAM_BASE;
  bool tired = false, bracing = false;
  uint32_t lastActMs = 0;
};

inline void sumoSideInit(SumoSide &s, uint16_t atk, uint16_t otherAtk, uint16_t hp, uint16_t otherHp) {
  s = SumoSide();
  s.push = SUMO_PUSH_BASE * sumoEdge(atk, otherAtk);
  s.stamMax = s.stam = SUMO_STAM_BASE * sumoEdge(hp, otherHp);
}

// A push by `me` against `them`; dir +1 for you (toward the opponent's edge),
// -1 for the opponent. False if it cannot push (spent or braced).
inline bool sumoPush(SumoSide &me, const SumoSide &them, float &p, int dir, uint32_t now) {
  if (me.tired || me.bracing) return false;
  me.stam -= SUMO_PUSH_COST;
  me.lastActMs = now;
  if (me.stam <= 0) { me.stam = 0; me.tired = true; }
  p += (float)dir * me.push * (them.bracing ? SUMO_BRACE_TAKE : 1.0f);
  return true;
}

// Time passes for one side: refilling if spent, else bracing if it wants to,
// else resting once it has been idle a moment.
inline void sumoSideStep(SumoSide &s, bool wantBrace, float dt, uint32_t now) {
  if (s.tired) {
    s.bracing = false;
    s.stam += s.stamMax * dt * 1000.0f / SUMO_REFILL_MS;
    if (s.stam >= s.stamMax) { s.stam = s.stamMax; s.tired = false; s.lastActMs = now; }
    return;
  }
  s.bracing = wantBrace;
  if (s.bracing) {
    s.lastActMs = now;
    s.stam -= SUMO_BRACE_COST * dt;
    if (s.stam <= 0) { s.stam = 0; s.tired = true; s.bracing = false; }
    return;
  }
  if (now - s.lastActMs >= SUMO_REST_AFTER_MS) {
    s.stam += SUMO_REST_PER_S * dt;
    if (s.stam > s.stamMax) s.stam = s.stamMax;
  }
}

// The opponent's mind.
struct SumoFoeAI {
  uint32_t nextPush = 0, surgeAt = 0, surgeUntil = 0, braceUntil = 0, nextThink = 0;
  uint16_t pace = SUMO_FOE_GAP_MS;
  bool breather = false;   // stopped to get its breath back
};

inline void sumoFoeBegin(SumoFoeAI &a, uint32_t now, uint16_t rnd) {
  a = SumoFoeAI();
  a.pace = (uint16_t)(SUMO_FOE_GAP_MS - SUMO_FOE_PACE_RND + (rnd >> 6) % (2 * SUMO_FOE_PACE_RND + 1));
  a.nextPush = now + 300;
  a.surgeAt = now + 2000 + rnd % 2500;
  a.nextThink = now + 800;
}

inline bool sumoFoeSurging(const SumoFoeAI &a, uint32_t now) { return now < a.surgeUntil && !a.breather; }

// One step of the opponent: it decides whether to dig in, then pushes when due.
// `rnd` is any 16-bit random number.
inline void sumoFoeStep(SumoFoeAI &a, SumoSide &foe, const SumoSide &you, float &p,
                        float dt, uint32_t now, uint16_t rnd) {
  bool brace = now < a.braceUntil;
  if (a.breather && (foe.tired || foe.stam >= foe.stamMax * SUMO_FOE_BREATHE_TO || p > 0.7f)) a.breather = false;
  if (!foe.tired && !brace && !a.breather && now >= a.nextThink) {
    a.nextThink = now + 700;
    // near its own edge with breath to spare, it may dig in
    if (p > 0.45f && foe.stam > foe.stamMax * 0.4f && rnd % 100 < 45) {
      a.braceUntil = now + 600 + rnd % 400;
      brace = true;
    } else if (foe.stam < foe.stamMax * 0.35f && p > -0.7f && rnd % 100 < SUMO_FOE_BREATHER) {
      a.breather = true;   // low: it stops to get its breath back
    }
  }
  if (now >= a.surgeAt) {
    a.surgeUntil = now + SUMO_SURGE_MS;
    a.surgeAt = now + 3000 + (uint32_t)(rnd >> 4) % 3000;
  }
  sumoSideStep(foe, brace, dt, now);
  if (!foe.tired && !foe.bracing && !a.breather && now >= a.nextPush) {
    sumoPush(foe, you, p, -1, now);
    a.nextPush = now + (sumoFoeSurging(a, now) ? SUMO_SURGE_GAP_MS
                                               : a.pace + (uint32_t)(rnd >> 4) % SUMO_FOE_GAP_RND);
  }
}
