// The COMFORT BELL (fork, 2026-12-28).
//
// A rare held item for the creature you raise: the moment total neglect would let it run
// away, the bell is spent instead -- every need comes back to half, the hour of neglect starts
// over, and it stays. It is earned by a 60-day care streak (once for each run), and it is
// only ever spent on the neglect ending: not offline, not in a fight, not by choosing to
// retire a creature.
#include "Arduino.h"
#include "Preferences.h"
#include "pet.h"
#include "party.h"
#include "items.h"
#include "mart.h"
#include <cstdio>
#ifndef TAMA_NATIVE_TEST
uint32_t g_seed=29; FakeSerial Serial; FakeESP ESP; FakeWire Wire;
volatile int g_touchX=0,g_touchY=0; volatile bool g_touchDown=false; bool wasPressed=false;
uint32_t millis(){return 0;} void FakeESP::restart(){exit(0);}
int FakeSerial::available(){return 0;} String FakeSerial::readStringUntil(char){return String("");}
void sfxPlay(uint8_t){}
#endif
static int bad=0;
static void ck(bool ok,const char*w){printf("%s  %s\n",ok?"PASS":"FAIL",w); if(!ok)bad++;}

static const uint32_t DAY = 20000UL;                      // a day number, and 13:00 on it
static uint32_t atNoon(int d){ return (DAY + (uint32_t)d) * 86400UL + 13UL * 3600UL; }

static void fresh(Pet &p){
  p.begin();
  p.dbgHatchAs(147, false);
  p.sleeping = false;
  p.held = ITEM_NONE;
  p.bellOwed = 0;
  p.fullness = p.joy = p.energy = p.hygiene = 100;
  p.dbgSetSeen(atNoon(0));
}
// live minutes in the afternoon, until `stop` says so (or `max`)
template <class F> static int runUntil(Pet &p, int max, F stop){
  for (int i = 0; i < max; i++) {
    p.lastSeenEpoch = atNoon(0) + (uint32_t)i * 60;
    p.dbgTick();
    if (stop()) return i + 1;
  }
  return -1;
}
static void neglect(Pet &p){ p.fullness = p.joy = p.energy = p.hygiene = 0; }

