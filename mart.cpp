#include "mart.h"
#include <Preferences.h>
#include <string.h>
#include "inventory.h"
#include "room.h"
#include "room_art.h"

// "mart": the day the sold marks are for, and a bit an offer.
static Preferences s_prefs;
static bool s_opened = false;
static uint32_t s_day = 0;
static uint8_t s_mask = 0;

static void martSave() {
  if (!s_opened) return;
  uint8_t b[5];
  memcpy(b, &s_day, 4);
  b[4] = s_mask;
  s_prefs.putBytes("mart", b, sizeof(b));
}
void martBegin() {
  if (!s_opened) { s_prefs.begin("tamapoke", false); s_opened = true; }
  s_day = 0; s_mask = 0;
  uint8_t b[5];
  if (s_prefs.getBytesLength("mart") != sizeof(b)) return;
  s_prefs.getBytes("mart", b, sizeof(b));
  memcpy(&s_day, b, 4);
  s_mask = b[4];
}
void martClearAll() {
  s_day = 0; s_mask = 0;
  if (s_opened) s_prefs.remove("mart");
}

// ---- prices
uint8_t martTierOfItem(ItemKey k) {
  if (!k || k >= ITEM_COUNT) return MT_NONE;
  const uint8_t w = ITEM_TBL[k].dropWeight;
  if (!w) return MT_NONE;
  if (w >= 15) return MT_COMMON;
  if (w >= 8) return MT_UNCOMMON;
  if (w >= 5) return MT_RARE;
  if (w >= 2) return MT_VERY;
  return MT_TOP;
}
static const uint8_t TIER_PRICE[] = { 0, 10, 15, 25, 40 };

static bool themePiece(uint16_t entry) {
  for (uint8_t t = 0; t < roomThemeCount(); t++) {
    const uint16_t *p;
    const uint8_t n = roomThemePieces(t, &p);
    for (uint8_t i = 0; i < n; i++) if (p[i] == entry) return true;
  }
  return false;
}
bool martFurnSold(uint16_t entry) {
  if (entry >= FURN_COUNT || furnHidden(entry) || !furnDecorOn(entry)) return false;   // fork: nor a theme's whose pack is off the card
  const FurnShape &sh = FURN_SHAPE[FURN_ENTRY[entry].shape];
  if (sh.cat == FC_DOLL || (sh.flags & (FURN_PACK | FURN_HIDDEN | FURN_BADGES))) return false;
  // a trophy stays a trophy: what a champion or a rematch pays (the tents, the
  // gold trophy, the pennants), and anything shaped like one, is never for sale.
  // The streak, Tower and weekly rewards are ordinary furniture: those are.
  for (uint8_t i = 0; i < roomRewardCount(); i++) {
    if (roomRewardEntry(i) != entry) continue;
    const uint8_t src = roomRewardSrc(i);
    if (src == RW_CHAMP || src == RW_REMATCH) return false;
  }
  static const char *const TROPHY[] = { "TROPHY", "STATUE", "THRONE", "PENNANT", "METAL POSTER" };
  for (const char *t : TROPHY) if (strstr(sh.name, t)) return false;
  return true;
}
uint8_t martFurnPrice(uint16_t entry) {
  if (!martFurnSold(entry)) return 0;
  const FurnShape &sh = FURN_SHAPE[FURN_ENTRY[entry].shape];
  if (sh.layer == FL_PAPER || sh.layer == FL_TRIM || sh.layer == FL_GROUND) return 25;
  if (themePiece(entry) || sh.w * sh.h >= 2) return 25;
  if (sh.layer == FL_SMALL) return 10;
  return 15;
}

