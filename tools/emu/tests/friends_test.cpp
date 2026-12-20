// Friends nearby (fork), through the real sketch with real taps: the ROOM stop's third
// section. The radio is the emulator's pretend neighbour (MISTY, in host_impl.cpp) who
// answers through the same protocol the boards speak (meet_test.cpp proves that on its own).
//
// What matters: the page is a section of the room stop; opening it opens the network for an
// hour, and leaving it does not close it (a friend can still visit, or ask for a battle, and the
// question comes to the player wherever they are); adding is a question each side answers; a friend can be visited (their room, their
// creatures, none of ours) and left again with our own room untouched; visits and battles
// can be shut; a battle both agree to lands on the LAN squad picker, hosted by whoever asked;
// a question from the other side takes the whole screen until it is answered; a page left
// alone goes back to the pet by itself.
#include "Arduino.h"
#include "Arduino_GFX_Library.h"
#include "Preferences.h"
#include "pet.h"
#include "room.h"
#include "meet.h"
#include "meetnow.h"
#include "i18n.h"
#include <cstdio>
#include <cstring>
uint32_t g_seed = 9; FakeSerial Serial; FakeESP ESP; FakeWire Wire;
volatile int g_touchX = 0, g_touchY = 0; volatile bool g_touchDown = false;
void FakeESP::restart() { exit(0); }
int FakeSerial::available() { return 0; }
String FakeSerial::readStringUntil(char) { return String(""); }

void setup(); void loop(); void render();
void onTap(int16_t x, int16_t y);
void onRim(int dir);
void uiTileGo(int i);
void emuAdvanceMs(uint32_t ms);
uint8_t uiCurrentScreen();
int uiGroupSections(); int uiGroupSection();
bool gMeetAskUp();
int roomActorCount();
bool roomActorInfo(int i, int *sx, int *sy, int *who, int *mode);
extern const char *const SCREEN_NAME[];
extern Pet pet;
extern uint32_t lastInteract;
extern bool friendsOpen, pickOpen, lanOpen, lanWantHost;
extern uint8_t friendsView, friendsPage;
extern int g_meetNb;
Meet &hostMeetNb(); MeetStore &hostMeetNbStore();

static int bad = 0;
static void ck(bool ok, const char *w) { printf("%s  %s\n", ok ? "PASS" : "FAIL", w); if (!ok) bad++; }
static void spin(int ms) { for (int i = 0; i < ms / 100; i++) { emuAdvanceMs(100); loop(); } }
static const char *scr() { return SCREEN_NAME[uiCurrentScreen()]; }
static void tap(int x, int y) { onTap((int16_t)x, (int16_t)y); loop(); }
static bool eq(const char *a, const char *b) { return !strcmp(a, b); }

// views: FV_LIST 0, FV_ADD 1, FV_CARD 2, FV_VISIT 3
static void openFriends() {
  uiTileGo(4);          // the room's stop
  onRim(1); onRim(1);   // the Mart, then the friends
  spin(300);
}
static void goHome() { uiTileGo(3); spin(200); }
static void addMisty() {
  openFriends();
  spin(2500);
  tap(233, 322);        // ADD FRIEND
  spin(300);
  tap(200, 115);        // the first trainer near
  spin(1500);
}

