#pragma once
#include <stdint.h>
#include <stddef.h>

// Fork: the COMMANDER tracker -- a life, poison and commander-damage counter for
// a table of 2..6 players, on one board lying flat in the middle.
//
// This file is the rules and nothing else: no screen, no touch. The screen is in
// TamaPoke.ino and asks this for every number it draws, so the two cannot
// disagree, and a host test can drive the whole game without a panel.
//
// It is NOT part of the creature's save. A card game on the table is not a
// player's progress, so it lives in its own NVS namespace (like the display flip)
// and a RESET GAME or a backup restore neither wipes it nor carries it.

#define CMDR_MIN_PLAYERS 2
#define CMDR_MAX_PLAYERS 6
#define CMDR_LETHAL_DAMAGE 21   // from ONE commander
#define CMDR_LETHAL_POISON 10
#define CMDR_LIFE_MIN (-99)
#define CMDR_LIFE_MAX 999
#define CMDR_UNDO_DEPTH 20

// Two small layout types the sketch's tracker screen passes around. They live HERE
// because the Arduino build generates its function prototypes above the sketch's
// first line, so a type in a signature has to come from a header.
struct CmR { int16_t x, y, w, h; };                      // a rectangle on the upright card
struct CmText { int w, h, ix0, iy0, ix1, iy1; };         // a rendered line of text: its mask size and ink box

struct CmdrGame {
  bool active = false;          // a game exists (SETUP offers RESUME)
  bool inTracker = false;       // the tracker screen was open: care is on hold, and a reboot reopens it
  uint8_t n = 4;                // players
  int16_t startLife = 40;
  int16_t life[CMDR_MAX_PLAYERS] = {};
  uint8_t poison[CMDR_MAX_PLAYERS] = {};
  uint8_t dmg[CMDR_MAX_PLAYERS][CMDR_MAX_PLAYERS] = {};   // dmg[victim][attacker]
  int16_t dex[CMDR_MAX_PLAYERS] = {};                      // each player's creature
};

// A new game with these players. dex[] must hold n species (1..).
void cmdrNew(CmdrGame &g, uint8_t n, int16_t startLife, const int16_t *dex);

// Out: no life left, 10 poison, or 21 from one commander. It is a state, not an
// event -- fix a miscount and the player is back in.
bool cmdrOut(const CmdrGame &g, uint8_t i);
uint8_t cmdrAlive(const CmdrGame &g);

// What a player's creature shows. Derived from the numbers, never stored.
enum CmdrMood : uint8_t { CM_FINE = 0, CM_WORRIED, CM_FAINTED };
CmdrMood cmdrMood(const CmdrGame &g, uint8_t i);

// Every change below is ONE undo step. They return what was really applied
// (a clamp may swallow part of it), 0 when nothing changed -- and in that case
// nothing is pushed on the undo stack, so UNDO never "does" a no-op.
int cmdrLife(CmdrGame &g, uint8_t i, int delta);
int cmdrPoison(CmdrGame &g, uint8_t i, int delta);
// Commander damage also moves life by the same amount the other way: 21 damage
// is 21 life lost, and taking one back gives it back. i is the victim.
int cmdrDamage(CmdrGame &g, uint8_t victim, uint8_t attacker, int delta);

bool cmdrCanUndo();
bool cmdrUndo(CmdrGame &g);          // false when there is nothing to undo
void cmdrUndoClear();

// The i-th opponent of player p, in seat order after p (the card lists them so).
uint8_t cmdrOpponent(const CmdrGame &g, uint8_t p, uint8_t k);

// Deal n distinct creatures: from `pool` first (the party), then `filler` (what the
// player has caught), then plain dex numbers, so a short party still fills the
// table. rnd() is a 32-bit random source (a seed in tests, esp_random() on the
// board). Returns how many came from the pool.
uint8_t cmdrDeal(int16_t *out, uint8_t n, const int16_t *pool, uint8_t poolN,
                 const int16_t *filler, uint8_t fillerN, uint32_t (*rnd)());

// ---- the seats ---------------------------------------------------------
// Seat 0 is at the BOTTOM of the glass, the rest follow clockwise (bottom, left,
// top, right...). Angles are degrees, 0 = bottom, increasing clockwise.
float cmdrSeatDeg(uint8_t n, uint8_t k);
// Which wedge a point belongs to, from its offset to the centre of the glass.
// edgeDeg, when given, gets the angular distance to the nearest wedge boundary.
uint8_t cmdrWedgeAt(uint8_t n, int dx, int dy, float *edgeDeg = nullptr);
// A drag's distance along the seat's own axis (positive = away from the player,
// toward the centre) -> life points. Dead zone first, then steps that grow.
int cmdrDragPoints(int px);

// ---- storage -------------------------------------------------------------
size_t cmdrPack(const CmdrGame &g, uint8_t *out, size_t cap);
bool cmdrUnpack(CmdrGame &g, const uint8_t *in, size_t n);
#define CMDR_PACK_MAX 96

void cmdrLoad(CmdrGame &g);          // from NVS; a missing or damaged record is "no game"
void cmdrSave(const CmdrGame &g);    // to NVS (debounce it: this writes flash)
