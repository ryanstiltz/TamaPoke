// Fork: SUMO's rules (sumo.h). Pushing costs stamina per push and nothing
// drains between taps; bracing slows the other side's pushes and drains while
// held; a spent side refills on its own while the other carries on; ATTACK
// sets how far a push goes and HP how much stamina, against the other side's.
// Then simulated players: doing nothing always loses, steady tapping beats an
// equal opponent, and playing it well (bracing its surges) beats it almost
// every time and gives a stronger one a real fight.
#include <cstdio>
#include <cstdlib>
#include "../../../sumo.h"

static int bad = 0;
static void ck(bool c, const char *m) { printf("%s  %s\n", c ? "PASS" : "FAIL", m); if (!c) bad++; }

static uint32_t rng = 12345;
static uint16_t rnd16() { rng = rng * 1103515245u + 12345u; return (uint16_t)(rng >> 16); }

enum Style { IDLE, MASH, SMART };

// One round; true if you win. Tapping every `gap` ms when the style wants to.
static bool playRound(Style st, uint16_t atk, uint16_t foeAtk, uint16_t hp, uint16_t foeHp, uint32_t gap) {
  SumoSide you, foe;
  sumoSideInit(you, atk, foeAtk, hp, foeHp);
  sumoSideInit(foe, foeAtk, atk, foeHp, hp);
  SumoFoeAI ai;
  uint32_t now = 1000;
  sumoFoeBegin(ai, now, rnd16());
  float p = 0;
  uint32_t nextTap = now + 200 + rnd16() % 100;
  const uint32_t end = now + SUMO_ROUND_MS;
  const float dt = 0.016f;
  while (now < end) {
    now += 16;
    bool brace = false, tap = false;
    if (st == MASH) tap = now >= nextTap;
    else if (st == SMART) {
      // brace through its surges, tap steadily otherwise
      if (sumoFoeSurging(ai, now) && !foe.tired && you.stam > 1) brace = true;
      else tap = now >= nextTap;
    }
    sumoSideStep(you, brace, dt, now);
    if (tap) { sumoPush(you, foe, p, 1, now); nextTap = now + gap + rnd16() % 40; }
    sumoFoeStep(ai, foe, you, p, dt, now, rnd16());
    if (p >= 1) return true;
    if (p <= -1) return false;
  }
  return p > 0;
}

static int rate(Style st, uint16_t atk, uint16_t foeAtk, uint16_t hp, uint16_t foeHp, uint32_t gap) {
  int w = 0;
  for (int i = 0; i < 2000; i++) w += playRound(st, atk, foeAtk, hp, foeHp, gap);
  return w * 100 / 2000;
}

