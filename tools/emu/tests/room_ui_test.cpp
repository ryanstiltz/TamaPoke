// The trainer's room on screen (fork): real taps through the real sketch. It is
// its own stop, right of the pet, and fills the round screen. The creature and
// two of the party live in it (walking, sitting, sleeping; out on a trip, the
// creature is away); FRIENDS pins who stays. A tap on a creature is a pose,
// holding the room starts decorating; then a tap on a bare
// tile opens the picker, a pick places the piece (selected), a tap elsewhere
// moves it, a tap on a piece selects what is drawn there, PUT AWAY boxes it,
// wallpaper / trim / floor change from the picker, DONE (or a swipe down)
// stops. Every control is a 44 px target, the room's pixels hold the room's
// own colours, and every state renders (and flushes) without falling over.
#include "Arduino.h"
#include "Arduino_GFX_Library.h"
#include "Preferences.h"
#include "pet.h"
#include "party.h"
#include "room.h"
#include "roomart.h"
#include <cstdio>
#include <chrono>
#include <thread>
uint32_t g_seed = 12; FakeSerial Serial; FakeESP ESP; FakeWire Wire;
volatile int g_touchX = 0, g_touchY = 0; volatile bool g_touchDown = false;
void FakeESP::restart() { exit(0); }
int FakeSerial::available() { return 0; }
String FakeSerial::readStringUntil(char) { return String(""); }

void setup(); void loop(); void render();
void onTap(int16_t x, int16_t y);
bool roomHold(int16_t x, int16_t y);
void onSwipeV(int dir);
int uiGroupSections(); int uiGroupSection(); int uiTileIndex(); void uiTileGo(int i); void onSwipe(int dir);
int roomPieceAt(int16_t x, int16_t y);
int roomActorAt(int16_t x, int16_t y);
int roomActorCount();
bool roomActorInfo(int i, int *sx, int *sy, int *who, int *mode);
void roomActorsSimulate(uint32_t ms);
uint32_t advNow();
extern bool roomFriends;
extern Pet pet;
extern bool roomOpen, roomEdit, roomPick;
extern int8_t roomSel;
extern uint8_t roomPickCat; extern bool roomPickStack; extern int8_t roomPickTx, roomPickTy; uint8_t roomPickStep(uint8_t cat, int dir); int roomPieceAt(int16_t sx, int16_t sy);
extern const char *const SCREEN_NAME[];
uint8_t uiCurrentScreen();
// A real finger through loop(): down at (x, y) for ms, then up.
static void touchAt(int x, int y, int ms) {
  g_touchX = x; g_touchY = y; g_touchDown = true; emuFireInterrupt();
  for (int t = 0; t < ms; t += 20) { std::this_thread::sleep_for(std::chrono::milliseconds(20)); loop(); }
  g_touchDown = false; emuFireInterrupt();
  for (int i = 0; i < 3; i++) { std::this_thread::sleep_for(std::chrono::milliseconds(20)); loop(); }
}
extern Arduino_Canvas *gfx;

static int bad = 0;
static void ck(bool ok, const char *w) { printf("%s  %s\n", ok ? "PASS" : "FAIL", w); if (!ok) bad++; }

// the sketch's geometry: art at 2x; RM_*, RP_*
static int tileX(int x) { return (roomTileX(x) + FURN_TILE / 2) * 2; }
static int tileY(int y) { return y ? (roomTileY(y) + FURN_TILE / 2) * 2 : 30 * 2; }
static const int BTN_Y = 386, BTN_H = 44;
static const int GRID_X = 118, GRID_Y = 138, CELL = 74, GAP = 4, ROW_Y = 86, BOT_Y = 372;
static int cellX(int i) { return GRID_X + (i % 3) * (CELL + GAP) + CELL / 2; }
static int cellY(int i) { return GRID_Y + (i / 3) * (CELL + GAP) + CELL / 2; }
static int find(uint16_t kind) { for (int i = 0; i < room().n; i++) if (room().item[i].kind == kind) return i; return -1; }

