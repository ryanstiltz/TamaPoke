#pragma once
#include <stdint.h>
#include <stddef.h>
#include "room.h"

// Friends nearby (fork).
//
// Two TamaPoke boards in the same room can become FRIENDS, see each other's trainer
// picture and active creature, VISIT each other's room (read-only) and start a
// battle. Nothing leaves the room: it is the ESP-NOW radio the LAN battle already
// uses, no router, no internet, nothing hosted. Both players must have the FRIENDS
// page open -- a board that is not listening cannot be seen, asked or visited. Opening the page
// starts an hour in which the radio stays up wherever the player goes (TamaPoke.ino, friendsTick).
//
// This file is the PROTOCOL and the friend list, and like link.cpp it touches no
// radio and no screen: the transport is a function pointer, so two Meets
// cross-wired in one process (meet_test) exercise everything, including a lossy
// radio. Only the ESP-NOW calls themselves (linknow.cpp) are untested here.
//
// What a stranger can do: see a beacon (a trainer name, a picture, a creature),
// and ASK to be friends, which the player answers on screen. What a friend can do:
// ask for the room, which is answered only for a friend holding the shared token
// both boards made when they accepted each other, and only if the player has left
// visits on. The token is a courtesy, not secrecy: it travels in the clear, and
// what it protects is a room layout, which anyone standing nearby could see on the
// screen anyway.
//
// THE RADIO DROPS FRAMES. Every request is stamped and resent until it is answered
// or gives up (a visible "no answer", never a hang); every answer is idempotent,
// so a repeated request is just answered again.

#define MEET_PROTO 1
#define MEET_NAME_LEN 12
#define MEET_FRIENDS_MAX 12
#define MEET_NEAR_MAX 8
#define MEET_ID_LEN 8
#define MEET_MAX_PAYLOAD 200

#define MEET_BEACON_MS 1000         // how often a listening board announces itself
#define MEET_BEACON_JITTER_MS 300   // so two boards do not lock step with an interferer
#define MEET_NEAR_TTL_MS 4500       // a trainer not heard from for this long is gone
#define MEET_RESEND_MS 450          // an unanswered request is said again
#define MEET_GIVE_UP_MS 7000        // ... for this long, then "no answer"
#define MEET_ASK_TTL_MS 20000       // an incoming request waits this long for a yes or no

enum MeetMsg : uint8_t {
  MT_BEACON = 0x40,   // broadcast: here I am
  MT_REQ,             // let us be friends
  MT_ACC,             // yes
  MT_NO,              // no
  MT_VISIT,           // may I see your room? (friends only)
  MT_ROOM,            // here it is
  MT_DENY,            // not now
  MT_BATTLE,          // shall we fight? (friends only)
  MT_BATTLE_ACC,
  MT_BATTLE_NO,
};

enum MeetFlags : uint8_t {
  MF_VISITS = 1,      // this board accepts visits
  MF_BATTLES = 2,     // ... and battles
};

enum MeetDeny : uint8_t {
  MD_NOT_FRIENDS = 1, // we are not (or no longer) friends, or the token is wrong
  MD_CLOSED = 2,      // visits are off on that board
  MD_BUSY = 3,        // in the middle of something
};

// Who someone is, as far as a friend list cares: the trainer picture and name, and the
// creature at their side (and the two that spend the day in their room).
struct MeetProfile {
  char name[MEET_NAME_LEN + 1];   // always terminated; printable ASCII only
  uint8_t avatar;                 // which trainer picture
  uint8_t look;                   // reserved for costume colourways (0 until they exist)
  int16_t dex;                    // the active creature, 0 none
  uint8_t shiny;
  uint8_t level;
  int16_t guest[2];               // the room's two visitors of the day, 0 none
  uint8_t guestShiny;             // bit per guest
};
#define MEET_PROFILE_WIRE 23

struct MeetFriend {
  uint8_t id[MEET_ID_LEN];
  uint32_t tok;                   // the shared token made when they accepted each other
  MeetProfile p;
  uint8_t mac[6];                 // where they were last heard (a hint: a visit goes here)
};

