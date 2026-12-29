#include "meet.h"
#include "dex.h"
#include "pet.h"        // MAX_LEVEL
#include <Arduino.h>
#include <Preferences.h>
#include <string.h>

// See meet.h. Packets are [type][proto][sender id, 8 bytes][body]; anything short, of
// another protocol, from ourselves or malformed is dropped, never half-read.
#define MH (2 + MEET_ID_LEN)

// ---------------------------------------------------------------- the profile on the wire

static void cleanName(char *dst, const uint8_t *src) {
  int n = 0;
  for (int i = 0; i < MEET_NAME_LEN && src[i]; i++) {
    const uint8_t c = src[i];
    dst[n++] = (c >= 0x20 && c <= 0x7E) ? (char)c : '?';
  }
  while (n > 0 && dst[n - 1] == ' ') n--;
  dst[n] = 0;
}

void meetProfileToWire(const MeetProfile &p, uint8_t *o) {
  memset(o, 0, MEET_PROFILE_WIRE);
  for (int i = 0; i < MEET_NAME_LEN && p.name[i]; i++) o[i] = (uint8_t)p.name[i];
  o[12] = p.avatar;
  o[13] = p.look;
  o[14] = (uint8_t)p.dex; o[15] = (uint8_t)(p.dex >> 8);
  o[16] = p.shiny ? 1 : 0;
  o[17] = p.level;
  o[18] = (uint8_t)p.guest[0]; o[19] = (uint8_t)(p.guest[0] >> 8);
  o[20] = (uint8_t)p.guest[1]; o[21] = (uint8_t)(p.guest[1] >> 8);
  o[22] = p.guestShiny & 3;
}

// What a stranger sends is never trusted: a name is printable ASCII, a species is a real
// one (or 0), a level is a level. The screen indexes tables with these.
void meetProfileFromWire(const uint8_t *in, MeetProfile *p) {
  memset(p, 0, sizeof(*p));
  cleanName(p->name, in);
  p->avatar = in[12];
  p->look = in[13];
  auto dex = [](int v) -> int16_t { return (v >= 1 && v <= DEX_COUNT) ? (int16_t)v : 0; };
  p->dex = dex(in[14] | (in[15] << 8));
  p->shiny = in[16] ? 1 : 0;
  p->level = in[17] < 1 ? 1 : (in[17] > MAX_LEVEL ? MAX_LEVEL : in[17]);
  p->guest[0] = dex(in[18] | (in[19] << 8));
  p->guest[1] = dex(in[20] | (in[21] << 8));
  p->guestShiny = in[22] & 3;
}

// ---------------------------------------------------------------- the friend list

#define STORE_NS "tpfriend"
#define REC_WIRE (MEET_ID_LEN + 4 + MEET_PROFILE_WIRE + 6)   // 41

static uint32_t rnd32() { return ((uint32_t)random(0x10000) << 16) | (uint32_t)random(0x10000); }
static uint32_t mix32(uint32_t a, uint32_t b) {
  uint32_t h = 2166136261u;
  for (int i = 0; i < 4; i++) { h = (h ^ ((a >> (i * 8)) & 0xFF)) * 16777619u; }
  for (int i = 0; i < 4; i++) { h = (h ^ ((b >> (i * 8)) & 0xFF)) * 16777619u; }
  return h ? h : 1;
}

static void recToWire(const MeetFriend &f, uint8_t *o) {
  memcpy(o, f.id, MEET_ID_LEN);
  o[8] = (uint8_t)f.tok; o[9] = (uint8_t)(f.tok >> 8); o[10] = (uint8_t)(f.tok >> 16); o[11] = (uint8_t)(f.tok >> 24);
  meetProfileToWire(f.p, o + 12);
  memcpy(o + 12 + MEET_PROFILE_WIRE, f.mac, 6);
}
static void recFromWire(const uint8_t *i, MeetFriend *f) {
  memcpy(f->id, i, MEET_ID_LEN);
  f->tok = (uint32_t)i[8] | ((uint32_t)i[9] << 8) | ((uint32_t)i[10] << 16) | ((uint32_t)i[11] << 24);
  meetProfileFromWire(i + 12, &f->p);
  memcpy(f->mac, i + 12 + MEET_PROFILE_WIRE, 6);
}

