// The COMMANDER tracker's screen and hands (fork), through the real sketch with real
// touches: setup in Settings, the pie (tap = -1, drag = a number that applies on
// release, hold = that player's card), the card's buttons in the seat's own frame,
// the menu (UNDO LAST, RESET GAME, LEAVE), the care hold, the stored game, the touch
// that wakes the glass, and the drawing rules every screen answers to (it flushes,
// it stays inside the glass, its buttons are big enough for a thumb).
#include "Arduino.h"
#include "Arduino_GFX_Library.h"
#include "TouchDrvCSTXXX.hpp"
#include "Preferences.h"
#include "pet.h"
#include "party.h"
#include "cmdr.h"
#include "i18n.h"
#include <cstdio>
#include <cstring>
#include <cmath>
#include <chrono>
uint32_t g_seed = 99; FakeSerial Serial; FakeESP ESP; FakeWire Wire;
volatile int g_touchX = 0, g_touchY = 0; volatile bool g_touchDown = false;
void FakeESP::restart() { exit(0); }
int FakeSerial::available() { return 0; }
String FakeSerial::readStringUntil(char) { return String(""); }

void setup(); void loop(); void render();
void emuAdvanceMs(uint32_t ms);
void openClock(); void onSwipeV(int dir); int uiMenuRowCenterY(int i);
uint8_t uiCurrentScreen();
int uiCmdrCardButtons();
void uiCmdrCardButton(int i, int *x, int *y, int *w, int *h);
extern const char *const SCREEN_NAME[];
extern Pet pet;
extern Arduino_Canvas *gfx;
extern CmdrGame gCmdr;
extern bool cmdrOpen, clockOpen, menuOpen, cmdrSetupOpen;
extern uint8_t clockPage, dimStage;
extern bool screenOff;
extern uint32_t lastInteract;
extern uint8_t cmdrOppIdx;

static int bad = 0;
static void ck(bool ok, const char *w) { printf("%s  %s\n", ok ? "PASS" : "FAIL", w); if (!ok) bad++; }
static const char *scr() { return SCREEN_NAME[uiCurrentScreen()]; }

// a real finger: down, drift, hold, up -- every step through loop()
static void step(int ms) { emuAdvanceMs(ms); loop(); }
static void down(int x, int y) { g_touchX = x; g_touchY = y; g_touchDown = true; emuFireInterrupt(); step(30); }
static void move(int x, int y) { g_touchX = x; g_touchY = y; step(30); }
static void up() { g_touchDown = false; emuFireInterrupt(); step(30); step(30); }
static void tap(int x, int y) { down(x, y); step(60); up(); }
static void drag(int x0, int y0, int x1, int y1, int steps = 10) {
  down(x0, y0);
  for (int i = 1; i <= steps; i++) move(x0 + (x1 - x0) * i / steps, y0 + (y1 - y0) * i / steps);
}
// a finger sliding round the rim: the angle in degrees (y down, so growing = clockwise on the glass)
static void arc(float a0, float a1, int R = 150, int steps = 12) {
  auto px = [&](float a) { return (int)lroundf(232.5f + cosf(a * 0.01745329f) * R); };
  auto py = [&](float a) { return (int)lroundf(232.5f + sinf(a * 0.01745329f) * R); };
  down(px(a0), py(a0));
  for (int i = 1; i <= steps; i++) { const float a = a0 + (a1 - a0) * i / steps; move(px(a), py(a)); }
}
static uint32_t fbHash() {
  uint32_t h = 2166136261u;
  const uint16_t *fb = gfx->getFramebuffer();
  for (size_t i = 0; i < (size_t)466 * 466; i++) h = (h ^ fb[i]) * 16777619u;
  return h;
}
static int outsideGlass() {   // ink beyond the 233 px circle would be clipped by the panel's bezel: there should be none
  const uint16_t *fb = gfx->getFramebuffer();
  int n = 0;
  for (int y = 0; y < 466; y++)
    for (int x = 0; x < 466; x++) {
      const float dx = x - 232.5f, dy = y - 232.5f;
      if (dx * dx + dy * dy > 236.0f * 236.0f && fb[(size_t)y * 466 + x] != 0) n++;
    }
  return n;
}
// glass position of a point on the upright card, for the seat `k` of `n`
static void seatPt(int n, int k, int lx, int ly, int *gx, int *gy) {
  const float a = 360.0f * k / n * 0.01745329f, c = cosf(a), s = sinf(a), C = 232.5f;
  *gx = (int)lroundf(C + c * (lx - C) - s * (ly - C));
  *gy = (int)lroundf(C + s * (lx - C) + c * (ly - C));
}
// the way a player gets there: tap the name band on the pet screen, then the COMMANDER row
static void openSetup() {
  render();
  tap(233, 60);                       // the name/status band opens the menu
  tap(233, uiMenuRowCenterY(3));      // COMMANDER, the row beside SETTINGS
}
static void startGame(int n, int life) {
  extern uint8_t cmdrSetN; extern int16_t cmdrSetLife;
  if (!cmdrSetupOpen) openSetup();
  cmdrSetN = n; cmdrSetLife = life;
  render();
  tap(233, 236 + 22);   // START (or RESUME: callers reset first)
}

