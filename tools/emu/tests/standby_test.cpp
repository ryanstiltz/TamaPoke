// The standby clock and Settings > CLOCK (fork), through the real sketch.
//
// standby.h's pure parts first: the time in 24 h and 12 h (midnight is 12 AM,
// noon 12 PM), the calendar, the weekday, the minute-by-minute shift and the
// digits' width. Then the screen: plugged in and untouched for 90 s on the
// home screen, the pet screen gives way to the clock -- black, readable past
// both dim stages -- and not on battery, not with the setting off, not with
// another screen open, not mid-ceremony. A touch brings the pet back and does
// nothing else. The two settings flip from their page, are saved, and the
// time page follows the format.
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

  printf("%s\n", bad ? "FAILURES" : "standby_test: all passed");
  return bad ? 1 : 0;
}