// ---- the day's offers: the same on every board
static uint32_t mix(uint32_t x) {
  x += 0x9E3779B9u;
  x ^= x >> 16; x *= 0x85EBCA6Bu;
  x ^= x >> 13; x *= 0xC2B2AE35u;
  x ^= x >> 16;
  return x;
}
// One item of tier lo..hi, weighted (uncommon 4, rare 4, very rare 3, top 1),
// not `not1`/`not2`, and only things fit to be a key when `asKey`.
static const uint8_t TIER_WEIGHT[] = { 0, 4, 4, 3, 1 };
static ItemKey pickItem(uint32_t roll, uint8_t lo, uint8_t hi, ItemKey not1, ItemKey not2, bool asKey) {
  uint32_t total = 0;
  for (ItemKey k = 1; k < ITEM_COUNT; k++) {
    const uint8_t t = martTierOfItem(k);
    if (t == MT_NONE || t < lo || t > hi || k == not1 || k == not2) continue;
    if (asKey && (k == IT_MASTERBALL || k == IT_JUDGELENS)) continue;
    total += TIER_WEIGHT[t];
  }
  if (!total) return ITEM_NONE;
  uint32_t r = roll % total;
  for (ItemKey k = 1; k < ITEM_COUNT; k++) {
    const uint8_t t = martTierOfItem(k);
    if (t == MT_NONE || t < lo || t > hi || k == not1 || k == not2) continue;
    if (asKey && (k == IT_MASTERBALL || k == IT_JUDGELENS)) continue;
    if (r < TIER_WEIGHT[t]) return k;
    r -= TIER_WEIGHT[t];
  }
  return ITEM_NONE;
}
static uint16_t pickFurn(uint32_t roll, uint16_t not1) {
  uint16_t n = 0;
  for (uint16_t e = 0; e < FURN_COUNT; e++) if (e != not1 && martFurnSold(e)) n++;
  if (!n) return FURN_NONE;
  uint16_t r = (uint16_t)(roll % n);
  for (uint16_t e = 0; e < FURN_COUNT; e++) {
    if (e == not1 || !martFurnSold(e)) continue;
    if (!r--) return e;
  }
  return FURN_NONE;
}
// A piece's key: something that suits it where something does (a berry for a
// plant, soap for a cushion, a rug or a floor), else any uncommon thing.
static ItemKey furnKey(uint16_t entry, uint32_t roll) {
  const uint8_t cat = FURN_SHAPE[FURN_ENTRY[entry].shape].cat;
  if (cat == FC_PLANT) { const ItemKey b[] = { IT_SWEETAPPLE, IT_ORANBERRY, IT_LUMBERRY }; return b[roll % 3]; }
  if (cat == FC_CUSHION || cat == FC_MAT || cat == FC_FLOOR) return IT_SOAP;
  if (cat == FC_CHAIR || cat == FC_DESK) { const ItemKey v[] = { IT_PROTEIN, IT_IRON, IT_CARBOS }; return v[roll % 3]; }
  return pickItem(roll, MT_UNCOMMON, MT_UNCOMMON, ITEM_NONE, ITEM_NONE, true);
}
static MartOffer itemOffer(ItemKey k, uint32_t roll) {
  MartOffer o = { MO_NONE, 0, ITEM_NONE, 0 };
  if (!k) return o;
  const uint8_t t = martTierOfItem(k);
  const uint8_t kt = t > MT_UNCOMMON ? (uint8_t)(t - 1) : MT_UNCOMMON;   // the key: a tier down
  o.kind = MO_ITEM;
  o.what = k;
  o.key = pickItem(roll, kt, kt, k, ITEM_NONE, true);
  o.base = TIER_PRICE[t];
  return o;
}
static MartOffer furnOffer(uint16_t e, uint32_t roll) {
  MartOffer o = { MO_NONE, 0, ITEM_NONE, 0 };
  if (e == FURN_NONE) return o;
  o.kind = MO_FURN;
  o.what = e;
  o.key = furnKey(e, roll);
  o.base = martFurnPrice(e);
  return o;
}
#define MART_GREATBALL_BASE 5   // a Great Ball: any 5 + a key, or any 10
static MartOffer ballOffer(uint32_t roll, ItemKey not1, ItemKey not2) {
  MartOffer o = { MO_ITEM, IT_GREATBALL, ITEM_NONE, MART_GREATBALL_BASE };
  if ((roll & 3) == 0 && IT_ULTRABALL != not1 && IT_ULTRABALL != not2) {
    o.what = IT_ULTRABALL;
    o.base = TIER_PRICE[martTierOfItem(IT_ULTRABALL)];
  }
  o.key = pickItem(roll >> 2, MT_UNCOMMON, MT_UNCOMMON, (ItemKey)o.what, ITEM_NONE, true);
  return o;
}
void martOffers(uint32_t day, MartOffer out[MART_OFFERS]) {
  const uint32_t a = mix(day * 3u + 0x4D41u), b = mix(a ^ 0x5254u), c = mix(b + 0x4F46u);
  out[0] = furnOffer(pickFurn(a, FURN_NONE), a >> 8);
  out[1] = itemOffer(pickItem(b, MT_RARE, MT_TOP, ITEM_NONE, ITEM_NONE, false), b >> 8);
  if (c & 1) out[2] = furnOffer(pickFurn(c >> 1, out[0].what), c >> 9);
  else out[2] = itemOffer(pickItem(c >> 1, MT_UNCOMMON, MT_TOP, (ItemKey)out[1].what, ITEM_NONE, false), c >> 9);
  out[MART_BALL_SLOT] = ballOffer(mix(c ^ 0x424Cu) >> 4,
                                  out[1].kind == MO_ITEM ? (ItemKey)out[1].what : ITEM_NONE,
                                  out[2].kind == MO_ITEM ? (ItemKey)out[2].what : ITEM_NONE);
}

