// Held items (fork): the real battle engine with ORAN, SITRUS and LUM BERRY,
// LEFTOVERS, FOCUS SASH and QUICK CLAW, and where a held item is stored (three
// spare bits of PartyMon's flags byte, so the record's layout never changes).
//
// The battle effects follow vunguyen2712's TamaPoke (MIT); the storage and the
// "a held ORAN/LUM only does its battle effect" rule are this fork's.
#include "Arduino.h"
#include "Preferences.h"
#include "pet.h"
#include "party.h"
#include "battle.h"
#include "items.h"
#include "moves.h"
#include <cstdio>

#ifndef TAMA_NATIVE_TEST
uint32_t g_seed = 4242; FakeSerial Serial; FakeESP ESP; FakeWire Wire;
volatile int g_touchX = 0, g_touchY = 0; volatile bool g_touchDown = false; bool wasPressed = false;
uint32_t millis() { return 0; }
void FakeESP::restart() { exit(0); }
int FakeSerial::available() { return 0; } String FakeSerial::readStringUntil(char) { return String(""); }
void sfxPlay(uint8_t) {}
#endif

static int bad = 0;
static void ck(bool ok, const char *w) { printf("%s  %s\n", ok ? "PASS" : "FAIL", w); if (!ok) bad++; }

static const uint8_t SWIFT = 6;    // never misses, plain damage

// A plain fighter: `hp` HP, every stat `st`, one move.
static Combatant mon(uint16_t hp, uint16_t st, ItemKey held = ITEM_NONE) {
  Combatant c;
  c.dex = 1; c.level = 50; c.maxHp = c.hp = hp;
  for (int i = 0; i < SI_COUNT; i++) c.base[i] = st;
  c.moves[0] = SWIFT;
  c.held = held;
  return c;
}

