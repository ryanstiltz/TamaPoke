// Care items (fork): Pet::useCareItem() does what CARE_FX says -- the numbers
// the bag's card shows -- and never takes an item it cannot use: not from an
// egg, not food while asleep, not when it would do nothing.
#include "Arduino.h"
#include "Preferences.h"
#include "pet.h"
#include "party.h"
#include "inventory.h"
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

static void fresh(Pet &p) { p.begin(); p.dbgHatchAs(25, false); p.sleeping = false; }

int main(){
  // the catalogue: six care items, usable on the main screen, never in a fight
  {
    bool ok = true;
    for (ItemKey k = IT_SWEETAPPLE; k <= IT_SPONGE; k++)
      if (itemEntry(k).category != IC_CARE || !itemUsableInField(k) || itemUsableInBattle(k) ||
          itemEntry(k).param >= CARE_COUNT || !itemEntry(k).dropWeight || !ITEM_DESC[k][0]) ok = false;
    ck(ok, "care items are field-only, drop, and each has a description");
    bool desc = true;
    for (ItemKey k = 1; k < ITEM_COUNT; k++) if (!ITEM_DESC[k] || !ITEM_DESC[k][0]) desc = false;
    ck(desc, "every item has a description for the bag's card");
  }
  // an apple feeds by exactly what the card says
  {
    Pet p; fresh(p); p.fullness = 20; p.joy = 50;
    ck(p.useCareItem(CARE_APPLE) == Pet::CARE_USED && p.fullness == 20 + CARE_FX[CARE_APPLE].food &&
       p.joy == 50 + CARE_FX[CARE_APPLE].joy, "SWEET APPLE: food and joy as CARE_FX says");
    p.fullness = 100; p.joy = 100;
    ck(p.useCareItem(CARE_APPLE) == Pet::CARE_NO_NEED, "a full, happy pet does not take an apple");
  }
  // the favourite berry gives the bonus; the other does not
  {
    Pet p; fresh(p);
    const uint8_t fav = p.lovesBerry(1) ? CARE_ORAN : CARE_LUM, other = fav == CARE_ORAN ? CARE_LUM : CARE_ORAN;
    p.fullness = 10; p.joy = 10;
    p.useCareItem(fav);
    const bool favOk = p.fullness == 10 + 30 + CARE_FAV_FOOD && p.joy == 10 + 8 + CARE_FAV_JOY && p.berryKnown;
    Pet q; fresh(q); q.fullness = 10; q.joy = 10;
    q.useCareItem(other);
    ck(favOk && q.fullness == 40 && q.joy == 18, "a berry: the favourite's bonus, and only for the favourite");
  }
  // sweet heart: joy, and half the candy's weight
  {
    Pet p; fresh(p); p.joy = 10; p.weight = 10;
    p.useCareItem(CARE_SWEET);
    ck(p.joy == 35 && p.weight == 16, "SWEET HEART: joy +25, weight +6");
  }
  // soap and sponge wash
  {
    Pet p; fresh(p); p.hygiene = 20; p.poops = 2;
    ck(p.useCareItem(CARE_SOAP) == Pet::CARE_USED && p.hygiene == 100 && p.poops == 0, "SOAP: spotless, mess gone");
    ck(p.useCareItem(CARE_SOAP) == Pet::CARE_NO_NEED, "soap on a clean pet is not spent");
    Pet q; fresh(q); q.hygiene = 20; q.poops = 1;
    q.useCareItem(CARE_SPONGE);
    ck(q.hygiene == 80 && q.poops == 0, "SPONGE: hygiene +60, mess gone");
  }
  // fork: the free wash is half a bath, so from filthy it takes two; SOAP is one
  {
    Pet p; fresh(p); p.hygiene = 0; p.poops = 2;
    p.clean();
    ck(p.hygiene == CLEAN_HYG && p.poops == 0, "the free wash: +50 hygiene, and the mess is gone");
    p.clean();
    ck(p.hygiene == 100, "a second wash from filthy is spotless");
    p.clean();
    ck(p.hygiene == 100, "and it never goes past 100");
  }
  // asleep: no food, washing is fine; an egg takes nothing
  {
    Pet p; fresh(p); p.sleeping = true; p.fullness = 10; p.hygiene = 10;
    ck(p.useCareItem(CARE_APPLE) == Pet::CARE_CANT && p.fullness == 10, "no eating while asleep");
    ck(p.useCareItem(CARE_SOAP) == Pet::CARE_USED, "washing while asleep is fine");
    Pet egg; egg.begin(); egg.speciesId = -1; egg.fullness = 10;
    ck(egg.useCareItem(CARE_APPLE) == Pet::CARE_CANT, "an egg takes no care items");
  }
  printf("%s\n", bad ? "FAILURES" : "all good");
  return bad;
}
