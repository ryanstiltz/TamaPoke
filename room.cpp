#include "room.h"
#include <Preferences.h>
#include "pet.h"
#include "dex.h"
#include "trainers.h"
#include "tower.h"
#include "challenge.h"

// The trainer's room (fork). See room.h.

// ---------- storage ----------
// Three blobs in "tamapoke" (see save.cpp):
//   "room"   [0] version  [1..2] wall  [3..4] floor  [5] n  then n x (kind lo, kind hi, x, y)
//   "furn"   one count a catalogue entry, in catalogue order (a shorter blob,
//            from a build with fewer entries, reads into the front)
//   "furnRw" a bit a reward row, paid (shorter: the rest unpaid)
#define ROOM_SAVE_VER 1
#define ROOM_HDR 6
#define RW_BYTES ((ROOM_REWARDS + 7) / 8)

static Preferences s_prefs;
static bool s_opened = false;
static const Pet *s_pet = nullptr;
static Room s_room;
static uint8_t s_count[FURN_COUNT];

// ---------- kinds ----------
bool furnValid(uint16_t kind) {
  if (kind == FURN_NONE) return false;
  if (furnIsDoll(kind)) { const int16_t d = furnDollDex(kind); return d >= 1 && d <= DEX_COUNT; }
  return kind < FURN_COUNT;
}
static const FurnShape &shapeOf(uint16_t kind) { return FURN_SHAPE[FURN_ENTRY[kind].shape]; }
uint8_t furnCat(uint16_t kind) {
  if (furnIsDoll(kind)) return FC_DOLL;
  return kind < FURN_COUNT ? shapeOf(kind).cat : FC_COUNT;
}
uint8_t furnLayer(uint16_t kind) {
  if (furnIsDoll(kind)) return FL_SMALL;
  return kind < FURN_COUNT ? shapeOf(kind).layer : FL_COUNT;
}
uint8_t furnW(uint16_t kind) { return furnIsDoll(kind) || kind >= FURN_COUNT ? 1 : shapeOf(kind).w; }
uint8_t furnH(uint16_t kind) { return furnIsDoll(kind) || kind >= FURN_COUNT ? 1 : shapeOf(kind).h; }
bool furnSurface(uint16_t kind) { return !furnIsDoll(kind) && kind < FURN_COUNT && shapeOf(kind).surface; }

const char *furnName(uint16_t kind, char *buf, size_t n) {
  if (!n) return buf;
  buf[0] = 0;
  if (!furnValid(kind)) return buf;
  if (furnIsDoll(kind)) { snprintf(buf, n, "%s DOLL", DEX_TBL[furnDollDex(kind)].name); return buf; }
  const FurnEntry &e = FURN_ENTRY[kind];
  snprintf(buf, n, "%s %s", FURN_COLOUR[e.colour].name, FURN_SHAPE[e.shape].name);
  return buf;
}

// ---------- ownership ----------
uint8_t furnOwned(uint16_t kind) {
  if (!furnValid(kind)) return 0;
  if (furnIsDoll(kind)) return s_pet && s_pet->inDex(DEXV_COMPLETE, false, furnDollDex(kind)) ? 1 : 0;
  return s_count[kind];
}
uint8_t furnPlaced(uint16_t kind) {
  uint8_t n = 0;
  if (kind == s_room.wall && furnCat(kind) == FC_WALL) n++;
  if (kind == s_room.floor && furnCat(kind) == FC_FLOOR) n++;
  for (uint8_t i = 0; i < s_room.n; i++) if (s_room.item[i].kind == kind) n++;
  return n;
}

