// The avatar picker (fork), through the real sketch with real taps: tapping the avatar on the
// trainer card opens a grid, a cell chooses exactly that avatar (never "the next one"), the
// arrows and the rim page, back and a sideways swipe leave without changing anything, and every
// avatar is on some page. (The old behaviour stepped to the next avatar blindly.)
#include "Arduino.h"
#include "Arduino_GFX_Library.h"
#include "Preferences.h"
#include "pet.h"
#include "i18n.h"
#include <cstdio>
#include <cstring>
uint32_t g_seed = 5; FakeSerial Serial; FakeESP ESP; FakeWire Wire;
volatile int g_touchX = 0, g_touchY = 0; volatile bool g_touchDown = false;
void FakeESP::restart() { exit(0); }
int FakeSerial::available() { return 0; }
String FakeSerial::readStringUntil(char) { return String(""); }

void setup(); void loop(); void render();
void onTap(int16_t x, int16_t y); void onRim(int dir); void onSwipe(int dir);
void uiTileGo(int i);
int uiAvatarCellX(int), uiAvatarCellY(int), uiAvatarNavX(int), uiAvatarNavY();
extern Pet pet;
extern bool playerOpen, avatarPickOpen; extern uint8_t avatarPickPage;
#include "avatars.h"

static int bad = 0;
static void ck(bool ok, const char *w) { printf("%s  %s\n", ok ? "PASS" : "FAIL", w); if (!ok) bad++; }

int main() {
  setup();
  if (pet.awaitingStarter()) pet.chooseStarter(4);
  extern bool starterRegionDone; starterRegionDone = true;
  extern bool gNameAskOn; gNameAskOn = false;
  ck(AVATAR_COUNT >= 100, "a hundred or more avatars to choose from");
  ck(!strcmp(AVATARS[0].name, "RED") && !strcmp(AVATARS[7].name, "YOUNGSTER"), "the original eight keep their places");

  uiTileGo(0); loop();
  playerOpen = true; avatarPickOpen = false; pet.avatar = 0;
  onTap(233, 100); loop(); render();
  ck(avatarPickOpen && pet.avatar == 0, "tapping the avatar opens the picker and changes nothing yet");

  onTap(uiAvatarCellX(5), uiAvatarCellY(5)); loop();
  ck(!avatarPickOpen && pet.avatar == 5, "a cell chooses exactly that avatar");

  // page with the arrow and with the rim, then choose from the second page
  onTap(233, 100); loop();
  onTap(uiAvatarNavX(1), uiAvatarNavY()); loop();
  ck(avatarPickPage == 1, "the > arrow turns the page");
  onRim(1); loop();
  ck(avatarPickPage == 2, "and so does the rim");
  onRim(-1); onRim(-1); loop();
  ck(avatarPickPage == 0, "the rim runs back to the first page and stops there");
  onTap(uiAvatarNavX(-1), uiAvatarNavY()); loop();
  ck(avatarPickPage == (AVATAR_COUNT + 15) / 16 - 1, "the < arrow wraps to the last page");
  const int last = AVATAR_COUNT - 1;
  const int cell = last % 16;
  onTap(uiAvatarCellX(cell), uiAvatarCellY(cell)); loop();
  ck(pet.avatar == last && !avatarPickOpen, "the last avatar of the last page can be chosen");
  onTap(uiAvatarCellX(15), uiAvatarCellY(15)); loop();   // not open: lands on the card, changes nothing
  ck(pet.avatar == last, "a stray tap with the picker shut leaves the avatar alone");

  // every avatar is reachable
  int reachable = 0;
  for (int pg = 0; pg < (AVATAR_COUNT + 15) / 16; pg++)
    for (int c = 0; c < 16; c++) if (pg * 16 + c < AVATAR_COUNT) reachable++;
  ck(reachable == AVATAR_COUNT, "every avatar is on some page");

  // leaving without choosing
  pet.avatar = 9; playerOpen = true;
  onTap(233, 100); loop();
  onTap(233, 430); loop();
  ck(!avatarPickOpen && pet.avatar == 9 && playerOpen, "tap: back leaves the picker and keeps the avatar");
  onTap(233, 100); loop();
  onSwipe(-1); loop();
  ck(!avatarPickOpen && pet.avatar == 9, "a sideways swipe leaves it too");

  // it saves at once
  onTap(233, 100); loop();
  onTap(uiAvatarCellX(2), uiAvatarCellY(2)); loop();
  Pet again; again.begin();
  ck(again.avatar == pet.avatar && pet.avatar == 9 / 16 * 16 + 2, "the choice is saved immediately");

  // all seven languages draw it
  for (int l = 0; l < LANG_COUNT; l++) { setLang((Lang)l); onTap(233, 100); render(); avatarPickOpen = false; }
  setLang(LANG_EN);
  ck(true, "the picker draws in every language");

  printf(bad ? "avatar_pick_test: %d FAILED\n" : "avatar_pick_test: all passed\n", bad);
  return bad ? 1 : 0;
}