// ---- paying
uint8_t martPrice(const MartOffer &o, bool useKey) {
  return useKey && o.key ? o.base : (uint8_t)(o.base * 2);
}
bool martSpendable(ItemKey k, const MartOffer &o) {
  if (!k || k >= ITEM_COUNT) return false;
  const ItemEntry &e = ITEM_TBL[k];
  if (e.dropWeight < MART_SPEND_MIN_WEIGHT || e.category == IC_JUDGE || e.category == IC_HOLD) return false;
  return !(o.kind == MO_ITEM && o.what == k);
}
uint8_t martSpendCap(ItemKey k, const MartOffer &o, bool useKey) {
  if (!martSpendable(k, o)) return 0;
  uint8_t c = bag.count(k);
  if (k == IT_POKEBALL) c = c > MART_BALL_KEEP ? (uint8_t)(c - MART_BALL_KEEP) : 0;
  if (useKey && o.key == k && c) c--;
  return c;
}
uint16_t martPaid(const MartPay &p) {
  uint16_t s = 0;
  for (ItemKey k = 1; k < ITEM_COUNT; k++) s += p.n[k];
  return s;
}
void martPayClear(MartPay &p, bool useKey) {
  memset(p.n, 0, sizeof(p.n));
  p.useKey = useKey;
}
void martAutoFill(const MartOffer &o, MartPay &p) {
  memset(p.n, 0, sizeof(p.n));
  const uint8_t price = martPrice(o, p.useKey);
  for (uint16_t got = 0; got < price; got++) {
    ItemKey best = ITEM_NONE;
    int bestLeft = 0;
    for (ItemKey k = 1; k < ITEM_COUNT; k++) {
      const int left = (int)martSpendCap(k, o, p.useKey) - p.n[k];
      if (left <= 0) continue;
      if (left > bestLeft || (left == bestLeft && ITEM_TBL[k].dropWeight > ITEM_TBL[best].dropWeight)) {
        best = k;
        bestLeft = left;
      }
    }
    if (!best) return;   // not enough: the counter shows how far short
    p.n[best]++;
  }
}

bool martSold(uint32_t day, uint8_t slot) {
  return slot < MART_OFFERS && s_day == day && ((s_mask >> slot) & 1);
}
uint8_t martCheck(uint32_t day, uint8_t slot, const MartOffer &o, const MartPay &p) {
  if (slot >= MART_OFFERS || o.kind == MO_NONE) return MR_NONE;
  if (martSold(day, slot)) return MR_SOLD;
  if (p.useKey && (!o.key || !bag.count(o.key))) return MR_NO_KEY;
  for (ItemKey k = 1; k < ITEM_COUNT; k++)
    if (p.n[k] > martSpendCap(k, o, p.useKey)) return MR_SHORT;
  if (martPaid(p) != martPrice(o, p.useKey)) return MR_SHORT;
  if (o.kind == MO_ITEM ? bag.count((ItemKey)o.what) >= BAG_STACK_MAX : furnOwned(o.what) >= 99) return MR_FULL;
  return MR_OK;
}
uint8_t martTrade(uint32_t day, uint8_t slot, const MartPay &p) {
  MartOffer all[MART_OFFERS];
  martOffers(day, all);
  if (slot >= MART_OFFERS) return MR_NONE;
  const MartOffer &o = all[slot];
  const uint8_t r = martCheck(day, slot, o, p);
  if (r != MR_OK) return r;
  for (ItemKey k = 1; k < ITEM_COUNT; k++) if (p.n[k]) bag.consume(k, p.n[k]);
  if (p.useKey) bag.consume(o.key, 1);
  if (o.kind == MO_ITEM) bag.add((ItemKey)o.what, 1);
  else furnGive(o.what, 1);
  if (s_day != day) { s_day = day; s_mask = 0; }
  s_mask |= (uint8_t)(1 << slot);
  martSave();
  return MR_OK;
}
