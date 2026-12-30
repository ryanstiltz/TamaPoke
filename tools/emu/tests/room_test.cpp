// The trainer's room (fork), as LOGIC: room.cpp against the real Pet and tower.
// The round room's usable tiles, placement rules (layers, desks, the wall row,
// the cap, what you own), wallpaper / trim / floor, moving
// a desk with what stands on it, the save surviving a reload and refusing what
// no longer fits, and the furniture rewards: paid once, and paid to an old save
// for what it has already done.
#include "Arduino.h"
#include "Preferences.h"
#include "pet.h"
#include "party.h"
#include "inventory.h"
#include "tower.h"
#include "challenge.h"
#include "room.h"
#include "roomart.h"
#include <cstdio>
#include <cstring>
#include <vector>
#ifndef TAMA_NATIVE_TEST
uint32_t g_seed = 11; FakeSerial Serial; FakeESP ESP; FakeWire Wire;
volatile int g_touchX = 0, g_touchY = 0; volatile bool g_touchDown = false; bool wasPressed = false;
uint32_t millis() { return 0; }
void FakeESP::restart() { exit(0); }
int FakeSerial::available() { return 0; } String FakeSerial::readStringUntil(char) { return String(""); }
void sfxPlay(uint8_t) {}
#endif

static int bad = 0;
static void ck(bool ok, const char *w) { printf("%s  %s\n", ok ? "PASS" : "FAIL", w); if (!ok) bad++; }

// Everything back in the box, the starter paper, trim and floor up.
static void emptyRoom() { for (int i = room().n - 1; i >= 0; i--) roomStore(i); }