static void saveCounts() {
  if (s_opened) s_prefs.putBytes("furn", s_count, sizeof(s_count));
}
static void saveRoom() {
  if (!s_opened) return;
  uint8_t b[ROOM_HDR + 4 * ROOM_MAX];
  b[0] = ROOM_SAVE_VER;
  b[1] = (uint8_t)s_room.wall; b[2] = (uint8_t)(s_room.wall >> 8);
  b[3] = (uint8_t)s_room.floor; b[4] = (uint8_t)(s_room.floor >> 8);
  b[5] = s_room.n;
  for (uint8_t i = 0; i < s_room.n; i++) {
    const RoomItem &it = s_room.item[i];
    b[ROOM_HDR + 4 * i] = (uint8_t)it.kind;
    b[ROOM_HDR + 4 * i + 1] = (uint8_t)(it.kind >> 8);
    b[ROOM_HDR + 4 * i + 2] = it.x;
    b[ROOM_HDR + 4 * i + 3] = it.y;
  }
  s_prefs.putBytes("room", b, ROOM_HDR + 4 * s_room.n);
}

void furnGive(uint16_t entry, uint8_t n) {
  if (entry >= FURN_COUNT || !n) return;
  const uint16_t v = (uint16_t)s_count[entry] + n;
  s_count[entry] = v > 99 ? 99 : (uint8_t)v;
  saveCounts();
}

// ---------- the rules ----------
// What is at a tile on each layer, ignoring pieces in `skip` (a bit an index).
struct Occ { int8_t mat = -1, furn = -1, small = -1, wall = -1; };
static Occ occAt(int x, int y, uint32_t skip) {
  Occ o;
  for (uint8_t i = 0; i < s_room.n; i++) {
    if (skip & (1UL << i)) continue;
    const RoomItem &it = s_room.item[i];
    if (x < it.x || y < it.y || x >= it.x + furnW(it.kind) || y >= it.y + furnH(it.kind)) continue;
    switch (furnLayer(it.kind)) {
      case FL_MAT: o.mat = (int8_t)i; break;
      case FL_FURN: o.furn = (int8_t)i; break;
      case FL_SMALL: o.small = (int8_t)i; break;
      case FL_WALL: o.wall = (int8_t)i; break;
    }
  }
  return o;
}

// Does `kind` fit at (x, y), with the pieces in `skip` taken out first?
static uint8_t fits(uint16_t kind, int x, int y, uint32_t skip) {
  if (!furnValid(kind)) return RF_INVALID;
  const uint8_t layer = furnLayer(kind), w = furnW(kind), h = furnH(kind);
  if (layer == FL_PAPER || layer == FL_GROUND) return RF_INVALID;
  if (x < 0 || x + w > ROOM_W || y < 0 || y + h > ROOM_H) return RF_OUT;
  if (layer == FL_WALL ? (y != 0 || h != 1) : y < 1) return RF_OUT;
  for (int ty = y; ty < y + h; ty++)
    for (int tx = x; tx < x + w; tx++) {
      const Occ o = occAt(tx, ty, skip);
      switch (layer) {
        case FL_MAT: if (o.mat >= 0) return RF_OVERLAP; break;
        case FL_WALL: if (o.wall >= 0) return RF_OVERLAP; break;
        case FL_FURN: if (o.furn >= 0 || o.small >= 0) return RF_OVERLAP; break;
        case FL_SMALL:
          if (o.small >= 0) return RF_OVERLAP;
          if (o.furn >= 0 && !furnSurface(s_room.item[o.furn].kind)) return RF_OVERLAP;
          break;
      }
    }
  return RF_OK;
}

uint8_t roomCanPlace(uint16_t kind, int x, int y) {
  if (!furnValid(kind)) return RF_INVALID;
  if (furnLayer(kind) == FL_PAPER || furnLayer(kind) == FL_GROUND) return RF_INVALID;
  if (s_room.n >= ROOM_MAX) return RF_FULL;
  if (!furnFree(kind)) return RF_NONE_LEFT;
  return fits(kind, x, y, 0);
}

uint8_t roomPlace(uint16_t kind, int x, int y) {
  const uint8_t r = roomCanPlace(kind, x, y);
  if (r != RF_OK) return r;
  s_room.item[s_room.n++] = { kind, (uint8_t)x, (uint8_t)y };
  saveRoom();
  return RF_OK;
}

int roomItemAt(int x, int y) {
  const Occ o = occAt(x, y, 0);
  if (o.small >= 0) return o.small;
  if (o.wall >= 0) return o.wall;
  if (o.furn >= 0) return o.furn;
  return o.mat;
}

