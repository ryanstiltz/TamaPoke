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

// Its IVs fixed so its favourite care item is the SPONGE (Pet::favCare), whose
// checks below do not weigh joy: the favourite's extra joy cannot skew them.
static void fresh(Pet &p) {
  p.begin(); p.dbgHatchAs(25, false); p.sleeping = false;
  p.ivAtk = 4; p.ivDef = p.ivSpe = p.ivHp = 0;
  p.careFavKnown = false; p.clearCareBuffs(); p.careFlags = 0;
}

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

  // ---- fork: what the items do beyond the free buttons ----
  {
    Pet p; fresh(p);
    ck(p.favCare() == CARE_SPONGE, "these IVs make the SPONGE its favourite");
    p.energy = 50; p.fullness = 10;
    p.useCareItem(CARE_APPLE);
    ck(p.energy == 65, "SWEET APPLE: energy +15 as well");
    ck(p.lunchMin == CARE_LUNCH_MIN, "and any food is a packed lunch for the next half hour");
    ck(p.careFlags & CF_GUARD, "any care item guards the care streak");
  }
  // Lum halves hunger, Oran halves the joy drain, Soap keeps it fresh: live
  {
    Pet a; fresh(a); Pet b; fresh(b);
    a.fullness = b.fullness = 90; a.joy = b.joy = 90; a.hygiene = b.hygiene = 90; a.poops = b.poops = 0;
    a.fullness = 60; a.useCareItem(CARE_LUM); a.useCareItem(CARE_ORAN); a.hygiene = 50; a.useCareItem(CARE_SOAP);
    ck(a.buffLum == CARE_BUFF_MIN && a.buffOran == CARE_BUFF_MIN && a.buffSoap == CARE_BUFF_MIN, "Lum, Oran and Soap last two hours");
    a.fullness = b.fullness = 90; a.joy = b.joy = 90; a.hygiene = b.hygiene = 90; a.poops = b.poops = 0;
    for (int i = 0; i < 20; i++) { a.dbgTick(); b.dbgTick(); }
    printf("  20 min: with  food %u joy %u hyg %u poops %u | without food %u joy %u hyg %u\n",
           a.fullness, a.joy, a.hygiene, a.poops, b.fullness, b.joy, b.hygiene);
    ck(90 - a.fullness == 20 && 90 - b.fullness == 40, "a Lum Berry: hunger at half speed");
    ck(90 - a.joy <= (90 - b.joy + 1) / 2 + 1 && a.joy > b.joy, "an Oran Berry: the joy drain about halved");
    ck(a.hygiene == 90 && a.poops == 0, "a Soap: no grime and no mess while fresh");
    ck(a.buffLum == CARE_BUFF_MIN - 20, "and they run down a minute at a time");
  }
  // ... but a Lum Berry does not mean more mess: from a full meal down to 40,
  // the poops come out the same with it as without (it rolls half as often
  // for twice as long)
  {
    uint32_t with = 0, without = 0;
    for (int run = 0; run < 400; run++) {
      Pet a; fresh(a); Pet b; fresh(b);
      a.fullness = 60; a.useCareItem(CARE_LUM);
      a.fullness = b.fullness = 100; a.poops = b.poops = 0;
      a.hygiene = b.hygiene = 100; a.energy = b.energy = 100;
      uint32_t pa = 0, pb = 0;
      while (a.fullness > 40) { uint8_t was = a.poops; a.dbgTick(); if (a.poops > was) pa++; a.poops = 0; a.energy = 100; }
      while (b.fullness > 40) { uint8_t was = b.poops; b.dbgTick(); if (b.poops > was) pb++; b.poops = 0; b.energy = 100; }
      with += pa; without += pb;
    }
    printf("  poops from 100 down to 40 fullness, 400 meals: with Lum %u, without %u\n",
           (unsigned)with, (unsigned)without);
    ck(with * 10 < without * 12 && without * 10 < with * 12, "a Lum Berry does not make it poop more");
  }
  // ... and the same while away (the offline catch-up)
  {
    Pet a; fresh(a); Pet b; fresh(b);
    const uint32_t T0 = CLOCK_EPOCH_FLOOR + 1000000UL;
    a.setClock(T0); b.setClock(T0);
    a.fullness = 60; a.useCareItem(CARE_LUM);
    a.fullness = b.fullness = 90; a.joy = b.joy = 90;
    a.syncClock(T0 + 30 * 60); b.syncClock(T0 + 30 * 60);
    printf("  30 min away: with Lum food %u, without %u\n", a.fullness, b.fullness);
    ck(a.fullness > b.fullness && 90 - a.fullness <= (90 - b.fullness) / 2 + 1, "away, a Lum Berry halves the hunger too");
  }
  // the Sweet Heart: the next training session +25%, once
  {
    Pet p; fresh(p); p.ivAtk = 31; p.trAtk = 0; p.joy = 20;
    p.useCareItem(CARE_SWEET);
    ck(p.careFlags & CF_SWEET, "a Sweet Heart is waiting for the next training");
    const uint8_t g = p.trainStrength(40);   // 10 plain
    ck(g == 13 && !(p.careFlags & CF_SWEET), "it gives +25% (10 -> 13) and is spent");
    ck(p.trainStrength(40) == 10, "the session after is plain again");
  }
  // the favourite care item
  {
    Pet p; fresh(p); p.hygiene = 20; p.joy = 40;
    const uint8_t bond0 = p.bond;
    ck(!p.careFavKnown, "the favourite is not known at first");
    p.useCareItem(CARE_SPONGE);
    ck(p.lastCareFav && p.careFavKnown, "using it finds it");
    ck(p.joy == 40 + CARE_FAV_ITEM_JOY, "and it is happier for it (+10 joy)");
    ck(p.bond == bond0 + 3 + CARE_FAV_ITEM_BOND, "and the bond grows more (+3 +2)");
    Pet q; fresh(q); q.joy = 40; q.fullness = 10;
    q.useCareItem(CARE_APPLE);
    ck(!q.lastCareFav && !q.careFavKnown && q.joy == 45, "another item is just itself");
    PartyMon m = p.toPartyMon();
    ck(m.careFav(), "the find is kept with the individual (PM_CAREFAV)");
  }
  // the streak guard: one missed day forgiven
  {
    Pet p; fresh(p);
    const uint32_t D = 20000;
    p.dbgSetSeen(D * 86400UL + 36000); p.lastCareDay = 0; p.streak = 0; p.careFlags = 0;
    p.clean();                                      // the day's care (the free wash)
    ck(p.streak == 1 && !(p.careFlags & CF_GUARD), "day 1: streak 1, and a free wash guards nothing");
    p.fullness = 10; p.useCareItem(CARE_APPLE);     // guarded
    p.dbgSetSeen((D + 2) * 86400UL + 36000);        // a day missed
    p.clean();
    ck(p.streak == 2 && !(p.careFlags & CF_GUARD), "a missed day with the guard: the streak carries on, the guard is spent");
    p.dbgSetSeen((D + 4) * 86400UL + 36000);        // another missed, unguarded
    p.clean();
    ck(p.streak == 1, "a missed day without it: the streak starts over");
  }
  // the packed lunch and the Sponge on an Adventure
  {
    uint32_t plain = 0, lunch = 0;
    for (uint32_t r = 0; r < 40000; r++) {
      ItemKey ex[ADV_EXTRA_MAX];
      plain += advRollExtras(ADV_SITE_FOREST, 30, r * 2654435761u, ex, false);
      lunch += advRollExtras(ADV_SITE_FOREST, 30, r * 2654435761u, ex, true);
    }
    printf("  half-hour trip extras: plain %.2f, with lunch %.2f\n", plain / 40000.0, lunch / 40000.0);
    ck(lunch > plain * 13 / 10, "a packed lunch brings noticeably more extra finds");
    Pet p; fresh(p); p.energy = 90; p.lastSeenEpoch = 1765000000u; p.hygiene = 30;
    p.useCareItem(CARE_SPONGE);
    ck(p.spongeMin == CARE_SPONGE_MIN, "a Sponge is good for the next half hour");
    p.advStart(ADV_SITE_COAST, 60, 1765000000u, 1, 2, 3);
    ck(p.advGoal() == 750 && p.spongeMin == 0, "the trip's walk goal is a quarter shorter (1,000 -> 750), and it is spent");
    ItemKey out[ADV_GOT_MAX];
    p.advClaim(1765000000u + 3700, out);
    ck(!(p.careFlags & CF_TRIP_SPONGE), "and gone when the trip is over");
  }
  printf("%s\n", bad ? "FAILURES" : "all good");
  return bad;
}
