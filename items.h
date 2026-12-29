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
  // Fork: held items (see HELD_* below). A creature holds one and it works by
  // itself in a battle. ORAN and LUM BERRY above can be held too.
  IT_SITRUSBERRY,
  IT_LEFTOVERS,
  IT_FOCUSSASH,
  IT_QUICKCLAW,
  // Fork (2026-12-28): held by the creature you raise, it is spent the moment total neglect
  // would let it run away, and keeps it (Pet::tick). Earned, never dropped: a 60-day care streak.
  IT_COMFORTBELL,
  ITEM_COUNT,
};

enum ItemCategory : uint8_t {
  IC_BALL = 0,   // only usable on a WILD foe
  IC_HEAL,       // restores HP, in battle or out
  IC_CURE,       // clears an ailment
  IC_TRAIN,      // permanently raises one training stat, out of battle
  IC_CARE,       // fork: feeds, treats or cleans the pet, out of battle
  IC_JUDGE,      // fork: unlocks the JUDGE page for one creature, out of battle
  IC_HOLD,       // fork: only ever held (HELD_*): it does nothing from the bag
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
  { "JUDGE LENS",   IC_JUDGE, 0,                      0, 10 },
  { "SITRUS BERRY", IC_HOLD,  0,                      0, 5 },
  { "LEFTOVERS",    IC_HOLD,  0,                      0, 1 },
  { "FOCUS SASH",   IC_HOLD,  0,                      0, 2 },
  { "QUICK CLAW",   IC_HOLD,  0,                      0, 2 },
  { "COMFORT BELL", IC_HOLD,  0,                      0, 0 },   // never dropped, never sold: a 60-day care streak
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
  "A tangy berry. Held, it restores HP when its holder is hurt.",
  "Leftover food. Held, it restores a little HP every turn. It can break.",
  "A sturdy sash. Held, it survives a knockout from full HP.",
  "A light claw. Held, it sometimes lets its holder move first. It can break.",
  "Held by the one you raise. If it is left with nothing, it rings once and it stays.",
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
         itemEntry(k).category != IC_JUDGE && itemEntry(k).category != IC_HOLD;
}

// ---------- held items (fork) ----------
// The design and the numbers follow vunguyen2712's TamaPoke (MIT): one item a
// creature, working by itself in a fight. A berry or the sash is used up when
// it fires (gone from the stored creature too); LEFTOVERS and the QUICK CLAW are
// never spent. A held ORAN or LUM BERRY only ever does its battle part: the care
// effects (Pet::useCareItem) come from using one from the bag.
//
// A creature stores WHICH of these it holds as a 3-bit index (party.h,
// PM_HELD_*), so this table is APPEND-ONLY too, and at most 7 long.
static const ItemKey HELD_ITEMS[] = { ITEM_NONE, IT_ORANBERRY, IT_SITRUSBERRY, IT_LUMBERRY,
                                      IT_LEFTOVERS, IT_FOCUSSASH, IT_QUICKCLAW, IT_COMFORTBELL };
#define HELD_KINDS (sizeof(HELD_ITEMS) / sizeof(HELD_ITEMS[0]))
static_assert(HELD_KINDS <= 8, "a held item is stored in 3 bits");
#define HELD_ORAN_HP 20        // a held ORAN BERRY heals this much, once, at half HP or below
#define HELD_SITRUS_PCT 25     // a SITRUS BERRY a quarter of the holder's HP
#define HELD_LEFTOVERS_DIV 16  // LEFTOVERS 1/16 of it a turn
#define HELD_CLAW_PCT 20       // the QUICK CLAW's chance to go first
// fork: the two that are never spent by firing can wear out instead: each time one actually does
// something in a fight (a LEFTOVERS heal, a QUICK CLAW that jumped the order) it may break, and is
// gone from the creature for good. That is what makes a spare worth finding.
#define HELD_LEFTOVERS_BREAK_PCT 4
#define HELD_CLAW_BREAK_PCT 12
inline bool heldCanBreak(ItemKey k) { return k == IT_LEFTOVERS || k == IT_QUICKCLAW; }

inline uint8_t heldIndexOf(ItemKey k) {
  for (uint8_t i = 1; i < HELD_KINDS; i++)
    if (HELD_ITEMS[i] == k) return i;
  return 0;
}
inline ItemKey heldItemAt(uint8_t i) { return i < HELD_KINDS ? HELD_ITEMS[i] : ITEM_NONE; }
inline bool itemHoldable(ItemKey k) { return k != ITEM_NONE && heldIndexOf(k) != 0; }
// Spent when it fires: the berries and the sash.
inline bool heldConsumable(ItemKey k) {
  return k == IT_ORANBERRY || k == IT_SITRUSBERRY || k == IT_LUMBERRY || k == IT_FOCUSSASH;
}