// The pieces standing on piece i (small things on a desk's tiles), as bits.
static uint32_t ridersOf(int i) {
  uint32_t r = 0;
  const RoomItem &d = s_room.item[i];
  if (!furnSurface(d.kind)) return 0;
  for (uint8_t j = 0; j < s_room.n; j++) {
    const RoomItem &it = s_room.item[j];
    if ((int)j == i || furnLayer(it.kind) != FL_SMALL) continue;
    if (it.x >= d.x && it.x < d.x + furnW(d.kind) && it.y >= d.y && it.y < d.y + furnH(d.kind)) r |= 1UL << j;
  }
  return r;
}

uint8_t roomMove(int i, int x, int y) {
  if (i < 0 || i >= s_room.n) return RF_INVALID;
  const uint32_t riders = ridersOf(i);
  const uint8_t r = fits(s_room.item[i].kind, x, y, riders | (1UL << i));
  if (r != RF_OK) return r;
  const int dx = x - s_room.item[i].x, dy = y - s_room.item[i].y;
  s_room.item[i].x = (uint8_t)x;
  s_room.item[i].y = (uint8_t)y;
  for (uint8_t j = 0; j < s_room.n; j++)
    if (riders & (1UL << j)) { s_room.item[j].x += dx; s_room.item[j].y += dy; }
  saveRoom();
  return RF_OK;
}

bool roomStore(int i) {
  if (i < 0 || i >= s_room.n) return false;
  const uint32_t gone = ridersOf(i) | (1UL << i);
  uint8_t k = 0;
  for (uint8_t j = 0; j < s_room.n; j++)
    if (!(gone & (1UL << j))) s_room.item[k++] = s_room.item[j];
  s_room.n = k;
  saveRoom();
  return true;
}

bool roomSetWall(uint16_t entry) {
  if (furnCat(entry) != FC_WALL || furnIsDoll(entry) || !furnOwned(entry)) return false;
  s_room.wall = entry;
  saveRoom();
  return true;
}
bool roomSetFloor(uint16_t entry) {
  if (furnCat(entry) != FC_FLOOR || furnIsDoll(entry) || !furnOwned(entry)) return false;
  s_room.floor = entry;
  saveRoom();
  return true;
}

bool roomSnap(uint16_t kind, int tx, int ty, int *x, int *y) {
  if (!furnValid(kind)) return false;
  const int w = furnW(kind), h = furnH(kind);
  int px = tx;
  if (px + w > ROOM_W) px = ROOM_W - w;
  if (px < 0) px = 0;
  if (furnLayer(kind) == FL_WALL) { *x = px; *y = 0; return true; }
  int py = ty < 1 ? 1 : ty;
  if (py + h > ROOM_H) py = ROOM_H - h;
  *x = px; *y = py;
  return py >= 1;
}

// ---------- rewards ----------
enum : uint8_t { RW_START, RW_BADGES, RW_CHAMP, RW_STREAK, RW_TOWER, RW_WEEKLY,
                 RW_REMATCH, RW_MEDALS, RW_DEX, RW_TRIPS };
struct RoomReward { uint8_t src; uint8_t a; uint16_t b; uint16_t entry; };
// APPEND-ONLY: a save keeps one bit a row (furnRw).
#define RG(r, c) { RW_BADGES, r, 1, (uint16_t)(FURN_RED_STAR_CUSHION + 4 * (r)) }, \
                 { RW_BADGES, r, 4, (uint16_t)(FURN_RED_STAR_CUSHION + 4 * (r) + 1) }, \
                 { RW_BADGES, r, 8, (uint16_t)(FURN_RED_STAR_CUSHION + 4 * (r) + 2) }, \
                 { RW_CHAMP, r, 0, (uint16_t)(FURN_RED_STAR_CUSHION + 4 * (r) + 3) }
