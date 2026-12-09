// The home screen's care badges (fork): their pill is a button. A tap anywhere
// on it (and a little past it) opens the card that says what each effect does,
// any tap closes it, a long press there does not cuddle the creature, and the
// pill stays clear of the step pill above it. Real taps through the real sketch.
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

  const int Y = 158;   // BUFF_Y
  ck(!careBuffsHit(233, Y), "no effects: no pill to tap");
  onTap(233, Y);
  ck(!buffInfoUntil, "and a tap there opens nothing");

  pet.careFlags |= CF_GUARD;   // one badge: the smallest pill
  render();
  int top = 999, bot = -1, left = 999, right = -1;
  for (int y = 100; y < 220; y++) if (careBuffsHit(233, y)) { if (y < top) top = y; if (y > bot) bot = y; }
  for (int x = 100; x < 370; x++) if (careBuffsHit(x, Y)) { if (x < left) left = x; if (x > right) right = x; }
  printf("      one badge: tap area x %d..%d, y %d..%d\n", left, right, top, bot);
  ck(bot - top + 1 >= 44 && right - left + 1 >= 44, "even one badge is a 44 px target");
  ck(top > 138 - 8, "and it does not reach up over the step pill");

  onTap(left + 2, top + 2);
  ck(buffInfoUntil != 0, "a tap at the pill's edge opens the card");
  onTap(60, 300);
  ck(!buffInfoUntil, "any tap closes it");

  pet.buffLum = 90; pet.buffOran = 30; pet.careFlags |= CF_SWEET;
  render();
  int l2 = 999, r2 = -1;
  for (int x = 60; x < 410; x++) if (careBuffsHit(x, Y)) { if (x < l2) l2 = x; if (x > r2) r2 = x; }
  ck(r2 - l2 > right - left, "more effects: a longer pill, all of it tappable");
  onTap(r2 - 2, Y);
  ck(buffInfoUntil != 0, "the pill's far end opens it too");
  render();   // the card draws, and flushes, like any other frame
  onTap(233, 300);

  ck(!mainPetHold(233, Y), "a long press on the pill does not cuddle");
  ck(mainPetHold(233, 260), "but one on the creature still does");

  printf(bad ? "buffs_test: %d FAILED\n" : "buffs_test: all passed\n", bad);
  return bad ? 1 : 0;
}
