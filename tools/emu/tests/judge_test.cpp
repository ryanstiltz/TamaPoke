// The JUDGE LENS (fork): a field item that opens the JUDGE page for ONE
// creature. The flag is per individual (PM_JUDGED in a stored record), so it
// must survive the save, the box and back, a revival and an evolution, and be
// gone for the next egg. It drops as rarely as the Master Ball.
#include "Arduino.h"
#include "Preferences.h"
#include "pet.h"
#include "party.h"
#include "inventory.h"
#include "adventure.h"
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
  // the item: an ordinary drop, as rare as the Master Ball
  {
    const ItemEntry &e = itemEntry(IT_JUDGELENS);
    ck(e.category == IC_JUDGE && itemUsableInField(IT_JUDGELENS) && !itemUsableInBattle(IT_JUDGELENS),
       "JUDGE LENS is used from the bag, never in a fight");
    ck(e.dropWeight == itemEntry(IT_MASTERBALL).dropWeight && ITEM_DESC[IT_JUDGELENS][0],
       "it drops as rarely as the Master Ball, and has a description");
    Inventory inv;
    uint32_t total = inv.weightTotal(), hits = 0;
    for (uint32_t r = 0; r < total; r++) hits += inv.weightedDrop(r) == IT_JUDGELENS;
    ck(hits == 1, "one roll in the whole shared table");
  }
  // Adventure: like the Master Ball, only on an hour's trip; but at every site
  {
    bool shortNone = true, longAll = true;
    for (uint8_t s = 0; s < ADV_SITE_COUNT; s++) {
      int n30 = 0, n60 = 0;
      for (uint32_t r = 0; r < 65536; r++) {
        n30 += advRollFind(s, 15, (uint16_t)r) == IT_JUDGELENS;
        n30 += advRollFind(s, 30, (uint16_t)r) == IT_JUDGELENS;
        n60 += advRollFind(s, 60, (uint16_t)r) == IT_JUDGELENS;
      }
      if (n30) shortNone = false;
      if (!n60) longAll = false;
      printf("      site %u: 60 min %.2f%%\n", s, n60 / 655.36);
    }
    ck(shortNone, "a 15- or 30-minute trip never finds one");
    ck(longAll, "an hour's trip can, at every site");
  }
  // the flag travels with the individual
  {
    Pet p; p.begin(); p.dbgHatchAs(6, false);
    ck(!p.judged, "a new hatchling is not judged");
    p.judged = true;
    PartyMon m = p.toPartyMon();
    ck(m.judged() && !m.farewellDone(), "toPartyMon carries it, and only it");
    Pet q; q.begin(); q.dbgHatchAs(25, false);
    ck(!q.judged, "another creature is not");
    q.switchTo(m);
    ck(q.judged, "switching it back in keeps it");
    PartyMon n = m; n.berryKnown &= ~PM_JUDGED;
    q.switchTo(n);
    ck(!q.judged, "and switching in an unjudged one clears it");
    Pet r; r.begin(); r.reviveFrom(m);
    ck(r.judged, "a revived record keeps it");
  }
  // the save
  {
    Pet p; p.begin(); p.dbgHatchAs(6, false);
    p.judged = true; p.saveNow();
    Pet q; q.begin();
    ck(q.judged, "it survives a save and a reboot");
    q.judged = false; q.saveNow();
    Pet r; r.begin();
    ck(!r.judged, "and so does its absence");
  }
  printf(bad ? "FAILURES\n" : "judge lens ok\n");
  return bad ? 1 : 0;
}
