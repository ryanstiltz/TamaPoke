#pragma once
#include <stdint.h>
#include "items.h"

// Adventure: send the pet on a timed trip to one of the scenery biomes; it comes
// back with something from the bag's own item list, and an extra find if you
// walked enough steps while it was away. The idea and the 15 / 30 / 60 minute,
// 12 / 20 / 32 energy, 250 / 500 / 1,000 step numbers follow johanvanhelden's
// TamaPoke (MIT); the destinations and finds are this fork's own.
//
// Pure tables and rolls (no hardware), so tests can pin them. The trip state
// lives on Pet; drawing and touch are in the sketch.

enum : uint8_t {
  ADV_SITE_COAST = 0,
  ADV_SITE_FOREST,
  ADV_SITE_VOLCANO,
  ADV_SITE_MOUNTAIN,
  ADV_SITE_SNOW,
  ADV_SITE_COUNT,
  ADV_SITE_NONE = 0xFF,
};

#define ADV_DUR_COUNT 3
static const uint8_t ADV_MINUTES[ADV_DUR_COUNT] = { 15, 30, 60 };
static const uint8_t ADV_ENERGY[ADV_DUR_COUNT] = { 12, 20, 32 };
static const uint16_t ADV_STEP_GOAL[ADV_DUR_COUNT] = { 250, 500, 1000 };

inline int8_t advDurIndex(uint8_t minutes) {
  for (uint8_t i = 0; i < ADV_DUR_COUNT; i++)
    if (ADV_MINUTES[i] == minutes) return (int8_t)i;
  return -1;
}
inline uint8_t advEnergyCost(uint8_t minutes) {
  int8_t i = advDurIndex(minutes);
  return i < 0 ? 0xFF : ADV_ENERGY[i];
}
inline uint16_t advStepGoal(uint8_t minutes) {
  int8_t i = advDurIndex(minutes);
  return i < 0 ? 0 : ADV_STEP_GOAL[i];
}

// One possible find: the item, its weight, and the shortest trip it turns up on.
// Longer trips add the rarer rows, so they are worth more without a separate rule.
struct AdvFind { ItemKey item; uint8_t weight; uint8_t minMinutes; };
#define ADV_FINDS_MAX 12

// Scenery ids, the sketch's Biome enum values (static_assert'ed there).
enum : uint8_t { ADV_BIOME_BEACH = 1, ADV_BIOME_FOREST = 2, ADV_BIOME_VOLCANO = 3,
                 ADV_BIOME_MOUNTAIN = 4, ADV_BIOME_SNOW = 5 };

struct AdvSite {
  uint8_t biome;
  uint8_t findCount;
  AdvFind finds[ADV_FINDS_MAX];
  ItemKey icon[4];   // MAY FIND on the hub, one per kind of picture; ITEM_NONE ends it
};

