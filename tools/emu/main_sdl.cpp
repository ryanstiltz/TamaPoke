// TamaPoke desktop emulator: runs the real sketch, draws the real framebuffer,
// and feeds mouse clicks in as touch events. Serial commands come from stdin.
#include <SDL.h>   // sdl2-config puts the SDL2 dir on the include path
#include "Arduino.h"
#include "Arduino_GFX_Library.h"
#include "Preferences.h"
#include "pet.h"
#include "sdmon.h"
#include "sumo.h"
#include "party.h"
#include "battle.h"
#include "audio.h"
#include "inventory.h"
#include "tower.h"
#include "room.h"
#include "challenge.h"
#include "mart.h"
#include "meet.h"
#include "cmdr.h"
#include "trainers.h"
#include "deadline.h"
#include "i18n.h"
void openJukebox();
extern uint8_t jukePage;
#include <chrono>
#include <string>
#include <deque>
#include <unistd.h>
#include <sys/select.h>

// --- Arduino runtime globals ---
uint32_t g_seed = 0xC0FFEE;
FakeSerial Serial;
FakeESP ESP;
FakeWire Wire;
volatile int g_touchX = 0, g_touchY = 0;
volatile bool g_touchDown = false;

// millis() lives in clock.cpp so the headless tests share it
void FakeESP::restart() { Serial.println("emu: ESP.restart() -> exiting"); exit(0); }

// --- stdin-backed serial ---
static std::deque<std::string> g_lines;
static std::string g_partial;
static void pumpStdin() {
  fd_set fds;
  FD_ZERO(&fds);
  FD_SET(0, &fds);
  struct timeval tv = { 0, 0 };
  while (select(1, &fds, nullptr, nullptr, &tv) > 0) {
    char buf[512];
    ssize_t n = read(0, buf, sizeof(buf));
    if (n <= 0) break;
    for (ssize_t i = 0; i < n; i++) {
      if (buf[i] == '\n') { g_lines.push_back(g_partial); g_partial.clear(); }
      else g_partial += buf[i];
    }
    FD_ZERO(&fds); FD_SET(0, &fds); tv = { 0, 0 };
  }
}
// --- simulating a crash ---
//
// The board keeps its breadcrumb in RTC memory, which survives a panic but not
// a power cycle. A process has no such thing, so the emulator parks the crumb
// in a file beside the save and re-execs itself: the window closes and reopens
// reporting the crash, which is exactly what a player sees.
//
// PANIC is handled HERE and never reaches the firmware, because a serial
// command that fakes a crash has no business existing on real hardware.
static std::string g_crashFile;
void emuSetResetReason(int r);
extern uint32_t gCrumbMagic, gCrumbScreen, gCrumbHeap;
static char **g_argv = nullptr;

static void crashArmAndReexec(int reason) {
  FILE *f = fopen(g_crashFile.c_str(), "wb");
  if (f) {
    fprintf(f, "%d %u %u %u\n", reason, gCrumbMagic, gCrumbScreen, gCrumbHeap);
    fclose(f);
  }
  printf("\nemu: simulating a %s -- restarting the way the board would\n\n",
         reason == ESP_RST_PANIC ? "PANIC" : "TASK WATCHDOG");
  fflush(stdout);
  execv("/proc/self/exe", g_argv);      // linux
  execv(g_argv[0], g_argv);             // macos and anything else
  perror("emu: could not re-exec");
  exit(1);
}

// Reads back what the "crash" left behind, so the firmware's bootReport() sees
// exactly the state a real panic would have left in RTC memory.
static void crashRestore() {
  FILE *f = fopen(g_crashFile.c_str(), "rb");
  if (!f) return;
  unsigned magic = 0, screen = 0, heap = 0; int reason = 0;
  if (fscanf(f, "%d %u %u %u", &reason, &magic, &screen, &heap) == 4) {
    emuSetResetReason(reason);
    gCrumbMagic = magic; gCrumbScreen = screen; gCrumbHeap = heap;
  }
  fclose(f);
  remove(g_crashFile.c_str());
}

int FakeSerial::available() {
  // intercept the emulator-only commands before the firmware ever sees them
  while (!g_lines.empty()) {
    const std::string &l = g_lines.front();
    if (l == "PANIC") { g_lines.pop_front(); crashArmAndReexec(ESP_RST_PANIC); }
    else if (l == "WDT") { g_lines.pop_front(); crashArmAndReexec(ESP_RST_TASK_WDT); }
    else break;
  }
  return g_lines.empty() ? 0 : 1;
}
String FakeSerial::readStringUntil(char) {
  if (g_lines.empty()) return String("");
  String s(g_lines.front());
  g_lines.pop_front();
  return s;
}

// the sketch
void emuSetSpriteDir(const char *);
void startBattle(int16_t dex, uint8_t lvl);
extern Combatant btlYou, btlFoe;
extern uint64_t btlLungeUntil[2], btlHitUntil[2];
extern uint8_t btlMenu;
extern uint8_t careMenuKind;
extern uint64_t careMenuUntil;
extern ItemKey advGot[ADV_GOT_MAX];
extern uint8_t advGotN;
extern bool advGotBonus;
extern uint64_t advGotUntil;
void startTrainerBattle(uint8_t idx, bool hard);
uint8_t currentExploreRegion();
bool startWildBattle(uint8_t region, bool hard);
void onTap(int16_t x, int16_t y);   // the first-boot shots tap their way in
extern bool exploreOpen, gymOpen, playerOpen, medalsOpen;
extern bool advOpen;
extern bool bagOpen;
extern ItemKey bagInfo;
extern uint8_t bagPage;
extern uint64_t feedMenuUntil;
extern uint8_t btlMsgCount;
extern uint8_t sumoPhase;
extern float sumoP, sumoRatio;
extern uint32_t sumoPhaseAt, sumoDownAt;
extern SumoSide sumoYou, sumoFoe;
extern SumoFoeAI sumoAI;
extern uint8_t advPage, advPickSite, advPickDur;
uint32_t advNow();
extern bool galleryDirty;
extern uint8_t galleryRegion;
extern uint8_t gymRegion;
extern bool gymPick, galleryPick;
int wavMain(const char *path, const char *demo);
extern bool lanOpen;
extern uint8_t btlMyAct;
extern uint8_t btlTrainGain, btlTrainWhich;
extern bool lanWantHost;
extern bool gShowAllAvatars;
// Unlocks the emulator-only console commands (MAX). The firmware compiles them
// and never sets this; see the note beside it in TamaPoke.ino.
extern bool gEmuDebug;
#define PICK_LAN 0xFF
uint8_t squadCap(uint8_t, bool);
#include "link.h"
extern Link lan;
void startLinkBattle();
extern uint8_t playerPage, medalsPage;
extern bool gymHard, pickOpen;
extern uint8_t partyDetail;
extern bool boxOpen; extern uint8_t boxSwapFrom;
extern bool btlNewBadge; extern uint64_t btlWinUntil;
extern uint8_t pickTrainer, pickPage;
void pickDefault(uint8_t cap);
extern bool pickHard;
void startSpeedGame();
void startGame();
void startSack();
void startTiltGame();
void startRhythmGame();
void startMemoryGame();
void startBraceGame();
void startSumoGame();
void startStrikeGame();
void startCatchGame();
void startBalanceGame();
extern bool gGameTouch;
extern int16_t gGameTX, gGameTY;
int g_shotMs = 0;   // --ms: let a shot run this long before capturing (games)
void setup();
void loop();
void render();
extern Arduino_Canvas *gfx;
extern Pet pet;
extern bool cardOpen, galleryOpen, clockOpen, kbOpen, menuOpen, partyOpen, partyPick, trainOpen, movePickOpen;
extern bool evoPickOpen;
#include "../../netupdate.h"
extern uint8_t cardPage;

#define PANEL 466

// Headless capture, so the layout can be checked without a display. Writes a
// PPM (no image library needed); convert with `sips -s format png`.
static void writePPM(const char *path) {
  const uint16_t *fb = gfx->buffer();
  FILE *f = fopen(path, "wb");
  if (!f) { fprintf(stderr, "cannot write %s\n", path); return; }
  fprintf(f, "P6\n%d %d\n255\n", PANEL, PANEL);
  for (int i = 0; i < PANEL * PANEL; i++) {
    uint16_t c = fb[i];
    int x = i % PANEL, y = i / PANEL, dx = x - 233, dy = y - 233;
    uint8_t r = ((c >> 11) & 31) * 255 / 31;
    uint8_t g = ((c >> 5) & 63) * 255 / 63;
    uint8_t b = (c & 31) * 255 / 31;
    if (dx * dx + dy * dy > 233 * 233) { r /= 4; g /= 4; b /= 4; }  // off-panel
    fputc(r, f); fputc(g, f); fputc(b, f);
  }
  fclose(f);
  printf("wrote %s\n", path);
}

