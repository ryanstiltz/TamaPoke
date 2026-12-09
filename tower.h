#pragma once
#include <Arduino.h>
#include "trainers.h"
#include "items.h"

// The Battle Tower, its streak stones, gym rematches, and the one-item rule for
// foe teams (fork).
//
// Ported from vunguyen2712's TamaPoke (MIT; tower.h / tower.cpp of "Battle
// Tower and gym rematches; the battle owns its foe team"), adapted to this
// fork's items and badges. The stones and the foe held items are this fork's.
//
// GAME LOGIC ONLY: no gfx, no SD, no touch -- this file links into the headless
// test binaries next to pet.cpp. The screens and the fight are in the sketch:
// every one of these hands the ordinary trainer battle a TrainerMon team.

class Pet;

// ---- the tower
#define TOWER_LEVEL 50          // both sides, for the fight only (copies)
#define TOWER_TEAM 3            // 3 vs 3
#define TOWER_REWARD_EVERY 7    // items into the bag at every 7th straight win
#define TOWER_SMART_FLOOR 7     // the AI reads the type chart from this floor on
#define TOWER_IV_FLOORS 14      // EASY_IV on floor 1, rising to HARD_IV on floor 15
#define TOWER_LEGEND_FLOOR 22   // no legendary before the third reward
// Opponents are drawn from a base-stat-total band that climbs with the floor:
// centre = START + STEP * (floor - 1), capped at TOP, +-HALF either side.
#define TOWER_BST_START 380
#define TOWER_BST_STEP 10
#define TOWER_BST_TOP 600
#define TOWER_BST_HALF 50
#define TOWER_STREAK_MAX 30000
// Fork: a foe team may carry one held item from this floor on; the chance
// climbs TOWER_HELD_STEP a floor from TOWER_HELD_BASE, up to TOWER_HELD_MAX.
#define TOWER_HELD_FLOOR 5
#define TOWER_HELD_BASE 30
#define TOWER_HELD_STEP 3
#define TOWER_HELD_MAX 90

// ---- the streak stones (fork): one for each of these best streaks, kept for
// good. They are read off the best streak, so they need no save of their own
// and can never disagree with it.
#define TOWER_STONE_COUNT 9
static const uint16_t TOWER_STONES[TOWER_STONE_COUNT] = { 5, 10, 20, 35, 50, 75, 100, 150, 200 };
// Their names: proper nouns, English in every language like the items. Each is
// a cut gem in a metal setting, this fork's own art (drawStone in the sketch).
static const char *const TOWER_STONE_NAME[TOWER_STONE_COUNT] = {
  "AMBER STONE", "JADE STONE", "AZURE STONE", "ROSE STONE", "TOPAZ STONE",
  "ONYX STONE", "OPAL STONE", "AURORA STONE", "PRISM STONE",
};
inline const char *stoneName(uint8_t i) { return i < TOWER_STONE_COUNT ? TOWER_STONE_NAME[i] : ""; }
uint8_t towerStonesFor(uint16_t best);   // how many of them `best` has earned
uint8_t towerStones();                   // ... for the player's best

// ---- gym rematches
#define REMATCH_IV 24           // between EASY_IV and HARD_IV
// level' = level * 5/4 + 10, capped at MAX_TRAINER_LEVEL
uint8_t rematchLevel(uint8_t lvl);

// ---- one held item a foe team (fork)
// A trainer's team carries at most one held item, on one member. The chance
// grows with the team's best level, and more on HARD: nothing below
// FOE_HELD_LEVEL, then FOE_HELD_PER_LV % a level above it (+FOE_HELD_HARD on
// HARD), up to FOE_HELD_MAX.
#define FOE_HELD_LEVEL 30
#define FOE_HELD_PER_LV 2
#define FOE_HELD_HARD 20
#define FOE_HELD_MAX 85
uint8_t foeHeldChance(uint8_t topLevel, bool hard);
// Which item, for a 16-bit roll: weighted toward the berries.
ItemKey foeHeldPick(uint16_t roll);