int main() {
  ck(sizeof(PartyMon) == 52, "PartyMon is still 52 bytes");
  ck(!strcmp(MOVE_TBL[SWIFT].name, "SWIFT"), "(the test's move is SWIFT)");

  // ---- the catalogue
  {
    bool round = true;
    for (uint8_t i = 0; i < sizeof(HELD_ITEMS) / sizeof(HELD_ITEMS[0]); i++)
      if (heldIndexOf(heldItemAt(i)) != i) round = false;
    ck(round && sizeof(HELD_ITEMS) / sizeof(HELD_ITEMS[0]) <= 8, "every held item fits the 3-bit index and reads back");
    ck(itemHoldable(IT_ORANBERRY) && itemHoldable(IT_LUMBERRY) && itemHoldable(IT_SITRUSBERRY) &&
       itemHoldable(IT_LEFTOVERS) && itemHoldable(IT_FOCUSSASH) && itemHoldable(IT_QUICKCLAW),
       "the six held items can be held");
    ck(!itemHoldable(IT_POTION) && !itemHoldable(IT_ULTRABALL) && !itemHoldable(ITEM_NONE), "and nothing else");
    ck(heldConsumable(IT_ORANBERRY) && heldConsumable(IT_FOCUSSASH) && !heldConsumable(IT_LEFTOVERS) &&
       !heldConsumable(IT_QUICKCLAW), "berries and the sash are spent; LEFTOVERS and QUICK CLAW are not");
    ck(!itemUsableInBattle(IT_LEFTOVERS) && !itemUsableInBattle(IT_SITRUSBERRY),
       "a hold-only item is never used from the battle bag");
  }

  // ---- storage
  {
    PartyMon m;
    m.berryKnown = 0x8F;   // every other bit set
    m.setHeld(IT_QUICKCLAW);
    ck(m.held() == IT_QUICKCLAW && (m.berryKnown & 0x8F) == 0x8F, "setHeld uses only its own bits");
    m.setHeld(ITEM_NONE);
    ck(m.held() == ITEM_NONE && m.berryKnown == 0x8F, "and clearing it puts them back to zero");
    m.setHeld(IT_POTION);
    ck(m.held() == ITEM_NONE, "a non-holdable item is never stored");
    m.dex = 4; m.level = 30; m.setHeld(IT_SITRUSBERRY);
    Combatant c;
    combatantFromParty(c, m);
    ck(c.held == IT_SITRUSBERRY && c.holder == -1, "a party creature brings its item into battle");
    Pet p; p.begin();
    if (p.awaitingStarter()) p.chooseStarter(4);
    if (p.isEgg()) p.dbgHatchAs(4, false);
    p.held = IT_LEFTOVERS;
    ck(p.toPartyMon().held() == IT_LEFTOVERS, "the live pet's item goes with it into the party");
  }

  // ---- FOCUS SASH
  {
    Combatant a = mon(200, 250), d = mon(40, 20, IT_FOCUSSASH);
    TurnLog lg;
    battleAct(a, d, SWIFT, lg);
    ck(d.hp == 1 && lg.defItem == IT_FOCUSSASH && d.heldNow() == ITEM_NONE,
       "a KO from full HP leaves the sash holder at 1, and the sash is spent");
    battleAct(a, d, SWIFT, lg);
    ck(d.fainted() && lg.defItem == ITEM_NONE, "the next hit lands");
    Combatant e = mon(40, 20, IT_FOCUSSASH);
    e.hp = 39;
    battleAct(a, e, SWIFT, lg);
    ck(e.fainted(), "not at full HP: no sash");
  }

  // ---- ORAN and SITRUS
  {
    int oranOk = 0, sitrusOk = 0, n = 0, once = 1;
    for (int t = 0; t < 200; t++) {
      Combatant a = mon(200, 60), o = mon(100, 60, IT_ORANBERRY), s = mon(100, 60, IT_SITRUSBERRY);
      o.hp = s.hp = 55;   // one hit from half
      TurnLog lo, ls;
      battleAct(a, o, SWIFT, lo);
      battleAct(a, s, SWIFT, ls);
      if (o.fainted() || s.fainted()) continue;
      n++;
      if (lo.defItem == IT_ORANBERRY && o.itemUsed) oranOk++;
      if (ls.defItem == IT_SITRUSBERRY && s.itemUsed) sitrusOk++;
      uint16_t hp = o.hp;
      battleAct(a, o, SWIFT, lo);
      if (lo.defItem != ITEM_NONE || (!o.fainted() && o.hp > hp)) once = 0;
    }
    ck(n > 100 && oranOk == n && sitrusOk == n, "at half HP or below, the berry fires");
    ck(once, "and only once a battle");
    Combatant o = mon(100, 60, IT_ORANBERRY);
    o.hp = 40;
    TurnLog lg;
    battleEndTurn(o, lg);
    ck(o.hp == 40 + HELD_ORAN_HP && lg.atkItem == IT_ORANBERRY, "ORAN heals HELD_ORAN_HP");
    Combatant s = mon(100, 60, IT_SITRUSBERRY);
    s.hp = 40;
    battleEndTurn(s, lg);
    ck(s.hp == 65, "SITRUS heals a quarter");
    Combatant f = mon(100, 60, IT_ORANBERRY);
    f.hp = 60;
    battleEndTurn(f, lg);
    ck(f.hp == 60 && !f.itemUsed, "above half: kept");
  }

  // ---- LUM BERRY: its battle effect only
  {
    Combatant c = mon(100, 60, IT_LUMBERRY);
    c.ailment = AIL_POISON;
    TurnLog lg;
    battleEndTurn(c, lg);
    ck(c.ailment == AIL_NONE && lg.atkItem == IT_LUMBERRY && c.heldNow() == ITEM_NONE,
       "LUM cures a status, and is spent");
    Combatant k = mon(100, 60, IT_LUMBERRY);
    k.confuseTurns = 3;
    battleEndTurn(k, lg);
    ck(k.confuseTurns == 0 && k.itemUsed, "and confusion");
    Combatant h = mon(100, 60, IT_LUMBERRY);
    h.hp = 10;
    battleEndTurn(h, lg);
    ck(!h.itemUsed && h.hp == 10, "it never heals: only a status sets it off");
  }

  // ---- LEFTOVERS
  {
    Combatant c = mon(160, 60, IT_LEFTOVERS);
    c.hp = 100;
    TurnLog lg;
    battleEndTurn(c, lg);
    ck(c.hp == 110 && lg.atkItem == IT_LEFTOVERS && c.heldNow() == IT_LEFTOVERS,
       "LEFTOVERS: a sixteenth a turn, never spent");
    c.hp = c.maxHp;
    battleEndTurn(c, lg);
    ck(lg.atkItem == ITEM_NONE, "at full HP it says nothing");
  }

  // ---- QUICK CLAW
  {
    Combatant slow = mon(100, 20, IT_QUICKCLAW), fast = mon(100, 200);
    Combatant plain = mon(100, 20);
    int first = 0, plainFirst = 0, claws = 0;
    const int N = 4000;
    for (int i = 0; i < N; i++) {
      uint8_t cl = 0;
      if (battleMovesFirst(slow, SWIFT, fast, SWIFT, &cl)) first++;
      if (cl == 1) claws++;
      if (battleMovesFirst(plain, SWIFT, fast, SWIFT)) plainFirst++;
    }
    printf("      the slower holder went first %d / %d times\n", first, N);
    ck(plainFirst == 0, "without it, the slower one never goes first");
    ck(first == claws && first > N * (HELD_CLAW_PCT - 5) / 100 && first < N * (HELD_CLAW_PCT + 5) / 100,
       "with it, about HELD_CLAW_PCT % of the time, and the log says why");
    ck(slow.heldNow() == IT_QUICKCLAW, "and the claw is never spent");
  }

  printf(bad ? "held_test: %d FAILED\n" : "held_test: all passed\n", bad);
  return bad ? 1 : 0;
}