static int shotMode(const char *screen, const char *out, int lvl, int iv, int dex) {
  setup();
  for (int i = 0; i < 4; i++) loop();          // let the sketch settle
  { // fork: TP_THEME=n renders any screen in colour theme n
    void themeApply(uint8_t i);
    if (getenv("TP_THEME")) themeApply((uint8_t)atoi(getenv("TP_THEME")));
  }
  bool firstBoot = !strcmp(screen, "starter") || !strcmp(screen, "starterj") ||
                   !strcmp(screen, "region");
  if (pet.awaitingStarter() && !firstBoot) pet.chooseStarter(4);
  if (!strcmp(screen, "egg")) {
    // a few species registered, so the lottery is past the starter case and the
    // region pill has something to switch between
    for (int d = 1; d <= 40; d++) pet.dbgHatchAs(d, false);
    pet.newEgg();
  }
  // dbgHatchAs() clears starterPick, so hatching here would skip the very
  // screen the first-boot shots are trying to photograph.
  if (pet.isEgg() && !firstBoot && strcmp(screen, "egg")) pet.dbgHatchAs(dex, false);
  if (lvl > 0) pet.ageMinutes = (uint32_t)(lvl - 1) * MINUTES_PER_LEVEL;
  if (iv >= 0) {
    pet.ivAtk = pet.ivDef = pet.ivSpe = pet.ivHp = iv;
    pet.trAtk = pet.trMaxAtk(); pet.trDef = pet.trMaxDef(); pet.trSpe = pet.trMaxSpe();
  }
  // The learn prompt is modal and would cover whatever screen was asked for.
  // It started firing for every shot once dex_moves.py gained the cheap early
  // attacks, because a creature now genuinely has moves waiting.
  while (pet.hasLearnOffer()) pet.declineLearn();
  pet.lastSeenEpoch = 1767225600 + 13 * 3600;   // 13:00 daylight for screenshots
  // "region" is step one of the first boot and "starter" is step two, so the
  // second one gets there the way a player does: by tapping a region.
  if (!strcmp(screen, "starter")) onTap(233, 108 + 30);        // KANTO
  if (!strcmp(screen, "starterj")) onTap(233, 108 + 72 + 30);  // JOHTO
  for (int i = 0; i < 2; i++) loop();          // pick up the sprite for the new species
  if (!strcmp(screen, "main") || !strncmp(screen, "care", 4) || !strncmp(screen, "eat", 3) || !strcmp(screen, "dance") ||
      !strcmp(screen, "steps") || !strcmp(screen, "stepsoff")) {   // let the hatch/level medal toast expire
    emuSetTimeScale(5000);
    uint32_t t0 = millis();
    while (millis() - t0 < 4500) {}
    emuSetTimeScale(1);
  }
  cardOpen = galleryOpen = clockOpen = kbOpen = false;
  menuOpen = partyOpen = partyPick = trainOpen = movePickOpen = false;
  if (!strcmp(screen, "battle"))      { cardOpen = true; cardPage = 1; }
  else if (!strcmp(screen, "profile")){ cardOpen = true; cardPage = 0; }
  else if (!strcmp(screen, "judge")) { cardOpen = true; cardPage = 1; pet.judged = true; }   // the battle page, judged
  else if (!strcmp(screen, "profilefull")) {   // fork: a long-raised, nicknamed one
    cardOpen = true; cardPage = 0;
    strcpy(pet.nick, "DRAGOON"); pet.streak = 7; pet.bestStreak = 12; pet.bond = 100;
    if (getenv("TP_JUDGED")) pet.judged = true;
    if (getenv("TP_CAREFAV")) { pet.careFavKnown = true; pet.berryKnown = true; }
    pet.berryKnown = true; pet.realAgeMin = 3 * 1440 + 200;
  }
  else if (!strcmp(screen, "today"))  { medalsOpen = true; medalsPage = 0; }
  else if (!strcmp(screen, "medals") || !strcmp(screen, "medals2")) {
    pet.medals = 0x5B; pet.totalMedals = 12; medalsOpen = true; medalsPage = 1;
  }
  else if (!strcmp(screen, "stones")) {   // fork: the streak stones, five earned
    extern uint8_t medalsPage; medalsOpen = true; medalsPage = 2;
    towerClearAll();
    for (int i = 0; i < 52; i++) towerWin(nullptr);
    towerLoss();
    for (int i = 0; i < 9; i++) towerWin(nullptr);
  }
  else if (!strcmp(screen, "tower") || !strcmp(screen, "towerlocked")) {   // fork
    extern bool towerOpen;
    towerOpen = true;
    towerClearAll();
    if (!strcmp(screen, "tower")) {
      pet.winBadge(0, TRAINER_COUNT - 1, false);
      towerStartRun(77);
      for (int i = 0; i < 11; i++) towerWin(nullptr);
    }
  }
  else if (!strcmp(screen, "weekly")) {   // fork
    extern bool chalOpen;
    chalOpen = true;
    for (int i = 0; i < 4; i++) pet.winBadge(0, i, false);
  }
  else if (!strcmp(screen, "roombanner")) {   // fork: the furniture banner on the main screen
    extern void roomRewardTick(); pet.newMedal = 0;
    roomClearAll(); roomRewardTick();
  }
  else if (!strncmp(screen, "cmdr", 4)) {   // fork: the COMMANDER tracker: cmdr4, cmdr6_drag, cmdr4_card, cmdr_menu, cmdr_leave, cmdr_reset, cmdr_setup
    extern CmdrGame gCmdr; extern bool cmdrOpen, clockOpen; extern uint8_t clockPage;
    void cmdrTouch(bool, int16_t, int16_t); extern void emuAdvanceMs(uint32_t);
    const char *w = screen + 4;
    int n = 4;
    if (*w >= '2' && *w <= '6') n = *w - '0';
    const int16_t DEX[6] = { 25, 7, 133, 143, 1, 94 };
    const int LIFE[6] = { 40, 32, 17, 4, 0, 26 };
    cmdrNew(gCmdr, (uint8_t)n, 40, DEX);
    for (int i = 0; i < n; i++) gCmdr.life[i] = (int16_t)LIFE[i];
    gCmdr.poison[2] = 3; gCmdr.dmg[2][0] = 7; gCmdr.dmg[2][1 % n] = 2; if (n > 3) gCmdr.dmg[2][3] = 12;
    if (n > 3) { gCmdr.poison[3] = 6; gCmdr.dmg[3][0] = 12; }
    if (strstr(w, "_mainmenu")) { extern bool menuOpen; menuOpen = true; }
    else if (strstr(w, "_setup")) {
      extern bool cmdrSetupOpen; cmdrSetupOpen = true;
      if (strstr(w, "resume")) gCmdr.active = true; else gCmdr.active = false;
    } else {
      gCmdr.active = true; gCmdr.inTracker = true; cmdrOpen = true;
      auto tick = [&](int ms) { emuAdvanceMs(ms); loop(); };
      tick(100);
      auto at = [&](int seat, float r, float *x, float *y) { float a = 360.0f * seat / n * 0.01745329f; *x = 233 - sinf(a) * r; *y = 233 + cosf(a) * r; };
      float x, y;
      if (strstr(w, "_drag")) {
        // round the rim: seat 0 (or 2 of 6) clockwise 40 degrees adds, "_ccw" the other way takes
        const int seat = n == 6 ? 2 : 0;
        const float sgn = strstr(w, "_ccw") ? -1.0f : 1.0f;
        const float a0 = (90.0f + 360.0f * seat / n) * 0.01745329f;
        const float span = 40.0f * 0.01745329f;
        cmdrTouch(true, (int16_t)(233 + cosf(a0) * 150), (int16_t)(233 + sinf(a0) * 150)); tick(40);
        for (int i = 1; i <= 12; i++) { const float a = a0 + sgn * span * i / 12; cmdrTouch(true, (int16_t)(233 + cosf(a) * 150), (int16_t)(233 + sinf(a) * 150)); tick(30); }
      } else if (strstr(w, "_card")) {
        const char *cs = strstr(w, "_card") + 5;
        const int cseat = (*cs >= '0' && *cs <= '5') ? (*cs - '0') % n : 2 % n;   // cmdr4_card1: seat 1's card
        at(cseat, 150, &x, &y);
        cmdrTouch(true, (int16_t)x, (int16_t)y); tick(700);
        cmdrTouch(true, (int16_t)x, (int16_t)y); tick(100);
        cmdrTouch(false, (int16_t)x, (int16_t)y); tick(100);
      } else if (strstr(w, "_menu") || strstr(w, "_leave") || strstr(w, "_reset")) {
        cmdrTouch(true, 233, 233); tick(60); cmdrTouch(false, 233, 233); tick(100);
        if (!strstr(w, "_menu")) {
          const int row = strstr(w, "_leave") ? 3 : 2;
          const int ty = 108 + row * 58 + 25;
          cmdrTouch(true, 233, ty); tick(60); cmdrTouch(false, 233, ty); tick(100);
        }
      }
    }
  }
  else if (!strncmp(screen, "friends", 7)) {   // fork: friends nearby: friends_empty, friends_list, friends_add, friends_card, friends_visit, friends_ask, friends_battle, friends_remove
    extern bool friendsOpen, roomOpen, martOpen; extern uint8_t friendsView; void friendsTap(int16_t, int16_t); void uiTileGo(int);
    extern int g_meetNb; extern Meet &hostMeetNb(); extern void emuAdvanceMs(uint32_t);
    auto spin = [&](int ms) { for (int i = 0; i < ms / 100; i++) { emuAdvanceMs(100); loop(); } };
    pet.renameTrainer("RYAN");
    uiTileGo(4);
    friendsOpen = true; roomOpen = false; martOpen = false;
    const char *w = screen + 7;
    if (!strcmp(w, "_ask") || !strcmp(w, "_battle")) g_meetNb = 3;   // MISTY waits for the player's answer
    spin(2500);
    if (!strcmp(w, "_many")) {   // three friends of different shapes, for the list's layout
      struct { const char *n; uint8_t av; int16_t dex; uint8_t lv, sh; } F[3] = { {"BROCK", 1, 95, 38, 0}, {"ERIKA", 22, 3, 52, 1}, {"LANCE", 40, 149, 61, 0} };
      for (int i = 0; i < 3; i++) {
        MeetProfile p; memset(&p, 0, sizeof(p)); snprintf(p.name, sizeof(p.name), "%s", F[i].n);
        p.avatar = F[i].av; p.dex = F[i].dex; p.level = F[i].lv; p.shiny = F[i].sh;
        uint8_t id[8] = { (uint8_t)(i + 1), 7, 7, 7, 7, 7, 7, 7 }; const uint8_t mac[6] = { 9, 9, 9, 9, 9, (uint8_t)i };
        meetStoreDefault().upsert(id, 500 + i, p, mac);
      }
    }
    if (strcmp(w, "_empty") && strcmp(w, "_ask") && strcmp(w, "_battle") && strcmp(w, "_many")) {   // add MISTY the way a player would
      friendsTap(233, 322);                       // ADD
      spin(300);
      friendsTap(200, 115);                       // the first trainer near
      spin(1500);
      if (!strcmp(w, "_add")) { friendsTap(233, 322); spin(100); }   // and the add page again, with nobody left to add
      if (!strcmp(w, "_card") || !strcmp(w, "_visit") || !strcmp(w, "_remove")) { friendsTap(200, 115); spin(300); }
      if (!strcmp(w, "_visit")) { friendsTap(233, 248); spin(1500); }
      if (!strcmp(w, "_remove")) { friendsTap(233, 348); spin(200); }
    }
    if (!strcmp(w, "_ask")) { Meet &nb = hostMeetNb(); const int i = nb.nearIndexOf(meetSelfId()); if (i >= 0) nb.askToBeFriends((uint8_t)i, millis()); spin(600); }
  }
  else if (!strncmp(screen, "mart", 4)) {   // fork: the Poke Mart: mart, martpay, martconfirm, martsold
    extern bool martOpen, roomOpen; extern int8_t martSlot; void martTap(int16_t, int16_t); void uiTileGo(int);
    if (!pet.lastSeenEpoch) pet.lastSeenEpoch = 1767349037u;   // a fixed day, so the offers hold still
    if (getenv("TP_EPOCH")) pet.lastSeenEpoch = (uint32_t)strtoul(getenv("TP_EPOCH"), nullptr, 10);
    bag.clear();   // a bag like a real one a few weeks in
    const struct { ItemKey k; uint8_t n; } B[] = {
      { IT_POKEBALL, 14 }, { IT_GREATBALL, 15 }, { IT_ULTRABALL, 9 }, { IT_MASTERBALL, 2 }, { IT_POTION, 27 },
      { IT_SUPERPOTION, 18 }, { IT_HYPERPOTION, 6 }, { IT_FULLHEAL, 9 }, { IT_PROTEIN, 10 }, { IT_IRON, 8 },
      { IT_CARBOS, 3 }, { IT_SWEETAPPLE, 5 }, { IT_ORANBERRY, 13 }, { IT_LUMBERRY, 2 }, { IT_SWEETHEART, 4 },
      { IT_SOAP, 3 }, { IT_SPONGE, 2 }, { IT_JUDGELENS, 1 }, { IT_SITRUSBERRY, 1 }, { IT_FOCUSSASH, 1 } };
    for (auto &b : B) bag.add(b.k, b.n);
    martClearAll();
    roomClearAll(); roomCheckRewards();
    uiTileGo(4);   // the room's stop
    martOpen = true; roomOpen = false; martSlot = -1;
    const int slot = getenv("TP_SLOT") ? atoi(getenv("TP_SLOT")) : 1;
    if (!strcmp(screen, "martsold")) {
      MartPay p; martPayClear(p, false);
      MartOffer o[MART_OFFERS]; martOffers(advNow() / 86400, o);
      martPayClear(p, o[0].key && bag.count(o[0].key)); martAutoFill(o[0], p);
      martTrade(advNow() / 86400, 0, p);
    }
    if (!strcmp(screen, "martpay") || !strcmp(screen, "martconfirm"))
      martTap(200, 188 + 50 * slot + 20);                 // the offer's card
    if (!strcmp(screen, "martconfirm")) martTap(233, 394 + 22);   // TRADE
  }
  else if (!strncmp(screen, "room", 4)) {   // fork: the trainer's room: room, roomnight, roomedit, roompick, roomdolls, roomwall, roomfriends, roomstart
    extern bool roomOpen, roomEdit, roomPick, roomFriends; extern int8_t roomSel; extern uint8_t roomPickCat, roomPickPage;
    void roomActorsSimulate(uint32_t ms);
    // two of the party to share it, and a third left out today
    { const int16_t D[4] = { 25, 133, 7, 39 }; const char *NK[4] = { "SPARKY", "", "", "PUFF" };
      for (int i = 0; i < 4; i++) {
        PartyMon m; m.dex = D[i]; m.level = (uint16_t)(18 + i * 5); m.ivAtk = (uint8_t)(3 + i); m.ivDef = (uint8_t)(9 + i);
        snprintf(m.nick, sizeof(m.nick), "%s", NK[i]);
        party.replaceAt(i, m);
      } }
    roomClearAll();
    for (int i = 0; i < 8; i++) pet.winBadge(0, i, false);
    for (int i = 0; i < 5; i++) pet.winBadge(1, i, false);
    pet.winBadge(0, TRAINER_COUNT - 1, true);
    pet.bestStreak = 31; pet.totalMedals = 12; pet.newMedal = 0;
    for (int d = 1; d <= 60; d++) pet.dbgHatchAs(d, false);
    pet.dbgHatchAs(6, false);
    while (pet.hasLearnOffer()) pet.declineLearn();
    // fork: dolls come from farewells -- as if PIKACHU, BULBASAUR and CHARIZARD
    // had said theirs ("roomdollsnone": none yet, the list's hint)
    memset(pet.dexDoll, 0, sizeof(pet.dexDoll));
    if (strcmp(screen, "roomdollsnone")) { pet.earnDollLine(25); pet.earnDollLine(1); pet.earnDollLine(6); }
    towerClearAll(); towerStartRun(3); for (int i = 0; i < 15; i++) towerWin(nullptr);
    roomCheckRewards();   // the starter room, furnished, and the rest
    // a lived-in room
    for (int i = room().n - 1; i >= 0; i--) roomStore(i);
    roomApply(FURN_ROSE_FLORAL_WALL);
    furnGive(FURN_OAK_CLOCK); furnGive(FURN_WALNUT_BADGE_CASE);   // not won yet on this save
    roomPlace(FURN_PINK_WINDOW, 3, 0);
    roomPlace(FURN_RED_POSTER, 5, 0);
    roomPlace(FURN_WALNUT_BADGE_CASE, 6, 0);
    roomPlace(FURN_OAK_CLOCK, 2, 0);
    roomPlace(FURN_OAK_BOOKSHELF, 1, 1);
    roomPlace(FURN_OAK_DESK, 4, 1);
    roomPlace(FURN_BLACK_TV, 4, 1);
    roomPlace(FURN_GOLD_TROPHY, 5, 1);
    roomPlace(FURN_WHITE_TALL_PLANT, 7, 1);
    roomPlace(FURN_BLUE_PLAIN_RUG, 3, 3);
    roomPlace(FURN_RED_ARMCHAIR, 1, 3);
    roomPlace(FURN_PINK_HEART_CUSHION, 6, 4);
    roomPlace(FURN_DOLL | 25, 7, 3);
    furnGive(FURN_PINK_BED); furnGive(FURN_RED_SOFA);
    roomPlace(FURN_RED_POTTED_PLANT, 1, 5);
    roomPlace(FURN_PINK_BED, 0, 2);
    roomPlace(FURN_RED_SOFA, 4, 5);
    roomPlace(FURN_DOLL | 1, 7, 4);
    roomTogglePin(partyPrint(party.slots[0]));   // SPARKY always stays
    // fork: the themed sets, a whole room each: roomburrow, roomelven, roomashen (+ "night")
    {
      auto put = [](uint16_t k, int x, int y) { furnGive(k); roomPlace(k, x, y); };
      auto fresh = [](uint16_t w, uint16_t t, uint16_t f) {
        for (int i = room().n - 1; i >= 0; i--) roomStore(i);
        furnGive(w); furnGive(t); furnGive(f); roomApply(w); roomApply(t); roomApply(f);
      };
      if (!strncmp(screen, "roomburrow", 10)) {
        fresh(FURN_HONEY_BURROW_WALL, FURN_WALNUT_ARCH_TRIM, FURN_TERRA_FLAGSTONE_FLOOR);
        put(FURN_MOSS_GARDEN_WINDOW, 2, 0); put(FURN_MOSS_ROUND_DOOR, 3, 0); put(FURN_COPPER_HANGING_PANS, 5, 0);
        put(FURN_MOSS_GARDEN_WINDOW, 6, 0);
        put(FURN_OAK_PANTRY_SHELF, 1, 1); put(FURN_STONE_HEARTH, 5, 1); put(FURN_OAK_BARREL, 7, 1);
        put(FURN_HONEY_PATCHWORK_RUG, 3, 3); put(FURN_HONEY_PATCHWORK_CHAIR, 2, 3);
        put(FURN_OAK_ROUND_TABLE, 4, 3); put(FURN_ROSE_TEAPOT, 4, 3); put(FURN_WALNUT_MUSHROOM_BASKET, 6, 4);
        put(FURN_HONEY_PATCHWORK_CHAIR, 5, 3);
      } else if (!strncmp(screen, "roomelven", 9)) {
        fresh(FURN_PEARL_ARCH_WALL, FURN_SILVER_LEAF_TRIM, FURN_PEARL_MOONSTONE_FLOOR);
        put(FURN_SILVER_ARCH_WINDOW, 2, 0); put(FURN_SAGE_LEAF_BANNER, 3, 0); put(FURN_SILVER_ARCH_WINDOW, 4, 0);
        put(FURN_SAGE_LEAF_BANNER, 5, 0); put(FURN_SILVER_ARCH_WINDOW, 6, 0);
        put(FURN_PEARL_MOON_TREE, 1, 1); put(FURN_WALNUT_BOOK_STAND, 2, 1); put(FURN_PEARL_FOUNTAIN, 4, 1);
        put(FURN_GOLD_HARP, 6, 1); put(FURN_SILVER_LEAF_LANTERN, 7, 1);
        put(FURN_SAGE_LEAF_RUG, 3, 3); put(FURN_SAGE_HIGHBACK_CHAIR, 2, 3); put(FURN_SAGE_HIGHBACK_CHAIR, 5, 3);
        put(FURN_SILVER_LEAF_LANTERN, 1, 4); put(FURN_PEARL_MOON_TREE, 7, 4);
      } else if (!strncmp(screen, "roomseaside", 11)) {
        fresh(FURN_SKY_SEA_SKY, FURN_TEAL_SEA_TRIM, FURN_SAND_BEACH_FLOOR);
        put(FURN_PINK_KITE, 2, 0); put(FURN_WHITE_GULLS, 5, 0);
        put(FURN_OAK_PALM_TREE, 1, 1); put(FURN_RED_LIGHTHOUSE, 3, 1); put(FURN_ORANGE_SURFBOARD, 6, 1); put(FURN_OAK_PALM_TREE, 7, 1);
        put(FURN_TEAL_BEACH_TOWEL, 2, 3); put(FURN_RED_BEACH_UMBRELLA, 4, 3); put(FURN_BLUE_DECK_CHAIR, 5, 3);
        put(FURN_STONE_TIDE_POOL, 5, 4); put(FURN_SAND_SANDCASTLE, 1, 4); put(FURN_BLUE_SAND_PAIL, 2, 5);
        put(FURN_PEACH_SHELL_SEAT, 7, 4);
      } else if (!strncmp(screen, "roomsnow", 8)) {
        fresh(FURN_SILVER_SNOW_SKY, FURN_MOSS_PINE_TRIM, FURN_WHITE_SNOW_FLOOR);
        put(FURN_WHITE_AURORA, 3, 0);
        put(FURN_MOSS_SNOWY_PINE, 1, 1); put(FURN_SKY_IGLOO, 2, 1); put(FURN_MOSS_SNOWY_PINE, 5, 1);
        put(FURN_OAK_WOODPILE, 6, 1); put(FURN_MOSS_SNOWY_PINE, 7, 1);
        put(FURN_STONE_CAMPFIRE, 4, 3); put(FURN_WALNUT_LOG_BENCH, 3, 4); put(FURN_RED_SNOWMAN, 6, 3);
        put(FURN_SKY_ICE_POND, 1, 4); put(FURN_OAK_SLED, 6, 5); put(FURN_BLUE_SKIS, 7, 3);
      } else if (!strncmp(screen, "roomashen", 9)) {
        fresh(FURN_BASALT_BLOCK_WALL, FURN_IRON_SPIKE_TRIM, FURN_BASALT_LAVA_FLOOR);
        put(FURN_BASALT_WAR_BANNER, 2, 0); put(FURN_IRON_CAGE_LANTERN, 3, 0); put(FURN_IRON_CHAINS, 4, 0);
        put(FURN_IRON_CAGE_LANTERN, 5, 0); put(FURN_BASALT_WAR_BANNER, 6, 0);
        put(FURN_IRON_BRAZIER, 1, 1); put(FURN_BASALT_OBSIDIAN_SPIRE, 2, 1); put(FURN_BASALT_SPIKED_THRONE, 4, 1);
        put(FURN_BASALT_WATCHTOWER, 6, 1); put(FURN_IRON_BRAZIER, 7, 1);
        put(FURN_EMBER_LAVA_POOL, 3, 3); put(FURN_IRON_ANVIL, 6, 4); put(FURN_BASALT_OBSIDIAN_SPIRE, 1, 4);
      }
      if (strstr(screen, "night")) pet.lastSeenEpoch = 1767225600 + 22 * 3600;
    }
    roomOpen = true;
    if (!strcmp(screen, "roomnight")) pet.lastSeenEpoch = 1767225600 + 22 * 3600;
    if (!strcmp(screen, "roomfriends")) { roomEdit = true; roomFriends = true; }
    if (!strcmp(screen, "room") || !strcmp(screen, "roomnight")) roomActorsSimulate(!strcmp(screen, "room") ? 9000 : 40000);
    if (!strcmp(screen, "roomedit")) { roomEdit = true; roomSel = 5; }
    if (!strncmp(screen, "roomstack", 9)) {   // fork (2026-12-28): "roomstack": the desk selected, a free spot on it; "roomstackpick": the picker from that spot
      extern bool roomPickStack; extern int8_t roomPickTx, roomPickTy;
      for (int i = 0; i < room().n; i++) if (room().item[i].kind == FURN_GOLD_TROPHY) { roomStore(i); break; }   // the desk's second spot is free
      furnGive(FURN_STONE_BONSAI); furnGive(FURN_GREEN_DESK_LAMP);
      roomEdit = true;
      for (int i = 0; i < room().n; i++) if (room().item[i].kind == FURN_OAK_DESK) roomSel = (int8_t)i;
      if (!strcmp(screen, "roomstackpick")) { roomSel = -1; roomPickStack = true; roomPickTx = 5; roomPickTy = 1; roomPickCat = FC_ORNAMENT; roomPick = true; }
    }
    if (!strncmp(screen, "roombd", 6)) {   // fork (2026-12-29): a themed set's wallpaper, trim and floor alone: roombd<N>
      const uint8_t t = (uint8_t)atoi(screen + 6);
      const uint16_t *pc; roomThemePieces(t, &pc);
      for (uint16_t k = 0; k < FURN_COUNT; k++) if (furnDecor(k) && !furnOwned(k)) furnGive(k);
      for (int i = room().n - 1; i >= 0; i--) roomStore(i);
      roomApply(pc[0]); roomApply(pc[1]); roomApply(pc[2]);
      if (strchr(screen, 'p')) { roomEdit = true; roomPick = true; roomPickCat = FC_WALLPAPER; }   // roombd<N>p: its picker
      if (strchr(screen, 'f')) { roomEdit = true; roomPick = true; roomPickCat = FC_FLOOR; }
    }
    if (!strncmp(screen, "roomdoor", 8)) {   // a wall piece on theme N's wall: roomdoor<N> (N past the last = the starter's)
      const uint8_t t = (uint8_t)atoi(screen + 8);
      const uint16_t *pc; const uint8_t nt = roomThemePieces(t, &pc);
      for (uint16_t k = 0; k < FURN_COUNT; k++) if (furnDecor(k) && !furnOwned(k)) furnGive(k);
      for (int i = room().n - 1; i >= 0; i--) roomStore(i);
      if (nt) { roomApply(pc[0]); roomApply(pc[1]); roomApply(pc[2]); }
      roomPlace(FURN_MOSS_ROUND_DOOR, 3, 0); roomPlace(FURN_MOSS_GARDEN_WINDOW, 6, 0);
    }
    if (!strcmp(screen, "roomwizard")) {   // fork (2026-12-28): the wizard den, furnished
      for (uint16_t k = 0; k < FURN_COUNT; k++) if (furnDecor(k) && !furnOwned(k)) furnGive(k);
      for (int i = room().n - 1; i >= 0; i--) roomStore(i);
      roomApply(FURN_NAVY_STARRY_WALL); roomApply(FURN_WALNUT_RUNE_TRIM); roomApply(FURN_WALNUT_SPELL_FLOOR);
      roomPlace(FURN_WALNUT_STAR_WINDOW, 2, 0); roomPlace(FURN_GOLD_STAR_MOBILE, 5, 0);
      roomPlace(FURN_NAVY_ASTRAL_RUG, 3, 4); roomPlace(FURN_WALNUT_ALCHEMY_TABLE, 4, 2);
      roomPlace(FURN_WALNUT_SCRYING_ORB, 4, 2); roomPlace(FURN_CREAM_CANDLES, 5, 2);
      roomPlace(FURN_IRON_WITCH_CAULDRON, 1, 3); roomPlace(FURN_WALNUT_ALCHEMY_SHELF, 7, 2);
      roomPlace(FURN_PURPLE_WINGBACK_CHAIR, 2, 5); roomPlace(FURN_WALNUT_SPELLBOOK_STAND, 6, 4);
      roomPlace(FURN_COPPER_TELESCOPE, 0, 2);
    }
    if (!strcmp(screen, "roomneon")) {   // fork (2026-12-29): the neon alley, furnished
      for (uint16_t k = 0; k < FURN_COUNT; k++) if (furnDecor(k) && !furnOwned(k)) furnGive(k);
      for (int i = room().n - 1; i >= 0; i--) roomStore(i);
      roomApply(FURN_BASALT_CITY_WALL); roomApply(FURN_IRON_GRID_TRIM); roomApply(FURN_BASALT_WET_STREET);
      roomPlace(FURN_IRON_SKYLINE_WINDOW, 2, 0); roomPlace(FURN_IRON_NEON_SIGN, 5, 0); roomPlace(FURN_IRON_AD_SCREEN, 7, 0);
      roomPlace(FURN_BASALT_NEON_RUG, 3, 4); roomPlace(FURN_STEEL_NOODLE_COUNTER, 4, 2);
      roomPlace(FURN_WHITE_NOODLE_BOWL, 4, 2); roomPlace(FURN_IRON_HOLO_PROJECTOR, 5, 2);
      roomPlace(FURN_STEEL_VENDING_MACHINE, 7, 2); roomPlace(FURN_RED_NOODLE_STOOL, 4, 4);
      roomPlace(FURN_RED_PAPER_LANTERN, 1, 3); roomPlace(FURN_IRON_SERVER_RACK, 0, 2); roomPlace(FURN_STEEL_SCOUT_DRONE, 6, 5);
    }
    if (!strncmp(screen, "roomtheme", 9)) {   // fork: a room furnished from two themes (run it with TP_NODECOR=1 to leave Seaside off the card)
      for (uint16_t k = 0; k < FURN_COUNT; k++) if (furnDecor(k) && !furnOwned(k)) furnGive(k);
      for (int i = room().n - 1; i >= 0; i--) roomStore(i);
      roomApply(FURN_SKY_SEA_SKY); roomApply(FURN_TEAL_SEA_TRIM); roomApply(FURN_SAND_BEACH_FLOOR);
      roomPlace(FURN_RED_BEACH_UMBRELLA, 1, 2); roomPlace(FURN_BLUE_DECK_CHAIR, 3, 2); roomPlace(FURN_RED_LIGHTHOUSE, 6, 1);
      roomPlace(FURN_OAK_DESK, 4, 3); roomPlace(FURN_RED_POTTED_PLANT, 7, 3); roomPlace(FURN_MOSS_ROUND_DOOR, 2, 0);
      if (screen[9] == 'e') roomEdit = true;
    }
    if (!strcmp(screen, "roompick")) { roomEdit = true; roomPick = true; roomPickCat = FC_CHAIR; }
    if (!strcmp(screen, "roompickorn")) { roomEdit = true; roomPick = true; roomPickCat = FC_ORNAMENT; }   // fork: the stackable ones carry a mark
    if (!strncmp(screen, "roomdolls", 9)) { roomEdit = true; roomPick = true; roomPickCat = FC_DOLL; }
    if (!strcmp(screen, "roomdollsnone")) { roomEdit = true; roomPick = true; roomPickCat = FC_DOLL; if (getenv("TP_LANG")) gLang = (Lang)atoi(getenv("TP_LANG")); }
    if (!strcmp(screen, "roomwall")) { roomEdit = true; roomPick = true; roomPickCat = FC_WALLPAPER; }
    if (!strncmp(screen, "roomnew", 7)) {   // fork: the later pieces: metal posters, wall paints, floors
      const int v = screen[7] ? screen[7] - '1' : 0;
      const uint16_t WALL[3] = { FURN_NAVY_PAINT_WALL, FURN_SKY_CLOUD_WALL, FURN_LILAC_HARLEQUIN_WALL };
      const uint16_t FLOOR[3] = { FURN_OAK_CHEVRON_FLOOR, FURN_WHITE_MARBLE_FLOOR, FURN_WALNUT_PARQUET_FLOOR };
      const uint16_t A[3] = { FURN_STEEL_BOLT_METAL_POSTER, FURN_COPPER_ROUND_METAL_SIGN, FURN_SAGE_LEAF_METAL_POSTER };
      const uint16_t B[3] = { FURN_RED_WIDE_METAL_POSTER, FURN_NAVY_WIDE_METAL_POSTER, FURN_RED_WIDE_METAL_POSTER };
      const uint16_t C[3] = { FURN_BLACK_FLAME_METAL_POSTER, FURN_NAVY_WAVE_METAL_POSTER, FURN_TEAL_WAVE_METAL_POSTER };
      for (uint16_t k = 0; k < FURN_COUNT; k++) if (!furnOwned(k)) furnGive(k);
      for (int i = room().n - 1; i >= 0; i--) if (furnLayer(room().item[i].kind) == FL_WALL) roomStore(i);
      roomApply(WALL[v]); roomApply(FLOOR[v]);
      roomPlace(A[v], 2, 0); roomPlace(FURN_PINK_WINDOW, 3, 0); roomPlace(C[v], 4, 0); roomPlace(B[v], 5, 0);
      roomActorsSimulate(6000);
    }
    if (!strncmp(screen, "roomtrim", 8)) {   // fork: wall art on the trim too (roomtrim, roomtrimedit, roomtrimpick)
      for (int i = room().n - 1; i >= 0; i--) if (room().item[i].kind == FURN_OAK_DESK) roomStore(i);   // the desk and what is on it: the trim behind it shows
      furnGive(FURN_RED_CALENDAR); furnGive(FURN_OAK_WALL_SHELF); furnGive(FURN_OAK_MAP); furnGive(FURN_OAK_CLOCK);
      roomPlace(FURN_RED_CALENDAR, 2, ROOM_TRIM_ROW);   // behind the bookshelf: the floor's front row stands in front
      roomPlace(FURN_OAK_WALL_SHELF, 3, ROOM_TRIM_ROW);
      roomPlace(FURN_OAK_MAP, 5, ROOM_TRIM_ROW);
      if (!strcmp(screen, "roomtrimdoor")) {   // the round door, standing on the floor's line
        for (int i = room().n - 1; i >= 0; i--) if (room().item[i].kind == FURN_OAK_MAP) roomStore(i);
        for (int i = room().n - 1; i >= 0; i--) if (room().item[i].kind == FURN_RED_POSTER || room().item[i].kind == FURN_WALNUT_BADGE_CASE) roomStore(i);
        furnGive(FURN_MOSS_ROUND_DOOR); roomPlace(FURN_MOSS_ROUND_DOOR, 5, ROOM_TRIM_ROW);
        roomActorsSimulate(9000);
      }
      if (!strcmp(screen, "roomtrim")) roomActorsSimulate(9000);
      if (!strcmp(screen, "roomtrimedit")) { roomEdit = true; roomSel = (int8_t)(room().n - 2); }
      if (!strcmp(screen, "roomtrimpick")) { extern int8_t roomPickTx, roomPickTy; roomEdit = true; roomPick = true; roomPickCat = FC_WALLART; roomPickTx = 4; roomPickTy = ROOM_TRIM_ROW; }
    }
    if (!strcmp(screen, "roompoke")) {   // fork: the Pokemon world's things
      for (uint16_t k = 0; k < FURN_COUNT; k++) if (!furnOwned(k)) furnGive(k);
      for (int i = room().n - 1; i >= 0; i--) roomStore(i);
      roomApply(FURN_CREAM_STRIPE_WALL); roomApply(FURN_RED_CHECKER_FLOOR); roomApply(FURN_WHITE_BEAD_TRIM);
      roomPlace(FURN_RED_BALL_CLOCK, 2, 0); roomPlace(FURN_OAK_REGION_MAP, 3, 0); roomPlace(FURN_PINK_WINDOW, 5, 0); roomPlace(FURN_WALNUT_BADGE_CASE, 6, 0);
      roomPlace(FURN_WHITE_STORAGE_PC, 1, 1); roomPlace(FURN_RED_HEALING_MACHINE, 3, 1); roomPlace(FURN_BLUE_MART_SHELF, 6, 1);
      roomPlace(FURN_RED_APRICORN_TREE, 7, 1); roomPlace(FURN_BLUE_GREAT_BALL_RUG, 3, 3); roomPlace(FURN_RED_BALL_TABLE, 6, 3);
      roomPlace(FURN_RED_POKEDEX, 6, 3); roomPlace(FURN_STONE_GYM_STATUE, 0, 2); roomPlace(FURN_RED_BICYCLE, 1, 5);
      roomPlace(FURN_BLACK_ULTRA_BALL_CUSHION, 2, 3); roomPlace(FURN_PURPLE_MASTER_BALL_CUSHION, 5, 5); roomPlace(FURN_BLUE_BERRY_PLANT, 7, 4);
      roomPlace(FURN_CREAM_EGG_INCUBATOR, 7, 3); roomPlace(FURN_RED_BALL_LAMP, 4, 5); roomPlace(FURN_RED_MUSHROOM_STOOL, 6, 5);
      roomActorsSimulate(14000);
    }
    if (!strcmp(screen, "roomcozy") || !strcmp(screen, "roomfantasy")) {   // fork: the cozy and the fantasy pieces
      const bool fz = screen[4] == 'f';
      for (uint16_t k = 0; k < FURN_COUNT; k++) if (!furnOwned(k)) furnGive(k);
      for (int i = room().n - 1; i >= 0; i--) roomStore(i);
      if (fz) {
        roomApply(FURN_STONE_CAVE_WALL); roomApply(FURN_STONE_STONE_FLOOR); roomApply(FURN_WALNUT_PLAIN_TRIM);
        roomPlace(FURN_RED_BANNER, 2, 0); roomPlace(FURN_WALNUT_WALL_TORCH, 3, 0); roomPlace(FURN_BLUE_SHIELD, 4, 0);
        roomPlace(FURN_WALNUT_WALL_TORCH, 5, 0); roomPlace(FURN_BLUE_BANNER, 6, 0);
        roomPlace(FURN_WALNUT_POTION_SHELF, 1, 1); roomPlace(FURN_MAROON_THRONE, 4, 1); roomPlace(FURN_PURPLE_CRYSTAL_FLOWER, 7, 1);
        roomPlace(FURN_RED_BIG_RUG, 3, 2); roomPlace(FURN_OAK_ROUND_TABLE, 6, 2); roomPlace(FURN_LILAC_CRYSTAL_BALL, 6, 2);
        roomPlace(FURN_GREEN_CAULDRON, 1, 3); roomPlace(FURN_RED_MUSHROOM_STOOL, 2, 4); roomPlace(FURN_PURPLE_RUNE_PAD, 6, 4);
        roomPlace(FURN_OAK_TREASURE_CHEST, 7, 3); roomPlace(FURN_TEAL_GLOW_MUSHROOMS, 1, 5); roomPlace(FURN_BLUE_MUSHROOM_CUSHION, 4, 5);
        roomPlace(FURN_TEAL_CRYSTAL_FLOWER, 7, 5);
      } else {
        roomApply(FURN_SAGE_PAINT_WALL); roomApply(FURN_PINE_PLANK_FLOOR); roomApply(FURN_WHITE_BEAD_TRIM);
        roomPlace(FURN_PINK_BUNTING, 2, 0); roomPlace(FURN_PINK_WINDOW, 4, 0); roomPlace(FURN_RED_WREATH, 5, 0); roomPlace(FURN_CREAM_HANGING_PLANT, 6, 0);
        roomPlace(FURN_WHITE_MONSTERA, 1, 1); roomPlace(FURN_GREEN_BENCH, 3, 1); roomPlace(FURN_OAK_ORANGE_TREE, 7, 1);
        roomPlace(FURN_GREEN_ROUND_RUG, 3, 3); roomPlace(FURN_OAK_ROCKING_CHAIR, 1, 3); roomPlace(FURN_SAND_WICKER_CHAIR, 6, 3);
        roomPlace(FURN_PEACH_POUF, 2, 5); roomPlace(FURN_GREEN_LEAF_PAD, 5, 5); roomPlace(FURN_NAVY_MOON_PILLOW, 6, 5);
        roomPlace(FURN_SAND_SUNFLOWERS, 7, 4); roomPlace(FURN_RED_TULIPS, 1, 5); roomPlace(FURN_STONE_FERN, 0, 2);
        roomPlace(FURN_WALNUT_LOG_STOOL, 4, 4);
      }
      roomActorsSimulate(14000);
    }
    if (!strcmp(screen, "roompickart")) { for (uint16_t k = 119; k < FURN_COUNT; k++) furnGive(k); roomEdit = true; roomPick = true; roomPickCat = FC_WALLART; roomPickPage = 1; }
    if (!strcmp(screen, "roompickfloor")) { roomEdit = true; roomPick = true; roomPickCat = FC_FLOOR; roomPickPage = 1; }
    if (!strncmp(screen, "roompickfound", 13)) {   // fork: a themed set's wallpaper, not found yet: where it is found
      extern char roomMsg[56]; extern uint64_t roomMsgUntil;
      roomEdit = true; roomPick = true; roomPickCat = FC_WALLPAPER; roomPickPage = (uint8_t)atoi(screen + 13);
      snprintf(roomMsg, sizeof roomMsg, T(S_HOW_FOUND_FMT), T(S_ADV_VOLCANO)); roomMsgUntil = deadlineIn(60000);
    }
    if (!strcmp(screen, "roompickpaper")) { for (uint16_t k = 119; k < FURN_COUNT; k++) furnGive(k); roomEdit = true; roomPick = true; roomPickCat = FC_WALLPAPER; roomPickPage = 1; }
    if (!strcmp(screen, "roomstart")) {   // a new player's room
      for (int i = room().n - 1; i >= 0; i--) roomStore(i);
      roomClearAll(); roomCheckRewards();
    }
  }
  else if (!strcmp(screen, "buffs") || !strcmp(screen, "buffinfo")) {   // fork: the care badges
    pet.buffLum = 90; pet.buffOran = 30; pet.careFlags |= CF_GUARD | CF_SWEET;
    pet.newMedal = 0;   // no MEDAL! banner over the badges
    pet.streak = 8;
    if (!strcmp(screen, "buffinfo")) { extern uint64_t buffInfoUntil; buffInfoUntil = deadlineIn(60000); }
  }
  else if (!strcmp(screen, "bagheld")) {   // fork: the HELD ITEMS section of the party stop
    bag.add(IT_LEFTOVERS, 1); bag.add(IT_SITRUSBERRY, 2);
    pet.held = IT_QUICKCLAW;
    PartyMon m; m.dex = 6; m.level = 40; m.setHeld(IT_FOCUSSASH); party.replaceAt(0, m);
    PartyMon m2; m2.dex = 25; m2.level = 22; party.replaceAt(1, m2);
    extern bool heldOpen; heldOpen = true;   // the party stop's second section
  }
  else if (!strcmp(screen, "progress")){cardOpen = true; cardPage = 3; }   // the last of CARD_PAGES
  // fork: asleep it does not grow, so the card says so instead of a countdown
  // ("de": the longest translation)
  else if (!strncmp(screen, "progressasleep", 14)) {
    cardOpen = true; cardPage = 3; pet.sleeping = true;
    if (!strcmp(screen + 14, "de")) gLang = LANG_DE;
  }
  else if (!strcmp(screen, "gallery")) {
    // The grid is static and guarded by galleryDirty, so setting galleryOpen
    // alone leaves the screenshot black -- the real UI sets both.
    galleryOpen = true;
    galleryDirty = true;
    for (int d = 1; d <= 200; d++) pet.dbgHatchAs(d, false);
  }
  else if (!strncmp(screen, "gallerydex", 10)) {   // fork (2026-12-29): the detail view of one creature: gallerydex<N>
    extern int16_t galleryDetail; extern bool galleryDirty;
    extern PmdMon galleryPmd;
    const int16_t d = (int16_t)atoi(screen + 10);
    for (int k = 1; k <= 400; k++) pet.dbgHatchAs(k, false);
    galleryOpen = true; galleryDirty = true; galleryDetail = d; galleryPmd.load(d, false);
  }
  else if (!strcmp(screen, "gallery2")) {   // the second region
    galleryOpen = true;
    galleryDirty = true;
    galleryRegion = 1;
    for (int d = 1; d <= 200; d++) pet.dbgHatchAs(d, false);
  }
  else if (!strcmp(screen, "settings")) {
    extern uint8_t clockPage;
    clockOpen = true; clockPage = 0;
  }
  else if (!strcmp(screen, "clock")) {
    extern uint8_t clockPage;
    clockOpen = true; clockPage = 1;
  }
  else if (!strcmp(screen, "game")) {
    extern uint8_t clockPage;
    clockOpen = true; clockPage = 2; levelSpeedSet(20); farewellLevelSet(60);
  }
  // fork (2026-12-29): Settings > DATE (a blank board's clock: 12 January 2026), and after a sync
  else if (!strcmp(screen, "dateset") || !strcmp(screen, "datesync") || !strcmp(screen, "datenowifi")) {
    extern uint8_t clockPage; extern bool gDateSynced; extern int16_t gTzMin; extern bool gTzSet;
    void nuHostTime(uint32_t); void dateNetTick(); void openClock(); void nuTimeSync();
    pet.setClock(1768240502UL);   // Mon 12 Jan 2026 17:55 UTC
    openClock(); clockPage = 6;
    if (strcmp(screen, "datenowifi")) nuSetCreds("HomeNet", "x");
    if (!strcmp(screen, "datesync")) { gTzMin = -480; gTzSet = true; nuHostTime(1798574901UL + 8 * 3600UL); nuTimeSync(); dateNetTick(); openClock(); clockPage = 6; gDateSynced = true; }
  }
  else if (!strcmp(screen, "settheme")) { extern uint8_t clockPage; clockOpen = true; clockPage = 3; }
  // fork: Settings > CLOCK, and the time page in 12 h
  else if (!strcmp(screen, "clockset") || !strcmp(screen, "clockset12")) {
    extern uint8_t clockPage; void clock24Set(bool);
    clock24Set(strcmp(screen, "clockset12") != 0);
    clockOpen = true; clockPage = 4;
  }
  // fork: Settings > UPDATES in each state, and the Wi-Fi keyboard (run with TP_NET_SSID=HomeNet for a name set)
  else if (!strncmp(screen, "updates", 7) || !strncmp(screen, "wifikb", 6)) {
    extern uint8_t clockPage, kbPage; extern uint8_t kbTarget; extern char textBuf[64]; extern uint8_t textLen;
    void nuHostSet(NuState, NuError, uint32_t, uint32_t, const char *, uint32_t, bool);
    void openWifiEntry();
    clockOpen = true; clockPage = 5;
    const char *w = screen + 7;
    if (!strncmp(screen, "wifikb", 6)) {
      openWifiEntry();
      if (!strcmp(screen, "wifikb2")) { kbTarget = 3; kbPage = 2; strcpy(textBuf, "Tr0ub4dor&3-long-pass"); textLen = strlen(textBuf); }
      else if (!strcmp(screen, "wifikb")) { strcpy(textBuf, "HomeNet"); textLen = 7; }
    }
    else if (!strcmp(w, "_pick") || !strcmp(w, "_picking") || !strcmp(w, "_pick2") || !strcmp(w, "_none")) {   // the networks in range
      extern uint8_t updPickPage; void openWifiPicker(); void nuHostScan(int);
      nuHostScan(!strcmp(w, "_picking") ? NU_SCAN_RUNNING : !strcmp(w, "_none") ? 0 : 6);
      openWifiPicker();
      if (!strcmp(w, "_pick2")) updPickPage = 1;
    }
    else if (!strcmp(w, "_avail"))  nuHostSet(NU_AVAILABLE, NUE_NONE, 0, 0, "5.3.0", 2455536, false);
    else if (!strcmp(w, "_busy"))   nuHostSet(NU_CONNECTING, NUE_NONE, 0, 0, "", 0, true);
    else if (!strcmp(w, "_down"))   nuHostSet(NU_DOWNLOADING, NUE_NONE, 1400000, 2455536, "5.3.0", 2455536, true);
    else if (!strcmp(w, "_done"))   nuHostSet(NU_DONE, NUE_NONE, 2455536, 2455536, "5.3.0", 2455536, false);
    else if (!strcmp(w, "_packs"))  nuHostSet(NU_PACKS_AVAILABLE, NUE_NONE, 0, 0, "", 0, false);
    else if (!strcmp(w, "_packsdone")) nuHostSet(NU_PACKS_DONE, NUE_NONE, 0, 0, "", 0, false);
    else if (!strcmp(w, "_uptodate")) nuHostSet(NU_UP_TO_DATE, NUE_NONE, 0, 0, "", 0, false);
    else if (!strcmp(w, "_err"))    nuHostSet(NU_ERROR, NUE_BAD_SIG, 0, 0, "", 0, false);
    else if (!strcmp(w, "_pass"))   nuHostSet(NU_ERROR, NUE_BAD_PASS, 0, 0, "", 0, false);
  }
  else if (!strcmp(screen, "clock12")) {
    extern uint8_t clockPage; void openClock(); void clock24Set(bool);
    clock24Set(false); openClock(); clockPage = 1;
  }
  // fork: the standby clock: plugged in (the emulator always is) and untouched
  // for two minutes. TP_EPOCH=<unix s> sets the time shown.
  else if (!strncmp(screen, "standby", 7)) {
    extern uint32_t lastInteract; void clock24Set(bool);
    clock24Set(strcmp(screen, "standby12") != 0 && strcmp(screen, "standbynight") != 0);
    void standbyFaceSet(uint8_t); void standbyInkSet(uint8_t);   // TP_FACE / TP_INK: which face, which ink
    if (getenv("TP_FACE")) standbyFaceSet((uint8_t)atoi(getenv("TP_FACE")));
    if (getenv("TP_INK")) standbyInkSet((uint8_t)atoi(getenv("TP_INK")));
    if (getenv("TP_EPOCH")) pet.lastSeenEpoch = (uint32_t)strtoul(getenv("TP_EPOCH"), nullptr, 10);
    if (!strcmp(screen, "standbynight")) { pet.lastSeenEpoch = 1767225600 + 23 * 3600 + 47 * 60; pet.sleeping = true; }
    if (!strcmp(screen, "standbyegg")) pet.newEgg();
    lastInteract = millis() - 120000;
  }
  // fork: the face picker over Settings > CLOCK
  else if (!strcmp(screen, "facepick")) {
    extern uint8_t clockPage; extern bool faceEdit;
    if (getenv("TP_EPOCH")) pet.lastSeenEpoch = (uint32_t)strtoul(getenv("TP_EPOCH"), nullptr, 10);
    clockOpen = true; clockPage = 4; faceEdit = true;
    void standbyFaceSet(uint8_t); void standbyInkSet(uint8_t);
    if (getenv("TP_FACE")) standbyFaceSet((uint8_t)atoi(getenv("TP_FACE")));
    if (getenv("TP_INK")) standbyInkSet((uint8_t)atoi(getenv("TP_INK")));
  }
  else if (!strcmp(screen, "menu"))    menuOpen = true;
  else if (!strcmp(screen, "jukebox")) {
    pet.tunes = (uint16_t)((1u << TUNE_COUNT) - 1) & ~(1u << TUNE_ROUTE1) & ~(1u << TUNE_WILD);
    openJukebox();
    audioPlayTrack(TUNE_PALLET);
  }
  else if (!strcmp(screen, "jukebox2")) {
    pet.tunes = (uint16_t)((1u << TUNE_COUNT) - 1) & ~(1u << TUNE_WILD);
    openJukebox();
    jukePage = 1;
  }
  else if (!strcmp(screen, "dance")) {
    audioPlayTrack(TUNE_PALLET);
    pet.musicOn = true;
  }
  else if (!strcmp(screen, "steps")) {
    stepCounterSet(true);
    pet.setStepsToday(4321);
  }
  else if (!strcmp(screen, "stepsoff")) {
    stepCounterSet(false);
    pet.setStepsToday(4321);
  }
  else if (!strcmp(screen, "train"))   trainOpen = true;
  else if (!strncmp(screen, "train", 5) && screen[5] >= '2' && screen[5] <= '3' && !screen[6]) {
    extern uint8_t trainPage;          // fork: train2 and train3 are the later pages
    trainOpen = true; trainPage = (uint8_t)(screen[5] - '1');
  }
  else if (!strcmp(screen, "moves"))   { cardOpen = true; cardPage = 2; }
  else if (!strcmp(screen, "movepick")) {
    if (lvl <= 1) pet.ageMinutes = 49UL * MINUTES_PER_LEVEL;
    while (pet.hasLearnOffer()) pet.declineLearn();
    movePickOpen = true;
  }
  else if (!strcmp(screen, "evopick")) {
    pet.dbgHatchAs(133, false);
    pet.ageMinutes = 40UL * MINUTES_PER_LEVEL;
    pet.fullness = pet.joy = pet.energy = pet.hygiene = 100;
    evoPickOpen = true;
  }
  else if (!strcmp(screen, "battle2")) { startBattle(9, 50); }
  else if (!strncmp(screen, "battlesz", 8)) {   // fork (2026-12-29): the battle with --dex as you and <N> as the foe; a: both mid-lunge (attack frames)
    const bool atk = screen[8] == 'a';
    startBattle((int16_t)atoi(screen + (atk ? 9 : 8)), 50);
    if (atk) { btlLungeUntil[0] = deadlineIn(130); btlLungeUntil[1] = deadlineIn(130); }
  }
  else if (!strcmp(screen, "wild")) { startWildBattle(currentExploreRegion(), false); }
  else if (!strcmp(screen, "wildshiny")) {               // both name-plate marks: a shiny you already own
    startWildBattle(currentExploreRegion(), false);
    pet.noteCaught(btlFoe.dex, false);
    btlFoe.shiny = true; btlYou.shiny = true; btlMsgCount = 0;
  }
  else if (!strcmp(screen, "btlmenu")) { startTrainerBattle(3, false); }
  else if (!strcmp(screen, "btlswitch")) { startTrainerBattle(3, false); btlMenu = 2; }
  else if (!strcmp(screen, "btlmoves")) { startTrainerBattle(3, false); btlMenu = 1; }
  else if (!strcmp(screen, "btlbag")) {                   // the battle bag, with its pictures
    bag.add(IT_GREATBALL, 3); bag.add(IT_SUPERPOTION, 2); bag.add(IT_FULLHEAL, 1);
    startWildBattle(currentExploreRegion(), false); btlMenu = 3; btlMsgCount = 0;
  }
  else if (!strcmp(screen, "feed")) { feedMenuUntil = deadlineIn(60000); }
  else if (!strcmp(screen, "advforest")) { advOpen = true; advPickSite = 1; advPickDur = 2; }
  else if (!strcmp(screen, "advcoast") || !strcmp(screen, "advsnow")) { advOpen = true; advPickSite = screen[3] == 'c' ? 0 : 4; advPickDur = 1; }
  else if (!strcmp(screen, "advvolcanoset") || !strcmp(screen, "advmountainset")) {   // fork: a set part found, a set whole
    const bool whole = screen[3] == 'm';
    const uint8_t s = whole ? 3 : 2;
    const uint16_t *t; const uint8_t tn = roomTripTheme(s, &t);
    for (uint8_t i = 0; i < (whole ? tn : 5); i++) furnGive(t[i]);
    advOpen = true; advPickSite = s; advPickDur = 1;
  }
  else if (!strcmp(screen, "battleanim")) {
    startBattle(9, 50);
    btlFoe.hp = btlFoe.maxHp / 3;      // bar mid-drain
    btlLungeUntil[0] = deadlineIn(130); // you mid-lunge
    btlHitUntil[1] = deadlineIn(300);  // foe flinching
  }
  else if (!strncmp(screen, "eat", 3) && screen[3] >= '0' && screen[3] <= '3') {   // eatN_MS: item N, MS in
    onTap(92, 352);                               // open the picker...
    onTap(101 + (screen[3] - '0') * 66 + 30, 268); // ...and pick the item (FEED_MENU_Y=236..300)
    usleep((screen[4] == '_' ? atoi(screen + 5) : 0) * 1000);
  }
  else if (!strcmp(screen, "explore")) exploreOpen = true;
  else if (!strcmp(screen, "exploretired")) {   // fork: too tired, and the toast
    extern uint64_t exploreMsgUntil;
    exploreOpen = true; pet.energy = 2; exploreMsgUntil = deadlineIn(60000);
  }
  // fork: a level-40 trainer in Kanto on HARD with half the dex caught, so the
  // grass hint shows both the colour (caught) and shadow (not yet) cases
  else if (!strcmp(screen, "explore2")) {
    extern bool exploreHard; extern uint8_t exploreRegion;
    pet.ageMinutes = 39UL * MINUTES_PER_LEVEL;
    for (int16_t d = 1; d <= 151; d += 2) pet.noteCaught(d, false);
    exploreHard = true; exploreRegion = 0; exploreOpen = true;
  }
  // Adventure: the plan page, a trip under way (walked part of the bonus),
  // the pet back with its chest, and the journal.
  else if (!strcmp(screen, "adventure")) { advOpen = true; advPickSite = 2; advPickDur = 1; }
  else if (!strcmp(screen, "advtrip") || !strcmp(screen, "advready")) {
    pet.energy = 90;
    pet.advStart(ADV_SITE_COAST, 30, advNow(), 1234, 77, 0x2468ACEu);
    if (!strcmp(screen, "advready")) { pet.advEnd = advNow() - 1; pet.advSteps = 500; }
    else { pet.advEnd = advNow() + 14 * 60 + 58; pet.advSteps = 180; }
    advOpen = true;
  }
  else if (!strcmp(screen, "advgot") || !strcmp(screen, "advgotfurn")) {   // the chest opened: a find, two extras, the walk bonus (and a piece for the room)
    pet.energy = 90;
    pet.advStart(ADV_SITE_FOREST, 60, advNow(), 1234, 77, 0x2468ACEu);
    pet.advExtra[0] = IT_ULTRABALL; pet.advExtra[1] = IT_JUDGELENS;
    pet.advEnd = advNow() - 1; pet.advSteps = 1000;
    advGotBonus = true;
    advGotN = pet.advClaim(advNow(), advGot);
    advGotUntil = deadlineIn(60000);
    advOpen = true;
    if (!strcmp(screen, "advgotfurn")) {
      extern uint16_t advGotFurn;
      advGotFurn = roomTripPiece(ADV_SITE_FOREST, 3);
      furnGive(advGotFurn);
    }
  }
  else if (!strcmp(screen, "advjournal")) {
    pet.setStepsToday(3120); pet.advTrips = 4; advOpen = true; advPage = 1;
  }
  else if (!strcmp(screen, "advmain")) {   // the main screen while it is away
    pet.energy = 90;
    pet.advStart(ADV_SITE_VOLCANO, 60, advNow(), 9, 9, 0x2468ACEu);
  }
  else if (!strcmp(screen, "gyms")) { gymOpen = true; }
  else if (!strcmp(screen, "gympick")) { gymOpen = true; gymPick = true; }
  else if (!strncmp(screen, "avatarpick", 10)) {   // fork: the avatar grid; avatarpick5 = page 5 (index 80 on)
    extern bool avatarPickOpen; extern uint8_t avatarPickPage;
    playerOpen = true; avatarPickOpen = true;
    avatarPickPage = (uint8_t)atoi(screen + 10);
    if (avatarPickPage) pet.avatar = (uint8_t)(avatarPickPage * 16 + 2);
  }
  else if (!strcmp(screen, "gympick3")) {   // fork: half a ladder won, in Hoenn
    extern uint8_t gymRegion;
    gymOpen = true; gymPick = true; gymRegion = 2;
    for (int i = 0; i < 5; i++) pet.winBadge(2, (uint8_t)i, false);
  }
  else if (!strcmp(screen, "gympickall")) {   // fork: every trainer beaten
    extern uint8_t gymRegion;
    gymOpen = true; gymPick = true; gymRegion = 1;
    for (int i = 0; i < 13; i++) pet.winBadge(1, (uint8_t)i, false);
  }
  else if (!strcmp(screen, "dexpick")) {
    for (int d = 1; d <= 200; d++) pet.dbgHatchAs(d, false);
    galleryOpen = true; galleryPick = true;
  }
  else if (!strcmp(screen, "gymsj")) { gymOpen = true; gymRegion = 1; }
  else if (!strcmp(screen, "gymsh")) { gymOpen = true; gymRegion = 2; }
  else if (!strcmp(screen, "lan")) { lanOpen = true; lan.state = LINK_OFF; }
  else if (!strcmp(screen, "lanpick")) {
    static const int f[]={9,25,143,94,131,3};
    for(int i=0;i<6;i++){ PartyMon m; m.dex=f[i]; m.level=40+i*5;
      m.ivAtk=m.ivDef=m.ivSpe=m.ivHp=25; party.replaceAt(i,m); }
    lanWantHost = true;
    pickTrainer = PICK_LAN; pickHard = false; pickPage = 0;
    pickDefault(squadCap(PICK_LAN, false));
    pickOpen = true;
  }
  else if (!strcmp(screen, "lanlost")) { lanOpen = true; lan.begin(true,"D"); lan.state = LINK_LOST; }
  else if (!strcmp(screen, "lanready") || !strcmp(screen, "lanbattle") ||
           !strcmp(screen, "landone") || !strcmp(screen, "lanwait")) {
    // No radio here, so the pairing is faked at the point the radio would have
    // finished it: both squads present, state READY. Everything past this --
    // layout, the battle screen, the guest's restrictions -- is the real code.
    pet.renameTrainer("DYLAN");
    lan.begin(true, "DYLAN");
    snprintf(lan.peerName, sizeof(lan.peerName), "%s", "MISTY");
    static const int mineDex[] = {9, 25, 143}, theirDex[] = {6, 65, 131};
    for (int i = 0; i < 3; i++) {
      Pet t; t.dbgHatchAs(mineDex[i], false);
      t.ivAtk = t.ivDef = t.ivSpe = t.ivHp = 25;
      t.ageMinutes = 49UL * MINUTES_PER_LEVEL; t.relearnFromLevel();
      PartyMon m; m.dex = mineDex[i]; m.level = 50;
      m.ivAtk = m.ivDef = m.ivSpe = m.ivHp = 25;
      for (int k = 0; k < MOVE_SLOTS; k++) m.moves[k] = t.moves[k];
      party.replaceAt(i, m);
      Combatant mc; combatantFromParty(mc, m);
      LinkMon mine; linkMonFrom(mine, mc); lan.addMon(mine);

      Pet u; u.dbgHatchAs(theirDex[i], false);
      u.ivAtk = u.ivDef = u.ivSpe = u.ivHp = 25;
      u.ageMinutes = 49UL * MINUTES_PER_LEVEL; u.relearnFromLevel();
      Combatant c; combatantFromPet(c, u);
      LinkMon lm; linkMonFrom(lm, c);
      lan.theirs[i] = lm;
    }
    lan.theirsN = 3;
    lan.state = LINK_READY;
    if (!strcmp(screen, "lanbattle")) { startLinkBattle(); }
    else if (!strcmp(screen, "landone")) { lan.state = LINK_DONE; lan.youWon = true; lanOpen = true; }
    else if (!strcmp(screen, "lanwait")) {
      startLinkBattle();
      btlMyAct = LINK_ACT_MOVE(0);      // tapped, rival has not chosen yet
    }
    else lanOpen = true;
  }
  else if (!strcmp(screen, "box")) {
    static const int f[]={9,25,143,94,131,3};
    for(int i=0;i<6;i++){ PartyMon m; m.dex=f[i]; m.level=40+i*5;
      m.ivAtk=m.ivDef=m.ivSpe=m.ivHp=25; party.replaceAt(i,m); }
    static const int b[]={6,65,68,143,12,131,94,25};
    for(int i=0;i<8;i++){ PartyMon m; m.dex=b[i]; m.level=30+i*4;
      m.ivAtk=m.ivDef=m.ivSpe=m.ivHp=20; m.shiny=(i==3);
      party.box[i]=m; }
    party.boxSave();
    partyOpen=true; boxOpen=true; boxSwapFrom=1;
  }
  else if (!strcmp(screen, "win")) {
    extern ItemKey btlWinItem;
    startTrainerBattle(2, true);
    btlNewBadge = true; btlWinUntil = deadlineIn(60000); pet.badgesHard = 0x07;
    btlTrainGain = 8; btlTrainWhich = 2; btlWinItem = IT_ULTRABALL;
  }
  else if (!strcmp(screen, "pmon")) {
    Pet t; t.dbgHatchAs(131,false); t.ivAtk=t.ivDef=t.ivSpe=t.ivHp=27;
    t.ageMinutes=53UL*MINUTES_PER_LEVEL; t.relearnFromLevel();
    PartyMon m; m.dex=131; m.level=54; m.shiny=1;
    m.ivAtk=m.ivDef=m.ivSpe=m.ivHp=27; m.trAtk=m.trDef=m.trSpe=40;
    for(int k=0;k<MOVE_SLOTS;k++) m.moves[k]=t.moves[k];
    snprintf(m.nick,sizeof(m.nick),"NESSIE");
    party.replaceAt(0,m);
    partyOpen = true; partyDetail = 1;
  }
  else if (!strcmp(screen, "pick")) {
    static const int fill[]={9,25,143,94,131,3};
    static const int fill6[]={9,25,143,94,131,3};
    for(int i=0;i<6;i++){ PartyMon m; m.dex=fill6[i]; m.level=40+i*6;
      m.ivAtk=m.ivDef=m.ivSpe=m.ivHp=25; party.replaceAt(i,m); }
    pickTrainer = 7; pickHard = false; pickPage = 0;
    pickDefault(6); pickOpen = true;
  }
  else if (!strcmp(screen, "gymshard")) { gymOpen = true; gymHard = true; pet.badgesHard = 0x03; }
  else if (!strcmp(screen, "speed")) { startSpeedGame(); }
  else if (!strcmp(screen, "ball")) { startGame(); }     // ball rally (DEF)
  else if (!strcmp(screen, "bag")) { startSack(); }      // training bag (ATK)
  // the fork's four; pass --ms to see them mid-game rather than on frame one
  else if (!strcmp(screen, "tilt")) {                     // a finger held up-right steers
    startTiltGame(); gGameTouch = true; gGameTX = 330; gGameTY = 170;
  }
  else if (!strcmp(screen, "rhythm")) { startRhythmGame(); }
  else if (!strcmp(screen, "memory")) { startMemoryGame(); }
  else if (!strcmp(screen, "brace")) {                    // braced, finger held mid-screen
    startBraceGame(); gGameTouch = true; gGameTX = 233; gGameTY = 300;
  }
  else if (!strncmp(screen, "bagpage", 7) || !strncmp(screen, "baginfo", 7)) {   // the bag page, a full one
    const ItemKey all[] = { IT_POKEBALL, IT_GREATBALL, IT_ULTRABALL, IT_MASTERBALL, IT_POTION, IT_SUPERPOTION,
                            IT_FULLHEAL, IT_PROTEIN, IT_IRON, IT_SWEETAPPLE, IT_ORANBERRY, IT_LUMBERRY,
                            IT_SWEETHEART, IT_SOAP, IT_SPONGE, IT_JUDGELENS, IT_COMFORTBELL };
    for (ItemKey k : all) bag.add(k, (uint8_t)(1 + (k * 7) % 12));
    bagOpen = true;
    const char *w = screen + 7;   // bagpage2 = page 2; baginfo<key> = that item's card
    if (!strncmp(screen, "bagpage", 7) && *w) bagPage = (uint8_t)(atoi(w) - 1);
    if (!strncmp(screen, "baginfo", 7)) bagInfo = (ItemKey)(*w ? atoi(w) : IT_GREATBALL);
    if (getenv("TP_JUDGED")) pet.judged = true;   // fork: the card as a judged creature sees it
    if (getenv("TP_CAREFAV")) { pet.careFavKnown = true; pet.berryKnown = true; }
  }
  else if (!strcmp(screen, "sumo")) { startSumoGame(); }
  else if (!strncmp(screen, "fish", 4) && (!screen[4] || (screen[4] >= '0' && screen[4] <= '5'))) {
    void fishDbgShow(uint8_t which);   // fork: fish, fish1 .. fish5
    fishDbgShow(screen[4] ? (uint8_t)(screen[4] - '0') : 0);
  }
  else if (!strcmp(screen, "sumotired")) {                // you ran dry, a little ahead; it pushes on
    startSumoGame(); sumoPhase = 1; sumoPhaseAt = millis() - 5000; sumoFoeBegin(sumoAI, millis(), 7);
    sumoP = 0.25f; sumoYou.stam = 3; sumoYou.tired = true; sumoFoe.stam = sumoFoe.stamMax * 0.6f;
  }
  else if (!strcmp(screen, "sumobrace")) {                // you brace; it is spent and panting
    startSumoGame(); sumoPhase = 1; sumoPhaseAt = millis() - 8000; sumoFoeBegin(sumoAI, millis(), 7);
    sumoP = -0.2f; sumoYou.stam = sumoYou.stamMax * 0.7f; sumoFoe.stam = 2; sumoFoe.tired = true;
    gGameTouch = true; gGameTX = 233; gGameTY = 300; sumoDownAt = millis() - 1000;
  }
  else if (!strcmp(screen, "strike")) { startStrikeGame(); }
  else if (!strcmp(screen, "catch")) {                    // running toward a finger on the left
    startCatchGame(); gGameTouch = true; gGameTX = 150; gGameTY = 380;
  }
  else if (!strcmp(screen, "balance")) { startBalanceGame(); }
  else if (!strcmp(screen, "avatars")) {
    pet.renameTrainer("DYLAN");
    playerOpen = true;
    gShowAllAvatars = true;
  }
  else if (!strcmp(screen, "player_unnamed")) { pet.badges = 0x0F; pet.streak = 2; playerOpen = true; }   // fork: no name yet
  else if (!strcmp(screen, "player_name")) {   // fork: the name keyboard, as the first-run prompt shows it
    extern void openKeyboardFor(uint8_t); extern char nameBuf[]; extern uint8_t nameLen;
    openKeyboardFor(1);   // KB_TRAINER
    strcpy(nameBuf, "RYAN"); nameLen = 4;
  }
  else if (!strcmp(screen, "player")) { pet.renameTrainer("DYLAN"); pet.badges = 0xBF; pet.badgesHard = 0x0A; pet.streak = 5; playerOpen = true; }
  else if (!strcmp(screen, "player2")) {
    pet.renameTrainer("DYLAN");
    pet.badgesX[0] = 0x3F; pet.badgesHardX[0] = 0x05;   // Johto
    playerOpen = true; playerPage = 1;
  }
  else if (!strcmp(screen, "gymfight")) { startTrainerBattle(0, false); }
  else if (!strcmp(screen, "learn")) {
    // fill the four slots, then cross a gate so the offer has to be answered
    pet.relearnFromLevel();
    pet.lastLearnLevel = 0;
    pet.checkLearnGates();
  }
  else if (!strcmp(screen, "party") || !strcmp(screen, "partyfull")) {
    partyOpen = true;
    static const int fill[] = { 6, 25, 149, 94, 143, 131 };
    static const char *nk[] = { "EMBER", "SPARK", "", "SPOOK", "", "" };
    int n = !strcmp(screen, "partyfull") ? PARTY_STORED : 3;
    for (int i = 0; i < n; i++) {
      PartyMon m;
      m.dex = fill[i]; m.level = 40 + i * 7; m.shiny = (i == 2);
      m.ivAtk = m.ivDef = m.ivSpe = m.ivHp = 25;
      snprintf(m.nick, sizeof(m.nick), "%s", nk[i]);
      party.replaceAt(i, m);
    }
    if (!strcmp(screen, "partyfull")) partyPick = true;
  }
  else if (!strcmp(screen, "carebuffs")) {   // fork: every care effect running, and the guard
    pet.buffOran = pet.buffLum = pet.buffSoap = 90; pet.careFlags = CF_SWEET | CF_GUARD;
  }
  else if (!strcmp(screen, "advlunch")) {    // fork: the plan page with a packed lunch and a Sponge
    pet.lunchMin = 20; pet.spongeMin = 20; advOpen = true; advPickSite = 1; advPickDur = 2;
  }
  else if (!strcmp(screen, "carefood") || !strcmp(screen, "carewash")) {   // fork: FOOD / BATH held
    bag.add(IT_SWEETAPPLE, 2); bag.add(IT_ORANBERRY, 5); bag.add(IT_SWEETHEART, 1); bag.add(IT_SOAP, 3);
    careMenuKind = strcmp(screen, "carefood") ? 2 : 1;
    careMenuUntil = deadlineIn(60000);
  }
  else if (strcmp(screen, "main") && strcmp(screen, "region") &&
           strcmp(screen, "starter") && strcmp(screen, "starterj") && strcmp(screen, "egg")) {
    fprintf(stderr, "unknown screenshot: %s\n", screen);
    return 1;
  }
  render();
  for (uint32_t t0 = millis(); g_shotMs > 0 && millis() - t0 < (uint32_t)g_shotMs;) {
    SDL_Delay(40);
    render();
  }
  writePPM(out);
  return 0;
}

