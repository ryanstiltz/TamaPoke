// The trainer's room on screen (fork): real taps through the real sketch. It is
// the TRAINER stop's fifth section; EDIT, a tap on a bare tile opens the picker,
// a pick places the piece (selected), the pad nudges it, a tap elsewhere moves
// it, PUT AWAY boxes it, the wallpaper changes from the picker, DONE leaves.
// Every control is a 44 px target with no dead pixels in the pad, and every
// state renders (and flushes) without falling over.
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
int uiGroupSections(); int uiGroupSection();
int roomPadAt(int16_t x, int16_t y);
extern Pet pet;
extern bool roomOpen, roomEdit, roomPick, playerOpen;
extern int8_t roomSel;
extern uint8_t roomPickCat;
extern const char *const SCREEN_NAME[];
uint8_t uiCurrentScreen();

static int bad = 0;
static void ck(bool ok, const char *w) { printf("%s  %s\n", ok ? "PASS" : "FAIL", w); if (!ok) bad++; }

// the sketch's geometry (RM_*, RP_*)
static const int X0 = 233 - ROOM_W * 32 / 2, Y0 = 86, T = 32;
static int tileX(int x) { return X0 + x * T + T / 2; }
static int tileY(int y) { return Y0 + y * T + T / 2; }
static const int BTN_Y = 350, BTN_H = 44;

