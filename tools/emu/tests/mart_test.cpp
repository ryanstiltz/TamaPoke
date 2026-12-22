// The Poke Mart (fork), as LOGIC: mart.cpp against the real bag and room.
// Prices by rarity, the day's offers (the same for everyone, never a trophy),
// what may be spent as "any", auto-fill, every reason a trade is refused, and
// a trade itself: what goes, what comes, once a day, saved.
#include "Arduino.h"
#include "Preferences.h"
#include "pet.h"
#include "party.h"
#include "inventory.h"
#include "tower.h"
#include "challenge.h"
#include "room.h"
#include "mart.h"
#include <cstdio>
#include <cstring>
#ifndef TAMA_NATIVE_TEST
uint32_t g_seed = 11; FakeSerial Serial; FakeESP ESP; FakeWire Wire;
volatile int g_touchX = 0, g_touchY = 0; volatile bool g_touchDown = false; bool wasPressed = false;
uint32_t millis() { return 0; }
void FakeESP::restart() { exit(0); }
int FakeSerial::available() { return 0; } String FakeSerial::readStringUntil(char) { return String(""); }
void sfxPlay(uint8_t) {}
#endif

static int bad = 0;
static void ck(bool ok, const char *w) { printf("%s  %s\n", ok ? "PASS" : "FAIL", w); if (!ok) bad++; }

static void fillBag() {
  bag.clear();
  bag.add(IT_POKEBALL, 14); bag.add(IT_GREATBALL, 15); bag.add(IT_ULTRABALL, 9); bag.add(IT_MASTERBALL, 2);
  bag.add(IT_POTION, 27); bag.add(IT_SUPERPOTION, 18); bag.add(IT_HYPERPOTION, 6); bag.add(IT_FULLHEAL, 9);
  bag.add(IT_PROTEIN, 10); bag.add(IT_IRON, 8); bag.add(IT_CARBOS, 3); bag.add(IT_SWEETAPPLE, 5);
  bag.add(IT_ORANBERRY, 13); bag.add(IT_LUMBERRY, 2); bag.add(IT_SWEETHEART, 4); bag.add(IT_SOAP, 3);
  bag.add(IT_SPONGE, 2); bag.add(IT_JUDGELENS, 1); bag.add(IT_SITRUSBERRY, 1); bag.add(IT_FOCUSSASH, 1);
}
static uint16_t bagTotal() { uint16_t t = 0; for (ItemKey k = 1; k < ITEM_COUNT; k++) t += bag.count(k); return t; }