MeetStore &meetStoreDefault() {
  static MeetStore s;
  return s;
}

void MeetStore::write() {
  dirty = false;
  if (!persist) return;
  Preferences p;
  if (!p.begin(STORE_NS, false)) return;
  uint8_t b[2 + MEET_FRIENDS_MAX * REC_WIRE];
  b[0] = 1;
  b[1] = n;
  for (uint8_t i = 0; i < n; i++) recToWire(fr[i], b + 2 + i * REC_WIRE);
  p.putBytes("list", b, 2 + (size_t)n * REC_WIRE);
  p.end();
}

void MeetStore::load() {
  n = 0;
  dirty = false;
  selfSet = false;
  if (!persist) return;
  Preferences p;
  if (!p.begin(STORE_NS, false)) return;
  if (p.getBytesLength("me") == MEET_ID_LEN) {
    p.getBytes("me", self, MEET_ID_LEN);
    bool zero = true;
    for (int i = 0; i < MEET_ID_LEN; i++) if (self[i]) zero = false;
    selfSet = !zero;
  }
  uint8_t b[2 + MEET_FRIENDS_MAX * REC_WIRE];
  const size_t len = p.getBytesLength("list");
  if (len >= 2 && len <= sizeof(b) && p.getBytes("list", b, len) == len && b[0] == 1) {
    const uint8_t cnt = b[1];
    for (uint8_t i = 0; i < cnt && i < MEET_FRIENDS_MAX && 2 + (size_t)(i + 1) * REC_WIRE <= len; i++) {
      MeetFriend f;
      recFromWire(b + 2 + i * REC_WIRE, &f);
      if (index(f.id) < 0) fr[n++] = f;
    }
  }
  p.end();
}

// This board's id: random, made the first time it is needed (not at start-up, which would
// spend random numbers the game's own sequence did not expect), kept for good, never all zero.
const uint8_t *MeetStore::selfId() {
  if (!selfSet) {
    for (int i = 0; i < MEET_ID_LEN; i += 4) { const uint32_t r = rnd32(); memcpy(self + i, &r, 4); }
    if (!self[0] && !self[1]) self[0] = 1;
    selfSet = true;
    if (persist) {
      Preferences p;
      if (p.begin(STORE_NS, false)) { p.putBytes("me", self, MEET_ID_LEN); p.end(); }
    }
  }
  return self;
}
int MeetStore::index(const uint8_t *id) const {
  for (uint8_t i = 0; i < n; i++) if (!memcmp(fr[i].id, id, MEET_ID_LEN)) return i;
  return -1;
}
bool MeetStore::upsert(const uint8_t *id, uint32_t tok, const MeetProfile &p, const uint8_t *mac) {
  int i = index(id);
  if (i < 0) {
    if (n >= MEET_FRIENDS_MAX) return false;
    i = n++;
  }
  memcpy(fr[i].id, id, MEET_ID_LEN);
  fr[i].tok = tok;
  fr[i].p = p;
  memcpy(fr[i].mac, mac, 6);
  write();
  return true;
}
bool MeetStore::remove(uint8_t i) {
  if (i >= n) return false;
  for (uint8_t k = i; k + 1 < n; k++) fr[k] = fr[k + 1];
  n--;
  write();
  return true;
}
void MeetStore::clear() {
  n = 0;
  dirty = false;
  if (!persist) return;
  Preferences p;
  if (p.begin(STORE_NS, false)) { p.remove("list"); p.end(); }
}
void MeetStore::flush() { if (dirty) write(); }

// ---------------------------------------------------------------- the conversation

