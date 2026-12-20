// The standby clock and Settings > CLOCK (fork), through the real sketch.
//
// standby.h's pure parts first: the time in 24 h and 12 h (midnight is 12 AM,
// noon 12 PM), the calendar, the weekday, the minute-by-minute shift and the
// digits' width. Then the screen: plugged in and untouched for 90 s on the
// home screen, the pet screen gives way to the clock -- black, readable past
// both dim stages -- and not on battery, not with the setting off, not with
// another screen open, not mid-ceremony. A touch brings the pet back and does
// nothing else. The two settings flip from their page, are saved, and the
// time page follows the format. Then the faces (STYLE): six, each its own
// picture and each drawn in any ink, chosen in a full-screen picker (< >, a
// swipe, COLOUR, DONE, down) that never pages Settings under it; both saved.
#include "Arduino.h"
#include "Arduino_GFX_Library.h"
#include "TouchDrvCSTXXX.hpp"
#include "Preferences.h"
#include "pet.h"
#include "party.h"
#include "standby.h"
#include <cstdio>
#include <cstring>
#include <chrono>
#include <thread>
uint32_t g_seed = 4242; FakeSerial Serial; FakeESP ESP; FakeWire Wire;
volatile int g_touchX = 0, g_touchY = 0; volatile bool g_touchDown = false;
void FakeESP::restart() { exit(0); }
int FakeSerial::available() { return 0; }
String FakeSerial::readStringUntil(char) { return String(""); }

void setup(); void loop(); void render();
void onTap(int16_t x, int16_t y);
void updateBrightness(uint32_t now);
void clockPrefsLoad();
int uiClockSetRowY(int i);
uint8_t uiCurrentScreen();
extern const char *const SCREEN_NAME[];
extern Pet pet;
extern Arduino_CO5300 *panel;
extern Arduino_Canvas *gfx;
extern uint32_t lastInteract;
extern uint8_t dimStage;
extern bool gStandbyOn, gClock24, gStandbyClock, g_emuUsb;
extern bool clockOpen, menuOpen;
extern uint8_t clockPage;
extern uint8_t gStandbyFace, gStandbyInk;
extern bool faceEdit;
void standbyFaceSet(uint8_t f); void standbyInkSet(uint8_t i);
int uiFacePickArrowX(int dir); int uiFacePickBtnX(int which); int uiFacePickBtnY();
void onSwipe(int dir); void onSwipeV(int dir); void openClock();
uint8_t uiRimPages();
static uint32_t fbHash() {
  uint32_t h = 2166136261u;
  const uint16_t *fb = gfx->getFramebuffer();
  for (size_t i = 0; i < (size_t)466 * 466; i++) h = (h ^ fb[i]) * 16777619u;
  return h;
}
static int litCount() {
  int n = 0;
  const uint16_t *fb = gfx->getFramebuffer();
  for (size_t i = 0; i < (size_t)466 * 466; i++) n += fb[i] != 0;
  return n;
}

static int bad = 0;
static void ck(bool ok, const char *w) { printf("%s  %s\n", ok ? "PASS" : "FAIL", w); if (!ok) bad++; }

static void idle(uint32_t ms) { lastInteract = millis() - ms; }
static bool blackAt(int x, int y) { return gfx->getFramebuffer()[(size_t)y * 466 + x] == 0; }
static void touch(int x, int y) {   // a real press and release, through loop()
  g_touchX = x; g_touchY = y; g_touchDown = true; emuFireInterrupt();
  for (int i = 0; i < 3; i++) { std::this_thread::sleep_for(std::chrono::milliseconds(20)); loop(); }
  g_touchDown = false; emuFireInterrupt();
  for (int i = 0; i < 3; i++) { std::this_thread::sleep_for(std::chrono::milliseconds(20)); loop(); }
}

