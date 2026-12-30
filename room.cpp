#include "room.h"
#include "roomart.h"
#include <stdlib.h>
#include <string.h>
#include <Preferences.h>
#include "pet.h"
#include "dex.h"
#include "trainers.h"
#include "tower.h"
#include "challenge.h"
#include "party.h"

// The trainer's room (fork). See room.h.

// ---------- storage ----------
// Three blobs in "tamapoke" (see save.cpp):
//   "room"   [0] version  [1..2] wall  [3..4] trim  [5..6] floor  [7] n
//            then n x (kind lo, kind hi, x, y)
//   "furn"   one count a catalogue entry, in catalogue order (a shorter blob,
//            from a build with fewer entries, reads into the front)
//   "furnRw" a bit a reward row, paid (shorter: the rest unpaid)
#define ROOM_SAVE_VER 1
#define ROOM_HDR 8

static Preferences s_prefs;
static bool s_opened = false;
static const Pet *s_pet = nullptr;
static Room s_room;
static bool s_loading = false;   // fork: a saved room loads as it was saved
static uint8_t s_count[FURN_COUNT];
static uint32_t s_rev = 1;
static uint32_t s_pin[ROOM_GUESTS];   // pinned party members' prints, 0 = none

// Which tiles are wholly inside the round glass and clear of the bottom
// controls: worked out from the geometry in room.h (radius 112.5 about the
// canvas's middle, nothing below y 190). A bit a column, row by row.
static const uint16_t USABLE[ROOM_H] = {
  0x07C,   // the wall: columns 2..6
  0x0FE, 0x1FF, 0x1FF, 0x0FE, 0x0FE,
};
bool roomUsable(int x, int y) {
  return x >= 0 && x < ROOM_W && y >= 0 && y < ROOM_H && ((USABLE[y] >> x) & 1);
}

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
uint8_t furnLift(uint16_t kind) {
  if (furnIsDoll(kind) || kind >= FURN_COUNT) return 0;
  const RoomSkin *sk = roomSkin(kind);   // fork: a pack picture's own top
  return sk && sk->lift != 255 ? sk->lift : shapeOf(kind).lift;
}
// fork: a pack piece (FURN_PACK), offered only with the card's picture for it
static bool furnIsTwin(uint16_t kind) { return kind < FURN_COUNT && (shapeOf(kind).flags & FURN_PACK); }
bool furnHidden(uint16_t kind) {
  for (uint16_t i = 0; i < FURN_HIDES; i++) if (FURN_HIDE[i] == kind) return true;
  return false;
}
// fork: the trim. A wall piece hangs there when its picture is no taller than
// TRIM_FIT (a little may reach up over the paper); a window never does. It is
// centred on the trim, or a taller one stands on its foot, one pixel up. A
// door, whatever its height, stands on the floor's line itself (and, so tall,
// leaves no room above it in its columns).
#define TRIM_FIT 30
#define WALL_BOX_Y (ROOM_FLOOR_Y - FURN_TRIM_H - FURN_WALL_H)
// The rows the picture covers in its box: ours, or a pack picture's (a pack
// picture is cropped to the piece, and placed at its own dy).
static FurnSpan wallSpan(uint16_t kind) {
  if (furnIsDoll(kind) || kind >= FURN_COUNT) return { 255, 255 };
  if (const RoomSkin *sk = roomSkin(kind))
    if (sk->h && sk->dy >= 0) return { (uint8_t)sk->dy, (uint8_t)(sk->dy + sk->h - 1) };
  return FURN_WALL_SPAN[FURN_ENTRY[kind].shape];
}
static bool wallDoor(uint16_t kind) {
  return !furnIsDoll(kind) && kind < FURN_COUNT && strstr(FURN_SHAPE[FURN_ENTRY[kind].shape].name, "DOOR") != nullptr;
}
bool furnTrimOk(uint16_t kind) {
  if (furnIsDoll(kind) || kind >= FURN_COUNT || furnLayer(kind) != FL_WALL || furnCat(kind) == FC_WINDOW) return false;
  const FurnSpan s = wallSpan(kind);
  return s.top != 255 && (wallDoor(kind) || s.bottom - s.top + 1 <= TRIM_FIT);
}
int furnTrimDy(uint16_t kind) {
  const FurnSpan s = wallSpan(kind);
  if (s.top == 255) return 0;
  const int bh = s.bottom - s.top + 1, trimTop = ROOM_FLOOR_Y - FURN_TRIM_H;
  const int top = wallDoor(kind) ? ROOM_FLOOR_Y - bh
                : bh <= FURN_TRIM_H - 2 ? trimTop + (FURN_TRIM_H - bh) / 2 : ROOM_FLOOR_Y - 1 - bh;
  return top - (WALL_BOX_Y + s.top);
}
// The picture's rows on the screen's art canvas, hung up high or on the trim.
static int wallTop(uint16_t kind, bool trim) { return WALL_BOX_Y + wallSpan(kind).top + (trim ? furnTrimDy(kind) : 0); }
static int wallBottom(uint16_t kind, bool trim) { return WALL_BOX_Y + wallSpan(kind).bottom + (trim ? furnTrimDy(kind) : 0); }
bool furnWallRows(uint16_t kind, int *top, int *bottom) {
  const FurnSpan s = wallSpan(kind);
  if (s.top == 255) return false;
  *top = s.top; *bottom = s.bottom;
  return true;
}
bool roomOnTrim(int i) { return i >= 0 && i < s_room.n && s_room.item[i].y == ROOM_TRIM_ROW; }
uint8_t furnDecor(uint16_t kind) { return furnIsDoll(kind) || kind >= FURN_COUNT ? 0 : FURN_ENTRY_DECOR[kind]; }
bool furnDecorOn(uint16_t kind) { return decorOn(furnDecor(kind)); }
static int packByFile(const char *file) {
  for (uint8_t p = 0; p < FURN_DECORS; p++) if (!strcmp(FURN_DECOR[p].file, file)) return p;
  return -1;
}
bool roomPackWanted(const char *file) {
  const int p = packByFile(file);
  return p >= 0 && gDecorState[p] != RA_READY;   // out of date, damaged, or a set the card does not have yet
}
bool roomPackFits(const char *file, const uint8_t *blob, size_t n) {
  const int p = packByFile(file);
  return p >= 0 && roomArtCheck(blob, n, FURN_DECOR[p].bytes, FURN_DECOR[p].crc, (uint16_t)p) == RA_READY;
}
bool roomPacksStale() {
  for (uint8_t p = 1; p < FURN_DECORS; p++) if (gDecorState[p] == RA_OLD) return true;
  return false;
}
bool furnListed(uint16_t kind) {
  if (!furnValid(kind) || furnHidden(kind) || !furnDecorOn(kind)) return false;
  return !furnIsTwin(kind) || roomSkin(kind) != nullptr;
}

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
  if (furnIsDoll(kind)) return s_pet && s_pet->hasDoll(furnDollDex(kind)) ? 1 : 0;
  if (furnIsTwin(kind)) {   // fork: as many as of its original (the most of any colour it stands for)
    uint8_t best = 0;
    for (uint16_t i = 0; i < FURN_TWINS; i++)
      if (FURN_TWIN[i].twin == kind && s_count[FURN_TWIN[i].orig] > best) best = s_count[FURN_TWIN[i].orig];
    return best;
  }
  return s_count[kind];
}
uint8_t furnPlaced(uint16_t kind) {
  uint8_t n = 0;
  if (furnApplied(kind) && (kind == s_room.wall || kind == s_room.trim || kind == s_room.floor)) n++;
  for (uint8_t i = 0; i < s_room.n; i++) if (s_room.item[i].kind == kind) n++;
  return n;
}