static void tx(Meet &m, const uint8_t *mac, uint8_t type, const uint8_t *body, uint8_t n) {
  if (!m.send || n > MEET_MAX_PAYLOAD) return;
  uint8_t pkt[MH + MEET_MAX_PAYLOAD];
  pkt[0] = type;
  pkt[1] = MEET_PROTO;
  memcpy(pkt + 2, m.st->selfId(), MEET_ID_LEN);
  if (n) memcpy(pkt + MH, body, n);
  m.send(m.ctx, mac, pkt, (uint8_t)(MH + n));
}
static void put32(uint8_t *o, uint32_t v) { o[0] = (uint8_t)v; o[1] = (uint8_t)(v >> 8); o[2] = (uint8_t)(v >> 16); o[3] = (uint8_t)(v >> 24); }
static uint32_t get32(const uint8_t *i) { return (uint32_t)i[0] | ((uint32_t)i[1] << 8) | ((uint32_t)i[2] << 16) | ((uint32_t)i[3] << 24); }

static void sendBeacon(Meet &m) {
  uint8_t b[MEET_PROFILE_WIRE + 1];
  meetProfileToWire(m.me, b);
  b[MEET_PROFILE_WIRE] = m.flags;
  tx(m, nullptr, MT_BEACON, b, sizeof(b));
}
static void sendProfileAnd32(Meet &m, const uint8_t *mac, uint8_t type, uint32_t v) {
  uint8_t b[MEET_PROFILE_WIRE + 4];
  meetProfileToWire(m.me, b);
  put32(b + MEET_PROFILE_WIRE, v);
  tx(m, mac, type, b, sizeof(b));
}
// A visit sends the profile and the whole room in one packet: a bigger ROOM_MAX has to fit it.
static_assert(MEET_PROFILE_WIRE + ROOM_WIRE_MAX <= MEET_MAX_PAYLOAD, "a full room no longer fits one visit packet");
static void sendRoom(Meet &m, const uint8_t *mac) {
  uint8_t b[MEET_PROFILE_WIRE + ROOM_WIRE_MAX];
  meetProfileToWire(m.me, b);
  const size_t n = roomToBytes(m.roomSrc ? *m.roomSrc : roomOwn(), b + MEET_PROFILE_WIRE);
  tx(m, mac, MT_ROOM, b, (uint8_t)(MEET_PROFILE_WIRE + n));
}

#define ANS_MEMORY_MS 12000

static uint32_t accNonceFor(Meet &m, uint32_t reqNonce) { return mix32(reqNonce, get32(m.st->selfId())); }

void Meet::begin() {
  on = true;
  for (auto &n : nearby) n.used = false;
  askPending = false;
  out = MX_NONE;
  outState = MS_IDLE;
  visitGot = false;
  battleGo = false;
  beaconAt = 0;
  beaconSeq = 0;
  wantTick = true;
  ansKind = 0;
}
void Meet::end() {
  on = false;
  askPending = false;
  out = MX_NONE;
  outState = MS_IDLE;
  st->flush();
}

uint8_t Meet::nearCount() const { uint8_t n = 0; for (auto &x : nearby) if (x.used) n++; return n; }
int Meet::nearIndexOf(const uint8_t *id) const {
  for (int i = 0; i < MEET_NEAR_MAX; i++) if (nearby[i].used && !memcmp(nearby[i].id, id, MEET_ID_LEN)) return i;
  return -1;
}
bool Meet::nearIsFriend(uint8_t i) const { return i < MEET_NEAR_MAX && nearby[i].used && st->index(nearby[i].id) >= 0; }

static void learnFriend(MeetStore *st, const uint8_t *id, const MeetProfile &p, const uint8_t *mac) {
  const int fi = st->index(id);
  if (fi < 0) return;
  st->fr[fi].p = p;
  memcpy(st->fr[fi].mac, mac, 6);
  st->dirty = true;
}

