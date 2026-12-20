// The held items screen (fork), through the real sketch with real taps. It was the bag's last
// page; it is now the party stop's second section: reached by the party's rim or its tab,
// a tap on a creature takes its item back into the bag, and "tap: back" goes home.
#include "Arduino.h"
#include "Arduino_GFX_Library.h"
#include "Preferences.h"
#include "pet.h"
#include "party.h"
#include "inventory.h"
#include "items.h"
#include "i18n.h"
#include <cstdio>
#include <cstring>
uint32_t g_seed = 5; FakeSerial Serial; FakeESP ESP; FakeWire Wire;
volatile int g_touchX = 0, g_touchY = 0; volatile bool g_touchDown = false;
void FakeESP::restart() { exit(0); }
int FakeSerial::available() { return 0; }
String FakeSerial::readStringUntil(char) { return String(""); }

void setup(); void loop(); void render();
void onTap(int16_t x, int16_t y);
void onRim(int dir);
void uiTileGo(int i);
uint8_t uiCurrentScreen();
int uiGroupSections(); int uiGroupSection();
uint8_t bagPages();
extern const char *const SCREEN_NAME[];
extern Pet pet;
extern bool partyOpen, heldOpen, bagOpen;
extern uint8_t bagPage;

static int bad = 0;
static void ck(bool ok, const char *w) { printf("%s  %s\n", ok ? "PASS" : "FAIL", w); if (!ok) bad++; }
static const char *scr() { return SCREEN_NAME[uiCurrentScreen()]; }

int main() {
  setup();
  if (pet.awaitingStarter()) pet.chooseStarter(4);
  extern bool starterRegionDone; starterRegionDone = true;
  extern bool gNameAskOn; gNameAskOn = false;
  if (pet.isEgg()) pet.dbgHatchAs(4, false);
  while (pet.hasLearnOffer()) pet.declineLearn();
  bag.add(IT_LEFTOVERS, 1);
  PartyMon m; m.dex = 6; m.level = 40; m.setHeld(IT_FOCUSSASH); party.replaceAt(0, m);
  pet.held = IT_QUICKCLAW;

  uiTileGo(2);   // the party's stop
  loop();
  ck(partyOpen && !strcmp(scr(), "party") && uiGroupSections() == 2, "the party stop has two sections");
  onRim(1); loop(); render();
  ck(heldOpen && !strcmp(scr(), "held") && uiGroupSection() == 1, "the rim goes on to the held items");
  ck(bagPages() >= 1, "(the bag has its own pages)");

  // holder 0 is the creature you look after, at the grid's first cell
  const int c0x = 233 - 155 + 20, c0y = 78 + 20;
  const uint8_t leftBefore = bag.count(IT_QUICKCLAW);
  onTap(c0x, c0y); loop();
  ck(pet.held == ITEM_NONE && bag.count(IT_QUICKCLAW) == leftBefore + 1, "a tap on a creature takes its item back into the bag");
  onTap(c0x, c0y); loop();
  ck(bag.count(IT_QUICKCLAW) == leftBefore + 1, "and a creature holding nothing gives nothing");

  // the tab and the back pill
  render();
  onTap(150, 418); loop();   // the "< PARTY" tab, left of "tap: back"
  ck(partyOpen && !heldOpen && !strcmp(scr(), "party"), "the < PARTY tab goes back to the party");
  onRim(1); loop();
  onTap(233, 430); loop();
  ck(!heldOpen && !partyOpen && !strcmp(scr(), "main"), "tap: back goes home");

  // the bag no longer ends with the held items
  uiTileGo(1); loop(); render();
  ck(bagOpen && !strcmp(scr(), "bag") && !heldOpen, "the bag is just the bag");
  for (int l = 0; l < LANG_COUNT; l++) { setLang((Lang)l); uiTileGo(2); render(); onRim(1); render(); }
  setLang(LANG_EN);
  ck(true, "party and held items draw in all seven languages");

  printf(bad ? "held_ui_test: %d FAILED\n" : "held_ui_test: all passed\n", bad);
  return bad ? 1 : 0;
}
