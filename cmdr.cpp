#include "cmdr.h"
#include <Preferences.h>
#include <math.h>
#include <string.h>

// ---- undo ----------------------------------------------------------------
// A snapshot per step: 54 bytes, 20 deep. Whole-table snapshots rather than
// "inverse operations", so a clamped change, a commander hit (two numbers at
// once) and a drag all undo the same way, and the stack cannot drift.
struct CmdrSnap {
  int16_t life[CMDR_MAX_PLAYERS];
  uint8_t poison[CMDR_MAX_PLAYERS];
  uint8_t dmg[CMDR_MAX_PLAYERS][CMDR_MAX_PLAYERS];
};
static CmdrSnap s_undo[CMDR_UNDO_DEPTH];
static uint8_t s_undoN = 0;       // how many are held (oldest dropped past DEPTH)
static uint8_t s_undoTop = 0;     // next slot to write

static void snapTake(const CmdrGame &g, CmdrSnap &s) {
  memcpy(s.life, g.life, sizeof(s.life));
  memcpy(s.poison, g.poison, sizeof(s.poison));
  memcpy(s.dmg, g.dmg, sizeof(s.dmg));
}
static void undoPush(const CmdrGame &g) {
  snapTake(g, s_undo[s_undoTop]);
  s_undoTop = (uint8_t)((s_undoTop + 1) % CMDR_UNDO_DEPTH);
  if (s_undoN < CMDR_UNDO_DEPTH) s_undoN++;
}
bool cmdrCanUndo() { return s_undoN > 0; }
void cmdrUndoClear() { s_undoN = 0; s_undoTop = 0; }
bool cmdrUndo(CmdrGame &g) {
  if (!s_undoN) return false;
  s_undoTop = (uint8_t)((s_undoTop + CMDR_UNDO_DEPTH - 1) % CMDR_UNDO_DEPTH);
  s_undoN--;
  const CmdrSnap &s = s_undo[s_undoTop];
  memcpy(g.life, s.life, sizeof(g.life));
  memcpy(g.poison, s.poison, sizeof(g.poison));
  memcpy(g.dmg, s.dmg, sizeof(g.dmg));
  return true;
}

// ---- the game --------------------------------------------------------------
void cmdrNew(CmdrGame &g, uint8_t n, int16_t startLife, const int16_t *dex) {
  if (n < CMDR_MIN_PLAYERS) n = CMDR_MIN_PLAYERS;
  if (n > CMDR_MAX_PLAYERS) n = CMDR_MAX_PLAYERS;
  if (startLife < 1) startLife = 1;
  if (startLife > CMDR_LIFE_MAX) startLife = CMDR_LIFE_MAX;
  g = CmdrGame();
  g.active = true;
  g.n = n;
  g.startLife = startLife;
  for (uint8_t i = 0; i < CMDR_MAX_PLAYERS; i++) {
    g.life[i] = startLife;
    g.dex[i] = (dex && i < n) ? dex[i] : 0;
  }
  cmdrUndoClear();
}

bool cmdrOut(const CmdrGame &g, uint8_t i) {
  if (i >= g.n) return false;
  if (g.life[i] <= 0 || g.poison[i] >= CMDR_LETHAL_POISON) return true;
  for (uint8_t a = 0; a < g.n; a++)
    if (a != i && g.dmg[i][a] >= CMDR_LETHAL_DAMAGE) return true;
  return false;
}

uint8_t cmdrAlive(const CmdrGame &g) {
  uint8_t c = 0;
  for (uint8_t i = 0; i < g.n; i++)
    if (!cmdrOut(g, i)) c++;
  return c;
}

CmdrMood cmdrMood(const CmdrGame &g, uint8_t i) {
  if (cmdrOut(g, i)) return CM_FAINTED;
  return g.life[i] <= 10 ? CM_WORRIED : CM_FINE;
}