// Coast heals and washes (soap, sea sponges, berries), the forest is for balls
// and berries, and the three training grounds each lean toward one vitamin,
// more so on longer trips, with care items besides. An hour's trip anywhere
// adds rarer rows (a Hyper Potion, an Ultra Ball). Fork: a trip of 30 minutes
// or more anywhere can turn up a JUDGE LENS (an hour's trip more often, so the
// longer trip is never the worse bet).
static const AdvSite ADV_SITES[ADV_SITE_COUNT] = {
  { ADV_BIOME_BEACH, 11, { { IT_POTION, 40, 15 }, { IT_SUPERPOTION, 30, 15 }, { IT_FULLHEAL, 20, 15 },
                           { IT_HYPERPOTION, 25, 30 }, { IT_GREATBALL, 10, 15 },
                           { IT_SOAP, 20, 15 }, { IT_SPONGE, 15, 15 }, { IT_ORANBERRY, 15, 15 },
                           { IT_ULTRABALL, 8, 60 }, { IT_JUDGELENS, 10, 30 }, { IT_JUDGELENS, 5, 60 } },
    { IT_POTION, IT_SPONGE, IT_GREATBALL, ITEM_NONE } },
  { ADV_BIOME_FOREST, 12, { { IT_POKEBALL, 40, 15 }, { IT_GREATBALL, 30, 15 }, { IT_POTION, 15, 15 },
                           { IT_ULTRABALL, 20, 30 }, { IT_ULTRABALL, 15, 60 }, { IT_MASTERBALL, 1, 60 },
                           { IT_ORANBERRY, 25, 15 }, { IT_LUMBERRY, 15, 15 }, { IT_SWEETAPPLE, 15, 15 },
                           { IT_SUPERPOTION, 10, 30 }, { IT_JUDGELENS, 10, 30 }, { IT_JUDGELENS, 5, 60 } },
    { IT_POKEBALL, IT_ORANBERRY, IT_LUMBERRY, ITEM_NONE } },
  { ADV_BIOME_VOLCANO, 11, { { IT_PROTEIN, 15, 15 }, { IT_POTION, 40, 15 }, { IT_FULLHEAL, 25, 15 },
                            { IT_PROTEIN, 35, 30 }, { IT_SUPERPOTION, 15, 30 }, { IT_PROTEIN, 60, 60 },
                            { IT_SOAP, 15, 15 }, { IT_HYPERPOTION, 10, 60 }, { IT_ULTRABALL, 8, 60 },
                            { IT_JUDGELENS, 10, 30 }, { IT_JUDGELENS, 6, 60 } },
    { IT_PROTEIN, IT_POTION, IT_SOAP, ITEM_NONE } },
  { ADV_BIOME_MOUNTAIN, 11, { { IT_IRON, 15, 15 }, { IT_POTION, 40, 15 }, { IT_FULLHEAL, 25, 15 },
                             { IT_IRON, 35, 30 }, { IT_SUPERPOTION, 15, 30 }, { IT_IRON, 60, 60 },
                             { IT_SWEETAPPLE, 15, 15 }, { IT_HYPERPOTION, 10, 60 }, { IT_ULTRABALL, 8, 60 },
                             { IT_JUDGELENS, 10, 30 }, { IT_JUDGELENS, 6, 60 } },
    { IT_IRON, IT_POTION, IT_SWEETAPPLE, ITEM_NONE } },
  { ADV_BIOME_SNOW, 11, { { IT_CARBOS, 15, 15 }, { IT_POTION, 40, 15 }, { IT_FULLHEAL, 25, 15 },
                         { IT_CARBOS, 35, 30 }, { IT_SUPERPOTION, 15, 30 }, { IT_CARBOS, 60, 60 },
                         { IT_SWEETHEART, 15, 15 }, { IT_HYPERPOTION, 10, 60 }, { IT_ULTRABALL, 8, 60 },
                         { IT_JUDGELENS, 10, 30 }, { IT_JUDGELENS, 6, 60 } },
    { IT_CARBOS, IT_POTION, IT_SWEETHEART, ITEM_NONE } },
};

// Fork: TODAY'S FIND. Every day each destination has one item from this pool
// that it turns up far more often than usual (an extra row in its table, from
// the shortest trip), and no two destinations share it that day -- so the Great
// Balls, the vitamins, an Ultra Ball or a JUDGE LENS move around, and a
// different place is the one to go to. It is worked out from the day, so it
// needs no save, and a trip keeps the day it set off on.
struct AdvSpecial { ItemKey item; uint8_t weight; };
static const AdvSpecial ADV_SPECIALS[] = {
  { IT_GREATBALL, 60 }, { IT_ULTRABALL, 30 }, { IT_PROTEIN, 50 }, { IT_IRON, 50 }, { IT_CARBOS, 50 },
  { IT_SUPERPOTION, 50 }, { IT_HYPERPOTION, 30 }, { IT_FULLHEAL, 50 }, { IT_SWEETAPPLE, 50 },
  { IT_ORANBERRY, 50 }, { IT_LUMBERRY, 50 }, { IT_SWEETHEART, 50 }, { IT_SITRUSBERRY, 30 },
  { IT_JUDGELENS, 20 },
};
#define ADV_SPECIAL_COUNT (sizeof(ADV_SPECIALS) / sizeof(ADV_SPECIALS[0]))
#define ADV_SPECIAL_NONE 0xFF
static_assert(ADV_SPECIAL_COUNT == 14, "advSpecialIdx's strides are coprime to 14");
// Which of ADV_SPECIALS a destination has on a day (days since 1970). A
// day-seeded start and a stride coprime to the pool's size: five different ones.
inline uint8_t advSpecialIdx(uint32_t day, uint8_t site) {
  static const uint8_t STRIDE[6] = { 1, 3, 5, 9, 11, 13 };
  if (site >= ADV_SITE_COUNT) return ADV_SPECIAL_NONE;
  uint32_t h = (day + 1) * 2654435761u;
  h ^= h >> 15;
  h *= 2246822519u;
  h ^= h >> 13;
  const uint32_t start = h % ADV_SPECIAL_COUNT, stride = STRIDE[(h >> 8) % 6];
  return (uint8_t)((start + site * stride) % ADV_SPECIAL_COUNT);
}
inline ItemKey advSpecialItem(uint32_t day, uint8_t site) {
  const uint8_t i = advSpecialIdx(day, site);
  return i < ADV_SPECIAL_COUNT ? ADV_SPECIALS[i].item : ITEM_NONE;
}

