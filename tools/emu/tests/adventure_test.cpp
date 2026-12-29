// Adventure (fork): the trip rules in adventure.h and on Pet. What matters is
// that a trip costs what the hub says, comes back with a real bag item, that
// the walk bonus only counts steps taken while away, and that neither a reboot
// nor a clock set backwards can reroll or stretch a trip. Fork: today's find
// moves between the destinations day by day, and a long trip now and then
// brings back a piece for the room, the kind of thing found there.
#include "Arduino.h"
#include "Preferences.h"
#include "pet.h"
#include "party.h"
#include "room.h"
#include <cstdio>
#include <set>
#ifndef TAMA_NATIVE_TEST
uint32_t g_seed=11; FakeSerial Serial; FakeESP ESP; FakeWire Wire;
volatile int g_touchX=0,g_touchY=0; volatile bool g_touchDown=false; bool wasPressed=false;
uint32_t millis(){return 0;} void FakeESP::restart(){exit(0);}
int FakeSerial::available(){return 0;} String FakeSerial::readStringUntil(char){return String("");}
void sfxPlay(uint8_t){}
#endif
static int bad=0;
static void ck(bool ok,const char*w){printf("%s  %s\n",ok?"PASS":"FAIL",w); if(!ok)bad++;}

static const uint32_t NOW = 1765000000u;

