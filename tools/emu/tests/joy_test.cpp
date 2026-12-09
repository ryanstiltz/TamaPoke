// Joy from the ball game, that leaving early still banks it, and that the three
// trainers raise BOND in proportion to the session.
#include "Arduino.h"
#include "Arduino_GFX_Library.h"
#include "Preferences.h"
#include "pet.h"
#include "party.h"
#include <chrono>
#include <thread>
#include <cstdio>
uint32_t g_seed=0xC0FFEE; FakeSerial Serial; FakeESP ESP; FakeWire Wire;
volatile int g_touchX=0,g_touchY=0; volatile bool g_touchDown=false;
void FakeESP::restart(){exit(0);}
int FakeSerial::available(){return 0;}
String FakeSerial::readStringUntil(char){return String("");}
void setup(); void loop();
extern Pet pet;
extern bool gameOpen;
extern uint8_t gameScore;
void startGame(); void leaveGame();
int main(){
  setup(); for(int i=0;i<4;i++) loop();
  if (pet.awaitingStarter()) pet.chooseStarter(4);
  if (pet.isEgg()) pet.dbgHatchAs(25,false);

  printf("direct playResult:\n");
  for (int sc : {0, 3, 8, 20}) {
    pet.joy = 40;
    pet.playResult((uint8_t)sc);
    printf("  score %2d: joy 40 -> %u\n", sc, pet.joy);
  }
  // and the path that actually matters: start a game, score, leave early
  pet.joy = 40;
  startGame();
  gameScore = 9;              // as if nine rallies had landed
  leaveGame();
  printf("\nleave early with score 9: joy 40 -> %u, gameOpen=%d, record=%u\n",
         pet.joy, (int)gameOpen, pet.gameHi);
  int bad = pet.joy > 40 ? 0 : 1;

  // --- the ball game is DEFENCE's trainer now
  {
    Pet p; p.begin(); p.dbgHatchAs(25, false);
    p.ivAtk = p.ivDef = p.ivSpe = p.ivHp = 31;
    p.trDef = 0;
    p.playResult(20);
    printf("\nball game trains DEF: trDef 0 -> %u\n", p.trDef);
    if (!p.trDef) { printf("FAIL: the ball game did not train defence\n"); bad = 1; }
  }

  // --- every trainer bonds, and a bigger session bonds more
  {
    const char *names[3] = { "bag (ATK)", "reaction (SPE)", "ball (DEF)" };
    for (int t = 0; t < 3; t++) {
      uint8_t small = 0, big = 0;
      {
        Pet p; p.begin(); p.dbgHatchAs(25, false);
        p.ivAtk = p.ivDef = p.ivSpe = p.ivHp = 31;
        p.bond = 0;
        // its own calendar day: the daily allowance is shared by every creature,
        // so a second Pet on the same day would find it already spent
        p.dbgSetSeen((30000UL + 2 * t) * 86400UL + 36000UL);
        if (t == 0) p.trainStrength(4); else if (t == 1) p.trainSpeed(2); else p.playResult(2);
        small = p.bond;
      }
      {
        Pet p; p.begin(); p.dbgHatchAs(25, false);
        p.ivAtk = p.ivDef = p.ivSpe = p.ivHp = 31;
        p.bond = 0;
        p.dbgSetSeen((30001UL + 2 * t) * 86400UL + 36000UL);
        if (t == 0) p.trainStrength(80); else if (t == 1) p.trainSpeed(40); else p.playResult(40);
        big = p.bond;
      }
      printf("  %-15s bond: small session +%u, full session +%u\n", names[t], small, big);
      if (!small) { printf("FAIL: %s gave no bond at all\n", names[t]); bad = 1; }
      if (big <= small) { printf("FAIL: %s does not bond more for a bigger session\n", names[t]); bad = 1; }
    }
  }

  // --- fork: the four extra trainers are scaled to the bag. A usual bag
  // session (28 hits) is worth 7; a usual session of each new game must be too.
  // Then: the right stat, the per-session cap of 18, and the IV ceiling.
  {
    struct Case { const char *name; uint8_t stat; uint16_t usual, huge; };
    const Case cs[] = {
      { "bag (ATK)",      0, 28, 200 },
      { "tilt (ATK)",     0,  7, 200 },   // fork: a target is a point
      { "lanes (SPE)",    2, 42, 400 },   // endless, one hit ends it
      { "rhythm (SPE)",   2, 28, 200 },
      { "memory (DEF)",   1,  7, 200 },
      { "brace (DEF)",    1, 40, 200 },   // 34 rocks: 68 is flawless
      { "sumo (ATK)",     0, 10, 200 },   // fork: a lost bout pays a usual session
      { "strike (ATK)",   0, 14, 200 },
      { "catch (SPE)",    2, 18, 200 },   // endless, one hazard ends it
      { "balance (DEF)",  1, 12, 200 },   // seconds steady, of 30
    };
    auto run = [](Pet &p, int i, uint16_t s) -> uint8_t {
      switch (i) {
        case 0: return p.trainStrength(s);
        case 1: return p.trainTilt(s);
        case 2: return p.trainLanes(s);
        case 3: return p.trainRhythm(s);
        case 4: return p.trainMemory(s);
        case 5: return p.trainBrace(s);
        case 6: return p.trainSumo(s);
        case 7: return p.trainStrike(s);
        case 8: return p.trainCatch(s);
        default: return p.trainBalance(s);
      }
    };
    for (int i = 0; i < 10; i++) {
      Pet p; p.begin(); p.dbgHatchAs(25, false);
      p.ivAtk = p.ivDef = p.ivSpe = p.ivHp = 31;
      p.trAtk = p.trDef = p.trSpe = 0;
      const uint8_t g = run(p, i, cs[i].usual);
      const uint8_t *tr = cs[i].stat == 0 ? &p.trAtk : cs[i].stat == 1 ? &p.trDef : &p.trSpe;
      const uint8_t other = (uint8_t)(p.trAtk + p.trDef + p.trSpe - *tr);
      const uint8_t g2 = run(p, i, cs[i].huge);
      printf("  %-14s usual %3u -> +%u, huge session -> +%u\n", cs[i].name, cs[i].usual, g, g2);
      if (g != 7) { printf("FAIL: %s usual session is not worth 7\n", cs[i].name); bad = 1; }
      if (other) { printf("FAIL: %s trained the wrong stat\n", cs[i].name); bad = 1; }
      if (g2 > 18) { printf("FAIL: %s broke the per-session cap\n", cs[i].name); bad = 1; }
      // a poor individual stops at its own ceiling
      Pet q; q.begin(); q.dbgHatchAs(25, false);
      q.ivAtk = q.ivDef = q.ivSpe = q.ivHp = 0;
      uint8_t *qt = cs[i].stat == 0 ? &q.trAtk : cs[i].stat == 1 ? &q.trDef : &q.trSpe;
      *qt = Pet::trMaxFor(0) - 2;
      run(q, i, cs[i].huge);
      if (*qt != Pet::trMaxFor(0)) { printf("FAIL: %s crossed or missed the IV ceiling\n", cs[i].name); bad = 1; }
      if (i && !q.trainAtCap) { printf("FAIL: %s did not flag the IV ceiling for the result card\n", cs[i].name); bad = 1; }
      // fork: any score at all is worth TRAIN_MIN_GAIN; no score is worth nothing
      if (i) {
        Pet m; m.begin(); m.dbgHatchAs(25, false);
        m.ivAtk = m.ivDef = m.ivSpe = m.ivHp = 31;
        m.trAtk = m.trDef = m.trSpe = 0;
        const uint8_t one = run(m, i, 1);
        if (one != TRAIN_MIN_GAIN || m.trainAtCap) { printf("FAIL: %s score 1 gave +%u, not the minimum %u\n", cs[i].name, one, TRAIN_MIN_GAIN); bad = 1; }
        const uint8_t none = run(m, i, 0);
        if (none) { printf("FAIL: %s score 0 gave +%u\n", cs[i].name, none); bad = 1; }
      }
    }
    printf("  any score in a fork trainer is worth at least +%u\n", TRAIN_MIN_GAIN);
  }

  // fork: sumo pays for playing, and double the other ATTACK games: it is the
  // hardest, and some opponents cannot be beaten. A lost bout (two rounds at 5)
  // is a usual session, a 1-2 loss to an equal is well above one, and a win
  // reaches the per-session cap.
  {
    Pet p; p.begin(); p.dbgHatchAs(25, false);
    p.ivAtk = 31; p.trAtk = 0;
    const uint8_t lost = p.trainSumo(10), close = p.trainSumo(24), won = p.trainSumo(38), won21 = p.trainSumo(43);
    printf("  sumo: lost 0-2 +%u, lost 1-2 +%u, won 2-0 +%u, won 2-1 +%u\n", lost, close, won, won21);
    if (lost != 7 || close != 17 || won != 18 || won21 != 18) { printf("FAIL: sumo rewards are not 7 / 17 / 18 / 18\n"); bad = 1; }
  }

  printf("%s\n", bad ? "FAILURES" : "all good");
  return bad;
}