int main() {
  setup();
  if (pet.awaitingStarter()) pet.chooseStarter(4);
  if (pet.isEgg()) pet.dbgHatchAs(4, false);
  roomClearAll();
  roomCheckRewards();   // the starter room, furnished

  uiTileGo(4);
  onSwipe(-1);   // from the pet, the next stop right
  render();
  ck(!strcmp(SCREEN_NAME[uiCurrentScreen()], "room"), "the room is a screen of its own");
  ck(uiTileIndex() == 5 && uiGroupSections() == 3 && uiGroupSection() == 0,
     "its own stop, right of the pet, shared with the Mart and the friends (fork)");
  {
    uint16_t *fb = gfx->getFramebuffer();
    // the far left of row 2, inside the glass but past the usable tiles, is still floor
    const uint16_t c = fb[(size_t)tileY(2) * 466 + 12];
    ck(c != 0 && c != 0xFFFF, "the room fills the circle out to the rim");
  }

  // the creature: a pose, not the editor
  ck(roomActorCount() == 1, "no party: the creature has the room to itself");
  {
    int sx, sy, who;
    roomActorInfo(0, &sx, &sy, &who, nullptr);
    ck(who == -1 && roomActorAt(sx, sy - 20) == 0, "it is where it is drawn");
    onTap(sx, sy - 20);
    ck(!roomEdit, "a tap on the creature is not a tap on the room");
  }
  onTap(tileX(7), tileY(5));
  ck(!roomEdit, "a tap on the room does not start decorating (it only says how)");
  touchAt(tileX(7), tileY(5), 150);
  ck(!roomEdit, "nor does a short press");
  touchAt(tileX(7), tileY(5), 700);
  ck(roomEdit && !roomPick, "holding the room starts decorating");
  ck(!roomPick && roomSel < 0, "and the lift after the hold does nothing more");
  render();

  // DONE: its whole height answers, then the room again
  onTap(233, BTN_Y + BTN_H - 2);
  ck(!roomEdit, "DONE, tapped at its bottom edge");
  roomHold(tileX(7), tileY(5));
  ck(roomEdit, "decorating again");
  onTap(233, BTN_Y + 2);
  ck(!roomEdit, "DONE, tapped at its top edge");
  roomHold(tileX(7), tileY(5));

  // a bare floor tile opens the picker; a tile behind the curve does nothing
  onTap(tileX(0), tileY(1));
  ck(!roomPick, "a tile behind the glass's curve opens nothing");
  onTap(tileX(7), tileY(5));
  ck(roomPick && roomPickCat == FC_DESK, "a bare floor tile opens the picker");
  render();
  onTap(233 - 115, ROW_Y + 22);
  ck(roomPickCat == FC_FLOOR, "< steps the category back (round to the last)");
  onTap(233 + 115, ROW_Y + 22);
  ck(roomPickCat == FC_DESK, "> steps it on");
  onSwipe(-1);
  ck(roomPick && roomOpen && roomPickCat == FC_CHAIR, "a sideways swipe in the picker steps the category, it does not leave");
  render();
  onTap(cellX(0), cellY(0));   // the oak chair: all out already
  ck(roomPick, "a piece with none left says so and keeps the picker open");
  furnGive(FURN_OAK_CHAIR);
  onTap(cellX(0), cellY(0));
  const int chair = room().n - 1;
  ck(!roomPick && room().item[chair].kind == FURN_OAK_CHAIR, "a pick places the piece");
  ck(room().item[chair].x == 7 && room().item[chair].y == 5, "where the tile was tapped");
  ck(roomSel == chair, "and selects it");
  render();

  // tap-to-move, tap-to-select
  onTap(tileX(7), tileY(3));
  ck(room().item[chair].x == 7 && room().item[chair].y == 3 && roomSel == chair, "with a piece selected, a tap elsewhere moves it");
  const int desk = find(FURN_OAK_DESK);
  onTap(tileX(5), tileY(1) + 8);
  ck(roomSel == desk, "a tap on a piece it cannot go onto selects that piece instead");
  onTap(tileX(5), tileY(1) + 8);
  // fork (2026-12-28): a free spot on the selected desk is a "+": it asks what to stand on it, not to let go
  ck(roomPick && roomPickStack && roomSel < 0 && roomPickTx == 5 && roomPickTy == 1,
     "tapping a free spot on the selected desk opens the picker for what can stand on it");
  render();
  onTap(233, BOT_Y + 22);
  ck(!roomPick && roomEdit, "CLOSE: still decorating");

  // fork (2026-12-28): the desk's free spots are "+" chips; a chip is the spot it marks, and the picker it opens
  // lists only what can stand on a desk
  {
    furnGive(FURN_STONE_BONSAI);
    const int deskI = find(FURN_OAK_DESK);
    ck(deskI >= 0 && roomSpotFree(5, 1) && roomFreeSpots(deskI) == 2, "(the desk has two free spots)");
    render();
    const int cx = (roomTileX(5) + FURN_TILE / 2) * 2, cy = (roomTileY(1) + FURN_TILE - furnLift(FURN_OAK_DESK) - 5) * 2;
    onTap(cx, cy - 20);   // the upper half of the chip, above the tile
    ck(roomSel == deskI && !roomPick, "a tap on the chip selects the desk (the chip is the spot, whichever tile its edge is on)");
    onTap(cx, cy);
    ck(roomPick && roomPickStack && roomPickTx == 5 && roomPickTy == 1, "a second tap on the chip opens the picker for that spot");
    render();
    const uint8_t cat = roomPickCat;
    ck(cat != FC_DESK && cat != FC_CHAIR, "it opens on a category with something that can stand on it, not the desk's own");
    onTap(233 + 115, ROW_Y + 22);
    ck(roomPickCat != cat && roomPickCat != FC_DESK && roomPickCat != FC_CHAIR && roomPickCat != FC_MAT,
       "> steps over the categories with nothing that stacks");
    onTap(233 - 115, ROW_Y + 22);
    ck(roomPickCat == cat, "and < comes back");
    render();
    onTap(cellX(0), cellY(0));
    const int b = room().n - 1;
    ck(!roomPick && furnStackable(room().item[b].kind) && room().item[b].x == 5 && room().item[b].y == 1 &&
       roomSurfaceAt(5, 1) == deskI && !roomSpotFree(5, 1) && roomFreeSpots(deskI) == 1,
       "a pick stands on that spot of the desk, and it is a stackable piece");
    ck(roomSel == b, "and is selected");
    ck(roomPickStack, "(the stack mode stays set until the next ordinary opening)");
    roomStore(b);
    roomSel = -1;
    render();
  }
  {
    // a tall plant's leaves reach up over the tile behind it: tapping them is the plant
    furnGive(FURN_WHITE_TALL_PLANT);
    ck(roomPlace(FURN_WHITE_TALL_PLANT, 2, 2) == RF_OK, "a tall plant in front of the chair");
    const int plant = room().n - 1;
    int hit = -1;
    for (int y = roomTileY(2) * 2 - 2; y > roomTileY(1) * 2 && hit < 0; y -= 2)
      if (roomPieceAt(tileX(2), y) == plant) hit = y;
    ck(hit >= 0, "what is drawn is what is tapped: the plant, above its own tile");
    onTap(tileX(5), tileY(1) + 8);
    roomSel = -1;
  }
  render();

  // a cushion onto the desk, then PUT AWAY the desk: both go back
  furnGive(FURN_PINK_HEART_CUSHION);
  ck(roomPlace(FURN_PINK_HEART_CUSHION, 6, 1) == RF_OK, "a cushion on the desk");
  const int cush = room().n - 1;
  render();
  onTap(tileX(6), tileY(1) - 36);   // on the desk top, raised
  ck(roomSel == cush, "tapping the cushion on the desk means the cushion");
  roomSel = (int8_t)desk;
  render();
  onTap(233 - 60, BTN_Y + BTN_H / 2);
  ck(find(FURN_OAK_DESK) < 0 && find(FURN_PINK_HEART_CUSHION) < 0 && roomSel < 0, "PUT AWAY boxes the desk and the cushion on it");

  // wallpaper, from the picker opened on the wall
  furnGive(FURN_ROSE_FLORAL_WALL);
  onTap(tileX(6), tileY(0));
  ck(roomPick && roomPickCat == FC_WALLART, "a bare wall tile opens the picker on wall art");
  render();   // wall art: none yet, says so
  onTap(233 + 115, ROW_Y + 22);
  ck(roomPickCat == FC_WINDOW, "> : windows");
  onTap(233 + 115, ROW_Y + 22);
  ck(roomPickCat == FC_WALLPAPER, "> : wallpaper");
  render();
  onTap(cellX(1), cellY(1));   // the second: the rose florals
  ck(!roomPick && room().wall == FURN_ROSE_FLORAL_WALL, "picking a wallpaper hangs it");
  render();

  // the picker's CLOSE, and the swipe down
  onTap(tileX(4), tileY(5));
  ck(roomPick, "picker open");
  onTap(233, BOT_Y + 22);
  ck(!roomPick && roomEdit, "CLOSE closes it, still decorating");
  onTap(tileX(4), tileY(5));
  onSwipeV(1);
  ck(!roomPick && roomEdit && roomOpen, "down closes the picker first");
  onSwipeV(1);
  ck(!roomEdit && roomOpen, "then stops decorating");
  onSwipeV(1);
  ck(!roomOpen && uiTileIndex() == 4, "then goes home");
  onSwipe(-1);
  ck(roomOpen, "and the room is one swipe away again");

  // ---- the party moves in: two of it a day
  {
    pet.lastSeenEpoch = 1767225600u + 30u * 86400u + 12u * 3600u;   // midday: up and about
    for (int i = 0; i < 4; i++) {
      PartyMon m; m.dex = (int16_t)(25 + i * 30); m.level = (uint16_t)(10 + i); m.ivAtk = (uint8_t)i;
      party.replaceAt(i, m);
    }
    render();
    ck(roomActorCount() == 3, "the creature and two of the party");
    int who[3], x0[3], y0[3];
    for (int i = 0; i < 3; i++) roomActorInfo(i, &x0[i], &y0[i], &who[i], nullptr);
    ck(who[0] == -1 && who[1] >= 0 && who[2] >= 0 && who[1] != who[2], "two different party members");
    int moved = 0, sat = 0;
    for (int step = 0; step < 60; step++) {
      roomActorsSimulate(1000);
      for (int i = 0; i < 3; i++) {
        int x, y, m;
        roomActorInfo(i, &x, &y, nullptr, &m);
        moved += x != x0[i] || y != y0[i];
        sat += m == 3;   // RA_SIT
      }
      if (step % 7 == 0) render();
    }
    ck(moved > 0, "they walk about");
    ck(sat > 0, "and sit down (the starter's chair and cushion)");
    bool apart = true, onFloor = true;
    for (int i = 0; i < 3; i++) {
      int xi, yi, mi;
      roomActorInfo(i, &xi, &yi, nullptr, &mi);
      for (int j = i + 1; j < 3; j++) { int xj, yj; roomActorInfo(j, &xj, &yj, nullptr, nullptr); apart &= xi != xj || yi != yj; }
      if (mi == 0) { const int tx = (xi / 2 - ROOM_X0) / FURN_TILE, ty = (yi / 2 - ROOM_FLOOR_Y) / FURN_TILE + 1; onFloor &= roomUsable(tx, ty); }
    }
    ck(apart, "never two in one place");
    ck(onFloor, "standing ones stand on the floor");
    // a guest says who it is, and does not start decorating
    int gx, gy, gm;
    roomActorInfo(1, &gx, &gy, nullptr, &gm);
    if (roomActorAt(gx, gy - 16) == 1) { onTap(gx, gy - 16); ck(!roomEdit, "a tap on a guest is not a tap on the room"); }
    // at night, to bed (the starter room has none: they sleep where they are)
    pet.sleeping = true;
    roomActorsSimulate(30000);
    int asleep = 0;
    for (int i = 0; i < 3; i++) { int m; roomActorInfo(i, nullptr, nullptr, nullptr, &m); asleep += m == 4; }
    ck(asleep == 3, "at night everyone sleeps");
    render();
    pet.sleeping = false;
    roomActorsSimulate(3000);
    asleep = 0;
    for (int i = 0; i < 3; i++) { int m; roomActorInfo(i, nullptr, nullptr, nullptr, &m); asleep += m == 4; }
    ck(asleep == 0, "and gets up in the morning");

    // the friends sheet: from decorating, with nothing selected
    roomHold(tileX(7), tileY(5));
    roomSel = -1;
    ck(roomEdit, "decorating");
    onTap(233 - 70, BTN_Y + 22);
    ck(roomFriends, "FRIENDS opens the sheet");
    render();
    const int RF_ROW_Y = 100, RF_STEP = 45;
    onTap(233, RF_ROW_Y + 3 * RF_STEP + 20);
    ck(roomPinned(partyPrint(party.slots[3])), "a tap on a row pins it");
    onTap(233, RF_ROW_Y + 0 * RF_STEP + 20);
    onTap(233, RF_ROW_Y + 1 * RF_STEP + 20);
    ck(roomPinned(partyPrint(party.slots[0])) && !roomPinned(partyPrint(party.slots[1])), "but only two");
    onSwipe(1);
    ck(roomFriends, "sideways does nothing here");
    render();
    onTap(233, BOT_Y + 22);
    ck(!roomFriends && roomEdit, "CLOSE: back to decorating");
    onTap(233 - 70, BTN_Y + 22);
    onSwipeV(1);
    ck(!roomFriends && roomEdit, "down closes it too");
    onTap(233 + 70, BTN_Y + 22);
    ck(!roomEdit, "DONE");
    render();
    bool pinnedIn[2] = { false, false };
    for (int i = 0; i < roomActorCount(); i++) { int w; roomActorInfo(i, nullptr, nullptr, &w, nullptr); if (w == 0) pinnedIn[0] = true; if (w == 3) pinnedIn[1] = true; }
    ck(pinnedIn[0] && pinnedIn[1], "the pinned two are the ones in the room");

    // out on a trip: the creature is away, the guests stay
    pet.advEnd = advNow() + 600;
    render();
    int mine = 0;
    for (int i = 0; i < roomActorCount(); i++) { int w; roomActorInfo(i, nullptr, nullptr, &w, nullptr); mine += w == -1; }
    ck(roomActorCount() == 2 && !mine, "on an Adventure, the creature is not home");
    pet.advEnd = 0;
    render();
    ck(roomActorCount() == 3, "and back when it is");
  }

  // the collection: what you have not won yet, greyed, says how
  {
    roomHold(tileX(7), tileY(5));
    roomSel = -1;
    onTap(tileX(4), tileY(5));
    ck(roomPick, "picker open");
    for (int g = 0; g < 12 && roomPickCat != FC_CHAIR; g++) onSwipe(-1);
    int owned = 0;
    for (uint16_t k = 0; k < FURN_COUNT; k++) owned += furnCat(k) == FC_CHAIR && furnOwned(k) > 0;
    ck(roomPickCat == FC_CHAIR && owned < 9, "the chairs: a locked one on the first page");
    const int n = room().n;
    render();
    onTap(cellX(owned), cellY(owned));
    ck(roomPick && room().n == n, "a tap on a locked one says how; nothing is placed, the picker stays");
    render();
    onTap(233, BOT_Y + 22);
    onSwipeV(1);
    ck(!roomEdit, "out");
  }

  // the room still draws with no floor left for the creature, and at night
  roomOpen = true;
  furnGive(FURN_RED_POTTED_PLANT, 40);
  for (int y = 1; y < ROOM_H; y++) for (int x = 0; x < ROOM_W; x++) roomPlace(FURN_RED_POTTED_PLANT, x, y);
  render();
  ck(room().n == ROOM_MAX, "a full room renders");
  pet.sleeping = true;
  render();
  pet.sleeping = false;
  ck(true, "and at night");

  // fork: the pictures live on the SD card (roomart.h); without them, no room
  {
    ck(roomArtReady() && gRoomArtState == RA_READY, "the room's art came off the card at boot");
    roomEdit = roomPick = roomFriends = false;
    roomArtForget();
    render();
    ck(!strcmp(SCREEN_NAME[uiCurrentScreen()], "room"), "no art: still the room's screen (it says what to do)");
    touchAt(tileX(4), tileY(3), 700);
    ck(!roomEdit, "no art: holding the room does not decorate");
    onTap(tileX(4), tileY(3));
    ck(!roomEdit && !roomPick, "nor does a tap");
    ck(roomArtLoad() && roomArtReady(), "the card's copy, read again: the room is back");
    render();
    touchAt(tileX(7), tileY(5), 700);
    ck(roomEdit, "and decorating with it");
    roomEdit = false;
    roomArtForget();
    render();
    onTap(233, 430);
    ck(strcmp(SCREEN_NAME[uiCurrentScreen()], "room") != 0, "no art: the way back still works");
    roomArtLoad();
  }

  printf(bad ? "room_ui_test: %d FAILED\n" : "room_ui_test: all passed\n", bad);
  return bad ? 1 : 0;
}