static int clampInt(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

int cmdrLife(CmdrGame &g, uint8_t i, int delta) {
  if (i >= g.n || !delta) return 0;
  const int now = g.life[i];
  const int next = clampInt(now + delta, CMDR_LIFE_MIN, CMDR_LIFE_MAX);
  if (next == now) return 0;
  undoPush(g);
  g.life[i] = (int16_t)next;
  return next - now;
}

int cmdrPoison(CmdrGame &g, uint8_t i, int delta) {
  if (i >= g.n || !delta) return 0;
  const int now = g.poison[i];
  const int next = clampInt(now + delta, 0, 99);
  if (next == now) return 0;
  undoPush(g);
  g.poison[i] = (uint8_t)next;
  return next - now;
}

int cmdrDamage(CmdrGame &g, uint8_t victim, uint8_t attacker, int delta) {
  if (victim >= g.n || attacker >= g.n || victim == attacker || !delta) return 0;
  const int now = g.dmg[victim][attacker];
  const int next = clampInt(now + delta, 0, 99);
  if (next == now) return 0;
  undoPush(g);
  g.dmg[victim][attacker] = (uint8_t)next;
  const int applied = next - now;
  g.life[victim] = (int16_t)clampInt(g.life[victim] - applied, CMDR_LIFE_MIN, CMDR_LIFE_MAX);
  return applied;
}

uint8_t cmdrOpponent(const CmdrGame &g, uint8_t p, uint8_t k) {
  if (g.n < 2) return 0;
  return (uint8_t)((p + 1 + k) % g.n);
}

static bool dealt(const int16_t *out, uint8_t n, int16_t d) {
  for (uint8_t i = 0; i < n; i++) if (out[i] == d) return true;
  return false;
}
uint8_t cmdrDeal(int16_t *out, uint8_t n, const int16_t *pool, uint8_t poolN,
                 const int16_t *filler, uint8_t fillerN, uint32_t (*rnd)()) {
  if (n > CMDR_MAX_PLAYERS) n = CMDR_MAX_PLAYERS;
  uint8_t got = 0, fromPool = 0;
  // 1. the pool, shuffled (a partial Fisher-Yates over a copy)
  int16_t p[16];
  uint8_t pn = 0;
  for (uint8_t i = 0; i < poolN && pn < 16; i++)
    if (pool[i] > 0 && !dealt(p, pn, pool[i])) p[pn++] = pool[i];
  for (uint8_t i = 0; i < pn && got < n; i++) {
    const uint8_t j = (uint8_t)(i + rnd() % (uint32_t)(pn - i));
    const int16_t t = p[i]; p[i] = p[j]; p[j] = t;
    out[got++] = p[i];
    fromPool++;
  }
  // 2. then what has been caught, in a random order from a random start
  if (got < n && fillerN) {
    const uint32_t start = rnd() % fillerN;
    for (uint32_t k = 0; k < fillerN && got < n; k++) {
      const int16_t d = filler[(start + k) % fillerN];
      if (d > 0 && !dealt(out, got, d)) out[got++] = d;
    }
  }
  // 3. and last, the first dex numbers not yet at the table
  for (int16_t d = 1; got < n; d++)
    if (!dealt(out, got, d)) out[got++] = d;
  return fromPool;
}

// ---- the seats -------------------------------------------------------------
float cmdrSeatDeg(uint8_t n, uint8_t k) {
  if (n < 1) n = 1;
  return 360.0f * (float)k / (float)n;
}

uint8_t cmdrWedgeAt(uint8_t n, int dx, int dy, float *edgeDeg) {
  if (n < 1) return 0;
  float a = atan2f((float)(-dx), (float)dy) * (180.0f / 3.14159265f);   // 0 = straight down, clockwise
  if (a < 0) a += 360.0f;
  const float step = 360.0f / (float)n;
  const float q = (a + step * 0.5f) / step;
  int k = (int)floorf(q);
  if (edgeDeg) {
    const float rel = (q - (float)k) * step;            // 0..step from the wedge's start edge
    *edgeDeg = rel < step - rel ? rel : step - rel;
  }
  return (uint8_t)(k % n);
}

int cmdrDragPoints(int px) {
  const int dead = 10;
  const int a = (px < 0 ? -px : px) - dead;
  if (a <= 0) return 0;
  int p;
  if (a <= 140) p = 1 + a / 14;                 // 1..11 over the first 150 px
  else p = 11 + (a - 140) / 7;                  // then it speeds up
  if (p > 99) p = 99;
  return px < 0 ? -p : p;
}

// ---- storage ---------------------------------------------------------------
// [0]'C' [1]version [2]flags(bit0 active, bit1 inTracker) [3]n [4..5]start life
// [6..17]life x6 [18..23]poison x6 [24..59]dmg 6x6 [60..71]dex x6 [72..73]crc16
#define CMDR_VER 1
#define CMDR_LEN 74

static uint16_t crc16(const uint8_t *p, size_t n) {
  uint16_t c = 0xFFFF;
  for (size_t i = 0; i < n; i++) {
    c ^= (uint16_t)p[i] << 8;
    for (int b = 0; b < 8; b++) c = (c & 0x8000) ? (uint16_t)((c << 1) ^ 0x1021) : (uint16_t)(c << 1);
  }
  return c;
}
static void put16(uint8_t *o, uint16_t v) { o[0] = (uint8_t)v; o[1] = (uint8_t)(v >> 8); }
static uint16_t get16(const uint8_t *o) { return (uint16_t)(o[0] | (o[1] << 8)); }

size_t cmdrPack(const CmdrGame &g, uint8_t *out, size_t cap) {
  if (!out || cap < CMDR_LEN) return 0;
  out[0] = 'C';
  out[1] = CMDR_VER;
  out[2] = (uint8_t)((g.active ? 1 : 0) | (g.inTracker ? 2 : 0));
  out[3] = g.n;
  put16(out + 4, (uint16_t)g.startLife);
  for (int i = 0; i < CMDR_MAX_PLAYERS; i++) put16(out + 6 + 2 * i, (uint16_t)g.life[i]);
  for (int i = 0; i < CMDR_MAX_PLAYERS; i++) out[18 + i] = g.poison[i];
  for (int v = 0; v < CMDR_MAX_PLAYERS; v++)
    for (int a = 0; a < CMDR_MAX_PLAYERS; a++) out[24 + v * CMDR_MAX_PLAYERS + a] = g.dmg[v][a];
  for (int i = 0; i < CMDR_MAX_PLAYERS; i++) put16(out + 60 + 2 * i, (uint16_t)g.dex[i]);
  put16(out + 72, crc16(out, 72));
  return CMDR_LEN;
}

// Never trust a stored record: wrong length, version or checksum, or a number
// out of range, and it is "no game" -- the player sets up a new one.
bool cmdrUnpack(CmdrGame &g, const uint8_t *in, size_t n) {
  if (!in || n != CMDR_LEN || in[0] != 'C' || in[1] != CMDR_VER) return false;
  if (get16(in + 72) != crc16(in, 72)) return false;
  if (in[3] < CMDR_MIN_PLAYERS || in[3] > CMDR_MAX_PLAYERS) return false;
  CmdrGame t;
  t.active = (in[2] & 1) != 0;
  t.inTracker = (in[2] & 2) != 0;
  t.n = in[3];
  t.startLife = (int16_t)get16(in + 4);
  if (t.startLife < 1 || t.startLife > CMDR_LIFE_MAX) return false;
  for (int i = 0; i < CMDR_MAX_PLAYERS; i++) {
    t.life[i] = (int16_t)get16(in + 6 + 2 * i);
    if (t.life[i] < CMDR_LIFE_MIN || t.life[i] > CMDR_LIFE_MAX) return false;
    t.poison[i] = in[18 + i];
    t.dex[i] = (int16_t)get16(in + 60 + 2 * i);
    if (t.dex[i] < 0) return false;
  }
  for (int v = 0; v < CMDR_MAX_PLAYERS; v++)
    for (int a = 0; a < CMDR_MAX_PLAYERS; a++) t.dmg[v][a] = in[24 + v * CMDR_MAX_PLAYERS + a];
  g = t;
  return true;
}

#define CMDR_NS "tpcmdr"
void cmdrLoad(CmdrGame &g) {
  g = CmdrGame();
  Preferences p;
  if (!p.begin(CMDR_NS, true)) return;
  uint8_t b[CMDR_PACK_MAX];
  const size_t n = p.getBytesLength("game");
  if (n == CMDR_LEN && p.getBytes("game", b, sizeof(b)) == CMDR_LEN) {
    CmdrGame t;
    if (cmdrUnpack(t, b, n)) g = t;
  }
  p.end();
  cmdrUndoClear();
}

void cmdrSave(const CmdrGame &g) {
  Preferences p;
  if (!p.begin(CMDR_NS, false)) return;
  uint8_t b[CMDR_PACK_MAX];
  const size_t n = cmdrPack(g, b, sizeof(b));
  if (n) p.putBytes("game", b, n);
  p.end();
}