int main(){
  // --- the tables: every roll is a real item, and long trips add the rare rows
  {
    bool allValid = true, masterShort = false, masterLong = false;
    for (uint8_t s = 0; s < ADV_SITE_COUNT; s++)
      for (uint8_t d = 0; d < ADV_DUR_COUNT; d++)
        for (uint32_t r = 0; r < 65536; r++) {
          ItemKey k = advRollFind(s, ADV_MINUTES[d], (uint16_t)r);
          if (!itemValid(k)) allValid = false;
          if (k == IT_MASTERBALL) (ADV_MINUTES[d] < 60 ? masterShort : masterLong) = true;
        }
    ck(allValid, "every site, length and roll gives a real bag item");
    ck(!masterShort && masterLong, "the Master Ball only turns up on hour-long forest trips");
    int p15 = 0, p60 = 0;
    for (uint32_t r = 0; r < 65536; r++) {
      p15 += advRollFind(ADV_SITE_VOLCANO, 15, (uint16_t)r) == IT_PROTEIN;
      p60 += advRollFind(ADV_SITE_VOLCANO, 60, (uint16_t)r) == IT_PROTEIN;
    }
    printf("  volcano Protein: 15 min %d%%, 60 min %d%%\n", p15 * 100 / 65536, p60 * 100 / 65536);
    ck(p60 > p15 * 2, "longer trips to a training ground bring its vitamin far more often");
    ck(advRollFind(ADV_SITE_COUNT, 30, 5) == ITEM_NONE && advRollFind(0, 20, 5) == ITEM_NONE,
       "an unknown site or trip length finds nothing");
    ck(advEnergyCost(15) == 12 && advEnergyCost(30) == 20 && advEnergyCost(60) == 32, "energy 12 / 20 / 32");
    ck(advStepGoal(15) == 250 && advStepGoal(30) == 500 && advStepGoal(60) == 1000, "walk goals 250 / 500 / 1000");
  }

  // --- extra finds: more, and more often, the longer the trip
  {
    uint32_t tot[ADV_DUR_COUNT] = {}, lo[ADV_DUR_COUNT], hi[ADV_DUR_COUNT] = {};
    bool valid = true;
    const uint32_t N = 60000;
    for (uint8_t d = 0; d < ADV_DUR_COUNT; d++) {
      lo[d] = 99;
      for (uint32_t r = 0; r < N; r++) {
        ItemKey ex[ADV_EXTRA_MAX] = {};
        uint8_t n = advRollExtras(ADV_SITE_FOREST, ADV_MINUTES[d], r * 2654435761u, ex);
        for (uint8_t i = 0; i < n; i++) if (!itemValid(ex[i])) valid = false;
        tot[d] += n; if (n < lo[d]) lo[d] = n; if (n > hi[d]) hi[d] = n;
      }
      printf("  extras %u min: avg %.2f, %u..%u\n", ADV_MINUTES[d], tot[d] / (double)N, lo[d], hi[d]);
    }
    ck(valid, "every extra find is a real bag item");
    ck(lo[0] == 0 && hi[0] == 1 && lo[1] == 0 && hi[1] == 2 && lo[2] == 1 && hi[2] == 2,
       "15 min: 0-1 extra, 30 min: 0-2, an hour: 1-2");
    ck(tot[0] * 100 / N >= 30 && tot[0] * 100 / N <= 40, "a 15-minute trip brings an extra about 35% of the time");
    ck(tot[1] * 100 / N >= 66 && tot[1] * 100 / N <= 78, "a half hour, about 0.7 extra on average");
    ck(tot[2] * 100 / N >= 134 && tot[2] * 100 / N <= 146, "an hour, about 1.4 extra on average");
    for (uint8_t d = 0; d < ADV_DUR_COUNT; d++)
      ck(advExtraMin(d) == lo[d] && advExtraMax(d) == hi[d], "the cards' finds range matches the rolls");
    ItemKey ex[ADV_EXTRA_MAX] = {};
    ck(advRollExtras(ADV_SITE_COUNT, 60, 1, ex) == 0 && advRollExtras(0, 20, 1, ex) == 0, "no extras for a bad site or length");
  }

  // --- who can go
  {
    Pet p; p.begin(); p.dbgHatchAs(25, false); p.sleeping = false; p.energy = 25;
    ck(p.advCanStart(30, 0) == ADV_NO_CLOCK, "no trip without a clock");
    ck(p.advCanStart(60, NOW) == ADV_TIRED, "an hour needs 32 energy");
    ck(p.advCanStart(30, NOW) == ADV_OK, "half an hour on 25 energy is fine");
    p.sleeping = true;
    ck(p.advCanStart(30, NOW) == ADV_BUSY, "not while asleep");
    Pet e; e.begin(); e.dbgHatchAs(25, false); e.speciesId = -1; e.sleeping = false; e.energy = 90;
    ck(e.isEgg() && e.advCanStart(15, NOW) == ADV_BUSY, "an egg stays home");
  }

  // --- a trip, start to chest
  {
    Pet p; p.begin(); p.dbgHatchAs(25, false); p.sleeping = false; p.energy = 50;
    p.lastSeenEpoch = NOW;
    ck(p.advStart(ADV_SITE_COAST, 30, NOW, 100, 200, 0), "it sets off");
    ck(p.energy == 30, "and pays its 20 energy");
    ck(p.advEnd == NOW + 1800 && p.advActive(NOW + 60) && !p.advReady(NOW + 60), "for exactly 30 minutes");
    ck(itemValid(p.advFind) && itemValid(p.advBonus), "both finds are rolled at the start");
    ck(p.advCanStart(15, NOW) == ADV_AWAY, "one trip at a time");
    ItemKey out[ADV_GOT_MAX];
    ck(p.advClaim(NOW + 60, out) == 0 && p.advOnTrip(), "nothing to open before it is back");

    p.lastSeenEpoch = NOW + 300;
    p.addSteps(320);
    p.addSteps(400);
    ck(p.advSteps == 500, "steps while away count toward the bonus, capped at the goal");
    ck(p.advBonusEarned(), "500 steps earns the half-hour bonus");

    p.advTick(NOW - 86400);   // the clock jumps back a day
    ck(p.advEnd <= NOW - 86400 + 1800, "a clock set backwards cannot stretch the trip");
    p.advEnd = NOW + 1800;

    p.lastSeenEpoch = NOW + 1900;
    uint16_t before = p.advSteps;
    p.addSteps(50);
    ck(p.advSteps == before, "steps after it is back do not count");
    ItemKey f = p.advFind, b = p.advBonus;
    p.advExtra[0] = IT_SOAP; p.advExtra[1] = IT_POTION;   // as if the roll had brought two extras
    uint8_t n = p.advClaim(NOW + 1900, out);
    ck(n == 4 && out[0] == f && out[1] == IT_SOAP && out[2] == IT_POTION && out[3] == b,
       "it brings the find, its extras, and the walk bonus last");
    ck(p.advExtra[0] == ITEM_NONE && p.advExtra[1] == ITEM_NONE, "and the extras are cleared with the trip");
    ck(!p.advOnTrip() && p.advTrips == 1 && p.advFind == ITEM_NONE, "and the trip is done and counted");
  }

  // --- no bonus without the walk
  {
    Pet p; p.begin(); p.dbgHatchAs(25, false); p.sleeping = false; p.energy = 90;
    p.advStart(ADV_SITE_FOREST, 15, NOW, 1, 2, 0);
    p.advExtra[0] = p.advExtra[1] = ITEM_NONE;
    p.lastSeenEpoch = NOW + 60;
    p.addSteps(249);
    ItemKey out[ADV_GOT_MAX];
    ck(p.advClaim(NOW + 900, out) == 1, "249 of 250 steps: just the one find");
  }

  // --- an hour's trip always brings at least two
  {
    Pet p; p.begin(); p.dbgHatchAs(25, false); p.sleeping = false; p.energy = 90;
    p.lastSeenEpoch = NOW;
    ck(p.advStart(ADV_SITE_MOUNTAIN, 60, NOW, 7, 8, 12345), "an hour's trip sets off");
    ck(itemValid(p.advExtra[0]), "with an extra find rolled at the start");
    ItemKey out[ADV_GOT_MAX];
    ck(p.advClaim(NOW + 3700, out) >= 2, "and comes back with two or more");
  }
  // --- an hour away is not an hour of neglect: needs drop slowly, with floors,
  // and nothing counts against your care, on the device or with it switched off
  {
    const uint32_t LATER = CLOCK_EPOCH_FLOOR + 86400u * 30;   // a clock the device would believe
    auto fresh = [LATER](Pet &p) {
      p.begin(); p.dbgHatchAs(25, false); p.sleeping = false;
      p.fullness = p.joy = p.hygiene = 100; p.energy = 90; p.poops = 0;
      p.careMistakes = 0; p.bond = 50;
      p.buffLum = p.buffOran = p.buffSoap = 0;
      p.advEnd = 0; p.advAway = false;   // the fake NVS is shared: not the last test's trip
      p.lastSeenEpoch = LATER;
    };
    Pet home; fresh(home);
    uint32_t ms = 0;
    for (int m = 0; m < 60; m++) { ms += PET_TICK_MS; home.update(ms); }
    printf("  an hour at home: food %u joy %u hyg %u nrg %u\n", home.fullness, home.joy, home.hygiene, home.energy);

    Pet p; fresh(p);
    ck(p.advStart(ADV_SITE_MOUNTAIN, 60, LATER, 7, 8, 12345), "an hour's trip sets off");
    const uint8_t e0 = p.energy;
    p.buffSoap = 30;
    ms = 0;
    for (int m = 0; m < 60; m++) { ms += PET_TICK_MS; p.advTick(LATER + m * 60); p.update(ms); }
    printf("  an hour away:    food %u joy %u hyg %u nrg %u\n", p.fullness, p.joy, p.hygiene, p.energy);
    ck(p.fullness >= 70 && p.joy >= 80 && p.hygiene >= 75, "away an hour, the needs drop slowly");
    ck(p.fullness > home.fullness && p.joy > home.joy && p.hygiene > home.hygiene, "far slower than an hour at home");
    ck(p.energy == e0, "and the trip's energy was paid when it set off");
    ck(p.poops == 0 && p.careMistakes == 0 && p.bond == 50, "no mess, no care mistake, no cooler bond");
    ck(p.buffSoap == 30, "and the care items' effects wait for it to come home");
    p.advTick(LATER + 3700);
    ck(!p.advAway, "back home, it is not away any more");
    ms += PET_TICK_MS; p.update(ms);
    ck(p.buffSoap == 29, "and the effects run again");

    // starting low: a trip never takes a need past its floor
    Pet q; fresh(q);
    q.fullness = 45; q.joy = 52; q.hygiene = 41;
    q.advStart(ADV_SITE_FOREST, 60, LATER, 1, 2, 0);
    ms = 0;
    for (int m = 0; m < 60; m++) { ms += PET_TICK_MS; q.advTick(LATER + m * 60); q.update(ms); }
    ck(q.fullness == 40 && q.joy == 50 && q.hygiene == 40 && !q.inTotalNeglect(), "low to start with: it stops at the floors");

    // the same trip with the device off the whole time
    Pet r; fresh(r);
    r.advStart(ADV_SITE_COAST, 60, LATER, 3, 4, 0);
    const uint8_t er = r.energy;
    r.syncClock(LATER + 3600);
    printf("  an hour away, switched off: food %u joy %u hyg %u nrg %u\n", r.fullness, r.joy, r.hygiene, r.energy);
    ck(r.fullness >= 70 && r.joy >= 80 && r.hygiene >= 75 && r.energy == er && r.poops == 0,
       "switched off for the trip: the same gentle hour");
    // switched off for two hours: one away, one at home
    Pet t; fresh(t);
    t.advStart(ADV_SITE_COAST, 60, LATER, 3, 4, 0);
    t.syncClock(LATER + 7200);
    ck(t.fullness < r.fullness && t.energy < er, "and the hour after it is back counts as home");
  }

  // --- today's find (fork)
  {
    bool distinct = true, inPool = true;
    int same = 0, gbSites = 0;
    bool gbAt[ADV_SITE_COUNT] = {};
    std::set<int> seen[ADV_SITE_COUNT];
    const uint32_t d0 = NOW / 86400;
    for (uint32_t d = d0; d < d0 + 365; d++) {
      for (uint8_t s = 0; s < ADV_SITE_COUNT; s++) {
        const uint8_t i = advSpecialIdx(d, s);
        if (i >= ADV_SPECIAL_COUNT) inPool = false;
        for (uint8_t t = 0; t < s; t++) if (advSpecialIdx(d, t) == i) distinct = false;
        if (d > d0 && advSpecialIdx(d - 1, s) == i) same++;
        if (ADV_SPECIALS[i].item == IT_GREATBALL) gbAt[s] = true;
        seen[s].insert(i);
      }
    }
    for (uint8_t s = 0; s < ADV_SITE_COUNT; s++) gbSites += gbAt[s];
    ck(inPool && distinct, "every day, each destination has its own find from the pool, no two the same");
    ck(gbSites == ADV_SITE_COUNT, "over a year the Great Balls turn up at every destination");
    bool varied = true;
    for (uint8_t s = 0; s < ADV_SITE_COUNT; s++) if (seen[s].size() < ADV_SPECIAL_COUNT) varied = false;
    ck(varied, "and every destination has every find in the pool some day");
    printf("      the same find two days running: %d of %d\n", same, 364 * ADV_SITE_COUNT);
    ck(same < 364 * ADV_SITE_COUNT / 8, "it changes from one day to the next");
    bool allItems = true;
    for (uint8_t i = 0; i < ADV_SPECIAL_COUNT; i++) if (!itemValid(ADV_SPECIALS[i].item) || !ADV_SPECIALS[i].weight) allItems = false;
    ck(allItems, "the pool is real bag items");
    // it is much more likely there
    const uint8_t gi = 0;   // GREAT BALL
    int plain = 0, today = 0;
    for (uint32_t r = 0; r < 65536; r++) {
      plain += advRollFind(ADV_SITE_VOLCANO, 15, (uint16_t)r) == IT_GREATBALL;
      today += advRollFind(ADV_SITE_VOLCANO, 15, (uint16_t)r, gi) == IT_GREATBALL;
    }
    printf("      volcano, 15 min: a Great Ball %.1f%% usually, %.1f%% on its day\n", plain / 655.36, today / 655.36);
    ck(plain == 0 && today > 65536 / 4, "a Volcano that never has Great Balls has them a quarter of the time on their day");
    // a trip fixes the day it set off on
    Pet p; p.begin(); p.dbgHatchAs(25, false); p.sleeping = false; p.energy = 90; p.advEnd = 0; p.advAway = false;
    ck(p.advStart(ADV_SITE_MOUNTAIN, 15, NOW, 0, 0, 0) && p.advFind == advSpecialItem(NOW / 86400, ADV_SITE_MOUNTAIN),
       "a trip rolls today's find with the rest");
  }

  // --- furniture from a long trip (fork)
  {
    ck(advFurnPct(15, false) == 0 && advFurnPct(30, false) == 4 && advFurnPct(60, false) == 10,
       "a piece without walking: never on a short trip, rarely on a long one");
    ck(advFurnPct(15, true) == 50 && advFurnPct(30, true) == 50 && advFurnPct(60, true) == 50,
       "walked it (the walk bonus): a coin toss, on any trip");
    ck(advFurnPct(20, false) == 0, "and not on a trip of no length");
    bool real = true, disjoint = true;
    std::set<uint16_t> all;
    for (uint8_t s = 0; s < ADV_SITE_COUNT; s++) {
      const uint16_t *pool;
      const uint8_t n = roomTripPool(s, &pool);
      if (n < 10) real = false;
      for (uint8_t i = 0; i < n; i++) {
        if (!furnValid(pool[i]) || furnIsDoll(pool[i]) || pool[i] == FURN_GOLD_TROPHY || pool[i] == FURN_SILVER_TROPHY ||
            pool[i] == FURN_WALNUT_BADGE_CASE)
          real = false;
        if (!all.insert(pool[i]).second) disjoint = false;
      }
    }
    ck(real, "each destination has ten or more pieces, none of them a trophy or the badge case");
    // the themed sets: every place has one or more, a whole room's worth each
    bool sets = true, whole = true, unrewarded = true;
    for (uint8_t s = 0; s < ADV_SITE_COUNT; s++) if (roomTripThemeIdx(s) >= roomThemeCount()) sets = false;
    if (roomTripThemeIdx(ADV_SITE_COUNT) != 0xFF) sets = false;
    for (uint8_t th = 0; th < roomThemeCount(); th++) {
      const uint16_t *t;
      const uint8_t tn = roomThemePieces(th, &t);
      if (tn == 0 || roomThemeSite(th) >= ADV_SITE_COUNT) sets = false;
      bool paper = false, trim = false, ground = false, sit = false;
      for (uint8_t i = 0; i < tn; i++) {
        if (!furnValid(t[i])) sets = false;
        if (!all.insert(t[i]).second) disjoint = false;
        for (uint8_t r = 0; r < roomRewardCount(); r++) if (roomRewardEntry(r) == t[i]) unrewarded = false;
        const uint8_t c = furnCat(t[i]);
        paper |= c == FC_WALLPAPER; trim |= c == FC_TRIM; ground |= c == FC_FLOOR; sit |= c == FC_CHAIR;
      }
      if (tn && !(paper && trim && ground && sit && tn >= 10)) whole = false;
    }
    ck(sets, "a themed set at every destination (three indoor, two outdoor), each at a real place");
    ck(whole, "each set is a whole look: its own wallpaper, trim, floor, a seat, ten pieces or more");
    ck(unrewarded, "and its pieces are found on trips, never won");
    bool signs = true;
    for (uint8_t th = 0; th < roomThemeCount(); th++) {
      const uint16_t *t;
      const uint8_t tn = roomThemePieces(th, &t);
      if (tn && (tn <= ROOM_THEME_SIGN || furnApplied(t[ROOM_THEME_SIGN]))) signs = false;
    }
    ck(signs, "each set's sign piece (on the Adventure card) is a piece, not a wallpaper, trim or floor");
    ck(disjoint, "and no piece is in two places");
    ck(roomTripPiece(ADV_SITE_COUNT, 1) == FURN_NONE, "a bad destination: nothing");
    roomClearAll();
    const uint16_t *pool;
    const uint8_t n = roomTripPool(ADV_SITE_SNOW, &pool);
    const uint16_t *snowSet;
    const uint8_t sn = roomTripTheme(ADV_SITE_SNOW, &snowSet);
    for (uint8_t i = 0; i < sn; i++) furnGive(snowSet[i]);   // its set already whole
    for (uint8_t i = 0; i < n; i++) if (i != 3) furnGive(pool[i]);
    bool fresh1 = true;
    for (uint32_t r = 0; r < 50; r++) if (roomTripPiece(ADV_SITE_SNOW, r * 7919u) != pool[3]) fresh1 = false;
    ck(fresh1, "the one piece you do not have yet, while there is one");
    furnGive(pool[3]);
    bool any = true;
    for (uint32_t r = 0; r < 50; r++) {
      const uint16_t k = roomTripPiece(ADV_SITE_SNOW, r * 7919u);
      bool in = false;
      for (uint8_t i = 0; i < n; i++) in |= pool[i] == k;
      for (uint8_t i = 0; i < sn; i++) in |= snowSet[i] == k;
      if (!in) any = false;
    }
    ck(any, "then another of the place's own (its set's included)");
    roomClearAll();
    {   // a place with a set: mostly the set while it is not complete
      const uint16_t *fp, *ft;
      roomSetTripDay(0);
      const uint8_t firstIdx = roomTripThemeIdx(ADV_SITE_FOREST);
      const uint8_t fn = roomTripPool(ADV_SITE_FOREST, &fp), tn = roomTripTheme(ADV_SITE_FOREST, &ft);
      auto inSet = [&](uint16_t k) { for (uint8_t i = 0; i < tn; i++) if (ft[i] == k) return true; return false; };
      auto inPool = [&](uint16_t k) { for (uint8_t i = 0; i < fn; i++) if (fp[i] == k) return true; return false; };
      int set = 0, other = 0, bad2 = 0;
      for (uint32_t r = 0; r < 3000; r++) {
        const uint16_t k = roomTripPiece(ADV_SITE_FOREST, r * 2654435761u);
        if (inSet(k)) set++; else if (inPool(k)) other++; else bad2++;
      }
      ck(!bad2 && set == 3000 && other == 0, "a place with a set: always its set while it is not complete");
      ck(roomTripThemeOwned(ADV_SITE_FOREST) == 0, "none of the set owned yet");
      bool backFirst = true, allBack = true;
      for (uint32_t r = 0; r < 3000; r++) if (!furnApplied(roomTripPiece(ADV_SITE_FOREST, r * 2654435761u))) allBack = false;
      for (int got = 0; got < 3; got++) {   // the backdrop, one trip at a time
        const uint16_t k = roomTripPiece(ADV_SITE_FOREST, 12345u + got * 777u);
        if (!furnApplied(k)) backFirst = false;
        furnGive(k);
      }
      ck(allBack, "a set begun: its wallpaper, trim and floor come first");
      ck(backFirst && roomTripThemeOwned(ADV_SITE_FOREST) == 3, "three trips: the whole backdrop");
      ck(!furnApplied(roomTripPiece(ADV_SITE_FOREST, 99u)), "then the pieces");
      for (uint8_t i = 0; i < fn; i++) furnGive(fp[i]);
      for (uint8_t i = 0; i + 1 < tn; i++) if (!furnOwned(ft[i])) furnGive(ft[i]);
      ck(roomTripThemeOwned(ADV_SITE_FOREST) == tn - 1, "all but one of the set owned");
      bool last = true;
      for (uint32_t r = 0; r < 60; r++) if (roomTripPiece(ADV_SITE_FOREST, r * 7919u) != ft[tn - 1]) last = false;
      ck(last, "and the set's last piece, while it is missing");
      furnGive(ft[tn - 1]);
      {   // fork (2026-12-28): the forest has a second set; one whole, the day brings the other
        const uint8_t second = roomTripThemeIdx(ADV_SITE_FOREST);
        ck(second != firstIdx && second < roomThemeCount() && roomThemeSite(second) == ADV_SITE_FOREST,
           "the first set whole: the place's other set is the one it brings");
        const uint16_t *st;
        const uint8_t sn2 = roomThemePieces(second, &st);
        for (uint8_t i = 0; i < sn2; i++) furnGive(st[i]);
        roomSetTripDay(0);
      }
      bool setSeen = false, poolSeen = false;
      for (uint32_t r = 0; r < 300; r++) {
        const uint16_t k = roomTripPiece(ADV_SITE_FOREST, r * 2654435761u);
        setSeen |= inSet(k); poolSeen |= inPool(k);
      }
      ck(setSeen && poolSeen, "everything owned: a copy of anything the place has, the set's pieces too");
      roomClearAll();
    }
    {   // fork (2026-12-28): a place with several sets brings one a day
      auto day = [&](uint32_t d) { roomSetTripDay(d); return roomTripThemeIdx(ADV_SITE_FOREST); };
      const uint8_t d0 = day(0), d1 = day(1);
      ck(d0 != d1 && roomThemeSite(d0) == ADV_SITE_FOREST && roomThemeSite(d1) == ADV_SITE_FOREST,
         "two sets at the forest: one day brings one, the next the other");
      ck(day(2) == d0 && day(3) == d1 && day(20000) == d0 && day(20001) == d1, "and they keep taking turns, by the day number");
      ck(day(7) == day(7), "the same day, the same set");
      for (uint32_t d = 0; d < 6; d++) {
        roomSetTripDay(d);
        const uint16_t *t;
        const uint8_t tn2 = roomTripTheme(ADV_SITE_FOREST, &t);
        bool all = tn2 > 0;
        for (uint32_t r = 0; r < 200; r++) {
          const uint16_t k = roomTripPiece(ADV_SITE_FOREST, r * 2654435761u);
          bool in = false;
          for (uint8_t i = 0; i < tn2; i++) in |= t[i] == k;
          // the day's set while it is not whole (back before pieces, as ever); never the other one's
          if (r < 3 && !in) all = false;
        }
        ck(all, "the day's set is the one a trip brings first (its backdrop)");
      }
      // a set whole is skipped: its day brings the other
      const uint16_t *w;
      const uint8_t wn = roomThemePieces(d0, &w);
      for (uint8_t i = 0; i < wn; i++) furnGive(w[i]);
      ck(day(0) == d1 && day(1) == d1 && day(2) == d1, "a set you have whole is not offered again while the other is open");
      roomSetTripDay(0);
      roomClearAll();
    }
  }

  // --- fork (2026-12-19): a creature just back from a trip is not marked down for the energy
  // the trip cost it. Nothing counts while it is away, and nothing for TRIP_GRACE_MIN awake
  // minutes after it is home; after that the rule is the ordinary one.
  {
    Pet p; p.begin(); p.dbgHatchAs(25, false); p.sleeping = false; p.setClock(NOW);
    while (p.hasLearnOffer()) p.declineLearn();
    p.fullness = p.joy = p.hygiene = 90;
    p.energy = 5;
    const uint8_t base = p.careMistakes;
    p.dbgTick();
    ck(p.careMistakes == base + 1, "at home, energy 5: a care mistake (the ordinary rule)");

    p.energy = 0;
    p.advAway = true;
    for (int i = 0; i < 5; i++) p.dbgTick();
    ck(p.careMistakes == base + 1 && p.tripGrace == TRIP_GRACE_MIN, "away on a trip at energy 0: nothing counted, and the grace is set");

    p.advAway = false;
    for (int i = 0; i < TRIP_GRACE_MIN - 1; i++) { p.energy = 0; p.fullness = p.joy = p.hygiene = 90; p.dbgTick(); }
    ck(p.careMistakes == base + 1, "home again, still worn out: no mistake through the first 29 minutes");

    // the ordinary rule is back after the grace (a fresh creature, so the first one's hour-long cooldown is not in the way)
    Pet r; r.begin(); r.dbgHatchAs(25, false); r.sleeping = false; r.setClock(NOW);
    while (r.hasLearnOffer()) r.declineLearn();
    r.fullness = r.joy = r.hygiene = 90; r.energy = 0;
    r.advAway = true; r.dbgTick(); r.advAway = false;
    const uint8_t rb = r.careMistakes;
    for (int i = 0; i < TRIP_GRACE_MIN - 1; i++) { r.energy = 0; r.fullness = r.joy = r.hygiene = 90; r.dbgTick(); }
    const bool quiet = r.careMistakes == rb;
    r.energy = 0; r.fullness = r.joy = r.hygiene = 90;
    r.dbgTick();
    ck(quiet && r.careMistakes == rb + 1, "then, a worn-out creature left alone is marked down as ever");

    // rested in time: no mistake at all
    Pet q; q.begin(); q.dbgHatchAs(25, false); q.sleeping = false; q.setClock(NOW);
    while (q.hasLearnOffer()) q.declineLearn();
    q.fullness = q.joy = q.hygiene = 90; q.energy = 0;
    q.advAway = true; q.dbgTick(); q.advAway = false;
    const uint8_t qb = q.careMistakes;
    q.sleeping = true;
    for (int i = 0; i < 15; i++) q.dbgTick();   // put to bed: energy comes back
    q.sleeping = false;
    for (int i = 0; i < 60; i++) { q.fullness = q.joy = q.hygiene = 90; q.dbgTick(); }
    ck(q.careMistakes == qb && q.energy > 10, "put to bed on getting home: no mistake, ever");
  }

  printf(bad ? "FAILURES: %d\n" : "all good\n", bad);
  return bad ? 1 : 0;
}