int main() {
  setup();
  if (pet.awaitingStarter()) pet.chooseStarter(4);
  extern bool starterRegionDone; starterRegionDone = true;
  extern bool gNameAskOn; gNameAskOn = false;
  pet.renameTrainer("RYAN");
  meetStoreClear();

  // ---- a section of the room stop, reached by the rim
  uiTileGo(4);
  ck(uiGroupSections() == 3 && uiGroupSection() == 0 && eq(scr(), "room"), "the room stop has three sections now, and opens on the room");
  onRim(1); ck(eq(scr(), "mart") && uiGroupSection() == 1, "the rim goes on to the Mart");
  ck(!meetNowUp(), "no radio on the Mart");
  onRim(1);
  ck(eq(scr(), "friends") && uiGroupSection() == 2 && friendsOpen && friendsView == 0, "and on to the friends, which open on their list");
  spin(300);
  ck(meetNowUp(), "the radio comes up with the page");
  ck(uiGroupSections() == 3, "still one stop of the swipe row");
  onRim(-1);
  ck(eq(scr(), "mart") && meetNowUp() && !friendsOpen, "back to the Mart: the page is gone, the network is not (it stays open for the hour)");

  // ---- nobody yet
  openFriends(); spin(1000);
  ck(meetFriendCount() == 0, "no friends to begin with");
  tap(233, 322);
  spin(200);
  ck(friendsView == 1, "ADD opens the list of trainers near");
  spin(1500);
  tap(233, 430);   // the back pill
  ck(friendsView == 0 && friendsOpen, "back goes up one level, to the list");
  goHome();
  ck(meetNowUp() && eq(scr(), "main"), "home: the network is still open");

  // ---- asking someone to be friends: they say no, then yes
  g_meetNb = 2;
  openFriends(); spin(2500);
  tap(233, 322); spin(300);
  tap(200, 115); spin(1500);
  ck(meetFriendCount() == 0 && friendsView == 1, "a no: nobody is added, and the page stays on the add list");
  g_meetNb = 1;
  tap(200, 115); spin(1500);
  ck(meetFriendCount() == 1 && friendsView == 0, "a yes: a friend, back on the list");
  const MeetFriend *f = meetFriendAt(0);
  ck(f && !strcmp(f->p.name, "MISTY") && f->p.dex == 121 && f->p.level == 44, "who is MISTY, with her creature and level");
  ck(hostMeetNbStore().n == 1 && hostMeetNbStore().fr[0].tok == f->tok, "and she has us, with the same token");
  goHome();

  // ---- her card, then her room
  openFriends(); spin(2500);
  tap(200, 115); spin(300);
  ck(friendsView == 2, "a tap on her row opens her card");
  const int own = room().n;
  tap(233, 248); spin(1500);
  ck(friendsView == 3 && roomVisiting(), "VISIT ROOM: we are in her room");
  ck(room().n == 2 && room().item[0].kind == FURN_OAK_CHAIR, "the room is hers");
  ck(roomActorCount() == 3, "with her creature and her two guests, none of ours");
  render();
  ck(eq(scr(), "friends"), "still the friends page (so the radio stays on and back is one step)");
  for (int l = 0; l < LANG_COUNT; l++) { setLang((Lang)l); render(); }
  setLang(LANG_EN);
  tap(233, 430);
  ck(friendsView == 2 && !roomVisiting() && roomOwn().n == own, "back: out of her room, and ours is as it was");
  spin(300);

  // ---- her door shut
  hostMeetNb().flags &= (uint8_t)~MF_VISITS;
  spin(1500);
  tap(233, 248); spin(1000);
  ck(!roomVisiting() && friendsView == 2, "with her visits off, nothing opens");
  hostMeetNb().flags |= MF_VISITS;
  spin(1500);

  // ---- a battle we ask for
  tap(233, 300); spin(1500);
  ck(pickOpen && !friendsOpen && !meetNowUp(), "BATTLE, and she agrees: the LAN squad picker, with the page's radio off");
  ck(lanWantHost, "we asked, so we host");
  pickOpen = false; lanOpen = false;
  uiTileGo(3); spin(200);

  // ---- a battle she asks for
  openFriends(); spin(2500);
  {
    Meet &nb = hostMeetNb();
    g_meetNb = 3;
    const int me = nb.nearIndexOf(meetSelfId());
    ck(me >= 0, "(she can see us)");
    ck(nb.askToBattle(0, millis()), "she asks us to battle");
    spin(600);
    ck(gMeetAskUp(), "a question takes the screen");
    render();
    tap(310, 300);   // NO
    spin(600);
    ck(!gMeetAskUp() && !pickOpen && nb.outState == MS_REFUSED, "no: she is told, nothing starts");
    nb.cancelOut();
    ck(nb.askToBattle(0, millis()), "she asks again");
    spin(600);
    tap(150, 300);   // YES
    spin(600);
    ck(pickOpen && !lanWantHost && !friendsOpen, "yes: the squad picker, and she hosts");
    pickOpen = false; lanOpen = false;
    nb.cancelOut();
    g_meetNb = 1;
  }
  uiTileGo(3); spin(200);

  // ---- the network stays open when the page is left: she can visit us while we are at home
  goHome(); spin(1500);
  ck(meetNowUp() && !friendsOpen && eq(scr(), "main"), "at home, the network is up");
  {
    Meet &nb = hostMeetNb();
    ck(nb.nearIndexOf(meetSelfId()) >= 0, "(she can still see us)");
    ck(nb.askToVisit(0, millis()), "she asks to visit our room");
    spin(1500);
    ck(nb.outState == MS_DONE && nb.visitGot, "and sees it, with no page open on our side");
    ck(eq(scr(), "main") && !friendsOpen, "without taking our screen");
    nb.cancelOut();
  }

  // ---- a battle she asks for while we are somewhere else: the question comes to us
  uiTileGo(1); spin(300);   // the bag
  ck(eq(scr(), "bag"), "(on the bag)");
  {
    Meet &nb = hostMeetNb();
    g_meetNb = 3;
    ck(nb.askToBattle(0, millis()), "she asks us to battle");
    spin(600);
    ck(friendsOpen && gMeetAskUp() && eq(scr(), "friends"), "the question takes the screen, over the bag");
    tap(150, 300); spin(100);
    ck(gMeetAskUp() && !pickOpen, "a tap in the first moments is ignored (it was on its way to the bag)");
    spin(800);
    tap(150, 300);   // YES
    spin(600);
    ck(pickOpen && !lanWantHost && !friendsOpen && !meetNowUp(), "yes: the squad picker, she hosts, our radio is down for it");
    pickOpen = false; lanOpen = false;
    nb.cancelOut();
    g_meetNb = 1;
  }
  uiTileGo(3); spin(1500);
  ck(meetNowUp(), "the LAN fight over: the network is back, with the hour still running");

  // ---- not while something else has the screen: it waits
  {
    extern bool menuOpen, screenOff;
    Meet &nb = hostMeetNb();
    g_meetNb = 3;
    menuOpen = true;
    ck(nb.askToBattle(0, millis()), "she asks again, with a menu open");
    spin(600);
    ck(gMeetAskUp() && !friendsOpen && menuOpen, "the menu is not taken from us");
    menuOpen = false;
    spin(600);
    ck(friendsOpen && gMeetAskUp(), "the menu closed: the question comes");
    spin(800);
    tap(310, 300);   // NO
    spin(600);
    ck(!gMeetAskUp() && nb.outState == MS_REFUSED, "no: she is told");
    nb.cancelOut();
    uiTileGo(3); spin(300);
    screenOff = true;
    ck(nb.askToBattle(0, millis()), "she asks while the screen is off");
    spin(600);
    ck(!screenOff && friendsOpen && gMeetAskUp(), "the screen wakes for it");
    spin(800);
    tap(310, 300); spin(600);
    nb.cancelOut();
    g_meetNb = 1;
  }
  uiTileGo(3); spin(300);

  // ---- an hour after opening the page, the network closes by itself
  ck(meetNowUp(), "(still open)");
  emuAdvanceMs(3500000); spin(300);
  ck(meetNowUp(), "58 minutes on: still open");
  emuAdvanceMs(200000); spin(300);
  ck(!meetNowUp() && !friendsOpen, "an hour after the page was opened, the radio goes off");
  lastInteract = millis();   // (a finger touched it in all that time)
  openFriends(); spin(500);
  ck(meetNowUp(), "opening the page opens it again");
  // ... and each visit to the page starts a fresh hour
  emuAdvanceMs(3400000); lastInteract = millis(); spin(300);
  ck(meetNowUp(), "(56 minutes into that hour, the page still open)");
  uiTileGo(3); spin(300);
  openFriends(); spin(300);
  uiTileGo(3); emuAdvanceMs(3400000); lastInteract = millis(); spin(300);
  ck(meetNowUp(), "opened again: another full hour from then, not the rest of the old one");
  emuAdvanceMs(300000); lastInteract = millis(); spin(300);
  ck(!meetNowUp(), "and it still ends an hour after the last visit");
  lastInteract = millis();

  // ---- remove her
  openFriends(); spin(2500);
  tap(200, 115); spin(300);
  tap(233, 348);   // REMOVE
  spin(100);
  ck(meetFriendCount() == 1, "REMOVE asks first");
  tap(310, 270);   // NO
  ck(meetFriendCount() == 1, "no keeps her");
  tap(233, 348); spin(100);
  tap(150, 270);   // YES
  ck(meetFriendCount() == 0 && friendsView == 0, "yes removes her, back on the list");
  goHome();

  // ---- someone else asks us to be friends
  openFriends(); spin(2500);
  {
    Meet &nb = hostMeetNb();
    hostMeetNbStore().clear();   // she has forgotten us too
    g_meetNb = 3;
    const int me = nb.nearIndexOf(meetSelfId());
    ck(me >= 0 && nb.askToBeFriends((uint8_t)me, millis()), "she asks to be our friend");
    spin(600);
    ck(gMeetAskUp(), "we are asked");
    tap(150, 300);   // YES
    spin(600);
    ck(meetFriendCount() == 1 && nb.outState == MS_DONE, "yes: friends, and she is told");
    nb.cancelOut();
    g_meetNb = 1;
  }
  goHome();

  // ---- the list's size: pages, and a full list
  meetStoreClear();
  {
    MeetProfile p; memset(&p, 0, sizeof(p)); snprintf(p.name, sizeof(p.name), "PAL"); p.dex = 25; p.level = 5;
    const uint8_t mac[6] = { 1, 2, 3, 4, 5, 6 };
    for (int i = 0; i < MEET_FRIENDS_MAX; i++) { uint8_t id[8] = { (uint8_t)(i + 1), 9, 9, 9, 9, 9, 9, 9 }; meetStoreDefault().upsert(id, 100 + i, p, mac); }
  }
  openFriends(); spin(1500);
  ck(meetFriendCount() == MEET_FRIENDS_MAX && friendsPage == 0, "twelve friends, on page one");
  tap(360, 322); spin(100);
  ck(friendsPage == 1, "the arrow turns the page (three to a page)");
  tap(360, 322); tap(360, 322); tap(360, 322); tap(360, 322);
  ck(friendsPage == 3, "and stops at the last");
  tap(233, 322); spin(100);
  ck(friendsView == 0, "the list is full: ADD does nothing");
  render();
  for (int l = 0; l < LANG_COUNT; l++) { setLang((Lang)l); render(); }
  setLang(LANG_EN);
  goHome();
  meetStoreClear();

  // ---- and our own room has our own creature in it after all that
  uiTileGo(4); render(); spin(500); render();
  {
    int who = -9;
    ck(roomActorCount() >= 1 && roomActorInfo(0, nullptr, nullptr, &who, nullptr) && who == -1 && !roomVisiting(),
       "our room has our own creature home again, after the visit");
  }
  uiTileGo(3); spin(100);

  // ---- left alone
  openFriends(); spin(500);
  ck(friendsOpen, "(the page is open)");
  lastInteract = millis() - 200000UL;
  spin(200);
  ck(!friendsOpen && meetNowUp() && eq(scr(), "main"), "left alone for three minutes: back to the pet, the network still open");

  printf(bad ? "friends_test: %d FAILED\n" : "friends_test: all passed\n", bad);
  return bad ? 1 : 0;
}