static const RoomReward ROOM_REWARD[] = {
  // the starter kit, and the first wallpaper and floor
  { RW_START, 0, 0, FURN_BROWN_SMALL_DESK }, { RW_START, 0, 0, FURN_BROWN_CHAIR },
  { RW_START, 0, 0, FURN_RED_POTTED_PLANT }, { RW_START, 0, 0, FURN_RED_ROUND_CUSHION },
  { RW_START, 0, 0, FURN_BLUE_PLAIN_MAT }, { RW_START, 0, 0, FURN_WHITE_PLAIN_WALL },
  { RW_START, 0, 0, FURN_BROWN_WOOD_FLOOR },
  // each gym ladder, in its own colour: the first badge, four, eight, the champion
  RG(0, 0), RG(1, 0), RG(2, 0), RG(3, 0), RG(4, 0), RG(5, 0), RG(6, 0), RG(7, 0), RG(8, 0),
  // a champion on HARD: a gold trophy each
  { RW_CHAMP, 0, 1, FURN_GOLD_TROPHY }, { RW_CHAMP, 1, 1, FURN_GOLD_TROPHY },
  { RW_CHAMP, 2, 1, FURN_GOLD_TROPHY }, { RW_CHAMP, 3, 1, FURN_GOLD_TROPHY },
  { RW_CHAMP, 4, 1, FURN_GOLD_TROPHY }, { RW_CHAMP, 5, 1, FURN_GOLD_TROPHY },
  { RW_CHAMP, 6, 1, FURN_GOLD_TROPHY }, { RW_CHAMP, 7, 1, FURN_GOLD_TROPHY },
  { RW_CHAMP, 8, 1, FURN_GOLD_TROPHY },
  // the care streak (best ever)
  { RW_STREAK, 0, 3, FURN_PINK_FLOWERS }, { RW_STREAK, 0, 7, FURN_PINK_HEART_CUSHION },
  { RW_STREAK, 0, 10, FURN_YELLOW_STRIPE_WALL }, { RW_STREAK, 0, 14, FURN_YELLOW_LAMP },
  { RW_STREAK, 0, 30, FURN_WHITE_BIG_PLANT }, { RW_STREAK, 0, 60, FURN_YELLOW_STAR_MAT },
  { RW_STREAK, 0, 100, FURN_WHITE_CLOCK },
  // the Battle Tower (best streak)
  { RW_TOWER, 0, 1, FURN_RED_BALL_CUSHION }, { RW_TOWER, 0, 3, FURN_RED_BALL_POSTER },
  { RW_TOWER, 0, 5, FURN_BLACK_CHECK_MAT }, { RW_TOWER, 0, 7, FURN_BLACK_TV },
  { RW_TOWER, 0, 10, FURN_BLUE_STOOL }, { RW_TOWER, 0, 14, FURN_BROWN_BOOKSHELF },
  { RW_TOWER, 0, 20, FURN_PURPLE_SPIRAL_MAT }, { RW_TOWER, 0, 35, FURN_BLACK_BIG_DESK },
  { RW_TOWER, 0, 50, FURN_RED_BRICK_WALL }, { RW_TOWER, 0, 75, FURN_BLACK_TILE_FLOOR },
  // the weekly challenge (weeks cleared)
  { RW_WEEKLY, 0, 1, FURN_SILVER_TROPHY }, { RW_WEEKLY, 0, 1, FURN_GREEN_STRIPE_MAT },
  { RW_WEEKLY, 0, 3, FURN_RED_BALLOON }, { RW_WEEKLY, 0, 5, FURN_BLUE_BALLOON },
  { RW_WEEKLY, 0, 8, FURN_YELLOW_BALLOON }, { RW_WEEKLY, 0, 12, FURN_PINK_DOT_MAT },
  { RW_WEEKLY, 0, 20, FURN_PINK_DOT_WALL },
  // a rematch won in each region: a brick in its colour
  { RW_REMATCH, 0, 0, FURN_RED_BRICK }, { RW_REMATCH, 1, 0, FURN_RED_BRICK + 1 },
  { RW_REMATCH, 2, 0, FURN_RED_BRICK + 2 }, { RW_REMATCH, 3, 0, FURN_RED_BRICK + 3 },
  { RW_REMATCH, 4, 0, FURN_RED_BRICK + 4 }, { RW_REMATCH, 5, 0, FURN_RED_BRICK + 5 },
  { RW_REMATCH, 6, 0, FURN_RED_BRICK + 6 }, { RW_REMATCH, 7, 0, FURN_RED_BRICK + 7 },
  { RW_REMATCH, 8, 0, FURN_RED_BRICK + 8 },
  // medals (all creatures, ever)
  { RW_MEDALS, 0, 3, FURN_BLUE_STAR_POSTER }, { RW_MEDALS, 0, 6, FURN_WHITE_FENCE },
  { RW_MEDALS, 0, 10, FURN_WHITE_WINDOW }, { RW_MEDALS, 0, 15, FURN_BLUE_CHECK_WALL },
  { RW_MEDALS, 0, 20, FURN_RED_STOOL },
  // the dex (species registered)
  { RW_DEX, 0, 10, FURN_ORANGE_CACTUS }, { RW_DEX, 0, 25, FURN_GREEN_LEAF_POSTER },
  { RW_DEX, 0, 50, FURN_GREEN_GRASS_FLOOR }, { RW_DEX, 0, 75, FURN_GREEN_BIG_PLANT },
  { RW_DEX, 0, 100, FURN_SILVER_STONE_FLOOR }, { RW_DEX, 0, 151, FURN_ORANGE_FLAME_POSTER },
  { RW_DEX, 0, 200, FURN_BLUE_DROP_POSTER }, { RW_DEX, 0, 251, FURN_YELLOW_BOLT_POSTER },
  { RW_DEX, 0, 300, FURN_YELLOW_SAND_FLOOR }, { RW_DEX, 0, 386, FURN_RED_CARPET_FLOOR },
  // Adventure trips
  { RW_TRIPS, 0, 1, FURN_BROWN_FENCE }, { RW_TRIPS, 0, 5, FURN_BLUE_POTTED_PLANT },
  { RW_TRIPS, 0, 10, FURN_GREEN_LAMP }, { RW_TRIPS, 0, 20, FURN_GREEN_CHAIR },
  { RW_TRIPS, 0, 40, FURN_WHITE_SMALL_DESK },
};
#undef RG
#define ROOM_REWARDS (sizeof(ROOM_REWARD) / sizeof(ROOM_REWARD[0]))
static_assert(ROOM_REWARDS <= 255, "roomRewardCount is a byte");
static uint8_t s_paid[(ROOM_REWARDS + 7) / 8];

