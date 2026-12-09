// The trainer's room (fork), as LOGIC: room.cpp against the real Pet and tower.
// Placement rules (layers, desks, the wall row, the cap, what you own), moving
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
#include <cstdio>
#include <cstring>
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

int main() {
  Pet p; p.begin();
  towerBindPet(&p); towerBegin(); towerClearAll();
  challengeBegin(); challengeClearAll();
  roomBindPet(&p); roomBegin(); roomClearAll();

  // ---- the catalogue is sane
  {
    bool ok = true;
    for (uint16_t k = 0; k < FURN_COUNT; k++) {
      const FurnEntry &e = FURN_ENTRY[k];
      if (e.shape >= FURN_SHAPES || e.colour >= FURN_COLOURS) ok = false;
      const FurnShape &s = FURN_SHAPE[e.shape];
      if (s.w < 1 || s.w > 2 || s.h < 1 || s.h > 2) ok = false;
      if (s.layer == FL_SMALL && (s.w != 1 || s.h != 1)) ok = false;
      if (s.layer == FL_WALL && s.h != 1) ok = false;
      if (s.pattern == 0xFF && (uint32_t)s.art + 128u * s.w * s.h > sizeof(FURN_ART)) ok = false;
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
    bool unique = true;
    for (uint8_t i = 0; i < roomRewardCount(); i++)
      if (roomRewardEntry(i) >= FURN_COUNT) unique = false;
    ck(unique, "every reward pays a real catalogue entry");
  }

  // ---- the starter kit
  ck(furnOwned(FURN_BROWN_SMALL_DESK) == 0, "a new player owns nothing yet");
  uint16_t last = FURN_NONE;
  const uint8_t got = roomCheckRewards(&last);
  ck(got == 7, "the first check pays the starter kit (desk, chair, plant, cushion, mat, wall, floor)");
  ck(furnOwned(FURN_BROWN_SMALL_DESK) == 1 && furnOwned(FURN_BLUE_PLAIN_MAT) == 1, "and they are owned");
  ck(roomCheckRewards() == 0, "a second check pays nothing again");
  ck(room().wall == FURN_WHITE_PLAIN_WALL && room().floor == FURN_BROWN_WOOD_FLOOR, "the room starts papered and floored");

  // ---- placement
  ck(roomPlace(FURN_BROWN_CHAIR, 3, 0) == RF_OUT, "a chair cannot go on the wall row");
  ck(roomPlace(FURN_BROWN_CHAIR, ROOM_W, 3) == RF_OUT, "nor off the room");
  ck(roomPlace(FURN_BLUE_PLAIN_MAT, ROOM_W - 1, 3) == RF_OUT, "a 2x2 mat must fit whole");
  ck(roomPlace(FURN_BLUE_PLAIN_MAT, 2, 4) == RF_OK, "a mat on the floor");
  ck(roomPlace(FURN_BLUE_PLAIN_MAT, 5, 4) == RF_NONE_LEFT, "you own one mat, so only one goes down");
  furnGive(FURN_BLUE_PLAIN_MAT);
  ck(furnOwned(FURN_BLUE_PLAIN_MAT) == 2 && furnFree(FURN_BLUE_PLAIN_MAT) == 1, "duplicates stack");
  ck(roomPlace(FURN_BLUE_PLAIN_MAT, 3, 5) == RF_OVERLAP, "mats do not overlap mats");
  ck(roomPlace(FURN_BROWN_CHAIR, 3, 5) == RF_OK, "furniture stands on a mat");
  ck(roomPlace(FURN_BROWN_SMALL_DESK, 3, 5) == RF_OVERLAP, "but not on other furniture");
  ck(roomPlace(FURN_BROWN_SMALL_DESK, 6, 2) == RF_OK, "a desk");
  ck(roomPlace(FURN_RED_ROUND_CUSHION, 3, 5) == RF_OVERLAP, "a cushion cannot sit on a chair");
  ck(roomPlace(FURN_RED_ROUND_CUSHION, 6, 2) == RF_OK, "but it can sit on a desk");
  ck(roomItemAt(6, 2) >= 0 && room().item[roomItemAt(6, 2)].kind == FURN_RED_ROUND_CUSHION,
     "tapping the desk's tile means the cushion on it");
  ck(roomItemAt(3, 5) >= 0 && room().item[roomItemAt(3, 5)].kind == FURN_BROWN_CHAIR, "and the chair over the mat");
  ck(roomItemAt(2, 4) >= 0 && room().item[roomItemAt(2, 4)].kind == FURN_BLUE_PLAIN_MAT, "and the mat where nothing stands on it");
  ck(roomItemAt(0, 7) < 0, "and nothing on a bare tile");

  // posters: wall row only
  furnGive(FURN_RED_BALL_POSTER);
  ck(roomPlace(FURN_RED_BALL_POSTER, 4, 3) == RF_OUT, "a poster cannot go on the floor");
  int sx, sy;
  ck(roomSnap(FURN_RED_BALL_POSTER, 4, 3, &sx, &sy) && sx == 4 && sy == 0, "a poster tapped on the floor snaps up to the wall");
  ck(roomPlace(FURN_RED_BALL_POSTER, 4, 0) == RF_OK, "on the wall");
  ck(roomSnap(FURN_BLACK_BIG_DESK, ROOM_W - 1, ROOM_H - 1, &sx, &sy) && sx == ROOM_W - 2 && sy == ROOM_H - 2,
     "a 2x2 tapped at the corner snaps back inside");
  ck(roomSnap(FURN_BROWN_CHAIR, 2, 0, &sx, &sy) && sy == 1, "a chair tapped on the wall comes down to the floor");

  // dolls: one per species in the dex
  ck(roomPlace(FURN_DOLL | 25, 0, 7) == RF_NONE_LEFT, "no doll of a species you have not registered");
  p.dbgHatchAs(25, false);
  ck(furnOwned(FURN_DOLL | 25) == 1, "a registered species gives its doll");
  ck(roomPlace(FURN_DOLL | 25, 0, 7) == RF_OK, "a doll on the floor");
  ck(roomPlace(FURN_DOLL | 25, 1, 7) == RF_NONE_LEFT, "one doll of each species");

  // ---- moving a desk carries what stands on it
  {
    int desk = -1;
    for (int i = 0; i < room().n; i++) if (room().item[i].kind == FURN_BROWN_SMALL_DESK) desk = i;
    ck(roomMove(desk, 3, 5) == RF_OVERLAP, "a desk cannot move onto the chair");
    ck(roomMove(desk, 7, 6) == RF_OK, "a desk moves");
    const int c = roomItemAt(7, 6);
    ck(c >= 0 && room().item[c].kind == FURN_RED_ROUND_CUSHION, "and the cushion on it goes too");
    ck(roomItemAt(6, 2) < 0, "leaving nothing behind");
    ck(roomMove(desk, 7, 6) == RF_OK, "moving onto its own old place is fine");
    // putting the desk away puts the cushion away with it
    const uint8_t before = room().n;
    ck(roomStore(desk) && room().n == before - 2, "putting a desk away takes what stands on it");
    ck(furnFree(FURN_BROWN_SMALL_DESK) == 1 && furnFree(FURN_RED_ROUND_CUSHION) == 1, "both back in the box");
  }

  // ---- wallpaper and floor
  ck(!roomSetWall(FURN_YELLOW_STRIPE_WALL), "no wallpaper you do not own");
  furnGive(FURN_YELLOW_STRIPE_WALL);
  ck(roomSetWall(FURN_YELLOW_STRIPE_WALL) && room().wall == FURN_YELLOW_STRIPE_WALL, "an owned wallpaper goes up");
  ck(!roomSetWall(FURN_BROWN_CHAIR) && !roomSetFloor(FURN_YELLOW_STRIPE_WALL), "a chair is not a wallpaper, nor a wallpaper a floor");
  ck(roomPlace(FURN_YELLOW_STRIPE_WALL, 2, 0) == RF_INVALID, "wallpaper is applied, not placed");

  // ---- the cap
  {
    furnGive(FURN_RED_POTTED_PLANT, 40);
    int placed = room().n;
    for (int y = 1; y < ROOM_H && placed < ROOM_MAX; y++)
      for (int x = 0; x < ROOM_W && placed < ROOM_MAX; x++)
        if (roomPlace(FURN_RED_POTTED_PLANT, x, y) == RF_OK) placed++;
    ck(room().n == ROOM_MAX, "the room fills to ROOM_MAX");
    int x = 0, y = 1, freeTile = 0;
    for (y = 1; y < ROOM_H && !freeTile; y++) for (x = 0; x < ROOM_W; x++) if (roomItemAt(x, y) < 0) { freeTile = 1; break; }
    ck(freeTile && roomCanPlace(FURN_RED_POTTED_PLANT, x, y - 1) == RF_FULL, "and then says it is full");
  }

  // ---- the save
  {
    Room before = room();
    roomBegin();   // re-read NVS
    bool same = room().n == before.n && room().wall == before.wall && room().floor == before.floor;
    for (int i = 0; same && i < before.n; i++)
      same = room().item[i].kind == before.item[i].kind && room().item[i].x == before.item[i].x && room().item[i].y == before.item[i].y;
    ck(same, "the room survives a reload");
    ck(furnOwned(FURN_BLUE_PLAIN_MAT) == 2 && furnOwned(FURN_RED_POTTED_PLANT) == 41, "and so do the counts");
    ck(roomCheckRewards() == 0, "and what was paid stays paid");

    // a stored room that no longer adds up: two chairs on one tile, one chair owned
    Preferences pr; pr.begin("tamapoke", false);
    const uint8_t blob[] = { 1, (uint8_t)FURN_WHITE_PLAIN_WALL, 0, (uint8_t)FURN_BROWN_WOOD_FLOOR, 0, 3,
                             (uint8_t)FURN_BROWN_CHAIR, 0, 1, 1,
                             (uint8_t)FURN_BROWN_CHAIR, 0, 1, 1,
                             (uint8_t)FURN_BROWN_CHAIR, 0, 2, 2 };
    pr.putBytes("room", blob, sizeof blob);
    roomBegin();
    ck(room().n == 1 && room().item[0].x == 1, "a stored room is re-placed by the rules: the overlap and the unowned chair are dropped");
    // a short counts blob, from a build with fewer catalogue entries
    const uint8_t few[3] = { 2, 5, 0 };
    pr.putBytes("furn", few, sizeof few);
    pr.remove("room");
    roomBegin();
    ck(furnOwned(0) == 2 && furnOwned(1) == 5 && furnOwned(FURN_BLUE_PLAIN_MAT) == 0, "a short counts blob reads into the front");
    ck(room().n == 0 && room().wall == FURN_WHITE_PLAIN_WALL, "no room stored: an empty one");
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
  ck(furnOwned(FURN_GREEN_STAR_CUSHION) == 1, "region 2's first badge: its cushion");
  ck(furnOwned(FURN_GREEN_ARMCHAIR) == 1, "four badges on either difficulty: its armchair");
  ck(furnOwned(FURN_GREEN_LONG_DESK) == 0, "not eight yet: no long desk");
  ck(furnOwned(FURN_BLUE_STAR_CUSHION) == 0, "the Elite Four are not gym badges");
  ck(furnOwned(FURN_PINK_FLOWERS) == 1 && furnOwned(FURN_YELLOW_LAMP) == 1 && furnOwned(FURN_WHITE_BIG_PLANT) == 0,
     "the best care streak of 15: the rows up to 14");
  ck(furnOwned(FURN_BLUE_STAR_POSTER) == 1 && furnOwned(FURN_WHITE_FENCE) == 1 && furnOwned(FURN_WHITE_WINDOW) == 0,
     "six medals: the rows up to six");
  ck(furnOwned(FURN_GREEN_TENT) == 0 && furnOwned(FURN_GOLD_TROPHY) == 0, "no champion yet: no tent, no trophy");
  p.winBadge(2, TRAINER_COUNT - 1, true);
  p.winBadge(4, TRAINER_COUNT - 1, true);
  roomCheckRewards();
  ck(furnOwned(FURN_GREEN_TENT) == 1, "a champion on HARD pays the region's tent too");
  ck(furnOwned(FURN_GOLD_TROPHY) == 2, "and a gold trophy each: they stack");
  ck(roomCheckRewards() == 0 && furnOwned(FURN_GOLD_TROPHY) == 2, "and never twice");
  roomBegin();
  ck(roomCheckRewards() == 0, "not even after a reload");
  {
    // the Tower: first win
    TowerReward r; towerStartRun(1); towerWin(&r);
    ck(roomCheckRewards() == 1 && furnOwned(FURN_RED_BALL_CUSHION) == 1, "the Tower's first floor: a ball cushion");
  }

  printf(bad ? "room_test: %d FAILED\n" : "room_test: all passed\n", bad);
  return bad ? 1 : 0;
}