void Meet::onPacket(const uint8_t *mac, const uint8_t *buf, uint8_t len, uint32_t now) {
  if (!on || !mac || len < MH || buf[1] != MEET_PROTO) return;
  const uint8_t type = buf[0];
  const uint8_t *id = buf + 2;
  const uint8_t *body = buf + MH;
  const uint8_t n = (uint8_t)(len - MH);
  if (!memcmp(id, st->selfId(), MEET_ID_LEN)) return;   // our own echo
  switch (type) {
    case MT_BEACON: {
      if (n < MEET_PROFILE_WIRE + 1) return;
      MeetProfile p;
      meetProfileFromWire(body, &p);
      int slot = nearIndexOf(id);
      const bool fresh = slot < 0;
      if (slot < 0) {   // a free place, else the one longest unheard of
        uint32_t oldest = 0xFFFFFFFF; int pick = 0;
        for (int i = 0; i < MEET_NEAR_MAX; i++) {
          if (!nearby[i].used) { pick = i; oldest = 0; break; }
          if (nearby[i].seen < oldest) { oldest = nearby[i].seen; pick = i; }
        }
        slot = pick;
      }
      MeetNear &x = nearby[slot];
      x.used = true;
      memcpy(x.id, id, MEET_ID_LEN);
      memcpy(x.mac, mac, 6);
      x.p = p;
      x.flags = body[MEET_PROFILE_WIRE];
      x.seen = now;
      learnFriend(st, id, p, mac);
      if (fresh) news++;
      break;
    }
    case MT_REQ: {   // let us be friends
      if (n < MEET_PROFILE_WIRE + 4) return;
      MeetProfile p;
      meetProfileFromWire(body, &p);
      const uint32_t reqNonce = get32(body + MEET_PROFILE_WIRE);
      if (ansKind == MT_REQ && !memcmp(ansId, id, MEET_ID_LEN) && ansNonce == reqNonce && now - ansAt < ANS_MEMORY_MS) {
        if (ansYes) sendProfileAnd32(*this, mac, MT_ACC, accNonceFor(*this, reqNonce));   // the same answer again
        else tx(*this, mac, MT_NO, nullptr, 0);
        return;
      }
      if (st->index(id) >= 0) {   // already friends (they lost us, or added us again): refresh, no question asked
        if (!st->upsert(id, reqNonce ^ accNonceFor(*this, reqNonce), p, mac)) return;
        sendProfileAnd32(*this, mac, MT_ACC, accNonceFor(*this, reqNonce));
        memcpy(ansId, id, MEET_ID_LEN); ansKind = MT_REQ; ansYes = true; ansNonce = reqNonce; ansAt = now;
        news++;
        return;
      }
      if (askPending) {   // one question at a time; the same asker just keeps it alive
        if (askKind == MT_REQ && !memcmp(askId, id, MEET_ID_LEN)) askAt = now;
        return;
      }
      askPending = true;
      askKind = MT_REQ;
      memcpy(askId, id, MEET_ID_LEN);
      memcpy(askMac, mac, 6);
      askP = p;
      askNonce = reqNonce;
      askAt = now;
      news++;
      break;
    }
    case MT_ACC: {
      if (n < MEET_PROFILE_WIRE + 4 || out != MX_ADD || outState != MS_WAITING || memcmp(outId, id, MEET_ID_LEN)) return;
      MeetProfile p;
      meetProfileFromWire(body, &p);
      const uint32_t theirs = get32(body + MEET_PROFILE_WIRE);
      outTok = outNonce ^ theirs;
      if (!st->upsert(id, outTok, p, mac)) { outState = MS_DENIED; outDeny = MD_BUSY; return; }
      outState = MS_DONE;
      news++;
      break;
    }
    case MT_NO: case MT_BATTLE_NO: {
      const uint8_t want = type == MT_NO ? MX_ADD : MX_BATTLE;
      if (out == want && outState == MS_WAITING && !memcmp(outId, id, MEET_ID_LEN)) { outState = MS_REFUSED; news++; }
      break;
    }
    case MT_VISIT: case MT_BATTLE: {
      if (n < (type == MT_BATTLE ? 8 : 4)) return;
      const uint32_t inviteNonce = type == MT_BATTLE ? get32(body + 4) : 0;   // tells this invitation from the last
      const int fi = st->index(id);
      uint8_t reason = 0;
      if (fi < 0 || st->fr[fi].tok != get32(body)) reason = MD_NOT_FRIENDS;
      else if (!(flags & (type == MT_VISIT ? MF_VISITS : MF_BATTLES))) reason = MD_CLOSED;
      if (reason) { tx(*this, mac, MT_DENY, &reason, 1); return; }
      learnFriend(st, id, st->fr[fi].p, mac);
      if (type == MT_VISIT) { sendRoom(*this, mac); return; }
      // a battle is a question for the player
      if (ansKind == MT_BATTLE && !memcmp(ansId, id, MEET_ID_LEN) && ansNonce == inviteNonce && now - ansAt < ANS_MEMORY_MS) {
        if (ansYes) tx(*this, mac, MT_BATTLE_ACC, nullptr, 0); else tx(*this, mac, MT_BATTLE_NO, nullptr, 0);
        return;
      }
      if (askPending) {
        if (askKind == MT_BATTLE && !memcmp(askId, id, MEET_ID_LEN)) { askAt = now; askNonce = inviteNonce; }
        else { reason = MD_BUSY; tx(*this, mac, MT_DENY, &reason, 1); }
        return;
      }
      askPending = true;
      askKind = MT_BATTLE;
      memcpy(askId, id, MEET_ID_LEN);
      memcpy(askMac, mac, 6);
      askP = st->fr[fi].p;
      askNonce = inviteNonce;
      askAt = now;
      news++;
      break;
    }
    case MT_ROOM: {
      if (n < MEET_PROFILE_WIRE + 7 || out != MX_VISIT || outState != MS_WAITING || memcmp(outId, id, MEET_ID_LEN)) return;
      MeetProfile p;
      meetProfileFromWire(body, &p);
      Room r;
      if (!roomFromBytes(body + MEET_PROFILE_WIRE, n - MEET_PROFILE_WIRE, &r)) { outState = MS_DENIED; outDeny = MD_BUSY; return; }
      visitRoom = r;
      visitProfile = p;
      memcpy(visitId, id, MEET_ID_LEN);
      visitGot = true;
      learnFriend(st, id, p, mac);
      outState = MS_DONE;
      news++;
      break;
    }
    case MT_DENY: {
      if (n < 1 || outState != MS_WAITING || (out != MX_VISIT && out != MX_BATTLE) || memcmp(outId, id, MEET_ID_LEN)) return;
      outState = MS_DENIED;
      outDeny = body[0];
      news++;
      break;
    }
    case MT_BATTLE_ACC: {
      if (out != MX_BATTLE || outState != MS_WAITING || memcmp(outId, id, MEET_ID_LEN)) return;
      outState = MS_DONE;
      battleGo = true;
      battleHost = true;   // the one who asked hosts
      news++;
      break;
    }
    default: break;
  }
}