int main(){
  // ---- the catalogue
  ck(itemHoldable(IT_COMFORTBELL) && heldIndexOf(IT_COMFORTBELL) == 7, "the bell is a held item, in the last of the eight slots");
  ck(ITEM_TBL[IT_COMFORTBELL].category == IC_HOLD && ITEM_TBL[IT_COMFORTBELL].dropWeight == 0, "it does nothing from the bag and never drops");
  ck(martTierOfItem(IT_COMFORTBELL) == MT_NONE, "and the Mart never sells it");
  ck(!heldConsumable(IT_COMFORTBELL), "(it is not one of the battle items that fire and are spent)");
  {
    PartyMon m; m.setHeld(IT_LEFTOVERS);
    const uint8_t other = (uint8_t)(m.berryKnown & ~PM_HELD_MASK);
    m.setHeld(IT_COMFORTBELL);
    ck(m.held() == IT_COMFORTBELL && (m.berryKnown & ~PM_HELD_MASK) == other, "a party record holds it in its three bits and touches no other");
  }

  // ---- the rescue
  {
    Pet p; fresh(p);
    p.held = IT_COMFORTBELL;
    neglect(p);
    const int n = runUntil(p, 200, [&]{ return p.held == ITEM_NONE; });
    ck(n > 0, "left with nothing for the hour, the held bell is spent");
    ck(n > 0 && n <= RUNAWAY_TICKS + 2, "at the moment it could have left, not before");
    ck(p.fullness == BELL_RESTORE && p.joy == BELL_RESTORE && p.energy == BELL_RESTORE && p.hygiene == BELL_RESTORE,
       "every need comes back to half");
    ck(!p.canRunawayNow(), "it is not ready to leave, and the hour starts over");
    ck(p.bellSavedUntil != 0, "and the banner is up");
    // the second hour has no bell to spend
    neglect(p);
    const int m = runUntil(p, 200, [&]{ return p.canRunawayNow(); });
    ck(m > 0, "neglected again with no bell, it is ready to leave as ever");
  }
  {
    Pet p; fresh(p);
    neglect(p);
    ck(runUntil(p, 200, [&]{ return p.canRunawayNow(); }) > 0, "control: with nothing held, the hour makes it ready to leave");
  }
  {
    Pet p; fresh(p);
    p.held = IT_LEFTOVERS;
    neglect(p);
    ck(runUntil(p, 200, [&]{ return p.canRunawayNow(); }) > 0 && p.held == IT_LEFTOVERS, "another held item neither saves it nor is spent");
  }
  {
    Pet p; fresh(p);
    p.held = IT_COMFORTBELL;
    p.fullness = 50; p.joy = 0; p.energy = 0; p.hygiene = 0;
    runUntil(p, 90, [&]{ p.fullness = 50; return false; });   // fed, though everything else is at nothing
    ck(p.held == IT_COMFORTBELL, "a creature that is only partly neglected keeps its bell");
  }
  {
    Pet p; fresh(p);
    p.held = IT_COMFORTBELL;
    p.dbgRunawayReady();   // already at the end of the hour when it was given the bell
    p.dbgTick();
    ck(p.held == ITEM_NONE && !p.canRunawayNow() && p.fullness == BELL_RESTORE,
       "a bell given to a creature already at the end of its hour is spent at once");
  }

  // ---- only the neglect ending
  {
    Pet p; fresh(p);
    p.held = IT_COMFORTBELL;
    neglect(p);
    p.fullness = p.joy = p.energy = p.hygiene = 0;
    p.syncClock(atNoon(0) + 3UL * 86400);   // three days off
    ck(p.held == IT_COMFORTBELL, "time with the board off never spends it (needs only fall to their floor)");
    ck(p.fullness >= 0 && !p.canRunawayNow(), "and the offline fall never makes it ready to leave");
  }

  // ---- earning it
  {
    Pet p; fresh(p);
    p.lastCareDay = DAY - 1 + 59; p.streak = 59; p.lastMilestone = 30;   // the 60th day
    p.dbgSetSeen(atNoon(59));
    p.clean();
    ck(p.streak == 60 && p.lastMilestone == 60 && p.bellOwed == 1, "the 60th day of care pays a bell");
    p.dbgSetSeen(atNoon(60));
    p.clean();
    ck(p.streak == 61 && p.bellOwed == 1, "the 61st pays nothing more");
    // a broken streak starts the count again, and the next run pays again
    p.dbgSetSeen(atNoon(70));
    p.clean();
    ck(p.streak == 1 && p.lastMilestone == 0, "a gap starts the streak (and its milestones) over");
    p.lastCareDay = DAY + 70; p.streak = 59;
    p.dbgSetSeen(atNoon(71));
    p.clean();
    ck(p.streak == 60 && p.bellOwed == 2, "and the next 60-day run pays another");
  }
  {
    Pet p; fresh(p);
    p.lastCareDay = DAY + 98; p.streak = 99; p.lastMilestone = 30;   // a save already past 60 days when this shipped
    p.dbgSetSeen(atNoon(99));
    p.clean();
    ck(p.streak == 100 && p.bellOwed == 1, "a save already past 60 days is paid when its next milestone lands");
  }
  {
    Pet p; fresh(p);
    p.lastCareDay = DAY + 98; p.streak = 99; p.lastMilestone = 100;
    p.dbgSetSeen(atNoon(99));
    p.clean();
    ck(p.bellOwed == 0, "one that has already been celebrated past it is not paid");
  }
  {
    Pet p; fresh(p);
    p.bellOwed = 2;
    p.saveNow();
    Pet q; q.begin();
    ck(q.bellOwed == 2, "a bell owed survives a reboot");
  }
  printf(bad ? "FAILURES: %d\n" : "ALL OK\n", bad);
  return bad ? 1 : 0;
}