// ---- the friend list
// An object, so a test can run two boards in one process; the sketch uses the one default.
struct MeetStore {
  MeetFriend fr[MEET_FRIENDS_MAX];
  uint8_t n = 0;
  uint8_t self[MEET_ID_LEN];
  bool selfSet = false;
  bool dirty = false;
  bool persist = true;            // false: memory only (tests)
  void load();                    // saved list + this board's id (made once)
  const uint8_t *selfId();
  int index(const uint8_t *id) const;     // -1 if not a friend
  // Adds a friend, or refreshes one already there (a new token replaces the old: they added us
  // again). False if the list is full and this is a new one. Saved at once.
  bool upsert(const uint8_t *id, uint32_t tok, const MeetProfile &p, const uint8_t *mac);
  bool remove(uint8_t i);
  void clear();
  void flush();                   // writes what beacons refreshed (a name changed, a creature evolved)
  void write();
};
MeetStore &meetStoreDefault();
// Shorthands on the default store (setup(), the screen):
inline void meetStoreLoad() { meetStoreDefault().load(); }
inline uint8_t meetFriendCount() { return meetStoreDefault().n; }
inline const MeetFriend *meetFriendAt(uint8_t i) { return i < meetStoreDefault().n ? &meetStoreDefault().fr[i] : nullptr; }
inline int meetFriendIndex(const uint8_t *id) { return meetStoreDefault().index(id); }
inline bool meetFriendRemove(uint8_t i) { return meetStoreDefault().remove(i); }
inline void meetStoreClear() { meetStoreDefault().clear(); }
inline const uint8_t *meetSelfId() { return meetStoreDefault().selfId(); }
inline void meetStoreFlush() { meetStoreDefault().flush(); }

struct MeetNear {
  bool used = false;
  uint8_t id[MEET_ID_LEN];
  uint8_t mac[6];
  MeetProfile p;
  uint8_t flags = 0;
  uint32_t seen = 0;
};

enum MeetOut : uint8_t { MX_NONE = 0, MX_ADD, MX_VISIT, MX_BATTLE };
enum MeetOutState : uint8_t { MS_IDLE = 0, MS_WAITING, MS_DONE, MS_REFUSED, MS_NO_ANSWER, MS_DENIED };

struct Meet {
  MeetStore *st = &meetStoreDefault();
  const Room *roomSrc = nullptr;   // the room shown to a visitor; null: this board's own (roomOwn())
  bool on = false;                // listening and beaconing
  uint8_t flags = MF_VISITS | MF_BATTLES;
  MeetProfile me;
  MeetNear nearby[MEET_NEAR_MAX];

  // a request someone made of us, waiting for the player's yes or no
  bool askPending = false;
  uint8_t askKind = 0;            // MT_REQ or MT_BATTLE
  uint8_t askId[MEET_ID_LEN];
  uint8_t askMac[6];
  MeetProfile askP;
  uint32_t askNonce = 0;
  uint32_t askAt = 0;

  // what we asked of someone, and how it went
  uint8_t out = MX_NONE;
  uint8_t outState = MS_IDLE;
  uint8_t outDeny = 0;
  uint8_t outId[MEET_ID_LEN];
  uint8_t outMac[6];
  uint32_t outNonce = 0;
  uint32_t outTok = 0;
  uint32_t outSince = 0, outTx = 0;
  uint8_t outSeq = 0;

  // a friend's room, once it has arrived
  Room visitRoom;
  MeetProfile visitProfile;
  bool visitGot = false;
  uint8_t visitId[MEET_ID_LEN];

  // a friend who has accepted our battle (or whose battle we accepted): the screen takes over
  bool battleGo = false;
  bool battleHost = false;

  // for the screen: something changed (a request in, a friend added, ...)
  uint32_t news = 0;

  // set by whoever owns the radio; mac null = broadcast
  void (*send)(void *ctx, const uint8_t *mac, const uint8_t *buf, uint8_t len) = nullptr;
  void *ctx = nullptr;

  // the last answer given, so a repeated request (our answer was lost) is answered the same way
  uint8_t ansId[MEET_ID_LEN];
  uint8_t ansKind = 0;
  bool ansYes = false;
  uint32_t ansNonce = 0, ansAt = 0;

  uint32_t beaconAt = 0;
  uint8_t beaconSeq = 0;
  bool wantTick = false;

  void begin();                                         // start listening (clears what was pending)
  void end();
  void setProfile(const MeetProfile &p) { me = p; }
  void onPacket(const uint8_t *mac, const uint8_t *buf, uint8_t len, uint32_t now);
  void tick(uint32_t now);

  // asking
  bool askToBeFriends(uint8_t nearIdx, uint32_t now);
  bool askToVisit(uint8_t friendIdx, uint32_t now);     // needs the friend to be nearby
  bool askToBattle(uint8_t friendIdx, uint32_t now);
  void cancelOut();
  // answering the pending request
  void answer(bool yes, uint32_t now);

  // who is here
  uint8_t nearCount() const;
  int nearIndexOf(const uint8_t *id) const;             // -1 if not here
  bool nearIsFriend(uint8_t i) const;
};

// A profile on the wire, and back (back VALIDATES: names are cleaned, numbers clamped).
void meetProfileToWire(const MeetProfile &p, uint8_t *out);
void meetProfileFromWire(const uint8_t *in, MeetProfile *p);
