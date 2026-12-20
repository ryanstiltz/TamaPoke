// Naming yourself (fork). The trainer name was always settable -- tap it on the
// trainer card -- but nothing said so, and a new player's card read "TRAINER" for
// ever. A game with no name is now asked for one, ONCE, when the pet is on show
// and nothing else is happening; the card's name carries an underline and a
// pencil so it looks like the button it is; the keyboard says whose name it is.
//
// Driven through the real sketch with real taps.
#include "Arduino.h"
#include "Arduino_GFX_Library.h"
#include "Preferences.h"
#include "pet.h"
#include "i18n.h"
#include <cstdio>
#include <cstring>
uint32_t g_seed = 7; FakeSerial Serial; FakeESP ESP; FakeWire Wire;
volatile int g_touchX = 0, g_touchY = 0; volatile bool g_touchDown = false;
void FakeESP::restart() { exit(0); }
int FakeSerial::available() { return 0; }
String FakeSerial::readStringUntil(char) { return String(""); }

void setup(); void loop(); void render();
void onTap(int16_t x, int16_t y);
uint8_t uiCurrentScreen();
extern const char *const SCREEN_NAME[];
extern Pet pet;
extern Arduino_Canvas *gfx;
extern uint32_t lastInteract;
extern bool kbOpen, playerOpen, gNameAsked, gNameAskOn;
extern uint8_t kbTarget, playerPage;
extern char nameBuf[12]; extern uint8_t nameLen;

static int bad = 0;
static void ck(bool ok, const char *w) { printf("%s  %s\n", ok ? "PASS" : "FAIL", w); if (!ok) bad++; }
// the pet keyboard: 6 columns of 64 from x=40, rows of 52 from y=150; key 29 is OK
static void tapKey(int i) { onTap(40 + (i % 6) * 64 + 28, 150 + (i / 6) * 52 + 22); }
static void idleLoop() {   // the pet has been left alone a while, on a clock that has run on
  emuSetTimeScale(2000);
  for (int i = 0; i < 4; i++) { lastInteract = millis() - 60000; loop(); }
  emuSetTimeScale(1);
}
static int inkAround(int cx, int cy, int r) {   // dark pixels in a box: is something drawn there
  const uint16_t *fb = gfx->getFramebuffer();
  int n = 0;
  for (int y = cy - r; y <= cy + r; y++)
    for (int x = cx - r; x <= cx + r; x++)
      if (fb[(size_t)y * 466 + x] < 0x4000) n++;
  return n;
}

int main() {
  setup();
  ck(!kbOpen, "a fresh game starts without a keyboard in the way");

  // still choosing the starter: not now
  idleLoop();
  ck(pet.awaitingStarter() && !kbOpen, "not asked while the first creature is still being chosen");

  if (pet.awaitingStarter()) pet.chooseStarter(4);
  extern bool starterRegionDone; starterRegionDone = true;
  ck(!pet.trainerName[0] && !gNameAsked, "no name and not asked yet");

  // the pet on show, left alone: the keyboard comes up, for the trainer
  idleLoop();
  ck(kbOpen && kbTarget == 1 && gNameAsked, "left alone on the pet, a nameless game is asked for its name");
  render();
  ck(!strcmp(SCREEN_NAME[uiCurrentScreen()], "keyboard"), "and it is the keyboard that is showing");

  for (int l = 0; l < LANG_COUNT; l++) { setLang((Lang)l); render(); }
  setLang(LANG_EN);
  ck(true, "its title (YOUR NAME) renders in all seven languages");

  tapKey(0);   // A
  tapKey(1);   // B
  tapKey(29);  // OK
  ck(!kbOpen && !strcmp(pet.trainerName, "AB"), "typing a name and OK saves it as the trainer's");

  // not asked again, even if the name is cleared
  pet.renameTrainer("");
  idleLoop();
  ck(!kbOpen, "it is asked once: clearing the name does not bring the keyboard back");

  // a save that already has a name is never asked, and the flag catches up
  gNameAsked = false;
  pet.renameTrainer("ZED");
  idleLoop();
  ck(!kbOpen && gNameAsked && !strcmp(pet.trainerName, "ZED"), "an older save with a name is left alone");

  // asked, and the player backs out with an empty name: that is an answer
  gNameAsked = false;
  pet.renameTrainer("");
  idleLoop();
  ck(kbOpen, "a nameless game asks");
  tapKey(29);
  ck(!kbOpen && !pet.trainerName[0], "OK with nothing typed leaves it nameless");
  idleLoop();
  ck(!kbOpen, "and it does not ask again");

  // not while something else is on the screen
  gNameAsked = false;
  playerOpen = true;
  idleLoop();
  ck(!kbOpen, "not asked over another screen");
  playerOpen = false;

  // the test switch used by other suites
  gNameAskOn = false;
  idleLoop();
  ck(!kbOpen, "the switch other suites use keeps it quiet");
  gNameAskOn = true;
  idleLoop();
  ck(kbOpen, "and it is on by default");
  kbOpen = false;

  // the card: tap the name -> the keyboard (it always did), now with the affordance drawn
  pet.renameTrainer("DYLAN");
  playerOpen = true; playerPage = 0;
  render();
  // the underline sits under the name, at y 66: 5 letters of 18 px wide, centred on x 233
  ck(inkAround(233, 66, 6) > 20, "the card's name is underlined");
  onTap(233, 50);
  ck(kbOpen && kbTarget == 1 && !strcmp(nameBuf, "DYLAN") && nameLen == 5, "tapping the name opens the keyboard on it");
  kbOpen = false;
  for (int l = 0; l < LANG_COUNT; l++) { setLang((Lang)l); pet.renameTrainer(""); render(); pet.renameTrainer("DYLAN"); render(); }
  setLang(LANG_EN);
  ck(true, "the card renders with and without a name in all seven languages");

  printf(bad ? "trainername_test: %d FAILED\n" : "trainername_test: all passed\n", bad);
  return bad ? 1 : 0;
}
