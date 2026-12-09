#pragma once
#include <stdint.h>

// The bag's item catalogue.
//
// APPEND-ONLY BELOW THE MARKER. An ItemKey is stored RAW in NVS by every
// inventory stack, exactly like a move index in Pet::moves[] -- inserting a key
// in the middle silently rewrites what every player is carrying. Same family of
// trap as § "uint8_t with a dex of 386" in CLAUDE.md: never reinterpret bytes
// that already exist.
//
// 0 is reserved so an empty stack and "POKE BALL" cannot be confused.
using ItemKey = uint8_t;
constexpr ItemKey ITEM_NONE = 0;

enum : uint8_t {
  IT_POKEBALL = 1,
  IT_GREATBALL,
  IT_ULTRABALL,
  IT_MASTERBALL,
  IT_POTION,
  IT_SUPERPOTION,
  IT_HYPERPOTION,
  IT_FULLHEAL,
  IT_PROTEIN,
  IT_IRON,
  IT_CARBOS,
  // APPEND-ONLY BELOW HERE
  // Fork (ryanstiltz): care items. Each does one of the care actions, better
  // than the free button does it (see Pet::useCareItem).
  IT_SWEETAPPLE,
  IT_ORANBERRY,
  IT_LUMBERRY,
  IT_SWEETHEART,
  IT_SOAP,
  IT_SPONGE,
  // Fork: used on a creature, it adds the judge's read of its IVs to that
  // creature's Battle page for good (a flag on the individual, PM_JUDGED). An
  // ordinary drop, one step down from the Master Ball: weight 4 in the shared
  // table (wild and gym wins, step goals), as rare as a Hyper Potion; and on an
  // Adventure trip of 30 minutes or more to any site.
  IT_JUDGELENS,
  ITEM_COUNT,
};

enum ItemCategory : uint8_t {
  IC_BALL = 0,   // only usable on a WILD foe
  IC_HEAL,       // restores HP, in battle or out
  IC_CURE,       // clears an ailment
  IC_TRAIN,      // permanently raises one training stat, out of battle
  IC_CARE,       // fork: feeds, treats or cleans the pet, out of battle
  IC_JUDGE,      // fork: unlocks the JUDGE page for one creature, out of battle
};

// What an IC_CARE item does; its param. Pet::useCareItem() applies them.
enum : uint8_t { CARE_APPLE = 0, CARE_ORAN, CARE_LUM, CARE_SWEET, CARE_SOAP, CARE_SPONGE, CARE_COUNT };

// A care item's effect, as numbers, so the bag's info card shows exactly what
// Pet::useCareItem() does. The free buttons for comparison: food +25 fullness,
// a berry +25 (+35 and +10 joy if it is the favourite), candy +10 fullness +12
// joy +12 weight, cleaning +50 hygiene (CLEAN_HYG) and +1 bond.
//
// Fork: each item also has something the free buttons do not (Pet::useCareItem):
// a lasting effect (Oran: joy drains at half speed for two hours, Lum: hunger,
// Soap: stays fresh, no grime and no mess; Sweet Heart: the next training
// session +25%; Sponge: the next Adventure's walk goal a quarter shorter; Sweet
// Apple: energy too), any food eaten in the half hour before an Adventure is a
// packed lunch (more extra finds), every item guards the care streak for one
// missed day, and each creature has a favourite among them (Pet::favCare).
struct CareFx {
  int8_t food, joy, hyg, weight, bond;   // hyg: hygiene gained (100 = spotless)
  uint8_t berry;                          // 1 blue / 2 green: favourite bonus applies; 0 none
  bool clean;                             // also clears the mess
  int8_t energy;                          // fork: energy gained
};
#define CARE_FAV_FOOD 10   // a berry that is the favourite: this much more food,
#define CARE_FAV_JOY 12    // this much more joy, and a heart
static const CareFx CARE_FX[CARE_COUNT] = {
  { 45,  5,   0, 0, 0, 0, false, 15 },   // SWEET APPLE: a proper meal, and energy
  { 30,  8,   0, 0, 1, 1, false },   // ORAN BERRY (blue)
  { 30,  8,   0, 0, 1, 2, false },   // LUM BERRY (green)
  {  5, 25,   0, 6, 1, 0, false },   // SWEET HEART: joy, at half the candy's weight
  {  0, 10, 100, 0, 1, 0, true  },   // SOAP: a full bath
  {  0,  0,  60, 0, 3, 0, true  },   // SPONGE: a gentle wash, for the bond
};

// A ball whose param is this catches without rolling. It is a sentinel rather
// than a huge percentage so wildCaptureChance() cannot round it back below 100.
constexpr int16_t ITEM_CATCH_GUARANTEED = -1;

