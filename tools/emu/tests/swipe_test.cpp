// Every paged screen must PAGE rather than closing, and the horizontal axis
// must never close anything at all.
//
// This has been got wrong four separate times -- the move picker, the player
// card, the gym list and the box -- each found by hand. Paging now lives on the
// RIM (onRim) and the horizontal swipe is the TILE AXIS, which is what makes
// the two gestures impossible to confuse; both halves are checked here.
#include "Arduino.h"
#include "Arduino_GFX_Library.h"
#include "Preferences.h"
#include "pet.h"
#include "power.h"
#include "theme.h"
#include "moves.h"
#include "party.h"
#include "items.h"
#include "inventory.h"
#include "battle.h"   // Combatant, for the battle bag check
#include <cstdio>
uint32_t g_seed=2; FakeSerial Serial; FakeESP ESP; FakeWire Wire;
volatile int g_touchX=0,g_touchY=0; volatile bool g_touchDown=false;
void FakeESP::restart(){exit(0);}
int FakeSerial::available(){return 0;}
String FakeSerial::readStringUntil(char){return String("");}
void setup(); void render(); void onSwipe(int dir); void onSwipeV(int dir);
void onTap(int16_t x, int16_t y);
void onRim(int dir);
bool boxHubHold(int16_t, int16_t);
void boxJumpRect(int, int *, int *, int *, int *);
void boxTap(int16_t, int16_t);
extern bool boxJumpOpen;
int uiTileIndex(); void uiTileGo(int i);
uint8_t uiCurrentScreen(); uint8_t uiRimPages(); uint8_t uiRimPage();
extern const char *const SCREEN_NAME[];
extern Pet pet;
extern bool cardOpen, galleryOpen, clockOpen, kbOpen, menuOpen, partyOpen, partyPick;
extern bool trainOpen, movePickOpen, battleOpen, gymOpen, playerOpen, medalsOpen, boxOpen, pickOpen;
extern bool exploreOpen, advOpen;
extern uint8_t advPage;
extern bool btlWild;
extern uint8_t medalsPage, cardPage, gymPage, playerPage, movePickPage, boxPage, pickPage, partyDetail;
extern uint8_t galleryPage; extern bool galleryDirty; extern uint8_t galleryDetail;
extern uint8_t galleryRegion;
extern uint8_t gymRegion;
extern bool gymPick, galleryPick;
extern uint8_t movePickSlot, movePickParty, boxSwapFrom;
extern uint16_t boxSel;
extern uint16_t squadMask;
extern uint8_t pickTrainer; extern bool pickHard;
extern bool bagOpen; extern uint8_t bagPage;
void pickDefault(uint8_t);
uint8_t squadCap(uint8_t, bool);
// Asked of the firmware, not recomputed here: a test that keeps its own copy of
// RPICK_PER_PAGE proves the transcription, which is how hit_test spent years
// passing on 12 % REGION_COUNT == 0.
extern uint8_t rpickPage;
uint8_t rpickRegions(uint8_t mode);
uint8_t rpickPageCount(uint8_t mode);
uint8_t rpickModeNow();
extern int uiGymEnterY();
// rows per page, derived: nreg and pages both come from the firmware, so this
// never becomes a second copy of RPICK_PER_PAGE.
static uint8_t RPICK_PER_PAGE_T(){ uint8_t n=rpickRegions(rpickModeNow()), p=rpickPageCount(rpickModeNow()); return (uint8_t)((n + p - 1) / p); }

extern bool towerOpen, chalOpen, lanOpen;
static int bad=0;
static void clearAll(){
  gymPick=galleryPick=false;
  cardOpen=galleryOpen=clockOpen=kbOpen=menuOpen=partyOpen=partyPick=false;
  trainOpen=movePickOpen=battleOpen=gymOpen=playerOpen=medalsOpen=boxOpen=pickOpen=false;
  exploreOpen=advOpen=false;
  towerOpen=chalOpen=false;
  bagOpen=false;
  partyDetail=0; boxSel=boxSwapFrom=0; boxJumpOpen=false;
}
// Page it forward; the page must advance and the screen must stay open. Paging
// moved from the horizontal swipe to the RIM, which is what freed the
// horizontal axis to mean one thing. The bug this guards is unchanged: a paged
// screen that CLOSES instead of paging.
static void check(const char *name, bool *open, uint8_t *page){
  *page = 0;
  onRim(1);
  if (!*open) { printf("FAIL  %-10s closed while paging\n", name); bad++; return; }
  if (*page != 1) { printf("FAIL  %-10s did not advance a page (page=%u)\n", name, *page); bad++; return; }
  // and it must CLAMP at the far end rather than closing or wrapping
  uint8_t n = uiRimPages();
  for (int i = 0; i < n + 3; i++) onRim(1);
  if (!*open) { printf("FAIL  %-10s closed when paged off the end\n", name); bad++; return; }
  if (*page != n - 1) { printf("FAIL  %-10s did not clamp at the last page (%u of %u)\n", name, *page, n); bad++; return; }
  printf("PASS  %-10s pages on the rim and clamps at both ends\n", name);
}
uint8_t learnableFor(int16_t dex, uint8_t lvl, uint8_t *out, uint8_t max);