uint8_t roomRewardCount() { return (uint8_t)ROOM_REWARDS; }
bool roomRewardPaid(uint8_t i) { return i < ROOM_REWARDS && (s_paid[i / 8] >> (i % 8)) & 1; }
uint16_t roomRewardEntry(uint8_t i) { return i < ROOM_REWARDS ? ROOM_REWARD[i].entry : FURN_NONE; }

static bool earned(const RoomReward &r) {
  if (r.src == RW_START) return true;
  if (!s_pet) return false;
  const Pet &p = *s_pet;
  switch (r.src) {
    case RW_BADGES: {   // the gyms' badges only, not the Elite Four's
      uint8_t n = 0;
      for (uint8_t i = 0; i < TRAINER_GYMS; i++) n += p.hasBadge(r.a, i, false) || p.hasBadge(r.a, i, true);
      return n >= r.b;
    }
    case RW_CHAMP:   // b = 0: on either difficulty; 1: on HARD
      return p.hasBadge(r.a, TRAINER_COUNT - 1, true) || (!r.b && p.hasBadge(r.a, TRAINER_COUNT - 1, false));
    case RW_STREAK: return p.bestStreak >= r.b;
    case RW_TOWER: return towerBest() >= r.b;
    case RW_WEEKLY: return challengeWins() >= r.b;
    case RW_REMATCH: return rematchMask(r.a) != 0;
    case RW_MEDALS: return p.totalMedals >= r.b;
    case RW_DEX: return p.dexCountIn(DEXV_COMPLETE, false, 1, DEX_COUNT) >= r.b;
    case RW_TRIPS: return p.advTrips >= r.b;
  }
  return false;
}