int main() {
  Pet p; p.begin();
  towerBindPet(&p); towerBegin(); towerClearAll();
  challengeBegin(); challengeClearAll();
  roomBindPet(&p); roomBegin(); roomClearAll();
  bag.begin();
  martBegin(); martClearAll();

  // ---- prices by rarity
  ck(martTierOfItem(IT_POKEBALL) == MT_COMMON && martTierOfItem(IT_POTION) == MT_COMMON &&
     martTierOfItem(IT_GREATBALL) == MT_COMMON, "balls and potions are common: spent, never sold");
  ck(martTierOfItem(IT_JUDGELENS) == MT_UNCOMMON && martTierOfItem(IT_SUPERPOTION) == MT_UNCOMMON,
     "the Judge Lens and Super Potion are uncommon");
  ck(martTierOfItem(IT_ULTRABALL) == MT_RARE && martTierOfItem(IT_SITRUSBERRY) == MT_RARE, "Ultra Ball and Sitrus: rare");
  ck(martTierOfItem(IT_HYPERPOTION) == MT_VERY && martTierOfItem(IT_QUICKCLAW) == MT_VERY, "Hyper Potion, Quick Claw: very rare");
  ck(martTierOfItem(IT_MASTERBALL) == MT_TOP && martTierOfItem(IT_LEFTOVERS) == MT_TOP, "Master Ball, Leftovers: the top");
  ck(martTierOfItem(ITEM_NONE) == MT_NONE, "nothing is not for sale");

  // ---- what is never sold: trophies, dolls, hidden and pack pieces
  ck(!martFurnSold(FURN_GOLD_TROPHY) && !martFurnSold(FURN_RED_PENNANT), "a trophy or a pennant is never for sale");
  ck(!martFurnSold(FURN_OAK_ORANGE_TREE) && !martFurnSold(FURN_OAK_WRITING_DESK), "nor a hidden piece, nor a pack piece");
  ck(!martFurnSold(FURN_WALNUT_BADGE_CASE), "nor the badge case");
  ck(martFurnSold(FURN_OAK_CHAIR) && martFurnPrice(FURN_OAK_CHAIR) == 15, "a chair: 15");
  ck(martFurnPrice(FURN_PINK_BED) == 25 && martFurnPrice(FURN_ROSE_FLORAL_WALL) == 25, "a bed or a wallpaper: 25");

  // ---- a year of offers
  {
    bool same = true, valid = true, slots = true, keys = true, lens = false, master = false, leftovers = false,
         varied = false, trophy = false, balls = true;
    int great = 0, ultra = 0;
    MartOffer prev[MART_OFFERS];
    for (uint32_t d = 20000; d < 20365; d++) {
      MartOffer a[MART_OFFERS], b[MART_OFFERS];
      martOffers(d, a);
      martOffers(d, b);
      if (memcmp(a, b, sizeof(a))) same = false;
      if (d > 20000 && memcmp(a, prev, sizeof(a))) varied = true;
      memcpy(prev, a, sizeof(a));
      for (int i = 0; i < MART_OFFERS; i++) {
        const MartOffer &o = a[i];
        if (o.kind == MO_NONE || !o.base || !o.key) valid = false;
        if (o.key == IT_MASTERBALL || o.key == IT_JUDGELENS) keys = false;
        if (o.kind == MO_ITEM && (o.key == o.what || (i != MART_BALL_SLOT && martTierOfItem((ItemKey)o.what) < MT_UNCOMMON))) keys = false;
        if (o.kind == MO_FURN && !martFurnSold(o.what)) trophy = true;
        if (o.kind == MO_ITEM && o.what == IT_JUDGELENS) lens = true;
        if (o.kind == MO_ITEM && o.what == IT_MASTERBALL) master = true;
        if (o.kind == MO_ITEM && o.what == IT_LEFTOVERS) leftovers = true;
      }
      if (a[0].kind != MO_FURN || a[1].kind != MO_ITEM || martTierOfItem((ItemKey)a[1].what) < MT_RARE) slots = false;
      if (a[2].what == a[a[2].kind == MO_FURN ? 0 : 1].what) slots = false;
      const MartOffer &bo = a[MART_BALL_SLOT];
      if (bo.kind != MO_ITEM || (bo.what != IT_GREATBALL && bo.what != IT_ULTRABALL)) balls = false;
      if (bo.kind == MO_ITEM && ((a[1].kind == MO_ITEM && a[1].what == bo.what) || (a[2].kind == MO_ITEM && a[2].what == bo.what))) balls = false;
      if (bo.what == IT_GREATBALL) { great++; if (bo.base != 5) balls = false; }
      if (bo.what == IT_ULTRABALL) { ultra++; if (bo.base != 15) balls = false; }
    }
    ck(same, "a day's offers are the same each time (and on every board)");
    ck(varied, "and change from day to day");
    ck(valid, "every offer is something, with a price and a key");
    ck(slots, "slot 1 furniture, slot 2 a rare item, slot 3 not a repeat");
    ck(balls, "slot 4 is always a Great or Ultra Ball (5 or 15), never a repeat of slot 2 or 3");
    ck(great > ultra && ultra > 30 && great > 200, "mostly Great Balls, an Ultra Ball now and then");
    ck(keys, "the key is never the reward, a Master Ball or the Judge Lens");
    ck(!trophy, "no trophy in a year of furniture");
    ck(lens && master && leftovers, "the Judge Lens, a Master Ball and Leftovers all turn up in a year");
  }

  // ---- what may be spent
  {
    fillBag();
    MartOffer o = { MO_ITEM, IT_LEFTOVERS, IT_SITRUSBERRY, 40 };
    ck(martSpendable(IT_POTION, o) && martSpendable(IT_ORANBERRY, o) && martSpendable(IT_PROTEIN, o),
       "potions, berries and vitamins can go as 'any'");
    ck(!martSpendable(IT_MASTERBALL, o) && !martSpendable(IT_ULTRABALL, o) && !martSpendable(IT_HYPERPOTION, o),
       "rare things never go as 'any'");
    ck(!martSpendable(IT_JUDGELENS, o) && !martSpendable(IT_SITRUSBERRY, o) && !martSpendable(IT_FOCUSSASH, o),
       "nor the Judge Lens or a held item");
    ck(martSpendCap(IT_POKEBALL, o, false) == 14 - MART_BALL_KEEP, "the last five Poke Balls stay");
    MartOffer s = { MO_ITEM, IT_SUPERPOTION, IT_ORANBERRY, 10 };
    ck(!martSpendable(IT_SUPERPOTION, s), "the reward itself is not spent on itself");
    ck(martSpendCap(IT_ORANBERRY, s, true) == 12 && martSpendCap(IT_ORANBERRY, s, false) == 13,
       "the key, going as the key, is not also counted as 'any'");
    ck(martPrice(o, true) == 40 && martPrice(o, false) == 80, "with the key N, without it 2N");
  }

  // ---- auto-fill, and every refusal
  {
    fillBag();
    const uint32_t day = 20100;
    MartOffer all[MART_OFFERS];
    martOffers(day, all);
    const MartOffer &o = all[1];
    MartPay pay;
    martPayClear(pay, true);
    martAutoFill(o, pay);
    ck(martPaid(pay) == martPrice(o, true), "auto-fill pays exactly the price");
    bool within = true;
    for (ItemKey k = 1; k < ITEM_COUNT; k++) if (pay.n[k] > martSpendCap(k, o, true)) within = false;
    ck(within, "and never more of anything than may go");
    ck(pay.n[IT_POTION] >= pay.n[IT_FULLHEAL], "the biggest stacks go first");
    ck(martCheck(day, 1, o, pay) == MR_OK, "so it buys");
    MartPay shy = pay;
    for (ItemKey k = 1; k < ITEM_COUNT; k++) if (shy.n[k]) { shy.n[k]--; break; }
    ck(martCheck(day, 1, o, shy) == MR_SHORT, "one short: refused");
    MartPay over = pay; over.n[IT_POTION]++;
    ck(martCheck(day, 1, o, over) == MR_SHORT, "one over: refused too (it never takes more than the price)");
    MartPay greedy; martPayClear(greedy, true); greedy.n[IT_POKEBALL] = 12;
    ck(martCheck(day, 1, o, greedy) != MR_OK, "the kept Poke Balls cannot be spent");
    const uint8_t keys = bag.count(o.key);
    bag.consume(o.key, keys);
    ck(martCheck(day, 1, o, pay) == MR_NO_KEY, "no key in the bag: the key price is refused");
    MartPay dbl; martPayClear(dbl, false); martAutoFill(o, dbl);
    ck(martPaid(dbl) == martPrice(o, false) && martCheck(day, 1, o, dbl) == MR_OK, "but double the 'any' still buys");
    bag.add(o.key, keys);
  }

  // ---- a trade
  {
    fillBag();
    martClearAll();
    const uint32_t day = 20101;
    MartOffer all[MART_OFFERS];
    martOffers(day, all);
    const MartOffer o = all[1];
    MartPay pay;
    martPayClear(pay, true);
    martAutoFill(o, pay);
    const uint16_t before = bagTotal();
    const uint8_t had = bag.count((ItemKey)o.what), keyHad = bag.count(o.key), potions = bag.count(IT_POTION);
    ck(martTrade(day, 1, pay) == MR_OK, "the trade goes through");
    ck(bag.count((ItemKey)o.what) == had + (o.key == o.what ? 0 : 1), "the reward is in the bag");
    ck(bag.count(o.key) == keyHad - 1 + (o.key == o.what ? 1 : 0), "the key is gone");
    ck(bag.count(IT_POTION) == potions - pay.n[IT_POTION], "and what was on the counter");
    ck(bagTotal() == before - martPaid(pay) - 1 + 1, "nothing else changed");
    ck(martSold(day, 1) && !martSold(day, 0) && !martSold(day, 2), "that offer is sold today, the others are not");
    ck(martTrade(day, 1, pay) == MR_SOLD, "it cannot be bought twice in a day");
    martBegin();
    ck(martSold(day, 1), "sold survives a restart (saved)");
    ck(!martSold(day + 1, 1), "and tomorrow it is all for sale again");
    // furniture
    const MartOffer f = all[0];
    const uint8_t owned = furnOwned(f.what);
    MartPay fp;
    martPayClear(fp, bag.count(f.key) > 0);
    martAutoFill(f, fp);
    ck(martTrade(day, 0, fp) == MR_OK && furnOwned(f.what) == owned + 1, "a piece of furniture comes to the room's box");
    // full
    fillBag();
    MartOffer n[MART_OFFERS];
    martOffers(day + 5, n);
    bag.add((ItemKey)n[1].what, 99);
    MartPay full;
    martPayClear(full, false);
    martAutoFill(n[1], full);
    ck(martCheck(day + 5, 1, n[1], full) == MR_FULL, "a stack of 99: refused before anything is taken");
  }

  // ---- the ball counter: buy a Great Ball
  {
    fillBag();
    martClearAll();
    const uint32_t day = 20102;
    MartOffer all[MART_OFFERS];
    martOffers(day, all);
    const MartOffer &o = all[MART_BALL_SLOT];
    MartPay pay;
    martPayClear(pay, bag.count(o.key) > 0);
    martAutoFill(o, pay);
    const uint8_t had = bag.count((ItemKey)o.what);
    ck(martCheck(day, MART_BALL_SLOT, o, pay) == MR_OK && martTrade(day, MART_BALL_SLOT, pay) == MR_OK, "the ball is bought");
    ck(bag.count((ItemKey)o.what) == had + 1, "and it is in the bag");
    ck(martSold(day, MART_BALL_SLOT) && !martSold(day, 1), "only the ball slot is sold");
    ck(martTrade(day, MART_BALL_SLOT, pay) == MR_SOLD, "not twice in a day");
    martBegin();
    ck(martSold(day, MART_BALL_SLOT), "and it survives a restart");
  }

  printf(bad ? "mart_test: %d FAILED\n" : "mart_test: all passed\n", bad);
  return bad ? 1 : 0;
}
