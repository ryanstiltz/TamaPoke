// Explore's cost and stakes (fork): starting one takes EXPLORE_ENERGY and is
// refused below it; a win cheers the pet (joy, and bond through the daily
// allowance), a loss gets it down (joy and bond, floored at 0), each scaled by
// exploreCredit(): who was on the field, and the level gap.
#include "Arduino.h"
#include "Preferences.h"
#include "pet.h"
#include "party.h"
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

int main(){
  {
    Pet p; p.begin(); p.dbgHatchAs(6, false);
    p.energy = EXPLORE_ENERGY + 1;
    ck(p.exploreCanStart() && p.exploreSpend() && p.energy == 1, "exploring takes EXPLORE_ENERGY");
    ck(!p.exploreCanStart() && !p.exploreSpend() && p.energy == 1, "and is refused below it, taking nothing");
    Pet e; e.begin();
    ck(!e.exploreCanStart(), "an egg cannot explore");
  }
  {
    Pet p; p.begin(); p.dbgHatchAs(6, false);
    p.joy = 50; p.bond = 50;
    uint8_t dj = 0, db = 0;
    p.exploreResult(true, 100, &dj, &db);
    ck(p.joy == 50 + EXPLORE_WIN_JOY && dj == EXPLORE_WIN_JOY, "a win: joy up");
    ck(p.bond == 50 + EXPLORE_WIN_BOND && db == EXPLORE_WIN_BOND, "and bond up");
    p.joy = 50; p.bond = 50;
    p.exploreResult(false, 100, &dj, &db);
    ck(p.joy == 50 - EXPLORE_LOSE_JOY && dj == EXPLORE_LOSE_JOY, "a loss: joy down");
    ck(p.bond == 50 - EXPLORE_LOSE_BOND && db == EXPLORE_LOSE_BOND, "and bond down");
    p.joy = 3; p.bond = 1;
    p.exploreResult(false, 100, &dj, &db);
    ck(p.joy == 0 && p.bond == 0 && dj == 3 && db == 1, "a loss stops at 0 and reports what it took");
    p.joy = 98; p.bond = 100;
    p.exploreResult(true, 100, &dj, &db);
    ck(p.joy == 100 && dj == 2 && db == 0, "a win stops at 100 and reports what it gave");
  }
  {   // the win's bond shares the daily allowance
    Pet p; p.begin(); p.dbgHatchAs(6, false);
    p.bond = 10;
    uint8_t dj = 0, db = 0, total = 0;
    for (int i = 0; i < 30; i++) { p.exploreResult(true, 100, &dj, &db); total += db; }
    ck(total <= 20, "wins cannot raise bond past the 20-a-day allowance");
  }
  // exploreCredit: who decided it, and the level gap
  {
    ck(exploreCredit(true, true, 50, 50) == 100 && exploreCredit(true, true, 50, 43) == 100,
       "a win at or near your level is full credit");
    ck(exploreCredit(true, true, 50, 60) == 100, "and a win over a stronger one is no more than full");
    ck(exploreCredit(true, true, 80, 10) == 25 && exploreCredit(true, true, 80, 32) == 25,
       "a win over one at 40% of your level or less is a quarter");
    const uint8_t mid = exploreCredit(true, true, 80, 50);
    ck(mid > 25 && mid < 100, "and in between it slides");
    ck(exploreCredit(true, false, 50, 50) == EXPLORE_BENCH_PCT, "a teammate's win is half");
    ck(exploreCredit(true, false, 80, 10) == 25 * EXPLORE_BENCH_PCT / 100, "and both cuts stack");
    ck(exploreCredit(false, true, 50, 50) == 100 && exploreCredit(false, true, 50, 30) == 100,
       "a loss to an equal or weaker one is the full hit");
    ck(exploreCredit(false, true, 20, 90) == 25, "a loss to one far above you is a quarter");
    ck(exploreCredit(false, false, 50, 50) == EXPLORE_BENCH_PCT, "a loss with a teammate last on the field is half");
    bool mono = true;
    for (int f = 1; f < 100; f++) {
      if (exploreCredit(true, true, 60, f + 1) < exploreCredit(true, true, 60, f)) mono = false;
      if (exploreCredit(false, true, 60, f + 1) > exploreCredit(false, true, 60, f)) mono = false;
    }
    ck(mono, "a stronger foe never makes a win worth less, or a loss hurt more");
    Pet p; p.begin(); p.dbgHatchAs(6, false);
    p.joy = 50; p.bond = 50;
    uint8_t dj = 0, db = 0;
    p.exploreResult(true, 50, &dj, &db);
    ck(dj == (EXPLORE_WIN_JOY + 1) / 2 && db == EXPLORE_WIN_BOND / 2, "half credit is half the joy and bond");
    p.exploreResult(true, 0, &dj, &db);
    ck(dj == 0 && db == 0, "no credit changes nothing");
    p.joy = 50; p.bond = 50;
    p.exploreResult(false, 25, &dj, &db);
    ck(dj == 3 && db == 0 && p.joy == 47 && p.bond == 50, "a quarter of a loss: joy -3, and no bond");
  }
  printf(bad ? "FAILURES\n" : "explore stakes ok\n");
  return bad ? 1 : 0;
}
