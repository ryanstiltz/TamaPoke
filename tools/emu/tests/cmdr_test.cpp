// The COMMANDER tracker's rules (cmdr.cpp): life, poison and commander damage,
// out and mood, undo, the seats and the drag, and the stored record. The screen
// and the touch live in the sketch; this pins what they ask.
#include "Arduino.h"
#include "Preferences.h"
#include "cmdr.h"
#include <cstdio>
#include <cstring>
#include <cmath>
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

static CmdrGame fresh(uint8_t n = 4, int16_t life = 40) {
  int16_t dex[6] = {25, 7, 133, 143, 1, 94};
  CmdrGame g;
  cmdrNew(g, n, life, dex);
  return g;
}

int main() {
  // ---- a new game
  CmdrGame g = fresh(4, 40);
  ck(g.active && g.n == 4 && g.startLife == 40, "a new game is active, with its players and starting life");
  bool allStart = true; for (int i = 0; i < 4; i++) allStart &= g.life[i] == 40 && g.poison[i] == 0;
  ck(allStart, "everyone starts at the starting life, clean");
  ck(g.dex[0] == 25 && g.dex[3] == 143, "each player keeps the creature they were dealt");
  CmdrGame lo = fresh(1, 40); CmdrGame hi = fresh(9, 40);
  ck(lo.n == CMDR_MIN_PLAYERS && hi.n == CMDR_MAX_PLAYERS, "the player count is held to 2..6");

  // ---- life
  ck(cmdrLife(g, 1, -1) == -1 && g.life[1] == 39, "a tap is one life");
  ck(cmdrLife(g, 1, +5) == 5 && g.life[1] == 44, "life can go above the start");
  ck(cmdrLife(g, 9, -1) == 0, "a player that is not at the table is refused");
  ck(cmdrLife(g, 0, 0) == 0, "no change, no step");
  g.life[0] = CMDR_LIFE_MAX;
  ck(cmdrLife(g, 0, +1) == 0 && g.life[0] == CMDR_LIFE_MAX, "life stops at the top");
  g.life[0] = 40;
  g.life[2] = 3;
  ck(cmdrLife(g, 2, -50) == -50 && g.life[2] == -47, "life may go below zero");
  g.life[2] = CMDR_LIFE_MIN + 1;
  ck(cmdrLife(g, 2, -10) == -1 && g.life[2] == CMDR_LIFE_MIN, "and stops at the floor, reporting what really applied");

  // ---- out
  g = fresh(4, 40);
  ck(!cmdrOut(g, 0) && cmdrAlive(g) == 4, "nobody is out at the start");
  cmdrLife(g, 0, -40);
  ck(cmdrOut(g, 0) && cmdrAlive(g) == 3, "0 life is out");
  cmdrLife(g, 0, +1);
  ck(!cmdrOut(g, 0), "a miscount fixed brings them back");
  cmdrPoison(g, 1, 9);
  ck(!cmdrOut(g, 1), "9 poison is not out");
  cmdrPoison(g, 1, 1);
  ck(cmdrOut(g, 1), "10 poison is");
  cmdrDamage(g, 2, 0, 20);
  ck(!cmdrOut(g, 2), "20 from one commander is not out");
  cmdrDamage(g, 2, 0, 1);
  ck(cmdrOut(g, 2), "21 is");
  g = fresh(4, 100);
  cmdrDamage(g, 3, 0, 11); cmdrDamage(g, 3, 1, 11);
  ck(!cmdrOut(g, 3), "11 + 11 from two commanders is not out: it is 21 from ONE that counts");

  // ---- commander damage moves life too
  g = fresh(4, 40);
  ck(cmdrDamage(g, 1, 0, 7) == 7 && g.dmg[1][0] == 7 && g.life[1] == 33, "commander damage also takes the life");
  ck(cmdrDamage(g, 1, 0, -2) == -2 && g.dmg[1][0] == 5 && g.life[1] == 35, "and giving it back returns the life");
  ck(cmdrDamage(g, 1, 1, 3) == 0, "nobody is their own commander's victim");
  ck(cmdrDamage(g, 1, 0, -50) == -5 && g.dmg[1][0] == 0 && g.life[1] == 40, "it cannot be taken back below zero, nor give life it never took");
  ck(g.dmg[0][1] == 0, "damage is per victim and attacker: the other way round is untouched");

  // ---- mood
  g = fresh(4, 40);
  ck(cmdrMood(g, 0) == CM_FINE, "healthy is fine");
  g.life[0] = 11; ck(cmdrMood(g, 0) == CM_FINE, "11 is still fine");
  g.life[0] = 10; ck(cmdrMood(g, 0) == CM_WORRIED, "10 or less is worried");
  g.life[0] = 0;  ck(cmdrMood(g, 0) == CM_FAINTED, "0 is fainted");
  g.life[0] = 30; g.poison[0] = 10; ck(cmdrMood(g, 0) == CM_FAINTED, "poisoned out is fainted whatever the life");

  // ---- undo
  g = fresh(4, 40);
  cmdrUndoClear();
  ck(!cmdrCanUndo() && !cmdrUndo(g), "nothing to undo in a new game");
  cmdrLife(g, 0, -7);
  cmdrDamage(g, 1, 2, 4);
  cmdrPoison(g, 3, 2);
  ck(cmdrUndo(g) && g.poison[3] == 0, "undo takes back the last change");
  ck(cmdrUndo(g) && g.dmg[1][2] == 0 && g.life[1] == 40, "a commander hit undoes BOTH numbers in one step");
  ck(cmdrUndo(g) && g.life[0] == 40, "and a whole drag (one change) in one");
  ck(!cmdrCanUndo(), "then it is empty again");
  cmdrLife(g, 0, 0); cmdrLife(g, 0, CMDR_LIFE_MAX * 2);   // a real change, then a clamped no-op
  int before = 0; while (cmdrUndo(g)) before++;
  ck(before == 1, "a change that applied nothing leaves no undo step");
  for (int i = 0; i < 30; i++) cmdrLife(g, 0, -1);
  int steps = 0; while (cmdrUndo(g)) steps++;
  ck(steps == CMDR_UNDO_DEPTH, "undo remembers the last 20 and drops the older ones");
  ck(g.life[0] == 30, "and what it restored is the state 20 steps back (40 - 10)");

  // ---- dealing
  {
    static uint32_t seed = 7;
    auto rnd = []() -> uint32_t { seed = seed * 1664525u + 1013904223u; return seed >> 8; };
    int16_t pool[4] = {25, 7, 133, 25};   // a duplicate must not be dealt twice
    int16_t out[6];
    uint8_t from = cmdrDeal(out, 3, pool, 4, nullptr, 0, rnd);
    bool distinct = true, inPool = true;
    for (int i = 0; i < 3; i++) { inPool &= out[i] == 25 || out[i] == 7 || out[i] == 133; for (int j = i + 1; j < 3; j++) distinct &= out[i] != out[j]; }
    ck(from == 3 && distinct && inPool, "a party big enough is dealt from, with nobody twice");
    int16_t big[6] = {1, 2, 3, 4, 5, 6};
    bool varies = false; int16_t first = -1;
    for (int t = 0; t < 40; t++) { cmdrDeal(out, 6, big, 6, nullptr, 0, rnd); if (first < 0) first = out[0]; else if (out[0] != first) varies = true; }
    ck(varies, "the deal is random");
    int16_t caught[3] = {150, 151, 25};
    from = cmdrDeal(out, 6, pool, 2, caught, 3, rnd);
    distinct = true; for (int i = 0; i < 6; i++) for (int j = i + 1; j < 6; j++) distinct &= out[i] != out[j];
    ck(from == 2 && distinct, "a short party is topped up with what has been caught, then plain dex numbers");
    bool real = true; for (int i = 0; i < 6; i++) real &= out[i] >= 1;
    ck(real, "never an empty slot");
    cmdrDeal(out, 4, nullptr, 0, nullptr, 0, rnd);
    ck(out[0] == 1 && out[3] == 4, "with nothing at all it still deals a table");
  }

  // ---- opponents
  g = fresh(4);
  ck(cmdrOpponent(g, 0, 0) == 1 && cmdrOpponent(g, 0, 2) == 3 && cmdrOpponent(g, 2, 0) == 3 && cmdrOpponent(g, 2, 2) == 1, "opponents run in seat order after the player");
  bool noSelf = true;
  for (uint8_t p = 0; p < 4; p++) for (uint8_t k = 0; k < 3; k++) noSelf &= cmdrOpponent(g, p, k) != p;
  ck(noSelf, "a player is never their own opponent");

  // ---- the seats
  ck(fabsf(cmdrSeatDeg(4, 1) - 90) < 0.01f && fabsf(cmdrSeatDeg(6, 3) - 180) < 0.01f, "seat 0 is at the bottom and the rest follow clockwise");
  ck(cmdrWedgeAt(4, 0, 100) == 0, "straight down is seat 0");
  ck(cmdrWedgeAt(4, -100, 0) == 1, "left is seat 1 (clockwise from the bottom)");
  ck(cmdrWedgeAt(4, 0, -100) == 2, "up is seat 2");
  ck(cmdrWedgeAt(4, 100, 0) == 3, "right is seat 3");
  ck(cmdrWedgeAt(2, 5, 100) == 0 && cmdrWedgeAt(2, -5, -100) == 1, "two players: bottom half, top half");
  bool even = true;   // every point belongs to exactly the seat whose centre is nearest in angle
  for (uint8_t n = 2; n <= 6; n++)
    for (int deg = 0; deg < 360; deg += 3) {
      const float a = deg * 3.14159265f / 180.0f;
      const int dx = (int)lroundf(-sinf(a) * 150), dy = (int)lroundf(cosf(a) * 150);
      const float step = 360.0f / n;
      int want = (int)floorf((deg + step / 2) / step) % n;
      if (fabsf(fmodf((float)deg + step / 2, step)) < 1.0f) continue;   // a point on a wedge boundary
      even &= cmdrWedgeAt(n, dx, dy) == want;
    }
  ck(even, "every point on the glass falls in the right wedge, for 2..6 players");

  // ---- the drag
  ck(cmdrDragPoints(0) == 0 && cmdrDragPoints(10) == 0 && cmdrDragPoints(-10) == 0, "a small movement is not a drag");
  ck(cmdrDragPoints(11) == 1 && cmdrDragPoints(-11) == -1, "the first step comes right after the dead zone");
  bool mono = true; for (int p = -300; p < 300; p++) mono &= cmdrDragPoints(p + 1) >= cmdrDragPoints(p);
  ck(mono, "pulling further never gives less");
  ck(cmdrDragPoints(5000) == 99 && cmdrDragPoints(-5000) == -99, "it tops out at 99");
  ck(cmdrDragPoints(160) > 8 && cmdrDragPoints(160) < 14, "about 15 px per point to start with");
  bool sym = true; for (int p = 0; p < 400; p++) sym &= cmdrDragPoints(p) == -cmdrDragPoints(-p);
  ck(sym, "adding and subtracting are mirror images");

  // ---- storage
  g = fresh(5, 30);
  g.inTracker = true;
  cmdrLife(g, 2, -9); cmdrPoison(g, 4, 3); cmdrDamage(g, 1, 3, 6);
  uint8_t buf[CMDR_PACK_MAX];
  const size_t n = cmdrPack(g, buf, sizeof(buf));
  ck(n > 0 && n <= CMDR_PACK_MAX, "a game packs into a small record");
  CmdrGame r;
  ck(cmdrUnpack(r, buf, n), "and unpacks");
  ck(r.active && r.inTracker && r.n == 5 && r.startLife == 30 && r.life[2] == 21 && r.poison[4] == 3 && r.dmg[1][3] == 6 && r.dex[4] == 1, "with every number the same");
  uint8_t bad1[CMDR_PACK_MAX]; memcpy(bad1, buf, n); bad1[10] ^= 0x40;
  ck(!cmdrUnpack(r, bad1, n), "a flipped bit fails the checksum");
  ck(!cmdrUnpack(r, buf, n - 1) && !cmdrUnpack(r, buf, n + 1), "a short or long record is refused");
  memcpy(bad1, buf, n); bad1[1] = 9;
  ck(!cmdrUnpack(r, bad1, n), "an unknown version is refused, never guessed at");
  CmdrGame keep = fresh(3, 20);
  CmdrGame target = keep;
  cmdrUnpack(target, bad1, n);
  ck(target.n == 3 && target.startLife == 20, "a refused record leaves the game it was given alone");
  // through the NVS stub
  nvsNamed("tpcmdr").clear();
  CmdrGame none; cmdrLoad(none);
  ck(!none.active, "no stored game: no game");
  cmdrSave(g);
  CmdrGame back; cmdrLoad(back);
  ck(back.active && back.n == 5 && back.life[2] == 21 && back.inTracker, "a saved game survives a restart");
  ck(nvs().find("game") == nvs().end(), "and it is not in the player's own namespace, so no reset or restore touches it");
  nvsNamed("tpcmdr")["game"][20] ^= 1;
  CmdrGame broken; cmdrLoad(broken);
  ck(!broken.active, "a damaged stored record is no game, not a crash");

  printf("%s\n", bad ? "FAILURES" : "cmdr rules hold");
  return bad ? 1 : 0;
}