int main() {
  // --- the edge and the worth
  ck(sumoEdge(100, 100) == 1.0f, "equal stats: no edge");
  ck(fabsf(sumoEdge(200, 100) - 1.189f) < 0.01f && fabsf(sumoEdge(100, 200) - 0.841f) < 0.01f,
     "twice the stat: 1.19x, half: 0.84x");
  ck(sumoEdge(900, 100) == sumoEdge(200, 100), "clamped at 2x");
  ck(fabsf(sumoWorth(100, 200, 100, 200) - 2.0f) < 0.01f && fabsf(sumoWorth(100, 100, 100, 100) - 1.0f) < 0.01f,
     "worth: 2x for an opponent twice as strong all round, 1x for an equal");

  // --- pushing costs a set amount, and only pushing
  {
    SumoSide a, b; sumoSideInit(a, 100, 100, 100, 100); sumoSideInit(b, 100, 100, 100, 100);
    float p = 0;
    ck(sumoPush(a, b, p, 1, 100) && a.stam == SUMO_STAM_BASE - 1 && fabsf(p - SUMO_PUSH_BASE) < 1e-6f,
       "a push moves the contact and costs one");
    for (uint32_t t = 116; t < 116 + 400; t += 16) sumoSideStep(a, false, 0.016f, t);
    ck(a.stam == SUMO_STAM_BASE - 1, "nothing drains between taps (and no rest within half a second)");
    for (uint32_t t = 600; t < 1600; t += 16) sumoSideStep(a, false, 0.016f, t);
    ck(a.stam > SUMO_STAM_BASE - 1 || a.stam == SUMO_STAM_BASE, "idle a while, it gets its breath back");
    SumoSide s; sumoSideInit(s, 100, 100, 100, 100);
    float q = 0; int n = 0;
    while (sumoPush(s, b, q, 1, 100)) n++;
    ck(n == 16 && s.tired, "16 pushes empty an equal meter, then it is spent");
  }
  // --- bracing
  {
    SumoSide a, b; sumoSideInit(a, 100, 100, 100, 100); sumoSideInit(b, 100, 100, 100, 100);
    sumoSideStep(a, true, 0.016f, 100);
    float p = 0;
    sumoPush(b, a, p, -1, 100);
    ck(fabsf(p + SUMO_PUSH_BASE * SUMO_BRACE_TAKE) < 1e-6f, "a braced side is moved 15% as far");
    ck(!sumoPush(a, b, p, 1, 100), "and does not push while braced");
    float before = a.stam;
    for (uint32_t t = 116; t < 1116; t += 16) sumoSideStep(a, true, 0.016f, t);
    ck(before - a.stam > 2.2f && before - a.stam < 2.8f, "holding costs about 2.5 a second");
  }
  // --- spent: it refills on its own, the other carries on
  {
    SumoSide a, b; sumoSideInit(a, 100, 100, 100, 100); sumoSideInit(b, 100, 100, 100, 100);
    float p = 0;
    while (sumoPush(a, b, p, 1, 100)) {}
    ck(a.tired && !b.tired, "one side spent, the other is not");
    ck(sumoPush(b, a, p, -1, 120), "the other keeps pushing");
    uint32_t t = 120; int steps = 0;
    while (a.tired && steps < 1000) { t += 16; sumoSideStep(a, true, 0.016f, t); steps++; }
    ck(!a.tired && a.stam == a.stamMax && steps * 16 >= 1700 && steps * 16 <= 1900,
       "the spent side refills from empty in 1.8 s, holding or not");
  }
  // --- the stats
  {
    SumoSide strong, weak; sumoSideInit(strong, 200, 100, 100, 100); sumoSideInit(weak, 100, 200, 100, 100);
    ck(strong.push / weak.push > 1.40f && strong.push / weak.push < 1.42f, "twice the ATTACK: a push goes 1.41x as far");
    ck(strong.stamMax == weak.stamMax, "ATTACK does not change stamina");
    SumoSide tough, frail; sumoSideInit(tough, 100, 100, 200, 100); sumoSideInit(frail, 100, 100, 100, 200);
    ck(tough.stamMax / frail.stamMax > 1.40f && tough.push == frail.push, "twice the HP: 1.41x the stamina");
  }

  // --- simulated players (a tap every ~170 ms is about six a second)
  const int idle = rate(IDLE, 100, 100, 100, 100, 170);
  const int mash = rate(MASH, 100, 100, 100, 100, 170);
  const int smart = rate(SMART, 100, 100, 100, 100, 170);
  const int smart15 = rate(SMART, 100, 150, 100, 150, 170);
  const int smart2 = rate(SMART, 100, 200, 100, 200, 170);
  const int mash2 = rate(MASH, 100, 200, 100, 200, 170);
  const int smartWeak = rate(SMART, 200, 100, 200, 100, 170);
  const int slow = rate(MASH, 100, 100, 100, 100, 260);
  printf("  rounds won vs an equal: idle %d%%, steady tapping %d%%, slow tapping %d%%, played well %d%%\n",
         idle, mash, slow, smart);
  printf("  played well vs 1.5x %d%%, vs 2x %d%% (mashing vs 2x %d%%), vs one half as strong %d%%\n",
         smart15, smart2, mash2, smartWeak);
  ck(idle == 0, "doing nothing always loses");
  ck(mash >= 55 && mash <= 90, "steady tapping beats an equal more often than not, but not always");
  ck(smart >= 90, "bracing its surges as well beats an equal almost every time");
  ck(smart15 >= 35 && smart15 <= 75, "a well-played round against one 1.5x as strong is about a coin flip");
  ck(smart2 >= 10 && smart2 <= 50, "an opponent twice as strong is hard but beatable");
  ck(smart2 > mash2, "and against it, playing well matters more than mashing");
  ck(smartWeak >= 95, "one half as strong is a sure thing");
  printf(bad ? "FAILURES: %d\n" : "all good\n", bad);
  return bad ? 1 : 0;
}