// Which training stat an IC_TRAIN item feeds. Matches Pet::rewardTraining()'s
// `which` so the two never disagree about what 0/1/2 mean.
enum : uint8_t { TRAIN_ATK = 0, TRAIN_DEF, TRAIN_SPE };

struct ItemEntry {
  const char *name;
  uint8_t category;
  int16_t param;       // IC_BALL: catch multiplier % · IC_HEAL: HP · IC_TRAIN: stat id
  uint8_t amount;      // IC_TRAIN: how many points
  uint8_t dropWeight;  // 0 = never drops from a wild win
};

// Indexed by ItemKey, so slot 0 is the empty filler and itemEntry() can return a
// reference for any key without a bounds decision at every call site.
static const ItemEntry ITEM_TBL[ITEM_COUNT] = {
  { "-",            IC_BALL,  0,                      0, 0 },
  { "POKE BALL",    IC_BALL,  100,                    0, 30 },
  { "GREAT BALL",   IC_BALL,  150,                    0, 15 },
  { "ULTRA BALL",   IC_BALL,  200,                    0, 6 },
  { "MASTER BALL",  IC_BALL,  ITEM_CATCH_GUARANTEED,  0, 1 },
  { "POTION",       IC_HEAL,  20,                     0, 20 },
  { "SUPER POTION", IC_HEAL,  50,                     0, 10 },
  { "HYPER POTION", IC_HEAL,  120,                    0, 4 },
  { "FULL HEAL",    IC_CURE,  0,                      0, 10 },
  { "PROTEIN",      IC_TRAIN, TRAIN_ATK,              5, 8 },
  { "IRON",         IC_TRAIN, TRAIN_DEF,              5, 8 },
  { "CARBOS",       IC_TRAIN, TRAIN_SPE,              5, 8 },
  { "SWEET APPLE",  IC_CARE,  CARE_APPLE,             0, 10 },
  { "ORAN BERRY",   IC_CARE,  CARE_ORAN,              0, 9 },
  { "LUM BERRY",    IC_CARE,  CARE_LUM,               0, 9 },
  { "SWEET HEART",  IC_CARE,  CARE_SWEET,             0, 6 },
  { "SOAP",         IC_CARE,  CARE_SOAP,              0, 8 },
  { "SPONGE",       IC_CARE,  CARE_SPONGE,            0, 5 },
  { "JUDGE LENS",   IC_JUDGE, 0,                      0, 4 },
};

// What each item is, for the bag's info card. English, like the names. The
// numbers (catch rate, HP, how much a care item gives) are added by the card
// from the tables themselves, so they cannot drift from what the item does.
static const char *const ITEM_DESC[ITEM_COUNT] = {
  "",
  "A basic ball for catching wild Pokemon.",
  "A better ball: catches more often than a Poke Ball.",
  "A high-grade ball: twice the Poke Ball's catch rate.",
  "The best ball there is. It never fails.",
  "Spray medicine. Restores HP in a battle.",
  "Stronger medicine. Restores more HP in a battle.",
  "Very strong medicine. Restores a lot of HP in a battle.",
  "Cures poison, burns, sleep, paralysis and freezing in a battle.",
  "A vitamin that builds Attack training.",
  "A vitamin that builds Defence training.",
  "A vitamin that builds Speed training.",
  "A big, sweet apple. A filling meal.",
  "A blue berry. A light snack; a treat if it is the favourite.",
  "A green berry. A light snack; a treat if it is the favourite.",
  "A heart-shaped chocolate. It loves these, but they add weight.",
  "A squirt bottle of soap. A full bath that it enjoys.",
  "A soft sponge. A gentle wash that builds your bond.",
  "A judge's lens. Reads one Pokemon's hidden potential.",
};

inline bool itemValid(ItemKey k) { return k > ITEM_NONE && k < ITEM_COUNT; }
inline const ItemEntry &itemEntry(ItemKey k) {
  return ITEM_TBL[itemValid(k) ? k : ITEM_NONE];
}
inline bool itemIsBall(ItemKey k) {
  return itemValid(k) && itemEntry(k).category == IC_BALL;
}
// Usable from the bag on the main screen. Only training items: the pet has no
// persistent HP or ailment outside a fight -- those live on the Combatant and
// are discarded when it ends -- so a potion in the field would have nothing to
// act on and would silently vanish.
inline bool itemUsableInField(ItemKey k) {
  return itemValid(k) && (itemEntry(k).category == IC_TRAIN || itemEntry(k).category == IC_CARE ||
                         itemEntry(k).category == IC_JUDGE);
}
// Usable from inside a fight. Training is permanent and belongs to the care
// sim, so it stays out of the battle bag, and so does care.
inline bool itemUsableInBattle(ItemKey k) {
  return itemValid(k) && itemEntry(k).category != IC_TRAIN && itemEntry(k).category != IC_CARE &&
         itemEntry(k).category != IC_JUDGE;
}