int main(int argc, char **argv) {
  int scale = 2;
  g_argv = argv;
  const char *save = "tamapoke.nvs";
  const char *shot = nullptr, *shotOut = "shot.ppm";
  const char *wav = nullptr, *demo = nullptr;
  int shotLvl = 0, shotIv = -1, shotDex = 6;
  for (int i = 1; i < argc; i++) {
    if (!strcmp(argv[i], "--scale") && i + 1 < argc) scale = atoi(argv[++i]);
    else if (!strcmp(argv[i], "--fast") && i + 1 < argc) emuSetTimeScale(atoi(argv[++i]));
    else if (!strcmp(argv[i], "--save") && i + 1 < argc) save = argv[++i];
    else if (!strcmp(argv[i], "--wav") && i + 1 < argc) wav = argv[++i];
    else if (!strcmp(argv[i], "--demo") && i + 1 < argc) demo = argv[++i];
    else if (!strcmp(argv[i], "--shot") && i + 1 < argc) shot = argv[++i];
    else if (!strcmp(argv[i], "--out") && i + 1 < argc) shotOut = argv[++i];
    else if (!strcmp(argv[i], "--ms") && i + 1 < argc) g_shotMs = atoi(argv[++i]);
    else if (!strcmp(argv[i], "--lvl") && i + 1 < argc) shotLvl = atoi(argv[++i]);
    else if (!strcmp(argv[i], "--iv") && i + 1 < argc) shotIv = atoi(argv[++i]);
    else if (!strcmp(argv[i], "--dex") && i + 1 < argc) shotDex = atoi(argv[++i]);
    else if (!strcmp(argv[i], "--biome") && i + 1 < argc) { extern int8_t gBiomeOverride; gBiomeOverride = (int8_t)atoi(argv[++i]); }
    else if (!strcmp(argv[i], "--sprites") && i + 1 < argc) emuSetSpriteDir(argv[++i]);
    else if (!strcmp(argv[i], "--wipe")) { remove(save); }
  }
  // This is the emulator, so the emulator-only console commands are available.
  // Set HERE and nowhere else -- the firmware compiles them and leaves the flag
  // false, which is what keeps both builds compiling the same sources.
  gEmuDebug = true;
  // Audio preview: no SDL, no board -- just a file you can listen to.
  if (wav) return wavMain(wav, demo);
  if (shot) return shotMode(shot, shotOut, shotLvl, shotIv, shotDex);   // headless: no SDL at all
  g_crashFile = std::string(save) + ".crash";
  crashRestore();     // a simulated panic left its breadcrumb here
  nvsLoad(save);

  if (SDL_Init(SDL_INIT_VIDEO) != 0) { fprintf(stderr, "SDL: %s\n", SDL_GetError()); return 1; }
  SDL_Window *win = SDL_CreateWindow("TamaPoke (emulator)", SDL_WINDOWPOS_CENTERED,
                                     SDL_WINDOWPOS_CENTERED, PANEL * scale, PANEL * scale,
                                     SDL_WINDOW_ALLOW_HIGHDPI);
  SDL_Renderer *ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
  SDL_Texture *tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGB888,
                                       SDL_TEXTUREACCESS_STREAMING, PANEL, PANEL);

  printf("TamaPoke emulator — click to touch, drag to swipe, hold 3s to release.\n");
  printf("Type serial commands here (STATS, IV 31 31 31 31, EGG 150 1, LVL 73, WIPE...)\n");
  printf("Time scale x%u (suspended while you touch). Ctrl-C or close the window to quit.\n\n",
         emuTimeScale());

  setup();

  bool run = true;
  std::vector<uint32_t> px(PANEL * PANEL);
  while (run) {
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
      if (e.type == SDL_QUIT) run = false;
      // Every mouse event pulses the touch INT, the way the CST9217 does on the
      // board. The sketch ignores the panel entirely until that fires.
      else if (e.type == SDL_MOUSEBUTTONDOWN) {
        g_touchX = e.button.x / scale; g_touchY = e.button.y / scale; g_touchDown = true;
        emuFireInterrupt();
      } else if (e.type == SDL_MOUSEBUTTONUP) {
        g_touchDown = false;
        emuFireInterrupt();
      } else if (e.type == SDL_MOUSEMOTION && g_touchDown) {
        g_touchX = e.motion.x / scale; g_touchY = e.motion.y / scale;
        emuFireInterrupt();
      } else if (e.type == SDL_KEYDOWN && e.key.keysym.sym == SDLK_ESCAPE) run = false;
    }
    pumpStdin();
    loop();

    if (gfx && gfx->frameReady) {
      gfx->frameReady = false;
      const uint16_t *fb = gfx->buffer();
      for (int y = 0; y < PANEL; y++)
        for (int x = 0; x < PANEL; x++) {
          uint16_t c = fb[y * PANEL + x];
          uint32_t r = ((c >> 11) & 31) * 255 / 31;
          uint32_t g = ((c >> 5) & 63) * 255 / 63;
          uint32_t b = (c & 31) * 255 / 31;
          // dim what falls outside the round panel: those pixels exist in the
          // framebuffer but are not visible on the real hardware
          int dx = x - 233, dy = y - 233;
          if (dx * dx + dy * dy > 233 * 233) { r /= 4; g /= 4; b /= 4; }
          px[y * PANEL + x] = (r << 16) | (g << 8) | b;
        }
      SDL_UpdateTexture(tex, nullptr, px.data(), PANEL * 4);
      SDL_RenderCopy(ren, tex, nullptr, nullptr);
      SDL_RenderPresent(ren);
    }
    SDL_Delay(5);
  }

  nvsSave(save);
  printf("\nemu: state saved to %s\n", save);
  SDL_DestroyTexture(tex);
  SDL_DestroyRenderer(ren);
  SDL_DestroyWindow(win);
  SDL_Quit();
  return 0;
}