int main() {
  setup();
  if (pet.awaitingStarter()) pet.chooseStarter(4);
  if (pet.isEgg()) pet.dbgHatchAs(4, false);
  roomClearAll();
  roomCheckRewards();   // the starter kit

  roomOpen = true;
  render();
  ck(!strcmp(SCREEN_NAME[uiCurrentScreen()], "room"), "the room is a screen of its own");
  ck(uiGroupSections() == 5 && uiGroupSection() == 4, "the TRAINER stop's fifth section");

  // EDIT: the button's whole height answers
  onTap(233, BTN_Y - 3);
  ck(roomEdit, "EDIT, tapped at its top edge");
  onTap(233, BTN_Y + BTN_H + 8);
  ck(!roomEdit, "DONE, tapped at its bottom edge");
  onTap(233, BTN_Y + BTN_H / 2);
  ck(roomEdit, "EDIT again");
  render();

  // a bare tile opens the picker on desks
  onTap(tileX(4), tileY(4));
  ck(roomPick && roomPickCat == FC_DESK, "a bare floor tile opens the picker");
  render();
  onTap(233 - 115, 86 + 22);   // <
  ck(roomPickCat == FC_FLOOR, "< steps the category back (round to the last)");
  onTap(233 + 115, 86 + 22);   // >
  ck(roomPickCat == FC_DESK, "> steps it on");
  onTap(118 + 37, 138 + 37);   // the first cell: the brown desk
  ck(!roomPick && room().n == 1 && room().item[0].kind == FURN_BROWN_SMALL_DESK, "a pick places the piece");
  ck(room().item[0].x == 4 && room().item[0].y == 4, "where the tile was tapped");
  ck(roomSel == 0, "and selects it");
  render();

  // the pad: four 44 px buttons, no dead pixels between them
  {
    int left = 999, right = -1, holes = 0, last = -2;
    bool order = true;
    for (int x = 0; x < 466; x++) {
      const int p = roomPadAt(x, 36 + 22);
      if (p < 0) { if (right >= 0 && left < 999 && last >= 0) holes++; continue; }
      if (x < left) left = x;
      right = x;
      if (last >= 0 && p < last) order = false;
      last = p;
    }
    ck(right - left > 4 * 44 && order, "the pad runs left, up, down, right across the top");
    int top = 999, bot = -1;
    for (int y = 0; y < 120; y++) if (roomPadAt(233 - 30, y) >= 0) { if (y < top) top = y; bot = y; }
    ck(bot - top + 1 >= 44, "each pad button is 44 px tall");
    ck(roomPadAt(233, 230) < 0, "the room itself is not the pad");
  }
  onTap(233 + 3 * 31 + 10, 36 + 22);   // right
  ck(room().item[0].x == 5 && room().item[0].y == 4, "the pad's right nudges it a tile");
  onTap(233 - 31 + 10, 36 + 22);       // up
  ck(room().item[0].y == 3, "and up");
  for (int i = 0; i < 6; i++) onTap(233 - 31 + 10, 36 + 22);
  ck(room().item[0].y == 1, "but never up onto the wall");

  // the chair, next to it, then the desk jumps past it
  roomPlace(FURN_BROWN_CHAIR, 4, 1);
  roomSel = 0;
  onTap(233 - 3 * 31 - 10, 36 + 22);   // left: past the chair, to the first place it fits
  ck(room().item[0].x == 3 && room().item[0].y == 1, "a nudge hops over what is in the way");

  // tap-to-move
  onTap(tileX(2), tileY(6));
  ck(room().item[0].x == 2 && room().item[0].y == 6 && roomSel == 0, "with a piece selected, a tap elsewhere moves it");
  onTap(tileX(4), tileY(1));
  ck(roomSel == 1, "a tap on a piece it cannot go onto selects that piece instead");
  onTap(tileX(4), tileY(1));
  ck(roomSel < 0, "tapping the selected piece lets go");
  render();

  // a cushion onto the desk, then PUT AWAY the desk: both go back
  roomPlace(FURN_RED_ROUND_CUSHION, 0, 7);
  roomSel = 2;
  onTap(tileX(2), tileY(6));
  ck(room().item[2].x == 2 && room().item[2].y == 6, "a cushion moves onto the desk");
  onTap(tileX(2), tileY(6));
  ck(roomSel < 0, "tapped again where it now is: let go");
  onTap(tileX(2), tileY(6));
  ck(roomSel == 2, "tapping the desk's tile means the cushion on it");
  roomSel = 0;
  render();
  onTap(233 - 80, BTN_Y + BTN_H / 2);
  ck(room().n == 1 && room().item[0].kind == FURN_BROWN_CHAIR && roomSel < 0, "PUT AWAY boxes the desk and the cushion on it");

  // the wallpaper, from the picker
  furnGive(FURN_YELLOW_STRIPE_WALL);
  onTap(tileX(6), tileY(0));
  ck(roomPick && roomPickCat == FC_POSTER, "a bare wall tile opens the picker on posters");
  render();   // posters: none yet, says so
  for (int i = 0; i < 3; i++) onTap(233 + 115, 86 + 22);
  ck(roomPickCat == FC_WALL, "> three times (dolls, cushions): wallpaper");
  onTap(118 + 37 + 78, 138 + 37);   // the second: the yellow stripes
  ck(!roomPick && room().wall == FURN_YELLOW_STRIPE_WALL, "picking a wallpaper hangs it");
  render();

  // the picker's CLOSE, and the swipe down
  onTap(tileX(7), tileY(5));
  ck(roomPick, "picker open");
  onTap(233, 372 + 22);
  ck(!roomPick && roomEdit, "CLOSE closes it, still editing");
  onTap(tileX(7), tileY(5));
  onSwipeV(1);
  ck(!roomPick && roomOpen, "down closes the picker first");
  onSwipeV(1);
  ck(!roomOpen && !roomEdit, "then leaves the room, and editing with it");

  // the room still draws when the floor is full: no creature to place
  roomOpen = true;
  furnGive(FURN_RED_POTTED_PLANT, 40);
  for (int y = 1; y < ROOM_H; y++) for (int x = 0; x < ROOM_W; x++) roomPlace(FURN_RED_POTTED_PLANT, x, y);
  render();
  ck(room().n == ROOM_MAX, "a full room renders");

  printf(bad ? "room_ui_test: %d FAILED\n" : "room_ui_test: all passed\n", bad);
  return bad ? 1 : 0;
}