static void saveCounts() {
  if (s_opened) s_prefs.putBytes("furn", s_count, sizeof(s_count));
}
static void saveRoom() {
  s_rev++;
  if (!s_opened) return;
  uint8_t b[ROOM_HDR + 4 * ROOM_MAX];
  b[0] = ROOM_SAVE_VER;
  b[1] = (uint8_t)s_room.wall; b[2] = (uint8_t)(s_room.wall >> 8);
  b[3] = (uint8_t)s_room.trim; b[4] = (uint8_t)(s_room.trim >> 8);
  b[5] = (uint8_t)s_room.floor; b[6] = (uint8_t)(s_room.floor >> 8);
  b[7] = s_room.n;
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
  s_rev++;
}

// ---- the pictures, from the SD card (fork; roomart.h)
const uint8_t *gFurnArt = nullptr;
const uint8_t *gDecorArt[ROOM_DECOR_MAX] = {};
uint8_t gRoomArtState = RA_MISSING;
uint8_t gDecorState[ROOM_DECOR_MAX] = {};
uint8_t gDecorHave = 0xFF;
static uint8_t *s_decorBlob[ROOM_DECOR_MAX] = {};
static_assert(FURN_DECORS <= ROOM_DECOR_MAX, "a pack's state is a bit in a byte");
static void decorSet(uint8_t pack, uint8_t state) {
  gDecorState[pack] = state;
  if (pack == 0) gRoomArtState = state;
  if (state != RA_READY && !gDecorArt[pack]) gDecorHave &= (uint8_t)~(1u << pack);   // no good copy: not on the card
}
RoomArtState roomDecorAdopt(uint8_t pack, uint8_t *blob, size_t n) {
  if (pack >= FURN_DECORS) { free(blob); return RA_BAD; }
  const RoomArtState st = roomArtCheck(blob, n, FURN_DECOR[pack].bytes, FURN_DECOR[pack].crc, pack);
  if (st != RA_READY) {
    free(blob);
    if (!gDecorArt[pack]) decorSet(pack, blob ? st : RA_MISSING);   // a bad copy never takes away a good one
    return blob ? st : RA_MISSING;
  }
  free(s_decorBlob[pack]);
  s_decorBlob[pack] = blob;
  gDecorArt[pack] = blob + ROOM_ART_HDR;
  if (pack == 0) gFurnArt = gDecorArt[0];
  gDecorHave |= (uint8_t)(1u << pack);
  decorSet(pack, RA_READY);
  s_rev++;   // the room, redrawn with it
  return RA_READY;
}
RoomArtState roomArtAdopt(uint8_t *blob, size_t n) { return roomDecorAdopt(0, blob, n); }
void roomDecorForget(uint8_t pack, uint8_t state) {
  if (pack >= ROOM_DECOR_MAX) return;
  free(s_decorBlob[pack]);
  s_decorBlob[pack] = nullptr;
  gDecorArt[pack] = nullptr;
  if (pack == 0) gFurnArt = nullptr;
  gDecorHave &= (uint8_t)~(1u << pack);
  decorSet(pack, state);
  s_rev++;
}
void roomArtForget(uint8_t state) {
  for (uint8_t p = 0; p < ROOM_DECOR_MAX; p++) roomDecorForget(p, state);
}

// ---- the pack pictures (fork; roomart.h): optional, and never trusted further
// than their own header and CRC
static uint8_t *s_packBlob = nullptr;
static RoomSkin *s_skins = nullptr;
static int16_t s_skinAt[FURN_COUNT];
static uint16_t s_skinN = 0;
static bool s_skinInit = false;
static void skinIndexClear() {
  for (uint16_t i = 0; i < FURN_COUNT; i++) s_skinAt[i] = -1;
  s_skinInit = true;
}
uint16_t roomPackAdopt(uint8_t *blob, size_t n) {
  const int count = roomPackCheck(blob, n);
  if (count <= 0) { free(blob); return 0; }
  RoomSkin *sk = (RoomSkin *)malloc(sizeof(RoomSkin) * (size_t)count);
  if (!sk) { free(blob); return 0; }
  const uint8_t *pay = blob + ROOM_PACK_HDR;
  uint32_t bytes;
  memcpy(&bytes, blob + 8, 4);
  int16_t at[FURN_COUNT];
  for (uint16_t i = 0; i < FURN_COUNT; i++) at[i] = -1;
  uint16_t k = 0;
  for (int i = 0; i < count; i++) {
    const uint8_t *r = pay + (size_t)i * ROOM_PACK_REC;
    uint16_t entry;
    uint32_t off;
    memcpy(&entry, r, 2);
    memcpy(&off, r + 44, 4);
    RoomSkin s;
    s.w = r[2]; s.h = r[3]; s.dx = (int8_t)r[4]; s.dy = (int8_t)r[5]; s.lift = r[6]; s.seatY = r[7];
    memcpy(&s.sky, r + 8, 2);
    memcpy(s.pal, r + 12, 32);
    const size_t need = (size_t)s.h * ((s.w + 1) / 2);
    // an entry this build does not know, a doll, or pixels past the end: skipped
    if (entry >= FURN_COUNT || !s.w || !s.h || off < (uint32_t)count * ROOM_PACK_REC || off + need > bytes) continue;
    s.px = pay + off;
    sk[k] = s;
    at[entry] = (int16_t)k++;
  }
  if (!k) { free(sk); free(blob); return 0; }
  free(s_skins);
  free(s_packBlob);
  s_skins = sk;
  s_packBlob = blob;
  memcpy(s_skinAt, at, sizeof(s_skinAt));
  s_skinInit = true;
  s_skinN = k;
  s_rev++;
  return k;
}
void roomPackForget() {
  free(s_skins);
  free(s_packBlob);
  s_skins = nullptr;
  s_packBlob = nullptr;
  skinIndexClear();
  s_skinN = 0;
  s_rev++;
}
uint16_t roomPackCount() { return s_skinN; }
const RoomSkin *roomSkin(uint16_t kind) {
  if (!s_skins || kind >= FURN_COUNT || !s_skinInit) return nullptr;
  const int16_t i = s_skinAt[kind];
  return i >= 0 ? &s_skins[i] : nullptr;
}

