// The trainer's room on screen (fork): real taps through the real sketch. It is
// its own stop, right of the pet, and fills the round screen. A tap on the
// creature is a pose, a tap on the room starts decorating; then a tap on a bare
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
#include <cstdio>
uint32_t g_seed = 12; FakeSerial Serial; FakeESP ESP; FakeWire Wire;
volatile int g_touchX = 0, g_touchY = 0; volatile bool g_touchDown = false;
void FakeESP::restart() { exit(0); }
int FakeSerial::available() { return 0; }
String FakeSerial::readStringUntil(char) { return String(""); }

void setup(); void render();
void onTap(int16_t x, int16_t y);
void onSwipeV(int dir);
int uiGroupSections(); int uiGroupSection(); int uiTileIndex(); void uiTileGo(int i); void onSwipe(int dir);
int roomPieceAt(int16_t x, int16_t y);
extern Pet pet;
extern bool roomOpen, roomEdit, roomPick;
extern int8_t roomSel;
extern uint8_t roomPickCat;
extern const char *const SCREEN_NAME[];
uint8_t uiCurrentScreen();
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

  uiTileGo(3);
  onSwipe(-1);   // from the pet, the next stop right
  render();
  ck(!strcmp(SCREEN_NAME[uiCurrentScreen()], "room"), "the room is a screen of its own");
  ck(uiTileIndex() == 4 && uiGroupSections() == 0, "a stop of its own, right of the pet");
  {
    uint16_t *fb = gfx->getFramebuffer();
    // the far left of row 2, inside the glass but past the usable tiles, is still floor
    const uint16_t c = fb[(size_t)tileY(2) * 466 + 12];
    ck(c != 0 && c != 0xFFFF, "the room fills the circle out to the rim");
  }

  // the creature: a pose, not the editor
  int petX = -1, petY = -1;
  for (int y = 2; y < ROOM_H && petX < 0; y++)
    for (int x = 0; x < ROOM_W; x++) if (roomUsable(x, y) && roomItemAt(x, y) < 0) { petX = x; petY = y; break; }
  onTap(tileX(4), tileY(3) - 10);   // the middle: where it stands (the rug is under it)
  ck(!roomEdit, "a tap on the creature is not a tap on the room");
  onTap(tileX(7), tileY(5));
  ck(roomEdit && !roomPick, "a tap on the room starts decorating");
  render();

  // DONE: its whole height answers, then the room again
  onTap(233, BTN_Y + BTN_H - 2);
  ck(!roomEdit, "DONE, tapped at its bottom edge");
  onTap(tileX(7), tileY(5));
  ck(roomEdit, "decorating again");
  onTap(233, BTN_Y + 2);
  ck(!roomEdit, "DONE, tapped at its top edge");
  onTap(tileX(7), tileY(5));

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
  ck(roomSel < 0, "tapping the selected piece lets go");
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
  ck(!roomOpen && uiTileIndex() == 3, "then goes home");
  onSwipe(-1);
  ck(roomOpen, "and the room is one swipe away again");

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

  printf(bad ? "room_ui_test: %d FAILED\n" : "room_ui_test: all passed\n", bad);
  return bad ? 1 : 0;
}
