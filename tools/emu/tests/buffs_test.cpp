// The home screen's care badges (fork): their pill is a button. A tap anywhere
// on it (and a little past it) opens the card that says what each effect does,
// any tap closes it, a long press there does not cuddle the creature, and the
// pill sits beside the step pill without their taps meeting. The streak guard is the
// player's: it is drawn by the streak, not in the pill, and tapping the streak
// opens the same card. Real taps through the real sketch.
#include "Arduino.h"
#include "Arduino_GFX_Library.h"
#include "Preferences.h"
#include "pet.h"
#include "party.h"
#include <cstdio>
uint32_t g_seed = 8; FakeSerial Serial; FakeESP ESP; FakeWire Wire;
volatile int g_touchX = 0, g_touchY = 0; volatile bool g_touchDown = false;
void FakeESP::restart() { exit(0); }
int FakeSerial::available() { return 0; }
String FakeSerial::readStringUntil(char) { return String(""); }

void setup(); void render();
void onTap(int16_t x, int16_t y);
bool mainPetHold(int16_t x, int16_t y);
bool careBuffsHit(int x, int y);
bool streakHit(int x, int y);
void stepPillRect(int *x, int *y, int *w, int *h);
extern bool gStepCounterEnabled;
extern Pet pet;
extern uint64_t buffInfoUntil;

static int bad = 0;
static void ck(bool ok, const char *w) { printf("%s  %s\n", ok ? "PASS" : "FAIL", w); if (!ok) bad++; }

int main() {
  setup();
  if (pet.awaitingStarter()) pet.chooseStarter(4);
  if (pet.isEgg()) pet.dbgHatchAs(4, false);
  pet.sleeping = false;
  pet.buffLum = pet.buffOran = pet.buffSoap = 0;
  pet.careFlags = 0;
  render();

  const int Y = 126;   // BUFF_Y: the status row's middle
  gStepCounterEnabled = true;
  ck(!careBuffsHit(233, Y), "no effects: no pill to tap");
  onTap(233, Y);
  ck(!buffInfoUntil, "and a tap there opens nothing");

  pet.careFlags |= CF_GUARD;   // the guard alone: no pill, it is the streak's
  pet.streak = 0;
  render();
  ck(!careBuffsHit(233, Y), "the streak guard is not a creature effect: no pill for it");
  ck(!streakHit(200, 20), "no streak, nothing to tap at the top");
  pet.streak = 8;
  render();
  int st = 999, sb = -1;
  for (int y = 0; y < 80; y++) if (streakHit(200, y)) { if (y < st) st = y; if (y > sb) sb = y; }
  ck(sb - st + 1 >= 44, "the streak at the top is a 44 px target");
  // what is drawn is on the round panel -- it used to sit at (26, 16), off it.
  // The worst case: a 3-digit streak's flame tip (161, 13) and base (154, 30),
  // and the shield's top corners (255 / 269, 13).
  {
    bool on = true;
    const int pt[][2] = { { 161, 13 }, { 154, 30 }, { 255, 13 }, { 269, 13 } };
    for (auto &q : pt) {
      const int x = q[0], y = q[1];
      const int dx = x - 233, dy = y - 233;
      if (dx * dx + dy * dy > 233 * 233) { printf("      (%d, %d) is off the round panel\n", x, y); on = false; }
    }
    ck(on, "the streak, its flame and the guard's shield are drawn on the round panel");
  }
  onTap(200, 20);
  ck(buffInfoUntil != 0, "tapping the streak opens the card (it lists the guard)");
  onTap(60, 300);
  ck(!buffInfoUntil, "and any tap closes it");
  pet.careFlags &= (uint8_t)~CF_GUARD;
  pet.buffSoap = 60;   // one badge: the smallest pill
  render();
  int top = 999, bot = -1, left = 999, right = -1;
  for (int x = 0; x < 466; x++) if (careBuffsHit(x, Y)) { if (x < left) left = x; if (x > right) right = x; }
  const int mid = (left + right) / 2;
  for (int y = 60; y < 220; y++) if (careBuffsHit(mid, y)) { if (y < top) top = y; if (y > bot) bot = y; }
  printf("      one badge: tap area x %d..%d, y %d..%d\n", left, right, top, bot);
  ck(bot - top + 1 >= 44 && right - left + 1 >= 44, "even one badge is a 44 px target");
  {
    int sx, sy, sw, sh;
    stepPillRect(&sx, &sy, &sw, &sh);
    printf("      step pill x %d..%d, y %d..%d\n", sx, sx + sw, sy, sy + sh);
    ck(left > sx + sw, "side by side: the effects pill's taps never reach the step pill");
    ck(sy <= Y && Y <= sy + sh, "on the same row as the step pill");
    const int pairMid = (sx + right - 8) / 2;
    ck(pairMid >= 231 && pairMid <= 235, "and the pair is centred");
    gStepCounterEnabled = false;
    render();
    int l1 = 999, r1 = -1;
    for (int x = 0; x < 466; x++) if (careBuffsHit(x, Y)) { if (x < l1) l1 = x; if (x > r1) r1 = x; }
    ck((l1 + r1) / 2 >= 231 && (l1 + r1) / 2 <= 235, "steps off: the effects pill alone is centred");
    gStepCounterEnabled = true;
    pet.buffSoap = 0;
    render();
    stepPillRect(&sx, &sy, &sw, &sh);
    ck(sx + sw / 2 >= 231 && sx + sw / 2 <= 235, "no effects: the step pill alone is centred");
    pet.buffSoap = 60;
    render();
  }

  onTap(left + 2, top + 2);
  ck(buffInfoUntil != 0, "a tap at the pill's edge opens the card");
  onTap(60, 300);
  ck(!buffInfoUntil, "any tap closes it");

  pet.buffLum = 90; pet.buffOran = 30; pet.careFlags |= CF_SWEET;
  render();
  int l2 = 999, r2 = -1;
  for (int x = 0; x < 466; x++) if (careBuffsHit(x, Y)) { if (x < l2) l2 = x; if (x > r2) r2 = x; }
  ck(r2 - l2 > right - left, "more effects: a longer pill, all of it tappable");
  onTap(r2 - 2, Y);
  ck(buffInfoUntil != 0, "the pill's far end opens it too");
  render();   // the card draws, and flushes, like any other frame
  onTap(233, 300);

  ck(!mainPetHold((l2 + r2) / 2, Y), "a long press on the pill does not cuddle");
  ck(mainPetHold(233, 260), "but one on the creature still does");

  printf(bad ? "buffs_test: %d FAILED\n" : "buffs_test: all passed\n", bad);
  return bad ? 1 : 0;
}