// ---- found on an Adventure (fork): each destination's pieces
static const uint16_t TRIP_COAST[] = {
  FURN_SAND_SUNFLOWERS, FURN_SAND_WICKER_CHAIR, FURN_WHITE_WICKER_CHAIR, FURN_MINT_POUF, FURN_PEACH_POUF,
  FURN_BLUE_FISH_TANK, FURN_SAND_TATAMI_FLOOR, FURN_SAND_SAND_FLOOR, FURN_TEAL_WAVE_WALL, FURN_SKY_CLOUD_WALL,
  FURN_NAVY_WAVE_METAL_POSTER, FURN_TEAL_WAVE_METAL_POSTER, FURN_BLUE_POTTED_PLANT,
};
static const uint16_t TRIP_FOREST[] = {
  FURN_STONE_FERN, FURN_WHITE_MONSTERA, FURN_SAGE_BAMBOO, FURN_OAK_ORANGE_TREE, FURN_CREAM_HANGING_PLANT,
  FURN_GREEN_LEAF_PAD, FURN_ORANGE_LEAF_PAD, FURN_WALNUT_LOG_STOOL, FURN_GREEN_BENCH, FURN_RED_MUSHROOM_STOOL,
  FURN_TEAL_GLOW_MUSHROOMS, FURN_RED_MUSHROOM_CUSHION, FURN_BLUE_MUSHROOM_CUSHION, FURN_BLUE_BERRY_PLANT,
  FURN_PINK_BERRY_PLANT, FURN_RED_BERRY_PLANT, FURN_YELLOW_BERRY_PLANT, FURN_RED_APRICORN_TREE,
  FURN_YELLOW_APRICORN_TREE, FURN_BLUE_APRICORN_TREE, FURN_GREEN_GRASS_FLOOR, FURN_GREEN_BUSH_WALL,
  FURN_WALNUT_TREE_WALL, FURN_SAGE_LEAF_METAL_POSTER,
};
static const uint16_t TRIP_VOLCANO[] = {
  FURN_WALNUT_WALL_TORCH, FURN_GREEN_CAULDRON, FURN_ORANGE_CACTUS, FURN_PURPLE_CRYSTAL_FLOWER,
  FURN_TEAL_CRYSTAL_FLOWER, FURN_RED_BRICK_WALL, FURN_BLACK_FLAME_METAL_POSTER, FURN_MAROON_FLAME_METAL_POSTER,
  FURN_BLACK_MARBLE_FLOOR, FURN_COPPER_ROUND_METAL_SIGN, FURN_GOLD_CANDELABRA, FURN_WALNUT_POTION_SHELF,
  FURN_LILAC_CRYSTAL_BALL, FURN_STEEL_METAL_FLOOR,
};
static const uint16_t TRIP_MOUNTAIN[] = {
  FURN_STONE_BONSAI, FURN_STONE_CAVE_WALL, FURN_STONE_STONE_FLOOR, FURN_OAK_MAP, FURN_OAK_REGION_MAP,
  FURN_OAK_GLOBE, FURN_OAK_TREASURE_CHEST, FURN_OAK_ROCKING_CHAIR, FURN_GREEN_SHUTTER_WINDOW, FURN_OAK_WALL_SHELF,
  FURN_WALNUT_LOW_TABLE, FURN_SAGE_FLOOR_PAD, FURN_STEEL_BOLT_METAL_POSTER, FURN_RED_BICYCLE, FURN_BLUE_BICYCLE,
};
static const uint16_t TRIP_SNOW[] = {
  FURN_NAVY_MOON_PILLOW, FURN_NAVY_STAR_WALL, FURN_NAVY_FLOOR_PAD, FURN_NAVY_CARPET_FLOOR,
  FURN_WHITE_ROCKING_CHAIR, FURN_WHITE_MARBLE_FLOOR, FURN_WHITE_OCTAGON_FLOOR, FURN_GOLD_MIRROR,
  FURN_WHITE_TALL_PLANT, FURN_SILVER_ROUND_METAL_SIGN, FURN_SKY_TILE_TRIM, FURN_WHITE_BEAD_TRIM, FURN_RED_WREATH,
  FURN_PINK_BUNTING, FURN_SKY_CHEVRON_WALL,
};
// The themed sets (fork): a whole look each, wallpaper, trim and floor included,
// found nowhere else. The forest's hill BURROW, the mountain's ELVEN valley,
// the volcano's ASHEN fortress, and two that take the room outdoors (the sky
// for a wall, the horizon for a trim): the coast's SEASIDE, the snowfield's
// SNOWY CAMP.
static const uint16_t THEME_BURROW[] = {
  FURN_HONEY_BURROW_WALL, FURN_WALNUT_ARCH_TRIM, FURN_TERRA_FLAGSTONE_FLOOR, FURN_MOSS_ROUND_DOOR,
  FURN_STONE_HEARTH, FURN_OAK_PANTRY_SHELF, FURN_HONEY_PATCHWORK_CHAIR, FURN_ROSE_TEAPOT, FURN_MOSS_GARDEN_WINDOW,
  FURN_HONEY_PATCHWORK_RUG, FURN_OAK_BARREL, FURN_WALNUT_MUSHROOM_BASKET, FURN_COPPER_HANGING_PANS,
};
static const uint16_t THEME_ELVEN[] = {
  FURN_PEARL_ARCH_WALL, FURN_SILVER_LEAF_TRIM, FURN_PEARL_MOONSTONE_FLOOR, FURN_SILVER_ARCH_WINDOW,
  FURN_SILVER_LEAF_LANTERN, FURN_GOLD_HARP, FURN_PEARL_MOON_TREE, FURN_SAGE_HIGHBACK_CHAIR, FURN_PEARL_FOUNTAIN,
  FURN_SAGE_LEAF_BANNER, FURN_SAGE_LEAF_RUG, FURN_WALNUT_BOOK_STAND,
};
static const uint16_t THEME_ASHEN[] = {
  FURN_BASALT_BLOCK_WALL, FURN_IRON_SPIKE_TRIM, FURN_BASALT_LAVA_FLOOR, FURN_IRON_BRAZIER, FURN_IRON_ANVIL,
  FURN_BASALT_SPIKED_THRONE, FURN_EMBER_LAVA_POOL, FURN_BASALT_OBSIDIAN_SPIRE, FURN_BASALT_WAR_BANNER,
  FURN_IRON_CHAINS, FURN_BASALT_WATCHTOWER, FURN_IRON_CAGE_LANTERN,
};
static const uint16_t THEME_SEASIDE[] = {
  FURN_SKY_SEA_SKY, FURN_TEAL_SEA_TRIM, FURN_SAND_BEACH_FLOOR, FURN_OAK_PALM_TREE,
  FURN_RED_BEACH_UMBRELLA, FURN_BLUE_DECK_CHAIR, FURN_SAND_SANDCASTLE, FURN_ORANGE_SURFBOARD, FURN_PINK_KITE,
  FURN_WHITE_GULLS, FURN_TEAL_BEACH_TOWEL, FURN_STONE_TIDE_POOL, FURN_PEACH_SHELL_SEAT, FURN_RED_LIGHTHOUSE,
  FURN_BLUE_SAND_PAIL,
};
static const uint16_t THEME_SNOWCAMP[] = {
  FURN_SILVER_SNOW_SKY, FURN_MOSS_PINE_TRIM, FURN_WHITE_SNOW_FLOOR, FURN_RED_SNOWMAN,
  FURN_MOSS_SNOWY_PINE, FURN_STONE_CAMPFIRE, FURN_WALNUT_LOG_BENCH, FURN_SKY_IGLOO, FURN_OAK_SLED,
  FURN_WHITE_AURORA, FURN_SKY_ICE_POND, FURN_OAK_WOODPILE, FURN_RED_COCOA, FURN_BLUE_SKIS,
};
static const uint16_t THEME_WIZARD[] = {
  FURN_NAVY_STARRY_WALL, FURN_WALNUT_RUNE_TRIM, FURN_WALNUT_SPELL_FLOOR, FURN_WALNUT_STAR_WINDOW,
  FURN_IRON_WITCH_CAULDRON, FURN_WALNUT_ALCHEMY_SHELF, FURN_PURPLE_WINGBACK_CHAIR, FURN_WALNUT_SPELLBOOK_STAND,
  FURN_WALNUT_SCRYING_ORB, FURN_CREAM_CANDLES, FURN_COPPER_TELESCOPE, FURN_NAVY_ASTRAL_RUG,
  FURN_WALNUT_ALCHEMY_TABLE, FURN_GOLD_STAR_MOBILE, FURN_MAROON_BOOK_STACK,
};
static const uint16_t THEME_NEON[] = {
  FURN_BASALT_CITY_WALL, FURN_IRON_GRID_TRIM, FURN_BASALT_WET_STREET, FURN_IRON_SKYLINE_WINDOW,
  FURN_IRON_NEON_SIGN, FURN_RED_PAPER_LANTERN, FURN_STEEL_VENDING_MACHINE, FURN_RED_NOODLE_STOOL,
  FURN_STEEL_NOODLE_COUNTER, FURN_WHITE_NOODLE_BOWL, FURN_IRON_HOLO_PROJECTOR, FURN_IRON_SERVER_RACK,
  FURN_BASALT_NEON_RUG, FURN_IRON_AD_SCREEN, FURN_STEEL_SCOUT_DRONE,
};
#define TRIP_N(a) (uint8_t)(sizeof(a) / sizeof(a[0]))
// Every set and the place it is found. A place may have several: it brings
// them one at a time, in this order, each finished before the next is begun,
// so the room is never half of two looks. Append-only (a new set at the end
// of a place's list, so one already under way stays the one under way).
struct RoomTheme { uint8_t site; const uint16_t *pieces; uint8_t n; };
static const RoomTheme THEMES[] = {
  { 0, THEME_SEASIDE, TRIP_N(THEME_SEASIDE) },
  { 1, THEME_BURROW, TRIP_N(THEME_BURROW) },
  { 2, THEME_ASHEN, TRIP_N(THEME_ASHEN) },
  { 3, THEME_ELVEN, TRIP_N(THEME_ELVEN) },
  { 4, THEME_SNOWCAMP, TRIP_N(THEME_SNOWCAMP) },
  { 1, THEME_WIZARD, TRIP_N(THEME_WIZARD) },   // fork: the forest's second set; it and the burrow take turns by the day
  { 2, THEME_NEON, TRIP_N(THEME_NEON) },   // fork: the volcano's second set; it and the ashen fortress take turns by the day
};
#define THEME_COUNT (uint8_t)(sizeof(THEMES) / sizeof(THEMES[0]))
uint8_t roomThemeCount() { return THEME_COUNT; }
uint8_t roomThemeSite(uint8_t t) { return t < THEME_COUNT ? THEMES[t].site : 0xFF; }
uint8_t roomThemePieces(uint8_t t, const uint16_t **out) {
  if (out) *out = t < THEME_COUNT ? THEMES[t].pieces : nullptr;
  return t < THEME_COUNT ? THEMES[t].n : 0;
}
uint8_t roomThemeOwned(uint8_t t) {
  const uint16_t *p;
  const uint8_t n = roomThemePieces(t, &p);
  uint8_t have = 0;
  for (uint8_t i = 0; i < n; i++) have += furnOwned(p[i]) > 0 || furnHidden(p[i]);   // fork: a hidden one is not missed
  return have;
}
// The day the places' sets rotate on (fork): a place with several sets brings one
// each day, so a set is something to come back for. The sketch gives it the clock's
// day number before it asks; 0 (a host test, or a clock never set) is the first.
static uint32_t s_tripDay = 0;
void roomSetTripDay(uint32_t day) { s_tripDay = day; }
// The place's set of the day: of its sets not yet whole (and on the card), the one
// the day number picks; all whole, of all of them. One set at a place is always it.
uint8_t roomTripThemeIdx(uint8_t site) {
  uint8_t open[THEME_COUNT], all[THEME_COUNT], no = 0, na = 0;
  for (uint8_t t = 0; t < THEME_COUNT; t++) {
    if (THEMES[t].site != site) continue;
    if (!furnDecorOn(THEMES[t].pieces[0])) continue;   // its pack is off the card: that set is not brought
    all[na++] = t;
    if (roomThemeOwned(t) < THEMES[t].n) open[no++] = t;
  }
  if (no) return open[s_tripDay % no];
  if (na) return all[s_tripDay % na];
  return 0xFF;
}
uint8_t roomTripTheme(uint8_t site, const uint16_t **out) { return roomThemePieces(roomTripThemeIdx(site), out); }
uint8_t roomTripThemeOwned(uint8_t site) {
  const uint8_t t = roomTripThemeIdx(site);
  return t < THEME_COUNT ? roomThemeOwned(t) : 0;
}
uint8_t roomTripPool(uint8_t site, const uint16_t **out) {
  static const uint16_t *const POOL[5] = { TRIP_COAST, TRIP_FOREST, TRIP_VOLCANO, TRIP_MOUNTAIN, TRIP_SNOW };
  static const uint8_t N[5] = { TRIP_N(TRIP_COAST), TRIP_N(TRIP_FOREST), TRIP_N(TRIP_VOLCANO),
                                TRIP_N(TRIP_MOUNTAIN), TRIP_N(TRIP_SNOW) };
  if (site >= 5) { if (out) *out = nullptr; return 0; }
  if (out) *out = POOL[site];
  return N[site];
}
#undef TRIP_N
// Not owned yet, of p[0..n), and (backdrop) only wallpaper, trim and floor.
static bool freshOk(uint16_t k, int8_t backdrop) {
  return furnOwned(k) == 0 && !furnHidden(k) && (backdrop < 0 || furnApplied(k) == (backdrop > 0));
}
static uint8_t freshIn(const uint16_t *p, uint8_t n, int8_t backdrop = -1) {
  uint8_t f = 0;
  for (uint8_t i = 0; i < n; i++) f += freshOk(p[i], backdrop);
  return f;
}
static uint16_t nthFresh(const uint16_t *p, uint8_t n, uint32_t roll, uint8_t fresh, int8_t backdrop = -1) {
  uint8_t k = (uint8_t)(roll % fresh);
  for (uint8_t i = 0; i < n; i++)
    if (freshOk(p[i], backdrop) && k-- == 0) return p[i];
  return FURN_NONE;
}
// A place brings its set under way until you have it all (a set is only worth
// having whole, and it is why you go there): its wallpaper, trim and floor
// first, so the room turns into the place before the pieces arrive and none
// of them looks out of place, then the rest. Then something of the place's
// not owned yet while there is one, then a copy of anything it has, any of
// its sets included (two windows, a pair of chairs).
uint16_t roomTripPiece(uint8_t site, uint32_t roll) {
  const uint16_t *p, *t;
  const uint8_t n = roomTripPool(site, &p);
  if (!n) return FURN_NONE;
  const uint8_t tn = roomTripTheme(site, &t);
  if (tn) {
    const uint8_t back = freshIn(t, tn, 1);
    if (back) return nthFresh(t, tn, roll, back, 1);
    const uint8_t rest = freshIn(t, tn, 0);
    if (rest) return nthFresh(t, tn, roll, rest, 0);
  }
  const uint8_t fresh = freshIn(p, n);
  if (fresh) return nthFresh(p, n, roll, fresh);
  uint16_t total = n;
  for (uint8_t i = 0; i < THEME_COUNT; i++) if (THEMES[i].site == site) total += THEMES[i].n;
  // fork: a hidden piece is passed over for the next one along
  for (uint16_t tries = 0; tries < total; tries++) {
    uint16_t k = (uint16_t)((roll + tries) % total), got = FURN_NONE;
    if (k < n) got = p[k];
    else {
      k -= n;
      for (uint8_t i = 0; i < THEME_COUNT && got == FURN_NONE; i++) {
        if (THEMES[i].site != site) continue;
        if (k < THEMES[i].n) got = THEMES[i].pieces[k];
        else k -= THEMES[i].n;
      }
    }
    if (got != FURN_NONE && !furnHidden(got) && furnDecorOn(got)) return got;
  }
  return FURN_NONE;
}

