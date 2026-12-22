#pragma once
// Fork (ryanstiltz): the POKE MART. The clerk trades what piles up in the bag
// (potions, balls, berries) for rarer items and furniture. Four offers a day,
// the same on every board (the day picks them); each can be bought once.
//
// A price is "any N items, plus one named key item" or, without the key,
// "any 2N". The key is what makes a deal interesting; it never locks anyone
// out. N comes from how rare the reward is (its drop weight, items.h):
//
//   uncommon  (drop weight  8-14)  10      rare     (5-7)  15
//   very rare (2-4)                25      top      (1)    40
//   furniture: a small thing 10, a piece 15, a big piece, a wall, floor or
//   trim, or a themed set's piece 25
//
// Never sold: a trophy (a champion's or a rematch's reward, a trophy, statue,
// throne, pennant or metal poster), a doll, a hidden or a pack piece.
//
// What can be spent as "any": the commoner things only (drop weight 8 and up),
// never a held item or the Judge Lens, never the reward itself, and never the
// last MART_BALL_KEEP Poke Balls, so there is always something to throw.
//
// Pure logic over the bag (inventory.h) and the room's counts (room.h): the
// screen is in TamaPoke.ino.
#include <Arduino.h>
#include "items.h"

#define MART_OFFERS 4
#define MART_BALL_SLOT 3   // the ball counter: a Great Ball most days, an Ultra Ball some
#define MART_BALL_KEEP 5
#define MART_SPEND_MIN_WEIGHT 8   // drop weight: what can be spent as "any"

enum MartTier : uint8_t { MT_COMMON, MT_UNCOMMON, MT_RARE, MT_VERY, MT_TOP, MT_NONE = 0xFF };
enum MartKind : uint8_t { MO_NONE, MO_ITEM, MO_FURN };

struct MartOffer {
  uint8_t kind;    // MartKind
  uint16_t what;   // an ItemKey, or a furniture catalogue entry
  ItemKey key;     // the named item; ITEM_NONE: none (the price is then always 2N)
  uint8_t base;    // N: with the key; without it, twice that
};

// What the player puts on the counter: how many of each item as "any", and
// whether the key item goes too.
struct MartPay {
  uint8_t n[ITEM_COUNT];
  bool useKey;
};

uint8_t martTierOfItem(ItemKey k);             // MT_NONE: never sold
uint8_t martFurnPrice(uint16_t entry);         // N for a furniture piece; 0: never sold
bool martFurnSold(uint16_t entry);             // in the shop's furniture pool

// The day's four offers (day = days since 1970). Slot 0 is furniture, slot 1
// a rare item, slot 2 either, slot 3 (MART_BALL_SLOT) a ball: a Great Ball
// (5 "any" + a key, or 10) three days in four, otherwise an Ultra Ball (as any
// rare item), and never one of slot 1's or 2's.
void martOffers(uint32_t day, MartOffer out[MART_OFFERS]);

uint8_t martPrice(const MartOffer &o, bool useKey);     // how many "any" items
bool martSpendable(ItemKey k, const MartOffer &o);      // may go as "any" for this offer
// How many of k may go as "any" now: what you have, less the Poke Balls kept
// back, less the key item if it goes as the key.
uint8_t martSpendCap(ItemKey k, const MartOffer &o, bool useKey);
uint16_t martPaid(const MartPay &p);
void martPayClear(MartPay &p, bool useKey);
// Fills the "any" part from the biggest stacks first (the commoner of two
// equal stacks first), up to the price. useKey is kept as set.
void martAutoFill(const MartOffer &o, MartPay &p);

enum MartResult : uint8_t { MR_OK, MR_SOLD, MR_SHORT, MR_NO_KEY, MR_FULL, MR_NONE };
// Whether p buys offer o now (MR_OK), and why not.
uint8_t martCheck(uint32_t day, uint8_t slot, const MartOffer &o, const MartPay &p);
// Buys it: takes what p puts on the counter, gives the reward, marks it sold
// today. Saved. Anything but MR_OK changes nothing.
uint8_t martTrade(uint32_t day, uint8_t slot, const MartPay &p);
bool martSold(uint32_t day, uint8_t slot);

void martBegin();      // reads the "mart" key
void martClearAll();   // for the tests and a full reset