int main(){
  setup();
  for (int i=0;i<4;i++) render();
  if (pet.awaitingStarter()) pet.chooseStarter(4);
  if (pet.isEgg()) pet.dbgHatchAs(6,false);
  pet.ageMinutes = 60UL*60; pet.relearnFromLevel();
  while (pet.hasLearnOffer()) pet.declineLearn();
  for (int i=0;i<PARTY_SLOTS;i++){ PartyMon m; m.dex=9+i; m.level=40;
    m.ivAtk=m.ivDef=m.ivSpe=m.ivHp=20; party.replaceAt(i,m); }
  for (int i=0;i<BOX_SLOTS;i++){ PartyMon m; m.dex=1+i%DEX_COUNT; m.level=20;
    m.ivAtk=m.ivDef=m.ivSpe=m.ivHp=20; party.box[i]=m; }

  clearAll(); cardOpen=true;                      check("card",     &cardOpen,     &cardPage);
  clearAll(); gymOpen=true; gymPick=false;        check("gyms",     &gymOpen,      &gymPage);
  // Fork: the trainer card and the medals screen are one stop (TRAINER), and
  // Explore and Adventure are another (OUTING): the rim pages straight through
  // each pair, the sections named on the back row, and it clamps at both ends.
  {
    int uiGroupSections(); int uiGroupSection();
    clearAll(); playerOpen=true;
    const int PP = uiRimPages() - 3;   // the badge pages; today, medals and stones are one each
    clearAll(); playerOpen=true; playerPage=0;
    for (int i = 0; i < PP - 1; i++) onRim(1);
    const bool lastBadge = playerOpen && playerPage == PP - 1 && uiGroupSection() == 0;
    onRim(1);
    const bool today = medalsOpen && !playerOpen && medalsPage == 0 && uiGroupSection() == 1;
    onRim(1);
    const bool medals = medalsOpen && medalsPage == 1 && uiGroupSection() == 2;
    onRim(1);
    const bool stones = medalsOpen && medalsPage == 2 && uiGroupSection() == 3;
    for (int i = 0; i < 4; i++) onRim(1);
    const bool clampEnd = medalsOpen && medalsPage == 2;   // the room has its own stop now
    for (int i = 0; i < 14; i++) onRim(-1);
    const bool clampStart = playerOpen && playerPage == 0 && uiGroupSections() == 4;
    if (!lastBadge || !today || !medals || !stones || !clampEnd || !clampStart) {
      printf("FAIL  trainer    rim does not run badges -> today -> medals -> stones and clamp (%d%d%d%d%d%d)\n",
             lastBadge, today, medals, stones, clampEnd, clampStart); bad++;
    } else printf("PASS  %-10s the rim runs the badges, today, medals, stones, and clamps\n", "trainer");

    // PARTY: the party, then who holds what (it was the bag's last page)
    {
      extern bool heldOpen; extern bool bagOpen; extern uint8_t bagPages();
      heldOpen = false;
      clearAll(); partyOpen = true;
      const bool p0 = uiGroupSections() == 2 && uiGroupSection() == 0 && !heldOpen;
      onRim(1);
      const bool held = heldOpen && !partyOpen && uiGroupSection() == 1 && !strcmp(SCREEN_NAME[uiCurrentScreen()], "held");
      for (int i = 0; i < 3; i++) onRim(1);
      const bool hEnd = heldOpen;
      for (int i = 0; i < 3; i++) onRim(-1);
      const bool back0 = partyOpen && !heldOpen && uiGroupSection() == 0;
      partyDetail = 1; onRim(1);                       // a creature's sheet is open: the rim leaves the stop alone
      const bool sheet = partyOpen && !heldOpen;
      partyDetail = 0;
      heldOpen = false; partyOpen = false;
      // and the bag no longer ends with a held-items page: its pages are its items
      clearAll(); bagOpen = true; bagPage = 0;
      const bool bagOk = uiTileIndex() == 1;
      if (!p0 || !held || !hEnd || !back0 || !sheet || !bagOk) {
        printf("FAIL  party      party -> held on the rim (%d%d%d%d%d%d)\n", p0, held, hEnd, back0, sheet, bagOk); bad++;
      } else printf("PASS  %-10s the rim runs the party, then the held items, and clamps; a sheet pauses it\n", "party");
      bagOpen = false;
    }

    // OUTING: Explore, Adventure and its journal (Explore is back here, 2026-12-20)
    clearAll(); exploreOpen=true;
    const bool ex0 = uiGroupSections() == 3 && uiGroupSection() == 0;
    onRim(1);
    const bool adv0 = advOpen && advPage == 0 && !exploreOpen && uiGroupSection() == 1;
    onRim(1);
    const bool jour = advOpen && advPage == 1 && uiGroupSection() == 2;
    for (int i = 0; i < 4; i++) onRim(1);
    const bool jEnd = advOpen && advPage == 1;
    for (int i = 0; i < 6; i++) onRim(-1);
    const bool jStart = exploreOpen && !advOpen && !chalOpen && uiGroupSection() == 0;
    if (!ex0 || !adv0 || !jour || !jEnd || !jStart) {
      printf("FAIL  outing     rim does not run explore -> adventure -> journal and clamp (%d%d%d%d%d)\n", ex0, adv0, jour, jEnd, jStart); bad++;
    } else printf("PASS  %-10s the rim runs explore, adventure, journal, and clamps (the weekly challenge is in BATTLE)\n", "outing");
    // BATTLE: the gym chooser, the Battle Tower and the weekly challenge. The chooser steps with
    // arrows, so the rim runs straight on; a gym ladder is a level deeper and keeps its own paging
    clearAll(); gymOpen=true; gymPick=true; gymRegion=0;
    const bool b0 = uiGroupSections() == 3 && uiGroupSection() == 0;
    onRim(1);
    const bool tower = towerOpen && !chalOpen && !gymOpen && uiGroupSection() == 1 && !strcmp(SCREEN_NAME[uiCurrentScreen()], "tower");
    onRim(1);
    const bool weekly = chalOpen && !advOpen && !towerOpen && !exploreOpen && uiGroupSection() == 2;
    for (int i = 0; i < 4; i++) onRim(1);
    const bool bEnd = chalOpen && !towerOpen;
    for (int i = 0; i < 6; i++) onRim(-1);
    const bool bStart = gymOpen && gymPick && !exploreOpen && !chalOpen && !towerOpen && uiGroupSection() == 0;
    const int tileAtGyms = uiTileIndex();
    clearAll(); chalOpen=true;
    const bool sameTile = uiTileIndex() == tileAtGyms;
    clearAll(); towerOpen=true;
    const bool towerTile = uiTileIndex() == tileAtGyms;
    clearAll(); gymOpen=true; gymPick=false; gymRegion=0;
    const bool ladderOwn = uiGroupSections() == 3 && uiRimPages() == (TRAINER_COUNT + 5 - 1) / 5;   // (GYM_ROWS = 5) the ladder's own pages, not the group's
    if (!b0 || !tower || !weekly || !bEnd || !bStart || !sameTile || !towerTile || !ladderOwn) {
      printf("FAIL  battle     rim does not run chooser -> tower -> weekly and clamp (%d%d%d%d%d%d%d%d)\n",
             b0, tower, weekly, bEnd, bStart, sameTile, towerTile, ladderOwn); bad++;
    } else printf("PASS  %-10s the BATTLE stop: chooser, tower and weekly on one tile; the ladder keeps its own paging\n", "battle");
  }
  {   // fork (2026-12-20): the Battle Tower is a page of BATTLE, not a button; LAN BATTLE left the gyms
    int fails = 0;
    clearAll(); lanOpen=false; gymOpen=true; gymPick=true; gymRegion=0;
    render();
    // nothing along the foot of the chooser or the ladder opens a tower or the LAN screen any more
    for (int pass = 0; pass < 2; pass++) {
      gymOpen = true; gymPick = (pass == 0); towerOpen = false; lanOpen = false;
      for (int x = 60; x <= 400; x += 20) { onTap((int16_t)x, 358); gymOpen = true; gymPick = (pass == 0); }
      if (towerOpen || lanOpen) { printf("FAIL  tower      a button along the foot of the %s still opens it\n", pass ? "ladder" : "chooser"); fails++; }
    }
    // its own page: its back pill goes home, a swipe moves along the row, a tab goes back to the chooser
    clearAll(); towerOpen=true;
    render();
    onTap(233, 406 + 20);
    if (towerOpen || strcmp(SCREEN_NAME[uiCurrentScreen()], "main")) { printf("FAIL  tower      tap: back did not go home\n"); fails++; }
    clearAll(); towerOpen=true;
    onTap(110, 418);                   // the < BATTLE tab
    if (towerOpen || !gymOpen || !gymPick) { printf("FAIL  tower      its left tab did not go to the chooser\n"); fails++; }
    clearAll(); towerOpen=true;
    onSwipe(1);                        // along the row: the room stop before it (Explore moved beside the pet, 2026-12-28)
    extern bool roomOpen;
    if (towerOpen || !roomOpen) { printf("FAIL  tower      a sideways swipe did not move along the row\n"); fails++; }
    // and nowhere else: no swipe through OUTING reaches it
    clearAll(); exploreOpen=true;
    bool seen = false;
    for (int i = 0; i < 8; i++) { onRim(1); seen |= towerOpen; }
    if (seen) { printf("FAIL  tower      the OUTING rim reaches it\n"); fails++; }
    if (!fails) printf("PASS  %-10s its own page in BATTLE, no button; back goes home\n", "tower");
    bad += fails;
    clearAll(); lanOpen=false;
  }
  clearAll(); partyOpen=true; boxOpen=true;       check("box",      &boxOpen,      &boxPage);
  {
    const uint8_t last = uiRimPages() - 1;
    boxPage = 0;
    if (!boxHubHold(233, 224)) { printf("FAIL box jump did not open\n"); bad++; }
    int x, y, w, h;
    boxJumpRect(1, &x, &y, &w, &h);
    boxTap(x+w/2, y+h/2);
    if (boxPage != 10 || !boxJumpOpen) { printf("FAIL box jump +10\n"); bad++; }
    for (int i=0;i<30;i++) boxTap(x+w/2, y+h/2);
    if (boxPage != last) { printf("FAIL box jump far-end clamp\n"); bad++; }
    boxJumpRect(-1, &x, &y, &w, &h);
    for (int i=0;i<30;i++) boxTap(x+w/2, y+h/2);
    if (boxPage != 0) { printf("FAIL box jump near-end clamp\n"); bad++; }
    onSwipeV(1);
    if (!boxOpen || boxJumpOpen) { printf("FAIL box jump BACK\n"); bad++; }
    onSwipeV(1);
    if (boxOpen) { printf("FAIL box BACK\n"); bad++; }
    printf("PASS box grouped navigation and BACK exercised\n");
  }
  clearAll(); movePickOpen=true; movePickParty=0; movePickSlot=0;
                                                  check("movepick", &movePickOpen, &movePickPage);
  clearAll(); pickTrainer=7; pickHard=false; pickDefault(squadCap(7,false)); pickOpen=true;
                                                  check("teampick", &pickOpen,     &pickPage);
  // The bag is paged too. It needs enough DISTINCT items to reach a second page
  // -- with one page it would close on the swipe and the check would fail for
  // the right reason, which is not the same as passing.
  clearAll();
  for (ItemKey k=1;k<ITEM_COUNT;k++) bag.add(k, 1);
  bagOpen=true;                                   check("bag",      &bagOpen,      &bagPage);
  // The Pokedex pages within ONE region and changes region on a vertical swipe.
  // Every species must be reachable: it was capped at 10 flat pages when the dex
  // was 151 long, which silently hid everything past 160 once it grew to 386.
  clearAll(); galleryOpen=true; galleryPick=false; galleryDetail=0; galleryPage=0; galleryRegion=0;
  onRim(1);
  if (!galleryOpen) { printf("FAIL  gallery    closed while paging\n"); bad++; }
  else if (galleryPage != 1) { printf("FAIL  gallery    did not advance (page=%u)\n", galleryPage); bad++; }
  else printf("PASS  %-10s pages on the rim\n", "gallery");
  {
    // walk every region to its last page and tick off what it can show
    static bool seen[DEX_COUNT + 1] = { false };
    int regions = REGION_COUNT - 1;
    for (int r = 0; r < regions; r++) {
      galleryRegion = (uint8_t)r;
      galleryPage = 0;
      int lo = REGIONS[r].lo, hi = REGIONS[r].hi;
      int pages = (hi - lo + 1 + 15) / 16;
      for (int p = 0; p < pages; p++) {
        for (int i = 0; i < 16; i++) {
          int d = lo + p * 16 + i;
          if (d <= hi && d <= DEX_COUNT) seen[d] = true;
        }
        onRim(1);
      }
      if (galleryPage != pages - 1) {
        printf("FAIL  gallery    %s stops at page %d of %d\n",
               REGIONS[r].name, galleryPage + 1, pages);
        bad++;
      }
    }
    int missing = 0;
    for (int d = 1; d <= DEX_COUNT; d++) if (!seen[d]) missing++;
    if (missing) { printf("FAIL  gallery    %d species are unreachable\n", missing); bad++; }
    else printf("PASS  %-10s every one of the %d species is reachable\n", "gallery", DEX_COUNT);
    // and a vertical swipe UP really does move between regions
    galleryRegion = 0; galleryDetail = 0;
    onSwipeV(-1);
    if (galleryRegion != 1 || !galleryOpen) {
      printf("FAIL  gallery    a vertical swipe does not change region\n"); bad++;
    } else printf("PASS  %-10s changes region on a vertical swipe\n", "gallery");
  }
  // The gym ladder changes REGION on a vertical swipe, the same gesture the
  // Pokedex uses. Without this the Johto and Hoenn ladders exist but cannot be
  // reached, which is a worse failure than a paging bug: nothing looks broken.
  clearAll(); gymOpen=true; gymPick=false; gymRegion=0; gymPage=0;
  {
    bool ok = true;
    for (int r = 1; r <= GYM_REGIONS; r++) {
      onSwipeV(-1);
      if (gymRegion != r % GYM_REGIONS || !gymOpen) ok = false;
    }
    if (!ok) { printf("FAIL  gyms       vertical swipe does not cycle the ladders\n"); bad++; }
    else printf("PASS  %-10s cycles all %d ladders on a vertical swipe\n", "gyms", GYM_REGIONS);
    for (int r = 0; r < GYM_REGIONS; r++) {
      gymRegion = (uint8_t)r; gymPage = 0; gymOpen = true; gymPick = false;
      onRim(1);
      if (gymPage != 1 || !gymOpen) {
        printf("FAIL  gyms       %s does not page\n", TRAINER_SETS[r].region); bad++;
      }
    }
    if (!bad) printf("PASS  %-10s every ladder still pages on the rim\n", "gyms");
  }

  // THE TILE AXIS. Horizontal is now one gesture with one meaning: move to the
  // neighbouring tile. It must BUMP at both ends rather than closing, because
  // "page off the end to exit" -- one gesture meaning two things -- is the
  // shape that produced the four paging bugs above.
  {
    clearAll();
    int home = uiTileIndex();
    if (home < 0) { printf("FAIL  tiles      the main screen is not on the axis\n"); bad++; }
    else printf("PASS  %-10s the main screen is tile %d\n", "tiles", home);

    // walk to the far left end and keep going
    for (int i = 0; i < 8; i++) onSwipe(1);
    int left = uiTileIndex();
    if (left != 0) { printf("FAIL  tiles      swiping right does not reach tile 0 (got %d)\n", left); bad++; }
    else printf("PASS  %-10s reaches the first tile and stops there\n", "tiles");

    // ...and the far right
    for (int i = 0; i < 12; i++) onSwipe(-1);
    int right = uiTileIndex();
    if (right < 0) { printf("FAIL  tiles      swiping off the right end left the axis entirely\n"); bad++; }
    else if (right == left) { printf("FAIL  tiles      the axis wrapped instead of bumping\n"); bad++; }
    else printf("PASS  %-10s reaches the last tile (%d) and bumps\n", "tiles", right);

    // every tile must be reachable, and each must be a DIFFERENT screen
    for (int i = 0; i < 20; i++) onSwipe(1);
    uint8_t scr[8]; int n = 0;
    for (int i = 0; i < right + 1 && n < 8; i++) {
      scr[n++] = uiCurrentScreen();
      onSwipe(-1);
    }
    int dup = 0;
    for (int a = 0; a < n; a++)
      for (int b = a + 1; b < n; b++) if (scr[a] == scr[b]) dup++;
    if (dup) { printf("FAIL  tiles      two tiles show the same screen\n"); bad++; }
    else printf("PASS  %-10s all %d tiles are distinct screens\n", "tiles", n);

    // scr[] was captured left-to-right, so the pet is at `home`.
    int badBack = 0;
    for (int i = 0; i <= right; i++) {
      uiTileGo(i);
      onSwipeV(1);
      if (uiCurrentScreen() != scr[home]) badBack++;
    }
    if (badBack) { printf("FAIL  tiles      %d tiles do not return home on down\n", badBack); bad++; }
    else printf("PASS  %-10s swipe down returns home from every tile\n", "tiles");
  }

  // Opening either screen must land on the REGION CHOOSER, not on whichever
  // region happened to be set last. Without it the Johto and Hoenn content is
  // built, reachable only by an invisible gesture, and so looks absent.
  // The left side, in order (fork): the team beside the pet, then the bag
  // (checked less often), then the TRAINER stop at the end, opening on the card.
  {
    clearAll();
    onSwipe(1);
    const bool pe = exploreOpen;       // fork (2026-12-28): Explore is the stop right beside the pet
    onSwipe(1);
    const bool p0 = partyOpen && !bagOpen && !exploreOpen && pe;
    onSwipe(1);
    const bool p1 = bagOpen && !partyOpen && p0;
    onSwipe(1);
    const bool p2 = playerOpen && playerPage == 0;
    onSwipe(1);                        // the end of the row bumps
    const bool p3 = playerOpen;
    if (!p1 || !p2 || !p3) {
      printf("FAIL  trainer    left side is not EXPLORE, PARTY, BAG, TRAINER (%d%d%d%d)\n", pe, p1, p2, p3); bad++;
    } else printf("PASS  %-10s left side is EXPLORE, PARTY, BAG, then TRAINER at the end\n", "trainer");
    // the back row's neighbour tabs: on TODAY, left is the card, right is medals
    clearAll(); medalsOpen = true; medalsPage = 0;
    onTap(110, 400);
    const bool tl = playerOpen && playerPage == 0;
    clearAll(); medalsOpen = true; medalsPage = 0;
    onTap(356, 400);
    const bool tr = medalsOpen && medalsPage == 1;
    clearAll(); exploreOpen = true;
    onTap(340, 392);
    const bool te = advOpen && !exploreOpen;   // Explore's right tab is Adventure
    if (!tl || !tr || !te) { printf("FAIL  tabs       a neighbour tab did not go to its section (%d%d%d)\n", tl, tr, te); bad++; }
    else printf("PASS  %-10s a tap on a neighbour tab goes to that section\n", "tabs");
    // and the back row's middle still goes home, from every grouped screen
    int notHome = 0;
    clearAll(); exploreOpen = true; onTap(233, 392); notHome += exploreOpen;
    clearAll(); advOpen = true; advPage = 0; onTap(233, 418); notHome += advOpen;
    clearAll(); advOpen = true; advPage = 1; onTap(233, 392); notHome += advOpen;
    clearAll(); bagOpen = true; onTap(233, 418); notHome += bagOpen;
    clearAll(); playerOpen = true; onTap(233, 400); notHome += playerOpen;
    if (notHome) { printf("FAIL  back       %d screens did not go home from tap: back\n", notHome); bad++; }
    else printf("PASS  %-10s tap: back goes home from explore, adventure, journal, bag and the card\n", "back");
    clearAll(); medalsOpen = true; medalsPage = 0;
    onTap(233, 233);
    if (medalsOpen || strcmp(SCREEN_NAME[uiCurrentScreen()], "main")) {
      printf("FAIL  medals     tapping did not return to the pet\n"); bad++;
    } else printf("PASS  %-10s tapping returns to the pet\n", "medals");
  }

  {
    clearAll();
    extern bool roomOpen;
    onSwipe(-1);                       // fork: the room is right beside the pet
    if (!roomOpen) { printf("FAIL  room       is not beside the main screen\n"); bad++; }
    else printf("PASS  %-10s is beside the main screen\n", "room");
    onSwipe(1);                        // back to the pet,
    onSwipe(1);                        // fork (2026-12-28): and the outing stop is on its left, opening on Explore
    if (!exploreOpen || roomOpen) { printf("FAIL  outing     is not beside the main screen, on Explore\n"); bad++; }
    else printf("PASS  %-10s is beside the main screen, on Explore\n", "outing");
    {
      // fork: EASY | HARD is a switch -- the half you tap, and tapping the
      // chosen half again leaves it chosen
      extern bool exploreHard;
      exploreHard = false;
      onTap(300, 266); const bool h1 = exploreHard;
      onTap(300, 266); const bool h2 = exploreHard;
      onTap(170, 266); const bool e1 = !exploreHard;
      if (!h1 || !h2 || !e1) { printf("FAIL  explore    EASY | HARD does not pick the tapped half (%d%d%d)\n", h1, h2, e1); bad++; }
      else printf("PASS  %-10s EASY | HARD picks the half you tap\n", "explore");
    }
    onTap(233, 334);                    // the large Explore action
    if (!battleOpen || !btlWild || exploreOpen) {
      printf("FAIL  explore    its primary action does not start a wild battle\n"); bad++;
    } else printf("PASS  %-10s starts a wild battle from its primary action\n", "explore");
    clearAll();
    onSwipe(-1); onSwipe(-1);          // the room, then BATTLE on its region chooser
    if (!gymOpen || !gymPick || advOpen || exploreOpen) { printf("FAIL  battle     does not follow the room\n"); bad++; }
    else printf("PASS  %-10s follows the room, on its chooser\n", "battle");
    onTap(340, 400);                   // its right-hand tab: TOWER >
    if (!towerOpen || gymOpen) { printf("FAIL  tower      is not the battle chooser's next tab\n"); bad++; }
    else printf("PASS  %-10s is the battle chooser's next tab\n", "tower");
    clearAll();
    onSwipe(-1);
    onSwipe(-1);                       // fork: Gyms follows the room (the outing stop is on the pet's left)
    if (!gymOpen || !gymPick) { printf("FAIL  gyms       does not open on the region chooser\n"); bad++; }
    else printf("PASS  %-10s opens on the region chooser\n", "gyms");
    // and a swipe DOWN out of a ladder returns to it -- one step of depth, not
    // a page off the front, which is what used to do this job
    gymPick = false; gymRegion = 2; gymPage = 0;
    onSwipeV(1);
    if (!gymPick || !gymOpen) { printf("FAIL  gyms       swiping down does not return to the chooser\n"); bad++; }
    else printf("PASS  %-10s swiping down returns to the chooser\n", "gyms");

    clearAll(); galleryOpen = true; galleryPick = false; galleryRegion = 1; galleryPage = 0;
    onSwipeV(1);
    if (!galleryPick || !galleryOpen) { printf("FAIL  gallery    swiping down does not return to the chooser\n"); bad++; }
    else printf("PASS  %-10s swiping down returns to the chooser\n", "gallery");
  }

  // THE REGION CHOOSER IS PAGED NOW, and every paged screen in this sketch has
  // to be driven here -- the same paging bug shipped four times before this
  // test existed, and each time it was a screen that closed instead of paging.
  //
  // The chooser is the one that WRAPS rather than closing: it is the root of
  // its own screen, and at first boot there is nowhere to go back to.
  {
    clearAll();
    gRegionArt = 0xFFFF;                       // every pack present
    galleryOpen = true; galleryPick = true; rpickPage = 0;
    uint8_t nreg  = rpickRegions(rpickModeNow());
    uint8_t pages = rpickPageCount(rpickModeNow());
    if (pages < 2) { printf("FAIL  dexpick    expected >1 page for %u regions\n", nreg); bad++; }
    onRim(1);
    if (!galleryOpen || !galleryPick) { printf("FAIL  dexpick    closed while paging\n"); bad++; }
    else if (rpickPage != 1) { printf("FAIL  dexpick    did not advance a page (page=%u)\n", rpickPage); bad++; }
    else printf("PASS  %-10s pages on the rim\n", "dexpick");

    // wrapping, in both directions, so no page can strand the player
    rpickPage = (uint8_t)(pages - 1);
    onRim(1);
    if (rpickPage != 0 || !galleryPick) { printf("FAIL  dexpick    does not wrap forward to page 0\n"); bad++; }
    else printf("PASS  %-10s wraps forward rather than closing\n", "dexpick");
    onRim(-1);
    if (rpickPage != pages - 1 || !galleryPick) { printf("FAIL  dexpick    does not wrap backward\n"); bad++; }
    else printf("PASS  %-10s wraps backward rather than closing\n", "dexpick");

    // EVERY region must be reachable across the pages -- the old chooser
    // listed GYM_REGIONS in all three modes, so Sinnoh had no row at all.
    uint8_t perPage = (uint8_t)((nreg + pages - 1) / pages);
    int seen = 0;
    for (uint8_t pg = 0; pg < pages; pg++)
      for (uint8_t row = 0; row < perPage; row++)
        if (pg * perPage + row < nreg) seen++;
    if (seen != nreg) { printf("FAIL  dexpick    only %d of %u regions have a row\n", seen, nreg); bad++; }
    else printf("PASS  %-10s every region has a row across the pages\n", "dexpick");
  }

  // THE GYM CHOOSER STEPS WITH ARROWS (2026-12-19), not pages: one region at a time,
  // `<  KANTO  >` like Explore. The rim is left to the stop's sections, so it runs on
  // to Explore instead of paging a list. Every ladder must be reachable by the arrows,
  // and they wrap in both directions so none can strand the player.
  {
    clearAll();
    gRegionArt = 0xFFFF;
    extern uint8_t gymRegion; extern int uiGymArrowX(int); extern int uiGymArrowY();
    gymOpen = true; gymPick = true; rpickPage = 0; gymRegion = 0;
    uint8_t nreg = rpickRegions(rpickModeNow());
    if (nreg != GYM_REGIONS) { printf("FAIL  gympick    lists %u regions, not GYM_REGIONS=%d\n", nreg, (int)GYM_REGIONS); bad++; }
    else printf("PASS  %-10s lists every ladder (%u)\n", "gympick", nreg);
    bool reach[16] = {false}; reach[0] = true;
    for (int k = 0; k < GYM_REGIONS; k++) { onTap(uiGymArrowX(1), uiGymArrowY()); reach[gymRegion % 16] = true; }
    int seen = 0; for (int k = 0; k < GYM_REGIONS; k++) seen += reach[k];
    if (seen != GYM_REGIONS || gymRegion != 0 || !gymPick || !gymOpen) {
      printf("FAIL  gympick    the > arrow reaches %d of %d ladders and wraps to %u\n", seen, (int)GYM_REGIONS, gymRegion); bad++;
    } else printf("PASS  %-10s the > arrow reaches every ladder and wraps\n", "gympick");
    onTap(uiGymArrowX(-1), uiGymArrowY());
    if (gymRegion != GYM_REGIONS - 1 || !gymPick) { printf("FAIL  gympick    the < arrow does not wrap back (%u)\n", gymRegion); bad++; }
    else printf("PASS  %-10s the < arrow wraps back to the last ladder\n", "gympick");
    // the rim no longer pages it: it runs on to the next section of the stop
    const uint8_t before = gymRegion;
    onRim(1);
    if (gymRegion != before || rpickPage != 0 || !towerOpen) {
      printf("FAIL  gympick    the rim pages the chooser instead of running the stop (region %u, tower %d)\n", gymRegion, (int)towerOpen); bad++;
    } else printf("PASS  %-10s the rim runs on to the Battle Tower, not through ladders\n", "gympick");
    // the badge opens the ladder, and a region without its pack refuses
    clearAll(); gRegionArt = 0xFFFF; gymOpen = true; gymPick = true; gymRegion = 1;
    onTap(233, uiGymEnterY());
    if (gymPick || !gymOpen || gymRegion != 1) { printf("FAIL  gympick    tapping the badge does not open the ladder\n"); bad++; }
    else printf("PASS  %-10s tapping the badge opens that ladder\n", "gympick");
    clearAll(); gRegionArt = 0x1; gymOpen = true; gymPick = true; gymRegion = 1;
    onTap(233, uiGymEnterY());
    if (!gymPick) { printf("FAIL  gympick    a ladder with no sprite pack opened\n"); bad++; }
    else printf("PASS  %-10s a ladder with no pack stays shut\n", "gympick");
    gRegionArt = 0xFFFF;
  }

  // The sprite pack is a real gate: without it the region is not selectable,
  // the egg pool will not draw from it, and the pill skips over it.
  {
    clearAll();
    gRegionArt = 0x1;                          // KANTO only
    if (!regionAvailable(0)) { printf("FAIL  gating     KANTO should be available\n"); bad++; }
    else if (regionAvailable(1)) { printf("FAIL  gating     JOHTO has no pack and must be locked\n"); bad++; }
    else printf("PASS  %-10s a region with no pack is locked\n", "gating");

    // Cycle the pill all the way round twice. The invariant is that it never
    // RESTS on a locked region -- not that it returns any particular index.
    // REGION_ALL stays selectable while any one pack is present, since the
    // mixed pool is then simply that region's creatures, so asserting a fixed
    // answer here just encoded my own wrong guess about ALL.
    {
      uint8_t r = 0; int landedLocked = 0; uint16_t visited = 0;
      for (int i = 0; i < REGION_COUNT * 2; i++) {
        r = nextAvailableRegion(r);
        if (!regionAvailable(r)) landedLocked++;
        visited |= (uint16_t)(1u << r);
      }
      int nvisited = 0;
      for (uint8_t b2 = 0; b2 < REGION_COUNT; b2++) if (visited & (1u << b2)) nvisited++;
      // BOTH halves matter. "never rests on a locked region" is vacuously true
      // when nothing is locked, so on its own it survives the gate being
      // deleted -- it did exactly that when this was negative-checked. The
      // second half is the one with teeth: with only KANTO present the pill
      // must reach FEWER regions than exist.
      if (landedLocked) { printf("FAIL  gating     the pill landed on a locked region %d times\n", landedLocked); bad++; }
      else if (nvisited >= REGION_COUNT) { printf("FAIL  gating     the pill reached all %d regions with 3 packs missing\n", (int)REGION_COUNT); bad++; }
      else printf("PASS  %-10s the pill skips locked regions and reaches only %d\n", "gating", nvisited);
    }

    uint8_t was = pet.region;
    pet.setRegion(1);                          // JOHTO: locked, must not take
    if (pet.region != was) { printf("FAIL  gating     setRegion accepted a locked region\n"); bad++; }
    else printf("PASS  %-10s a locked region cannot be chosen\n", "gating");

    // and no egg may hatch from a region whose art is not on the card
    int wrong = 0;
    for (int i = 0; i < 200; i++) {
      int16_t d = pet.rollInRegion(1, 0);       // ask for JOHTO explicitly
      if (regionOfDex(d) != 0) wrong++;
    }
    if (wrong) { printf("FAIL  gating     %d/200 eggs came from a locked region\n", wrong); bad++; }
    else printf("PASS  %-10s eggs never come from a region with no pack\n", "gating");

    gRegionArt = 0xFFFF;                       // leave it as we found it
  }

  // The rule lives in moveUnlockLevel() and moves_test pins it -- but the
  // PICKER has to actually ask it. It once kept its own copy of the check,
  // which IS the bug, so this drives the screen's own list, not the rule.
  {
    uint8_t l[64];
    uint8_t n = learnableFor(5, 22, l, sizeof(l));    // a Charmeleon at 22
    bool blast = false, ember = false;
    for (uint8_t i = 0; i < n; i++) {
      if (!strcmp(MOVE_TBL[l[i]].name, "FIRE BLAST")) blast = true;
      if (!strcmp(MOVE_TBL[l[i]].name, "EMBER")) ember = true;
    }
    if (blast) { printf("FAIL  picker     offers a level 22 Charmeleon FIRE BLAST\n"); bad++; }
    else printf("PASS  picker     no FIRE BLAST for a level 22 Charmeleon\n");
    if (!ember) { printf("FAIL  picker     lost the moves it really knows\n"); bad++; }
    else printf("PASS  picker     still offers what it really knows\n");
    if (learnableFor(5, 40, l, sizeof(l)) <= n) {
      printf("FAIL  picker     TMs never arrive at all\n"); bad++;
    } else printf("PASS  picker     and the TMs arrive once it is built\n");
  }

  // The battle bag holds up to 8 kinds but shows 4 a page. It had a page
  // counter nothing ever moved, so the 5th kind on could not be used in a fight.
  {
    extern uint8_t btlMenu, btlBagPage; extern Combatant btlYou;
    void startTrainerBattle(uint8_t idx, bool hard);
    clearAll();
    bag.clear();
    const ItemKey kinds[8] = { IT_POKEBALL, IT_GREATBALL, IT_ULTRABALL, IT_MASTERBALL,
                               IT_POTION, IT_SUPERPOTION, IT_HYPERPOTION, IT_FULLHEAL };
    for (ItemKey k : kinds) bag.add(k);
    bag.add(IT_PROTEIN);                         // a vitamin never shows in battle
    startTrainerBattle(0, false);
    btlMenu = 3; btlBagPage = 0;
    render();
    if (uiRimPages() != 2) { printf("FAIL  battle bag  8 kinds should be 2 pages, got %u\n", uiRimPages()); bad++; }
    else printf("PASS  battle bag  8 battle items page in two, the vitamin is left out\n");
    onRim(1);
    render();
    if (btlBagPage != 1) { printf("FAIL  battle bag  the rim does not page it\n"); bad++; }
    else printf("PASS  battle bag  the rim turns to the second page\n");
    btlYou.hp = 1;                               // so a potion is worth using
    const uint8_t before = bag.count(IT_POTION);
    onTap(89, 290);                              // first cell of page 2: the 5th kind, POTION
    if (bag.count(IT_POTION) != before - 1) { printf("FAIL  battle bag  the 5th item still cannot be used\n"); bad++; }
    else printf("PASS  battle bag  the 5th kind (POTION) is usable from page 2\n");
    extern uint8_t btlMsgCount; btlMsgCount = 0;   // past the "used POTION" message
    btlMenu = 3; btlBagPage = 1;
    while (bag.count(IT_SUPERPOTION)) bag.consume(IT_SUPERPOTION);
    while (bag.count(IT_HYPERPOTION)) bag.consume(IT_HYPERPOTION);
    while (bag.count(IT_FULLHEAL)) bag.consume(IT_FULLHEAL);
    render();                                    // page 2 is now empty
    if (btlBagPage != 0) { printf("FAIL  battle bag  stayed on a page past the end\n"); bad++; }
    else printf("PASS  battle bag  a page emptied by use falls back to the last one\n");
    btlMenu = 0; render();
    if (uiRimPages() != 1) { printf("FAIL  battle bag  the move grid pages\n"); bad++; }
    else printf("PASS  battle bag  only the bag pages, not the move grid\n");
    battleOpen = false; btlMenu = 0;
  }

  // Earlier forms' moves, each behind the level THAT form learns it at.
  // Sirfetch'd's own list has no AIR SLASH; Farfetch'd learns it at 31.
  {
    uint8_t l[MOVE_COUNT];
    auto has = [&](int16_t dex, uint8_t lvl, const char *mv) {
      uint8_t n = learnableFor(dex, lvl, l, sizeof(l));
      for (uint8_t i = 0; i < n; i++) if (!strcmp(MOVE_TBL[l[i]].name, mv)) return true;
      return false;
    };
    int16_t pre[PRE_EVO_MAX];
    uint8_t np = preEvolutions(6, pre, PRE_EVO_MAX);
    if (np != 2 || pre[0] != 5 || pre[1] != 4) { printf("FAIL  picker     Charizard's line is not Charmeleon, Charmander\n"); bad++; }
    else printf("PASS  picker     Charizard comes from Charmeleon, then Charmander\n");
    np = preEvolutions(470, pre, PRE_EVO_MAX);
    if (np != 1 || pre[0] != 133) { printf("FAIL  picker     Leafeon does not trace back to Eevee\n"); bad++; }
    else printf("PASS  picker     a branch form (Leafeon) traces back to Eevee\n");
    if (preEvolutions(4, pre, PRE_EVO_MAX) != 0) { printf("FAIL  picker     Charmander has a pre-evolution\n"); bad++; }
    else printf("PASS  picker     a base form has none\n");
    if (has(865, 30, "AIR SLASH")) { printf("FAIL  picker     a level 30 Sirfetch'd gets AIR SLASH early\n"); bad++; }
    else printf("PASS  picker     an earlier form's move keeps that form's level gate\n");
    if (!has(865, 31, "AIR SLASH")) { printf("FAIL  picker     Sirfetch'd never gets Farfetch'd's AIR SLASH\n"); bad++; }
    else printf("PASS  picker     and Sirfetch'd can be taught Farfetch'd's AIR SLASH at 31\n");
    // nothing listed twice, and no list cut short: Mew alone has 82 entries
    uint8_t n = learnableFor(151, 100, l, sizeof(l));
    bool dup = false;
    for (uint8_t i = 0; i < n; i++)
      for (uint8_t j = i + 1; j < n; j++) if (l[i] == l[j]) dup = true;
    if (dup || n <= 64) { printf("FAIL  picker     Mew's list is cut short or repeats (%u)\n", n); bad++; }
    else printf("PASS  picker     Mew's whole list fits (%u moves), none twice\n", n);
  }

  // Settings pages through horizontal swipes AND the rim, clamping at 0 and the last,
  // and stays locked while resetConfirm is up.
  {
    extern bool resetConfirm; extern uint8_t clockPage;
    void openClock();
    clearAll(); openClock();
    if (clockPage != 0 || !clockOpen) { printf("FAIL  settings   did not open on Options (page=%u)\n", clockPage); bad++; }
    else printf("PASS  settings   opens on Options (page 0)\n");
    onSwipe(-1);
    if (clockPage != 1 || !clockOpen) { printf("FAIL  settings   left swipe did not advance to page 1\n"); bad++; }
    onSwipe(-1);
    if (clockPage != 2 || !clockOpen) { printf("FAIL  settings   left swipe did not advance to page 2\n"); bad++; }
    onSwipe(-1);   // fork: a fourth page, THEME
    if (clockPage != 3 || !clockOpen) { printf("FAIL  settings   left swipe did not advance to page 3 (theme)\n"); bad++; }
    onSwipe(-1);   // fork: a fifth, CLOCK
    if (clockPage != 4 || !clockOpen) { printf("FAIL  settings   left swipe did not advance to page 4 (clock)\n"); bad++; }
    onSwipe(-1);   // fork: a sixth, UPDATES
    if (clockPage != 5 || !clockOpen) { printf("FAIL  settings   left swipe did not advance to page 5 (updates)\n"); bad++; }
    onSwipe(-1);   // fork (2026-12-29): a seventh, DATE
    if (clockPage != 6 || !clockOpen) { printf("FAIL  settings   left swipe did not advance to page 6 (date)\n"); bad++; }
    onSwipe(-1);
    if (clockPage != 6 || !clockOpen) { printf("FAIL  settings   left swipe off end did not clamp\n"); bad++; }
    onSwipe(1);
    if (clockPage != 5 || !clockOpen) { printf("FAIL  settings   right swipe did not return to page 5\n"); bad++; }
    resetConfirm = true;
    onSwipe(1);
    if (clockPage != 5) { printf("FAIL  settings   swiped while resetConfirm was open\n"); bad++; }
    resetConfirm = false;
    onSwipe(-1);
    if (clockPage != 6) { printf("FAIL  settings   did not return to page 6\n"); bad++; }
    resetConfirm = true;
    onSwipe(1);
    if (clockPage != 6) { printf("FAIL  settings   swiped off page 6 while resetConfirm was open\n"); bad++; }
    resetConfirm = false;
    onSwipe(1); onSwipe(1); onSwipe(1); onSwipe(1); onSwipe(1); onSwipe(1); onSwipe(1);
    if (clockPage != 0 || !clockOpen) { printf("FAIL  settings   right swipe off start did not clamp\n"); bad++; }
    else printf("PASS  settings   horizontal swipes page 0..6 cleanly and clamp\n");
    // fork: the THEME page's arrows step the theme and wrap; the sample does nothing
    {
      extern uint8_t gTheme; extern uint16_t gThemeBg;
      void themeApply(uint8_t i);
      clockPage = 3; themeApply(0);
      onTap(105, 220); const bool wrapBack = gTheme == UI_THEME_COUNT - 1 && gThemeBg == UI_THEMES[UI_THEME_COUNT - 1].bg;
      onTap(361, 220); const bool wrapFwd = gTheme == 0;
      onTap(361, 220); const bool next = gTheme == 1 && gThemeBg == UI_THEMES[1].bg;
      onTap(233, 220); const bool still = gTheme == 1;
      themeApply(0);
      if (!wrapBack || !wrapFwd || !next || !still) { printf("FAIL  theme      arrows do not step and wrap (%d%d%d%d)\n", wrapBack, wrapFwd, next, still); bad++; }
      else printf("PASS  %-10s the THEME arrows step through every theme and wrap\n", "theme");
    }
    clockOpen = false;
  }

  // fork: the rhythm game's lanes. A tap only plays the note in its own lane.
  {
    extern bool rhyOpen, rhyMusic; extern uint32_t rhyStartMs; extern uint32_t rhyAt[];
    extern uint8_t rhyLane[], rhyJudged[];
    void startRhythmGame(); void rhyTap(int16_t, int16_t);
    clearAll(); startRhythmGame();
    rhyMusic = false;
    rhyLane[0] = 2;
    rhyStartMs = millis() - rhyAt[0];          // note 0 lands now
    rhyTap(100, 300);                          // the left pad
    const bool leftIgnored = rhyJudged[0] == 0;
    rhyTap(370, 300);                          // the right pad
    const bool rightHit = rhyJudged[0] >= 2;
    rhyOpen = false;
    if (!leftIgnored || !rightHit) { printf("FAIL  rhythm     a tap plays only its own lane (%d%d)\n", leftIgnored, rightHit); bad++; }
    else printf("PASS  rhythm     a tap plays only the note in its own lane\n");
  }

  // Jukebox pages on both the rim and horizontal swipes, clamping at 0 and 1.
  {
    extern bool jukeOpen; extern uint8_t jukePage;
    void openJukebox();
    clearAll(); openJukebox();
    check("jukebox", &jukeOpen, &jukePage);
    jukePage = 0;
    onSwipe(-1);
    if (!jukeOpen || jukePage != 1) { printf("FAIL  jukebox    left swipe did not advance\n"); bad++; }
    onSwipe(-1);
    if (!jukeOpen || jukePage != 1) { printf("FAIL  jukebox    left swipe did not clamp\n"); bad++; }
    onSwipe(1);
    if (!jukeOpen || jukePage != 0) { printf("FAIL  jukebox    right swipe did not return\n"); bad++; }
    else printf("PASS  jukebox    horizontal swipes page 0..1 and clamp\n");
    jukeOpen = false;
  }

  // Every multi-page picker and card renders the rim scrollbar (at 3 o'clock,
  // x = CX + RIM_BAR_R = 455, y = CY = 233) rather than legacy horizontal dots.
  {
    extern Arduino_Canvas *gfx;
    extern bool evoPickOpen;
    extern uint8_t evoPickPage;
    auto checkRimChromeOnly = [&](const char *label, int dotY) {
      render();
      const uint16_t *fb = gfx->buffer();
      const uint16_t bg = fb[18 * 466 + 233];
      const uint16_t rimPx = fb[233 * 466 + 455];
      if (uiRimPages() < 2) {
        printf("FAIL  scrollbar  %s only has %u page(s)\n", label, uiRimPages());
        bad++;
        return;
      }
      if (rimPx == bg) {
        printf("FAIL  scrollbar  %s did not draw the rim scrollbar at (455, 233)\n", label);
        bad++;
      } else {
        printf("PASS  scrollbar  %s draws the rim scrollbar\n", label);
      }
      bool dotsDrawn = false;
      for (int x = 180; x <= 286; x++) {
        if (fb[dotY * 466 + x] != bg) { dotsDrawn = true; break; }
      }
      if (dotsDrawn) {
        printf("FAIL  scrollbar  %s still draws legacy page dots at y=%d\n", label, dotY);
        bad++;
      } else {
        printf("PASS  scrollbar  %s has no legacy page dots at y=%d\n", label, dotY);
      }
    };

    clearAll();
    evoPickOpen = false;
    pet.dbgHatchAs(6, false);
    pet.ageMinutes = 60UL * 60;
    pet.relearnFromLevel();
    while (pet.hasLearnOffer()) pet.declineLearn();
    movePickOpen = true; movePickParty = 0; movePickSlot = 0; movePickPage = 0;
    checkRimChromeOnly("movepick", 380);
    movePickOpen = false;

    clearAll();
    pickTrainer = 7; pickHard = false; pickDefault(squadCap(7, false));
    pickPage = 0; pickOpen = true;
    checkRimChromeOnly("teampick", 332);
    pickOpen = false;

    clearAll();
    gRegionArt = 0xFFFF;
    pet.dbgHatchAs(133, false);
    pet.ageMinutes = 40UL * MINUTES_PER_LEVEL;
    pet.fullness = pet.joy = pet.energy = pet.hygiene = 100;
    while (pet.hasLearnOffer()) pet.declineLearn();
    evoPickPage = 0; evoPickOpen = true;
    checkRimChromeOnly("evopick", 382);
    evoPickOpen = false;

    clearAll();
    cardPage = 0; cardOpen = true;
    checkRimChromeOnly("card", 374);
    cardOpen = false;
  }

  // Fork: the PWR button. A click goes to the next page on the swipe row and
  // wraps; off the row it does nothing; with the screen off it only wakes it;
  // a double-click puts the page back and turns the screen off.
  {
    extern bool screenOff, rhyOpen;
    void pwrButton(uint8_t act, uint32_t now);
    int uiTileCount();
    void startRhythmGame();
    void leaveForkGame();
    clearAll(); screenOff = false;
    const int home = uiTileIndex();
    pwrButton(PWR_SINGLE, 1000);
    const bool next = uiTileIndex() == home + 1;
    for (int i = 0; i < uiTileCount() - 1; i++) pwrButton(PWR_SINGLE, 5000 + i * 1000);
    const bool wrapped = uiTileIndex() == home;     // all the way round, back home
    if (!next || !wrapped) { printf("FAIL  pwr        a click does not step and wrap the row (%d%d)\n", next, wrapped); bad++; }
    else printf("PASS  %-10s a click steps to the next page and wraps round\n", "pwr");

    pwrButton(PWR_SINGLE, 20000);                   // to the next page...
    pwrButton(PWR_DOUBLE, 20200);                   // ...then a double
    if (!screenOff || uiTileIndex() != home) { printf("FAIL  pwr        double-click should restore the page and turn off\n"); bad++; }
    else printf("PASS  %-10s a double-click turns the screen off on the page it started from\n", "pwr");
    pwrButton(PWR_SINGLE, 30000);
    if (screenOff || uiTileIndex() != home) { printf("FAIL  pwr        a click with the screen off should only wake it\n"); bad++; }
    else printf("PASS  %-10s with the screen off, a click only wakes it\n", "pwr");

    pet.energy = 100; pet.sleeping = false;
    startRhythmGame();
    pwrButton(PWR_SINGLE, 40000);
    if (!rhyOpen) { printf("FAIL  pwr        a click quit a minigame\n"); bad++; }
    else printf("PASS  %-10s a click in a minigame does nothing\n", "pwr");
    leaveForkGame();
    clearAll();

    PwrClicks c;
    const bool cls = pwrClassify(c, 0, false) == PWR_NONE && pwrClassify(c, 100, true) == PWR_SINGLE &&
                     pwrClassify(c, 100 + PWR_DOUBLE_MS, true) == PWR_DOUBLE &&
                     pwrClassify(c, 2000, true) == PWR_SINGLE &&
                     pwrClassify(c, 2000 + PWR_DOUBLE_MS + 1, true) == PWR_SINGLE;
    if (!cls) { printf("FAIL  pwr        click classifier\n"); bad++; }
    else printf("PASS  %-10s two clicks within %u ms are a double, slower ones are two singles\n", "pwr", PWR_DOUBLE_MS);
  }

  printf("%s\n", bad?"FAILURES":"every paged screen pages");
  return bad?1:0;
}
