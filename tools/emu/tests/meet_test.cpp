// Friends nearby (fork): the protocol in meet.cpp, with two boards cross-wired in one
// process over a fake radio. Nothing here touches ESP-NOW; that is proved on two boards.
//
// What matters: boards find each other from beacons; a friend request is a question the
// player answers; a room is shown only to a friend holding the token both boards made,
// and only when visits are on; a battle is asked and answered the same way; a radio that
// drops one frame in three loses nothing but time; a board that never answers is a
// visible "no answer", never a hang; and nothing a stranger sends can be half-read,
// index a table out of range, or fill the lists past their size.
#include "Arduino.h"
#include "Preferences.h"
#include "pet.h"
#include "party.h"
#include "room.h"
#include "roomart.h"
#include "meet.h"
#include <cstdio>
#include <cstring>
#include <vector>
#ifndef TAMA_NATIVE_TEST
uint32_t g_seed = 13; FakeSerial Serial; FakeESP ESP; FakeWire Wire;
volatile int g_touchX = 0, g_touchY = 0; volatile bool g_touchDown = false; bool wasPressed = false;
uint32_t millis() { return 0; }
void FakeESP::restart() { exit(0); }
int FakeSerial::available() { return 0; } String FakeSerial::readStringUntil(char) { return String(""); }
void sfxPlay(uint8_t) {}
#endif

static int bad = 0;
static void ck(bool ok, const char *w) { printf("%s  %s\n", ok ? "PASS" : "FAIL", w); if (!ok) bad++; }

// ---- a fake radio: every board hears every other, in order, with an optional loss pattern
struct Pkt { int to; uint8_t from[6]; std::vector<uint8_t> b; };
struct Radio;
struct Port { Radio *r; int self; };
struct Radio {
  Meet *dev[3] = { nullptr, nullptr, nullptr };
  uint8_t mac[3][6] = { {0xA0, 1, 2, 3, 4, 5}, {0xB0, 1, 2, 3, 4, 5}, {0xC0, 1, 2, 3, 4, 5} };
  bool up[3] = { true, true, true };
  std::vector<Pkt> q;
  int lossEvery = 0;       // 0 none; n: every nth frame is lost
  int count = 0;
  int sent = 0;
  Port port[3];
  Radio() { for (int i = 0; i < 3; i++) port[i] = { this, i }; }
};
static void radioSend(void *ctx, const uint8_t *mac, const uint8_t *buf, uint8_t len) {
  Port *p = (Port *)ctx;
  Radio *r = p->r;
  r->sent++;
  if (r->lossEvery && (++r->count % r->lossEvery) == 0) return;   // a dropped frame
  for (int i = 0; i < 3; i++) {
    if (i == p->self || !r->dev[i] || !r->up[i]) continue;
    if (mac && memcmp(mac, r->mac[i], 6)) continue;                // unicast: only its owner
    r->q.push_back(Pkt{ i, {0}, std::vector<uint8_t>(buf, buf + len) });
    memcpy(r->q.back().from, r->mac[p->self], 6);
  }
}
static uint32_t gNow = 1000;
static void pump(Radio &r) {
  while (!r.q.empty()) {
    Pkt p = r.q.front();
    r.q.erase(r.q.begin());
    r.dev[p.to]->onPacket(p.from, p.b.data(), (uint8_t)p.b.size(), gNow);
  }
}
static void run(Radio &r, uint32_t ms) {   // advance time in 50 ms steps, ticking every board
  for (uint32_t t = 0; t < ms; t += 50) {
    gNow += 50;
    for (int i = 0; i < 3; i++) if (r.dev[i] && r.up[i]) r.dev[i]->tick(gNow);
    pump(r);
  }
}
static MeetProfile prof(const char *name, int dex, int level, bool shiny = false) {
  MeetProfile p;
  memset(&p, 0, sizeof(p));
  snprintf(p.name, sizeof(p.name), "%s", name);
  p.avatar = 3; p.dex = (int16_t)dex; p.level = (uint8_t)level; p.shiny = shiny;
  p.guest[0] = 7; p.guest[1] = 133; p.guestShiny = 2;
  return p;
}
static bool sameRoom(const Room &a, const Room &b) {
  if (a.wall != b.wall || a.trim != b.trim || a.floor != b.floor || a.n != b.n) return false;
  for (int i = 0; i < a.n; i++)
    if (a.item[i].kind != b.item[i].kind || a.item[i].x != b.item[i].x || a.item[i].y != b.item[i].y) return false;
  return true;
}