void Meet::answer(bool yes, uint32_t now) {
  if (!askPending) return;
  askPending = false;
  memcpy(ansId, askId, MEET_ID_LEN);
  ansKind = askKind;
  ansYes = yes;
  ansNonce = askNonce;
  ansAt = now;
  if (askKind == MT_REQ) {
    if (yes) {
      const uint32_t acc = accNonceFor(*this, askNonce);
      if (!st->upsert(askId, askNonce ^ acc, askP, askMac)) { ansYes = false; tx(*this, askMac, MT_NO, nullptr, 0); return; }
      sendProfileAnd32(*this, askMac, MT_ACC, acc);
      news++;
    } else {
      tx(*this, askMac, MT_NO, nullptr, 0);
    }
  } else {
    if (yes) {
      tx(*this, askMac, MT_BATTLE_ACC, nullptr, 0);
      battleGo = true;
      battleHost = false;
      news++;
    } else {
      tx(*this, askMac, MT_BATTLE_NO, nullptr, 0);
    }
  }
}

static void sendOut(Meet &m) {
  switch (m.out) {
    case MX_ADD: sendProfileAnd32(m, m.outMac, MT_REQ, m.outNonce); break;
    case MX_VISIT: { uint8_t b[4]; put32(b, m.outTok); tx(m, m.outMac, MT_VISIT, b, 4); break; }
    case MX_BATTLE: { uint8_t b[8]; put32(b, m.outTok); put32(b + 4, m.outNonce); tx(m, m.outMac, MT_BATTLE, b, 8); break; }
    default: break;
  }
}

