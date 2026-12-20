// Fishing (fork): the rules in fishing.h and the reward in Pet::trainFishing.
// What matters: a harder flick casts further and further out the fish run
// bigger; the fight is won by reeling steadily and easing off in the red,
// lost by reeling flat out (snaps) or not at all (escapes); and fishing trains
// SPEED (no items any more), a little joy, and keeps its record across a reload.
#include "Arduino.h"
#include "Preferences.h"
#include "pet.h"
#include "party.h"
#include "inventory.h"
#include "fishing.h"
#include <cstdio>
#ifndef TAMA_NATIVE_TEST
uint32_t g_seed=5; FakeSerial Serial; FakeESP ESP; FakeWire Wire;
volatile int g_touchX=0,g_touchY=0; volatile bool g_touchDown=false; bool wasPressed=false;
uint32_t millis(){return 0;} void FakeESP::restart(){exit(0);}
int FakeSerial::available(){return 0;} String FakeSerial::readStringUntil(char){return String("");}
void sfxPlay(uint8_t){}
#endif
static int bad=0;
static void ck(bool ok,const char*w){printf("%s  %s\n",ok?"PASS":"FAIL",w); if(!ok)bad++;}

static uint32_t lcg = 12345;
static uint16_t rnd16() { lcg = lcg * 1103515245u + 12345u; return (uint16_t)(lcg >> 16); }

// Fight one fish with a strategy: reel(burst-unknown, tension) -> reel rate.
template <typename F> static uint8_t fight(uint8_t cm, F strat) {
  FishFight f; uint32_t now = 0;
  fishFightBegin(f, cm, now);
  for (int i = 0; i < 2000; i++) {
    now += 33;
    const uint8_t r = fishFightStep(f, strat(f.tension), 0.033f, now, rnd16());
    if (r != FISH_FIGHTING) return r;
  }
  return FISH_FIGHTING;
}

int main(){
  // the cast
  {
    bool mono = true, bounded = true;
    float last = 0;
    for (float g = 1.0f; g <= 5.0f; g += 0.1f) {
      const float p = fishCastPower(g, 0);
      if (p + 1e-6f < last) mono = false;
      if (p < 0.15f || p > 1.0f) bounded = false;
      last = p;
    }
    ck(mono && bounded, "a harder flick casts at least as far, within 0.15..1");
    ck(fishCastPower(4.0f, 0) == 1.0f && fishCastPower(1.0f, 950) == 1.0f, "a full flick (4 g, or 950 deg/s of wrist) is a full cast");
    uint16_t nearMax = 0, farMin = 999;
    for (uint32_t r = 0; r < 65536; r += 7) {
      const uint8_t n = fishSizeCm(0.15f, (uint16_t)r), f = fishSizeCm(1.0f, (uint16_t)r);
      if (n > nearMax && r % 97) nearMax = n;
      if (f < farMin) farMin = f;
    }
    printf("  close in: up to %u cm; a full cast: at least %u cm\n", nearMax, farMin);
    ck(farMin > nearMax, "a full cast always beats a weak one (bar the odd lucky fish)");
  }
  // the fight
  {
    auto steady = [](float) { return 1.0f; };
    auto flatOut = [](float) { return 1.5f; };
    auto none = [](float) { return 0.0f; };
    auto ease = [](float t) { return t > 0.9f ? 0.5f : 1.2f; };   // slow down in the red
    auto letRun = [](float t) { return t > 0.9f ? 0.0f : 1.2f; }; // stop in the red
    ck(fight(15, steady) == FISH_LANDED, "a small fish comes in to steady reeling");
    ck(fight(15, flatOut) == FISH_SNAPPED, "reeling flat out snaps the line");
    ck(fight(40, none) == FISH_ESCAPED, "a fish left alone gets away");
    uint8_t biggest = 0;
    for (uint32_t r = 0; r < 65536; r++) { const uint8_t c = fishSizeCm(1.0f, (uint16_t)r); if (c > biggest) biggest = c; }
    bool eased = true, ran = true;
    for (uint8_t cm = 12; cm <= biggest; cm++) {
      if (cm <= 75 && fight(cm, ease) != FISH_LANDED) eased = false;
      if (fight(cm, letRun) != FISH_LANDED) ran = false;
    }
    printf("  the biggest fish there is: %u cm\n", biggest);
    ck(eased, "up to 75 cm, slowing down in the red lands it");
    ck(ran, "every size there is, up to the biggest, is landed by stopping in the red");
    ck(fight(70, steady) == FISH_SNAPPED, "a big fish snaps the line if you never ease off");
  }
  // the reward: SPEED training, no items, and the record across a reload
  {
    Pet p; p.begin(); p.dbgHatchAs(25, false); p.sleeping = false;
    p.trAtk = 10; p.trDef = 10; p.trSpe = 0; p.ivSpe = 31; p.joy = 40; p.fishHi = 0;
    const uint8_t cap = p.trMaxSpe();
    const uint8_t g = p.trainFishing(2, 71, 46);
    ck(g == 8 && p.trSpe == 8 && cap >= 8, "two fish, 71 cm together, are a usual session: SPEED +8");
    ck(p.trAtk == 10 && p.trDef == 10, "and it trains no other stat");
    ck(p.joy > 40, "a little joy comes with the calm");
    ck(p.fishHi == 46, "the biggest fish is the record");
    p.trainFishing(1, 20, 20);
    ck(p.fishHi == 46, "a smaller fish does not lower it");
    Pet q; q.begin();
    ck(q.fishHi == 46, "the record survives a reload");
    Pet big; big.begin(); big.dbgHatchAs(25, false); big.sleeping = false; big.trSpe = 0; big.ivSpe = 31;
    ck(big.trainFishing(3, 150, 60) > 8, "three big fish are worth more than two");
    Pet none; none.begin(); none.dbgHatchAs(25, false); none.sleeping = false; none.trSpe = 0;
    ck(none.trainFishing(0, 0, 0) == 0 && none.trSpe == 0, "a session with nothing landed trains nothing");
    Pet one; one.begin(); one.dbgHatchAs(25, false); one.sleeping = false; one.trSpe = 0; one.ivSpe = 31;
    ck(one.trainFishing(1, 12, 12) >= TRAIN_MIN_GAIN, "one tiny fish still counts for the minimum");
    Pet e; e.begin(); e.newEgg();
    const uint16_t hiWas = e.fishHi;
    ck(e.trainFishing(3, 150, 99) == 0 && e.fishHi == hiWas, "an egg cannot fish, or set a record");
  }
  printf("%s\n", bad ? "FAILURES" : "all good");
  return bad;
}