// The find for a roll (any 16-bit random number) on a trip of these minutes,
// with today's find (an ADV_SPECIALS index; ADV_SPECIAL_NONE: none) added.
inline ItemKey advRollFind(uint8_t site, uint8_t minutes, uint16_t roll, uint8_t special = ADV_SPECIAL_NONE) {
  if (site >= ADV_SITE_COUNT || advDurIndex(minutes) < 0) return ITEM_NONE;
  const AdvSite &s = ADV_SITES[site];
  const uint8_t sw = special < ADV_SPECIAL_COUNT ? ADV_SPECIALS[special].weight : 0;
  uint16_t total = sw;
  for (uint8_t i = 0; i < s.findCount; i++)
    if (s.finds[i].minMinutes <= minutes) total += s.finds[i].weight;
  if (!total) return ITEM_NONE;
  uint16_t r = roll % total;
  if (r < sw) return ADV_SPECIALS[special].item;
  r -= sw;
  for (uint8_t i = 0; i < s.findCount; i++) {
    if (s.finds[i].minMinutes > minutes) continue;
    if (r < s.finds[i].weight) return s.finds[i].item;
    r -= s.finds[i].weight;
  }
  return ITEM_NONE;
}

// Fork: extra finds. Besides its one find (and the walk bonus), a trip can
// bring back up to ADV_EXTRA_MAX more from the same table: the first extra at
// the first chance, the second only if the first came, at the second chance.
// 15 min: 35% / -, 30 min: 60% / 20%, an hour: always / 40%. So a trip brings
// 1-2, 1-3 or 2-3 finds before the walk bonus (on average 1.35, 1.7, 2.4).
#define ADV_EXTRA_MAX 2
#define ADV_GOT_MAX (2 + ADV_EXTRA_MAX)
static const uint8_t ADV_EXTRA_PCT[ADV_DUR_COUNT][ADV_EXTRA_MAX] = { { 35, 0 }, { 60, 20 }, { 100, 40 } };
// Fork: a packed lunch (a food care item eaten in the half hour before setting
// off) adds this to each chance.
static const uint8_t ADV_LUNCH_PCT[ADV_EXTRA_MAX] = { 25, 15 };
inline uint8_t advExtraMin(uint8_t d) { return ADV_EXTRA_PCT[d][0] >= 100 ? 1 : 0; }
inline uint8_t advExtraMax(uint8_t d) { return ADV_EXTRA_PCT[d][1] ? 2 : ADV_EXTRA_PCT[d][0] ? 1 : 0; }

// The extra finds for a roll (any 32-bit random number); returns how many.
inline uint8_t advRollExtras(uint8_t site, uint8_t minutes, uint32_t roll, ItemKey out[ADV_EXTRA_MAX], bool lunch = false,
                             uint8_t special = ADV_SPECIAL_NONE) {
  const int8_t d = advDurIndex(minutes);
  uint8_t n = 0;
  if (d < 0 || site >= ADV_SITE_COUNT) return 0;
  uint32_t x = roll;
  for (uint8_t i = 0; i < ADV_EXTRA_MAX; i++) {
    x = x * 1103515245u + 12345u;
    const uint16_t pct = (uint16_t)ADV_EXTRA_PCT[d][i] + (lunch ? ADV_LUNCH_PCT[i] : 0);
    if ((x >> 16) % 100 >= pct) break;
    x = x * 1103515245u + 12345u;
    const ItemKey k = advRollFind(site, minutes, (uint16_t)(x >> 16), special);
    if (k == ITEM_NONE) break;
    out[n++] = k;
  }
  return n;
}

// Fork: a piece of furniture for the room: the chance in percent. Earning the
// walk bonus (you went out and walked with it) makes it a coin toss, on a trip
// of any length; otherwise only a long trip brings one, now and then. What
// piece is the room's (roomTripPiece).
static const uint8_t ADV_FURN_PCT[ADV_DUR_COUNT] = { 0, 4, 10 };
#define ADV_FURN_WALKED_PCT 50
inline uint8_t advFurnPct(uint8_t minutes, bool walked) {
  const int8_t d = advDurIndex(minutes);
  if (d < 0) return 0;
  return walked ? ADV_FURN_WALKED_PCT : ADV_FURN_PCT[d];
}

// Why a trip cannot start (ADV_OK when it can).
enum : uint8_t { ADV_OK = 0, ADV_NO_CLOCK, ADV_BUSY, ADV_TIRED, ADV_AWAY };