static bool startOut(Meet &m, uint8_t kind, const uint8_t *id, const uint8_t *mac, uint32_t tok, uint32_t now) {
  if (!m.on || (m.out != MX_NONE && m.outState == MS_WAITING)) return false;
  m.out = kind;
  m.outState = MS_WAITING;
  m.outDeny = 0;
  memcpy(m.outId, id, MEET_ID_LEN);
  memcpy(m.outMac, mac, 6);
  m.outTok = tok;
  m.outNonce = rnd32() | 1;
  m.outSince = m.outTx = now;
  m.outSeq = 0;
  if (kind == MX_VISIT) m.visitGot = false;
  if (kind == MX_BATTLE) m.battleGo = false;
  sendOut(m);
  return true;
}

bool Meet::askToBeFriends(uint8_t i, uint32_t now) {
  if (i >= MEET_NEAR_MAX || !nearby[i].used || st->index(nearby[i].id) >= 0 || st->n >= MEET_FRIENDS_MAX) return false;
  return startOut(*this, MX_ADD, nearby[i].id, nearby[i].mac, 0, now);
}
bool Meet::askToVisit(uint8_t fi, uint32_t now) {
  const MeetFriend *f = fi < st->n ? &st->fr[fi] : nullptr;
  if (!f) return false;
  const int ni = nearIndexOf(f->id);
  if (ni < 0) return false;   // not here, or not listening
  return startOut(*this, MX_VISIT, f->id, nearby[ni].mac, f->tok, now);
}
bool Meet::askToBattle(uint8_t fi, uint32_t now) {
  const MeetFriend *f = fi < st->n ? &st->fr[fi] : nullptr;
  if (!f) return false;
  const int ni = nearIndexOf(f->id);
  if (ni < 0 || !(nearby[ni].flags & MF_BATTLES)) return false;
  return startOut(*this, MX_BATTLE, f->id, nearby[ni].mac, f->tok, now);
}
void Meet::cancelOut() { out = MX_NONE; outState = MS_IDLE; }

void Meet::tick(uint32_t now) {
  if (!on) return;
  // announce ourselves: a second apart, give or take, so two boards do not lock step
  const uint32_t gap = MEET_BEACON_MS + (uint32_t)((beaconSeq * 97u) % MEET_BEACON_JITTER_MS);
  if (!beaconAt || now - beaconAt >= gap) {
    sendBeacon(*this);
    beaconAt = now ? now : 1;
    beaconSeq++;
  }
  for (auto &x : nearby) if (x.used && now - x.seen > MEET_NEAR_TTL_MS) x.used = false;
  if (askPending && now - askAt > MEET_ASK_TTL_MS) askPending = false;
  if (outState == MS_WAITING) {
    if (now - outSince > MEET_GIVE_UP_MS) { outState = MS_NO_ANSWER; news++; return; }
    const uint32_t every = MEET_RESEND_MS + (uint32_t)((outSeq * 61u) % 120u);   // jittered, as link.cpp's are
    if (now - outTx >= every) { sendOut(*this); outTx = now; outSeq++; }
  }
}