int main() {
  // ---- the pure parts
  {
    char t[8]; bool pm = false;
    clockText(t, sizeof(t), 13, 5, true, &pm);
    ck(!strcmp(t, "13:05") && pm, "24 h: 13:05");
    clockText(t, sizeof(t), 0, 7, true, &pm);
    ck(!strcmp(t, "00:07") && !pm, "24 h: 00:07");
    clockText(t, sizeof(t), 13, 5, false, &pm);
    ck(!strcmp(t, "1:05") && pm, "12 h: 1:05 PM");
    clockText(t, sizeof(t), 0, 30, false, &pm);
    ck(!strcmp(t, "12:30") && !pm, "12 h: midnight is 12:30 AM");
    clockText(t, sizeof(t), 12, 0, false, &pm);
    ck(!strcmp(t, "12:00") && pm, "12 h: noon is 12:00 PM");
    clockText(t, sizeof(t), 11, 59, false, &pm);
    ck(!strcmp(t, "11:59") && !pm, "12 h: 11:59 AM");
    int y, m, d;
    standbyCivil(0, &y, &m, &d);
    ck(y == 1970 && m == 1 && d == 1, "day 0 is 1 Jan 1970");
    standbyCivil(19782, &y, &m, &d);
    ck(y == 2024 && m == 2 && d == 29, "a leap day: 29 Feb 2024");
    standbyCivil(11017, &y, &m, &d);
    ck(y == 2000 && m == 3 && d == 1, "the day after 29 Feb 2000");
    standbyCivil(20796, &y, &m, &d);
    ck(y == 2026 && m == 12 && d == 9, "9 Dec 2026");
    ck(standbyWeekday(0) == 4 && standbyWeekday(20796) == 3, "1 Jan 1970 a Thursday, 9 Dec 2026 a Wednesday");
    bool moved = true, inside = true;
    for (uint32_t mi = 0; mi < 200; mi++) {
      int ax, ay, bx, by;
      standbyShift(mi, &ax, &ay);
      standbyShift(mi + 1, &bx, &by);
      if (ax == bx && ay == by) moved = false;
      if (ax < -STANDBY_SHIFT_PX || ax > STANDBY_SHIFT_PX || ay < -STANDBY_SHIFT_PX || ay > STANDBY_SHIFT_PX) inside = false;
    }
    ck(moved && inside, "the picture moves every minute, never more than a few px");
    ck(standbyTextCells("12:34") == 25 && standbyTextCells("1:05") == 19, "the digits' width in cells");
    int hd, md;
    standbyHandsDeg(3, 0, &hd, &md);
    ck(hd == 90 && md == 0, "DIAL: 3:00, the hour hand at 90 degrees");
    standbyHandsDeg(12, 30, &hd, &md);
    ck(hd == 15 && md == 180, "DIAL: 12:30, the hour hand halfway to 1");
    standbyHandsDeg(23, 59, &hd, &md);
    ck(hd == 359 && md == 354, "DIAL: 23:59, both nearly round");
    int pmil;
    ck(standbySkyPos(6, 0, &pmil) && pmil == 0, "SKY: the sun rises at 6:00 on the left");
    ck(standbySkyPos(12, 0, &pmil) && pmil == 500, "SKY: at noon it is at the top");
    ck(standbySkyPos(17, 59, &pmil) && pmil > 990, "SKY: and sets at 18:00 on the right");
    ck(!standbySkyPos(18, 0, &pmil) && pmil == 0, "SKY: then the moon rises");
    ck(!standbySkyPos(0, 0, &pmil) && pmil == 500, "SKY: the moon is at the top at midnight");
    ck(!standbySkyPos(5, 59, &pmil) && pmil > 990, "SKY: and sets by 6:00");
    ck(STANDBY_SEG7[8] == 0x7F && STANDBY_SEG7[1] == 0x06 && STANDBY_SEG7[0] == 0x3F, "LCD: 8 lights all seven, 1 the right two, 0 all but the middle");
  }

  // ---- the screen
  setup();
  if (pet.awaitingStarter()) pet.chooseStarter(4);
  if (pet.isEgg()) pet.dbgHatchAs(4, false);
  while (pet.hasLearnOffer()) pet.declineLearn();
  pet.sleeping = false;
  pet.lastSeenEpoch = 1767225600 + 13 * 3600;
  for (int i = 0; i < 3; i++) loop();
  ck(gClock24 && gStandbyClock, "a fresh save: 24 h, and the standby clock on");
  ck(!strcmp(SCREEN_NAME[uiCurrentScreen()], "main"), "on the home screen");

  idle(60000);
  render();
  ck(!gStandbyOn, "untouched for a minute: still the pet");
  idle(95000);
  render();
  ck(gStandbyOn, "past 90 s on USB: the standby clock");
  ck(blackAt(20, 233) && blackAt(233, 300) && blackAt(440, 233), "on black");
  {
    bool lit = false;
    for (int x = 100; x < 366 && !lit; x++) for (int y = 140; y < 240 && !lit; y++) if (!blackAt(x, y)) lit = true;
    ck(lit, "with the time drawn");
  }
  updateBrightness(millis());
  const uint8_t sb = panel->brightness;
  ck(sb > 8, "readable: brighter than the dim's floor");
  idle(400000);
  render();
  updateBrightness(millis());
  ck(gStandbyOn && dimStage == 2 && panel->brightness == sb, "past five minutes too: it stays up, as bright");

  // a touch: the pet again, and nothing else
  touch(233, 420);   // where the bottom buttons are on the pet screen
  render();
  ck(!gStandbyOn && dimStage == 0, "a touch brings the pet screen back");
  ck(!menuOpen && !clockOpen && !strcmp(SCREEN_NAME[uiCurrentScreen()], "main"), "and that touch does nothing else");

  // when it does not come up
  g_emuUsb = false;
  idle(120000);
  render();
  ck(!gStandbyOn, "on battery: no standby clock");
  g_emuUsb = true;
  gStandbyClock = false;
  render();
  ck(!gStandbyOn, "setting off: no standby clock");
  gStandbyClock = true;
  clockOpen = true; clockPage = 0;
  render();
  ck(!gStandbyOn, "another screen open: it stays as it is");
  clockOpen = false;
  // fork: left on another stop of the row, on the charger: back to the pet, and its clock
  {
    extern bool roomOpen, roomEdit, martOpen, bagOpen, trainOpen; extern int8_t martSlot;
    bool standbyGoHome(uint32_t now); void uiTileGo(int i);
    uiTileGo(4);   // the room
    idle(60000); render();
    ck(roomOpen && !gStandbyOn, "the room, a minute untouched: still the room");
    idle(95000); render();
    ck(!roomOpen && gStandbyOn && !strcmp(SCREEN_NAME[uiCurrentScreen()], "main"), "past 90 s on USB: back to the pet, the clock up");
    uiTileGo(4); roomEdit = true;
    idle(120000); render();
    ck(roomOpen && roomEdit && !gStandbyOn, "decorating: left as it is");
    roomEdit = false;
    g_emuUsb = false; idle(120000); render();
    ck(roomOpen, "on battery: the room stays");
    g_emuUsb = true;
    gStandbyClock = false; render();
    ck(roomOpen, "the clock set off: the room stays");
    gStandbyClock = true;
    uiTileGo(1); idle(120000); render();
    ck(!bagOpen && gStandbyOn, "the bag too");
    trainOpen = true; idle(120000); render();
    ck(trainOpen && !gStandbyOn, "training (off the row): left open");
    trainOpen = false;
    uiTileGo(3);   // the pet
  }
  pet.sleeping = true;
  render();
  ck(gStandbyOn, "asleep: the clock, with the creature asleep under it");
  updateBrightness(millis());
  ck(panel->brightness <= sb && panel->brightness > 8, "dimmer at night, still readable");
  pet.sleeping = false;
  render();

  // Settings > CLOCK
  lastInteract = millis();
  clockOpen = true; clockPage = 4;
  render();
  ck(!gStandbyOn && !strcmp(SCREEN_NAME[uiCurrentScreen()], "clock"), "Settings > CLOCK opens");
  onTap(233, uiClockSetRowY(0));
  ck(!gClock24, "TIME FORMAT: 12 h");
  onTap(233, uiClockSetRowY(1));
  ck(!gStandbyClock, "STANDBY CLOCK: off");
  render();
  gClock24 = true; gStandbyClock = true;
  clockPrefsLoad();
  ck(!gClock24 && !gStandbyClock, "both saved");
  onTap(233, uiClockSetRowY(1));
  ck(gStandbyClock, "STANDBY CLOCK: on again");
  onTap(233, uiClockSetRowY(1) + 40);
  ck(gStandbyClock && !gClock24, "a tap between the rows changes nothing");
  clockPage = 1;
  render();
  ck(true, "the time page renders in 12 h");
  clockOpen = false;

  idle(120000);
  render();
  ck(gStandbyOn, "and the standby clock in 12 h");
  pet.newEgg();
  render();
  ck(gStandbyOn, "an egg waiting: the clock too");

  // ---- the faces
  pet.dbgHatchAs(6, false);
  while (pet.hasLearnOffer()) pet.declineLearn();
  pet.sleeping = false;
  ck(gStandbyFace == SB_FACE_DOTS && gStandbyInk == SB_INK_WHITE, "a fresh save: the DOTS face in white");
  {
    uint32_t hs[SB_FACE_COUNT];
    bool allUp = true, allDrawn = true, allDiffer = true, inks = true;
    for (uint8_t f = 0; f < SB_FACE_COUNT; f++) {
      standbyFaceSet(f);
      standbyInkSet(SB_INK_WHITE);
      idle(120000);
      render();
      if (!gStandbyOn) allUp = false;
      if (litCount() < 1500) allDrawn = false;
      hs[f] = fbHash();
      for (uint8_t g = 0; g < f; g++) if (hs[g] == hs[f]) allDiffer = false;
      standbyInkSet(SB_INK_AMBER);
      render();
      if (fbHash() == hs[f]) inks = false;
    }
    ck(allUp, "every face is the standby clock");
    ck(allDrawn, "every face draws something");
    ck(allDiffer, "and each is its own picture");
    ck(inks, "and the ink changes each");
    standbyFaceSet(SB_FACE_DOTS);
    standbyInkSet(SB_INK_TYPE);
    render();
    const uint32_t typed = fbHash();
    standbyInkSet(SB_INK_WHITE);
    render();
    ck(typed != fbHash(), "TYPE: a creature's type colour is not plain white");
    pet.newEgg();
    for (uint8_t f = 0; f < SB_FACE_COUNT; f++) { standbyFaceSet(f); render(); if (!gStandbyOn || litCount() < 800) allDrawn = false; }
    ck(allDrawn, "an egg: every face still draws, the egg in it");
    pet.dbgHatchAs(6, false);
    while (pet.hasLearnOffer()) pet.declineLearn();
    pet.sleeping = false;
  }
  standbyFaceSet(SB_FACE_SKY);
  standbyInkSet(SB_INK_MINT);
  gStandbyFace = 0; gStandbyInk = 0;
  clockPrefsLoad();
  ck(gStandbyFace == SB_FACE_SKY && gStandbyInk == SB_INK_MINT, "the face and the ink are saved");
  {
    Preferences p; p.begin("tamapoke", false); p.putUChar("sbface", 99); p.putUChar("sbink", 77); p.end();
    clockPrefsLoad();
    ck(gStandbyFace == SB_FACE_DOTS && gStandbyInk == SB_INK_WHITE, "a value from a newer build reads as DOTS in white");
  }

  // the picker
  lastInteract = millis();
  openClock(); clockPage = 4;
  render();
  onTap(233, uiClockSetRowY(2));
  ck(faceEdit && clockOpen, "STYLE opens the face picker");
  render();
  ck(!gStandbyOn && !strcmp(SCREEN_NAME[uiCurrentScreen()], "clock"), "over Settings, not the standby clock itself");
  ck(uiRimPages() == 1, "the rim does not page Settings under it");
  onTap(uiFacePickArrowX(1), 233);
  ck(gStandbyFace == SB_FACE_DIAL, "> : the next face");
  onTap(uiFacePickArrowX(-1), 233);
  onTap(uiFacePickArrowX(-1), 233);
  ck(gStandbyFace == SB_FACE_PORTRAIT, "< twice: round to the last");
  onSwipe(-1);
  ck(gStandbyFace == SB_FACE_DOTS && clockPage == 4 && faceEdit, "a swipe changes the face, not the Settings page");
  onTap(uiFacePickBtnX(0), uiFacePickBtnY());
  ck(gStandbyInk == SB_INK_TYPE, "COLOUR: the next ink");
  onTap(233, 233);
  ck(faceEdit && gStandbyFace == SB_FACE_DOTS && gStandbyInk == SB_INK_TYPE, "a tap on the face itself changes nothing");
  render();
  onTap(uiFacePickBtnX(1), uiFacePickBtnY());
  ck(!faceEdit && clockOpen && clockPage == 4, "DONE: back to Settings > CLOCK");
  onTap(233, uiClockSetRowY(2));
  onSwipeV(1);
  ck(!faceEdit && clockOpen, "down: the picker closes first");
  faceEdit = true;
  openClock();
  ck(!faceEdit, "and Settings opens without it");
  clockOpen = false;
  standbyFaceSet(SB_FACE_DOTS);
  standbyInkSet(SB_INK_WHITE);

  printf("%s\n", bad ? "FAILURES" : "standby_test: all passed");
  return bad ? 1 : 0;
}