int main() {
  setup();
  if (pet.awaitingStarter()) pet.chooseStarter(4);
  extern bool starterRegionDone; starterRegionDone = true;
  extern bool gNameAskOn; gNameAskOn = false;
  if (pet.isEgg()) pet.dbgHatchAs(4, false);
  while (pet.hasLearnOffer()) pet.declineLearn();
  PartyMon m; m.dex = 6; m.level = 40; party.replaceAt(0, m);
  m.dex = 9; party.replaceAt(1, m);

  // ---- setup, from the main menu (not Settings)
  gCmdr = CmdrGame();
  render(); tap(233, 60);
  ck(menuOpen, "tapping the name band opens the menu");
  { // seven rows: every corner of the panel must still sit on the round glass (radius 233 about 232.5)
    const int top = uiMenuRowCenterY(0) - 22 - 11, bot = uiMenuRowCenterY(6) + 22 + 11;
    bool onGlass = true;
    for (int cy : { top, bot }) for (int cx : { 93, 373 }) {
      const float dx = cx - 232.5f, dy = cy - 232.5f;
      if (sqrtf(dx * dx + dy * dy) > 231.0f) { onGlass = false; printf("   corner (%d,%d) is %.1f from the centre\n", cx, cy, sqrtf(dx * dx + dy * dy)); }
    }
    ck(onGlass, "the seven-row menu panel stays on the glass"); }
  tap(233, uiMenuRowCenterY(3));
  ck(cmdrSetupOpen && !menuOpen && !strcmp(scr(), "cmdrsetup") && !clockOpen, "the COMMANDER row opens the setup, and it is not a Settings page");
  { render(); tap(233, 356 + 22);
    ck(!cmdrSetupOpen && !strcmp(scr(), "main"), "BACK on the setup returns to the pet");
    openSetup(); onSwipeV(1);
    ck(!cmdrSetupOpen, "and so does swiping down");
    render(); tap(233, 60); tap(233, uiMenuRowCenterY(4));
    ck(clockOpen && !cmdrSetupOpen && !menuOpen, "the SETTINGS row is still there, still opens Settings");
    clockOpen = false; }
  startGame(4, 40);
  ck(cmdrOpen && !strcmp(scr(), "cmdr"), "START on the setup opens the tracker");
  ck(gCmdr.active && gCmdr.n == 4 && gCmdr.life[0] == 40 && gCmdr.life[3] == 40, "four players on 40 life");
  ck(pet.tableHold, "the care hold is on while it is open");
  { bool distinct = true; for (int i = 0; i < 4; i++) for (int j = i + 1; j < 4; j++) if (gCmdr.dex[i] == gCmdr.dex[j]) distinct = false;
    bool fromTable = false; for (int i = 0; i < 4; i++) if (gCmdr.dex[i] == pet.speciesId || gCmdr.dex[i] == 6 || gCmdr.dex[i] == 9) fromTable = true;
    ck(distinct && fromTable, "everyone is dealt a different creature, from the pet and the party"); }

  // ---- the pie: tap = -1 on that wedge only
  tap(233, 400);   // seat 0, bottom
  ck(gCmdr.life[0] == 39 && gCmdr.life[1] == 40 && gCmdr.life[2] == 40, "a tap on the bottom wedge takes one life from that player only");
  tap(70, 233);    // seat 1, left
  ck(gCmdr.life[1] == 39 && gCmdr.life[0] == 39, "a tap on the left wedge is the left player's");
  tap(233, 70);    // seat 2, top
  tap(396, 233);   // seat 3, right
  ck(gCmdr.life[2] == 39 && gCmdr.life[3] == 39, "top and right likewise");

  // ---- drag: round the rim like the scroll. Clockwise adds, counter-clockwise takes
  const int before = gCmdr.life[0];
  arc(90, 125);                       // the bottom player's wedge, clockwise
  ck(gCmdr.life[0] == before, "nothing is applied while the finger is still down");
  up();
  ck(gCmdr.life[0] > before, "release applies it: clockwise round the rim adds");
  const int b2 = gCmdr.life[0];
  arc(90, 55); up();
  ck(gCmdr.life[0] < b2, "counter-clockwise takes");
  const int b3 = gCmdr.life[0];
  arc(90, 120); arc(120, 90, 150, 8); up();   // out, and all the way back
  ck(gCmdr.life[0] == b3, "going round and back to the start and letting go changes nothing");
  { // a SLOW straight push is neither a drag nor a flick: nothing
    down(233, 380); for (int i = 1; i <= 8; i++) { move(233, 380 - i * 10); step(60); } up();
    ck(gCmdr.life[0] == b3, "a slow push straight toward the middle does nothing");
    down(233, 300); for (int i = 1; i <= 8; i++) { move(233, 300 + i * 10); step(60); } up();
    ck(gCmdr.life[0] == b3, "and neither does a slow pull toward the player"); }
  { // the flick: quick and straight, along the line to the player
    down(233, 390); move(233, 370); move(233, 345); up();
    ck(gCmdr.life[0] == b3 + 1, "a quick flick away from the bottom player (toward the middle) is +1");
    down(233, 330); move(233, 350); move(233, 380); up();
    ck(gCmdr.life[0] == b3, "a quick flick toward them is -1");
    const int f2 = gCmdr.life[2];
    down(233, 90); move(233, 115); move(233, 140); up();
    ck(gCmdr.life[2] == f2 + 1, "for the top player 'away' is down the glass: +1");
    down(233, 150); move(233, 120); move(233, 95); up();
    ck(gCmdr.life[2] == f2, "and toward them is -1");
    const int f1 = gCmdr.life[1];
    down(90, 233); move(115, 233); move(140, 233); up();   // the left player: away from them is toward the right
    ck(gCmdr.life[1] == f1 + 1, "the left player's 'away' is to the right: +1");
    { const int d0 = gCmdr.life[0];   // slow, mostly straight, a little sideways: along the line, so not a rim drag
      down(233, 385); for (int i = 1; i <= 8; i++) { move(233 + i * 3, 385 - i * 6); step(60); } up();
      ck(gCmdr.life[0] == d0, "a mostly-straight slow push with a little drift is not a rim drag"); }
    const int g0 = gCmdr.life[0];
    down(233, 390); move(260, 375); move(300, 360); up();   // quick, but mostly SIDEWAYS: that is a rim drag (counter-clockwise here), not a flick
    ck(gCmdr.life[0] < g0 - 1, "a quick sideways swipe is a rim drag, not a one-point flick");
    const int g1 = gCmdr.life[0];
    down(233, 380); step(500); move(233, 345); up();         // straight, but too slow
    ck(gCmdr.life[0] == g1, "a straight move that is too slow is not a flick"); }

  // ---- undo: a whole drag is ONE step
  const int u2 = gCmdr.life[2];
  arc(270, 300); up();                     // one drag, top player
  const int afterDrag = gCmdr.life[2], l0 = gCmdr.life[0];
  ck(afterDrag != u2, "(a drag to undo)");
  tap(233, 233);                           // the middle button
  ck(!strcmp(scr(), "cmdr"), "(still the tracker)");
  tap(233, 108 + 58 + 25);                 // UNDO LAST
  ck(gCmdr.life[2] == u2, "UNDO LAST takes the last drag back in one go");
  ck(gCmdr.life[0] == l0, "and only that");

  // ---- the card: hold a wedge
  down(233, 70);                // top seat (2)
  step(700);                    // held still
  const int life2 = gCmdr.life[2];
  up();
  ck(gCmdr.life[2] == life2, "holding a wedge opens its card without taking a life");
  render();
  { // buttons, in seat 2's frame (turned 180 degrees): 0 -5, 1 -1, 2 +1, 3 +5, 4 poison -, 5 poison +, 6 <, 7 -, 8 +, 9 >, 10 CLOSE
    auto press = [&](int i, int times = 1) {
      int x, y, w, h; uiCmdrCardButton(i, &x, &y, &w, &h);
      int gx, gy; seatPt(4, 2, x + w / 2, y + h / 2, &gx, &gy);
      for (int t = 0; t < times; t++) tap(gx, gy);
    };
    press(2);
    ck(gCmdr.life[2] == life2 + 1, "the card is turned to its seat: its +1 is under the finger of the top player");
    press(3);
    ck(gCmdr.life[2] == life2 + 6, "+5");
    press(4);
    ck(gCmdr.poison[2] == 0, "poison does not go below zero");
    press(5, 3);
    ck(gCmdr.poison[2] == 3, "poison counts up");
    // quick repeated taps are each counted
    { const int q0 = gCmdr.life[2];
      for (int i = 0; i < 4; i++) { int x, y, w, h; uiCmdrCardButton(2, &x, &y, &w, &h); int gx, gy; seatPt(4, 2, x + w / 2, y + h / 2, &gx, &gy);
        down(gx, gy); step(25); up(); }   // fast: no pause between
      ck(gCmdr.life[2] == q0 + 4, "four quick taps on +1 count four"); }
    // commander damage: the first opponent, plus; life falls by the same
    const int lf = gCmdr.life[2];
    const uint8_t o0 = cmdrOpponent(gCmdr, 2, 0), o1 = cmdrOpponent(gCmdr, 2, 1), o2 = cmdrOpponent(gCmdr, 2, 2);
    press(8);
    ck(gCmdr.dmg[2][o0] == 1 && gCmdr.life[2] == lf - 1, "commander damage counts and costs a life");
    press(8, 2);
    ck(gCmdr.dmg[2][o0] == 3 && gCmdr.life[2] == lf - 3, "(the + is a big button: three counted)");
    press(7);
    ck(gCmdr.dmg[2][o0] == 2 && gCmdr.life[2] == lf - 2, "and taking it off gives the life back");
    press(7, 5);
    ck(gCmdr.dmg[2][o0] == 0 && gCmdr.life[2] == lf, "(it stops at zero, giving back only what it took)");
    // page to the next opponent
    press(9); press(8, 2);
    ck(gCmdr.dmg[2][o1] == 2 && gCmdr.dmg[2][o0] == 0, "> pages to the next opponent, and + is theirs");
    press(9); press(8);
    ck(gCmdr.dmg[2][o2] == 1, "and the next");
    press(9); press(8);
    ck(gCmdr.dmg[2][o0] == 1, "and it wraps round to the first");
    press(6); press(6); press(8);
    ck(gCmdr.dmg[2][o1] == 3, "< pages back (and wraps the other way)");
    // a swipe along the card pages too, in the card's own frame
    { int ax, ay, bx, by; seatPt(4, 2, 330, 200, &ax, &ay); seatPt(4, 2, 150, 200, &bx, &by);
      const uint8_t beforeIdx = cmdrOppIdx;
      drag(ax, ay, bx, by, 6); up();
      ck(cmdrOppIdx != beforeIdx, "a swipe along the card pages the opponents"); }
    // the card wears its wedge's colour
    { const uint16_t yellow = (uint16_t)(((245 >> 3) << 11) | ((200 >> 2) << 5) | (90 >> 3));   // seat 2's wedge
      render();
      ck(gfx->getFramebuffer()[(size_t)233 * 466 + 20] == yellow, "the card's background is the colour of that player's wedge"); }
    // close the card
    press(10);
    ck(!strcmp(scr(), "cmdr"), "CLOSE goes back to the pie");
  }

  // ---- out: a fainted player stays on the table
  { gCmdr.life[3] = 1; tap(396, 233); tap(396, 233);
    ck(cmdrOut(gCmdr, 3) && gCmdr.life[3] <= 0, "a player at zero is out, and the wheel still draws them");
    render(); }

  // ---- every view draws, flushes, stays inside the glass, in all seven languages
  for (int lang = 0; lang < LANG_COUNT; lang++) {
    setLang((Lang)lang);
    bool allFlush = true, inside = true;
    for (int view = 0; view < 5; view++) {
      extern uint8_t cmdrView; extern uint8_t cmdrCardP; extern uint32_t cmdrLastHash;
      cmdrView = view; cmdrCardP = 1 + view % 3; cmdrLastHash = 0;
      gfx->frameReady = false;
      render();
      if (!gfx->frameReady) allFlush = false;
      if (outsideGlass() != 0) inside = false;
    }
    if (lang == 0 || !allFlush || !inside) ck(allFlush && inside, lang == 0 ? "every view flushes the panel and stays inside the glass" : "(again, in another language)");
    extern uint8_t cmdrView; cmdrView = 0;
  }
  setLang(LANG_EN);
  { extern uint32_t cmdrLastHash; extern uint8_t cmdrView; cmdrView = 0; cmdrLastHash = 0; render();
    const uint32_t h1 = fbHash(); gfx->frameReady = false; render();
    ck(!gfx->frameReady && fbHash() == h1, "an unchanged table is not redrawn (the glass is left alone)"); }

  // ---- how long a redraw takes, for the record (this host is far faster than the board; the board logs its own)
  { extern uint8_t cmdrView; extern uint8_t cmdrCardP; extern uint32_t cmdrLastHash;
    for (int seat = 0; seat < 4; seat++) {
      cmdrView = 1; cmdrCardP = seat;
      const auto t0 = std::chrono::steady_clock::now();
      for (int i = 0; i < 20; i++) { cmdrLastHash = 0; render(); }
      const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 20;
      printf("info  card redraw, seat %d of 4: %.2f ms on this host\n", seat, ms);
    }
    cmdrView = 0; cmdrLastHash = 0; render(); }

  // ---- the buttons are fingertip-sized
  { bool big = true;
    for (int i = 0; i < uiCmdrCardButtons(); i++) { int x, y, w, h; uiCmdrCardButton(i, &x, &y, &w, &h); if (w < 44 || h < 44) { big = false; printf("   small: button %d is %dx%d\n", i, w, h); } }
    ck(big, "every control on the card is at least 44 px each way"); }

  // ---- LEAVE keeps the game; RESET GAME erases it
  { extern uint8_t cmdrView;
    const int keep1 = gCmdr.life[1];
    cmdrView = 0; tap(233, 233);
    tap(233, 108 + 3 * 58 + 25);        // LEAVE
    ck(cmdrOpen && cmdrView == 4, "LEAVE asks first");
    tap(233, 256 + 70 + 28);            // STAY
    ck(cmdrOpen && cmdrView == 2, "STAY goes back to the menu");
    tap(233, 108 + 3 * 58 + 25); tap(233, 256 + 28);   // LEAVE, then confirm
    ck(!cmdrOpen && !pet.tableHold && !cmdrSetupOpen && !clockOpen && !strcmp(scr(), "main"), "leaving returns to the pet and care starts again");
    ck(gCmdr.active && gCmdr.life[0] > 0, "the game is kept");
    openSetup(); render();
    tap(233, 236 + 22);                 // RESUME
    ck(cmdrOpen && gCmdr.life[1] == keep1, "RESUME comes back to the same table");
    tap(233, 233); tap(233, 108 + 2 * 58 + 25); tap(233, 256 + 70 + 28);   // RESET, then CANCEL
    ck(cmdrOpen && gCmdr.active, "CANCEL on RESET keeps the game");
    tap(233, 108 + 2 * 58 + 25); tap(233, 256 + 28);   // RESET, confirm
    ck(!cmdrOpen && !gCmdr.active && cmdrSetupOpen && !pet.tableHold, "RESET GAME erases it and goes back to setup");
    ck(!cmdrCanUndo(), "and the undo steps with it"); }

  { bool fit = true;   // the setup screen and the menu, in every language
    extern bool cmdrSetupOpen;
    for (int lang = 0; lang < LANG_COUNT; lang++) {
      setLang((Lang)lang);
      cmdrSetupOpen = true; gfx->frameReady = false; render(); if (!gfx->frameReady || outsideGlass() != 0) fit = false;
      cmdrSetupOpen = false; menuOpen = true; gfx->frameReady = false; render(); if (!gfx->frameReady) fit = false;   // (the menu dims the whole rectangle, as it always has)
      menuOpen = false;
    }
    setLang(LANG_EN); cmdrSetupOpen = true;
    ck(fit, "the setup screen flushes and stays inside the glass, and the menu flushes, in all seven languages"); }

  // ---- the care hold: nothing falls while the table is in use; it falls as usual when left alone
  { startGame(2, 40);
    ck(cmdrOpen && gCmdr.n == 2 && pet.tableHold, "(a two player game)");
    pet.fullness = 80; pet.hygiene = 100; pet.energy = 80;
    for (int i = 0; i < 90; i++) {                    // ninety minutes of a game, a touch every five
      emuAdvanceMs(60000); loop();
      if (i % 5 == 4) { tap(233, 400); }
    }
    ck(pet.tableHold && pet.fullness == 80 && pet.hygiene == 100 && pet.poops == 0,
       "ninety minutes of play at the table: nothing fell");
    for (int i = 0; i < 90; i++) { emuAdvanceMs(60000); loop(); }   // then walked away, tracker still open
    ck(cmdrOpen && !pet.tableHold, "left alone for ten minutes the care hold lets go, tracker still open");
    ck(pet.fullness < 80 || pet.hygiene < 100 || pet.poops > 0, "and care falls again while nobody is playing");
    tap(233, 400);
    loop();
    ck(pet.tableHold, "a touch puts the hold back"); 
  }

  // ---- the touch that wakes the glass is not a point of damage
  { const int l = gCmdr.life[0];
    dimStage = 2; screenOff = true; lastInteract = millis() - 600000;
    tap(233, 400);
    ck(gCmdr.life[0] == l, "the touch that wakes a sleeping screen takes no life");
    tap(233, 400);
    ck(gCmdr.life[0] == l - 1, "and the next one does"); }

  // ---- the game is written soon after a change, and read back after a reboot
  { Preferences p; p.begin("tpcmdr", true); const bool had = p.getBytesLength("game") == 0; p.end();
    (void)had;
    step(3000);
    CmdrGame back; cmdrLoad(back); const bool ok = back.active;
    ck(ok && back.active && back.n == 2 && back.life[0] == gCmdr.life[0] && back.dex[0] == gCmdr.dex[0], "a few seconds later the game is in storage, as it stands");
    ck(back.inTracker, "with the 'tracker open' flag, so a reboot lands on the table"); }

  printf(bad ? "FAILURES: %d\n" : "cmdr ui holds\n", bad);
  return bad ? 1 : 0;
}