int main() {
  Pet pet; pet.begin();
  roomBindPet(&pet); roomBegin(); roomClearAll();
  // B's room, the one a visitor will see: a chair or two on the starter paper, trim and floor
  furnGive(FURN_OAK_CHAIR, 3);
  ck(roomPlace(FURN_OAK_CHAIR, 3, 3) == RF_OK && roomPlace(FURN_OAK_CHAIR, 5, 3) == RF_OK, "B has furnished a room");
  const Room bRoom = room();

  MeetStore sa, sb, sc;
  sa.persist = sb.persist = sc.persist = false;
  Meet A, B, C;
  A.st = &sa; B.st = &sb; C.st = &sc;
  A.setProfile(prof("ASH", 25, 30));
  B.setProfile(prof("MISTY", 121, 44, true));
  C.setProfile(prof("GARY", 9, 50));
  ck(memcmp(sa.selfId(), sb.selfId(), MEET_ID_LEN) != 0, "each board has its own id");

  Radio R;
  R.dev[0] = &A; R.dev[1] = &B;
  A.send = radioSend; A.ctx = &R.port[0];
  B.send = radioSend; B.ctx = &R.port[1];
  C.send = radioSend; C.ctx = &R.port[2];
  A.begin(); B.begin();

  // ---------------------------------------------------------------- finding each other
  run(R, 1500);
  ck(A.nearCount() == 1 && B.nearCount() == 1, "two boards listening find each other from their beacons");
  const int bi = A.nearIndexOf(sb.selfId());
  ck(bi >= 0 && !strcmp(A.nearby[bi].p.name, "MISTY") && A.nearby[bi].p.dex == 121 && A.nearby[bi].p.shiny &&
         A.nearby[bi].p.level == 44 && A.nearby[bi].p.guest[1] == 133 && A.nearby[bi].p.guestShiny == 2,
     "A sees B's name, active creature, level, shininess and room guests");
  ck(!A.nearIsFriend(bi), "a stranger is not a friend");

  // a board that stops listening goes out of the list
  R.up[1] = false;
  run(R, MEET_NEAR_TTL_MS + 1200);
  ck(A.nearCount() == 0, "a board not heard from for a few seconds drops off the list");
  R.up[1] = true;
  run(R, 1500);
  ck(A.nearCount() == 1, "and is back when it is heard again");

  // ---------------------------------------------------------------- strangers cannot see rooms
  {
    uint8_t body[4] = { 1, 2, 3, 4 };
    uint8_t pkt[10 + 4];
    pkt[0] = MT_VISIT; pkt[1] = MEET_PROTO; memcpy(pkt + 2, sa.selfId(), MEET_ID_LEN); memcpy(pkt + 10, body, 4);
    B.onPacket(R.mac[0], pkt, sizeof(pkt), gNow);
    pump(R);
    ck(!A.visitGot, "a visit asked by a stranger shows nothing");
    ck(!B.askToVisit(0, gNow), "and nobody can ask to visit someone who is not a friend");
  }

  // ---------------------------------------------------------------- becoming friends
  ck(A.askToBeFriends((uint8_t)bi, gNow), "A asks B to be friends");
  run(R, 200);
  ck(B.askPending && B.askKind == MT_REQ && !strcmp(B.askP.name, "ASH") && A.outState == MS_WAITING,
     "B is asked, and sees who is asking");
  B.answer(false, gNow);
  run(R, 300);
  ck(A.outState == MS_REFUSED && sa.n == 0 && sb.n == 0, "B says no: A is told, and nobody is a friend");

  ck(A.askToBeFriends((uint8_t)bi, gNow), "A asks again");
  run(R, 200);
  ck(B.askPending, "B is asked again");
  B.answer(true, gNow);
  run(R, 300);
  ck(A.outState == MS_DONE && sa.n == 1 && sb.n == 1, "B says yes: both lists have one friend");
  ck(sa.fr[0].tok == sb.fr[0].tok && sa.fr[0].tok != 0, "and both made the same token");
  ck(!memcmp(sa.fr[0].id, sb.selfId(), MEET_ID_LEN) && !strcmp(sa.fr[0].p.name, "MISTY") && !strcmp(sb.fr[0].p.name, "ASH"),
     "each holds the other's id and name");
  ck(A.nearIsFriend((uint8_t)bi), "B is a friend in A's list of who is near");
  ck(!A.askToBeFriends((uint8_t)bi, gNow), "a friend cannot be asked again");

  // ---------------------------------------------------------------- visiting
  ck(A.askToVisit(0, gNow), "A asks to visit B");
  run(R, 400);
  ck(A.outState == MS_DONE && A.visitGot, "B shows its room");
  ck(sameRoom(A.visitRoom, bRoom), "and it is B's room, piece for piece");
  ck(!strcmp(A.visitProfile.name, "MISTY") && A.visitProfile.dex == 121, "with B's trainer and creature");
  A.cancelOut();

  B.flags &= (uint8_t)~MF_VISITS;
  ck(A.askToVisit(0, gNow), "A asks again, but B has turned visits off");
  run(R, 400);
  ck(A.outState == MS_DENIED && A.outDeny == MD_CLOSED && !A.visitGot, "B says so, and no room is shown");
  B.flags |= MF_VISITS;
  A.cancelOut();

  // ---------------------------------------------------------------- battling
  ck(A.askToBattle(0, gNow), "A asks B to battle");
  run(R, 200);
  ck(B.askPending && B.askKind == MT_BATTLE, "B is asked");
  B.answer(false, gNow);
  run(R, 300);
  ck(A.outState == MS_REFUSED && !A.battleGo && !B.battleGo, "B declines: no battle");
  A.cancelOut();
  ck(A.askToBattle(0, gNow), "A asks again");
  run(R, 200);
  B.answer(true, gNow);
  run(R, 300);
  ck(A.battleGo && A.battleHost && B.battleGo && !B.battleHost, "B accepts: both go to the battle, the asker hosting");
  A.battleGo = B.battleGo = false;
  A.cancelOut();

  // ---------------------------------------------------------------- a friend who forgot us
  {
    sb.remove(0);   // B removes A from its list
    ck(A.askToVisit(0, gNow), "A, still holding the token, asks to visit");
    run(R, 400);
    ck(A.outState == MS_DENIED && A.outDeny == MD_NOT_FRIENDS && !A.visitGot, "B no longer knows A: refused, nothing shown");
    A.cancelOut();
    // and A adds B again: B is asked afresh, a new token is made on both sides
    sa.remove(0);
    run(R, 1200);
    const int b2 = A.nearIndexOf(sb.selfId());
    ck(A.askToBeFriends((uint8_t)b2, gNow), "A adds B again");
    run(R, 200);
    B.answer(true, gNow);
    run(R, 300);
    ck(sa.n == 1 && sb.n == 1 && sa.fr[0].tok == sb.fr[0].tok, "friends again, with the same token on both sides");
    // A loses B but B still has A: when A asks, B refreshes without asking
    sa.remove(0);
    run(R, 1200);
    const int b3 = A.nearIndexOf(sb.selfId());
    ck(A.askToBeFriends((uint8_t)b3, gNow), "A, who lost B, asks while B still has A");
    run(R, 400);
    ck(!B.askPending && A.outState == MS_DONE && sa.n == 1 && sb.n == 1 && sa.fr[0].tok == sb.fr[0].tok,
       "B is already friends: no question, the token refreshed on both");
    ck(A.askToVisit(0, gNow), "and visiting works again");
    run(R, 400);
    ck(A.visitGot && sameRoom(A.visitRoom, bRoom), "with B's room");
    A.cancelOut();
  }

  // ---------------------------------------------------------------- a lossy radio
  {
    R.lossEvery = 3;
    int ok = 0, tries = 8;
    for (int k = 0; k < tries; k++) {
      sa.remove(0); sb.remove(0);
      run(R, 2500);
      const int x = A.nearIndexOf(sb.selfId());
      bool good = x >= 0 && A.askToBeFriends((uint8_t)x, gNow);
      for (uint32_t t = 0; good && t < 3000 && !B.askPending; t += 50) run(R, 50);
      if (!good || !B.askPending) continue;
      B.answer(true, gNow);
      for (uint32_t t = 0; t < 4000 && A.outState == MS_WAITING; t += 50) run(R, 50);
      if (A.outState != MS_DONE || sa.n != 1 || sb.n != 1 || sa.fr[0].tok != sb.fr[0].tok) continue;
      A.cancelOut();
      if (!A.askToVisit(0, gNow)) continue;
      for (uint32_t t = 0; t < 4000 && A.outState == MS_WAITING; t += 50) run(R, 50);
      if (A.outState == MS_DONE && sameRoom(A.visitRoom, bRoom)) ok++;
      A.cancelOut();
    }
    ck(ok == tries, "with one frame in three lost, every add and visit still completes with matching tokens");
    R.lossEvery = 0;
  }

  // ---------------------------------------------------------------- no answer is not a hang
  {
    run(R, 1500);
    if (sa.n == 0) { /* keep a friend for the next case */ }
    const int x = A.nearIndexOf(sb.selfId());
    A.cancelOut();
    ck(x >= 0 && sa.n == 1, "(a friend, near)");
    R.up[1] = false;   // B is out of range (A has not noticed yet: it was heard a moment ago)
    ck(A.askToVisit(0, gNow), "A asks to visit");
    run(R, MEET_GIVE_UP_MS + 500);
    ck(A.outState == MS_NO_ANSWER && !A.visitGot, "B never answers: 'no answer' after a few seconds, not a hang");
    R.up[1] = true;
    A.cancelOut();
    const uint32_t sentBefore = R.sent;
    run(R, 4000);
    ck(R.sent - sentBefore < 20, "and A stops resending once it has given up (only beacons now)");
  }

  // ---------------------------------------------------------------- a third board is not a friend
  {
    R.dev[2] = &C;
    C.begin();
    run(R, 1500);
    ck(A.nearCount() == 2, "A sees two boards near");
    const int ci = A.nearIndexOf(sc.selfId());
    ck(ci >= 0 && !A.nearIsFriend((uint8_t)ci), "the third is not a friend");
    ck(!A.askToVisit(255, gNow), "and an index that is not a friend asks nothing");
    ck(A.askToBeFriends((uint8_t)ci, gNow), "A asks the third board to be friends");
    run(R, 200);
    ck(C.askPending && !B.askPending, "only C is asked (a unicast, B does not hear it)");
    C.answer(true, gNow);
    run(R, 300);
    ck(sa.n == 2 && sc.n == 1, "now A has two friends");
    A.cancelOut();
  }

  // ---------------------------------------------------------------- what a stranger may send
  {
    // a beacon with a hostile profile: control bytes, a species and level out of range
    uint8_t pkt[10 + MEET_PROFILE_WIRE + 1];
    memset(pkt, 0, sizeof(pkt));
    pkt[0] = MT_BEACON; pkt[1] = MEET_PROTO;
    const uint8_t evil[8] = { 9, 9, 9, 9, 9, 9, 9, 9 };
    memcpy(pkt + 2, evil, 8);
    uint8_t *b = pkt + 10;
    for (int i = 0; i < 12; i++) b[i] = (uint8_t)(i == 0 ? 0x1B : i == 1 ? 0xFF : 'A' + i);
    b[12] = 250; b[13] = 250;
    b[14] = 0xFF; b[15] = 0xFF;   // species 65535
    b[16] = 7; b[17] = 255;       // level 255
    b[18] = 0xFF; b[19] = 0x7F; b[22] = 0xFF;
    const uint8_t mac[6] = { 1, 1, 1, 1, 1, 1 };
    A.onPacket(mac, pkt, sizeof(pkt), gNow);
    const int ei = A.nearIndexOf(evil);
    bool printable = true;
    for (const char *c = A.nearby[ei < 0 ? 0 : ei].p.name; *c; c++) if (*c < 0x20 || *c > 0x7E) printable = false;
    ck(ei >= 0 && printable && A.nearby[ei].p.dex == 0 && A.nearby[ei].p.level == MAX_LEVEL && A.nearby[ei].p.guest[0] == 0 &&
           A.nearby[ei].p.guestShiny <= 3 && A.nearby[ei].p.shiny == 1,
       "a hostile beacon is cleaned: printable name, species 0, level clamped, guests dropped");
  }
  {
    // a room with pieces that are not furniture, off the room, a wallpaper in the floor's place
    uint8_t good[ROOM_WIRE_MAX];
    const size_t gl = roomToBytes(bRoom, good);
    Room out;
    ck(roomFromBytes(good, gl, &out) && sameRoom(out, bRoom), "a room survives the trip through bytes");
    uint8_t b[ROOM_WIRE_MAX];
    memcpy(b, good, gl);
    ck(!roomFromBytes(b, 6, &out), "a room cut short is refused");
    b[6] = ROOM_MAX + 1;
    ck(!roomFromBytes(b, gl, &out), "more pieces than a room holds is refused");
    memcpy(b, good, gl);
    b[0] = b[4]; b[1] = b[5];   // the floor where the wallpaper goes
    ck(!roomFromBytes(b, gl, &out), "the wrong kind of covering for a wall is refused");
    memcpy(b, good, gl);
    b[7] = 0xFF; b[8] = 0x7F;                // piece 0: not a catalogue entry
    b[11] = 200; b[12] = 200;                // piece 1: way off the room
    Room q;
    const bool okq = roomFromBytes(b, gl, &q);
    ck(okq && q.n == bRoom.n - 2, "pieces that are not real or not on the room are dropped, the rest kept");
  }
  {
    // noise: nothing may crash or overfill, whatever arrives
    uint32_t s = 12345;
    auto rnd = [&]() { s = s * 1664525u + 1013904223u; return s >> 8; };
    for (int i = 0; i < 40000; i++) {
      uint8_t pkt[250];
      const int len = rnd() % 250;
      for (int k = 0; k < len; k++) pkt[k] = (uint8_t)rnd();
      if (len > 2 && (rnd() & 3)) { pkt[0] = (uint8_t)(MT_BEACON + rnd() % 10); pkt[1] = MEET_PROTO; }
      uint8_t mac[6];
      for (auto &m : mac) m = (uint8_t)rnd();
      A.onPacket(mac, pkt, (uint8_t)len, gNow + i);
      B.onPacket(mac, pkt, (uint8_t)len, gNow + i);
    }
    ck(A.nearCount() <= MEET_NEAR_MAX && sa.n <= MEET_FRIENDS_MAX && sb.n <= MEET_FRIENDS_MAX, "40,000 random frames: the lists stay within their sizes");
    bool names = true;
    for (int i = 0; i < sa.n; i++) for (const char *c = sa.fr[i].p.name; *c; c++) if (*c < 0x20 || *c > 0x7E) names = false;
    ck(names, "and every stored name is printable");
  }

  // ---------------------------------------------------------------- a visited room is read-only
  {
    Room theirs;
    uint8_t good[ROOM_WIRE_MAX];
    const size_t gl = roomToBytes(bRoom, good);
    roomFromBytes(good, gl, &theirs);
    const Room mine = roomOwn();
    const uint32_t rev0 = roomRevision();
    roomVisitSet(&theirs);
    ck(roomVisiting() && &room() == &theirs && roomRevision() != rev0, "while visiting, room() is the friend's, and the picture is told to redraw");
    roomPlace(FURN_OAK_CHAIR, 6, 3);
    ck(sameRoom(theirs, bRoom), "editing meanwhile does not touch the friend's room");
    roomVisitSet(nullptr);
    ck(!roomVisiting() && &room() == &roomOwn(), "leaving puts the player's own room back");
    ck(roomOwn().n == mine.n + 1, "and whatever was done to it is there (this test placed a chair)");
  }

  // ---------------------------------------------------------------- the list, saved
  {
    MeetStore w, r2;
    w.persist = r2.persist = true;
    w.clear();
    w.load();
    const MeetProfile p = prof("SAVED", 25, 12);
    const uint8_t id[8] = { 1, 2, 3, 4, 5, 6, 7, 8 }, mac[6] = { 9, 8, 7, 6, 5, 4 };
    w.selfId();   // the page asks for this board's id before anyone can be added
    ck(w.upsert(id, 0xCAFE1234, p, mac), "a friend is added");
    r2.load();
    ck(r2.n == 1 && !memcmp(r2.fr[0].id, id, 8) && r2.fr[0].tok == 0xCAFE1234 && !strcmp(r2.fr[0].p.name, "SAVED") &&
           !memcmp(r2.fr[0].mac, mac, 6) && !memcmp(r2.selfId(), w.selfId(), 8),
       "and found again after a restart, with this board's id the same");
    for (int i = 0; i < MEET_FRIENDS_MAX + 3; i++) { uint8_t k[8] = { (uint8_t)(i + 20), 0, 0, 0, 0, 0, 0, 1 }; w.upsert(k, i + 1, p, mac); }
    ck(w.n == MEET_FRIENDS_MAX, "the list never grows past its size");
    w.clear();
  }

  printf(bad ? "meet_test: %d FAILED\n" : "meet_test: all passed\n", bad);
  return bad ? 1 : 0;
}