// Which creature towerUnlocked()/rematchUnlocked() ask about. The sketch binds
// its live pet once; tests bind their own. Unbound = locked.
bool towerBindPet(const Pet *p);

// Called once from setup(), after pet/party/bag have loaded. Also re-reads
// NVS, which is how the tests prove the run is on flash and not just in RAM.
void towerBegin();
void towerClearAll();           // tests, and the game reset: forget it all

// Open once ANY region's champion (index TRAINER_COUNT-1) has been beaten, on
// either difficulty.
bool towerUnlockedFor(const Pet &p);
bool towerUnlocked();

uint16_t towerStreak();         // wins in a row in the current run
uint16_t towerBest();           // best streak ever
inline uint16_t towerFloor() { return towerStreak() + 1; }   // the next fight
bool towerRunActive();          // a run with at least one win: CONTINUE
uint32_t towerSeed();
void towerStartRun(uint32_t seed);   // START: streak 0, a fresh set of floors

struct TowerTeam {
  TrainerMon mon[TOWER_TEAM];
  uint8_t count;
  uint8_t iv;
  bool smart;                   // hard-mode AI
  uint8_t heldSlot;             // fork: which member holds heldItem
  ItemKey heldItem;             // fork: ITEM_NONE = none on this floor
};

// The species pool: drawable (art + its region's pack), and optionally no
// legendaries. A legendary is judged by the ROOT of its line, so Cosmoem
// counts even though only Cosmog carries the rarity.
bool towerDrawable(int16_t dex);
bool speciesLegendary(int16_t dex);
uint16_t speciesBst(int16_t dex);
// Follows the line while the level allows and the next stage is drawable.
int16_t evolveForLevel(int16_t dex, uint8_t lvl);

void towerBand(uint16_t floor, uint16_t &lo, uint16_t &hi);
uint8_t towerIvFor(uint16_t floor);
bool towerSmartFor(uint16_t floor);
uint8_t towerHeldChance(uint16_t floor);
const char *towerFoeName(uint16_t floor);
// The team on `floor` of the run seeded `seed`. Deterministic, so the screen can
// show who is next and the fight is exactly that team (held item included).
// False if the pool is too small to field anyone (no pack at all).
bool towerTeamFor(uint16_t floor, uint32_t seed, TowerTeam &out);

struct TowerReward {
  ItemKey item[3];
  uint8_t qty[3];
  uint8_t n;
};
// What reaching `streak` is worth. True only at a multiple of TOWER_REWARD_EVERY.
bool towerRewardFor(uint16_t streak, TowerReward &r);
// A floor cleared: streak +1, best kept, saved, the reward (if any) bagged
// once. Returns the new streak; `newStone` (if given) is the stone this win
// earned, 1-based, or 0.
uint16_t towerWin(TowerReward *got, uint8_t *newStone = nullptr);
// A loss, or RUN: the run is over, and the next one climbs a different tower.
void towerLoss();

// ---- rematches: open per region once its champion fell on EASY
bool rematchUnlockedFor(const Pet &p, uint8_t region);
bool rematchUnlocked(uint8_t region);
uint16_t rematchMask(uint8_t region);
bool rematchWon(uint8_t region, uint8_t idx);
// Sequential like the ladder: the first is open, each next once the previous fell.
bool rematchOpenFor(const Pet &p, uint8_t region, uint8_t idx);
// The stronger team: levels raised, members evolved where the level allows, and
// filled to six with drawable creatures of the leader's type. Returns the count.
uint8_t rematchTeam(uint8_t region, uint8_t idx, TrainerMon *out);
uint8_t rematchTop(uint8_t region, uint8_t idx, uint8_t *count = nullptr);
bool rematchRewardFor(uint8_t idx, bool first, TowerReward &r);
// Records the win in the rematch mask (never a badge) and bags the reward.
// Returns true if it was the first rematch win there.
bool rematchWin(uint8_t region, uint8_t idx, TowerReward *got);