// ---------- the rules ----------
// What is at a tile on each layer, ignoring pieces in `skip` (a bit an index).
struct Occ { int8_t mat = -1, furn = -1, small = -1, wall = -1; };
static Occ occAt(int x, int y, uint64_t skip) {
  Occ o;
  for (uint8_t i = 0; i < s_room.n; i++) {
    if (skip & (1ULL << i)) continue;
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
static uint8_t fits(uint16_t kind, int x, int y, uint64_t skip) {
  if (!furnValid(kind) || furnApplied(kind)) return RF_INVALID;
  const uint8_t layer = furnLayer(kind), w = furnW(kind), h = furnH(kind);
  const bool trim = y == ROOM_TRIM_ROW;   // fork: hung on the trim
  if (x < 0 || x + w > ROOM_W || (!trim && (y < 0 || y + h > ROOM_H))) return RF_OUT;
  if (layer == FL_WALL ? (h != 1 || (trim ? !furnTrimOk(kind) : y != 0)) : (y < 1 || trim)) return RF_OUT;
  for (int ty = y; ty < y + h; ty++)
    for (int tx = x; tx < x + w; tx++) {
      if (!roomSpotUsable(tx, ty)) return RF_OUT;
      const Occ o = occAt(tx, ty, skip);
      switch (layer) {
        case FL_MAT: if (o.mat >= 0) return RF_OVERLAP; break;
        case FL_WALL: {
          if (o.wall >= 0) return RF_OVERLAP;
          // the other spot in the column: the two pictures may not run into
          // each other (a pixel or two is fine: a frame's edge)
          const Occ other = occAt(tx, trim ? 0 : ROOM_TRIM_ROW, skip);
          if (other.wall >= 0 && !s_loading) {
            const uint16_t ok = s_room.item[other.wall].kind;
            const int up = trim ? wallBottom(ok, false) : wallBottom(kind, false);
            const int down = trim ? wallTop(kind, true) : wallTop(ok, true);
            if (up > down + 2) return RF_OVERLAP;
          }
          break;
        }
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
  if (!furnValid(kind) || furnApplied(kind)) return RF_INVALID;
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

int roomSurfaceAt(int x, int y) {
  const Occ o = occAt(x, y, 0);
  return o.furn >= 0 && furnSurface(s_room.item[o.furn].kind) ? o.furn : -1;
}
bool roomSpotFree(int x, int y) {
  const Occ o = occAt(x, y, 0);
  return o.furn >= 0 && furnSurface(s_room.item[o.furn].kind) && o.small < 0 && roomSpotUsable(x, y);
}
uint8_t roomFreeSpots(int i) {
  if (i < 0 || i >= s_room.n || !furnSurface(s_room.item[i].kind)) return 0;
  const RoomItem &d = s_room.item[i];
  uint8_t n = 0;
  for (int y = d.y; y < d.y + furnH(d.kind); y++)
    for (int x = d.x; x < d.x + furnW(d.kind); x++)
      if (roomSurfaceAt(x, y) == i && roomSpotFree(x, y)) n++;
  return n;
}

// The pieces standing on piece i (small things on a surface's tiles), as bits.
static uint64_t ridersOf(int i) {
  uint64_t r = 0;
  const RoomItem &d = s_room.item[i];
  if (!furnSurface(d.kind)) return 0;
  for (uint8_t j = 0; j < s_room.n; j++) {
    const RoomItem &it = s_room.item[j];
    if ((int)j == i || furnLayer(it.kind) != FL_SMALL) continue;
    if (it.x >= d.x && it.x < d.x + furnW(d.kind) && it.y >= d.y && it.y < d.y + furnH(d.kind)) r |= 1ULL << j;
  }
  return r;
}

uint8_t roomMove(int i, int x, int y) {
  if (i < 0 || i >= s_room.n) return RF_INVALID;
  const uint64_t riders = ridersOf(i);
  const int dx = x - s_room.item[i].x, dy = y - s_room.item[i].y;
  // (the riders stand on its tiles, so where it fits they land on the room too)
  const uint8_t r = fits(s_room.item[i].kind, x, y, riders | (1ULL << i));
  if (r != RF_OK) return r;
  s_room.item[i].x = (uint8_t)x;
  s_room.item[i].y = (uint8_t)y;
  for (uint8_t j = 0; j < s_room.n; j++)
    if (riders & (1ULL << j)) { s_room.item[j].x += dx; s_room.item[j].y += dy; }
  saveRoom();
  return RF_OK;
}

bool roomStore(int i) {
  if (i < 0 || i >= s_room.n) return false;
  const uint64_t gone = ridersOf(i) | (1ULL << i);
  uint8_t k = 0;
  for (uint8_t j = 0; j < s_room.n; j++)
    if (!(gone & (1ULL << j))) s_room.item[k++] = s_room.item[j];
  s_room.n = k;
  saveRoom();
  return true;
}

bool roomApply(uint16_t entry) {
  if (!furnValid(entry) || furnIsDoll(entry) || !furnApplied(entry) || !furnOwned(entry)) return false;
  switch (furnLayer(entry)) {
    case FL_PAPER: s_room.wall = entry; break;
    case FL_TRIM: s_room.trim = entry; break;
    default: s_room.floor = entry; break;
  }
  saveRoom();
  return true;
}

bool roomSnap(uint16_t kind, int tx, int ty, int *x, int *y) {
  if (!furnValid(kind) || furnApplied(kind)) return false;
  const int w = furnW(kind), h = furnH(kind);
  int px = tx, py = ty;
  if (px + w > ROOM_W) px = ROOM_W - w;
  if (px < 0) px = 0;
  if (furnLayer(kind) == FL_WALL) py = ty == ROOM_TRIM_ROW && furnTrimOk(kind) ? ROOM_TRIM_ROW : 0;
  else {
    if (py == ROOM_TRIM_ROW) py = 1;   // fork: the trim takes wall pieces only
    if (py < 1) py = 1;
    if (py + h > ROOM_H) py = ROOM_H - h;
  }
  *x = px; *y = py;
  return true;
}

// ---------- rewards ----------
struct RoomReward { uint8_t src; uint8_t a; uint16_t b; uint16_t entry; };
// APPEND-ONLY: a save keeps one bit a row (furnRw).
#define RG(r) { RW_BADGES, r, 1, FURN_RED_STAR_CUSHION + 4 * (r) }, \
              { RW_BADGES, r, 4, FURN_RED_ARMCHAIR + 4 * (r) }, \
              { RW_BADGES, r, 8, FURN_RED_SOFA + 4 * (r) }, \
              { RW_CHAMP, r, 0, FURN_RED_TENT + 4 * (r) }
#define G(src, b, grp, i) { src, 0, b, FURN_GROUP_##grp[i] }
static const RoomReward ROOM_REWARD[] = {
  // the starter room
  { RW_START, 0, 0, FURN_OAK_DESK }, { RW_START, 0, 0, FURN_OAK_CHAIR },
  { RW_START, 0, 0, FURN_RED_POTTED_PLANT }, { RW_START, 0, 0, FURN_PINK_CUSHION },
  { RW_START, 0, 0, FURN_BLUE_PLAIN_RUG }, { RW_START, 0, 0, FURN_PINK_WINDOW },
  { RW_START, 0, 0, FURN_CREAM_STRIPE_WALL }, { RW_START, 0, 0, FURN_OAK_PANEL_TRIM },
  { RW_START, 0, 0, FURN_PINE_PLANK_FLOOR },
  // each gym ladder, in its own colour: the first badge, four, eight, the champion
  RG(0), RG(1), RG(2), RG(3), RG(4), RG(5), RG(6), RG(7), RG(8),
  // a champion on HARD: a gold trophy each
  { RW_CHAMP, 0, 1, FURN_GOLD_TROPHY }, { RW_CHAMP, 1, 1, FURN_GOLD_TROPHY },
  { RW_CHAMP, 2, 1, FURN_GOLD_TROPHY }, { RW_CHAMP, 3, 1, FURN_GOLD_TROPHY },
  { RW_CHAMP, 4, 1, FURN_GOLD_TROPHY }, { RW_CHAMP, 5, 1, FURN_GOLD_TROPHY },
  { RW_CHAMP, 6, 1, FURN_GOLD_TROPHY }, { RW_CHAMP, 7, 1, FURN_GOLD_TROPHY },
  { RW_CHAMP, 8, 1, FURN_GOLD_TROPHY },
  // a rematch won in each region: a pennant in its colour
  { RW_REMATCH, 0, 0, FURN_RED_PENNANT }, { RW_REMATCH, 1, 0, FURN_RED_PENNANT + 1 },
  { RW_REMATCH, 2, 0, FURN_RED_PENNANT + 2 }, { RW_REMATCH, 3, 0, FURN_RED_PENNANT + 3 },
  { RW_REMATCH, 4, 0, FURN_RED_PENNANT + 4 }, { RW_REMATCH, 5, 0, FURN_RED_PENNANT + 5 },
  { RW_REMATCH, 6, 0, FURN_RED_PENNANT + 6 }, { RW_REMATCH, 7, 0, FURN_RED_PENNANT + 7 },
  { RW_REMATCH, 8, 0, FURN_RED_PENNANT + 8 },
  // the care streak (best ever, days)
  G(RW_STREAK, 3, STREAK, 0), G(RW_STREAK, 7, STREAK, 1), G(RW_STREAK, 14, STREAK, 2),
  G(RW_STREAK, 21, STREAK, 3), G(RW_STREAK, 30, STREAK, 4), G(RW_STREAK, 60, STREAK, 5),
  G(RW_STREAK, 100, STREAK, 6), G(RW_STREAK, 150, STREAK, 7),
  // the Battle Tower (best streak)
  G(RW_TOWER, 1, TOWER, 0), G(RW_TOWER, 3, TOWER, 1), G(RW_TOWER, 5, TOWER, 2),
  G(RW_TOWER, 7, TOWER, 3), G(RW_TOWER, 10, TOWER, 4), G(RW_TOWER, 14, TOWER, 5),
  G(RW_TOWER, 20, TOWER, 6), G(RW_TOWER, 30, TOWER, 7), G(RW_TOWER, 50, TOWER, 8),
  G(RW_TOWER, 75, TOWER, 9), G(RW_TOWER, 100, TOWER, 10),
  // the weekly challenge (weeks cleared): a silver trophy for the first
  { RW_WEEKLY, 0, 1, FURN_SILVER_TROPHY },
  G(RW_WEEKLY, 1, WEEKLY, 0), G(RW_WEEKLY, 2, WEEKLY, 1), G(RW_WEEKLY, 3, WEEKLY, 2),
  G(RW_WEEKLY, 5, WEEKLY, 3), G(RW_WEEKLY, 8, WEEKLY, 4), G(RW_WEEKLY, 12, WEEKLY, 5),
  G(RW_WEEKLY, 20, WEEKLY, 6),
  // medals (all creatures, ever)
  G(RW_MEDALS, 3, MEDALS, 0), G(RW_MEDALS, 6, MEDALS, 1), G(RW_MEDALS, 10, MEDALS, 2),
  G(RW_MEDALS, 15, MEDALS, 3), G(RW_MEDALS, 20, MEDALS, 4),
  // the dex (species registered)
  G(RW_DEX, 10, DEX, 0), G(RW_DEX, 25, DEX, 1), G(RW_DEX, 40, DEX, 2), G(RW_DEX, 60, DEX, 3),
  G(RW_DEX, 80, DEX, 4), G(RW_DEX, 100, DEX, 5), G(RW_DEX, 151, DEX, 6), G(RW_DEX, 200, DEX, 7),
  G(RW_DEX, 251, DEX, 8), G(RW_DEX, 300, DEX, 9), G(RW_DEX, 350, DEX, 10), G(RW_DEX, 386, DEX, 11),
  // Adventure trips
  G(RW_TRIPS, 1, TRIPS, 0), G(RW_TRIPS, 3, TRIPS, 1), G(RW_TRIPS, 5, TRIPS, 2), G(RW_TRIPS, 10, TRIPS, 3),
  G(RW_TRIPS, 15, TRIPS, 4), G(RW_TRIPS, 20, TRIPS, 5), G(RW_TRIPS, 30, TRIPS, 6), G(RW_TRIPS, 40, TRIPS, 7),
  // species raised from an egg
  G(RW_HATCHED, 1, CARE, 0), G(RW_HATCHED, 2, CARE, 1), G(RW_HATCHED, 3, CARE, 2), G(RW_HATCHED, 5, CARE, 3),
  G(RW_HATCHED, 8, CARE, 4), G(RW_HATCHED, 12, CARE, 5), G(RW_HATCHED, 16, CARE, 6), G(RW_HATCHED, 20, CARE, 7),
  G(RW_HATCHED, 25, CARE, 8), G(RW_HATCHED, 30, CARE, 9), G(RW_HATCHED, 40, CARE, 10), G(RW_HATCHED, 50, CARE, 11),
  // ---- added later (an old save is paid for what it has already done)
  // metal posters: the Battle Tower in between its other prizes, and the weekly challenge
  G(RW_TOWER, 2, METAL, 0), G(RW_TOWER, 4, METAL, 1), G(RW_TOWER, 6, METAL, 2), G(RW_TOWER, 8, METAL, 3),
  G(RW_TOWER, 12, METAL, 4), G(RW_TOWER, 17, METAL, 5), G(RW_TOWER, 25, METAL, 6), G(RW_TOWER, 40, METAL, 7),
  G(RW_WEEKLY, 4, METAL, 8), G(RW_WEEKLY, 10, METAL, 9),
  // wall paints: the care streak, eggs and medals
  G(RW_STREAK, 5, PAINT, 0), G(RW_STREAK, 10, PAINT, 1), G(RW_STREAK, 45, PAINT, 2), G(RW_STREAK, 75, PAINT, 3),
  G(RW_STREAK, 125, PAINT, 4), G(RW_HATCHED, 4, PAINT, 5), G(RW_HATCHED, 10, PAINT, 6), G(RW_MEDALS, 1, PAINT, 7),
  G(RW_MEDALS, 4, PAINT, 8), G(RW_MEDALS, 8, PAINT, 9),
  // floors: the dex and Adventure trips
  G(RW_DEX, 15, FLOORS, 0), G(RW_DEX, 50, FLOORS, 1), G(RW_DEX, 120, FLOORS, 2), G(RW_DEX, 175, FLOORS, 3),
  G(RW_DEX, 225, FLOORS, 4), G(RW_TRIPS, 2, FLOORS, 5), G(RW_TRIPS, 8, FLOORS, 6), G(RW_TRIPS, 25, FLOORS, 7),
  G(RW_DEX, 275, FLOORS, 8), G(RW_TRIPS, 50, FLOORS, 9),
  // cozy pieces: everyday care -- the streak, trips, the dex, eggs
  G(RW_STREAK, 2, COZY, 0), G(RW_TRIPS, 4, COZY, 1), G(RW_DEX, 20, COZY, 2), G(RW_STREAK, 4, COZY, 3),
  G(RW_HATCHED, 6, COZY, 4), G(RW_TRIPS, 6, COZY, 5), G(RW_DEX, 30, COZY, 6), G(RW_STREAK, 6, COZY, 7),
  G(RW_DEX, 70, COZY, 8), G(RW_HATCHED, 14, COZY, 9), G(RW_TRIPS, 12, COZY, 10), G(RW_STREAK, 12, COZY, 11),
  G(RW_STREAK, 18, COZY, 12), G(RW_DEX, 90, COZY, 13), G(RW_TRIPS, 18, COZY, 14), G(RW_HATCHED, 18, COZY, 15),
  G(RW_STREAK, 25, COZY, 16), G(RW_DEX, 140, COZY, 17), G(RW_HATCHED, 22, COZY, 18), G(RW_DEX, 160, COZY, 19),
  G(RW_STREAK, 35, COZY, 20), G(RW_TRIPS, 35, COZY, 21), G(RW_HATCHED, 35, COZY, 22), G(RW_STREAK, 50, COZY, 23),
  G(RW_STREAK, 90, COZY, 24),
  // fantasy pieces: battles -- the first region's gyms, champion and rematch, medals, the Tower, the weekly
  G(RW_BADGES, 2, FANTASY, 0), G(RW_BADGES, 3, FANTASY, 1), G(RW_MEDALS, 2, FANTASY, 2), G(RW_BADGES, 6, FANTASY, 3),
  G(RW_CHAMP, 0, FANTASY, 4), G(RW_MEDALS, 5, FANTASY, 5), G(RW_TOWER, 9, FANTASY, 6), G(RW_MEDALS, 7, FANTASY, 7),
  G(RW_WEEKLY, 6, FANTASY, 8), G(RW_TOWER, 15, FANTASY, 9), G(RW_REMATCH, 0, FANTASY, 10), G(RW_MEDALS, 12, FANTASY, 11),
  G(RW_TOWER, 35, FANTASY, 12), G(RW_MEDALS, 18, FANTASY, 13), G(RW_WEEKLY, 15, FANTASY, 14), G(RW_TOWER, 60, FANTASY, 15),
  G(RW_MEDALS, 25, FANTASY, 16), G(RW_TOWER, 90, FANTASY, 17),
  // the Pokemon world's own things: the dex, trips, eggs, the streak, the Tower, champions
  G(RW_DEX, 5, POKE, 0), G(RW_DEX, 35, POKE, 1), G(RW_HATCHED, 3, POKE, 2), G(RW_TRIPS, 3, POKE, 3),
  G(RW_WEEKLY, 3, POKE, 4), G(RW_TRIPS, 7, POKE, 5), G(RW_STREAK, 8, POKE, 6), G(RW_HATCHED, 8, POKE, 7),
  G(RW_TRIPS, 9, POKE, 8), G(RW_TOWER, 11, POKE, 9), G(RW_MEDALS, 9, POKE, 10), G(RW_STREAK, 15, POKE, 11),
  G(RW_TRIPS, 14, POKE, 12), G(RW_DEX, 45, POKE, 13), G(RW_TRIPS, 10, POKE, 14), G(RW_STREAK, 20, POKE, 15),
  G(RW_DEX, 85, POKE, 16), G(RW_DEX, 110, POKE, 17), G(RW_TRIPS, 22, POKE, 18), G(RW_TOWER, 22, POKE, 19),
  G(RW_TRIPS, 28, POKE, 20), G(RW_DEX, 130, POKE, 21), { RW_CHAMP, 1, 0, FURN_GROUP_POKE[22] },
  G(RW_DEX, 300, POKE, 23), G(RW_TOWER, 45, POKE, 24), G(RW_TRIPS, 45, POKE, 25), { RW_CHAMP, 2, 0, FURN_GROUP_POKE[26] },
};
#undef RG
#undef G
#define ROOM_REWARDS (sizeof(ROOM_REWARD) / sizeof(ROOM_REWARD[0]))
static_assert(ROOM_REWARDS <= 255, "roomRewardCount is a byte");
static uint8_t s_paid[(ROOM_REWARDS + 7) / 8];

uint8_t roomRewardCount() { return (uint8_t)ROOM_REWARDS; }
bool roomRewardPaid(uint8_t i) { return i < ROOM_REWARDS && (s_paid[i / 8] >> (i % 8)) & 1; }
uint16_t roomRewardEntry(uint8_t i) { return i < ROOM_REWARDS ? ROOM_REWARD[i].entry : FURN_NONE; }
uint8_t roomRewardSrc(uint8_t i) { return i < ROOM_REWARDS ? ROOM_REWARD[i].src : 0xFF; }   // fork: the Mart's

// Where the player stands against a row: the count it is measured in, and the
// count it needs. A yes/no row (a champion, a rematch) is 0 or 1 of 1.
static void progress(const RoomReward &r, uint16_t *have, uint16_t *need) {
  *have = 0; *need = r.b;
  if (r.src == RW_START) { *have = *need = 1; return; }
  if (!s_pet) return;
  const Pet &p = *s_pet;
  switch (r.src) {
    case RW_BADGES: {   // the gyms' badges only, not the Elite Four's
      for (uint8_t i = 0; i < TRAINER_GYMS; i++) *have += p.hasBadge(r.a, i, false) || p.hasBadge(r.a, i, true);
      break;
    }
    case RW_CHAMP:   // b = 0: on either difficulty; 1: on HARD
      *have = p.hasBadge(r.a, TRAINER_COUNT - 1, true) || (!r.b && p.hasBadge(r.a, TRAINER_COUNT - 1, false));
      *need = 1;
      break;
    case RW_STREAK: *have = p.bestStreak; break;
    case RW_TOWER: *have = towerBest(); break;
    case RW_WEEKLY: *have = challengeWins(); break;
    case RW_REMATCH: *have = rematchMask(r.a) != 0; *need = 1; break;
    case RW_MEDALS: *have = p.totalMedals; break;
    case RW_DEX: *have = p.dexCountIn(DEXV_COMPLETE, false, 1, DEX_COUNT); break;
    case RW_TRIPS: *have = p.advTrips; break;
    case RW_HATCHED: *have = p.dexCountIn(DEXV_HATCHED, false, 1, DEX_COUNT); break;
  }
}
static bool earned(const RoomReward &r) {
  if (r.src == RW_START) return true;
  if (!s_pet) return false;
  uint16_t have, need;
  progress(r, &have, &need);
  return have >= need;
}

bool roomHow(uint16_t entry, RoomHow *how) {
  if (furnIsTwin(entry)) {   // fork: a pack piece comes with its original: that one's way
    for (uint16_t i = 0; i < FURN_TWINS; i++)
      if (FURN_TWIN[i].twin == entry && roomHow(FURN_TWIN[i].orig, how)) return true;
    return false;
  }
  for (uint8_t i = 0; i < ROOM_REWARDS; i++) {
    const RoomReward &r = ROOM_REWARD[i];
    if (r.entry != entry || roomRewardPaid(i)) continue;
    if (how) {
      how->src = r.src;
      how->region = r.a;
      how->hard = r.src == RW_CHAMP && r.b;
      progress(r, &how->have, &how->need);
      if (how->have > how->need) how->have = how->need;
    }
    return true;
  }
  for (uint8_t s = 0; s < roomThemeCount(); s++) {   // fork: a themed set's piece: found on that place's trips
    const uint16_t *t;
    const uint8_t tn = roomThemePieces(s, &t);
    for (uint8_t i = 0; i < tn; i++) {
      if (t[i] != entry) continue;
      if (how) { how->src = RW_FOUND; how->region = roomThemeSite(s); how->hard = false; how->have = 0; how->need = 1; }
      return true;
    }
  }
  return false;
}

// The starter room, furnished: the first time there is furniture to own and
// nothing has been placed yet.
static void furnishStarter() {
  s_room.wall = FURN_CREAM_STRIPE_WALL;
  s_room.trim = FURN_OAK_PANEL_TRIM;
  s_room.floor = FURN_PINE_PLANK_FLOOR;
  roomPlace(FURN_PINK_WINDOW, 3, 0);
  roomPlace(FURN_OAK_DESK, 5, 1);
  roomPlace(FURN_OAK_CHAIR, 2, 1);
  roomPlace(FURN_RED_POTTED_PLANT, 1, 2);
  roomPlace(FURN_BLUE_PLAIN_RUG, 3, 3);
  roomPlace(FURN_PINK_CUSHION, 6, 4);
  saveRoom();
}

uint8_t roomCheckRewards(uint16_t *last) {
  const bool first = !roomRewardPaid(0);
  uint8_t n = 0, paid = 0;   // fork: n counts what the banner tells of (a hidden piece is paid quietly)
  for (uint8_t i = 0; i < ROOM_REWARDS; i++) {
    if (roomRewardPaid(i) || !earned(ROOM_REWARD[i])) continue;
    s_paid[i / 8] |= (uint8_t)(1 << (i % 8));
    const uint16_t v = (uint16_t)s_count[ROOM_REWARD[i].entry] + 1;
    s_count[ROOM_REWARD[i].entry] = v > 99 ? 99 : (uint8_t)v;
    paid++;
    if (furnHidden(ROOM_REWARD[i].entry)) continue;
    if (last) *last = ROOM_REWARD[i].entry;
    n++;
  }
  if (paid) {
    s_rev++;
    if (s_opened) {
      // the paid bits first: a reset between the two loses a piece rather
      // than paying it twice
      s_prefs.putBytes("furnRw", s_paid, sizeof(s_paid));
      saveCounts();
    }
    if (first && s_room.n == 0) furnishStarter();
  }
  return n;
}

// ---------- load ----------
bool roomBindPet(const Pet *p) { s_pet = p; return p != nullptr; }

static void bareRoom() {
  s_room = Room();
  s_room.wall = FURN_CREAM_STRIPE_WALL;
  s_room.trim = FURN_OAK_PANEL_TRIM;
  s_room.floor = FURN_PINE_PLANK_FLOOR;
}

// Never trust a stored room: each piece is re-placed by the rules, and one
// that does not fit (or is not owned) is dropped rather than kept half-legal.
static void loadRoom() {
  bareRoom();
  uint8_t b[ROOM_HDR + 4 * ROOM_MAX];
  const size_t len = s_prefs.getBytesLength("room");
  if (len < ROOM_HDR || len > sizeof(b)) return;
  s_prefs.getBytes("room", b, len);
  if (b[0] != ROOM_SAVE_VER) return;
  const uint16_t ap[3] = { (uint16_t)(b[1] | (b[2] << 8)), (uint16_t)(b[3] | (b[4] << 8)), (uint16_t)(b[5] | (b[6] << 8)) };
  for (uint16_t e : ap) roomApply(e);   // refuses what is not owned, or not that layer
  const uint8_t n = (uint8_t)((len - ROOM_HDR) / 4);
  for (uint8_t i = 0; i < n && i < b[7] && i < ROOM_MAX; i++) {
    const uint16_t kind = (uint16_t)(b[ROOM_HDR + 4 * i] | (b[ROOM_HDR + 4 * i + 1] << 8));
    s_loading = true;
    roomPlace(kind, b[ROOM_HDR + 4 * i + 2], b[ROOM_HDR + 4 * i + 3]);
    s_loading = false;
  }
}

void dollsMigrate(Pet &pet, const Party &party) {
  if (pet.dollsKnown) return;
  auto credit = [&](const PartyMon &m) {
    if (!m.empty() && m.farewellDone() && m.originKind() == ORIGIN_EGG) pet.earnDollLine(m.dex);
  };
  for (const PartyMon &m : party.slots) credit(m);
  for (const PartyMon &m : party.box) credit(m);
  if (pet.farewellDone && pet.hatchedLine()) pet.earnDollLine(pet.speciesId);
  Preferences p;
  if (p.begin("tamapoke", true)) {
    uint8_t b[ROOM_HDR + 4 * ROOM_MAX];
    const size_t len = p.getBytesLength("room");
    if (len >= ROOM_HDR && len <= sizeof(b) && p.getBytes("room", b, len) == len && b[0] == ROOM_SAVE_VER) {
      const uint8_t n = (uint8_t)((len - ROOM_HDR) / 4);
      for (uint8_t i = 0; i < n && i < b[7] && i < ROOM_MAX; i++) {
        const uint16_t kind = (uint16_t)(b[ROOM_HDR + 4 * i] | (b[ROOM_HDR + 4 * i + 1] << 8));
        if (furnIsDoll(kind) && furnValid(kind)) pet.grantDoll(furnDollDex(kind));
      }
    }
    p.end();
  }
  pet.saveDolls();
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
  memset(s_pin, 0, sizeof(s_pin));
  len = s_prefs.getBytesLength("roomPin");
  if (len) s_prefs.getBytes("roomPin", s_pin, len < sizeof(s_pin) ? len : sizeof(s_pin));
  // loading re-places through the rules, which save: keep that from writing
  // a half-built room back
  s_opened = false;
  loadRoom();
  s_opened = true;
  s_rev++;
}

void roomClearAll() {
  bareRoom();
  memset(s_count, 0, sizeof(s_count));
  memset(s_paid, 0, sizeof(s_paid));
  memset(s_pin, 0, sizeof(s_pin));
  s_rev++;
  if (s_opened) {
    s_prefs.remove("roomPin");
    s_prefs.remove("room");
    s_prefs.remove("furn");
    s_prefs.remove("furnRw");
  }
}

// ---------- the party in the room ----------

uint32_t partyPrint(const PartyMon &m) {
  if (m.empty()) return 0;
  // what a creature keeps all its life: its IVs, shininess, where it came
  // from and its nickname (an evolution changes its species, not these)
  uint32_t h = 2166136261u;
  auto mix = [&](uint8_t b) { h = (h ^ b) * 16777619u; };
  mix(m.ivAtk); mix(m.ivDef); mix(m.ivSpe); mix(m.ivHp); mix(m.shiny); mix(m.originKind());
  for (size_t i = 0; i < sizeof(m.nick) && m.nick[i]; i++) mix((uint8_t)m.nick[i]);
  return h ? h : 1;
}

static void savePins() {
  if (s_opened) s_prefs.putBytes("roomPin", s_pin, sizeof(s_pin));
}
bool roomPinned(uint32_t print) {
  if (!print) return false;
  for (uint32_t p : s_pin) if (p == print) return true;
  return false;
}
bool roomTogglePin(uint32_t print) {
  if (!print) return false;
  for (uint32_t &p : s_pin) if (p == print) { p = 0; savePins(); s_rev++; return true; }
  for (uint32_t &p : s_pin) if (!p) { p = print; savePins(); s_rev++; return true; }
  return false;
}

uint8_t roomGuests(const PartyMon *slots, uint8_t n, uint32_t day, uint8_t out[ROOM_GUESTS]) {
  uint8_t k = 0;
  bool taken[PARTY_SLOTS] = {};
  if (n > PARTY_SLOTS) n = PARTY_SLOTS;
  for (uint32_t p : s_pin)   // the pinned, in pin order
    for (uint8_t i = 0; i < n && p && k < ROOM_GUESTS; i++)
      if (!taken[i] && partyPrint(slots[i]) == p) { out[k++] = i; taken[i] = true; break; }
  // the rest of the party, drawn for the day
  uint8_t pool[PARTY_SLOTS], m = 0;
  for (uint8_t i = 0; i < n; i++) if (!taken[i] && !slots[i].empty()) pool[m++] = i;
  uint32_t x = day * 2654435761u + 0x9E3779B9u;
  while (k < ROOM_GUESTS && m) {
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    const uint8_t j = (uint8_t)(x % m);
    out[k++] = pool[j];
    pool[j] = pool[--m];
  }
  return k;
}

// fork: a friend's room, shown read-only. While one is set, room() IS that room, so the
// screen draws it with everything it already knows; every edit still works on the
// player's own (s_room), and the screen does not offer them while visiting.
static const Room *s_visit = nullptr;
const Room &room() { return s_visit ? *s_visit : s_room; }
uint32_t roomRevision() { return s_rev; }
void roomVisitSet(const Room *r) { s_visit = r; s_rev++; }
bool roomVisiting() { return s_visit != nullptr; }
const Room &roomOwn() { return s_room; }

// A room as it goes over the air: wall, trim, floor (2 bytes each), the piece count,
// then 4 bytes a piece (kind, x, y) -- ROOM_HDR + 4n, the saved form without its version.
size_t roomToBytes(const Room &r, uint8_t *out) {
  out[0] = (uint8_t)r.wall; out[1] = (uint8_t)(r.wall >> 8);
  out[2] = (uint8_t)r.trim; out[3] = (uint8_t)(r.trim >> 8);
  out[4] = (uint8_t)r.floor; out[5] = (uint8_t)(r.floor >> 8);
  out[6] = r.n;
  for (uint8_t i = 0; i < r.n; i++) {
    out[7 + 4 * i] = (uint8_t)r.item[i].kind;
    out[8 + 4 * i] = (uint8_t)(r.item[i].kind >> 8);
    out[9 + 4 * i] = r.item[i].x;
    out[10 + 4 * i] = r.item[i].y;
  }
  return 7 + 4 * (size_t)r.n;
}
// Everything off the air is untrusted: a piece that is not a real catalogue entry, or is
// off the room, is dropped (never kept half-legal); the wallpaper, trim and floor must be
// the right layer. Overlaps are the sender's business -- it is only drawn.
bool roomFromBytes(const uint8_t *b, size_t len, Room *out) {
  if (len < 7) return false;
  Room r;
  const uint16_t ap[3] = { (uint16_t)(b[0] | (b[1] << 8)), (uint16_t)(b[2] | (b[3] << 8)), (uint16_t)(b[4] | (b[5] << 8)) };
  const uint8_t want[3] = { FL_PAPER, FL_TRIM, FL_GROUND };
  uint16_t *dst[3] = { &r.wall, &r.trim, &r.floor };
  for (int i = 0; i < 3; i++) {
    if (!furnValid(ap[i]) || furnIsDoll(ap[i]) || furnLayer(ap[i]) != want[i]) return false;
    *dst[i] = ap[i];
  }
  const uint8_t n = b[6];
  if (n > ROOM_MAX || len < 7 + 4 * (size_t)n) return false;
  for (uint8_t i = 0; i < n; i++) {
    const uint16_t kind = (uint16_t)(b[7 + 4 * i] | (b[8 + 4 * i] << 8));
    const uint8_t x = b[9 + 4 * i], y = b[10 + 4 * i];
    if (!furnValid(kind) || furnApplied(kind) || x >= ROOM_W || !(y < ROOM_H || y == ROOM_TRIM_ROW)) continue;
    if (y != ROOM_TRIM_ROW && (int)x + furnW(kind) > ROOM_W) continue;
    r.item[r.n++] = RoomItem{ kind, x, y };
  }
  *out = r;
  return true;
}