uint8_t roomCheckRewards(uint16_t *last) {
  uint8_t n = 0;
  for (uint8_t i = 0; i < ROOM_REWARDS; i++) {
    if (roomRewardPaid(i) || !earned(ROOM_REWARD[i])) continue;
    s_paid[i / 8] |= (uint8_t)(1 << (i % 8));
    const uint16_t v = (uint16_t)s_count[ROOM_REWARD[i].entry] + 1;
    s_count[ROOM_REWARD[i].entry] = v > 99 ? 99 : (uint8_t)v;
    if (last) *last = ROOM_REWARD[i].entry;
    n++;
  }
  if (n && s_opened) {
    // the paid bits first: a reset between the two loses a piece rather than
    // paying it twice
    s_prefs.putBytes("furnRw", s_paid, sizeof(s_paid));
    saveCounts();
  }
  return n;
}

// ---------- load ----------
bool roomBindPet(const Pet *p) { s_pet = p; return p != nullptr; }

// Never trust a stored room: each piece is re-placed by the rules, and one
// that does not fit (or is not owned) is dropped rather than kept half-legal.
static void loadRoom() {
  s_room = Room();
  s_room.wall = FURN_WHITE_PLAIN_WALL;
  s_room.floor = FURN_BROWN_WOOD_FLOOR;
  uint8_t b[ROOM_HDR + 4 * ROOM_MAX];
  const size_t len = s_prefs.getBytesLength("room");
  if (len < ROOM_HDR || len > sizeof(b)) return;
  s_prefs.getBytes("room", b, len);
  if (b[0] != ROOM_SAVE_VER) return;
  const uint16_t wall = (uint16_t)(b[1] | (b[2] << 8)), floor = (uint16_t)(b[3] | (b[4] << 8));
  if (furnValid(wall) && !furnIsDoll(wall) && furnCat(wall) == FC_WALL && s_count[wall]) s_room.wall = wall;
  if (furnValid(floor) && !furnIsDoll(floor) && furnCat(floor) == FC_FLOOR && s_count[floor]) s_room.floor = floor;
  uint8_t n = b[5];
  if (n > ROOM_MAX || len != (size_t)(ROOM_HDR + 4 * n)) n = (uint8_t)((len - ROOM_HDR) / 4);
  for (uint8_t i = 0; i < n && i < ROOM_MAX; i++) {
    const uint16_t kind = (uint16_t)(b[ROOM_HDR + 4 * i] | (b[ROOM_HDR + 4 * i + 1] << 8));
    roomPlace(kind, b[ROOM_HDR + 4 * i + 2], b[ROOM_HDR + 4 * i + 3]);
  }
}

void roomBegin() {
  if (!s_opened) s_prefs.begin("tamapoke", false);
  s_opened = true;
  memset(s_count, 0, sizeof(s_count));
  memset(s_paid, 0, sizeof(s_paid));
  size_t len = s_prefs.getBytesLength("furn");
  if (len) s_prefs.getBytes("furn", s_count, len < sizeof(s_count) ? len : sizeof(s_count));
  for (uint16_t i = 0; i < FURN_COUNT; i++) if (s_count[i] > 99) s_count[i] = 99;
  len = s_prefs.getBytesLength("furnRw");
  if (len) s_prefs.getBytes("furnRw", s_paid, len < sizeof(s_paid) ? len : sizeof(s_paid));
  // loading re-places through the rules, which save: keep that from writing
  // a half-built room back
  s_opened = false;
  loadRoom();
  s_opened = true;
}

void roomClearAll() {
  s_room = Room();
  s_room.wall = FURN_WHITE_PLAIN_WALL;
  s_room.floor = FURN_BROWN_WOOD_FLOOR;
  memset(s_count, 0, sizeof(s_count));
  memset(s_paid, 0, sizeof(s_paid));
  if (s_opened) {
    s_prefs.remove("room");
    s_prefs.remove("furn");
    s_prefs.remove("furnRw");
  }
}

const Room &room() { return s_room; }
