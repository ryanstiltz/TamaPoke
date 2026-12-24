// The creature you are raising takes one of the six party seats. A save from
// before that can hold six banked creatures: the weakest goes to the box, and
// with the box full the most common low-level species loses its weakest copy --
// but never a shiny, and never one holding an item.
#include "Arduino.h"
#include "Preferences.h"
#include "pet.h"
#include "party.h"
#include "dex.h"
#include <cstdio>
#include <cstring>
uint32_t g_seed=3; FakeSerial Serial; FakeESP ESP; FakeWire Wire;
volatile int g_touchX=0,g_touchY=0; volatile bool g_touchDown=false; bool wasPressed=false;
uint32_t millis(){return 0;} void FakeESP::restart(){exit(0);}
int FakeSerial::available(){return 0;} String FakeSerial::readStringUntil(char){return String("");}
void sfxPlay(uint8_t){}
static int bad=0;
static void ck(bool ok,const char*w){printf("%s  %s\n",ok?"PASS":"FAIL",w); if(!ok)bad++;}
static PartyMon mk(int dex,int lvl){ PartyMon m; m.dex=dex; m.level=lvl;
  m.ivAtk=m.ivDef=m.ivSpe=m.ivHp=20; return m; }

static void fresh(Party &p) { nvs().clear(); collectionReset(); p.begin(); }

int main(){
  ck(PARTY_STORED == PARTY_SLOTS - 1, "five seats bank creatures, the sixth is the live pet's");

  { Party p; fresh(p);
    uint8_t r = p.fitActiveSlot(nullptr, nullptr);
    ck(r == Party::FIT_NONE, "an empty sixth seat needs nothing");
    for (int i = 0; i < PARTY_STORED; i++) ck(p.add(mk(10 + i, 20 + i)), "five creatures bank");
    ck(!p.add(mk(99, 50)) && p.isFull() && p.firstFree() == -1,
       "a sixth does not: the party is full at five banked");
    ck(p.count() == 5 && p.teamCount() == 6, "the team is five banked plus the live pet");
    ck(p.slots[PARTY_STORED].empty(), "nothing was ever put in the live pet's seat");
    ck(p.boxAdd(mk(1, 1)), "(box in use)");
  }

  { // five banked + one in the sixth seat: it slides into a free seat
    Party p; fresh(p);
    p.add(mk(10, 20)); p.add(mk(11, 21)); p.add(mk(12, 22));
    p.slots[PARTY_STORED] = mk(77, 33);   // as an old save would hold it
    uint8_t r = p.fitActiveSlot(nullptr, nullptr);
    ck(r == Party::FIT_SLID, "a spare banked seat takes the sixth");
    ck(p.slots[PARTY_STORED].empty() && p.count() == 4 && p.boxCount() == 0, "nothing moved to the box");
    bool has = false; for (int i = 0; i < PARTY_STORED; i++) has |= p.slots[i].dex == 77 && p.slots[i].level == 33;
    ck(has, "the creature itself is intact");
  }

  { // six banked, box has room: the lowest level goes to the box
    Party p; fresh(p);
    const int lv[6] = {30, 12, 25, 40, 18, 22};
    for (int i = 0; i < 5; i++) p.add(mk(20 + i, lv[i]));
    p.slots[PARTY_STORED] = mk(25, lv[5]);
    PartyMon moved, gone;
    uint8_t r = p.fitActiveSlot(&moved, &gone);
    ck(r == Party::FIT_BOXED && moved.dex == 21 && moved.level == 12 && gone.empty(),
       "six banked: the lowest level is boxed, nothing is released");
    ck(p.slots[PARTY_STORED].empty() && p.count() == 5, "five stay, the live pet's seat is free");
    ck(p.boxCount() == 1 && p.box[0].dex == 21, "it is in the first free box slot");
    int kept = 0; for (int i = 0; i < PARTY_STORED; i++) if (p.slots[i].level != 12) kept++;
    ck(kept == 5, "the other five are all still there");
    Party q; q.begin();
    ck(q.slots[PARTY_STORED].empty() && q.count() == 5 && q.boxCount() == 1 && q.box[0].level == 12,
       "and it survives a reboot");
    ck(q.fitActiveSlot(nullptr, nullptr) == Party::FIT_NONE, "running it again changes nothing");
  }

  { // box completely full
    Party p; fresh(p);
    for (int i = 0; i < 5; i++) p.add(mk(30 + i, 20 + i));
    p.slots[PARTY_STORED] = mk(35, 15);
    int n = 0;
    auto put = [&](const PartyMon &m) { p.box[n++] = m; };
    for (int i = 0; i < 300; i++) {
      PartyMon m = mk(19, 5);
      if (i == 7) m.level = 4;                       // the weakest plain copy
      if (i == 8) { m.level = 1; m.shiny = 1; }      // weaker still, but shiny
      if (i == 9) { m.level = 2; m.setHeld(heldItemAt(1)); }   // weaker still, holds an item
      put(m);
    }
    for (int i = 0; i < 200; i++) put(mk(16, 9));
    while (n < BOX_SLOTS) put(mk(150, 60));
    ck(p.boxFirstFree() < 0, "(box is full)");
    PartyMon moved, gone;
    uint8_t r = p.fitActiveSlot(&moved, &gone);
    ck(r == Party::FIT_BOXED_DELETED, "a full box releases one");
    ck(gone.dex == 19 && gone.level == 4 && !gone.shiny,
       "the most common low-level species, its weakest ordinary copy");
    ck(moved.dex == 35 && moved.level == 15 && p.slots[PARTY_STORED].empty(), "the weakest banked creature took its place");
    ck(p.box[7].dex == 35 && p.box[7].level == 15, "in the very slot that was freed");
    ck(p.box[8].shiny && p.box[8].level == 1 && p.box[9].held() != ITEM_NONE, "the shiny and the item-holder were spared");
    ck(p.boxCount() == BOX_SLOTS, "the box is still exactly full");
    Party q; q.begin();
    ck(q.box[7].dex == 35 && q.slots[PARTY_STORED].empty() && q.count() == 5, "and it all survives a reboot");
  }

  { // box full and nothing may be released: left alone
    Party p; fresh(p);
    for (int i = 0; i < 5; i++) p.add(mk(30 + i, 20 + i));
    p.slots[PARTY_STORED] = mk(35, 15);
    for (int i = 0; i < BOX_SLOTS; i++) { PartyMon m = mk(19, 5); m.shiny = 1; p.box[i] = m; }
    p.save();
    uint8_t r = p.fitActiveSlot(nullptr, nullptr);
    ck(r == Party::FIT_BLOCKED, "an all-shiny box cannot give way");
    ck(p.slots[PARTY_STORED].dex == 35 && p.count() == 6 && p.boxCount() == BOX_SLOTS, "so nothing at all changed");
  }
  printf("%s\n", bad ? "FAILED" : "ALL PASS");
  return bad ? 1 : 0;
}