int main() {
  Pet p; p.begin();
  towerBindPet(&p); towerBegin(); towerClearAll();
  challengeBegin(); challengeClearAll();
  roomBindPet(&p); roomBegin(); roomClearAll();

  // ---- the art is the SD card's (fork): its file, checked
  {
    uint8_t f[ROOM_ART_HDR + 40];
    auto make = [&](uint32_t n) {
      memcpy(f, "TPRA", 4);
      const uint16_t v = ROOM_ART_VERSION, z = 0;
      memcpy(f + 4, &v, 2); memcpy(f + 6, &z, 2); memcpy(f + 8, &n, 4);
      for (uint32_t i = 0; i < n; i++) f[ROOM_ART_HDR + i] = (uint8_t)(i * 37 + 5);
      const uint32_t c = crc32Update(0, f + ROOM_ART_HDR, n);
      memcpy(f + 12, &c, 4);
      return c;
    };
    const uint32_t c = make(40);
    ck(roomArtCheck(f, sizeof f, 40, c) == RA_READY, "a file of the art wanted: ready");
    ck(roomArtCheck(f, sizeof f, 40, c ^ 1) == RA_OLD && roomArtCheck(f, sizeof f, 41, c) == RA_OLD,
       "a good file of another build's art: out of date, not drawn");
    f[ROOM_ART_HDR + 7] ^= 0x10;
    ck(roomArtCheck(f, sizeof f, 40, c) == RA_BAD, "a damaged one: bad");
    make(40);
    ck(roomArtCheck(f, sizeof f - 1, 40, c) == RA_BAD, "a short one: bad");
    f[0] = 'X';
    ck(roomArtCheck(f, sizeof f, 40, c) == RA_BAD && roomArtCheck(nullptr, 0, 40, c) == RA_BAD, "not one at all: bad");
    // the card's own copy, tools/sdcard/room/furniture.bin, is this build's
    FILE *fp = fopen(SPRITE_DIR "/../room/furniture.bin", "rb");
    std::vector<uint8_t> card;
    if (fp) { int ch; while ((ch = fgetc(fp)) != EOF) card.push_back((uint8_t)ch); fclose(fp); }
    ck(roomArtCheck(card.data(), card.size(), FURN_ART_BYTES, FURN_ART_CRC) == RA_READY,
       "tools/sdcard/room/furniture.bin is this build's art (run tools/gen_room_art.py if not)");
    uint8_t *mine = (uint8_t *)malloc(card.size());
    if (mine) memcpy(mine, card.data(), card.size());
    ck(roomArtAdopt(mine, card.size()) == RA_READY && roomArtReady(), "adopted: there is art to draw");
    uint8_t *junk = (uint8_t *)malloc(8);
    memcpy(junk, "TPRAjunk", 8);
    ck(roomArtAdopt(junk, 8) == RA_BAD && roomArtReady() && gRoomArtState == RA_READY,
       "a bad copy later never takes away the good one");
    roomArtForget();
    ck(!roomArtReady() && gRoomArtState == RA_MISSING, "forgotten: nothing to draw");
  }

  // ---- decor packs (fork): the art split by theme, one file each
  {
    ck(FURN_DECORS >= 2 && !strcmp(FURN_DECOR[0].name, "CORE") && FURN_DECOR[0].bytes == FURN_ART_BYTES && FURN_DECOR[0].crc == FURN_ART_CRC,
       "pack 0 is Core, and FURN_ART_* mean Core's file");
    bool ok = true;
    for (uint8_t t = 0; t < roomThemeCount(); t++) {
      const uint16_t *pc;
      const uint8_t n = roomThemePieces(t, &pc);
      const uint8_t d = furnDecor(pc[0]);
      if (!d) ok = false;
      for (uint8_t i = 0; i < n; i++) if (furnDecor(pc[i]) != d) ok = false;
      for (uint8_t u = 0; u < t; u++) { const uint16_t *q; roomThemePieces(u, &q); if (furnDecor(q[0]) == d) ok = false; }
    }
    ck(ok, "each themed set is one pack, and no two sets share one");
    uint16_t inThemes = 0, inPacks = 0;
    for (uint8_t t = 0; t < roomThemeCount(); t++) inThemes += roomThemePieces(t, nullptr);
    for (uint16_t k = 0; k < FURN_COUNT; k++) inPacks += FURN_ENTRY_DECOR[k] != 0;
    // the catalogue is append-only: a save names a piece by its number. v5.4.0 shipped 314 of them, the
    // twins at 285; later themed sets come after, never before (gen_room_art.py LATE_GROUPS)
    ck(FURN_OAK_WRITING_DESK == 285 && FURN_BLUE_SKIS == 284 && FURN_NAVY_STARRY_WALL == 314 && FURN_STEEL_SCOUT_DRONE == 343,
       "the pieces shipped before keep their numbers; the wizard den and the neon alley come after them");
    ck(inThemes == inPacks, "a piece is in a theme pack exactly when it is in a themed set (everything else is Core's)");
    for (uint8_t d = 0; d < FURN_DECORS; d++) {
      char fn[256];
      snprintf(fn, sizeof fn, SPRITE_DIR "/../room/%s", FURN_DECOR[d].file);
      FILE *fp = fopen(fn, "rb");
      std::vector<uint8_t> f;
      if (fp) { int ch; while ((ch = fgetc(fp)) != EOF) f.push_back((uint8_t)ch); fclose(fp); }
      char w[96];
      snprintf(w, sizeof w, "%s is this build's art for pack %u (run tools/gen_room_art.py if not)", FURN_DECOR[d].file, d);
      ck(roomArtCheck(f.data(), f.size(), FURN_DECOR[d].bytes, FURN_DECOR[d].crc, d) == RA_READY, w);
      if (d) {
        ck(roomArtCheck(f.data(), f.size(), FURN_DECOR[d].bytes, FURN_DECOR[d].crc, 0) == RA_BAD,
           "a theme's file offered as Core is refused (not Core's)");
        uint8_t *mine = (uint8_t *)malloc(f.size());
        memcpy(mine, f.data(), f.size());
        ck(roomDecorAdopt(d, mine, f.size()) == RA_READY && roomDecorReady(d) && decorOn(d), "adopted: that theme is on the card");
        roomDecorForget(d);
        ck(!roomDecorReady(d) && !decorOn(d) && gDecorState[d] == RA_MISSING, "forgotten: it is off the card");
        ck(!roomPacksStale() && roomPackWanted(FURN_DECOR[d].file), "a pack that is simply absent is not 'out of date', but is offered over the air");
        ck(roomPackFits(FURN_DECOR[d].file, f.data(), f.size()) && !roomPackFits(FURN_DECOR[d].file, f.data(), f.size() - 1) &&
               !roomPackFits("decor-nope.bin", f.data(), f.size()) && !roomPackFits(FURN_DECOR[d == 1 ? 2 : 1].file, f.data(), f.size()),
           "a download fits only as the pack it is, whole, for this build");
        if (d == 1) {   // a good file, but of another build (what an older card still holds)
          uint8_t *old = (uint8_t *)malloc(f.size());
          memcpy(old, f.data(), f.size());
          old[ROOM_ART_HDR + 3] ^= 0x01;
          const uint32_t c2 = crc32Update(0, old + ROOM_ART_HDR, f.size() - ROOM_ART_HDR);
          memcpy(old + 12, &c2, 4);   // well formed, but not this build's bytes
          ck(roomDecorAdopt(d, old, f.size()) == RA_OLD && !decorOn(d) && roomPacksStale() && roomPackWanted(FURN_DECOR[d].file) &&
                 roomPackWanted(FURN_DECOR[2].file),
             "an older build's pack: not drawn, and the room can say it is out of date");
          roomDecorForget(d);
          ck(!roomPacksStale(), "and the notice goes with it");
          uint8_t *good = (uint8_t *)malloc(f.size());
          memcpy(good, f.data(), f.size());
          ck(roomDecorAdopt(d, good, f.size()) == RA_READY && !roomPackWanted(FURN_DECOR[d].file), "a pack that is ready is not offered");
          roomDecorForget(d);
        }
      }
    }
    // a theme off the card: nothing of it is offered, found or drawn, and nothing owned is lost
    const uint16_t sea = FURN_RED_BEACH_UMBRELLA, base = FURN_OAK_DESK;
    const uint8_t seaPack = furnDecor(sea);
    gDecorHave = 0xFF;
    ck(seaPack != 0 && furnListed(sea) && furnDecorOn(sea), "with its file, a theme's piece is offered");
    furnGive(sea, 2);
    gDecorHave = (uint8_t)~(1u << seaPack);   // as a card that never had it
    ck(!furnListed(sea) && !furnDecorOn(sea) && furnListed(base), "without it, not offered; Core's still is");
    ck(furnOwned(sea) == 2, "what the player owns is kept");
    bool leaked = false;
    for (uint32_t roll = 0; roll < 600; roll++) {
      const uint16_t k = roomTripPiece(0, roll);   // the coast: its seaside set is the one off the card
      if (k != FURN_NONE && furnDecor(k) == seaPack) leaked = true;
    }
    ck(!leaked, "a trip never finds a piece of a pack that is off the card");
    ck(roomTripPiece(0, 5) != FURN_NONE, "and still brings something home");
    gDecorHave = 0xFF;
    bool back = false;
    for (uint32_t roll = 0; roll < 600; roll++) { const uint16_t k = roomTripPiece(0, roll); if (k != FURN_NONE && furnDecor(k) == seaPack) back = true; }
    ck(back, "with the file back, the set is found again");
    ck(furnListed(sea) && furnOwned(sea) == 2, "and what was owned is there");
  }

  // ---- the catalogue is sane
  {
    bool ok = true;
    for (uint16_t k = 0; k < FURN_COUNT; k++) {
      const FurnEntry &e = FURN_ENTRY[k];
      if (e.shape >= FURN_SHAPES || e.colour >= FURN_COLOURS) { ok = false; continue; }
      const FurnShape &s = FURN_SHAPE[e.shape];
      if (s.w < 1 || s.w > 3 || s.h < 1 || s.h > 2) ok = false;
      if (s.layer == FL_SMALL && (s.w != 1 || s.h != 1)) ok = false;
      if (s.layer == FL_WALL && s.h != 1) ok = false;
      if (s.decor >= FURN_DECORS || (uint32_t)s.art + (uint32_t)s.ah * ((s.aw + 1) / 2) > FURN_DECOR[s.decor].bytes) ok = false;   // in ITS pack's file
      if (s.decor != 0 && s.decor != FURN_ENTRY_DECOR[k]) ok = false;   // a theme's picture is only for that theme; the rest is Core's
      if (s.flags & FURN_HIDDEN) ok = false;   // the doll stand is never in the catalogue
    }
    ck(ok, "every catalogue entry names a real shape and colour, and its art is in bounds");
    ok = true;
    for (uint16_t a = 0; a < FURN_COUNT; a++)
      for (uint16_t b = a + 1; b < FURN_COUNT; b++)
        if (FURN_ENTRY[a].shape == FURN_ENTRY[b].shape && FURN_ENTRY[a].colour == FURN_ENTRY[b].colour) ok = false;
    ck(ok, "no piece is in the catalogue twice");
    char buf[40];
    ck(!strcmp(furnName(FURN_RED_STAR_CUSHION, buf, sizeof buf), "RED STAR CUSHION"), "names read colour then shape");
    ck(!strcmp(furnName(FURN_DOLL | 25, buf, sizeof buf), "PIKACHU DOLL"), "a doll is named for its species");
    ck(!furnValid(FURN_COUNT) && !furnValid(FURN_DOLL) && !furnValid(FURN_DOLL | (DEX_COUNT + 1)) && !furnValid(FURN_NONE),
       "no kind past the catalogue, and no doll of species 0 or past the dex");
    bool real = true;
    for (uint8_t i = 0; i < roomRewardCount(); i++)
      if (roomRewardEntry(i) >= FURN_COUNT) real = false;
    ck(real, "every reward pays a real catalogue entry");
    bool every = true;
    for (uint16_t k = 0; k < FURN_COUNT; k++) {
      bool paid = false;
      for (uint8_t i = 0; i < roomRewardCount(); i++) if (roomRewardEntry(i) == k) paid = true;
      for (uint8_t s = 0; s < roomThemeCount(); s++) {   // or a themed set's, found on trips
        const uint16_t *t;
        const uint8_t tn = roomThemePieces(s, &t);
        for (uint8_t i = 0; i < tn; i++) if (t[i] == k) paid = true;
      }
      for (uint16_t i = 0; i < FURN_TWINS; i++) if (FURN_TWIN[i].twin == k) paid = true;   // fork: comes with its original
      if (!paid) { every = false; printf("      %s is never won\n", furnName(k, buf, sizeof buf)); }
    }
    ck(every, "every catalogue entry is some reward, or a themed set's piece found on trips");
    ck(furnSurface(FURN_OAK_DESK) && furnLift(FURN_OAK_DESK) > 0 && !furnSurface(FURN_OAK_CHAIR), "a desk is a surface, a chair is not");
    ck(furnApplied(FURN_CREAM_STRIPE_WALL) && furnApplied(FURN_OAK_PANEL_TRIM) && furnApplied(FURN_PINE_PLANK_FLOOR)
       && !furnApplied(FURN_PINK_WINDOW) && !furnApplied(FURN_DOLL | 25), "wallpaper, trim and floor are applied; a window is placed");
  }

  // ---- the round room: only the tiles inside the glass take furniture
  {
    int floor = 0, wall = 0;
    for (int y = 0; y < ROOM_H; y++) for (int x = 0; x < ROOM_W; x++) if (roomUsable(x, y)) (y ? floor : wall)++;
    ck(floor == 39 && wall == 5, "39 floor tiles and 5 on the wall");
    ck(!roomUsable(0, 1) && roomUsable(0, 2) && !roomUsable(0, 4) && !roomUsable(8, 5) && roomUsable(4, 5),
       "the corners are behind the glass's curve");
    ck(!roomUsable(1, 0) && roomUsable(2, 0) && roomUsable(6, 0) && !roomUsable(7, 0), "and the wall's ends");
    ck(!roomUsable(-1, 2) && !roomUsable(ROOM_W, 2) && !roomUsable(3, ROOM_H), "and nothing off the room");
  }

  // ---- the starter room
  ck(furnOwned(FURN_OAK_DESK) == 0 && room().n == 0, "a new player owns nothing yet");
  uint16_t last = FURN_NONE;
  const uint8_t got = roomCheckRewards(&last);
  ck(got == 9, "the first check pays the starter room (desk, chair, plant, cushion, rug, window, wall, trim, floor)");
  ck(furnOwned(FURN_OAK_DESK) == 1 && furnOwned(FURN_BLUE_PLAIN_RUG) == 1, "and they are owned");
  ck(room().n == 6 && furnFree(FURN_OAK_DESK) == 0 && furnFree(FURN_PINK_WINDOW) == 0, "and furnished: all six pieces are out");
  ck(room().wall == FURN_CREAM_STRIPE_WALL && room().trim == FURN_OAK_PANEL_TRIM && room().floor == FURN_PINE_PLANK_FLOOR,
     "papered, trimmed and floored");
  ck(roomCheckRewards() == 0, "a second check pays nothing again");
  const uint32_t rev = roomRevision();
  emptyRoom();
  ck(room().n == 0 && furnFree(FURN_OAK_DESK) == 1, "everything goes back in the box");
  ck(roomRevision() != rev, "and the room's revision moves (the screen redraws)");

  // ---- placement
  ck(roomPlace(FURN_OAK_CHAIR, 3, 0) == RF_OUT, "a chair cannot go on the wall row");
  ck(roomPlace(FURN_OAK_CHAIR, ROOM_W, 3) == RF_OUT, "nor off the room");
  ck(roomPlace(FURN_OAK_CHAIR, 0, 1) == RF_OUT, "nor behind the glass's curve");
  ck(roomPlace(FURN_OAK_DESK, 7, 1) == RF_OUT, "a 2-wide desk must fit whole inside the glass");
  ck(roomPlace(FURN_BLUE_PLAIN_RUG, 2, 3) == RF_OK, "a rug on the floor");
  ck(roomPlace(FURN_BLUE_PLAIN_RUG, 5, 3) == RF_NONE_LEFT, "you own one rug, so only one goes down");
  furnGive(FURN_BLUE_PLAIN_RUG);
  ck(furnOwned(FURN_BLUE_PLAIN_RUG) == 2 && furnFree(FURN_BLUE_PLAIN_RUG) == 1, "duplicates stack");
  ck(roomPlace(FURN_BLUE_PLAIN_RUG, 2, 3) == RF_OVERLAP, "rugs do not overlap rugs");
  ck(roomPlace(FURN_OAK_CHAIR, 2, 3) == RF_OK, "furniture stands on a rug");
  ck(roomPlace(FURN_OAK_DESK, 2, 3) == RF_OVERLAP, "but not on other furniture");
  ck(roomPlace(FURN_OAK_DESK, 5, 2) == RF_OK, "a desk");
  ck(roomPlace(FURN_PINK_CUSHION, 2, 3) == RF_OVERLAP, "a cushion cannot sit on a chair");
  ck(roomPlace(FURN_PINK_CUSHION, 6, 2) == RF_OK, "but it can sit on a desk");
  ck(roomItemAt(6, 2) >= 0 && room().item[roomItemAt(6, 2)].kind == FURN_PINK_CUSHION,
     "the piece at the desk's tile is the cushion on it");
  ck(roomItemAt(2, 3) >= 0 && room().item[roomItemAt(2, 3)].kind == FURN_OAK_CHAIR, "and the chair over the rug");
  ck(roomItemAt(3, 3) >= 0 && room().item[roomItemAt(3, 3)].kind == FURN_BLUE_PLAIN_RUG, "and the rug where nothing stands on it");
  ck(roomItemAt(4, 5) < 0, "and nothing on a bare tile");

  // fork (2026-12-28): stacking -- where a desk or table still has room on top
  {
    const int desk = roomItemAt(5, 2) >= 0 && room().item[roomItemAt(5, 2)].kind == FURN_OAK_DESK ? roomItemAt(5, 2) : -1;
    ck(desk >= 0, "(the desk is at 5,2)");
    ck(roomSurfaceAt(5, 2) == desk && roomSurfaceAt(6, 2) == desk, "the desk is the surface under both its tiles, with or without a cushion");
    ck(roomSurfaceAt(2, 3) < 0 && roomSurfaceAt(4, 5) < 0 && roomSurfaceAt(3, 3) < 0, "a chair, a rug and a bare tile are no surface");
    ck(roomSpotFree(5, 2) && !roomSpotFree(6, 2), "the desk's bare tile is a free spot; the one under the cushion is not");
    ck(!roomSpotFree(2, 3) && !roomSpotFree(4, 5), "and no spot is free where there is no surface");
    ck(roomFreeSpots(desk) == 1, "one free spot on the desk");
    ck(roomFreeSpots(roomItemAt(2, 3)) == 0 && roomFreeSpots(-1) == 0 && roomFreeSpots(room().n) == 0, "none on a chair, or on nothing");
    ck(furnStackable(FURN_PINK_CUSHION) && furnStackable(FURN_DOLL | 25) && !furnStackable(FURN_OAK_DESK) &&
       !furnStackable(FURN_OAK_CHAIR) && !furnStackable(FURN_BLUE_PLAIN_RUG) && !furnStackable(FURN_PINK_WINDOW),
       "cushions and dolls stack; a desk, a chair, a rug and a window do not");
    furnGive(FURN_STONE_BONSAI, 2);
    ck(roomPlace(FURN_STONE_BONSAI, 5, 2) == RF_OK && roomFreeSpots(desk) == 0 && !roomSpotFree(5, 2),
       "a bonsai on the other tile fills the desk");
    ck(roomPlace(FURN_STONE_BONSAI, 5, 2) == RF_OVERLAP, "and a second has nowhere on it");
    ck(roomStore(room().n - 1) && roomFreeSpots(desk) == 1 && roomSpotFree(5, 2), "put away, the spot is free again");
    ck(roomMove(desk, 5, 3) == RF_OK && roomSpotFree(5, 3) == true && roomSpotFree(6, 3) == false && roomFreeSpots(desk) == 1,
       "a desk moved takes its spots with it (and its cushion)");
    ck(roomMove(desk, 5, 2) == RF_OK, "and back");
  }

  // the wall row
  ck(roomPlace(FURN_PINK_WINDOW, 4, 3) == RF_OUT, "a window cannot go on the floor");
  ck(roomPlace(FURN_PINK_WINDOW, 1, 0) == RF_OUT, "nor on the wall behind the curve");
  int sx, sy;
  ck(roomSnap(FURN_PINK_WINDOW, 4, 3, &sx, &sy) && sx == 4 && sy == 0, "a window tapped on the floor snaps up to the wall");
  ck(roomPlace(FURN_PINK_WINDOW, 4, 0) == RF_OK, "on the wall");
  furnGive(FURN_GOLD_PAINTING);
  ck(roomPlace(FURN_GOLD_PAINTING, 3, 0) == RF_OVERLAP, "a 2-wide painting cannot hang over the window");
  ck(roomPlace(FURN_GOLD_PAINTING, 5, 0) == RF_OK, "but beside it");
  ck(roomSnap(FURN_RED_BIG_RUG, ROOM_W - 1, ROOM_H - 1, &sx, &sy) && sx == ROOM_W - 3 && sy == ROOM_H - 2,
     "a 3x2 tapped at the corner snaps back inside");
  ck(roomSnap(FURN_OAK_CHAIR, 2, 0, &sx, &sy) && sy == 1, "a chair tapped on the wall comes down to the floor");

  // dolls (fork): a farewell earns them, the whole evolution line; being in
  // the dex no longer does
  memset(p.dexDoll, 0, sizeof(p.dexDoll));
  Pet::setBit(p.dexReg, 25);
  ck(furnOwned(FURN_DOLL | 25) == 0 && roomPlace(FURN_DOLL | 25, 4, 5) == RF_NONE_LEFT,
     "a species in the dex is not a doll any more");
  ck(p.earnDollLine(25) == 3 && p.hasDoll(172) && p.hasDoll(25) && p.hasDoll(26),
     "a PIKACHU's farewell gives PICHU, PIKACHU and RAICHU");
  ck(p.earnDollLine(26) == 0, "a second farewell in the same line, nothing new");
  ck(p.earnDollLine(4) == 3 && p.hasDoll(5) && p.hasDoll(6),
     "a CHARMANDER kept from evolving still gives the line ahead of it");
  ck(p.earnDollLine(134) == 2 && p.hasDoll(133) && !p.hasDoll(135) && !p.hasDoll(700),
     "a VAPOREON gives EEVEE and itself, not its sibling branches");
  ck(p.earnDollLine(133) == EEVEE_EVO_COUNT - 1, "an EEVEE that never evolved, every branch it could have taken");
  ck(furnOwned(FURN_DOLL | 25) == 1, "an earned doll is owned");
  ck(roomPlace(FURN_DOLL | 25, 4, 5) == RF_OK, "a doll on the floor");
  ck(roomPlace(FURN_DOLL | 25, 5, 5) == RF_NONE_LEFT, "one doll of each species");

  // ---- moving a desk carries what stands on it
  {
    int desk = -1;
    for (int i = 0; i < room().n; i++) if (room().item[i].kind == FURN_OAK_DESK) desk = i;
    ck(roomMove(desk, 1, 3) == RF_OVERLAP, "a desk cannot move onto the chair");
    ck(roomMove(desk, 0, 1) == RF_OUT, "a desk cannot move behind the glass's curve");
    ck(roomMove(desk, 6, 4) == RF_OK, "a desk moves");
    const int c = roomItemAt(7, 4);
    ck(c >= 0 && room().item[c].kind == FURN_PINK_CUSHION, "and the cushion on it goes too");
    ck(roomItemAt(6, 2) < 0, "leaving nothing behind");
    ck(roomMove(desk, 6, 4) == RF_OK, "moving onto its own old place is fine");
    const uint8_t before = room().n;
    ck(roomStore(desk) && room().n == before - 2, "putting a desk away takes what stands on it");
    ck(furnFree(FURN_OAK_DESK) == 1 && furnFree(FURN_PINK_CUSHION) == 1, "both back in the box");
  }

  // ---- wallpaper, trim and floor
  ck(!roomApply(FURN_ROSE_FLORAL_WALL), "no wallpaper you do not own");
  furnGive(FURN_ROSE_FLORAL_WALL);
  ck(roomApply(FURN_ROSE_FLORAL_WALL) && room().wall == FURN_ROSE_FLORAL_WALL, "an owned wallpaper goes up");
  furnGive(FURN_SKY_TILE_TRIM); furnGive(FURN_ROSE_CARPET_FLOOR);
  ck(roomApply(FURN_SKY_TILE_TRIM) && roomApply(FURN_ROSE_CARPET_FLOOR) && room().trim == FURN_SKY_TILE_TRIM
     && room().floor == FURN_ROSE_CARPET_FLOOR && room().wall == FURN_ROSE_FLORAL_WALL, "each to its own layer");
  ck(!roomApply(FURN_OAK_CHAIR) && !roomApply(FURN_DOLL | 25), "a chair is not a wallpaper");
  ck(roomPlace(FURN_ROSE_FLORAL_WALL, 2, 0) == RF_INVALID, "wallpaper is applied, not placed");
  ck(furnPlaced(FURN_ROSE_FLORAL_WALL) == 1 && furnPlaced(FURN_CREAM_STRIPE_WALL) == 0, "the paper up counts as placed");

  // ---- the cap
  ck(ROOM_MAX > 24 && ROOM_MAX <= 64, "fork (2026-12-28): the room holds more than it used to, within the edit masks");
  {
    furnGive(FURN_RED_POTTED_PLANT, 40);
    for (int y = 1; y < ROOM_H; y++)
      for (int x = 0; x < ROOM_W; x++) roomPlace(FURN_RED_POTTED_PLANT, x, y);
    ck(room().n == ROOM_MAX, "the room fills to ROOM_MAX");
    int fx = -1, fy = -1;
    for (int y = 1; y < ROOM_H && fx < 0; y++) for (int x = 0; x < ROOM_W; x++) if (roomUsable(x, y) && roomItemAt(x, y) < 0) { fx = x; fy = y; break; }
    ck(fx >= 0 && roomCanPlace(FURN_RED_POTTED_PLANT, fx, fy) == RF_FULL, "and then says it is full");
  }

  // ---- the save
  roomCheckRewards();   // Pikachu, registered above, was an egg: the care row's first piece
  {
    Room before = room();
    roomBegin();   // re-read NVS
    bool same = room().n == before.n && room().wall == before.wall && room().trim == before.trim && room().floor == before.floor;
    for (int i = 0; same && i < before.n; i++)
      same = room().item[i].kind == before.item[i].kind && room().item[i].x == before.item[i].x && room().item[i].y == before.item[i].y;
    ck(same, "the room survives a reload");
    ck(furnOwned(FURN_BLUE_PLAIN_RUG) == 2 && furnOwned(FURN_RED_POTTED_PLANT) == 41, "and so do the counts");
    ck(roomCheckRewards() == 0, "and what was paid stays paid");

    // a stored room that no longer adds up: two chairs on one tile, one owned;
    // a chair behind the glass; a floor stored as the wallpaper
    Preferences pr; pr.begin("tamapoke", false);
    const uint8_t blob[] = { 1, (uint8_t)FURN_ROSE_FLORAL_WALL, 0, (uint8_t)FURN_OAK_PANEL_TRIM, 0, (uint8_t)FURN_ROSE_FLORAL_WALL, 0, 4,
                             (uint8_t)FURN_OAK_CHAIR, 0, 0, 1,
                             (uint8_t)FURN_OAK_CHAIR, 0, 2, 2,
                             (uint8_t)FURN_OAK_CHAIR, 0, 2, 2,
                             (uint8_t)FURN_OAK_CHAIR, 0, 3, 3 };
    pr.putBytes("room", blob, sizeof blob);
    roomBegin();
    ck(room().n == 1 && room().item[0].x == 2, "a stored room is re-placed by the rules: off-glass, overlapping and unowned pieces dropped");
    ck(room().wall == FURN_ROSE_FLORAL_WALL && room().floor == FURN_PINE_PLANK_FLOOR, "and a wallpaper stored as the floor is refused");
    // a short counts blob, from a build with fewer catalogue entries
    const uint8_t few[3] = { 2, 5, 0 };
    pr.putBytes("furn", few, sizeof few);
    pr.remove("room");
    roomBegin();
    ck(furnOwned(0) == 2 && furnOwned(1) == 5 && furnOwned(FURN_BLUE_PLAIN_RUG) == 0, "a short counts blob reads into the front");
    ck(room().n == 0 && room().wall == FURN_CREAM_STRIPE_WALL, "no room stored: a bare one");
    pr.end();
  }

  // ---- rewards for what an old save has already done
  roomClearAll();
  p.winBadge(2, 0, false);
  p.winBadge(2, 1, false); p.winBadge(2, 2, false); p.winBadge(2, 3, true);
  for (int i = 8; i < 12; i++) p.winBadge(3, i, false);   // the Elite Four alone: no gym badge
  p.bestStreak = 15;
  p.totalMedals = 6;
  roomCheckRewards();
  ck(room().n == 6, "an old save's first check furnishes the starter room too");
  ck(furnOwned(FURN_GREEN_STAR_CUSHION) == 1, "region 2's first badge: its cushion");
  ck(furnOwned(FURN_GREEN_ARMCHAIR) == 1, "four badges on either difficulty: its armchair");
  ck(furnOwned(FURN_GREEN_SOFA) == 0, "not eight yet: no sofa");
  ck(furnOwned(FURN_BLUE_STAR_CUSHION) == 0, "the Elite Four are not gym badges");
  ck(furnOwned(FURN_PINK_FLOWERS) == 1 && furnOwned(FURN_ROSE_FLORAL_WALL) == 1 && furnOwned(FURN_YELLOW_FLOOR_LAMP) == 0,
     "the best care streak of 15: the rows up to 14");
  ck(furnOwned(FURN_BLUE_STAR_POSTER) == 1 && furnOwned(FURN_GOLD_PAINTING) == 1 && furnOwned(FURN_BLUE_DOUBLE_WINDOW) == 0,
     "six medals: the rows up to six");
  ck(furnOwned(FURN_PEACH_PAINT_WALL) == 1 && furnOwned(FURN_SAGE_PAINT_WALL) == 1 && furnOwned(FURN_LILAC_HARLEQUIN_WALL) == 0,
     "the later wall paints: the streak's (5 and 10 days, not 45)");
  ck(furnOwned(FURN_PEACH_SPONGE_WALL) == 1 && furnOwned(FURN_SKY_CLOUD_WALL) == 1 && furnOwned(FURN_MINT_PAINT_WALL) == 0,
     "and the medals' (1 and 4, not 8)");
  ck(furnOwned(FURN_STEEL_BOLT_METAL_POSTER) == 0 && furnOwned(FURN_OAK_CHEVRON_FLOOR) == 0, "no Tower, no dex yet: no metal posters, no new floors");
  ck(furnOwned(FURN_OAK_ROCKING_CHAIR) == 1 && furnOwned(FURN_GREEN_LEAF_PAD) == 1 && furnOwned(FURN_NAVY_MOON_PILLOW) == 1 &&
     furnOwned(FURN_PINK_BUNTING) == 0, "cozy pieces: the streak's up to 12 days, not 18");
  ck(furnOwned(FURN_RED_MUSHROOM_CUSHION) == 1 && furnOwned(FURN_TEAL_GLOW_MUSHROOMS) == 1 && furnOwned(FURN_PURPLE_RUNE_PAD) == 0,
     "fantasy pieces: medals 2 and 5, not 7");
  ck(furnOwned(FURN_RED_MUSHROOM_STOOL) == 0 && furnOwned(FURN_MAROON_THRONE) == 0, "no Kanto badges: no mushroom stool, no throne");
  ck(furnOwned(FURN_STONE_GAME_CONSOLE) == 1 && furnOwned(FURN_RED_BALL_CLOCK) == 1 && furnOwned(FURN_RED_BALL_LAMP) == 0,
     "Pokemon pieces: the streak's 8 and 15, not 20");
  ck(FURN_SHAPE[FS_GREAT_BALL_CUSHION].seat == FURN_SEAT_SIT && FURN_SHAPE[FS_MASTER_BALL_CUSHION].seat == FURN_SEAT_SIT,
     "the ball cushions are seats");
  ck(roomRewardCount() > 200, "the reward table still fits its byte");
  {
    bool seats = FURN_SHAPE[FS_BENCH].sx2 && FURN_SHAPE[FS_THRONE].seat == FURN_SEAT_SIT && FURN_SHAPE[FS_RUNE_PAD].seat == FURN_SEAT_SIT;
    ck(seats, "the new chairs and pads are seats (the bench two)");
    ck(furnLayer(FURN_CREAM_HANGING_PLANT) == FL_WALL && furnCat(FURN_CREAM_HANGING_PLANT) == FC_PLANT, "the hanging plant: a plant, hung on the wall");
  }
  ck(furnOwned(FURN_GREEN_TENT) == 0 && furnOwned(FURN_GOLD_TROPHY) == 0, "no champion yet: no tent, no trophy");
  ck((furnOwned(FURN_WHITE_SMALL_TABLE) == 1) == (p.dexCountIn(DEXV_HATCHED, false, 1, DEX_COUNT) >= 1),
     "a species raised from an egg: the care row's first piece");
  p.winBadge(2, TRAINER_COUNT - 1, true);
  p.winBadge(4, TRAINER_COUNT - 1, true);
  roomCheckRewards();
  ck(furnOwned(FURN_GREEN_TENT) == 1, "a champion on HARD pays the region's tent too");
  ck(furnOwned(FURN_GOLD_TROPHY) == 2, "and a gold trophy each: they stack");
  ck(roomCheckRewards() == 0 && furnOwned(FURN_GOLD_TROPHY) == 2, "and never twice");
  roomBegin();
  ck(roomCheckRewards() == 0, "not even after a reload");
  ck(room().n == 6, "and the furnished room was saved");
  {
    TowerReward r; towerStartRun(1); towerWin(&r);
    ck(roomCheckRewards() == 1 && furnOwned(FURN_RED_BALL_CUSHION) == 1, "the Tower's first floor: a ball cushion");
  }

  // ---- how to win what you do not have yet (the picker's collection)
  {
    RoomHow h;
    ck(!roomHow(FURN_OAK_DESK, &h), "a starter piece has nothing left to win");
    ck(roomHow(FURN_GREEN_SOFA, &h) && h.src == RW_BADGES && h.region == 2 && h.have == 4 && h.need == 8,
       "the green sofa: region 2's badges, 4 of 8");
    ck(roomHow(FURN_YELLOW_FLOOR_LAMP, &h) && h.src == RW_STREAK && h.have == 15 && h.need == 21,
       "the floor lamp: the best care streak, 15 of 21 days");
    ck(roomHow(FURN_GOLD_TROPHY, &h) && h.src == RW_CHAMP && h.hard && h.region == 0,
       "a gold trophy: the next champion on HARD not yet beaten (regions 2 and 4 are)");
    ck(roomHow(FURN_STEEL_BOLT_METAL_POSTER, &h) && h.src == RW_TOWER && h.have == 1 && h.need == 2,
       "a metal poster: the Tower's best streak, 1 of 2");
    ck(roomHow(FURN_STONE_GYM_STATUE, &h) && h.src == RW_CHAMP && h.region == 1, "the gym statue: the second region's champion");
    ck(roomHow(FURN_MAROON_THRONE, &h) && h.src == RW_CHAMP && h.region == 0 && !h.hard, "the throne: the first region's champion");
    ck(roomHow(FURN_STEEL_METAL_FLOOR, &h) && h.src == RW_DEX && h.need == 225, "the diamond plate: 225 species");
    ck(roomHow(FURN_BLUE_PENNANT, &h) && h.src == RW_REMATCH && h.region == 3 && h.have == 0 && h.need == 1,
       "a pennant: a rematch won in its region");
    ck(roomHow(FURN_MOSS_ROUND_DOOR, &h) && h.src == RW_FOUND && h.region == 1 && h.have == 0 && h.need == 1,
       "the round door: found on forest trips");
    ck(roomHow(FURN_BASALT_LAVA_FLOOR, &h) && h.src == RW_FOUND && h.region == 2, "the lava floor: the volcano's");
    ck(roomHow(FURN_PEARL_ARCH_WALL, &h) && h.src == RW_FOUND && h.region == 3, "the arch wall: the mountain's");
    bool all = true;
    for (uint16_t k = 0; k < FURN_COUNT; k++) if (!furnOwned(k) && !roomHow(k, nullptr)) all = false;
    ck(all, "everything you do not own says how to win it (or where it is found)");
  }

  // ---- the party in the room: pins, and the daily draw
  {
    PartyMon ms[PARTY_SLOTS];
    for (int i = 0; i < 4; i++) {
      ms[i].dex = (int16_t)(10 + i * 3); ms[i].ivAtk = (uint8_t)i; ms[i].ivHp = (uint8_t)(7 * i);
      snprintf(ms[i].nick, sizeof ms[i].nick, "MON%d", i);
    }
    ck(partyPrint(ms[0]) && partyPrint(ms[0]) != partyPrint(ms[1]), "every creature has a print of its own");
    PartyMon evolved = ms[0];
    evolved.dex = 11; evolved.level = 30;
    ck(partyPrint(evolved) == partyPrint(ms[0]), "and keeps it when it evolves and grows");
    ck(partyPrint(ms[5]) == 0, "an empty slot has none");
    uint8_t g[ROOM_GUESTS], g2[ROOM_GUESTS];
    ck(roomGuests(ms, PARTY_SLOTS, 100, g) == 2 && g[0] != g[1] && g[0] < 4 && g[1] < 4, "two guests a day, from the party");
    roomGuests(ms, PARTY_SLOTS, 100, g2);
    ck(g[0] == g2[0] && g[1] == g2[1], "the same two all day");
    int seen[4] = {}, changed = 0;
    for (uint32_t d = 0; d < 40; d++) {
      roomGuests(ms, PARTY_SLOTS, 200 + d, g);
      seen[g[0]]++; seen[g[1]]++;
      roomGuests(ms, PARTY_SLOTS, 201 + d, g2);
      changed += g[0] != g2[0] || g[1] != g2[1];
    }
    ck(seen[0] && seen[1] && seen[2] && seen[3], "over the days, everyone takes a turn");
    ck(changed > 20, "and the pair changes from day to day");
    ck(roomTogglePin(partyPrint(ms[3])) && roomPinned(partyPrint(ms[3])), "pin one");
    bool always = true;
    for (uint32_t d = 0; d < 20; d++) { roomGuests(ms, PARTY_SLOTS, 300 + d, g); always = always && g[0] == 3 && g[1] != 3; }
    ck(always, "a pinned one is there every day; the other place still rotates");
    ck(roomTogglePin(partyPrint(ms[1])), "pin a second");
    always = true;
    for (uint32_t d = 0; d < 20; d++) always = always && roomGuests(ms, PARTY_SLOTS, 400 + d, g) == 2 && g[0] == 3 && g[1] == 1;
    ck(always, "two pinned: the same two every day");
    ck(!roomTogglePin(partyPrint(ms[0])) && !roomPinned(partyPrint(ms[0])), "a third cannot be pinned");
    roomBegin();
    ck(roomPinned(partyPrint(ms[3])) && roomPinned(partyPrint(ms[1])), "pins survive a reload");
    PartyMon moved[PARTY_SLOTS];
    moved[0] = ms[1]; moved[4] = ms[3]; moved[2] = ms[2];
    ck(roomGuests(moved, PARTY_SLOTS, 7, g) == 2 && g[0] == 4 && g[1] == 0, "and follow the creature to another slot");
    PartyMon gone[PARTY_SLOTS];
    gone[0] = ms[3]; gone[1] = ms[0]; gone[2] = ms[2];
    ck(roomGuests(gone, PARTY_SLOTS, 7, g) == 2 && g[0] == 0 && (g[1] == 1 || g[1] == 2),
       "a pinned one out of the party leaves its place to the draw");
    PartyMon one[PARTY_SLOTS];
    one[2] = ms[2];
    ck(roomGuests(one, PARTY_SLOTS, 7, g) == 1 && g[0] == 2, "a party of one: one guest");
    PartyMon none[PARTY_SLOTS];
    ck(roomGuests(none, PARTY_SLOTS, 7, g) == 0, "no party: nobody visits");
    ck(roomTogglePin(partyPrint(ms[3])) && !roomPinned(partyPrint(ms[3])), "unpin");
    roomClearAll();
    ck(!roomPinned(partyPrint(ms[1])), "a game reset clears the pins");
  }

  // ---- dolls from before the rule (fork): credited once from the party and box
  {
    emptyRoom();
    memset(p.dexDoll, 0, sizeof(p.dexDoll)); p.saveDolls();
    ck(roomPlace(FURN_DOLL | 25, 4, 5) == RF_NONE_LEFT, "with no dolls earned there is nothing to place");
    p.grantDoll(25);
    ck(roomPlace(FURN_DOLL | 25, 4, 5) == RF_OK, "a doll standing in the room");
    Party q; q.begin();
    for (int i = 0; i < PARTY_SLOTS; i++) q.releaseAt(i);
    auto mon = [](int16_t dex, uint8_t flags, uint8_t sig) {
      PartyMon m; m.dex = dex; m.level = 90; m.stateVersion = 2; m.berryKnown = flags;
      m.origin = sig; m.originChk = (uint8_t)~sig; return m;
    };
    q.add(mon(6, PM_FAREWELL, ORIGIN_SIG_EGG));      // raised from an egg and said goodbye
    q.add(mon(94, PM_FAREWELL, ORIGIN_SIG_WILD));    // caught past the farewell level
    q.add(mon(66, 0, ORIGIN_SIG_EGG));               // never said goodbye
    q.boxAdd(mon(83, PM_FAREWELL, ORIGIN_SIG_EGG));  // a farewelled one in the box
    { Preferences x; x.begin("tamapoke", false); x.remove("dolls"); x.end(); }
    Pet r; r.begin();
    ck(!r.dollsKnown, "a save without the key is from before the rule");
    dollsMigrate(r, q);
    ck(r.hasDoll(4) && r.hasDoll(5) && r.hasDoll(6), "a farewelled CHARIZARD from an egg: its line");
    ck(r.hasDoll(83) && r.hasDoll(865), "the box counts too");
    ck(!r.hasDoll(92) && !r.hasDoll(93) && !r.hasDoll(94), "a wild catch flagged past the level never said goodbye");
    ck(!r.hasDoll(66) && !r.hasDoll(67), "nor did one that is still young");
    ck(r.hasDoll(25) && !r.hasDoll(26) && !r.hasDoll(172), "a doll already in the room is kept, that one alone");
    ck(r.dollsKnown, "and it is done");
    { Pet s; s.begin(); ck(s.dollsKnown && s.hasDoll(6) && s.hasDoll(25), "once: the result is saved"); }
    roomBindPet(&r); roomBegin();
    bool kept = false;
    for (int i = 0; i < room().n; i++) if (room().item[i].kind == (FURN_DOLL | 25)) kept = true;
    ck(kept, "so loading the room does not drop it");
    memset(r.dexDoll, 0, sizeof(r.dexDoll));
    dollsMigrate(r, q);
    ck(!r.hasDoll(6), "and a save that has the key is never credited again");
    roomBindPet(&p);
    for (int i = 0; i < PARTY_SLOTS; i++) q.releaseAt(i);
    for (uint16_t i = 0; i < BOX_SLOTS; i++) q.boxReleaseAt(i);
  }

  // ---- pack pictures (fork): the card's optional /room/packart.bin
  {
    // two pictures: a 3x2 one for an OAK CHAIR, and one for an entry no build knows
    const uint16_t chair = FURN_OAK_CHAIR;
    std::vector<uint8_t> f(ROOM_PACK_HDR + 2 * ROOM_PACK_REC + 4 + 2, 0);
    auto rec = [&](int i, uint16_t entry, uint8_t w, uint8_t h, int8_t dx, int8_t dy, uint8_t lift, uint32_t off) {
      uint8_t *r = &f[ROOM_PACK_HDR + i * ROOM_PACK_REC];
      memcpy(r, &entry, 2); r[2] = w; r[3] = h; r[4] = (uint8_t)dx; r[5] = (uint8_t)dy; r[6] = lift; r[7] = 255;
      const uint16_t pal1 = 0xF800; memcpy(r + 14, &pal1, 2);
      memcpy(r + 44, &off, 4);
    };
    rec(0, chair, 3, 2, -1, 2, 255, 2 * ROOM_PACK_REC);
    rec(1, 9999, 1, 1, 0, 0, 255, 2 * ROOM_PACK_REC);
    uint8_t *px = &f[ROOM_PACK_HDR + 2 * ROOM_PACK_REC];
    px[0] = 0x10; px[1] = 0x00; px[2] = 0x01; px[3] = 0x10;   // row 0: 1 0 (0); row 1: 0 1 (0)... padded rows
    auto seal = [&](std::vector<uint8_t> &b) {
      memcpy(b.data(), "TPRS", 4);
      const uint16_t v = ROOM_PACK_VERSION, n = 2;
      const uint32_t bytes = (uint32_t)(b.size() - ROOM_PACK_HDR);
      memcpy(&b[4], &v, 2); memcpy(&b[6], &n, 2); memcpy(&b[8], &bytes, 4);
      const uint32_t c = crc32Update(0, b.data() + ROOM_PACK_HDR, bytes);
      memcpy(&b[12], &c, 4);
    };
    seal(f);
    ck(roomPackCheck(f.data(), f.size()) == 2, "a pack file checks");
    std::vector<uint8_t> bad1 = f; bad1[ROOM_PACK_HDR + 100] ^= 1;
    ck(roomPackCheck(bad1.data(), bad1.size()) < 0, "a damaged one does not");
    ck(roomPackCheck(f.data(), f.size() - 1) < 0, "nor a short one");
    auto give = [&](const std::vector<uint8_t> &b) {
      uint8_t *m = (uint8_t *)malloc(b.size()); memcpy(m, b.data(), b.size()); return roomPackAdopt(m, b.size());
    };
    ck(give(bad1) == 0 && roomPackCount() == 0 && !roomSkin(chair), "taking a damaged one: nothing, ours");
    ck(give(f) == 1, "taken: the entry this build does not know is skipped");
    const RoomSkin *sk = roomSkin(chair);
    ck(sk && sk->w == 3 && sk->h == 2 && sk->dx == -1 && sk->dy == 2 && sk->pal[1] == 0xF800, "the chair has its picture");
    ck(!roomSkin(FURN_OAK_DESK), "and nothing else does");
    ck(furnLift(chair) == 0 && furnLift(FURN_OAK_DESK) > 0, "a lift of 255 keeps the shape's");
    // a bad file afterwards keeps the good one
    ck(give(bad1) == 0 && roomSkin(chair), "a bad file later leaves the good one");
    // a surface's own lift
    std::vector<uint8_t> g = f;
    rec(0, FURN_OAK_DESK, 3, 2, 0, 0, 9, 2 * ROOM_PACK_REC);
    g = f; seal(g);
    ck(give(g) == 1 && furnLift(FURN_OAK_DESK) == 9 && !roomSkin(chair), "a new file replaces the old; its lift counts");
    roomPackForget();
    ck(!roomSkin(FURN_OAK_DESK) && roomPackCount() == 0 && furnLift(FURN_OAK_DESK) != 9, "forgotten: ours again");
  }

  // ---- twins and hidden pieces (fork)
  {
    roomClearAll();
    const uint16_t twin = FURN_OAK_WRITING_DESK;
    ck(furnOwned(twin) == furnOwned(FURN_OAK_DESK), "the writing desk goes by the desk");
    furnGive(FURN_OAK_DESK);
    ck(furnOwned(twin) == furnOwned(FURN_OAK_DESK) && furnOwned(twin) > 0, "a desk: the writing desk too");
    ck(!furnListed(twin), "but the picker offers it only with its pack picture");
    std::vector<uint8_t> f(ROOM_PACK_HDR + ROOM_PACK_REC + 2, 0);
    uint8_t *r = &f[ROOM_PACK_HDR];
    memcpy(r, &twin, 2); r[2] = 2; r[3] = 2; r[6] = 255; r[7] = 255;
    const uint32_t off = ROOM_PACK_REC; memcpy(r + 44, &off, 4);
    memcpy(f.data(), "TPRS", 4);
    const uint16_t v = ROOM_PACK_VERSION, n = 1; const uint32_t bytes = (uint32_t)(f.size() - ROOM_PACK_HDR);
    memcpy(&f[4], &v, 2); memcpy(&f[6], &n, 2); memcpy(&f[8], &bytes, 4);
    const uint32_t c = crc32Update(0, f.data() + ROOM_PACK_HDR, bytes); memcpy(&f[12], &c, 4);
    uint8_t *m = (uint8_t *)malloc(f.size()); memcpy(m, f.data(), f.size());
    ck(roomPackAdopt(m, f.size()) == 1 && furnListed(twin), "with it, offered");
    emptyRoom();
    ck(roomPlace(twin, 3, 3) == RF_OK, "and it is placed like any piece");
    roomPackForget();
    // every colour of an armchair has its own twin
    furnGive(FURN_BLUE_ARMCHAIR);
    ck(furnOwned(FURN_BLUE_COZY_ARMCHAIR) > 0 && furnOwned(FURN_RED_COZY_ARMCHAIR) == furnOwned(FURN_RED_ARMCHAIR),
       "an armchair's twin goes by its own colour");
    ck(furnHidden(FURN_OAK_ORANGE_TREE) && furnHidden(FURN_BLUE_MUSHROOM_CUSHION) && furnHidden(FURN_OAK_PALM_TREE),
       "the three hidden pieces");
    ck(!furnHidden(FURN_RED_MUSHROOM_CUSHION) && furnListed(FURN_RED_MUSHROOM_CUSHION), "the red cushion stays");
    ck(!furnListed(FURN_OAK_ORANGE_TREE), "hidden: not in the picker");
  }

  // ---- the trim (fork): a second spot in each wall column, for short wall art
  {
    roomClearAll(); emptyRoom();
    furnGive(FURN_RED_POSTER, 3); furnGive(FURN_OAK_CLOCK, 2); furnGive(FURN_PINK_WINDOW, 2);
    furnGive(FURN_CREAM_HANGING_PLANT); furnGive(FURN_OAK_DESK);
    ck(furnTrimOk(FURN_RED_POSTER) && furnTrimOk(FURN_OAK_CLOCK), "a poster and a clock hang on the trim");
    ck(!furnTrimOk(FURN_PINK_WINDOW) && !furnTrimOk(FURN_YELLOW_ROUND_WINDOW), "a window never does, short or not");
    ck(!furnTrimOk(FURN_CREAM_HANGING_PLANT), "a hanging plant is too tall");
    ck(!furnTrimOk(FURN_OAK_DESK), "nor anything off the wall");
    ck(roomPlace(FURN_PINK_WINDOW, 3, 0) == RF_OK, "a window up high");
    ck(roomPlace(FURN_RED_POSTER, 3, ROOM_TRIM_ROW) == RF_OK, "and a poster under it, on the trim");
    ck(roomOnTrim(1) && !roomOnTrim(0), "which is the one on the trim");
    ck(roomPlace(FURN_OAK_CLOCK, 3, ROOM_TRIM_ROW) == RF_OVERLAP, "one to a trim spot");
    ck(roomPlace(FURN_PINK_WINDOW, 4, ROOM_TRIM_ROW) == RF_OUT, "a window on the trim: no");
    ck(roomPlace(FURN_CREAM_HANGING_PLANT, 4, ROOM_TRIM_ROW) == RF_OUT, "a tall one on the trim: no");
    ck(roomPlace(FURN_OAK_DESK, 4, ROOM_TRIM_ROW) == RF_OUT, "a desk on the trim: no");
    ck(roomPlace(FURN_RED_POSTER, 0, ROOM_TRIM_ROW) == RF_OUT, "the trim's spots are the wall's columns");
    ck(furnTrimDy(FURN_RED_POSTER) > 0, "it hangs lower than up high");
    int t, b;
    ck(furnWallRows(FURN_RED_POSTER, &t, &b) && b > t, "its picture's rows");
    const int top = ROOM_FLOOR_Y - FURN_TRIM_H - FURN_WALL_H + t + furnTrimDy(FURN_RED_POSTER);
    const int bot = top + (b - t);
    ck(bot < ROOM_FLOOR_Y && bot >= ROOM_FLOOR_Y - 3, "standing on the floor's line, inside the trim");
    ck(top >= ROOM_FLOOR_Y - 30, "reaching up no more than a little");
    int sx, sy;
    ck(roomSnap(FURN_OAK_CLOCK, 5, ROOM_TRIM_ROW, &sx, &sy) && sy == ROOM_TRIM_ROW, "a tap on the trim snaps there");
    ck(roomSnap(FURN_PINK_WINDOW, 5, ROOM_TRIM_ROW, &sx, &sy) && sy == 0, "a window, tapped there, goes up high");
    ck(roomSnap(FURN_OAK_DESK, 5, ROOM_TRIM_ROW, &sx, &sy) && sy == 1, "a desk, to the floor");
    ck(roomMove(1, 5, ROOM_TRIM_ROW) == RF_OK && room().item[1].x == 5, "moved along the trim");
    ck(roomMove(1, 5, 0) == RF_OK && !roomOnTrim(1), "and up onto the wall");
    ck(roomMove(1, 5, ROOM_TRIM_ROW) == RF_OK && roomOnTrim(1), "and back down");
    ck(roomPlace(FURN_RED_POSTER, 5, 0) == RF_OK, "a poster above a poster");
    ck(roomPlace(FURN_OAK_CLOCK, 6, ROOM_TRIM_ROW) == RF_OK, "a clock on the trim");
    const uint8_t n = room().n;
    roomBegin();   // re-read NVS
    int onTrim = 0;
    for (int i = 0; i < room().n; i++) onTrim += roomOnTrim(i);
    ck(room().n == n && onTrim == 2, "the trim's pieces load back where they were");
    ck(furnFree(FURN_RED_POSTER) == 1, "and count as placed");
    // a door: tall, but it stands on the floor's line
    emptyRoom();
    furnGive(FURN_MOSS_ROUND_DOOR);
    ck(furnTrimOk(FURN_MOSS_ROUND_DOOR), "a door goes on the trim, tall as it is");
    ck(roomPlace(FURN_MOSS_ROUND_DOOR, 3, 0) == RF_OK, "a door up high, as before");
    ck(roomMove(0, 3, ROOM_TRIM_ROW) == RF_OK && roomOnTrim(0), "moved down onto the trim");
    ck(furnWallRows(FURN_MOSS_ROUND_DOOR, &t, &b), "its rows");
    const int dtop = ROOM_FLOOR_Y - FURN_TRIM_H - FURN_WALL_H + t + furnTrimDy(FURN_MOSS_ROUND_DOOR);
    ck(dtop + (b - t) == ROOM_FLOOR_Y - 1, "its step on the floor's line");
    ck(dtop >= 0, "and its top still on the wall");
    ck(roomPlace(FURN_RED_POSTER, 3, 0) == RF_OVERLAP && roomPlace(FURN_RED_POSTER, 4, 0) == RF_OVERLAP,
       "nothing hangs over it, in either of its columns");
    ck(roomPlace(FURN_RED_POSTER, 5, 0) == RF_OK, "beside it, yes");
    int sx2, sy2;
    ck(roomSnap(FURN_MOSS_ROUND_DOOR, 2, ROOM_TRIM_ROW, &sx2, &sy2) && sy2 == ROOM_TRIM_ROW, "a tap on the trim snaps it there");
    roomClearAll();
  }

  printf(bad ? "room_test: %d FAILED\n" : "room_test: all passed\n", bad);
  return bad ? 1 : 0;
}
