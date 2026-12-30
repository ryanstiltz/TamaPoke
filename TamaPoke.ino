// TamaPoke - tamagotchi pixel art inspirado en la gen 1
// para Waveshare ESP32-S3-Touch-AMOLED-1.75
//
// Librerias (Library Manager o repo de Waveshare):
//   - "GFX Library for Arduino" (moononournation), con soporte CO5300 QSPI
//   - "SensorLib" (Lewis He), driver tactil CST9217
//
// Placa: ESP32S3 Dev Module | Flash 16MB | PSRAM: OPI PSRAM | USB CDC On Boot: Enabled
//
// Los sprites y la tabla de especies se generan con tools/sprites.py (emit).

#include <Arduino.h>
#include <Wire.h>
#include "Arduino_GFX_Library.h"
#include "TouchDrvCSTXXX.hpp"
#include "pin_config.h"
#include "species.h"
#include "theme.h"
#include "fishing.h"   // fork: the fishing game's rules   // fork: UI_BG_DAY / UI_TRACK / UI_ACCENT follow the chosen theme
#include "sumo.h"      // fork: the sumo game's rules
#include "dex.h"
#include "types.h"
#include "moves.h"
#include "battle.h"
#include "deadline.h"
#include "trainers.h"
#include "link.h"
#include "linknow.h"
#include "backs.h"
#include "minigame_art.h"   // fork: the second batch of games' art
#include "item_icons.h"     // fork: the bag's item pictures (pokesprite)
#include "badges.h"
#include "avatars.h"
#include <stdarg.h>
#include <algorithm>
#include "party.h"
#include "collection_store.h"
#include "save.h"
#include "pet.h"
#include "items.h"
#include "inventory.h"
#include "wild.h"
#include "tower.h"       // fork: the Battle Tower, its stones, rematches (vunguyen2712, MIT)
#include "challenge.h"   // fork: the weekly gym challenge (vunguyen2712, MIT)
#include "room.h"        // fork: the trainer's room
#include "mart.h"        // fork: the Poke Mart
#include "meetnow.h"    // fork: friends nearby (meet.h is the protocol)
#include "mart_art.h"    // fork: its clerk
#include "roomart.h"     // fork: its pictures, from the SD card
#include "room_draw.h"   // fork: its drawing types
#include "sdmon.h"
#include "pmdscale.h"   // fork: the pet is drawn at a size that follows its real height
#include "cmdr.h"        // fork: the COMMANDER life tracker
#include "netupdate.h"   // fork: over-the-air updates, on request (Settings > UPDATES)
#include "datemath.h"     // fork: calendar arithmetic for Settings > DATE
#include "rtcbat.h"
#include "imu.h"
#include "steps.h"
#include "nvsinfo.h"
#include "i18n.h"
#include "uifont.h"
#include "audio.h"
#include "power.h"
#include "standby.h"   // fork: the standby clock
#include "blit.h"

// Version del firmware. Subir este numero en cada release (y manifest.json para
// el instalador web). Se muestra en la pantalla de ajustes y por serie al arrancar.
#define FW_VERSION "5.5.3"

// Display flip (Settings -> clock page, button right of OK): rotates the whole
// picture 180 deg for a case where the screen is mounted upside down. Drawing
// code is untouched: the framebuffer is reversed on its way to the panel in
// UiCanvas::flush(), and touch is rotated to match (flipTouch). Saved in its own
// NVS namespace (see flipLoad), so a game reset leaves it alone.
// Only on the board: the desktop emulator's canvas stub (tools/emu) has no panel
// to rotate into, so there the picture and touch both stay unflipped.
#ifdef ESP_PLATFORM
#define FLIP_SUPPORTED 1
#else
#define FLIP_SUPPORTED 0
#endif
// Fork: one care effect on the home screen (drawCareBuffs). Declared up here,
// above the first function, because the Arduino build puts its generated
// prototypes there and two of them take this type.
struct CareBuff { ItemKey icon; bool shield; StrId what; uint8_t minLeft; };   // minLeft 0 = until used
bool gFlip180 = FLIP_SUPPORTED;
bool gTouchLog = false;   // console TLOG: print every gesture as it resolves
inline void flipTouch(int16_t &x, int16_t &y) {
  if (!FLIP_SUPPORTED || !gFlip180) return;
  x = LCD_WIDTH - 1 - x;
  y = LCD_HEIGHT - 1 - y;
}

// Antialiased Fredoka UI font renderer (uifont.h, SIL OFL 1.1; adapted from
// crenberries428/TamaPoke, MIT). Overrides write(buf, len) on Arduino_Canvas so
// every gfx->print() / printf() draws smooth 4-bit alpha-blended Fredoka glyphs
// across all 6 scale tiers (UIT_MICRO .. UIT_HUGE), stepping down only if a
// centered string would exceed the round panel chord. Explicit alignment
// helpers (uiDrawTextLeft / Center / Right) should be preferred for fixed boxes
// and sibling grids so left edges and font tiers stay uniform.
class UiCanvas : public Arduino_Canvas {
public:
  using Arduino_Canvas::Arduino_Canvas;

#if FLIP_SUPPORTED
  void flush(bool force_flush = false) override {
    if (!gFlip180) {
      Arduino_Canvas::flush(force_flush);
      return;
    }
    // 180 deg = reversing the pixel array. Send it in bands of FLIP_ROWS rows:
    // band [y, y+n) of the canvas, reversed, lands on panel rows [H-y-n, H-y).
    // Even band heights keep the CO5300's 2-pixel window alignment.
    static constexpr int FLIP_ROWS = 16;
    static uint16_t band[FLIP_ROWS * LCD_WIDTH];  // internal RAM, ~15 KB
    const uint16_t *fb = getFramebuffer();
    if (!fb || !_output) return;
    for (int y = 0; y < LCD_HEIGHT; y += FLIP_ROWS) {
      int rows = min(FLIP_ROWS, LCD_HEIGHT - y);
      int n = rows * LCD_WIDTH;
      const uint16_t *src = fb + (size_t)y * LCD_WIDTH + n - 1;
      for (int i = 0; i < n; i++) band[i] = *src--;
      _output->draw16bitRGBBitmap(0, LCD_HEIGHT - y - rows, band, LCD_WIDTH, rows);
    }
  }
#endif

  static int measureUi(const UiFont &f, const uint8_t *s, size_t len) {
    return uiFontMeasure(f, (const char *)s, len);
  }

  void drawGlyphRun(const UiFont &f, int x, int baseY, const uint8_t *buf, size_t len, uint16_t col) {
    uint16_t *fb = getFramebuffer();
    const int fr = col >> 11, fg = (col >> 5) & 63, fb_ = col & 31;
    for (size_t k = 0; k < len; k++) {
      if (buf[k] < 32 || buf[k] >= 127) continue;
      const UiGlyph &g = f.g[buf[k] - 32];
      for (int j = 0; j < g.h; j++) {
        int py = baseY + g.yo + j;
        if (py < 0 || py >= LCD_HEIGHT) continue;
        for (int i = 0; i < g.w; i++) {
          int n = j * g.w + i;
          uint8_t a = (f.bits[g.off + (n >> 1)] >> ((n & 1) ? 0 : 4)) & 15;
          if (!a) continue;
          int px = x + g.xo + i;
          if (px < 0 || px >= LCD_WIDTH) continue;
          uint16_t &dst = fb[(size_t)py * LCD_WIDTH + px];
          if (a == 15) dst = col;
          else {
            uint16_t bg = dst;
            int r = (bg >> 11) + (fr - (bg >> 11)) * a / 15;
            int gg = ((bg >> 5) & 63) + (fg - ((bg >> 5) & 63)) * a / 15;
            int b = (bg & 31) + (fb_ - (bg & 31)) * a / 15;
            dst = (uint16_t)((r << 11) | (gg << 5) | b);
          }
        }
      }
      x += g.adv;
    }
  }

  size_t write(uint8_t ch) override {
    if (ch >= 32 && ch < 127) return write(&ch, 1);
    return Arduino_Canvas::write(ch);
  }

  size_t write(const uint8_t *buf, size_t len) override {
    if (!buf || !len) return 0;
    for (size_t i = 0; i < len; i++) {
      if (buf[i] < 32 || buf[i] >= 127) {
        for (size_t j = 0; j < len; j++) Arduino_Canvas::write(buf[j]);
        return len;
      }
    }
    const int monoW = (int)len * 6 * textsize_x;
    const int monoH = 7 * textsize_y;
    uint8_t tier = (textsize_x >= 5) ? UIT_HUGE
                 : (textsize_x == 4) ? UIT_BIG
                 : (textsize_x == 3) ? UIT_MID
                 : (textsize_x == 2) ? UIT_SMALL
                                     : UIT_MICRO;
    int cyMid = cursor_y + monoH / 2;
    int dy = cyMid - 233;
    int maxChord = (abs(dy) < 228) ? (int)(2.0f * sqrtf((float)(228 * 228 - dy * dy))) - 16 : 440;
    while (tier > UIT_MICRO && uiFontMeasure(uiFontForTier(tier), (const char *)buf, len) > maxChord) tier--;
    const UiFont &f = uiFontForTier(tier);
    const int propW = uiFontMeasure(f, (const char *)buf, len);
    int x = cursor_x + (monoW - propW) / 2;
    int baseY = cursor_y + (monoH + f.ascent) / 2;
    drawGlyphRun(f, x, baseY, buf, len, textcolor);
    cursor_x += monoW;
    return len;
  }
};

Arduino_DataBus *bus = new Arduino_ESP32QSPI(
  LCD_CS, LCD_SCLK, LCD_SDIO0, LCD_SDIO1, LCD_SDIO2, LCD_SDIO3);
Arduino_CO5300 *panel = new Arduino_CO5300(
  bus, LCD_RESET, 0 /*rotation*/, LCD_WIDTH, LCD_HEIGHT, 6, 0, 0, 0);
// Framebuffer completo en PSRAM: dibujamos todo y hacemos flush() (sin parpadeo)
Arduino_Canvas *gfx = new UiCanvas(LCD_WIDTH, LCD_HEIGHT, panel);

enum : uint8_t { UI_ALIGN_LEFT = 0, UI_ALIGN_CENTER = 1, UI_ALIGN_RIGHT = 2 };

// Draws s inside a vertical band [topY, topY + boxH) and horizontal budget maxW
// using proportional Fredoka metrics and explicit alignment (never shifting
// left-aligned text by a fake monospace box width). Steps down from prefTier to
// minTier only when s exceeds maxW, and truncates with ".." if still too wide.
static int uiDrawTextBox(int anchorX, int topY, int boxH, int maxW,
                         uint8_t prefTier, uint8_t minTier, uint8_t align,
                         const char *s, uint16_t col) {
  if (!s || !s[0] || maxW <= 0) return 0;
  uint8_t tier = uiPickTierToFit(prefTier, minTier, s, maxW);
  const UiFont &f = uiFontForTier(tier);
  char tmp[96];
  size_t len = strlen(s);
  if (len >= sizeof(tmp)) len = sizeof(tmp) - 1;
  memcpy(tmp, s, len);
  tmp[len] = 0;
  int propW = uiFontMeasure(f, tmp, len);
  if (propW > maxW && len > 0) {
    int dotsW = uiFontMeasure(f, "..", 2);
    if (dotsW <= maxW && len > 2) {
      while (len > 0 && uiFontMeasure(f, tmp, len) + dotsW > maxW) len--;
      tmp[len++] = '.';
      tmp[len++] = '.';
      tmp[len] = 0;
    } else {
      while (len > 0 && uiFontMeasure(f, tmp, len) > maxW) len--;
      tmp[len] = 0;
    }
    propW = uiFontMeasure(f, tmp, len);
  }
  if (!len) return 0;
  int x = anchorX;
  if (align == UI_ALIGN_CENTER) x = anchorX - propW / 2;
  else if (align == UI_ALIGN_RIGHT) x = anchorX - propW;
  else {
    uint8_t c0 = (uint8_t)tmp[0];
    if (c0 >= 32 && c0 < 127 && f.g[c0 - 32].xo < 0) x -= f.g[c0 - 32].xo;
  }
  int baseY = topY + (boxH + f.ascent) / 2;
  static_cast<UiCanvas *>(gfx)->drawGlyphRun(f, x, baseY, (const uint8_t *)tmp, len, col);
  return propW;
}

static inline int uiDrawTextLeft(int x, int topY, int boxH, int maxW,
                                 uint8_t prefTier, uint8_t minTier,
                                 const char *s, uint16_t col) {
  return uiDrawTextBox(x, topY, boxH, maxW, prefTier, minTier, UI_ALIGN_LEFT, s, col);
}

static inline int uiDrawTextCenter(int cx, int topY, int boxH, int maxW,
                                   uint8_t prefTier, uint8_t minTier,
                                   const char *s, uint16_t col) {
  return uiDrawTextBox(cx, topY, boxH, maxW, prefTier, minTier, UI_ALIGN_CENTER, s, col);
}

static inline int uiDrawTextRight(int rightX, int topY, int boxH, int maxW,
                                  uint8_t prefTier, uint8_t minTier,
                                  const char *s, uint16_t col) {
  return uiDrawTextBox(rightX, topY, boxH, maxW, prefTier, minTier, UI_ALIGN_RIGHT, s, col);
}

static inline uint8_t uiUniformTier(uint8_t prefTier, uint8_t minTier,
                                    const char *const *labels, int count, int maxW) {
  if (minTier > prefTier) minTier = prefTier;
  uint8_t tier = prefTier;
  for (int i = 0; i < count; i++) {
    if (!labels[i] || !labels[i][0]) continue;
    uint8_t fit = uiPickTierToFit(prefTier, minTier, labels[i], maxW);
    if (fit < tier) tier = fit;
  }
  return tier;
}

TouchDrvCST92xx touch;
Pet pet;

// sprite animado de la SD para la especie actual (si existe el archivo)
SdMon mon;          // sprite B/N (respaldo y minijuego si no hay PMD)
PmdMon pmd;         // sprite PMD multi-accion (pantalla principal)
PmdMon evoPmd;      // forma anterior, solo durante el parpadeo de evolucion
int16_t monFor = -2;
bool monShinyFor = false;

// comportamiento del bicho en pantalla
struct PetBeh {
  uint8_t mode = 0;     // 0 idle, 1 paseo, 2 gesto one-shot
  uint8_t act = PMD_IDLE;
  uint32_t t0 = 0;      // inicio de la animacion en curso
  uint64_t until = 0;   // fin del estado actual
  float x = 233, targetX = 233;
} beh;
#define PET_GROUND 304  // linea de suelo de la mascota
PmdMon galleryPmd;  // sprite grande de la vista detalle de la galeria (PMD/TPK2, legal)

// galeria pokedex
bool galleryOpen = false;
bool galleryDirty = false;
// 16 to a page, and the Pokedex is browsed ONE REGION AT A TIME. Three
// generations flat is 25 pages of swiping to reach Hoenn, which is not a
// Pokedex, it is a scroll. A vertical swipe changes region and a horizontal one
// pages within it, so nothing is ever more than ten pages from the front.
// ALL is deliberately not offered here -- it is the thing being replaced.
#define GAL_PER_PAGE 16
#define GAL_REGIONS (REGION_COUNT - 1)          // the real regions, not ALL
#define GAL_LO (REGIONS[galleryRegion % GAL_REGIONS].lo)
#define GAL_HI (REGIONS[galleryRegion % GAL_REGIONS].hi)
#define GAL_SPAN (GAL_HI - GAL_LO + 1)
#define GAL_PAGES ((GAL_SPAN + GAL_PER_PAGE - 1) / GAL_PER_PAGE)
uint8_t galleryRegion = 0;
// Both the Pokedex and the gym ladder now open on a REGION CHOOSER rather than
// dropping you into whichever region was last viewed. The vertical swipe that
// changes region still works, but it is invisible, so on its own it meant the
// Johto and Hoenn content looked absent.
bool galleryPick = false;
bool gymPick = false;
uint8_t rpickPage = 0;      // the region chooser is paged; shared by all 3 modes
uint8_t galleryPage = 0;    // GAL_PAGES paginas de GAL_PER_PAGE
// ---------------------------------------------------------------------------
// POKEDEX FILTERS. A view setting, so RAM only -- deliberately NO save field:
// every one of these is derived from data the save already holds, and a filter
// somebody left on is not worth a migration or a line in the backup.
//
// RAISED and CAUGHT ARE GENUINELY DIFFERENT SETS HERE, which is what makes both
// worth offering rather than being two names for one bit. registerSpecies() only
// ever fires for the LIVE creature -- on hatch, on a focus swap, on revive -- so
// a wild capture that went straight into the box has never touched dexReg. The
// dex knows what you have RAISED; the party and box know what you HAVE.
// Separated Pokedex views: ALL (everything raised, hatched or caught), HATCHED
// (your eggs and what they became), CAUGHT (wild captures and what they became),
// and SHINY (shinies from any source). ALL / HATCHED / CAUGHT show the full
// region with silhouettes for missing entries; SHINY filters to shinies only.
enum : uint8_t { GFILT_ALL = 0, GFILT_HATCHED, GFILT_CAUGHT, GFILT_SHINY, GFILT_COUNT };
uint8_t galleryFilter = GFILT_ALL;
static inline uint8_t gvWhich() {
  return galleryFilter == GFILT_HATCHED ? DEXV_HATCHED
       : galleryFilter == GFILT_CAUGHT  ? DEXV_CAUGHT
                                        : DEXV_COMPLETE;
}
static inline bool gvShiny() { return galleryFilter == GFILT_SHINY; }
bool galleryMember(int16_t dex) { return pet.inDex(gvWhich(), gvShiny(), dex); }
// Published so view_test can walk every filter without keeping its own copy of
// how many there are -- a test that restates a count silently stops covering the
// mode somebody adds next.
uint8_t galleryFilterCount() { return GFILT_COUNT; }
#define GAL_VIEWS GFILT_COUNT
#define GAL_VBTN_Y 61
#define GAL_VBTN_H 21
#define GAL_VBTN_GAP 4
void galleryViewRect(uint8_t i, int *x, int *w);
int8_t galleryViewAt(int16_t x, int16_t y);
int16_t galleryDetail = 0;  // dex en vista detalle, 0 = rejilla

bool screenOff = false;       // pulsacion corta del boton PWR
PwrClicks gPwrClicks;         // fork: single click pages, double turns the screen off
// Cached from nvsLowOnSpace(), refreshed at boot and on the HEALTH heartbeat
// rather than every frame -- nvs_get_stats() is not free, and drawSaveWarning()
// runs on every render. See nvsinfo.cpp: a full partition is erased WHOLE on
// the next boot, so this is the only advance notice a player ever gets.
bool gNvsLow = false;
bool cardOpen = false;        // ficha del bicho (deslizar vertical)
bool kbOpen = false;
enum : uint8_t { KB_PET = 0, KB_TRAINER, KB_WIFI_SSID, KB_WIFI_PASS };   // fork: the last two type the Wi-Fi to update over
uint8_t kbTarget = KB_PET;          // teclado para renombrar al bicho
char nameBuf[12] = "";
uint8_t nameLen = 0;
char textBuf[64] = "";             // fork: the Wi-Fi name / password being typed (the full-character keyboard)
uint8_t textLen = 0;
uint8_t kbPage = 0;                 // which key page: abc, ABC, 123, symbols
char wifiTmp[33] = "";             // the name, kept while its password is typed
bool updPick = false;               // Settings > UPDATES is showing the networks in range
uint8_t updPickPage = 0;
#define CARD_PAGES 4   // profile, stats, moves, progress -- medals moved to
                       // the player card, where the totals already live
uint8_t cardPage = 0;         // 0 perfil, 1 stats+medallas
// Menu overlay: opened by tapping the pet's name on the main screen. The
// horizontal swipe is already taken by the Pokedex (it pages through 10 pages
// internally), so a hub on that axis would be ambiguous; the header was inert
// and is the only free surface left.
bool menuOpen = false;
#define MENU_W 280
#define MENU_X (CX - MENU_W / 2)
#define MENU_Y 78      // fork: six rows (STATS is gone: the stat card is a swipe up from the pet): the panel is centred on the glass
#define MENU_H 306
#define MENU_ROW_H 44
#define MENU_ROW_GAP 4
// 6 rows by name: POKEDEX / JUKEBOX / COMMANDER / SETTINGS / RETIRE / CLOSE. (The bag is a stop on
// the swipe row now, and the stats card is a swipe up from the pet: there is no STATS row.) Panel spans
// (93..373) x (78..384).
enum : uint8_t { MENU_DEX = 0, MENU_JUKE, MENU_CMDR, MENU_SETTINGS, MENU_RETIRE, MENU_CLOSE, MENU_ROWS };   // fork: COMMANDER sits beside SETTINGS
#define MENU_ROW_Y(i) (MENU_Y + 11 + (i) * (MENU_ROW_H + MENU_ROW_GAP))

// Jukebox modal, reached from MENU_JUKE. Active track comes from
// audioCurrentTrack() so a battle override never leaves a stale row lit.
bool jukeOpen = false;
uint8_t jukePage = 0;
#define JUKE_PER_PAGE 5
#define JUKE_PAGES ((TUNE_COUNT + JUKE_PER_PAGE - 1) / JUKE_PER_PAGE)
#define JUKE_ROW_H 48
#define JUKE_ROW_GAP 6
#define JUKE_ROW_Y(i) (90 + (i) * (JUKE_ROW_H + JUKE_ROW_GAP))
#define JUKE_NAV_Y 372
#define JUKE_NAV_H UI_TAP_MIN
#define JUKE_BEAT_MS 400.0f

// Party screen. partyPick != 0 means the newcomer needs a slot: the player
// either taps someone to replace or lets it go.
bool partyOpen = false;
bool partyPick = false;
bool handoverStored = false;  // collection committed; retry only the pet acknowledgement
bool focusBlocked = false;
uint8_t partyDetail = 0;   // 0 = the grid, else slot + 1
// The box, reached from the party screen. `boxSwapFrom` is the party slot
// waiting for something to trade with, 0 when nothing is pending.
bool boxOpen = false;
uint8_t boxPage = 0;
uint8_t boxSwapFrom = 0;   // party slot + 1, armed from the party side
uint16_t boxSel = 0;       // box slot + 1, armed from the box side
// How the box is ORDERED ON SCREEN. RAM only, like the Pokedex filter, and for a
// stronger reason: see boxSlotFor(). Sorting the array itself would rewrite half
// of a CRC'd checkpoint every time somebody glanced at the box.
enum : uint8_t { BSORT_SLOT = 0, BSORT_DEX, BSORT_LEVEL, BSORT_COUNT };
uint8_t boxSort = BSORT_SLOT;
uint8_t boxSortCount() { return BSORT_COUNT; }
// The box gets the same detail sheet the party has. Tapping a box slot used to
// yank the creature into the party immediately, which is a surprising amount to
// happen from one tap -- and left nowhere to put a RELEASE button.
uint16_t boxDetail = 0;       // box slot + 1 whose sheet is open
bool boxJumpOpen = false;
// The RELEASE confirm, on whichever sheet is up. One flag rather than two,
// because only one sheet can be open at a time and partyDetail/boxDetail
// already say which.
bool releaseConfirm = false;
#define BOX_PER_PAGE 6
uint64_t partyBannerUntil = 0;   // "<name> joined the party!"
char partyBannerName[14] = "";
// The party and box moved from a 2x3 grid to a RING; see partySlotPos(). A grid
// on a circle spends its corners on glass that is not there -- the old 150x70
// cells put the outer corners of the top and bottom rows within a few pixels of
// the bezel, and 70 px is 6.7 mm, under the finger floor, on a screen whose
// controls have been reported as hard to hit twice already. Six 104 px discs fit
// inside radius 181 with room to spare, and hand the middle of the panel to the
// hub instead of to two more cell corners.
#define PSLOT_CY 224       // the ring leaves a prompt band under the title and
#define PSLOT_RING 112     // clears the CLOSE bar below
#define PSLOT_R 50         // 100 px across -- 9.5 mm
// 94 px: the hub is the one control here that had room to reach the finger
// floor outright. The slots' inner edge is 62 px from the ring centre, so it
// can grow to 47 without touching them.
#define PSLOT_HUB_R 47
#define PSLOT_PROMPT_Y 68

bool clockOpen = false;       // pantalla de ajuste de hora (deslizar abajo)
int clockH = 12, clockM = 0;  // hora en edicion
int clockYear = 2026, clockMon = 1, clockDay = 1;   // fork: the date being edited (Settings > DATE)
bool gDateSynced = false;                           // fork: the last SYNC worked (shown on its button until the page closes)
void dateNetTick();
void dateFieldsFrom(uint32_t e);
// Settings is paged: 0 is the clock, 1 is sound/volume/brightness/language and
// the reset. Declared up here with the other screen state because openClock()
// resets both, and uiRimTarget() pages it -- both of which sit above the
// settings screen's own section.
#define CLOCK_PAGES 7   // the clock, the options, GAME (speed, farewell, eggs), THEME, CLOCK, UPDATES and DATE (fork)
uint8_t clockPage = 0;
// The reset confirm, on the settings screen. Its own flag rather than another
// choiceKind: that dialog is drawn over the MAIN screen, and this one is modal
// over settings.
bool resetConfirm = false;

// escena de bano: espuma sobre el bicho y limpieza al reventar
uint64_t bathUntil = 0;
bool bathPending = false;
struct { int16_t x, y; uint8_t r, ph; } bubbles[14];
uint64_t feedMenuUntil = 0;   // selector de comida abierto hasta este millis
// Fork: the care quick menu, opened by holding FOOD or BATH on the main screen:
// the bag's care items of that kind, used in one tap. 0 none, 1 food, 2 wash.
uint8_t careMenuKind = 0;
uint64_t careMenuUntil = 0;
void startBathFx();

// minijuego "toques": mantener la pokeball en el aire
bool gameOpen = false;
uint64_t gameOverUntil = 0;
// The ball game used to run until you missed three times or walked away, so a
// session had no length and the reward no shape. The bag is 10 s and the
// reaction test 15 s; this sits between them, and whichever comes first --
// the clock or three misses -- ends it.
#define GAME_MS 20000UL
uint64_t gameUntil = 0;
float ballX, ballY, ballVX, ballVY, gamePetX;
uint8_t gameScore, gameMisses;
float hitX, hitY;             // ultimo golpe (anillo de impacto)
uint32_t hitTime = 0;
bool gameNewHi = false;

// saco de entrenamiento (entrena la fuerza)
bool sackOpen = false;
uint64_t sackUntil = 0, sackOverUntil = 0;
uint16_t sackHits = 0;
float sackShake = 0;
uint8_t sackGain = 0;
bool sackNewHi = false;

// training submenu (the 5th icon): routes to the trainer for each stat.
// DEF has no minigame -- it rises on its own from good wellbeing -- so its row
// is informational and does not respond to a tap.
bool trainOpen = false;

// move picker, opened from the MOVES card page. Most learnsets are level 0, so
// a level-up "you learned a move" prompt would almost never fire -- the moveset
// is edited on demand instead.
bool movePickOpen = false;
uint8_t movePickSlot = 0;   // which of the 4 slots is being replaced
uint8_t movePickParty = 0;  // 0 = the live pet, else the party slot + 1
uint8_t movePickPage = 0;
bool evoPickOpen = false;
uint8_t evoPickPage = 0;
#define MOVE_ROW_Y(i) (96 + (i) * 58)
#define MOVE_PICK_PER_PAGE 5
#define MOVE_PICK_Y(i) (76 + (i) * 58)
#define EVO_PICK_PER_PAGE 3
#define EVO_PICK_ROW_H UI_TAP_FINGER
#define EVO_PICK_Y(i) (82 + (i) * (EVO_PICK_ROW_H + 4))
// level-up learn prompt: modal, and deliberately without a timeout -- it
// decides what the creature is for the rest of its life, and once banked into
// the party, forever.
#define LEARN_ROW_Y(i) (104 + (i) * 56)
#define LEARN_SKIP_Y 334

// ---------- battle ----------
// The move menu is a 2x2 grid rather than four stacked rows: the round panel
// has to fit both creatures, both HP bars and the menu, and four full-width
// rows do not leave room for the sprites.
bool battleOpen = false;
bool cmdrSetupOpen = false;   // fork: the COMMANDER setup screen (players, life, START / RESUME), opened from the main menu
bool cmdrOpen = false;   // fork: the COMMANDER tracker is on screen (see the section above renderClock)

enum : uint8_t {
  SCR_STARTER = 0, SCR_REGION, SCR_GALLERY, SCR_DEXPICK, SCR_MOVEPICK, SCR_BOX,
  SCR_PARTY, SCR_KEYBOARD, SCR_CARD, SCR_PLAYER, SCR_CLOCK, SCR_GYM, SCR_GYMPICK,
  SCR_EXPLORE, SCR_LAN, SCR_PICK, SCR_BATTLE, SCR_WIN, SCR_LEARN, SCR_TRAIN, SCR_MENU,
  SCR_BAGSCR, SCR_GAME, SCR_JUKEBOX, SCR_MAIN, SCR_TRANSFER, SCR_MEDALS, SCR_EVOPICK, SCR_ADVENTURE, SCR_TOWER, SCR_CHAL, SCR_ROOM, SCR_MART, SCR_FRIENDS, SCR_HELD, SCR_CMDR, SCR_CMDRSETUP, SCR_COUNT
};
extern const char *const SCREEN_NAME[SCR_COUNT];   // const is internal linkage in C++
// fork: COMMANDER (cmdr.h), defined above renderClock(); handleTouch(), render(), loop() and setup() reach it first
void cmdrRender();
void cmdrTouch(bool pressed, int16_t x, int16_t y);
void cmdrTick(uint32_t now);
void cmdrFlush();
void cmdrBoot();
bool cmdrFingerDown();
void renderCmdrSetup();
void renderCmdrSetupScreen();
void cmdrSetupEnter();
void cmdrSetupTap(int16_t x, int16_t y);

// Declared HERE, above every use. tools/emu/build.sh generates a proto.h with
// every prototype at the top, so the emulator compiled these happily while
// arduino-cli -- which relies on the IDE's auto-prototyping and does not always
// produce one -- did not. A green emulator build is not proof the firmware
// builds; only arduino-cli is.
void bootReport();
uint8_t uiCurrentScreen();
// The gesture model, defined next to uiCurrentScreen() but used by handleTouch()
// ~1000 lines above it.
int uiTileIndex();
void uiTileGo(int i);
void onRim(int dir);
bool uiSectionTap(int16_t x, int16_t y);   // fork: a grouped stop's neighbour tab
void uiDrawBackPill(int y);
uint8_t uiRimPages();
uint8_t uiRimPage();
bool uiOnRim(int16_t x, int16_t y);
float uiRimAngle(int16_t x, int16_t y);
void uiDrawRimBar();
void uiChrome();
uint8_t learnableList(uint8_t *out, uint8_t max);
uint8_t pickCandidates();
void renderEvoPick();
void evoPickTap(int16_t x, int16_t y);
bool evoPickRowRect(uint8_t row, int *x, int *y, int *w, int *h);
// Declared here because renderMonSheet() and the sheet's tap handlers use both
// ~4000 lines above where they are defined. The emulator generates a proto.h and
// would compile it either way; arduino-cli would not, and that has shipped once.
void uiConfirmRects(int *b1Top, int *b1Bot, int *b2Top, int *b2Bot);
void renderParty();
void renderBox();
void renderMedals();
void drawSaveWarning();
// The bag and wild encounters are defined ~3000 lines below render() and the
// touch handler that reach them. arduino-cli does not always auto-prototype,
// and the emulator's generated proto.h would hide that -- see the note above.
void renderBag();
void renderAdventure();
extern uint64_t buffInfoUntil;      // fork: the care badges' card
void drawCareBuffInfo();
bool careBuffsHit(int x, int y);
bool streakHit(int x, int y);
void stepPillRect(int *x, int *y, int *w, int *h);
// fork: the Battle Tower and the weekly challenge (defined after Adventure)
void renderTower();
void towerTap(int16_t x, int16_t y);
void renderChallenge();
void chalTap(int16_t x, int16_t y);
void renderRoom();                  // fork: the trainer's room
void renderMart();                  // fork: the Poke Mart
void martTap(int16_t x, int16_t y);
void martBack();
bool martHoldStep(int16_t x, int16_t y);
uint8_t martPages();
void roomTap(int16_t x, int16_t y);
bool roomHold(int16_t x, int16_t y);
void faceStep(int dir);   // fork: the standby clock's face picker
void roomRewardTick();
void bellTick();                    // fork: hands a COMFORT BELL a 60-day streak earned to the bag
bool roomBannerUp();
void roomBannerText(char *out, size_t n);
int roomPieceAt(int16_t x, int16_t y);
int sceneHour();
void drawGamePet(int x, int ground, uint8_t act, uint8_t maxS);
extern bool roomEdit, roomPick, roomFriends;
extern uint8_t roomPickCat, roomPickPage;
extern bool roomPickStack;
uint8_t roomPickStep(uint8_t cat, int dir);   // fork: the next category along, skipping empty ones from a spot on a desk
extern int8_t roomSel;
void drawStone(uint8_t i, int cx, int cy, int r, bool earned);
ItemKey holderHeld(uint8_t n);      // fork: held items (defined with the bag)
bool holderExists(uint8_t n);
bool pickAllowed(uint8_t n);        // fork: the picker's modes
uint8_t pickCap();
uint8_t pickMin();
bool pickReady();
void pickDefault(uint8_t cap);
bool btlTeamFight();                // fork: the battle's kinds
bool btlBagAllowed();
void advTap(int x, int y);
void advLoopTick();
uint32_t advNow();
void bagTap(int16_t x, int16_t y);
uint8_t bagPages();
uint8_t btlBagPages();   // the battle bag, paged by the rim like every other list
bool startWildBattle(uint8_t region, bool hard);
PartyMon wildToPartyMon();
bool focusSwap(uint8_t slot);
bool clearHandover();
// Declared here because setup() calls it ~5000 lines above its definition, and
// arduino-cli does not always auto-prototype -- see the note at the top of this
// block. The emulator's generated proto.h would have hidden it.
void focusRecover();
void partyFitBoot();
// The GAME settings page (clockPage == 2) and random starters.
int gameStepAt(int r, int16_t x, int16_t y);
int uiGameRowY(int r);
int uiGameEggY();
int uiGameResetY();
bool gameEggAt(int16_t x, int16_t y);
bool gameResetAt(int16_t x, int16_t y);
void setStepCounter(bool on);
void drawStepPill();
bool mainPetHold(int16_t x, int16_t y);
int uiGameBtnX(int step);
void lifeSpanText(char *out, size_t cap);
void renderGameOptions();
void gameOptionsTap(int16_t x, int16_t y);
int16_t randomStarterIn(uint8_t region);
int16_t randomStarter();
// The Pokedex filter and the box's on-screen order. Both are reached by
// uiRimTarget(), ~4000 lines above where they are defined, because the number of
// PAGES now depends on them -- and both are non-static so a test can drive the
// firmware's own answer instead of recomputing it.
bool galleryPass(int16_t dex);
bool galleryMember(int16_t dex);
uint16_t galleryCount();
int16_t galleryAt(uint16_t visual);
uint8_t galleryPages();
const char *galleryFilterName();
void galleryClampPage();
void galleryViewRect(uint8_t i, int *x, int *w);
int8_t galleryViewAt(int16_t x, int16_t y);
uint16_t boxSlotFor(uint16_t visual);
bool boxHubHold(int16_t x, int16_t y);
void boxJumpRect(int dir, int *x, int *y, int *w, int *h);
const char *boxSortName();
uint8_t galleryFilterCount();
uint8_t boxSortCount();
// The derived personality's name, and today's checklist. Both are read by the
// card and the player screen, which sit either side of where they are defined.
const char *personalityName();
const char *personalityHint();
int uiGoalCount();
bool uiGoalMet(int i);
int uiGoalsMet();
void drawConfirmPanel(const char *q, const char *sub1, const char *sub2,
                      uint16_t subCol, const char *o1, uint16_t c1, uint16_t t1,
                      const char *o2, uint16_t c2, uint16_t t2);
void openJukebox();
bool jukeAudible();
void drawMusicNotes(uint32_t now);
void renderJukebox();
void jukeTap(int16_t x, int16_t y);
void jukeSwipe(int dir);
void jukeRowRect(int i, int *x, int *y, int *w, int *h);
void jukeNavRect(int which, int *x, int *y, int *w, int *h);
const char *tuneName(uint8_t t);
const char *const SCREEN_NAME[SCR_COUNT] = {
  "starter", "region", "gallery", "dexpick", "movepick", "box",
  "party", "keyboard", "card", "player", "clock", "gym", "gympick",
  "explore", "lan", "pick", "battle", "win", "learn", "train", "menu",
  "bag", "minigame", "jukebox", "main", "transfer", "medals", "evopick", "adventure", "tower", "challenge", "room", "mart", "friends", "held", "cmdr", "cmdrsetup"
};

// Badge art for a region, or nullptr when that region has none yet.
//
// NEVER `BADGES_ART[region % BADGE_REGIONS]`. The moment GYM_REGIONS outgrew
// BADGE_REGIONS -- which happened when Kalos landed and the upstream badge set
// stops at Unova -- 5 % 5 = 0 silently dressed Kalos in KANTO's badges, on both
// the win screen and the player card. A wrong badge is worse than an honest
// blank: it claims you won something you did not. The callers draw a
// placeholder instead, and static_assert below stops the array being indexed
// out of range whatever the two counts are.
static_assert(BADGE_REGIONS <= GYM_REGIONS,
              "more badge sheets than ladders -- BADGES_ART would be indexed by a region that does not exist");
static const BadgeArt *badgeArtFor(uint8_t region, uint8_t i) {
  if (region >= BADGE_REGIONS || i >= TRAINER_GYMS) return nullptr;
  return &BADGES_ART[region][i];
}

// Does this region have its own badge art? Split out with a primitive return
// type so the tests can ask: the emulator's genproto.py emits every prototype
// ABOVE the includes, where the BadgeArt struct does not exist yet.
bool badgeArtExists(uint8_t region, uint8_t i) { return badgeArtFor(region, i) != nullptr; }

Combatant btlYou, btlFoe;
bool btlOver = false;
bool btlWon = false;
bool btlNewBadge = false;
uint64_t btlWinUntil = 0;   // the win screen is up
// A trainer fight is a run of 1v1s: both sides queue their squad and the next
// one steps up when the current one faints. This is the whole difficulty curve
// -- no gating, just attrition, so one strong creature sweeps Brock and dies
// four deep into Lance.
// The ladder is now sequential: a leader opens once the previous one is beaten,
// tracked per difficulty so hard mode is its own run. This replaces the earlier
// "no gating, attrition is the gate" rule -- with both ladders level-capped,
// nothing stopped you opening with Lance and simply losing, which read as a
// dead end rather than a challenge.
// reaction test (trains SPEED)
bool spdOpen = false;
uint64_t spdUntil = 0, spdOverUntil = 0;
uint32_t spdBorn = 0;
int16_t spdX = 0, spdY = 0;
uint16_t spdHits = 0, spdMisses = 0;
uint8_t spdGain = 0;
bool spdNewHi = false;
// Fork (ryanstiltz): the four extra training games -- see "the four, as one".
bool tiltOpen = false, rhyOpen = false, seqOpen = false;
bool braceOpen = false, sumoOpen = false, strikeOpen = false, catchOpen = false, balOpen = false;
bool gGameTouch = false;            // a finger is down while one of them is open
int16_t gGameTX = 0, gGameTY = 0;   // and where it is
extern bool fishOpen;
inline bool forkGameOpen() {
  return tiltOpen || rhyOpen || seqOpen ||
         braceOpen || sumoOpen || strikeOpen || catchOpen || balOpen || fishOpen;
}
// Brace's hardened look: creature sprites draw stone-grey while this is set.
bool gPmdStone = false;
inline uint16_t stone565(uint16_t c) {
  const int lum = (((c >> 11) & 31) * 2 * 30 + ((c >> 5) & 63) * 59 + (c & 31) * 2 * 11) / 100;   // 0..63
  const int g = 14 + lum * 3 / 5;              // 14..51 of 63: mid stone, keeps the shading
  return (uint16_t)(((g >> 1) << 11) | (g << 5) | ((g >> 1) + 1 > 31 ? 31 : (g >> 1) + 1));
}

bool gymOpen = false;
bool gymHard = false;   // which ladder the list is showing
bool gymRematch = false; // fork: ... or the rematches (the pill's third setting)
// Fork: a rematch team's best level and size, cached per ladder: building one
// scans the dex for fillers, too slow to redo every frame.
static struct { int8_t region = -1; uint8_t top[TRAINER_COUNT], cnt[TRAINER_COUNT]; bool have[TRAINER_COUNT]; } rmCache;
uint8_t rematchTopCached(uint8_t region, uint8_t idx, uint8_t *count) {
  if (idx >= TRAINER_COUNT) { if (count) *count = 0; return 0; }
  if (rmCache.region != (int8_t)region) {
    rmCache.region = (int8_t)region;
    for (uint8_t i = 0; i < TRAINER_COUNT; i++) rmCache.have[i] = false;
  }
  if (!rmCache.have[idx]) {
    rmCache.top[idx] = rematchTop(region, idx, &rmCache.cnt[idx]);
    rmCache.have[idx] = true;
  }
  if (count) *count = rmCache.cnt[idx];
  return rmCache.top[idx];
}

// LAN battle. `lanOpen` is the pairing screen; once both squads are known the
// normal battle screen takes over with btlLink set.
bool lanOpen = false;
Link lan;
// What the shared region chooser is being used FOR. It only changes the
// subtitle and whether there is a way back: at first boot every count would
// read zero, which tells the player nothing, and there is nowhere to go back to.
#define RPICK_FOR_GYMS  0
#define RPICK_FOR_DEX   1
#define RPICK_FOR_START 2
// Three rows is what the round panel fits above the BACK label. The dex now
// lists four regions and will list more, so the chooser PAGES rather than
// growing -- and every paged screen in this sketch has to be driven by
// swipe_test, which is why that test exists at all.
#define RPICK_PER_PAGE  3
extern uint8_t rpickPage;
static void renderRegionPick(uint8_t mode);   // the region chooser, defined below
static void renderGymPick();                  // fork: the BATTLE stop's own chooser
static bool gymPickTap(int16_t x, int16_t y);
// Not static: swipe_test drives these so it asks the FIRMWARE for the page
// count instead of recomputing it from its own copy of RPICK_PER_PAGE, which
// would prove the transcription rather than the screen.
uint8_t rpickRegions(uint8_t mode);           // rows this mode lists (gyms: 3)
uint8_t rpickPageCount(uint8_t mode);
uint8_t rpickModeNow();                       // which chooser is up, 0xFF for none
uint8_t rpickModeNow();                       // which chooser is up, or 0xFF
static bool rpickSwipe(int dir);              // true if it handled the gesture
// NOT static: explore_test drives it, because the sprite-pack gate it enforces
// now covers the gym ladders as well and a greyed row that still answered a tap
// is exactly the fault that change fixes.
int regionPickTap(int16_t x, int16_t y, uint8_t mode);
static void drawEggRegion();          // defined with the egg screen helpers
static int eggRegionTap(int16_t x, int16_t y);
static void drawBtlBack();
static void btlLinkPoll();   // defined with the battle code, called from render()
static void btlSwitchTo(uint8_t i);
static void btlResolve(uint8_t yourMove);
// The peer's whole team, kept live. A trainer's replacements are built fresh
// from TRAINERS[] because they only ever arrive once; a linked opponent can
// switch OUT and back IN, so its creatures have to remember how battered they
// are. Host side only -- the guest takes absolute health off the wire.
Combatant btlFoeSquad[TRAINER_TEAM_MAX];
uint8_t btlFoeSquadN = 0;
uint8_t btlMyAct = 0;        // host: our own action, latched until theirs lands
// Which ladder the gym screen and the current fight belong to. The battle keeps
// its own copy so that leaving the gym list mid-fight cannot retarget the badge.
// The BOX button on the party screen. It was 150x32 with a pixel-exact hit
// test, which is a small target on a round panel -- reported as hard to press,
// same complaint as the battle grid. Now bigger AND padded: the drawn size grew
// too, so the button looks like the size it actually is rather than hiding a
// generous hit area behind a small graphic.
// The smallest a button may be. Three separate "hard to hit" reports -- the
// battle grid's bottom row, the party screen's BOX, and the LAN button -- were
// all the same mistake: a control sized to fit its label rather than a finger.
//
// 44 is the number everyone quotes, but it is 44 POINTS. This panel is 466 px
// across 1.75 in = 266 ppi, so a pixel is 0.095 mm and 44 px is 4.2 mm, under
// half a fingertip. It survives as the HARD FLOOR because several laid-out
// screens cannot grow without being redesigned, but nothing new may use it.
#define UI_TAP_MIN 44
// 9 mm -- what watchOS and Wear OS both land on -- in this panel's pixels.
// Every control laid out from here on is held to THIS by hit_test.
#define UI_TAP_FINGER 94

// The LAN battle button on the gym region chooser.
#define LANBTN_W 190
#define LANBTN_H UI_TAP_MIN
#define LANBTN_X (233 - LANBTN_W / 2)
#define LANBTN_Y 336
// fork: on the gyms' chooser, LAN BATTLE shares the row with TOWER
#define RPLAN_W 140
#define RPLAN_GAP 10
#define RPLAN_X (233 - RPLAN_GAP / 2 - RPLAN_W)
#define RPTWR_X (233 + RPLAN_GAP / 2)

// The BOX button is the hub in the middle of the party ring now (PSLOT_HUB_R),
// so it has no rectangle of its own any more.
// CLOSE sits below BOX with a real gap between them. They used to touch at
// y=372, and BOX's padding then reached to 380 -- so the top of CLOSE was
// inside BOX's hit area and taps there opened the box instead of closing the
// screen. Padding one button into its neighbour just moves the problem along.
#define PARTYCLOSE_Y 376
#define PARTYCLOSE_H UI_TAP_MIN
#define PARTYCLOSE_X 163   // fork: narrower, so the HELD ITEMS tab fits beside it
#define PARTYCLOSE_W 140

// The confirm panel, in ONE place. Three callers draw it -- the evolve/farewell/
// retire dialog on the main screen, and letting a banked creature go from the
// party or box sheet -- and hit_test asserts against the same numbers through
// uiConfirmRects(). Copies of this geometry in the tap handler are exactly how
// a YES button ends up somewhere the drawing is not.
#define CONFIRM_X 73
#define CONFIRM_Y 156
#define CONFIRM_W 320
#define CONFIRM_H 188
#define CONFIRM_BTN_X 93
#define CONFIRM_BTN_W 280
#define CONFIRM_BTN_H 52
#define CONFIRM_B1_Y 206
#define CONFIRM_B2_Y 268

// The two buttons on the party/box detail sheet. The primary action owns the
// panel centre. Party: MAKE ACTIVE / TO BOX. Box: TO PARTY / RELEASE.
//
// THEY ARE NOT EQUAL HALVES, and that is the whole point. The first version
// centred the pair on 233 with a dead gap between them -- which put the gap at
// the CENTRE OF THE PANEL, the one place a thumb naturally lands, so BRING BACK
// "did not work" and was reported as broken. Worse, every build up to v3.5 drew
// BRING BACK as a FULL-WIDTH button centred exactly there, so muscle memory
// aimed straight at the dead zone.
//
// The primary action now owns the centre. RELEASE is narrower, offset right,
// and still over UI_TAP_MIN -- it is irreversible, so it should be reachable
// but never the thing you hit by aiming at the middle. The gap between them is
// wider than before, not narrower.
#define PDET_BTN_Y 326
#define PDET_BTN_H 64
#define PDET_L_X 64
#define PDET_L_W 200
#define PDET_R_X 282
#define PDET_R_W 120
static_assert(PDET_L_X < 233 && 233 < PDET_L_X + PDET_L_W,
              "the panel centre must land on the sheet's PRIMARY button, not between the two");
static_assert(PDET_R_X > PDET_L_X + PDET_L_W + 8,
              "the destructive button needs a real dead gap before it");

uint8_t gymRegion = 0;
uint8_t btlRegion = 0;
#define TRAINERS (TRAINER_SETS[gymRegion % GYM_REGIONS].list)
#define BTL_TRAINERS (TRAINER_SETS[btlRegion % GYM_REGIONS].list)
bool gShowAllAvatars = false;  // emulator screenshot aid, never set on hardware
// Emulator-only console commands. A RUNTIME FLAG, not a #ifdef, and deliberately:
// tests/run.sh compiles these same sources twice -- once with g++ for the
// emulator and once with arduino-cli for the board -- and treats any divergence
// between the two as the bug it is hunting. A -D would give the firmware build
// different code to compile, which is exactly what that check exists to catch.
// So the board COMPILES this and simply never sets the flag; main_sdl.cpp does.
// Same shape as gShowAllAvatars above, for the same reason.
bool gEmuDebug = false;
bool btlPetIn = false;       // was the live pet in the squad?
uint8_t btlTrainGain = 0;    // what the win trained, for the win screen
uint8_t btlTrainWhich = 0;
ItemKey btlWinItem = ITEM_NONE;  // item dropped on gym/E4 victory
bool btlLink = false;      // this fight is against another device
bool btlLinkHost = false;
static bool gymUnlocked(uint8_t idx, bool hard) {
  return idx == 0 || pet.hasBadge(gymRegion, idx - 1, hard);
}

// Team select. Candidate 0 is the live pet, 1..PARTY_SLOTS are the banked
// members, so one bitmask covers the whole pool.
bool pickOpen = false;
// The team picker serves the gym ladder and the LAN screen both. PICK_LAN is
// not a trainer index: squadCap() already returns an uncapped six for anything
// past the roster, which is what a LAN battle wants -- two players who know
// each other can bring what they like.
#define PICK_LAN 0xFF
static void lanOffer(bool host);
uint8_t pickTrainer = 0;
bool pickHard = false;
bool pickRematch = false;   // fork: the gym pill's third setting, REMATCH
// Which region the picker was opened FOR, snapshotted when it opens -- the same
// arrangement as btlRegion, and for the same reason. gymRegion belongs to the
// chooser and the player can move it; anything the picker decides has to keep
// pointing at the ladder it was opened from. Forgetting to fill in btlRegion is
// what sent Brock's Onix into every region's gym (issue #4), so the two reads
// this alias replaces are the same shape one screen earlier.
uint8_t pickRegion = 0;
#define PICK_TRAINERS (TRAINER_SETS[pickRegion % GYM_REGIONS].list)
bool lanWantHost = true;   // which button opened the picker
uint16_t squadMask = 0xFFFF;   // everything, until the player says otherwise
uint8_t pickPage = 0;
#define PICK_PER_PAGE 6
#define PICK_CELL_W 150
#define PICK_CELL_H 74
#define PICK_X(i) (78 + ((i) % 2) * (PICK_CELL_W + 10))
#define PICK_Y(i) (86 + ((i) / 2) * (PICK_CELL_H + 6))
#define PICK_GO_Y 350
// BACK beside FIGHT on the team-select screen. There was no way out of it but a
// swipe, which is invisible -- the same complaint as everywhere else.
#define PICK_BTN_W 155
#define PICK_BTN_H UI_TAP_MIN
#define PICK_BACK_X (233 - PICK_BTN_W - 7)
#define PICK_GO_X (233 + 7)
bool playerOpen = false;
bool avatarPickOpen = false;   // fork: choose any avatar from a grid (tap the avatar on the trainer card)
uint8_t avatarPickPage = 0;
// One badge page per gym region. Three ladders will not fit on one page, and
// the page you are on IS the region -- no extra control needed. Derived from
// GYM_REGIONS rather than written out, so adding a ladder adds its own page.
uint8_t playerPage = 0;
#define PLAYER_PAGES GYM_REGIONS
// The creature's own screen, between the trainer card and the team: TODAY's
// checklist first, the rim turns to its medals. Both are about the creature in
// front of you, where the trainer card is about you.
bool medalsOpen = false;
uint8_t medalsPage = 0;
#define MEDALS_PAGES 3   // fork: + the streak stones
#define playerBadgeRegion (playerPage % GYM_REGIONS)
uint8_t gymPage = 0;
#define GYM_ROWS 5
#define GYM_ROW_Y(i) (110 + (i) * 50)
#define GYM_ROW_H 44
#define GYM_ROW_INSET 18   // how far a row stops short of the glass, so the
                           // arc scrollbar at RIM_BAR_R has its own lane
void gymRowRect(int i, int *x, int *y, int *w, int *h);
// LAN remains attached to the trainer ladder; Explore is a peer destination on
// the tile axis and no longer hides behind GYMS.
// fork: LAN BATTLE and TOWER side by side along the gym list's foot
#define GYMBTN_Y 380
#define GYMBTN_W 126
#define GYMBTN_H UI_TAP_MIN
#define GYMBTN_GAP 10
#define GYMBTN_X (CX - GYMBTN_GAP / 2 - GYMBTN_W)
#define GYMTWR_X (CX + GYMBTN_GAP / 2)
int8_t btlTrainer = -1;      // index into TRAINERS, -1 = a one-off fight
bool btlHard = false;
Combatant btlSquad[TRAINER_TEAM_MAX + 1];
uint8_t btlSquadN = 0, btlSquadAt = 0;
uint8_t btlFoeAt = 0;
// Fork: what kind of trainer fight this is. Only BK_GYM awards badges; the
// others are the Battle Tower, a gym rematch and the weekly challenge, each
// with its own settlement (btlSettleTeamFight). Ported from vunguyen2712's
// TamaPoke (MIT): "the battle owns its foe team" -- every trainer fight builds
// its whole team into btlFoeSquad up front and never reads TRAINERS again.
enum : uint8_t { BK_GYM = 0, BK_REMATCH, BK_TOWER, BK_CHAL };
uint8_t btlKind = BK_GYM;
char btlFoeName[16] = "";     // who "sends out" the next one
bool btlItemsOff = false;     // the weekly NO HELD ITEMS rule: neither side's work
bool btlSmart = false;        // the foe's AI reads the type chart (hard, late floors)

// ---------------------------------------------------------------------------
// The bag, and wild encounters.
bool exploreOpen = false;
// Adventure (fork): the screen's state; the trip itself is on Pet.
bool advOpen = false;
// Fork: the Battle Tower and the weekly challenge, the Outing stop's last two
// sections. Like advOpen they stay set under the picker and the fight, so a
// floor ends back on its page.
bool towerOpen = false;
// fork (2026-12-20): the Battle Tower is a page of the BATTLE stop (between the gym chooser
// and the weekly challenge), reached by the rim or the tabs like the others.
bool chalOpen = false;
bool roomOpen = false;   // fork: the trainer's room, the TRAINER stop's last section
bool martOpen = false;   // fork: the Poke Mart, the room's neighbour
int8_t martSlot = -1;    // fork: the Mart offer being paid for; -1: the offers
uint8_t martPage = 0;    // fork: and the page of its rows
bool heldOpen = false;      // fork: who holds what, the party stop's second section (it was the bag's last page)
bool friendsOpen = false;   // fork: friends nearby, the room stop's third section
enum : uint8_t { FV_LIST, FV_ADD, FV_CARD, FV_VISIT };
uint8_t friendsView = FV_LIST;   // the list; adding someone; a friend's card; visiting their room
void friendsClose();
void renderFriends();
void renderHeld();
static void renderAvatarPick();
static void avatarPickTap(int16_t x, int16_t y);
void heldTap(int16_t x, int16_t y);
void friendsTap(int16_t x, int16_t y);
void friendsBack();
bool gMeetAskUp();
const MeetProfile &friendsVisitProfile();
void friendsTick(uint32_t now);
void roomVisitCastSet(uint8_t n, const int16_t *dex, const uint8_t *shiny);
void drawAvatar(uint8_t which, int x, int y, int s);
uint8_t advPage = 0;          // 0 plan (or the trip), 1 journal
#define ADV_PAGES 2
uint8_t advPickSite = 0;
uint8_t advPickDur = 1;       // 30 minutes
StrId advMsg = S_ADV_BUSY;
uint64_t advMsgUntil = 0;
ItemKey advGot[ADV_GOT_MAX] = {};
uint8_t advGotN = 0;
bool advGotBonus = false;   // the last of advGot is the walk bonus
uint64_t advGotUntil = 0;
uint16_t advGotFurn = 0xFFFF;   // fork: a piece for the room the trip brought back (FURN_NONE: none)
bool exploreHard = false;
uint8_t exploreRegion = 0xFF;
#define EXPLORE_REGION_X 78
// fork: nothing to tap in the top third (the hint is only a picture); the
// region chooser sits mid-screen, then EASY | HARD, then EXPLORE
#define EXPLORE_HINT_Y 88
#define EXPLORE_HINT_W 262
#define EXPLORE_HINT_H 84
#define EXPLORE_REGION_Y 178
#define EXPLORE_REGION_W 310
#define EXPLORE_REGION_H 58
#define EXPLORE_REGION_ARROW_W UI_TAP_FINGER
#define EXPLORE_DIF_Y 242
#define EXPLORE_DIF_H 48
#define EXPLORE_DIF_W 250
#define EXPLORE_BTN_X 78
#define EXPLORE_BTN_Y 298
#define EXPLORE_BTN_W 310
#define EXPLORE_BTN_H 70
#define EXPLORE_BACK_Y 380
// fork: Adventure's back row: under the walk bonus, higher on the roomier journal
#define ADV_BACK_Y (advPage == 1 ? 380 : 406)
#define EXPLORE_BTN_PAD 12
uint64_t exploreMsgUntil = 0;   // fork: "too tired" toast on Explore
bool bagOpen = false;
uint8_t bagPage = 0;
#define BAG_PER_PAGE 5
ItemKey bagInfo = ITEM_NONE;   // fork: the item whose info card is open
ItemKey bagGive = ITEM_NONE;   // fork: GIVE on a card: choosing who holds it
ItemKey gStatusItem = ITEM_NONE;   // fork: a picture beside the status line (a step reward)
char bagMsg[40] = "";          // a toast over the bag: what the last item did
uint64_t bagMsgUntil = 0;
#define BAG_ROW_X 72
#define BAG_ROW_W 322
#define BAG_ROW_H 54
#define BAG_ROW_Y(i) (84 + (i) * 60)
#define BAG_BACK_Y 406   // fork: the back pill, under the page number

// A wild fight is a different fight, not a trainer fight with a flag: a ball
// works, the foe can run, and RUN is a roll rather than a certainty. Every one
// of those is asked through btlWild, so there is no second opinion about what
// kind of battle is on screen.
bool btlWild = false;
// The wild creature's durable state, kept BESIDE the Combatant because a
// Combatant carries no IVs and none of what a stored record needs. Without it a
// capture would have to re-roll the individual it just caught, and the creature
// you fought would not be the creature you kept.
int16_t wildDex = 0;
uint8_t wildLvl = 1;
uint8_t wildIv[4] = { 0, 0, 0, 0 };   // atk, def, spe, hp
bool wildShiny = false;
bool wildCaught = false;
// What a win handed over, for the settlement lines on the win screen.
ItemKey wildDrops[4] = { ITEM_NONE, ITEM_NONE, ITEM_NONE, ITEM_NONE };
uint8_t wildDropN = 0;
uint8_t btlBagPage = 0;

// Animation. Deliberately built on the thumbnails the screen already draws
// rather than on PmdMon: three PmdMon blobs are live already, and the battle
// has to stay graceful on a board with no SD at all (S_NO_SPRITES). Index 0 is
// you, 1 is the foe.
uint64_t btlLungeUntil[2] = { 0, 0 };   // acted: leans toward the opponent
uint64_t btlHitUntil[2] = { 0, 0 };     // was hit: jitters and flashes
uint16_t btlHpShown[2] = { 0, 0 };      // bars ease toward the real value
// Two streamed sprites, so the creatures can actually swing and flinch. They
// cost ~135 KB of PSRAM each on average and are freed when the fight ends. The
// player's side is NOT the global `pmd`: the active creature may be a banked
// party member rather than the live pet.
PmdMon btlPmd[2];
int16_t btlPmdDex[2] = { 0, 0 };
// A faint used to swap the next creature in instantly, inside the same call
// that resolved the turn -- which is why it felt like a jump cut. The swap is
// now deferred: the fainted one drops out of frame, and the replacement slides
// in only once the player dismisses that message.
uint64_t btlFaintUntil[2] = { 0, 0 };
uint64_t btlEnterUntil[2] = { 0, 0 };
int8_t btlSwapWho = -1;        // 0 = your side, 1 = the foe's, -1 = nothing due
#define BTL_FAINT_MS 700
#define BTL_ENTER_MS 420
// battle menu: 0 = FIGHT/POKEMON, 1 = the moves, 2 = the switch list
uint8_t btlMenu = 0;
#define BTL_LUNGE_MS 260
#define BTL_HIT_MS 420
#define BTL_MSG_MAX 8   // fork: was 6; a Tower win says its streak, a stone and up to 3 items
char btlMsg[BTL_MSG_MAX][40];
ItemKey btlMsgItem[BTL_MSG_MAX];   // fork: a picture beside the line, for an item found
uint8_t btlMsgCount = 0;   // queued lines; a tap shows the next
#define BTL_CELL_W 160
#define BTL_CELL_H 54
#define BTL_GRID_X 69
#define BTL_GRID_Y 270
#define BTL_GRID_H (BTL_CELL_H * 2 + 8)
#define BTL_CELL_X(i) (BTL_GRID_X + ((i) % 2) * (BTL_CELL_W + 8))
#define BTL_CELL_Y(i) (BTL_GRID_Y + ((i) / 2) * (BTL_CELL_H + 8))
void btlCellDrawRect(int i, int *x, int *y, int *w, int *h) {
  *x = BTL_CELL_X(i); *y = BTL_CELL_Y(i);
  *w = BTL_CELL_W; *h = BTL_CELL_H;
}

// A cell's HIT area is bigger than the cell that is drawn. On the board the two
// bottom buttons were much harder to hit than the top two: the drawn cells are
// only 44 px tall, there was an 8 px dead gap between the rows, and everything
// below the bottom row was dead too -- so a finger landing low, or a touch panel
// reading a few pixels high, missed entirely. Nothing else is tappable in this
// area while the grid is open, so the slop costs nothing.
//
// The gap between the two rows and the two columns is split down the middle, and
// the bottom row additionally claims the empty space beneath it.
#define BTL_HIT_PAD 4
// The bottom row keeps extra room downward, but not so much that it reaches the
// BACK bar below it -- the mistake made once already with BOX and CLOSE.
#define BTL_HIT_BOTTOM 6
// BACK, under the grid: the move and switch screens had no way out except
// choosing something.
// The gym list's EASY/HARD pill. It was 24 px tall, which is half a fingertip.
// Sits between the title and the first leader row. At 72 with a 44 px height it
// ran to 116 and overlapped the first row, which begins at 110 -- introduced
// when the pill was enlarged to a real tap target.
#define GYMDIF_Y 60
#define GYMDIF_H UI_TAP_MIN
#define BTL_BACK_W 190
#define BTL_BACK_H UI_TAP_MIN
#define BTL_BACK_X (233 - BTL_BACK_W / 2)
#define BTL_BACK_Y 396
#define BTL_HIT_X0(i) (BTL_CELL_X(i) - BTL_HIT_PAD)
// The far edges stop one pixel short so the four boxes TILE: the gap between
// two cells is split down the middle with no pixel left over and none shared.
#define BTL_HIT_X1(i) (BTL_CELL_X(i) + BTL_CELL_W + BTL_HIT_PAD - 1)
#define BTL_HIT_Y0(i) (BTL_CELL_Y(i) - BTL_HIT_PAD)
#define BTL_HIT_Y1(i) (BTL_CELL_Y(i) + BTL_CELL_H - 1 + \
                       ((i) / 2 ? BTL_HIT_BOTTOM : BTL_HIT_PAD))

// Which cell a point falls in, or -1. Exposed (not static) so a test can sweep
// the panel and prove there are no dead pixels between the cells -- the bug that
// made the bottom row hard to press was a gap, not a wrong rectangle.
int btlCellIndexAt(int16_t x, int16_t y);

// Used by BOTH the move grid and the switch grid. They had a copy each of the
// same rectangle test, which is exactly how two halves of one control drift.
static inline bool btlCellHit(int i, int16_t x, int16_t y) {
  return x >= BTL_HIT_X0(i) && x <= BTL_HIT_X1(i) &&
         y >= BTL_HIT_Y0(i) && y <= BTL_HIT_Y1(i);
}
// The training menu's rows (the type quiz and Lanes were removed 2026-12-17).
// Retuned rather than stretched -- at the old 56 px pitch a fourth row
// would end at y 442, and the panel is bounded by the glass, not by taste.
//
// The panel is 312 wide, so its corners sit 156 from the centre, and the BOTTOM
// pair is what binds: sqrt(233^2 - 156^2) = 173, so the panel cannot reach past
// y = 233 + 173 = 406. At 326 tall it ends at 404 and its worst corner is at
// radius 231 of 233. The first attempt at this was 332 tall and put those corners
// at 236 -- off the glass, which is the mistake the gym ladder made before
// uiSafeHalfWidthFor() existed, so the numbers above are checked rather than
// judged. Rows are UI_TAP_MIN tall with a 10 px gap.
#define TRAIN_X (CX - 156)
#define TRAIN_Y 78
#define TRAIN_W 312
#define TRAIN_H 326
#define TRAIN_ROW_H 60       // fork: three bigger rows a page (was four of UI_TAP_MIN)
#define TRAIN_ROW_GAP 10
uint8_t trainPage = 0;   // fork: which page, kept while the device runs
// Fork (ryanstiltz): the menu is PAGED, one page per stat -- its name and
// progress bar at the top, then up to four of its games as full-width rows,
// the same rows the original menu had. A row of arrows and page dots sits at the bottom; a
// horizontal swipe pages too. Rows end at y 342, and the arrows run 348..392,
// whose outer corners sit at radius 211 of 233. Games are referred to by name,
// never by index.
// Fork: the punching bag, the reaction test and the ball rally are off the
// menu (their code stays for now); each stat page has three games, as bigger
// rows, until motion games built on the gyroscope take the free slots.
enum TrainGame : uint8_t {
  TG_TILT, TG_SUMO, TG_STRIKE,                 // page 0: ATK
  TG_FISH, TG_RHYTHM, TG_CATCH,                // page 1: SPE (fishing: fork; lanes retired)
  TG_MEMORY, TG_BRACE, TG_BALANCE,             // page 2: DEF
  TG_COUNT
};
#define TRAIN_PAGES 3
#define TRAIN_PER_PAGE 3
#define TRAIN_ROW_Y(i) (TRAIN_Y + 58 + (i) * (TRAIN_ROW_H + TRAIN_ROW_GAP))
#define TRAIN_NAV_Y 348
#define TRAIN_NAV_W 52
#define TRAIN_ROWS TG_COUNT

// Settings page 2's rows. See the essay above renderClockOptions().
#define SET_ROWS 5
#define SET_ROW_H UI_TAP_MIN
#define SET_ROW_GAP 10
#define SET_ROW_Y(i) (92 + (i) * (SET_ROW_H + SET_ROW_GAP))
#define SET_ROW_INSET 16
#define SET_SOUND 0
#define SET_VOL   1
#define SET_BRIGHT 2
#define SET_LANG  3
#define SET_STEPS 4


// Today's care checklist rows. See the essay above renderPlayerGoals().
#define GOAL_ROW_H UI_TAP_MIN
#define GOAL_ROW_GAP 8
#define GOAL_ROW_Y(i) (104 + (i) * (GOAL_ROW_H + GOAL_ROW_GAP))

// las 9 especies con sprite propio en flash (respaldo sin SD): dex -> indice
int flashIdxForDex(int16_t dex) {
  static const int8_t IDX[10] = { -1, 3, 4, 5, 0, 1, 2, 6, 7, 8 };
  return (dex >= 1 && dex <= 9) ? IDX[dex] : -1;
}

#define CX 233  // centro de la pantalla redonda
#define CY 233
#define UI_R 233   // the glass is a CIRCLE, and every full-width layout must ask
#define HEADER_NAME_Y 52
#define HEADER_NAME_H 24
#define PET_CY 202  // centro vertical del sprite

// Half the usable width at row y: the chord of the panel at that height.
//
// A layout that picks ONE width for every row is wrong twice -- it wastes the
// middle, where the full 466 px is available, and it hangs the corners of its
// top and bottom rows off the glass. Both had shipped: the gym ladder drew five
// identical 326 px rows over y 110..374, where the real chord runs 448 down to
// 372. Derive it, never restate it; this is the only place the circle is solved.
int uiSafeHalfWidth(int y) {
  int dy = y - CY;
  if (dy <= -UI_R || dy >= UI_R) return 0;
  return (int)sqrtf((float)(UI_R * UI_R - dy * dy));
}

// The narrower of the two chords a box spanning y0..y1 must fit inside. A
// rounded row is widest at its vertical middle, but its CORNERS are what leave
// the circle, so it has to be sized by its worst edge rather than its centre.
int uiSafeHalfWidthFor(int y0, int y1) {
  int a = uiSafeHalfWidth(y0), b = uiSafeHalfWidth(y1);
  return a < b ? a : b;
}

// An arc segment: Arduino_GFX has no arc primitive, and building the band out
// of fillTriangle slices left 1 px diagonal seam cracks on ESP32 hardware.
// Rasterize the annular wedge + round endcaps directly into the canvas buffer
// over its tight bounding box so every arc is watertight on board and emulator.
// Angles are degrees clockwise from 12 o'clock.
void uiArc(int cx, int cy, int r, int a0, int a1, int w, uint16_t col) {
  if (a1 < a0) { int t = a0; a0 = a1; a1 = t; }
  int rad = w / 2;
  if (rad < 1) rad = 1;
  int ri = r - rad;
  if (ri < 0) ri = 0;
  int ro = r + rad;
  const int ri2 = ri * ri, ro2 = ro * ro;
  const int capLo2 = (ri > 1) ? (ri - 1) * (ri - 1) : 0;
  const int capHi2 = (ro + 1) * (ro + 1);
  const int32_t rad2_256 = (int32_t)rad * rad * 256;

  float e0 = ((float)a0 - 90.0f) * 0.01745329f;
  float e1 = ((float)a1 - 90.0f) * 0.01745329f;
  float c0 = cosf(e0), s0 = sinf(e0);
  float c1 = cosf(e1), s1 = sinf(e1);
  const int32_t ic0 = (int32_t)lroundf(c0 * 16384.0f), is0 = (int32_t)lroundf(s0 * 16384.0f);
  const int32_t ic1 = (int32_t)lroundf(c1 * 16384.0f), is1 = (int32_t)lroundf(s1 * 16384.0f);
  const int32_t cap0x16 = (int32_t)lroundf(c0 * (float)r * 16.0f);
  const int32_t cap0y16 = (int32_t)lroundf(s0 * (float)r * 16.0f);
  const int32_t cap1x16 = (int32_t)lroundf(c1 * (float)r * 16.0f);
  const int32_t cap1y16 = (int32_t)lroundf(s1 * (float)r * 16.0f);

  float minX = c0 * ri, maxX = minX, minY = s0 * ri, maxY = minY;
  auto expand = [&](float px, float py) {
    if (px < minX) minX = px;
    if (px > maxX) maxX = px;
    if (py < minY) minY = py;
    if (py > maxY) maxY = py;
  };
  expand(c0 * ro, s0 * ro);
  expand(c1 * ri, s1 * ri);
  expand(c1 * ro, s1 * ro);
  for (int k = -8; k <= 8; k++) {
    int ak = k * 90;
    if (a0 <= ak && ak <= a1) {
      float ek = ((float)ak - 90.0f) * 0.01745329f;
      expand(cosf(ek) * ro, sinf(ek) * ro);
    }
  }
  int bx0 = cx + (int)floorf(minX) - rad - 2;
  int bx1 = cx + (int)ceilf(maxX) + rad + 2;
  int by0 = cy + (int)floorf(minY) - rad - 2;
  int by1 = cy + (int)ceilf(maxY) + rad + 2;
  if (bx0 < 0) bx0 = 0;
  if (by0 < 0) by0 = 0;
  if (bx1 >= LCD_WIDTH) bx1 = LCD_WIDTH - 1;
  if (by1 >= LCD_HEIGHT) by1 = LCD_HEIGHT - 1;

  const int span = a1 - a0;
  const bool reflex = span > 180;
  const bool full = span >= 360;
  uint16_t *fb = gfx->getFramebuffer();
  for (int y = by0; y <= by1; y++) {
    const int32_t dy = y - cy;
    const int32_t dy16 = dy * 16;
    uint16_t *row = fb + (size_t)y * LCD_WIDTH;
    for (int x = bx0; x <= bx1; x++) {
      const int32_t dx = x - cx;
      const int d2 = (int)(dx * dx + dy * dy);
      bool hit = false;
      if (span > 0 && d2 >= ri2 && d2 <= ro2) {
        if (full) {
          hit = true;
        } else {
          bool ge0 = (ic0 * dy - is0 * dx) >= 0;
          bool le1 = (ic1 * dy - is1 * dx) <= 0;
          hit = reflex ? (ge0 || le1) : (ge0 && le1);
        }
      }
      if (!hit && d2 >= capLo2 && d2 <= capHi2) {
        int32_t dx0 = dx * 16 - cap0x16, dy0 = dy16 - cap0y16;
        if (dx0 * dx0 + dy0 * dy0 <= rad2_256) {
          hit = true;
        } else {
          int32_t dx1 = dx * 16 - cap1x16, dy1 = dy16 - cap1y16;
          if (dx1 * dx1 + dy1 * dy1 <= rad2_256) hit = true;
        }
      }
      if (hit) row[x] = col;
    }
  }
}

// The gesture model. Its tables and handlers live down beside uiCurrentScreen(),
// but handleTouch() and onSwipe() sit ~1000 lines above them.
// Fork: TRAINER holds the trainer card and the medals screen, OUTING holds
// Explore, Adventure and its journal, BATTLE holds the gyms and the weekly
// challenge; the rim pages across each (TILE_GROUP below).
#define TILE_COUNT 8   // TRAINER . BAG . PARTY . OUTING . [PET] . ROOM . BATTLE . DEX
#define TILE_PET 4
#define RIM_R0 186     // a drag starting outside this radius pages, not swipes
#define RIM_STEP 20    // degrees of arc per page
#define RIM_BAR_R 222  // where the arc scrollbar is drawn
// 2 to 5 o'clock. Angles are clockwise from 12, so this is the right flank --
// the top is the title's and the bottom is the tile dots'.
#define RIM_BAR_A0 55
#define RIM_BAR_A1 145

// A gym row's rectangle -- as wide as the panel allows AT ITS OWN HEIGHT, so
// the ladder bulges in the middle instead of throwing away 66 px there and
// hanging its top and bottom corners off the glass. The draw path and the tap
// path both ask this; they used to share the literals 70 and 396.
void gymRowRect(int i, int *x, int *y, int *w, int *h) {
  int ry = GYM_ROW_Y(i);
  int half = uiSafeHalfWidthFor(ry, ry + GYM_ROW_H) - GYM_ROW_INSET;
  if (x) *x = CX - half;
  if (y) *y = ry;
  if (w) *w = half * 2;
  if (h) *h = GYM_ROW_H;
}

static const uint16_t INK_K = 0x18C4;  // spriteColor('k')

// botones de icono siguiendo el arco inferior de la pantalla redonda
// (los exteriores van mas altos para no salirse del circulo)
struct Btn {
  int16_t cx, cy;
  const char *const *icon;
};
// Five across the arc: spacing tightened 62 -> 54 so the outer pair stays far
// enough in to keep its old y. Lifting them instead would have run the row into
// the ENE/HYG bars, which end at y=361 -- the buttons are 52 tall, so any centre
// above 387 overlaps them.
// Four, not five. The ball had its own icon here until it became DEFENCE's
// trainer and moved into the training menu -- at which point tapping it just
// opened the same menu the dumbbell does, two icons for one destination.
//
// They sit on the panel's curve: y = 372 - dx^2/1100, the outer pair lifted so
// the row stays on glass. At 80 px and 88 px apart the outermost reaches radius
// 220 of 233 -- the row cannot grow again without losing an icon, because four
// UI_TAP_FINGER targets need 392 px of chord and reach radius 222.
// What the creature is eating, remembered from the food picker so the animation
// can draw it (0 apple, 1 blueberry, 2 pear, 3 candy, 4 the bag's SWEET HEART).
// Not saved.
static uint8_t eatItem = 0;

#define BTN_COUNT 4
// Referred to by NAME, never by literal index. Removing the ball icon shifted
// every index by one and drawButtons() still had `i != 2` meaning LIGHT -- which
// silently made the BATH button the one that wakes the pet.
#define BTN_FOOD  0
#define BTN_LIGHT 1
#define BTN_BATH  2
#define BTN_TRAIN 3
Btn buttons[BTN_COUNT] = {
  {  92, 352, SPR_ICON_FOOD },   // comer
  { 186, 370, SPR_ICON_LIGHT },  // luz
  { 280, 370, SPR_ICON_CLEAN },  // bano
  { 374, 352, SPR_ICON_TRAIN },  // entrenar
};
// The GRAPHIC is 72 px and the HIT AREA is 94. They were the same 80 px, which
// looked heavy without actually reaching the finger floor -- the usual answer
// here is a target bigger than the thing it draws, which is what the battle
// grid and the egg pill already do. At a 94 px pitch the four hit discs are
// exactly tangent: no overlap to make a tap ambiguous, no gap to swallow one.
#define BTN_HALF 36
#define BTN_HIT 47

// grietas del huevo (pixeles 'k' sobre el sprite)
static const uint8_t CRACK1[][2] = { {15,8},{16,9},{15,10} };
static const uint8_t CRACK2[][2] = { {11,13},{12,14},{11,15},{20,12},{19,13},{20,14} };
// estrellas del modo noche
#define STAR_COUNT 40

bool wasPressed = false;
// eleccion de inicial (primera partida): Bulbasaur / Charmander / Squirtle, 3 filas
// The first-boot starter list is the FRONT of each region's starter array in
// dex.h -- not a copy of it. That array is also the pool a region's first egg
// is drawn from (pet.cpp rollInRegion), where Kanto's five deliberately include
// Pikachu and Eevee; the choice screen shows the canonical three and leaves the
// rest to the egg. starter_test pins the first three of every region, so
// reordering that array cannot silently change the first screen anyone sees.
#define STARTER_SHOWN 3
int16_t starterOf(uint8_t region, uint8_t i) {
  const RegionInfo &rg = REGIONS[region % REGION_COUNT];
  if (i >= rg.starterCount) i = 0;
  return rg.starters[i];
}
uint8_t starterCountShown(uint8_t region) {
  uint8_t n = REGIONS[region % REGION_COUNT].starterCount;
  return n < STARTER_SHOWN ? n : STARTER_SHOWN;
}

// First boot runs region -> starter. This is NOT persisted: a reset between the
// two lands back on the region, which is the harmless direction to fail in --
// nothing has been chosen yet, and pet.setRegion() is idempotent.
bool starterRegionDone = false;   // not static: starter_test drives both steps
// fork: ask for the trainer's name once. The name was always settable (tap it on the
// trainer card) but a new player never learned that, and the card read "TRAINER" for
// ever. Asked once per game: the flag lives beside the other game preferences, so a
// RESET GAME asks again and nothing else does.
static bool pwrSheetOpen();         // defined with the power sheet, further down
bool gNameAsked = true;            // false only until loaded, and while a nameless game waits to be asked
bool gNameAskOn = true;            // tests that sit idle on the pet turn it off
static void nameAskLoad() {
  Preferences p;
  if (!p.begin("tamapoke", true)) { gNameAsked = false; return; }
  gNameAsked = p.getBool("tnask", false);
  p.end();
}
static void nameAskDone() {
  gNameAsked = true;
  Preferences p;
  if (!p.begin("tamapoke", false)) return;
  p.putBool("tnask", true);
  p.end();
}
#define STARTER_ROW_Y 110
#define STARTER_ROW_H 70
#define STARTER_ROW_GAP 8
// Two random buttons, neither of which says which starter it chose: the egg
// hatches as a surprise, the same as every egg after it.
//  * Under the three rows of the starter screen: one of THAT region's three.
//  * On the region screen, where the gyms' LAN button sits elsewhere: one of the
//    canonical three of EVERY region whose sprites are on the card, all equally
//    likely. No region was chosen, so the eggs after it come from all of them.
#define STARTER_RAND_X 110
#define STARTER_RAND_W 246
#define STARTER_RAND_Y 350
#define STARTER_RAND_H 48
int16_t randomStarterIn(uint8_t region) {
  const uint8_t n = starterCountShown(region);
  return starterOf(region, n ? (uint8_t)random(n) : 0);
}
int16_t randomStarter() {
  int16_t pool[REGION_COUNT * STARTER_SHOWN];
  int n = 0;
  for (uint8_t r = 0; r < REGION_COUNT; r++) {
    if (r == REGION_ALL || !regionAvailable(r)) continue;
    for (uint8_t i = 0; i < starterCountShown(r); i++) pool[n++] = starterOf(r, i);
  }
  return n ? pool[random(n)] : starterOf(pet.region, 0);
}
// boton-CTA de evolucion (centrado, mitad de pantalla)
#define EVO_BTN_W 256
#define EVO_BTN_H 64
#define EVO_BTN_X (CX - EVO_BTN_W / 2)
#define EVO_BTN_Y 172
// boton-CTA de despedida (mas ancho: lleva el nombre + frase)
#define FAR_BTN_W 408
#define FAR_BTN_H 58
#define FAR_BTN_X (CX - FAR_BTN_W / 2)
#define FAR_BTN_Y 176

// The food popup. It had its rectangle written out twice -- once where it is
// drawn and once in the tap handler -- which is the shape that drifts the
// moment either moves, and it had to move: the home row grew up into it.
#define FEED_MENU_X 101
#define FEED_MENU_Y 236
#define FEED_MENU_W 264
#define FEED_MENU_H 64
// el CST9217 avisa por el pin INT cuando hay datos tactiles; lo usamos para no
// leer el bus I2C mientras el chip esta dormido (esa lectura se colgaba ~1s)
volatile bool gTouchIrq = false;
void IRAM_ATTR touchIsr() { gTouchIrq = true; }
uint32_t lastRender = 0;
bool gFirstFrame = true;
// proteccion del AMOLED: atenuado por inactividad
uint32_t lastInteract = 0;
uint8_t dimStage = 0;        // 0 despierto, 1 atenuado (90s), 2 casi apagado (5min)
bool gStandbyOn = false;     // fork: the standby clock is up (standby.h); set by render()

// ---------------------------------------------------------------------------
// BRIGHTNESS: the player's setting, and what the panel is actually showing.
//
// The setting is a CEILING on the automatic ladder, not a replacement for it.
// The dim stages and the sleep dimming are AMOLED protection rather than
// preferences -- a setting that overrode them would let somebody park a static
// screen at full brightness for a week -- so the level raises or lowers the
// attended brightness and the ladder still walks down from wherever that lands.
//
// gBrightLevel is persisted under "brt", exactly as the volume is under "vol",
// and BRIGHT_DEFAULT is chosen so that brightBase() returns the numbers this
// firmware has always used. An existing save has no "brt" key, reads the
// default, and behaves bit-identically -- which is the whole requirement: a
// missing setting must mean today's behaviour, never zero.
#define BRIGHT_LEVELS 10
#define BRIGHT_DEFAULT 7
uint8_t gBrightLevel = BRIGHT_DEFAULT;
// What the panel is set to RIGHT NOW. It used to be a function-local static
// inside updateBrightness(), which meant the one fact "the screen is dark" was
// unreachable from anywhere else -- and made the setting unable to take effect,
// since a level change that happened to compute the same target was cached away.
uint8_t gBrightNow = 255;

// The attended, undimmed brightness for a level. THE one place the setting turns
// into a number.
uint8_t brightBase(uint8_t level, bool usb) {
  if (level < 1) level = 1;
  if (level > BRIGHT_LEVELS) level = BRIGHT_LEVELS;
  const uint8_t v = usb ? 180 : 145;     // what it has always been at the default
  if (level >= BRIGHT_DEFAULT)
    return (uint8_t)(v + (uint16_t)(255 - v) * (level - BRIGHT_DEFAULT) /
                             (BRIGHT_LEVELS - BRIGHT_DEFAULT));
  // Below the default it scales down, with a floor: 0 belongs to the PWR button,
  // and a settings screen able to reach it could leave a player with a black
  // panel and no visible way back.
  const uint16_t lo = (uint16_t)v * level / BRIGHT_DEFAULT;
  return (uint8_t)(lo < 8 ? 8 : lo);
}

void brightLoad() {
  Preferences p;
  if (!p.begin("tamapoke", true)) return;
  uint8_t v = p.getUChar("brt", BRIGHT_DEFAULT);
  p.end();
  if (v < 1 || v > BRIGHT_LEVELS) v = BRIGHT_DEFAULT;   // junk reads as default
  gBrightLevel = v;
}

// Kept in its own namespace: it describes how the panel is mounted, not the
// game, so RESET GAME / WIPE (which clear "tamapoke") must not undo it.
#define FLIP_NS "tpdisp"
void flipLoad() {
  Preferences p;
  if (!p.begin(FLIP_NS, true)) return;   // no namespace yet: keep default (on)
  gFlip180 = p.getBool("flip", true) && FLIP_SUPPORTED;
  p.end();
}

// Fork: the colour theme (theme.h), kept beside the flip for the same reason:
// it is how you like the screen, not part of the game, so a reset keeps it.
uint8_t gTheme = 0;
uint16_t gThemeBg = 0xF77C, gThemeAccent = 0x5DCD, gThemeTrack = 0xDE97;
void themeApply(uint8_t i) {
  if (i >= UI_THEME_COUNT) i = 0;
  gTheme = i;
  gThemeBg = UI_THEMES[i].bg;
  gThemeAccent = UI_THEMES[i].accent;
  gThemeTrack = UI_THEMES[i].track;
}
void themeLoad() {
  Preferences p;
  if (!p.begin(FLIP_NS, true)) return;
  themeApply(p.getUChar("theme", 0));
  p.end();
}
void themeSet(uint8_t i) {
  themeApply(i);
  Preferences p;
  if (!p.begin(FLIP_NS, false)) return;
  p.putUChar("theme", gTheme);
  p.end();
}

void flipToggle() {
  gFlip180 = !gFlip180;
  Preferences p;
  if (!p.begin(FLIP_NS, false)) return;
  p.putBool("flip", gFlip180);
  p.end();
}

void brightSetLevel(uint8_t level) {
  if (level < 1) level = 1;
  if (level > BRIGHT_LEVELS) level = BRIGHT_LEVELS;
  gBrightLevel = level;
  gBrightNow = 255;      // force updateBrightness() to re-apply on the next pass
  Preferences p;
  if (!p.begin("tamapoke", false)) return;
  p.putUChar("brt", gBrightLevel);
  p.end();
}

// Fork: the clock's two settings (Settings > CLOCK): the time in 24 h or 12 h,
// and the standby clock on USB. Saved like the brightness, read as on when the
// key is missing (an older save), so the clock looks as it always did.
bool gClock24 = true;
bool gStandbyClock = true;
uint8_t gStandbyFace = SB_FACE_DOTS;   // fork: Settings > CLOCK > STYLE (standby.h)
uint8_t gStandbyInk = SB_INK_WHITE;
int16_t gTzMin = 0;      // fork (2026-12-29): minutes east of UTC, for the internet clock (Settings > DATE)
bool gTzSet = false;     // false until it is chosen, or guessed on the first sync: an unset zone never changes the clock by itself
bool faceEdit = false;   // fork: the face picker, full screen over Settings > CLOCK
void clockPrefsLoad() {
  Preferences p;
  if (!p.begin("tamapoke", true)) return;
  gClock24 = p.getUChar("clk24", 1) != 0;
  gStandbyClock = p.getUChar("sbclk", 1) != 0;
  gStandbyFace = p.getUChar("sbface", SB_FACE_DOTS);
  if (gStandbyFace >= SB_FACE_COUNT) gStandbyFace = SB_FACE_DOTS;
  gStandbyInk = p.getUChar("sbink", SB_INK_WHITE);
  if (gStandbyInk >= SB_INK_COUNT) gStandbyInk = SB_INK_WHITE;
  gTzSet = p.isKey("tzmin");
  gTzMin = gTzSet ? p.getShort("tzmin", 0) : 0;
  if (gTzMin < -720 || gTzMin > 840) { gTzMin = 0; gTzSet = false; }
  p.end();
}
static void tzPut(int16_t m) {
  gTzMin = m; gTzSet = true;
  Preferences p;
  if (!p.begin("tamapoke", false)) return;
  p.putShort("tzmin", m);
  p.end();
}
static void clockPrefPut(const char *key, bool on) {
  Preferences p;
  if (!p.begin("tamapoke", false)) return;
  p.putUChar(key, on ? 1 : 0);
  p.end();
}
void clock24Set(bool on) { gClock24 = on; clockPrefPut("clk24", on); }
void standbyClockSet(bool on) { gStandbyClock = on; clockPrefPut("sbclk", on); }
static void clockPrefPutU8(const char *key, uint8_t v) {
  Preferences p;
  if (!p.begin("tamapoke", false)) return;
  p.putUChar(key, v);
  p.end();
}
void standbyFaceSet(uint8_t f) { gStandbyFace = f % SB_FACE_COUNT; clockPrefPutU8("sbface", gStandbyFace); }
void standbyInkSet(uint8_t i) { gStandbyInk = i % SB_INK_COUNT; clockPrefPutU8("sbink", gStandbyInk); }
bool swallowGesture = false; // el toque que despierta no acciona nada
uint32_t holdStart = 0;     // pulsacion larga sobre el bicho
uint64_t confirmUntil = 0;  // dialogo "soltar?" activo hasta este millis
uint8_t choiceKind = 0;     // dialogo de decision: 0 ninguno, 1 evolucion, 2 despedida
uint64_t choiceUntil = 0;   // se cierra solo a este millis
int16_t tX0, tY0, tXl, tYl; // gesto en curso (inicio y ultima posicion)
uint32_t tStart = 0;
bool holdFired = false;
// Rim-drag state. Decided at touch-down: a gesture that starts outside RIM_R0
// is a scroll for its whole life, and never also resolves as a swipe or a tap.
bool rimActive = false;
bool rimMoved = false;
float rimA0 = 0;
int rimSteps = 0;

// A factory reset has emptied NVS and we are waiting to restart into a new game.
// Nothing may write the in-RAM creature back over it in the meantime.
bool saveInhibited = false;

// Flush a pending save because power is about to go away: the PWR key on its way
// to the AXP2101's hardware cut, the battery's low warning, or a software
// restart. THE single answer for all three, so the one case where it must NOT
// happen cannot be forgotten by whoever adds the fourth -- see CLAUDE.md § "A
// rule enforced in one path but not in its twin", which is a list of what
// happens when three callers each keep their own copy of a guard.
//
// Deliberately ignores the dim/off gate that the periodic autosave in loop()
// obeys. That gate exists so a ~1 s flash write is never visible mid-animation;
// a visible stutter is a far smaller price than the last few minutes of a
// creature's life.
void flushBeforePowerLoss(const char *why) {
  cmdrFlush();   // fork: a COMMANDER game changed in the last moments is not the creature's save, but it is worth the write
  if (saveInhibited || focusBlocked) return;
  if (!pet.savePending()) return;
  Serial.printf("save: flushing (%s)\n", why);
  pet.flushSave();
}

void setup() {
  Serial.setRxBufferSize(8192);  // la transferencia a SD llega en bloques de 2 KB
  Serial.begin(115200);
  // CRITICO: sin esto, Serial.print BLOQUEA el juego cuando no hay un
  // monitor serie abierto en el host (el bufer TX del USB CDC se llena
  // y nadie lo vacia) -> con timeout 0 los mensajes se descartan
  Serial.setTxTimeoutMs(0);
  Serial.printf("TamaPoke fw v%s\n", FW_VERSION);
  bootReport();   // why the last run ended, and what it was doing
  // BEFORE anything opens the game namespace or loads a creature into RAM. A
  // wipe asked for on the previous run finishes here, where there is no window
  // for the old creature to be written back over it. See save.h § RESET_NS.
  if ((resetArmed() && !resetRecover()) || !saveRecover()) {
    Serial.println("save: boot recovery failed; gameplay blocked. Keep your backup and retry after checking power.");
    while (true) delay(1000);
  }
  loadLang();  // idioma guardado (ES por defecto)
  brightLoad();  // brillo guardado (por defecto: el de siempre)
  clockPrefsLoad();   // fork: 24 h / 12 h and the standby clock
  flipLoad();    // pantalla girada 180 (por defecto: si)
  themeLoad();   // fork: the colour theme
  levelSpeedLoad();     // minutos por nivel (por defecto: 60, el juego original)
  farewellLevelLoad();  // nivel de despedida (por defecto: 73, el juego original)
  eggPreferNewLoad();   // huevos: priorizar lineas nuevas (por defecto: si)
  stepCounterLoad();    // contador de pasos: activado por defecto ("stepen")
  Wire.begin(IIC_SDA, IIC_SCL);
  // CST9217 (tactil), AXP2101 (PMU) y PCF85063 (RTC) comparten este bus I2C.
  // Red de seguridad para PMU/RTC (SensorLib NO respeta este timeout en el
  // tactil; el cuelgue del tactil dormido se resuelve gateando por INT, ver
  // handleTouch).
  Wire.setTimeOut(50);

  // CRITICO: encender la alimentacion del panel (BLDO1=OLED VDD 3.3V) ANTES de
  // inicializar el display. Si el PMU se reseteo (drenaje total), este rail
  // queda OFF y la pantalla se ve negra aunque el resto de la placa funcione.
  pmuEnablePanel();

  // QSPI a 80MHz (por defecto 40): el flush del framebuffer es el cuello de
  // botella del fps (~56ms a 40MHz). Si el panel mostrara basura, bajar a 40M.
  if (!gfx->begin(80000000)) Serial.println("gfx->begin() fallo");
  // Keep the panel dark with a cleared black framebuffer until loop() renders
  // the first real frame. PSRAM holds uninitialized data on boot, and setup()
  // still has touch retries, SD mount, and RTC catch-up to run; lighting the
  // panel here flashes garbage before the first frame appears. Setting
  // gBrightNow = 0 ensures updateBrightness() applies the player's saved level
  // right after the first frame is flushed.
  gfx->fillScreen(RGB565_BLACK);
  gfx->flush();
  gBrightNow = 0;
  panel->setBrightness(0);
  gFirstFrame = true;

  touch.setPins(TP_RESET, TP_INT);
  bool touchOk = false;
  for (int i = 0; i < 3 && !touchOk; i++) {  // a veces falla al primer intento
    touchOk = touch.begin(Wire, 0x5A, IIC_SDA, IIC_SCL);
    if (!touchOk) delay(150);
  }
  if (!touchOk) Serial.println("CST9217 no detectado");
  // begin() deja el chip en modo comando (lee la identidad y no sale);
  // hace falta un reset por hardware para que vuelva a reportar toques
  touch.reset();
  touch.setMaxCoordinates(LCD_WIDTH, LCD_HEIGHT);
  touch.setMirrorXY(true, true);  // el panel esta montado girado 180 grados
  // INT activo-bajo: salta cuando hay datos. Gatea las lecturas I2C (ver loop)
  pinMode(TP_INT, INPUT_PULLUP);
  attachInterrupt(digitalPinToInterrupt(TP_INT), touchIsr, FALLING);

  party.begin();
  if (!party.box.data()) {
    Serial.println("save: box allocation failed; gameplay blocked. Check OPI PSRAM configuration.");
    while (true) delay(1000);
  }
  bag.begin();
  pet.begin();
  towerBindPet(&pet);   // fork: player-wide, like the badges
  towerBegin();
  challengeBegin();
  roomBindPet(&pet);    // fork: the room's dolls and rewards read the player's progress
  dollsMigrate(pet, party);   // fork: once, for a save from before farewells gave dolls
  roomBegin();
  martBegin();   // fork: the Poke Mart
  cmdrBoot();    // fork: COMMANDER: a game left open reopens, with care still on hold for the offline minutes below
  // AFTER pet.begin(), because it compares against the pet checkpoint's loaded
  // generation, and BEFORE syncClock() below, so offline progression is applied
  // to whichever creature the swap actually settled on.
  focusRecover();
  partyFitBoot();   // fork: the live pet holds one of the six seats
  sdBegin();
  thumbs.load();
  roomArtLoad();   // fork: the room's furniture pictures live on the card

  // reloj real: aplica el tiempo que estuvo apagado
  rtcBegin();
  batBegin();
  pwrSetup();
  imuBegin();
  imuSetEnabled(gStepCounterEnabled);
  uint32_t e = rtcEpoch();
  if (e == 0) {
    // CLOCK_EPOCH_FLOOR, not a literal: the same number is what clockVerdict()
    // treats as the earliest real time, and two copies of it would let the seed
    // drift below the floor that judges it.
    rtcSetEpoch(CLOCK_EPOCH_FLOOR);  // RTC virgen: semilla (la hora absoluta da
    e = rtcEpoch();                  // igual, solo importan las diferencias)
    Serial.println("RTC sin hora: sembrado, sin progresion offline esta vez");
  }
  if (!focusBlocked) pet.syncClock(e);

  audioBegin();  // ES8311 + I2S + amplificador (suena un jingle de arranque)

  // After everything has loaded, so the figure reflects a real save rather than
  // an empty one. A full partition is erased WHOLE by the core on the next boot,
  // so this number trending down over a soak test is the only warning there is.
  nvsReport("boot");
  gNvsLow = nvsLowOnSpace();

  // Covers the SOFTWARE restarts -- ESP.restart() after an IMPORT, and the one
  // the serial console does. It does NOT cover the AXP2101's 4-second hardware
  // power-off, which tells the firmware nothing at all; that is what the
  // long-press flush in loop() is for.
  esp_register_shutdown_handler([]() { flushBeforePowerLoss("shutdown"); });

  nuInit(FW_VERSION, batPercent, batCharging);
  nuPackHooks([](const char *f) { return sdReady && roomPackWanted(f); }, roomPackFits);   // (no card: nowhere to put it)   // fork (2026-12-29): furniture packs over the air   // fork: the radio stays off until the player asks
  nameAskLoad();
  meetStoreLoad();   // fork: the friends list and this board's id
  lastInteract = millis();
}

// A sprite pack is streaming in over USB. The game stands aside -- no game frames,
// no taps, no per-file sprite reload or region rescan -- so the board spends its
// time on the card. Never over a fight or a minigame: their render paths pump the
// link and apply training, so those keep the old, slower behaviour.
bool transferMode() {
  return sdTransferAt && millis() - sdTransferAt < SD_TRANSFER_IDLE_MS &&
         !battleOpen && !lan.live() && !gameOpen && !sackOpen && !spdOpen &&
         !forkGameOpen();
}

// carga/descarga el sprite de SD cuando cambia la especie
void ensureMon() {
  bool sdReload = sdDirty && !transferMode();
  if (pet.speciesId == monFor && monShinyFor == pet.shiny && !sdReload) return;
  sdDirty = false;
  // A NEW CREATURE IS ON THE PANEL: let it speak. This one hook covers hatching,
  // evolving and swapping the focused creature, because all three arrive here --
  // which is better than three call sites that could drift apart.
  //
  // monFor starts at -2, the "nothing loaded yet" sentinel, and that case is
  // deliberately silent: a cry on every boot is a device that shouts when you turn
  // it on. -1 is an egg, which has no voice either.
  if (monFor != -2 && pet.speciesId >= 1 && pet.speciesId != monFor)
    audioCry(pet.speciesId);
  monFor = pet.speciesId;
  monShinyFor = pet.shiny;
  mon.unload();
  pmd.unload();
  beh.x = beh.targetX = 233;
  beh.mode = 0;
  beh.until = 0;
  if (pet.speciesId >= 1 && pet.speciesId <= DEX_COUNT) {
    pmd.load(pet.speciesId, pet.shiny);          // principal: PMD
    if (!pmd.loaded) mon.load(pet.speciesId, pet.shiny);  // respaldo: B/N
  }
}

void loop() {
  if (focusBlocked) {
    focusRecover();
    render();
    gFirstFrame = false;
    updateBrightness(millis());
    delay(20);
    return;
  }
  uint32_t now = millis();
  pet.update(now);

  // fork: over-the-air updates. A new build proves itself after a few seconds (or the
  // bootloader returns to the old one); the radio runs only while the UPDATES page is open.
  nuBootHealthy(now);
  cmdrTick(now);   // fork: COMMANDER: care on hold while it is open, and the game written a moment after a change
  // fork: a game with no trainer name is asked for one, once, when the pet is on show and
  // nothing else is under way
  if (!gNameAsked && gNameAskOn && now > 6000) {
    if (pet.trainerName[0]) nameAskDone();   // an older save that already has one
    else if (!pet.awaitingStarter() && pet.ceremony == CER_NONE && !screenOff &&
             uiCurrentScreen() == SCR_MAIN && !pwrSheetOpen() && now - lastInteract > 2500) {
      nameAskDone();
      openKeyboardFor(KB_TRAINER);
      sfxPlay(SFX_TAP);
    }
  }
  friendsTick(now);   // fork: the radio of the friends page, only while it is open
  {
    dateNetTick();   // fork: a time the server gave (Settings > DATE > SYNC, or any update check)
    const bool onUpdates = clockOpen && (clockPage == 5 || clockPage == 6);   // both pages may have the radio on
    if (updPick && !onUpdates) { updPick = false; nuScanEnd(); }   // left the page: the scan's radio goes off
    if (updPick) nuScanCount();                                     // finishes a scan (and the radio's power-down) promptly
    if (nuBusy()) { if (onUpdates) lastInteract = now; else nuCancel(); }
    else if (!onUpdates && nuStatus().state != NU_IDLE && nuStatus().state != NU_DONE && nuStatus().state != NU_PACKS_DONE) nuReset();
  }

  // fork: furniture for what has been done since (and, the first time, the
  // starter kit and everything an old save has already earned)
  static uint32_t roomChk = 0;
  if (now - roomChk > 2000 && !battleOpen && !pickOpen) { roomChk = now; roomRewardTick(); bellTick(); }

  // The link is pumped here rather than from the LAN screen, because it has to
  // keep running through the battle too: linkNowPoll() drains what the radio
  // parked on the WiFi task, and tick() is what resends a lost packet and gives
  // up on a peer that has gone quiet.
  if (lan.live()) {
    linkNowPoll();
    lan.tick(now);
  }

  // avisa con un sonido cuando el bicho pasa a estar listo para evolucionar
  // (incluye el caso de cumplir al despertar). canEvolveNow es false durmiendo.
  static bool wasEvoReady = false;
  bool evoReady = pet.wantEvolveButton();
  if (evoReady && !wasEvoReady) sfxPlay(SFX_MEDAL);
  wasEvoReady = evoReady;
  // aviso sombrio cuando el bicho esta a punto de escaparse por abandono
  static bool wasRunReady = false;
  bool runReady = pet.canRunawayNow();
  if (runReady && !wasRunReady) sfxPlay(SFX_DENY);
  wasRunReady = runReady;

  handleTouch();
  handleSerial();
  ensureMon();

  // A sprite pack can arrive long after the card was mounted: the web installer
  // streams it over PUT into the FIRMWARE THAT IS ALREADY RUNNING. gRegionArt was
  // computed once in sdBegin(), so without this the region a player just spent ten
  // minutes downloading stayed greyed out reading NEEDS PACK until they rebooted --
  // indistinguishable, from the player's side, from the download having failed.
  // Quietly, because the host is still parsing this serial stream -- and once per
  // transfer rather than after every file, which cost 27 lookups in /mons each time.
  if (sdArtDirty && !transferMode()) {
    sdArtDirty = false;
    sdScanRegionArt(false);
  }
  // The same, for the gallery: thumbs.bin is read in setup(), so a copy that arrived
  // over PUT drew nothing new until a restart.
  if (sdThumbsDirty && !transferMode()) {
    sdThumbsDirty = false;
    thumbs.load();
  }
  // fork: and the room's art, so a fresh copy works without a restart
  if (sdRoomArtDirty && !transferMode()) {
    sdRoomArtDirty = false;
    roomArtLoad();
  }
  {   // fork (2026-12-29): a furniture pack the updater downloaded and checked: onto the card, here, never on the network task
    char fn[40]; uint8_t *blob; size_t bn;
    while (nuPackTake(fn, sizeof(fn), &blob, &bn)) { roomPackFileWrite(fn, blob, bn); free(blob); }
  }

  // A farewell or release just finished: the creature is waiting for a slot.
  // With room it simply joins; with a full party the player is taken straight
  // to the party screen to choose who it replaces, or to let it go.
  if (pet.endedKind != CER_NONE && !partyPick && party.writable()) {
    // party first, then the box; only a full box makes it your choice
    if (!handoverStored) {
      if (party.firstFree() >= 0) handoverStored = party.add(pet.endedMon);
      else if (party.boxFirstFree() >= 0) handoverStored = party.boxAdd(pet.endedMon);
    }
    if (handoverStored) {
      PartyMon ended = pet.endedMon;
      if (clearHandover()) {
        snprintf(partyBannerName, sizeof(partyBannerName), "%s",
                 ended.nick[0] ? ended.nick : DEX_TBL[ended.dex].name);
        partyBannerUntil = deadlineIn(3500);
        sfxPlay(SFX_MEDAL);
      }
    } else if (party.saveHealthy() && party.writable() &&
               party.isFull() && party.boxFirstFree() < 0) {
      partyPick = true;
      partyOpen = true;
      menuOpen = false;
    }
  }

  // El PMU late sus interrupciones: se leen TODAS de una vez (pwrPoll) y los
  // accesores de abajo consumen lo que vio. Ver rtcbat.cpp: dos sondeos
  // independientes se borrarian los bits el uno al otro.
  // Fork: every 60 ms, not 250, so the two clicks of a double-click arrive as
  // two short-press interrupts rather than one latched bit.
  static uint32_t lastPwr = 0;
  if (now - lastPwr > 60) {
    lastPwr = now;
    pwrPoll();
    pwrButton(pwrClassify(gPwrClicks, now, pwrShortPressed()), now);
    // The hold is on its way to the AXP2101's own power-off, and the firmware
    // gets no second warning. Flush NOW, ignoring the dim/off gate below: that
    // gate exists so a ~1 s flash write is never visible mid-animation, and a
    // visible stutter is a much smaller price than the last few minutes of a
    // creature's life. Same for the battery's low warning.
    if (pwrLongPressed()) flushBeforePowerLoss("pwr long press");
    if (batLowWarning()) flushBeforePowerLoss("battery low");
  }

  static StepDetector stepper;
  if (gStepCounterEnabled || tiltOpen || balOpen || fishOpen) {
    float ax, ay, az;
    if (fishOpen) {   // fork: fishing reads the gyroscope too
      float gx, gy, gz;
      if (imuReadGyro(gx, gy, gz)) fishFeedGyro(gx, gy, gz);
    }
    if (imuReadAccel(ax, ay, az)) {
      if (tiltOpen || balOpen) tiltFeedAccel(ax, ay, now);
      if (fishOpen) fishFeedAccel(ax, ay, az);
      if (gStepCounterEnabled) pet.addSteps(stepper.feed(ax, ay, az, now));
    }
  }
  if (gStepCounterEnabled) {
    uint8_t stepMs = pet.claimSteps(bagStepDrop);
    if (stepMs && !screenOff && !pet.sleeping)
      sfxPlay(stepMs >= STEP_MS_COUNT ? SFX_MEDAL : SFX_HEART);
  } else {
    stepper.reset();
  }

  // On the first pass after boot, flush the first real frame while the panel
  // is still dark so updateBrightness() lights straight onto rendered content.
  if (gFirstFrame) {
    gFirstFrame = false;
    lastRender = now;
    render();
  }

  updateBrightness(now);

  // Stop any jukebox loop when the screen goes dark or the companion sleeps,
  // and mirror audible playback onto Pet so it dances and gains listening joy.
  if (audioCurrentTrack() != 0xFF && (screenOff || pet.sleeping)) audioMusic(MUS_NONE);
  pet.musicOn = jukeAudible();

  // Battery at the safe limit (no USB): save the pet and power the PMU off before the cell
  // drops further; the RTC keeps the time. See batcurve.h.
  if (batShouldShutdown() && !usbPresentNow()) {
    flushBeforePowerLoss("battery cutoff");
    panel->setBrightness(0);
    batPowerOff();
  }

  // vuelca el autoguardado periodico SOLO con la pantalla atenuada/apagada o
  // durmiendo: la escritura a NVS congela ~1s ambos cores (caché de flash off),
  // y aqui no hay animacion que se corte ni dedo esperando respuesta. Con 90s
  // de inactividad la pantalla ya atenua, asi que se vuelca enseguida; el uso
  // activo persiste igual por los guardados de cada accion (comer/jugar/...).
  if (pet.savePending() && (screenOff || dimStage >= 1 || pet.sleeping)) {
    pet.flushSave();
  }

  // anota la hora real cada 30 s (se persiste en cada save del juego)
  static uint32_t lastClock = 0;
  if (now - lastClock > 30000) {
    lastClock = now;
    uint32_t e = rtcEpoch();
    if (e) pet.lastSeenEpoch = e;
  }
  advLoopTick();

  // latido de salud cada 5 min (para el soak test; se descarta si no hay monitor)
  static uint32_t lastHealth = 0;
  if (now - lastHealth > 300000) {
    lastHealth = now;
    Serial.printf("HEALTH up=%lus heap=%u min=%u save=%s collection=%s pmu_err=%u\n",
                  (unsigned long)(now / 1000), ESP.getFreeHeap(),
                  ESP.getMinFreeHeap(), pet.saveHealthy() ? "ok" : "BROKEN",
                  party.saveHealthy() ? "ok" : "BROKEN",
                  (unsigned)pmuReadErrors());
    // NVS headroom rides the same heartbeat as the heap, and for the same
    // reason: the value on its own says little, the trend over a soak says
    // everything. See nvsinfo.cpp for what running out costs.
    nvsReport("health");
    gNvsLow = nvsLowOnSpace();
  }

  // 85 ms en juego/saco: margen seguro para que el redibujado no pise el envio
  // DMA del frame anterior (a 40-65 ms solapaba y causaba flashes negros; con
  // sprites grandes el dibujo tarda mas, asi que se deja colchon)
  //
  // WITH THE PANEL DARK THE CADENCE STRETCHES; IT DOES NOT STOP. Skipping
  // render() outright is the obvious optimisation and it is wrong, because this
  // sketch advances real state inside its render paths: renderBattle() pumps the
  // LAN turn (btlLinkPoll), renderGame/renderSack/renderSpeed are what APPLY a
  // finished session's training and close it, renderGallery consumes
  // galleryDirty, and four modal timers -- the food menu, the release confirm,
  // the choice dialog and the party banner -- only expire in render(). Returning
  // early would freeze a linked fight, silently discard a training session, and
  // strand a dialog open until something else redrew.
  //
  // So the frame still happens, just far less often, and anything with motion or
  // a peer waiting on it keeps its full rate.
  PowerCtx pc = {};
  pc.idleMs = idleSince(now, lastInteract);
  pc.screenOff = screenOff;
  pc.sleeping = pet.sleeping;
  pc.gameOpen = gameOpen || sackOpen || spdOpen || forkGameOpen() || battleOpen || (cmdrOpen && cmdrFingerDown());
  pc.usb = usbPresent();
  pc.charging = batCharging();
  pc.batPct = batPercent();
  pc.stepActive = gStepCounterEnabled && imuPresent();
  uint32_t period = frameIntervalMs(pc);
  if (gStandbyOn) period = 500;   // fork: the standby clock: the creature still breathes, slowly
  if (screenOff && !battleOpen) period = 500;   // dark panel: the frame stretches, it does not stop (see above)
  if (period == 0) period = 500;
  // The one pause, and transferMode() already excludes the fights and minigames above.
  if (transferMode()) period = 1000;
  batSetPollMs(powerCacheMs(pc));
  if (now - lastRender >= period) {
    lastRender = now;
    render();
  } else if (!transferMode() && !battleOpen && lightSleepAllowed(pc) && !usbPresentNow()) {
    // Battery only, screen dark or nearly: sleep the CPU between frames. A touch (TP_INT)
    // or the timer wakes it. Never on USB (the serial port would vanish) or mid-transfer.
    cpuLightSleep(lightSleepMs(pc));
  } else {
    delay(idleDelayMs(pc));
  }
}

#define SLEEP_DIM_MS 20000UL   // fork: untouched this long while it sleeps, the screen dims
// brillo segun sueno + inactividad (proteccion del AMOLED)
void updateBrightness(uint32_t now) {
  // los eventos visibles despiertan la pantalla solos
  if (pet.evolving() || pet.ceremony || pet.eating() || pet.showHeart()) {
    lastInteract = now;
  }
  // `now` was captured at the top of loop(), before handleTouch() stamped
  // lastInteract with a fresh millis() after the CST9217 I2C read. Unsigned
  // subtraction wrapped a few negative ms into ~4.29e9 -> dimStage 2
  // (brightness 8) on every press and release. Clamp negative deltas to 0.
  uint32_t idle = (int32_t)(now - lastInteract) > 0 ? (now - lastInteract) : 0;
  dimStage = (idle > 300000) ? 2 : (idle > 90000) ? 1 : 0;
  const uint8_t base = brightBase(gBrightLevel, usbPresent());
  // fork (2026-12-19): a sleeping creature dims the screen, but only once it has been left
  // alone a short while (SLEEP_DIM_MS, much sooner than the awake 90 s): a touch brings the
  // normal brightness back, so settings and other pages can be read while it sleeps.
  uint8_t target = (pet.sleeping && idle > SLEEP_DIM_MS) ? 25 : base;
  if (dimStage == 1) target = pet.sleeping ? 10 : 60;
  else if (dimStage == 2) target = 8;
  // fork: the standby clock stays readable, past both dim stages (dimmer at night)
  if (gStandbyOn) target = pet.sleeping ? 25 : 70;
  // The setting is a CEILING. Without this a low level would still be overridden
  // upwards by the dim ladder's own numbers -- at level 1 the base is ~20 and
  // dimStage 1's flat 60 would make an idle screen BRIGHTER than an attended one.
  if (target > base) target = base;
  {
    PowerCtx bc = {};
    bc.usb = usbPresent(); bc.charging = batCharging(); bc.batPct = batPercent();
    if (batteryCritical(bc) && target > 60) target = 60;
    else if (batteryLow(bc) && target > 100) target = 100;
  }
  if (screenOff) target = 0;
  if (target != gBrightNow) {
    gBrightNow = target;
    panel->setBrightness(target);
  }
}

// ---------- consola serie (provision de SD + depuracion) ----------

// The values are what dex.h stores in `DexEntry::biome`, plus BIOME_GRAVEYARD
// for Ghost-type species (from crenberries428/TamaPoke, MIT).
enum Biome : uint8_t {
  BIOME_MEADOW, BIOME_BEACH, BIOME_FOREST, BIOME_VOLCANO, BIOME_MOUNTAIN, BIOME_SNOW, BIOME_GRAVEYARD,
  BIOME_COUNT
};

// Debug override set by the BIOME console command; -1 = follow the species.
int8_t gBiomeOverride = -1;

void handleSerial() {
  if (!Serial.available()) return;
  String line = Serial.readStringUntil('\n');
  line.trim();
  if (line.length() == 0) return;
  if (sdSerialCommand(line)) return;
  if (nuConsole(line)) return;   // fork: NETSET / NETCHECK / NETINSTALL ...

  if (line == "HATCH") {
    pet.eggTap(); pet.eggTap(); pet.eggTap();
    Serial.println("DONE");
  } else if (line.startsWith("SPEC ")) {
    int n = line.substring(5).toInt();
    if (n >= 1 && n <= DEX_COUNT) {
      pet.prevSpeciesId = pet.speciesId;
      pet.speciesId = n;
      Serial.printf("especie #%d %s\n", n, DEX_TBL[n].name);
    }
    Serial.println("DONE");
  } else if (line.startsWith("BIOME ")) {
    int n = line.substring(6).toInt();
    if (n >= 0 && n < BIOME_COUNT) {
      gBiomeOverride = (int8_t)n;
      Serial.printf("biome %d\n", n);
    }
    Serial.println("DONE");
  } else if (line.startsWith("LVL ")) {
    // level() is 1 + age/rate, so the age for level N is (N-1) rates -- this
    // used to set N and hand back N+1, which is a poor thing for a command
    // named LVL to do when it is what every balance check is anchored on.
    long want = line.substring(4).toInt();
    if (want < 1) want = 1;
    if (want > MAX_LEVEL) want = MAX_LEVEL;
    pet.ageMinutes = (uint32_t)(want - 1) * MINUTES_PER_LEVEL;
    pet.saveNow();
    Serial.printf("lvl=%u\n", pet.level());
  } else if (line == "STEPS ON") {
    setStepCounter(true);
    Serial.println("steps_enabled=1");
  } else if (line == "STEPS OFF") {
    setStepCounter(false);
    Serial.println("steps_enabled=0");
  } else if (line.startsWith("STEPS ")) {
    long want = line.substring(6).toInt();
    if (want < 0) want = 0;
    if (want > STEP_MAX) want = STEP_MAX;
    pet.setStepsToday((uint32_t)want);
    pet.saveNow();
    Serial.printf("steps=%lu\n", (unsigned long)pet.stepsToday());
  } else if (line == "STEPS") {
    Serial.printf("steps=%lu enabled=%u claim=%u\n", (unsigned long)pet.stepsToday(),
                  gStepCounterEnabled ? 1 : 0, (unsigned)pet.stepClaim);
  } else if (line == "MAX" && gEmuDebug) {
    // MAX: the fully-raised creature, in one command. LVL 100 + IV 31 x4 + TR at
    // the ceiling + no care mistakes, which is otherwise four commands in the
    // right order -- TR has to come after IV, because trMaxFor() is what caps it.
    //
    // EMULATOR ONLY, gated on gEmuDebug. Not because it is dangerous but because
    // it is not earned: this is a game about raising something slowly, and a
    // one-word cheat on a board would be a way to skip the whole point of it by
    // accident. The board still compiles this; see the flag's note.
    //
    // Deliberately BEFORE any startsWith("MA...") branch would go, and an exact
    // match, so it cannot shadow a future command.
    pet.ivAtk = pet.ivDef = pet.ivSpe = pet.ivHp = 31;
    pet.trAtk = pet.trMaxAtk();
    pet.trDef = pet.trMaxDef();
    pet.trSpe = pet.trMaxSpe();
    pet.ageMinutes = (uint32_t)(MAX_LEVEL - 1) * MINUTES_PER_LEVEL;
    pet.careMistakes = 0;
    pet.relearnFromLevel();          // a level 100 creature knows level 100 moves
    pet.saveNow();
    Serial.printf("lvl=%u iv=31/31/31/31 tr=%u/%u/%u\n", pet.level(),
                  pet.trAtk, pet.trDef, pet.trSpe);
    Serial.println("DONE");
  } else if (line.startsWith("MISS ")) {
    // MISS <n>: sets the care mistakes -- "descuidos", the desc= on STATS.
    // Each one pushes every evolution threshold up a level, so a creature that
    // was neglected early evolves late; MISS 0 forgives that. Its sibling
    // commands are IV, TR and LVL.
    long m = line.substring(5).toInt();
    if (m < 0) m = 0;
    if (m > 255) m = 255;
    pet.careMistakes = (uint8_t)m;
    pet.saveNow();
    Serial.printf("desc=%u\n", pet.careMistakes);
  } else if (line.startsWith("TR ")) {
    // TR <atk> <def> <spe>: sets the TRAINING (this game's EVs), for testing a
    // fully-raised creature without playing the minigames for an hour. Each is
    // clamped to trMaxFor(iv), the same IV-bound ceiling the games enforce, so
    // this cannot produce a creature the player could not have raised.
    int v[3] = { 0, 0, 0 };
    int n = sscanf(line.c_str() + 3, "%d %d %d", &v[0], &v[1], &v[2]);
    if (n >= 1) {
      int a = v[0], d = (n >= 2) ? v[1] : v[0], e = (n >= 3) ? v[2] : v[0];
      pet.trAtk = (uint8_t)(a < 0 ? 0 : (a > pet.trMaxAtk() ? pet.trMaxAtk() : a));
      pet.trDef = (uint8_t)(d < 0 ? 0 : (d > pet.trMaxDef() ? pet.trMaxDef() : d));
      pet.trSpe = (uint8_t)(e < 0 ? 0 : (e > pet.trMaxSpe() ? pet.trMaxSpe() : e));
      pet.saveNow();
    }
    Serial.printf("tr=%u/%u/%u topes=%u/%u/%u\n", pet.trAtk, pet.trDef, pet.trSpe,
                  pet.trMaxAtk(), pet.trMaxDef(), pet.trMaxSpe());
  } else if (line.startsWith("IV ")) {
    // IV <fue> <def> <vel> <vit>: fija los valores individuales (pruebas).
    // Con "IV 31 31 31 31" se ve el techo; con "IV 8 8 8 8" el suelo.
    int v[4] = { 16, 16, 16, 16 };
    int n = sscanf(line.c_str() + 3, "%d %d %d %d", &v[0], &v[1], &v[2], &v[3]);
    if (n >= 1) {
      for (int i = 0; i < 4; i++) v[i] = v[i] < 0 ? 0 : (v[i] > 31 ? 31 : v[i]);
      pet.ivAtk = v[0];
      pet.ivDef = (n >= 2) ? v[1] : v[0];
      pet.ivSpe = (n >= 3) ? v[2] : v[0];
      pet.ivHp = (n >= 4) ? v[3] : v[0];
      if (pet.trAtk > pet.trMaxAtk()) pet.trAtk = pet.trMaxAtk();
      if (pet.trDef > pet.trMaxDef()) pet.trDef = pet.trMaxDef();
      if (pet.trSpe > pet.trMaxSpe()) pet.trSpe = pet.trMaxSpe();
    }
    pet.saveNow();   // IV used to change RAM only and never write
    Serial.printf("iv=%u/%u/%u/%u topes=%u/%u/%u\n", pet.ivAtk, pet.ivDef,
                  pet.ivSpe, pet.ivHp, pet.trMaxAtk(), pet.trMaxDef(), pet.trMaxSpe());
    Serial.println("DONE");
  } else if (line.startsWith("TIME ")) {
    uint32_t e = (uint32_t)line.substring(5).toInt();
    rtcSetEpoch(e);
    pet.setClock(e);
    Serial.printf("rtc=%u\n", rtcEpoch());
    Serial.println("DONE");
  } else if (line.startsWith("RTCSET ")) {  // solo RTC (simular apagados en pruebas)
    rtcSetEpoch((uint32_t)line.substring(7).toInt());
    Serial.printf("rtc=%u\n", rtcEpoch());
    Serial.println("DONE");
  } else if (line == "TIME") {
    Serial.printf("rtc=%u\n", rtcEpoch());
    Serial.println("DONE");
  } else if (line == "GAL") {
    galleryOpen = !galleryOpen;
    galleryDetail = 0;
    galleryDirty = true;
    if (!galleryOpen) galleryPmd.unload();
    Serial.println("DONE");
  } else if (line == "EGGS") {
    // simula 20 tiradas de huevo (no cambia el estado del juego)
    for (int i = 0; i < 20; i++) {
      int16_t d = pet.pickEggSpecies();
      Serial.printf("%d:%s(r%u) ", d, DEX_TBL[d].name, DEX_TBL[d].rarity);
    }
    Serial.println();
    Serial.println("DONE");
  } else if (line == "BAG") {
    for (uint8_t i = 0; i < bag.distinctCount(); i++) {
      ItemKey k = bag.keyAt(i);
      Serial.printf("%u:%s x%u\n", k, itemEntry(k).name, bag.count(k));
    }
    Serial.println("DONE");
  } else if (line.startsWith("GIVE ")) {
    // GIVE <key> [n]: stock the bag, so catching can be exercised without
    // grinding wild wins first.
    int key = 0, n = 1;
    if (sscanf(line.c_str() + 5, "%d %d", &key, &n) >= 1 &&
        itemValid((ItemKey)key)) {
      uint8_t got = bag.add((ItemKey)key, (uint8_t)(n > 0 ? n : 1));
      Serial.printf("%s x%u (+%u)\n", ITEM_TBL[key].name,
                    bag.count((ItemKey)key), got);
    } else {
      Serial.println("bad item");
    }
    Serial.println("DONE");
  } else if (line == "WILD" || line == "WILD HARD") {
    bool hard = (line == "WILD HARD");
    if (startWildBattle(currentExploreRegion(), hard))
      Serial.printf("wild %s Lv.%u%s iv=%u/%u/%u/%u\n", DEX_TBL[wildDex].name,
                    wildLvl, wildShiny ? " *SHINY*" : "",
                    wildIv[0], wildIv[1], wildIv[2], wildIv[3]);
    else
      Serial.println("no encounter (egg, ceremony, or no sprite pack)");
    Serial.println("DONE");
  } else if (line.startsWith("FOCUS ")) {
    // FOCUS <slot>: swap the creature on the main screen with a party slot,
    // which is the console half of the MAKE ACTIVE button.
    int s = -1;
    if (sscanf(line.c_str() + 6, "%d", &s) == 1 && s >= 0 && s < PARTY_SLOTS &&
        !party.slots[s].empty()) {
      if (focusSwap((uint8_t)s))
        Serial.printf("raising %s Lv.%u\n", DEX_TBL[pet.speciesId].name, pet.level());
      else Serial.println("FOCUS SAVE FAIL");
    } else {
      Serial.println("empty or out of range");
    }
    Serial.println("DONE");
  } else if (line.startsWith("EGG ")) {
    // EGG <dex> [shiny]: hatch a chosen species right now. The legendary and
    // shiny IV guarantees only apply at hatch time, so this is the only way to
    // exercise them on hardware (SHINY below just toggles the flag afterwards).
    int dex = 0, sh = 0;
    int n = sscanf(line.c_str() + 4, "%d %d", &dex, &sh);
    if (n >= 1 && dex >= 1 && dex <= DEX_COUNT) {
      pet.dbgHatchAs(dex, sh != 0);
      Serial.printf("%s%s iv=%u/%u/%u/%u\n", DEX_TBL[dex].name,
                    pet.shiny ? " *SHINY*" : "", pet.ivAtk, pet.ivDef,
                    pet.ivSpe, pet.ivHp);
    }
    Serial.println("DONE");
  } else if (line.startsWith("BATTLE")) {
    // BATTLE <dex> [level] -- the only way in until the trainer roster exists
    int dex = 0, lvl = 0;
    int n = sscanf(line.c_str() + 6, "%d %d", &dex, &lvl);
    if (n >= 1 && dex >= 1 && dex <= DEX_COUNT) {
      startBattle(dex, lvl > 0 ? (uint8_t)lvl : pet.level());
      Serial.printf("battle vs %s Lv.%u\n", DEX_TBL[dex].name, btlFoe.level);
    } else {
      Serial.println("uso: BATTLE <dex> [nivel]");
    }
    Serial.println("DONE");
  } else if (line == "SHINY") {  // alterna shiny del actual (pruebas)
    pet.shiny = !pet.shiny;
    Serial.printf("shiny=%d\n", pet.shiny);
    Serial.println("DONE");
  } else if (line.startsWith("NICK ")) {
    pet.rename(line.substring(5).c_str());
    Serial.printf("nick=%s\n", pet.nick);
    Serial.println("DONE");
  } else if (line == "CAREDAY") {  // simula un dia nuevo cuidado (pruebas)
    pet.setClock(pet.lastSeenEpoch + 86400);
    pet.caress();
    Serial.printf("streak=%u bond=%u medals=0x%X\n", pet.streak, pet.bond, pet.medals);
    Serial.println("DONE");
  } else if (line == "BYE") {
    pet.startFarewell();
    Serial.println("DONE");
  } else if (line == "RUN") {
    pet.startRunaway();
    Serial.println("DONE");
  } else if (line == "BEEP") {
    sfxPlay(SFX_HATCH);  // prueba de audio
    Serial.println("DONE");
  } else if (line == "MUSIC") {
    for (uint8_t i = 0; i < audioTrackCount(); i++)
      Serial.printf("%u %s\n", i, audioTrackName(i));
    Serial.println("DONE");
  } else if (line == "MUSIC OFF") {
    audioMusic(MUS_NONE);
    Serial.println("DONE");
  } else if (line.startsWith("MUSIC ")) {
    const char *arg = line.c_str() + 6;
    int t = atoi(arg);
    if (*arg < '0' || *arg > '9' || t >= audioTrackCount()) { Serial.println("MUSIC ?"); return; }
    if (!audioEnabled()) Serial.println("sound is OFF in settings");
    audioPlayTrack((uint8_t)t);
    Serial.printf("playing %s\n", audioTrackName((uint8_t)t));
  } else if (line == "TUNES" || line == "TUNES ALL") {
    if (line == "TUNES ALL") { pet.tunes = (uint16_t)((1u << TUNE_COUNT) - 1); pet.saveNow(); }
    for (uint8_t t = 0; t < TUNE_COUNT; t++)
      Serial.printf("%u %s %s\n", t, audioTrackName(t), pet.tuneUnlocked(t) ? "OPEN" : "locked");
    Serial.println("DONE");
  } else if (line == "ABANDON") {
    pet.dbgRunawayReady();  // fuerza el estado "lista para escaparse" (test del boton)
    Serial.println("DONE");
  } else if (line == "EXPORT") {
    // Prints the whole save as a block of IMPORT commands. Pasting that block
    // back is the restore -- there is no separate format to get wrong, and no
    // single 2000-character line for a terminal to mangle.
    //
    // saveExport() reads the checkpoints only (see save.cpp) -- those are what
    // save() and persist() write on every change, so nothing needs forcing
    // fresh here first.
    uint8_t *buf = static_cast<uint8_t *>(saveAlloc(SAVE_TRANSFER_MAX));
    if (!buf) { Serial.println("EXPORT FAIL"); return; }
    size_t n = saveExport(buf, SAVE_TRANSFER_MAX);
    if (!n) { free(buf); Serial.println("EXPORT FAIL"); return; }
    Serial.printf("# TamaPoke save, %u bytes. Paste this whole block back.\n",
                  (unsigned)n);
    for (size_t i = 0; i < n; i += 48) {
      Serial.print("IMPORT ");
      for (size_t j = i; j < i + 48 && j < n; j++) Serial.printf("%02X", buf[j]);
      Serial.println();
    }
    Serial.println("IMPORT");        // the empty one commits
    free(buf);
  } else if (line.startsWith("IMPORT")) {
    // IMPORT <hex>   append a chunk
    // IMPORT         commit what has been appended
    static uint8_t *in = nullptr;
    static size_t inN = 0;
    auto resetImport = [&]() { free(in); in = nullptr; inN = 0; };
    String hex = line.substring(6);
    hex.trim();
    if (hex.length()) {
      if (hex.length() & 1) { Serial.println("IMPORT ODD"); resetImport(); return; }
      if (!in) in = static_cast<uint8_t *>(saveAlloc(SAVE_TRANSFER_MAX));
      if (!in) { Serial.println("IMPORT FULL"); resetImport(); return; }
      for (size_t i = 0; i + 1 < (size_t)hex.length(); i += 2) {
        if (inN >= SAVE_TRANSFER_MAX) { Serial.println("IMPORT FULL"); resetImport(); return; }
        auto nyb = [](char c) -> int {
          if (c >= '0' && c <= '9') return c - '0';
          if (c >= 'A' && c <= 'F') return c - 'A' + 10;
          if (c >= 'a' && c <= 'f') return c - 'a' + 10;
          return -1;
        };
        const char *hs = hex.c_str();
        int hi = nyb(hs[i]), lo = nyb(hs[i + 1]);
        if (hi < 0 || lo < 0) { Serial.println("IMPORT BAD"); resetImport(); return; }
        in[inN++] = (uint8_t)((hi << 4) | lo);
      }
      Serial.println("IMPORT MORE");
      return;                        // wait for the next chunk or commit
    }
    if (!inN) { resetImport(); Serial.println("IMPORT EMPTY"); return; }
    bool ok = saveImport(in, inN);
    Serial.println(ok ? "IMPORT OK" : "IMPORT REJECTED");
    resetImport();
    if (!ok && saveRestorePending()) {
      saveInhibited = true;
      delay(100);
      ESP.restart();
      return;
    }
    if (ok) { Serial.println("DONE"); delay(100); ESP.restart(); }
  } else if (line == "FLIP" || line == "FLIP 0" || line == "FLIP 1") {
    // FLIP toggles, FLIP 0 / FLIP 1 set the 180 deg display flip (saved)
    bool want = line == "FLIP" ? !gFlip180 : line == "FLIP 1";
    if (want != gFlip180) flipToggle();
    Serial.printf("flip=%d\n", gFlip180);
    Serial.println("DONE");
  } else if (line == "FISHLOG" || line == "FISHLOG 0" || line == "FISHLOG 1") {
    // fork: print what fishing's motion sensor saw (cast, hook, reel), for tuning
    extern bool gFishLog;
    gFishLog = line == "FISHLOG" ? !gFishLog : line == "FISHLOG 1";
    Serial.printf("fishlog=%d\n", gFishLog);
  } else if (line == "TLOG" || line == "TLOG 0" || line == "TLOG 1") {
    gTouchLog = line == "TLOG" ? !gTouchLog : line == "TLOG 1";
    Serial.printf("tlog=%d\n", gTouchLog);
    Serial.println("DONE");
  } else if (line == "WIPE") {
    // Set BEFORE the restart, because the restart runs the shutdown handler, and
    // that handler's whole job is to flush a pending save. Without this it would
    // write the creature that was just deleted straight back into the empty NVS.
    saveInhibited = true;
    if (!pet.factoryReset()) {
      Serial.println("WIPE FAIL");
      if (resetArmed()) { delay(100); ESP.restart(); }
      else saveInhibited = false;
      return;
    }
    Serial.println("DONE");
    delay(100);
    ESP.restart();
  } else if (line.startsWith("PARTY")) {
    // PARTY          list the party
    // PARTY <dex>    bank a level-50 specimen (fills slots up for testing)
    // PARTY CLEAR    empty it
    String arg = line.substring(5);
    arg.trim();
    if (arg == "CLEAR") {
      for (int i = 0; i < PARTY_SLOTS; i++)
        if (!party.releaseAt(i)) { Serial.println("PARTY SAVE FAIL"); return; }
    } else if (arg.length()) {
      int d = arg.toInt();
      if (d >= 1 && d <= DEX_COUNT) {
        PartyMon m;
        m.dex = d;
        m.level = 50;
        m.ivAtk = m.ivDef = m.ivSpe = m.ivHp = 20;
        m.trAtk = m.trDef = m.trSpe = 50;
        Serial.println(party.add(m) ? "added" :
                       (party.saveHealthy() && party.writable() ? "party full" : "PARTY SAVE FAIL"));
      }
    }
    Serial.printf("party %u/%u:", party.count(), PARTY_SLOTS);
    for (int i = 0; i < PARTY_SLOTS; i++) {
      const PartyMon &m = party.slots[i];
      if (m.empty()) Serial.print(" -");
      else Serial.printf(" %s%s(nv%u)", DEX_TBL[m.dex].name, m.shiny ? "*" : "", m.level);
    }
    Serial.println();
    Serial.println("DONE");
  } else if (line == "REG") {
    Serial.printf("pokedex %u/%u:", pet.registeredCount(), DEX_COUNT);
    for (int i = 1; i <= DEX_COUNT; i++)
      if (pet.isRegistered(i)) Serial.printf(" %d", i);
    Serial.println();
    Serial.println("DONE");
  } else if (line == "HEALTH") {
    Serial.printf("up=%lus heap=%u min=%u sd=%d mon=%d\n",
                  (unsigned long)(millis() / 1000), ESP.getFreeHeap(),
                  ESP.getMinFreeHeap(), sdReady, pmd.loaded || mon.loaded);
    // PSRAM is where the sprites and the framebuffer live, so a memory problem
    // shows up here long before it shows up in the heap figure above.
    Serial.printf("psram=%u screen=%s btlspr=%d/%d\n", (unsigned)ESP.getFreePsram(),
                  SCREEN_NAME[uiCurrentScreen() % SCR_COUNT],
                  btlPmd[0].loaded ? 1 : 0, btlPmd[1].loaded ? 1 : 0);
    // The same two lines the periodic heartbeat prints. Typed on a board is when
    // you actually want them, and a console HEALTH that reported LESS than the
    // automatic one is § "A rule enforced in one path but not in its twin".
    Serial.printf("save=%s collection=%s pending=%d pmu_err=%u\n",
                  pet.saveHealthy() ? "ok" : "BROKEN",
                  party.saveHealthy() ? "ok" : "BROKEN",
                  pet.savePending() ? 1 : 0,
                  (unsigned)pmuReadErrors());
    nvsReport("health");
    gNvsLow = nvsLowOnSpace();
    Serial.println("DONE");
  } else if (line == "STATS") {
    // A stable per-board label, for the web installer's backup history so two
    // devices' saves can be told apart. The efuse MAC is fixed in silicon and
    // needs no storage. It is NOT a secret and NOTHING is authorised by it --
    // which is why the installer keeps its history in the browser rather than
    // on a server keyed by this.
    Serial.printf("board=%012llX\n", ESP.getEfuseMac());
    // Its own line: the installer matches board= as a whole line, and older pages must still.
    Serial.printf("fw=%s\n", FW_VERSION);
    Serial.printf("spec=%d nv=%u com=%u fel=%u ene=%u lim=%u desc=%u sd=%d mon=%d bat=%d usb=%d rtc=%u\n",
                  pet.speciesId, pet.level(), pet.fullness, pet.joy, pet.energy,
                  pet.hygiene, pet.careMistakes, sdReady, mon.loaded,
                  batPercent(), usbPresent(), rtcEpoch());
    Serial.printf("peso=%u fue=%u def=%u vel=%u vit=%u baya=%d\n",
                  pet.weight, pet.atkStat(), pet.defStat(), pet.speStat(),
                  pet.vitStat(), pet.berryKnown);
    Serial.printf("iv=%u/%u/%u/%u tr=%u/%u/%u topes=%u/%u/%u\n",
                  pet.ivAtk, pet.ivDef, pet.ivSpe, pet.ivHp,
                  pet.trAtk, pet.trDef, pet.trSpe,
                  pet.trMaxAtk(), pet.trMaxDef(), pet.trMaxSpe());
    Serial.printf("shiny=%d streak=%u/%u bond=%u medals=0x%X(%u) nick=%s\n",
                  pet.shiny, pet.streak, pet.bestStreak, pet.bond, pet.medals,
                  pet.totalMedals, pet.nick);
    Serial.println("DONE");
  }
}

// ---------- entrada tactil ----------

bool inPetZone(int16_t x, int16_t y) {
  return x > 110 && x < 356 && y > 95 && y < 310;
}

// Holding on an awake, hatched companion on Home cuddles it (+joy/+bond),
// plays its species cry, and strikes a happy pose without ever opening a
// destructive confirmation dialog (issue #24).
bool mainPetHold(int16_t x, int16_t y) {
  if (uiCurrentScreen() != SCR_MAIN || feedMenuUntil || careMenuKind || choiceKind ||
      confirmUntil || bathUntil || pet.isEgg() || pet.sleeping ||
      pet.ceremony != CER_NONE || pet.evolving() || !inPetZone(x, y) ||
      buffInfoUntil || careBuffsHit(x, y))   // fork: the care badges' pill is a button
    return false;
  pet.cuddle();
  audioCry(pet.speciesId);
  uint8_t flair = pmd.has(PMD_POSE) ? PMD_POSE
                  : (pmd.has(PMD_NOD) ? PMD_NOD : 0xFF);
  if (flair != 0xFF) {
    uint32_t now = millis();
    beh.mode = 2;
    beh.act = flair;
    beh.t0 = now;
    beh.until = deadlineIn(pmdActTotalMs(pmd.acts[flair]) * 2);
  }
  return true;
}

// Fork: holding FOOD or BATH on the main screen opens the care quick menu
// (the bag's items of that kind). Half a second, well short of the pet's own
// 900 ms cuddle, and only on those two buttons.
#define CARE_HOLD_MS 500
static const ItemKey CARE_FOOD_ITEMS[4] = { IT_SWEETAPPLE, IT_ORANBERRY, IT_LUMBERRY, IT_SWEETHEART };
static const ItemKey CARE_WASH_ITEMS[2] = { IT_SOAP, IT_SPONGE };
bool careMenuHold(int16_t x, int16_t y) {
  if (uiCurrentScreen() != SCR_MAIN || feedMenuUntil || careMenuKind || choiceKind ||
      confirmUntil || bathUntil || pet.isEgg() || pet.ceremony != CER_NONE || pet.evolving())
    return false;
  for (int i = 0; i < BTN_COUNT; i++) {
    if (i != BTN_FOOD && i != BTN_BATH) continue;
    const int dx = x - buttons[i].cx, dy = y - buttons[i].cy;
    if (dx * dx + dy * dy > BTN_HIT * BTN_HIT) continue;
    careMenuKind = i == BTN_FOOD ? 1 : 2;
    careMenuUntil = deadlineIn(8000);
    sfxPlay(SFX_TAP);
    return true;
  }
  return false;
}
static bool careBagHas(uint8_t kind) {
  const ItemKey *ks = kind == 1 ? CARE_FOOD_ITEMS : CARE_WASH_ITEMS;
  const int n = kind == 1 ? 4 : 2;
  for (int i = 0; i < n; i++) if (bag.count(ks[i])) return true;
  return false;
}

// el toque se resuelve al LEVANTAR el dedo para distinguir tap de deslizar
void handleTouch() {
  static uint32_t lastPoll = 0;
  if (millis() - lastPoll < 20) return;  // 50 Hz le sobra a un dedo
  lastPoll = millis();
  // solo tocamos el bus si el chip aviso por INT o si el dedo sigue abajo (hay
  // que detectar el levantamiento). Leer el CST9217 dormido se colgaba ~1s y
  // congelaba el loop entero; SensorLib no respeta el timeout de Wire.
  if (!gTouchIrq && !wasPressed) return;
  gTouchIrq = false;
  int16_t x, y;
  bool pressed = touch.getPoint(&x, &y, 1) > 0;
  if (pressed) flipTouch(x, y);

  // fork: the COMMANDER tracker takes every touch: a drag there is a number, not a page
  if (cmdrOpen) {
    cmdrTouch(pressed, x, y);
    wasPressed = pressed;
    return;
  }

  // saco de entrenamiento: cada toque cuenta al instante (aporrear rapido)
  if (sackOpen) {
    if (pressed && !wasPressed) {
      lastInteract = millis();
      if (y < 72) leaveSack();       // tocar arriba = salir, conservando lo ganado
      else sackTap();
    }
    wasPressed = pressed;
    return;
  }
  // The fork's games take the press too: rhythm is judged on the moment of the
  // tap, and tilt steers from a finger that is held. The top band leaves.
  if (forkGameOpen()) {
    gGameTouch = pressed;
    if (pressed) { gGameTX = x; gGameTY = y; }
    if (pressed && !wasPressed) {
      lastInteract = millis();
      if (y < 72) leaveForkGame();
      else forkGameTap(x, y);
    }
    wasPressed = pressed;
    return;
  }

  if (pressed && !wasPressed) {  // empieza el gesto
    if (gTouchLog) Serial.printf("T down %d,%d dim=%d off=%d\n", x, y, dimStage, screenOff);
    tX0 = tXl = x;
    tY0 = tYl = y;
    tStart = millis();
    holdFired = false;
    // A drag that STARTS on the rim is a scroll, not a swipe. Deciding it at
    // touch-down rather than on release is what keeps it unambiguous: the
    // finger never has to be told afterwards what it meant.
    rimActive = uiOnRim(x, y) && uiRimPages() > 1;
    rimA0 = uiRimAngle(x, y);
    rimSteps = 0;
    rimMoved = false;
    swallowGesture = (dimStage > 0) || screenOff || transferMode() || gStandbyOn;  // waking or mid-transfer: no action
    if (gStandbyOn) { gStandbyOn = false; lastRender = 0; }   // fork: the pet screen at once, not in 500 ms
    if (screenOff) pet.setScreenOff(false);        // waking the screen wakes it
    screenOff = false;
    lastInteract = millis();
  } else if (pressed) {  // sigue apoyado
    tXl = x;
    tYl = y;
    if (rimActive && !swallowGesture) {
      float d = uiRimAngle(x, y) - rimA0;
      while (d > 180.0f) d -= 360.0f;
      while (d < -180.0f) d += 360.0f;
      if (d > 6.0f || d < -6.0f) rimMoved = true;
      int want = (int)(d / RIM_STEP);
      while (rimSteps < want) { onRim(1); rimSteps++; }
      while (rimSteps > want) { onRim(-1); rimSteps--; }
    }
    // pulsacion larga sin moverse sobre el bicho -> dialogo de soltar
    //
    // Gated on the MAIN screen, not on a hand-maintained list of screens to
    // exclude. That list had gallery/card/keyboard/clock on it and nothing
    // else, so the hold still fired on the party, box, gym, battle, player and
    // menu screens -- every one of which draws something inside inPetZone.
    // On the party screen it was genuinely dangerous: the grid overlaps the
    // zone, so holding a party slot opened "release the live pet?", and that
    // dialog's YES box sits on top of party slot 4. Hold a slot, tap where you
    // think a creature is, lose the creature you are actually raising.
    // One question with one answer, so a new screen cannot be forgotten.
    if (!holdFired && !swallowGesture && !rimActive && millis() - tStart >= 1000 &&
        abs(tXl - tX0) < 30 && abs(tYl - tY0) < 30 && boxHubHold(tX0, tY0))
      holdFired = true;
    if (!holdFired && !swallowGesture && !rimActive && millis() - tStart >= CARE_HOLD_MS &&
        abs(tXl - tX0) < 30 && abs(tYl - tY0) < 30 && careMenuHold(tX0, tY0))
      holdFired = true;
    // fork: the room shares its stop with the Mart, so its edge tiles are on the
    // rim: a hold there that has not moved is still a hold
    if (!holdFired && !swallowGesture && !rimMoved && millis() - tStart >= CARE_HOLD_MS &&
        abs(tXl - tX0) < 30 && abs(tYl - tY0) < 30 && roomHold(tX0, tY0))
      holdFired = true;   // fork: holding the room starts decorating
    if (!swallowGesture && !rimMoved && martOpen && millis() - tStart >= 450 &&
        abs(tXl - tX0) < 30 && abs(tYl - tY0) < 30 && martHoldStep(tX0, tY0))
      holdFired = true;   // fork: a held - or + on the Mart's counter keeps going
    if (!holdFired && !swallowGesture && !rimActive && millis() - tStart >= 900 &&
        abs(tXl - tX0) < 30 && abs(tYl - tY0) < 30 && mainPetHold(tX0, tY0))
      holdFired = true;
    // There used to be a 3 s hold on the creature here that opened the release
    // dialog. It is gone (issue #24): holding a pet you are petting is too easy
    // to do by accident, and the same action lives in MENU -> RETIRE.
  } else if (wasPressed) {  // levanta el dedo: resolver gesto
    lastInteract = millis();
    int dx = tXl - tX0, dy = tYl - tY0;
    uint32_t dt = millis() - tStart;
    if (gTouchLog)
      Serial.printf("T up   %d,%d dx=%d dy=%d dt=%lu rim=%d/%d hold=%d swallow=%d\n", tXl, tYl,
                    dx, dy, (unsigned long)dt, rimActive, rimMoved, holdFired, swallowGesture);
    if (rimMoved) { rimActive = false; wasPressed = pressed; return; }   // it was a scroll
    if (!holdFired && !swallowGesture) {
      if (abs(dx) > 80 && abs(dy) < 70 && dt < 800) onSwipe(dx > 0 ? 1 : -1);
      else if (abs(dy) > 80 && abs(dx) < 70 && dt < 800) onSwipeV(dy > 0 ? 1 : -1);
      else if (dt < 1500 && abs(dx) < 40 && abs(dy) < 40) onTap(tX0, tY0);
    }
    rimActive = false;
  }
  wasPressed = pressed;
}

// deslizar vertical: DOWN is back, UP is deeper.
//
// One meaning per direction, on every screen. It used to be a per-screen
// grab-bag -- vertical closed some screens, changed region on others, and on
// the main screen down opened the player card while up opened the creature's.
// The player card is a tile now, so down is free to mean the one thing a round
// UI most needs and never had: a back gesture that works everywhere.

void openClock();  // prototipo

void onSwipeV(int dir) {
  if (pet.awaitingStarter()) return;  // bloqueado durante la eleccion de inicial
  if (menuOpen) { menuOpen = false; return; }   // any swipe closes the menu
  if (cmdrSetupOpen) { if (dir > 0) cmdrSetupOpen = false; return; }   // fork: down backs out of the COMMANDER setup
  if (battleOpen) return;   // no swiping out of a fight
  const bool back = dir > 0;

  // Modals and sheets: down backs out, up has nowhere deeper to go.
  if (pickOpen)     { if (back) pickOpen = false; return; }
  if (lanOpen)      { if (back) { lanLeave(); lanOpen = false; } return; }
  if (trainOpen)    { if (back) trainOpen = false; return; }
  if (bagOpen)      { if (back) uiTileGo(TILE_PET); return; }
  if (evoPickOpen)  { if (back) evoPickOpen = false; return; }
  if (movePickOpen) { if (back) movePickOpen = false; return; }
  if (boxOpen) {
    if (back) {
      if (boxJumpOpen) boxJumpOpen = false;
      else if (boxDetail) { boxDetail = 0; releaseConfirm = false; }
      else { boxOpen = false; boxSel = 0; }
    }
    return;
  }
  // Either minigame exits on a swipe, keeping what was earned. A swipe cannot
  // be confused with a ball hit -- the gesture resolver separates them -- which
  // the header tap no longer could once the ball became hittable up there.
  if (gameOpen) { leaveGame(); return; }
  if (sackOpen) { leaveSack(); return; }
  if (spdOpen)  { leaveSpeed(); return; }
  if (forkGameOpen()) { leaveForkGame(); return; }
  if (jukeOpen) { if (back) jukeOpen = false; return; }
  if (kbOpen || pet.ceremony) return;
  if (clockOpen) {
    // The confirm is a level of depth: down dismisses it rather than leaving the
    // screen out from under it. A swipe must never be able to CONFIRM a wipe,
    // only decline one.
    if (resetConfirm) { if (back) resetConfirm = false; return; }
    if (faceEdit) { if (back) { faceEdit = false; sfxPlay(SFX_TAP); } return; }   // fork
    if (back) clockOpen = false;
    return;
  }

  if (exploreOpen) { if (back) uiTileGo(TILE_PET); return; }
  if (advOpen) { if (back) uiTileGo(TILE_PET); return; }
  if (towerOpen) { if (back) uiTileGo(TILE_PET); return; }   // fork
  if (chalOpen) { if (back) uiTileGo(TILE_PET); return; }   // fork
  if (heldOpen) { if (back) uiTileGo(TILE_PET); return; }   // fork
  if (friendsOpen) { if (back) friendsBack(); return; }     // fork
  if (martOpen) { if (back) martBack(); return; }           // fork
  if (roomOpen) {   // fork: down closes the picker first, then leaves
    if (back) {
      if (roomPick) roomPick = false;
      else if (roomFriends) roomFriends = false;
      else if (roomEdit) { roomEdit = false; roomSel = -1; }
      else uiTileGo(TILE_PET);
    }
    return;
  }

  // The two multi-region tiles are two levels deep: chooser, then ladder/grid.
  // DOWN walks back out of them one step at a time; UP keeps the region
  // shortcut, which is now a convenience rather than the only way in.
  if (gymOpen) {
    if (gymPick) { if (back) uiTileGo(TILE_PET); return; }
    if (back) { gymPick = true; rpickPage = 0; sfxPlay(SFX_TAP); return; }
    gymRegion = (uint8_t)((gymRegion + 1) % GYM_REGIONS);
    gymPage = 0;
    sfxPlay(SFX_TAP);
    return;
  }
  if (galleryOpen) {
    if (galleryDetail) {
      if (back) { galleryDetail = 0; galleryPmd.unload(); galleryDirty = true; }
      return;
    }
    if (galleryPick) { if (back) uiTileGo(TILE_PET); return; }
    if (back) {
      galleryPick = true; rpickPage = 0;
      galleryPmd.unload();
      galleryDirty = true;
      sfxPlay(SFX_TAP);
      return;
    }
    galleryRegion = (uint8_t)((galleryRegion + 1) % GAL_REGIONS);
    galleryPage = 0;
    galleryClampPage();
    galleryDirty = true;
    sfxPlay(SFX_TAP);
    return;
  }
  if (playerOpen) {
    if (avatarPickOpen) { if (back) avatarPickOpen = false; return; }   // fork
    if (back) uiTileGo(TILE_PET);
    return;
  }
  if (medalsOpen) { if (back) uiTileGo(TILE_PET); return; }
  if (partyOpen) {
    if (partyDetail) { if (back) partyDetail = 0; return; }
    if (back) {
      if (partyPick) {
        if (!clearHandover()) { sfxPlay(SFX_DENY); return; }
        partyPick = false;
      }
      uiTileGo(TILE_PET);
    }
    return;
  }
  if (cardOpen) { if (back) cardOpen = false; return; }

  // The pet tile itself. UP is its detail sheet; DOWN is already home.
  if (!back && !pet.isEgg() && !confirmUntil && !feedMenuUntil && !careMenuKind) {
    cardOpen = true;
    cardPage = 0;
  }
}

// party screen: pick a slot (when a newcomer is waiting) or just leave
// A banked creature's sheet: its moves above all, since typing alone does not
// tell you whether that Lapras still has ICE BEAM -- and in hard mode that is
// what decides the fight.
// The detail sheet, shared by the party and the box so the two cannot drift.
// `fromBox` picks which action the LEFT button offers; the right one is always
// RELEASE, which is irreversible and therefore always asks first.
void renderMonSheet(const PartyMon &m, bool fromBox) {
  const DexEntry &d = DEX_TBL[m.dex];
  gfx->fillScreen(RGB565_BLACK);
  gfx->fillCircle(CX, CY, 231, UI_BG_DAY);
  char head[36];
  snprintf(head, sizeof(head), "%s%s Lv.%u", m.shiny ? "*" : "",
           m.nick[0] ? m.nick : d.name, (unsigned)m.level);
  gfx->setTextColor(d.accent);
  gfx->setTextSize(2);
  gfx->setCursor(CX - (int)strlen(head) * 6, 40);
  gfx->print(head);
  char ty[24];
  if (d.type2 == T_NONE) snprintf(ty, sizeof(ty), "%s", typeName(d.type1));
  else snprintf(ty, sizeof(ty), "%s/%s", typeName(d.type1), typeName(d.type2));
  gfx->setTextColor(UI_INK_SOFT);
  gfx->setTextSize(1);
  gfx->setCursor(CX - (int)strlen(ty) * 3, 64);
  gfx->print(ty);

  for (int i = 0; i < MOVE_SLOTS; i++)
    drawMoveRow(78 + i * 52, m.moves[i], false, m.dex);

  char st[40];
  snprintf(st, sizeof(st), "ATK %u  DEF %u  SPD %u  HP %u",
           party.atkOf(m), party.defOf(m), party.speOf(m), party.vitOf(m));
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(1);
  gfx->setCursor(CX - (int)strlen(st) * 3, 300);
  gfx->print(st);

  // Which creature you are RAISING is now a choice you can make at any time.
  // It is a true exchange -- the one on the main screen takes the slot this one
  // vacates -- so unlike the old frozen BRING BACK it needs no free slot and no
  // "only while an egg waits" rule. Both keep their full care state, so nothing
  // is reset by swapping and swapping back.
  //
  // A box creature still goes to the party first: one rule per screen, and the
  // swap is then offered from the party sheet like any other member.
  bool leftOk = fromBox || (pet.ceremony == CER_NONE && !pet.awaitingStarter());
  const char *leftLbl = fromBox ? T(S_BOX_TAKE) : T(S_FOCUS);
  const char *rightLbl = fromBox ? T(S_RELEASE_BTN) : T(S_BOX_PUT);
  const char *btnLbls[2] = { leftLbl, rightLbl };
  uint8_t btnTier = uiUniformTier(UIT_SMALL, UIT_MICRO, btnLbls, 2, PDET_L_W - 10);
  gfx->fillRoundRect(PDET_L_X, PDET_BTN_Y, PDET_L_W, PDET_BTN_H, 10,
                     leftOk ? UI_ACCENT : UI_TRACK);
  gfx->drawRoundRect(PDET_L_X, PDET_BTN_Y, PDET_L_W, PDET_BTN_H, 10, UI_INK);
  uiDrawTextCenter(PDET_L_X + PDET_L_W / 2, PDET_BTN_Y, PDET_BTN_H, PDET_L_W - 10,
                   btnTier, btnTier, leftLbl, leftOk ? UI_CREAM : 0x8410);

  gfx->fillRoundRect(PDET_R_X, PDET_BTN_Y, PDET_R_W, PDET_BTN_H, 10, UI_TRACK);
  gfx->drawRoundRect(PDET_R_X, PDET_BTN_Y, PDET_R_W, PDET_BTN_H, 10,
                     fromBox ? UI_BAR_BAD : UI_INK);
  uiDrawTextCenter(PDET_R_X + PDET_R_W / 2, PDET_BTN_Y, PDET_BTN_H, PDET_R_W - 10,
                   btnTier, btnTier, rightLbl, UI_INK);

  if (!leftOk) {
    const char *why = fromBox ? T(S_PARTY_FULL) : T(S_FOCUS_NOW);
    gfx->setTextColor(UI_BAR_WARN);
    gfx->setTextSize(1);
    gfx->setCursor(CX - (int)strlen(why) * 3, PDET_BTN_Y - 14);
    gfx->print(why);
  }
  gfx->setTextColor(UI_INK_SOFT);
  gfx->setTextSize(2);
  gfx->setCursor(CX - strlen(T(S_BACK)) * 6, 404);
  gfx->print(T(S_BACK));

  // Asked before it happens, because nothing gets this creature back: it is not
  // a farewell, it does not join anything, and there is no undo.
  if (releaseConfirm) {
    char q[40];
    snprintf(q, sizeof(q), T(S_RELEASE_FMT), m.nick[0] ? m.nick : d.name);
    drawConfirmPanel(q, T(S_RELEASE_GONE), nullptr, UI_BAR_BAD,
                     T(S_RELEASE_BTN), UI_BAR_BAD, UI_WHITE,
                     T(S_NO), UI_TRACK, UI_INK);
  }
  gfx->flush();
}

void renderPartyDetail() {
  // An empty slot means the creature was just let go. Fall through to the grid
  // rather than returning: a bare return draws nothing AND never flushes, which
  // leaves the previous frame frozen on the panel -- the exact failure
  // flush_test exists to catch, and invisible to any screenshot.
  if (party.slots[partyDetail - 1].empty()) {
    partyDetail = 0;
    releaseConfirm = false;
    renderParty();
    return;
  }
  renderMonSheet(party.slots[partyDetail - 1], false);
}

void renderBoxDetail() {
  if (!party.box.data() || boxDetail > BOX_SLOTS || party.box[boxDetail - 1].empty()) {
    boxDetail = 0;
    releaseConfirm = false;
    renderBox();
    return;
  }
  renderMonSheet(party.box[boxDetail - 1], true);
}

// The two buttons' hit areas, so a test can prove they do not overlap without
// copying the geometry -- a test that restates the numbers drifts from them.
// Every primary button's height, so a test can hold them all to UI_TAP_MIN
// instead of waiting for somebody to report the next one by hand.
void uiButtonHeights(int *out, int max, int *n) {
  // What a control is worth is what you can HIT, not what it draws: the home
  // icons are a 72 px graphic inside a 94 px disc.
  const int h[] = { PSLOT_HUB_R * 2, PSLOT_R * 2, PARTYCLOSE_H, LANBTN_H,
                    BTL_CELL_H + BTL_HIT_PAD * 2,
                    EXPLORE_BTN_H + EXPLORE_BTN_PAD * 2, BTN_HIT * 2 };
  int c = (int)(sizeof(h) / sizeof(h[0]));
  if (c > max) c = max;
  for (int i = 0; i < c; i++) out[i] = h[i];
  if (n) *n = c;
}

// FULL-WIDTH LIST ROWS, which are a different class from the discs and pills
// above and have to be judged differently.
//
// A row spans the whole panel, so at 44 px tall it is still a ~276 x 44 target --
// far easier to hit than a 44 px button, and nothing about it is ambiguous
// because there is nothing beside it to hit instead. They also CANNOT reach
// UI_TAP_FINGER where they live: five settings rows at 94 px would need 520 px on
// a 466 px panel, and four training rows would need 416 before the header. So
// they are held to the hard 44 px floor and not to the finger floor.
//
// Published so that floor is enforced rather than assumed -- the training menu's
// pitch was just retuned to fit a fourth row, which is exactly the change that
// could have quietly dropped it under.
void uiRowHeights(int *out, int max, int *n) {
  const int h[] = { MENU_ROW_H, TRAIN_ROW_H, SET_ROW_H, GOAL_ROW_H, GYM_ROW_H, JUKE_ROW_H };
  int c = (int)(sizeof(h) / sizeof(h[0]));
  if (c > max) c = max;
  for (int i = 0; i < c; i++) out[i] = h[i];
  if (n) *n = c;
}

// The gym list's difficulty pill against its first leader row. Enlarging the
// pill to a real tap target once pushed it straight over that row -- the third
// overlap of this kind, after BOX/CLOSE and the battle grid against BACK.
// Which home icon is the only one live while the pet sleeps, and where it is.
// Exposed so a test can prove it is the LIGHT: removing an icon once shifted
// every index and quietly made the BATH button the wake-up button.
// Asleep, the LIGHT is the only live icon -- it is what wakes the pet. Both the
// draw path and the tap path ask THIS, so a greyed button can never still be
// tappable and the greying can never point at the wrong icon.
bool uiButtonDisabled(int i) { return pet.sleeping && i != BTN_LIGHT; }

int uiSleepButton(int *cx, int *cy) {
  if (cx) *cx = buttons[BTN_LIGHT].cx;
  if (cy) *cy = buttons[BTN_LIGHT].cy;
  return BTN_LIGHT;
}

void uiButtonAt(int i, int *cx, int *cy, int *half) {
  if (i < 0 || i >= BTN_COUNT) return;
  if (cx) *cx = buttons[i].cx;
  if (cy) *cy = buttons[i].cy;
  if (half) *half = BTN_HALF;
}

void gymHeaderRects(int *pillTop, int *pillBot, int *rowTop) {
  if (pillTop) *pillTop = GYMDIF_Y;
  if (pillBot) *pillBot = GYMDIF_Y + GYMDIF_H;
  if (rowTop) *rowTop = GYM_ROW_Y(0);
}

void partyButtonRects(int *boxTop, int *boxBot, int *closeTop, int *closeBot) {
  if (boxTop) *boxTop = PSLOT_CY - PSLOT_HUB_R;
  if (boxBot) *boxBot = PSLOT_CY + PSLOT_HUB_R;
  if (closeTop) *closeTop = PARTYCLOSE_Y;
  if (closeBot) *closeBot = PARTYCLOSE_Y + PARTYCLOSE_H;
}

// Which of the detail sheet's two buttons a tap landed on. One answer for the
// party and the box, off the same PDET_* constants the sheet is DRAWN with, so
// the graphic and the hit area cannot drift apart.
bool monSheetBtn(int16_t x, int16_t y, bool left) {
  if (y < PDET_BTN_Y || y > PDET_BTN_Y + PDET_BTN_H) return false;
  int x0 = left ? PDET_L_X : PDET_R_X;
  int w = left ? PDET_L_W : PDET_R_W;
  return x >= x0 && x <= x0 + w;
}

// YES / NO on the release confirm. Returns true when the tap was consumed. The
// caller swallows everything else while it is up: a modal that leaks a miss
// through to what is drawn underneath is precisely how an irreversible action
// gets triggered by a fumbled tap, which is the shape CLAUDE.md section 4 keeps
// warning about.
bool monSheetConfirmTap(int16_t x, int16_t y, bool fromBox) {
  int c1t, c1b, c2t, c2b;
  uiConfirmRects(&c1t, &c1b, &c2t, &c2b);
  if (x < CONFIRM_BTN_X || x > CONFIRM_BTN_X + CONFIRM_BTN_W) return false;
  if (y >= c1t && y <= c1b) {            // YES -- and it does not come back
    // fork: but its held item does, into the bag
    const ItemKey heldBack = fromBox ? party.box[boxDetail - 1].held() : party.slots[partyDetail - 1].held();
    if (!(fromBox ? party.boxReleaseAt(boxDetail - 1) :
                   party.releaseAt(partyDetail - 1))) { sfxPlay(SFX_DENY); return true; }
    if (heldBack != ITEM_NONE) bag.add(heldBack);   // add() saves
    if (fromBox) boxDetail = 0;
    else partyDetail = 0;
    // A half-finished swap named a slot that may now be empty, so disarm both
    // sides rather than leaving one pointing at a creature that is gone.
    boxSwapFrom = 0;
    boxSel = 0;
    releaseConfirm = false;
    sfxPlay(SFX_BYE);
    return true;
  }
  if (y >= c2t && y <= c2b) {            // NO
    releaseConfirm = false;
    sfxPlay(SFX_TAP);
    return true;
  }
  return false;
}

// The six party/box slots on a RING rather than a 2x3 grid; the geometry is
// declared with the other party layout constants above.
void partySlotPos(int i, int *cx, int *cy) {
  float a = (-120.0f + 60.0f * (float)i) * 0.01745329f;   // clockwise from top-left
  if (cx) *cx = CX + (int)(cosf(a) * PSLOT_RING);
  if (cy) *cy = PSLOT_CY + (int)(sinf(a) * PSLOT_RING);
}

// Which slot a tap landed in, or -1. The draw path and both tap paths ask this
// one function; the grid they replace had its rectangle written out in three
// places, which is how the party screen's controls drifted apart before.
int partySlotAt(int16_t x, int16_t y) {
  for (int i = 0; i < PARTY_SLOTS; i++) {
    int sx, sy;
    partySlotPos(i, &sx, &sy);
    int dx = x - sx, dy = y - sy;
    if (dx * dx + dy * dy <= PSLOT_R * PSLOT_R) return i;
  }
  return -1;
}

bool partyHubAt(int16_t x, int16_t y) {
  int dx = x - CX, dy = y - PSLOT_CY;
  return dx * dx + dy * dy <= PSLOT_HUB_R * PSLOT_HUB_R;
}

// Exposed so hit_test can hold every control to the finger floor without
// keeping its own copy of the number it is enforcing.
int uiTapFinger() { return UI_TAP_FINGER; }

// The home icons' TAP radius, which is larger than the graphic they draw.
int uiButtonHitR() { return BTN_HIT; }

bool clearHandover() {
  const PartyMon ended = pet.endedMon;
  const uint8_t kind = pet.endedKind;
  const uint32_t gen = pet.petGeneration();
  pet.clearEnded();
  if (kind != CER_NONE && pet.petGeneration() == gen) {
    pet.endedMon = ended;
    pet.endedKind = kind;
    return false;
  }
  handoverStored = false;
  return true;
}

void partyTap(int16_t x, int16_t y) {
  if (boxOpen) { boxTap(x, y); return; }
  // The SHEET IS CHECKED FIRST, and that is not cosmetic ordering. It covers the
  // whole screen, and its action row overlaps the BOX button's hit area below.
  // BOX button's hit area (x138..328, y312..372) below -- so with BOX tested
  // first, tapping RELEASE opened the box instead. Nothing behind a full-screen
  // sheet may answer a tap.
  if (partyDetail) {
    // The confirm is modal: while it is up nothing else on the sheet responds,
    // or a miss on YES would fall through to the move rows underneath it.
    if (releaseConfirm) { monSheetConfirmTap(x, y, false); return; }
    if (monSheetBtn(x, y, true)) {           // MAKE ACTIVE
      if (pet.ceremony != CER_NONE || pet.awaitingStarter()) { sfxPlay(SFX_DENY); return; }
      if (!focusSwap((uint8_t)(partyDetail - 1))) { sfxPlay(SFX_DENY); return; }
      partyDetail = 0;
      boxSwapFrom = 0;
      partyOpen = false;
      sfxPlay(SFX_HATCH);
      return;
    }
    if (monSheetBtn(x, y, false)) {          // TO BOX
      partyDetail = 0;
      boxOpen = true;
      boxPage = 0;
      sfxPlay(SFX_TAP);
      return;
    }
    for (int i = 0; i < MOVE_SLOTS; i++) {   // tap a move to change it
      int ry = 78 + i * 52;
      if (x < 70 || x > 396 || y < ry || y > ry + 50) continue;
      movePickParty = partyDetail;
      movePickSlot = i;
      movePickPage = 0;
      movePickOpen = true;
      sfxPlay(SFX_TAP);
      return;
    }
    if (y > 380) {                           // only the BACK band at the bottom
      partyDetail = 0;
      releaseConfirm = false;
      sfxPlay(SFX_TAP);
    }
    return;
  }
  if (!partyPick && partyHubAt(x, y)) {
    boxOpen = true;                  // open the box, nothing picked yet
    boxPage = 0;
    boxSwapFrom = 0;
    sfxPlay(SFX_TAP);
    return;
  }
  // exit button only (no unmarked top-edge exit trap: issue #24)
  if (y >= PARTYCLOSE_Y && y <= PARTYCLOSE_Y + PARTYCLOSE_H &&
      x >= PARTYCLOSE_X && x <= PARTYCLOSE_X + PARTYCLOSE_W) {
    if (partyPick) {                 // declined the swap: the pet is let go
      if (!clearHandover()) { sfxPlay(SFX_DENY); return; }
      partyPick = false;
    }
    partyOpen = false;
    sfxPlay(SFX_TAP);
    return;
  }
  for (int i = 0; i < PARTY_SLOTS; i++) {
    if (partySlotAt(x, y) != i) continue;
    // The last seat is the live pet's: nothing can be placed in it or taken out.
    if (i == PARTY_STORED) { sfxPlay(partyPick || boxSel ? SFX_DENY : SFX_TAP); return; }
    if (boxSel) {                    // a box creature is waiting for a slot
      if (!party.swapPartyBox(i, boxSel - 1)) { sfxPlay(SFX_DENY); return; }
      boxSel = 0;
      sfxPlay(SFX_MEDAL);
      return;
    }
    if (!partyPick) {
      if (boxSwapFrom == i + 1) {    // tapped again: take it to the box
        boxOpen = true;
        boxPage = 0;
        sfxPlay(SFX_TAP);
        return;
      }
      if (party.slots[i].empty()) { boxSwapFrom = i + 1; sfxPlay(SFX_TAP); return; }
      partyDetail = i + 1;
      boxSwapFrom = i + 1;           // armed, in case the box is opened next
      sfxPlay(SFX_TAP);
      return;
    }
    if (!handoverStored) {
      if (!party.replaceAt(i, pet.endedMon)) { sfxPlay(SFX_DENY); return; }
      handoverStored = true;
    }
    const PartyMon ended = pet.endedMon;
    if (!clearHandover()) { sfxPlay(SFX_DENY); return; }
    snprintf(partyBannerName, sizeof(partyBannerName), "%s",
             ended.nick[0] ? ended.nick : DEX_TBL[ended.dex].name);
    partyBannerUntil = deadlineIn(3500);
    partyPick = false;
    partyOpen = false;
    sfxPlay(SFX_MEDAL);
    return;
  }
}

// deslizar: dir +1 = hacia la derecha
//
// HORIZONTAL IS THE TILE AXIS, and nothing else. Every screen used to keep its
// own opinion in here -- some paged, some closed, and several paged and THEN
// closed off the end, which is one gesture meaning two things and is exactly
// how the same paging bug shipped four times. Paging moved to the rim
// (onRim), which is what frees this axis to mean one thing.
void onSwipe(int dir) {
  // First boot has no axis yet -- nothing but the region chooser exists -- so
  // horizontal still pages it there. The rim is not a gesture anyone has been
  // taught on the first screen they ever see.
  if (pet.awaitingStarter()) { rpickSwipe(dir); return; }
  if (menuOpen) { menuOpen = false; return; }   // any swipe closes the menu
  if (cmdrSetupOpen) return;   // fork: a modal, not a stop on the row
  if (battleOpen) return;   // no swiping out of a fight

  int t = uiTileIndex();
  if (t >= 0) {
    // A sheet drawn on top of a tile closes first; the axis is underneath it.
    if (galleryDetail) { galleryDetail = 0; galleryPmd.unload(); galleryDirty = true; return; }
    if (partyDetail) { partyDetail = 0; return; }
    if (avatarPickOpen) { avatarPickOpen = false; return; }   // fork
    if (roomOpen && roomFriends) return;   // fork: the friends sheet has no sideways
    if (roomOpen && roomPick) {   // fork: the picker's sideways is its categories
      roomPickCat = roomPickStep(roomPickCat, dir < 0 ? 1 : -1);
      roomPickPage = 0;
      sfxPlay(SFX_TAP);
      return;
    }
    if (bagOpen && bagGive != ITEM_NONE) { bagGive = ITEM_NONE; return; }   // fork: GIVE's chooser
    if (bagOpen && bagInfo != ITEM_NONE) { bagInfo = ITEM_NONE; return; }
    if (partyPick) {
      if (!clearHandover()) { sfxPlay(SFX_DENY); return; }
      partyPick = false;
    }
    if (pet.ceremony || confirmUntil) return;
    int n = t - dir;   // the content follows the finger
    // IT BUMPS. This is the whole point of the axis: a horizontal swipe can no
    // longer close anything, so it cannot be confused with paging.
    if (n < 0 || n >= TILE_COUNT) { sfxPlay(SFX_DENY); return; }
    uiTileGo(n);
    return;
  }

  // Off the axis are modals -- pickers, sheets, minigames. None of them page
  // any more, so here horizontal simply backs out.
  if (pickOpen) { pickOpen = false; return; }
  if (trainOpen) { trainTurn(-dir); return; }   // fork: pages, the content follows the finger
  if (evoPickOpen) return;
  if (movePickOpen) { movePickOpen = false; return; }
  if (boxOpen) {
    if (boxJumpOpen) { boxJumpOpen = false; return; }
    boxOpen = false; boxSel = 0; return;
  }
  if (gameOpen) { leaveGame(); return; }   // swipe out, keeping what you earned
  if (spdOpen) { leaveSpeed(); return; }
  if (forkGameOpen()) { leaveForkGame(); return; }
  if (jukeOpen) { jukeSwipe(dir); return; }
  if (kbOpen) return;
  if (clockOpen) {
    if (resetConfirm) return;
    if (faceEdit) { faceStep(dir < 0 ? 1 : -1); return; }   // fork: sideways changes the face
    if (dir < 0 && clockPage + 1 < CLOCK_PAGES) { clockPage++; sfxPlay(SFX_TAP); }
    else if (dir > 0 && clockPage > 0) { clockPage--; sfxPlay(SFX_TAP); }
    else sfxPlay(SFX_DENY);
    return;
  }
  if (cardOpen) { cardOpen = false; return; }
}

void onTap(int16_t x, int16_t y) {
  if (cmdrSetupOpen) { cmdrSetupTap(x, y); return; }   // fork: COMMANDER setup
  // fork: the keyboard is on top of whatever opened it. Renaming yourself opens it over the
  // trainer card, and the card's own taps came first, so the keys never answered.
  if (kbOpen) { keyboardTap(x, y); return; }
  if (pet.awaitingStarter()) {  // primera partida: region y luego inicial
    if (!starterRegionDone) {
      if (x >= LANBTN_X && x <= LANBTN_X + LANBTN_W &&
          y >= LANBTN_Y && y <= LANBTN_Y + LANBTN_H) {      // random, any region
        pet.setRegion(REGION_ALL);   // first: setRegion re-rolls a waiting egg
        pet.chooseStarter(randomStarter());
        starterRegionDone = true;
        sfxPlay(SFX_TAP);
        return;
      }
      int r = regionPickTap(x, y, RPICK_FOR_START);
      if (r >= 0) {
        pet.setRegion((uint8_t)r);   // the region picked here is where eggs come from too
        starterRegionDone = true;
        sfxPlay(SFX_TAP);
      }
      return;
    }
    if (x >= STARTER_RAND_X && x <= STARTER_RAND_X + STARTER_RAND_W &&
        y >= STARTER_RAND_Y && y <= STARTER_RAND_Y + STARTER_RAND_H) {
      pet.chooseStarter(randomStarterIn(pet.region));
      sfxPlay(SFX_TAP);
      return;
    }
    for (int i = 0; i < starterCountShown(pet.region); i++) {
      int ry = STARTER_ROW_Y + i * (STARTER_ROW_H + STARTER_ROW_GAP);
      if (x >= 70 && x <= 396 && y >= ry && y <= ry + STARTER_ROW_H) {
        pet.chooseStarter(starterOf(pet.region, (uint8_t)i));
        sfxPlay(SFX_TAP);
        break;
      }
    }
    return;
  }
  if (evoPickOpen) {
    evoPickTap(x, y);
    return;
  }
  if (battleOpen) {
    battleTap(x, y);
    return;
  }
  if (roomOpen && (roomPick || roomEdit)) { roomTap(x, y); return; }   // fork: over the tabs
  if (martOpen && martSlot >= 0) { martTap(x, y); return; }            // fork: paying
  if (friendsOpen && (friendsView != FV_LIST || gMeetAskUp())) { friendsTap(x, y); return; }   // fork: a deeper view, or a question
  if (uiSectionTap(x, y)) return;   // fork: a grouped stop's neighbour tab
  if (advOpen) {
    advTap(x, y);
    return;
  }
  if (towerOpen) { towerTap(x, y); return; }   // fork
  if (chalOpen) { chalTap(x, y); return; }     // fork
  if (friendsOpen) { friendsTap(x, y); return; }   // fork
  if (heldOpen) { heldTap(x, y); return; }         // fork
  if (martOpen) { martTap(x, y); return; }     // fork
  if (roomOpen) { roomTap(x, y); return; }     // fork
  if (exploreOpen) {
    int8_t regionStep = exploreRegionHit(x, y);
    if (regionStep) {
      exploreStepRegion(regionStep);
      sfxPlay(SFX_TAP);
      return;
    }
    if (y >= EXPLORE_DIF_Y && y <= EXPLORE_DIF_Y + EXPLORE_DIF_H) {
      const bool want = x >= CX;   // fork: EASY | HARD, the half you tap
      if (want != exploreHard) { exploreHard = want; sfxPlay(SFX_TAP); }
      return;
    }
    if (x >= EXPLORE_BTN_X - EXPLORE_BTN_PAD &&
      x <= EXPLORE_BTN_X + EXPLORE_BTN_W + EXPLORE_BTN_PAD &&
      y >= EXPLORE_BTN_Y - EXPLORE_BTN_PAD &&
      y <= EXPLORE_BTN_Y + EXPLORE_BTN_H + EXPLORE_BTN_PAD) {
      if (!pet.exploreCanStart()) {   // fork: exploring costs energy
        sfxPlay(SFX_DENY);
        exploreMsgUntil = deadlineIn(2200);
        return;
      }
      if (!startWildBattle(currentExploreRegion(), exploreHard)) { sfxPlay(SFX_DENY); return; }
      pet.exploreSpend();
      exploreOpen = false;
      sfxPlay(SFX_TAP);
      return;
    }
    if (y >= EXPLORE_BACK_Y + 2) uiTileGo(TILE_PET);   // fork: the back pill
    return;
  }
  if (bagOpen) {
    bagTap(x, y);
    return;
  }
  if (playerOpen) {
    if (avatarPickOpen) { avatarPickTap(x, y); return; }   // fork
    if (playerPage == 0 && y >= 32 && y < 68) {   // the name: rename yourself
      openKeyboardFor(KB_TRAINER);
      sfxPlay(SFX_TAP);
      return;
    }
    // only the bottom BACK band closes; a miss near the avatar/name stays put (#24)
    if (playerPage == 0 && x > CX - 40 && x < CX + 40 && y > 70 && y < 146) {
      avatarPickOpen = true;   // fork: any of them, not the next one along
      avatarPickPage = (uint8_t)((pet.avatar % AVATAR_COUNT) / 16);
      sfxPlay(SFX_TAP);
      return;
    }
    if (y > 380) playerOpen = false;
    return;
  }
  if (medalsOpen) {   // nothing on it is live: a tap backs out, as on the card
    medalsOpen = false;
    return;
  }
  if (pickOpen) {
    pickTap(x, y);
    return;
  }
  if (lanOpen) {
    lanTap(x, y);
    return;
  }
  if (gymOpen && gymPick) {
    if (gymPickTap(x, y)) return;   // fork: the arrows, and the badge that opens the ladder
    if (y > 380) { gymOpen = false; gymPick = false; }
    return;
  }
  if (gymOpen) {
    if (y >= GYMDIF_Y && y <= GYMDIF_Y + GYMDIF_H) {   // the difficulty pill
      // fork: EASY -> HARD -> REMATCH (once this region's champion fell on EASY)
      if (gymRematch) { gymRematch = false; gymHard = false; }
      else if (gymHard && rematchUnlockedFor(pet, gymRegion % GYM_REGIONS)) { gymRematch = true; }
      else gymHard = !gymHard;
      sfxPlay(SFX_TAP);
      return;
    }
    for (int i = 0; i < GYM_ROWS; i++) {
      uint8_t idx = gymPage * GYM_ROWS + i;
      if (idx >= TRAINER_COUNT) break;
      int rx, ry, rw, rh;
      gymRowRect(i, &rx, &ry, &rw, &rh);
      if (x < rx || x > rx + rw || y < ry || y > ry + rh) continue;
      const bool open_ = gymRematch ? rematchOpenFor(pet, gymRegion % GYM_REGIONS, idx)
                                    : gymUnlocked(idx, gymHard);
      if (!open_) { sfxPlay(SFX_DENY); return; }
      sfxPlay(SFX_TAP);
      gymOpen = false;
      pickTrainer = idx;
      pickHard = gymHard && !gymRematch;
      pickRematch = gymRematch;   // fork
      pickRegion = gymRegion;     // BEFORE squadCap: it reads pickRegion now
      pickPage = 0;
      pickDefault(pickCap());
      pickOpen = true;
      return;
    }
    if (y > 380) gymOpen = false;   // only the bottom BACK band, not a missed row (#24)
    return;
  }
  if (pet.hasLearnOffer()) {
    for (int i = 0; i < MOVE_SLOTS; i++) {
      int ry = LEARN_ROW_Y(i);
      if (x < 70 || x > 396 || y < ry || y > ry + 50) continue;
      sfxPlay(SFX_TAP);
      pet.acceptLearn(i);
      return;
    }
    if (x >= 70 && x <= 396 && y >= LEARN_SKIP_Y && y <= LEARN_SKIP_Y + 44) {
      sfxPlay(SFX_TAP);
      pet.declineLearn();
    }
    return;   // modal: nothing else on screen responds until it is answered
  }
  if (trainOpen) {
    bool inPanel = (x >= TRAIN_X && x <= TRAIN_X + TRAIN_W &&
                    y >= TRAIN_Y && y <= TRAIN_Y + TRAIN_H);
    if (!inPanel) { trainOpen = false; return; }   // tap outside = back to the pet
    const int nav = trainNavAt(x, y);
    if (nav) { trainTurn(nav); return; }
    const int g = trainTileAt(x, y);
    if (g < 0) return;
    sfxPlay(SFX_TAP);
    trainOpen = false;
    switch (g) {
      case TG_TILT:   startTiltGame(); break;
      case TG_RHYTHM: startRhythmGame(); break;
      case TG_MEMORY: startMemoryGame(); break;
      case TG_SUMO:    startSumoGame(); break;
      case TG_STRIKE:  startStrikeGame(); break;
      case TG_CATCH:   startCatchGame(); break;
      case TG_BRACE:   startBraceGame(); break;
      case TG_BALANCE: startBalanceGame(); break;
      case TG_FISH:    startFishingGame(); break;
      default: break;
    }
    return;
  }
  // The menu is modal and has three independent ways out: the CLOSE row, a tap
  // anywhere on the dimmed area outside the panel, and any swipe (see onSwipe).
  // Deliberately no timeout: a menu that vanishes while you read it is worse
  // than one that lingers.
  if (jukeOpen) { jukeTap(x, y); return; }
  if (menuOpen) {
    bool inPanel = (x >= MENU_X && x <= MENU_X + MENU_W &&
                    y >= MENU_Y && y <= MENU_Y + MENU_H);
    if (!inPanel) { menuOpen = false; return; }   // tap outside = back to the pet
    for (int i = 0; i < MENU_ROWS; i++) {
      int ry = MENU_ROW_Y(i);
      if (x < MENU_X + 12 || x > MENU_X + MENU_W - 12) continue;
      if (y < ry || y > ry + MENU_ROW_H) continue;
      sfxPlay(SFX_TAP);
      menuOpen = false;
      if (i == MENU_DEX) { galleryOpen = true; galleryPick = true; galleryPage = 0; rpickPage = 0; galleryDetail = 0; galleryDirty = true; }
      else if (i == MENU_JUKE) { openJukebox(); }
      else if (i == MENU_CMDR) { cmdrSetupEnter(); }   // fork: the table tracker's setup
      else if (i == MENU_SETTINGS) { openClock(); }
      else if (i == MENU_RETIRE) {
        if (!pet.canRetireNow()) { sfxPlay(SFX_DENY); return; }
        choiceKind = 3; choiceUntil = deadlineIn(12000);
      }
      return;                                     // MENU_CLOSE: just shut
    }
    return;
  }
  if (movePickOpen) {
    uint8_t all[MOVE_COUNT];
    uint8_t n = learnableList(all, sizeof(all));
    for (uint8_t i = 0; i < MOVE_PICK_PER_PAGE; i++) {
      uint8_t idx = movePickPage * MOVE_PICK_PER_PAGE + i;
      if (idx >= n) break;
      int ry = MOVE_PICK_Y(i);
      if (x < 70 || x > 396 || y < ry || y > ry + 50) continue;
      sfxPlay(SFX_TAP);
      // Swapping for a move already in another slot would silently duplicate
      // it, so trade the two slots instead of overwriting.
      if (movePickParty && !party.writable()) { sfxPlay(SFX_DENY); return; }
      uint8_t *tgt = pickTargetMoves();
      uint8_t before[MOVE_SLOTS];
      memcpy(before, tgt, sizeof(before));
      for (int s = 0; s < MOVE_SLOTS; s++)
        if (tgt[s] == all[idx] && s != movePickSlot) tgt[s] = tgt[movePickSlot];
      tgt[movePickSlot] = all[idx];
      if (movePickParty) {
        if (!party.save()) {
          memcpy(tgt, before, sizeof(before));
          sfxPlay(SFX_DENY);
          return;
        }
      } else pet.saveNow();
      movePickOpen = false;
      return;
    }
    if (y > 380) movePickOpen = false;   // only the bottom BACK band (#24)
    return;
  }
  if (partyOpen) {
    partyTap(x, y);
    return;
  }
  if (galleryOpen) {
    if (galleryPick) {
      int r = regionPickTap(x, y, RPICK_FOR_DEX);
      if (r >= 0) {
        galleryRegion = (uint8_t)r;
        galleryPage = 0;
        galleryClampPage();
        galleryDetail = 0;
        galleryDirty = true;
        galleryPick = false;
        sfxPlay(SFX_TAP);
      } else if (y > 380) {
        galleryOpen = false;
      }
      return;
    }
    galleryTap(x, y);
    return;
  }
  if (kbOpen) {
    keyboardTap(x, y);
    return;
  }
  if (clockOpen) {
    clockTap(x, y);
    return;
  }
  if (pet.ceremony) return;  // durante la despedida no hay botones
  if (cardOpen) {
    if (cardPage == 0 && y < 84) openKeyboard();  // tocar el nombre = renombrar
    else if (cardPage == 2) {
      for (int i = 0; i < MOVE_SLOTS; i++) {   // tap a slot to change it
        int ry = MOVE_ROW_Y(i);
        if (x < 70 || x > 396 || y < ry || y > ry + 50) continue;
        sfxPlay(SFX_TAP);
        movePickParty = 0;      // the live pet
        movePickSlot = i;
        movePickPage = 0;
        movePickOpen = true;
        return;
      }
      if (y > 380) cardOpen = false;   // only the bottom BACK band (#24)
    } else if (y > 380) {
      cardOpen = false;
    }
    return;
  }
  if (spdOpen) {
    spdTap(x, y);
    return;
  }
  if (gameOpen) {
    gameTap(x, y);
    return;
  }
  if (choiceKind) {          // dialogo de decision: boton accion (arriba) / mantener (abajo)
    int c1t, c1b, c2t, c2b;
    uiConfirmRects(&c1t, &c1b, &c2t, &c2b);
    const bool inX = (x >= CONFIRM_BTN_X && x <= CONFIRM_BTN_X + CONFIRM_BTN_W);
    bool b1 = inX && y >= c1t && y <= c1b;   // accion
    bool b2 = inX && y >= c2t && y <= c2b;   // mantener / quedaros
    if (choiceKind == 1) {                 // evolucion
      if (b1) {
        int16_t options[EVO_BRANCH_MAX];
        if (pet.evoOptions(pet.speciesId, options) > 1) {
          evoPickOpen = true;
          evoPickPage = 0;
        } else {
          int16_t old = pet.speciesId;
          pet.evolve();
          evoPmd.load(old, pet.shiny);
        }
      }
      else if (b2) pet.declineEvolve();
    } else if (choiceKind == 3) {          // retirada a peticion
      if (b1) pet.startRetire();
      // b2 is simply "no": nothing to decline, the row is always there
    } else if (choiceKind == 2) {          // despedida
      if (b1) pet.startFarewell();
      else if (b2) pet.declineFarewell();
    }
    choiceKind = 0;
    return;
  }
  if (confirmUntil) {        // dialogo "soltar?": SI / NO
    if (deadlinePending(confirmUntil) && x >= 118 && x <= 218 && y >= 252 && y <= 304) {
      pet.release();
    }
    confirmUntil = 0;
    return;
  }
  if (careMenuKind) {        // fork: the care quick menu
    const int n = careMenuKind == 1 ? 4 : 2;
    const int w = n * (FEED_MENU_W / 4), mx = CX - w / 2;
    if (deadlinePending(careMenuUntil) && y >= FEED_MENU_Y && y <= FEED_MENU_Y + FEED_MENU_H &&
        x >= mx && x <= mx + w) {
      int slot = (x - mx) / (FEED_MENU_W / 4);
      if (slot >= n) slot = n - 1;
      const ItemKey k = careMenuKind == 1 ? CARE_FOOD_ITEMS[slot] : CARE_WASH_ITEMS[slot];
      if (!bag.count(k)) { sfxPlay(SFX_DENY); return; }   // none of that one: the menu stays
      const uint8_t r = pet.useCareItem((uint8_t)itemEntry(k).param);
      if (r != Pet::CARE_USED) { sfxPlay(SFX_DENY); careMenuKind = 0; return; }
      bag.consume(k);
      if (careMenuKind == 1) { eatItem = (uint8_t)(slot == 3 ? 4 : slot); sfxPlay(SFX_EAT); }
      else { startBathFx(); sfxPlay(SFX_HEART); }
    }
    careMenuKind = 0;
    return;
  }
  if (buffInfoUntil) {       // fork: the care badges' card: any tap closes it
    buffInfoUntil = 0;
    sfxPlay(SFX_TAP);
    return;
  }
  if (feedMenuUntil) {       // selector de comida
    if (deadlinePending(feedMenuUntil) && y >= FEED_MENU_Y && y <= FEED_MENU_Y + FEED_MENU_H &&
        x >= FEED_MENU_X && x <= FEED_MENU_X + FEED_MENU_W) {
      int item = (x - FEED_MENU_X) / (FEED_MENU_W / 4);
      if (item > 3) item = 3;
      eatItem = (uint8_t)item;
      if (item == 3) pet.feedCandy();
      else pet.feedBerry(item);
      sfxPlay(SFX_EAT);
    }
    feedMenuUntil = 0;
    return;
  }
  if (pet.isEgg()) {
    // the region pill first, or choosing a region would also crack the egg --
    // and a near miss is swallowed rather than counted, since three taps hatch
    if (eggRegionTap(x, y)) return;
    pet.eggTap();
    sfxPlay(SFX_TAP);
    return;
  }
  // boton de evolucion: abre el dialogo evolucionar/mantener
  if (pet.wantEvolveButton() && x >= EVO_BTN_X && x <= EVO_BTN_X + EVO_BTN_W &&
      y >= EVO_BTN_Y && y <= EVO_BTN_Y + EVO_BTN_H) {
    choiceKind = 1; choiceUntil = deadlineIn(12000);
    return;
  }
  // botones de final (mismo recuadro): escapada directa; despedida abre dialogo.
  //
  // The runaway does NOT ask, deliberately. A pet you have to authorise to
  // leave is not really at stake, and neglect having teeth is the whole premise.
  // What was actually wrong is that a night's sleep could reach this state at
  // all -- fixed where it belongs, in the drain, by having the creature put
  // itself to bed (Pet::tick, autoSleep).
  if (x >= FAR_BTN_X && x <= FAR_BTN_X + FAR_BTN_W &&
      y >= FAR_BTN_Y && y <= FAR_BTN_Y + FAR_BTN_H) {
    if (pet.canRunawayNow()) { pet.startRunaway(); return; }
    if (pet.wantFarewellButton()) { choiceKind = 2; choiceUntil = deadlineIn(12000); return; }
  }
  for (int i = 0; i < BTN_COUNT; i++) {
    int dx = x - buttons[i].cx, dy = y - buttons[i].cy;
    if (dx * dx + dy * dy <= BTN_HIT * BTN_HIT) {
      if (uiButtonDisabled(i)) { sfxPlay(SFX_DENY); return; }
      sfxPlay(SFX_TAP);
      if (i == BTN_FOOD) feedMenuUntil = deadlineIn(6000);
      else if (i == BTN_LIGHT) pet.toggleLight();
      else if (i == BTN_BATH) startBath();
      else trainOpen = true;
      return;
    }
  }
  // fork: the care badges, and the streak with its guard, explain themselves
  if (!pet.isEgg() && (careBuffsHit(x, y) || streakHit(x, y))) {
    buffInfoUntil = deadlineIn(8000);
    sfxPlay(SFX_TAP);
    return;
  }
  // tapping the name/status band opens the menu. This band was inert before,
  // and it sits clear of inPetZone (which starts at y 95).
  if (y >= 28 && y < 94) {
    menuOpen = true;
    sfxPlay(SFX_TAP);
    return;
  }
  // tocar al bicho = caricia
  if (inPetZone(x, y)) {
    pet.caress();
    if (!pet.sleeping) sfxPlay(SFX_HEART);
  }
}

// ---------- render ----------

bool gNight = false;  // noche real (por hora) o durmiendo: lo fija render()
uint16_t inkColor() { return gNight ? UI_INK_NIGHT : UI_INK; }

// ---------- escena de fondo: bioma del tipo + hora real del RTC ----------

#define C565(r, g, b) ((uint16_t)((((r) >> 3) << 11) | (((g) >> 2) << 5) | ((b) >> 3)))
#define HORIZON 232  // linea donde el cielo se encuentra con el suelo

uint16_t lerp565(uint16_t a, uint16_t b, int i, int n) {
  if (n <= 0) return a;
  int ar = (a >> 11) & 31, ag = (a >> 5) & 63, ab = a & 31;
  int br = (b >> 11) & 31, bg = (b >> 5) & 63, bb = b & 31;
  return (uint16_t)((((ar + (br - ar) * i / n) << 11)) |
                    (((ag + (bg - ag) * i / n) << 5)) | (ab + (bb - ab) * i / n));
}

void drawPmdActZ(PmdMon &m, uint8_t actId, int cx, int groundY, uint32_t t, bool loop, bool sil,
                 uint8_t maxS, uint16_t zoom100, uint16_t maxPx);
void drawPmdActM(PmdMon &m, uint8_t actId, int cx, int groundY, uint32_t t, bool loop, bool sil, uint8_t maxS);

static uint8_t speciesBiome(int16_t dex) {
  if (dex < 1 || dex > DEX_COUNT) return BIOME_MEADOW;
  const DexEntry &d = DEX_TBL[dex];
  if (d.type1 == T_GHOST || d.type2 == T_GHOST) return BIOME_GRAVEYARD;
  return d.biome;
}

static uint8_t sceneBiome() {
  if (gBiomeOverride >= 0) return (uint8_t)gBiomeOverride;
  // away on an Adventure: the scenery is wherever it went
  if (pet.advSite < ADV_SITE_COUNT && pet.advActive(advNow())) return ADV_SITES[pet.advSite].biome;
  return pet.isEgg() ? BIOME_MEADOW : speciesBiome(pet.speciesId);
}

// hora del dia 0-23 (de la hora real cacheada cada 30s; 13 si no hay reloj)
int sceneHour() {
  uint32_t e = pet.lastSeenEpoch;
  return e ? (int)((e / 3600) % 24) : 13;
}

// ground of each biome by day (at night it blends toward the night blue)
static const uint16_t BIOME_SOIL[BIOME_COUNT] = {
  C565(0x7e, 0xc0, 0x7f),  // BIOME_MEADOW
  C565(0xdc, 0xca, 0x94),  // BIOME_BEACH (sand)
  C565(0x3f, 0x78, 0x4c),  // BIOME_FOREST
  C565(0x5e, 0x40, 0x3c),  // BIOME_VOLCANO (dark basalt)
  C565(0xa8, 0x90, 0x6a),  // BIOME_MOUNTAIN
  C565(0xe6, 0xee, 0xf5),  // BIOME_SNOW
  C565(0x5e, 0x5a, 0x6e),  // BIOME_GRAVEYARD (cold violet-grey earth)
};

// One puffy cloud: a flat-bottomed body of overlapping circles, a soft shadow
// band under it and a highlight on the top puffs (from crenberries428/TamaPoke, MIT).
static void drawCloud(int cx, int cy, int s, uint16_t col, uint16_t shade) {
  auto px = [&](int v) { return v * s / 100; };
  int r1 = px(17), r2 = px(13), r3 = px(11), r4 = px(9);
  gfx->fillRoundRect(cx - px(30), cy + px(2), px(60), px(14), px(7), shade);
  gfx->fillCircle(cx + px(20), cy + px(5), r3, shade);
  gfx->fillCircle(cx - px(20), cy + px(6), r4, shade);
  gfx->fillRoundRect(cx - px(30), cy - px(2), px(60), px(14), px(7), col);
  gfx->fillCircle(cx - px(2), cy - px(6), r1, col);
  gfx->fillCircle(cx + px(18), cy + px(1), r2, col);
  gfx->fillCircle(cx - px(19), cy + px(3), r3, col);
  gfx->fillCircle(cx + px(30), cy + px(6), r4, col);
  gfx->fillCircle(cx - px(30), cy + px(7), r4, col);
}

void drawClouds(uint32_t now, uint16_t col, uint16_t shade) {
  static const int Y[3] = { 62, 108, 170 };
  static const int S[3] = { 120, 80, 100 };
  static const int OFS[3] = { 0, 190, 360 };
  static const int DIV[3] = { 70, 110, 90 };
  for (int k = 0; k < 3; k++) {
    int cx = (int)((now / DIV[k] + OFS[k]) % 600) - 70;
    drawCloud(cx, Y[k], S[k], col, shade);
  }
}

static void drawSun(int cx, int cy, int r, uint16_t core, uint16_t sky, uint32_t now) {
  for (int i = 0; i < 4; i++)
    gfx->fillCircle(cx, cy, r + 30 - i * 8, lerp565(sky, core, i + 1, 9));
  float a0 = (now % 24000) * (2.0f * PI / 24000.0f);
  for (int k = 0; k < 8; k++) {
    float a = a0 + k * (PI / 4.0f);
    float ca = cosf(a), sa = sinf(a), cb = cosf(a + 0.16f), sb = sinf(a + 0.16f);
    int r0 = r + 4, r1 = r + (k & 1 ? 20 : 28);
    gfx->fillTriangle(cx + (int)(ca * r0), cy + (int)(sa * r0),
                      cx + (int)(cb * r0), cy + (int)(sb * r0),
                      cx + (int)(ca * r1 + cb * r1) / 2, cy + (int)(sa * r1 + sb * r1) / 2,
                      lerp565(sky, core, 6, 9));
  }
  gfx->fillCircle(cx, cy, r, core);
  gfx->fillCircle(cx, cy, r - 5, lerp565(core, C565(0xff, 0xff, 0xff), 1, 3));
  gfx->fillCircle(cx - r / 3, cy - r / 3, r / 4, C565(0xff, 0xff, 0xff));
}

static void drawStars(uint32_t now, uint16_t top, uint16_t bot, int yMax) {
  static struct { int16_t x, y; uint16_t period, phase; uint8_t size; } st[STAR_COUNT];
  static bool rolled = false;
  if (!rolled) {
    for (int i = 0; i < STAR_COUNT; i++) {
      int x, y;
      do {
        x = 20 + random(426); y = 24 + random(yMax - 24);
      } while ((x - 233) * (x - 233) + (y - 233) * (y - 233) > 215 * 215);
      st[i] = { (int16_t)x, (int16_t)y, (uint16_t)(1400 + random(2600)),
                (uint16_t)random(4000), (uint8_t)(random(4) == 0 ? 2 : 1) };
    }
    rolled = true;
  }
  for (int i = 0; i < STAR_COUNT; i++) {
    int t = (int)((now + st[i].phase) % st[i].period) * 16 / st[i].period;
    int b = t < 8 ? t : 16 - t;
    int sy = st[i].y;
    uint16_t sky = lerp565(top, bot, sy, HORIZON);
    uint16_t c = lerp565(sky, C565(0xff, 0xff, 0xf0), 3 + b, 11);
    int sz = st[i].size * 2;
    gfx->fillRect(st[i].x, sy, sz, sz, c);
    if (st[i].size == 2 && b >= 5) {
      uint16_t d = lerp565(sky, c, 1, 2);
      gfx->fillRect(st[i].x - 3, sy + 1, 10, 2, d);
      gfx->fillRect(st[i].x + 1, sy - 3, 2, 10, d);
    }
  }
}

static void drawMoon(int cx, int cy, uint16_t sky) {
  const int R = 26, CR = 22, cutX = cx + 12;
  for (int i = 0; i < 4; i++)
    gfx->fillCircle(cx, cy, 50 - i * 6, lerp565(sky, C565(0xb8, 0xc4, 0xe0), i + 1, 12));
  uint16_t lit = C565(0xf2, 0xf0, 0xdc);
  for (int dy = -R; dy <= R; dy++) {
    int mw = (int)sqrtf((float)(R * R - dy * dy));
    int x0 = cx - mw, x1 = cx + mw;
    if (abs(dy) >= CR) { gfx->fillRect(x0, cy + dy, x1 - x0 + 1, 1, lit); continue; }
    int cw = (int)sqrtf((float)(CR * CR - dy * dy));
    int c0 = cutX - cw;
    if (c0 > x0) gfx->fillRect(x0, cy + dy, min(c0, x1 + 1) - x0, 1, lit);
    if (cutX + cw < x1) gfx->fillRect(cutX + cw + 1, cy + dy, x1 - cutX - cw, 1, lit);
  }
  uint16_t cr = C565(0xd6, 0xd6, 0xc2);
  gfx->fillCircle(cx - 18, cy + 8, 3, cr);
  gfx->fillCircle(cx - 20, cy - 8, 2, cr);
  gfx->fillCircle(cx - 12, cy + 18, 2, cr);
}

// Volcano biome, in the forest's style: layered tones lit from the sun side, and
// hand-built shapes rather than flat triangles. Back to front: a jagged distant
// range with a small second cone, a smoke plume lit from below, the main cone
// (craggy scanline-built edges, four rock tones, eroded gullies, a rim warmed by
// the crater), lava streams, an occasional eruption burst and lava bombs, glowing
// ground cracks, a small SLUGMA crawling far back, faceted boulders and a charred
// dead tree. The cone sits left of centre so its plume stays clear of the sun and
// moon (upper right). Keep the ground's lower left clear: poops land there (see
// drawPoops). The step counter covers the far left, the HUD everything below ~310.

// Cheap deterministic noise 0..255: fixed per (a, seed), so edges never shimmer.
static int volNoise(int a, int seed) {
  uint32_t v = (uint32_t)a * 374761393u + (uint32_t)seed * 668265263u;
  v = (v ^ (v >> 13)) * 1274126177u;
  return (int)((v >> 16) & 0xff);
}

// A boulder: a fan of facets around a noisy outline, tone chosen by the facet's
// facing (lit toward the upper right), with a lava rim-light on the lower left.
static void volBoulder(int cx, int cy, int r, int seed, bool night, uint16_t lava) {
  uint16_t t[4];
  if (night) { t[0] = C565(0x0c, 0x08, 0x0e); t[1] = C565(0x18, 0x12, 0x18); t[2] = C565(0x24, 0x1c, 0x24); t[3] = C565(0x34, 0x28, 0x30); }
  else       { t[0] = C565(0x2a, 0x1e, 0x22); t[1] = C565(0x42, 0x30, 0x34); t[2] = C565(0x5e, 0x46, 0x46); t[3] = C565(0x80, 0x60, 0x58); }
  const int N = 8;
  int vx[N + 1], vy[N + 1];
  for (int i = 0; i < N; i++) {
    float an = i * 6.2832f / N;
    int rr = r * (78 + volNoise(i, seed) % 30) / 100;
    vx[i] = cx + (int)(cosf(an) * rr * 1.25f);                // wider than tall: it sits on the ground
    vy[i] = cy + (int)(sinf(an) * rr * 0.8f);
  }
  vx[N] = vx[0]; vy[N] = vy[0];
  for (int i = 0; i < N; i++) {
    float an = (i + 0.5f) * 6.2832f / N;                       // facet facing; y is down, so up-right is negative sin
    float lit = cosf(an) * 0.6f - sinf(an) * 0.8f;             // dot with the sun direction
    uint16_t c = lit > 0.75f ? t[3] : (lit > 0.2f ? t[2] : (lit > -0.4f ? t[1] : t[0]));
    gfx->fillTriangle(cx, cy - r / 6, vx[i], vy[i], vx[i + 1], vy[i + 1], c);
  }
  uint16_t rim = lerp565(t[0], lava, 1, 2);                    // lava glow along the lower-left edge
  for (int i = 3; i <= 5; i++) gfx->drawLine(vx[i], vy[i], vx[i + 1], vy[i + 1], rim);
}

// Charred dead tree: forked bare limbs, a lit edge, and ember cracks that pulse.
// Thickness steps down limb by limb; the tips sway.
static void volDeadTree(int cx, int footY, uint32_t now, float sway, bool night, uint16_t lava) {
  uint16_t ch  = night ? C565(0x14, 0x0e, 0x10) : C565(0x2e, 0x22, 0x22);
  uint16_t chL = night ? C565(0x24, 0x1a, 0x1c) : C565(0x58, 0x40, 0x3a);
  static const int16_t LB[12][5] = {                          // x0 y0 x1 y1 width
    { 0, 0, -3, -50, 4 }, { -3, -50, 2, -96, 3 },
    { -3, -50, -26, -74, 2 }, { -26, -74, -38, -98, 2 },
    { -3, -56, 22, -72, 2 }, { 22, -72, 34, -100, 2 },
    { 2, -96, -12, -122, 2 }, { 2, -96, 16, -118, 2 },
    { -38, -98, -47, -110, 1 }, { 34, -100, 45, -111, 1 },
    { -12, -122, -18, -136, 1 }, { 16, -118, 25, -132, 1 } };
  for (int i = 0; i < 4; i++)                                // root flare
    gfx->fillTriangle(cx + (i < 2 ? -14 : 14), footY + 2, cx + (i < 2 ? -4 : 4), footY - 14, cx + (i < 2 ? -4 : 4), footY + 2, ch);
  for (int i = 0; i < 12; i++) {
    int x0 = cx + LB[i][0] + (int)(sway * -LB[i][1] / 100.0f), y0 = footY + LB[i][1];
    int x1 = cx + LB[i][2] + (int)(sway * -LB[i][3] / 100.0f), y1 = footY + LB[i][3];
    for (int w = 0; w < LB[i][4]; w++) gfx->drawLine(x0 + w - LB[i][4] / 2, y0, x1 + w - LB[i][4] / 2, y1, ch);
    gfx->drawLine(x0 + LB[i][4] / 2, y0, x1 + LB[i][4] / 2, y1, chL);            // lit right edge
  }
  float pulse = (sinf(now / 600.0f) + 1.0f) * 0.5f;
  uint16_t ember = lerp565(lava, C565(0xff, 0xd0, 0x58), (int)(pulse * 4), 8);
  static const int8_t EM[5][3] = { { -1, -14, 8 }, { 0, -30, 6 }, { -3, -52, 6 }, { 1, -74, 7 }, { -27, -80, 5 } };
  for (int i = 0; i < 5; i++)                                // glowing cracks in the char
    gfx->fillRect(cx + EM[i][0] + (int)(sway * -EM[i][1] / 100.0f), footY + EM[i][1], 1, EM[i][2], ember);
}

// A small SLUGMA creeping along the ground far behind the pet. Loaded once on
// entering the volcano (~140 KB of PSRAM) and freed when the biome changes.
static PmdMon gVolcanoMon;
static bool gVolcanoTried = false;

static void drawVolcano(uint32_t now, bool night, uint16_t top, uint16_t bot) {
  const int VX = 170, VT = HORIZON - 104, B = HORIZON + 2;   // crater centre, cone top, base
  float pulse = (sinf(now / 420.0f) + 1.0f) * 0.5f;          // 0..1
  uint16_t rockD = night ? C565(0x0e, 0x0a, 0x10) : C565(0x34, 0x24, 0x28);
  uint16_t rock  = night ? C565(0x1c, 0x16, 0x1c) : C565(0x56, 0x3e, 0x40);
  uint16_t rockM = night ? C565(0x2a, 0x20, 0x28) : C565(0x74, 0x52, 0x4c);
  uint16_t rockL = night ? C565(0x3a, 0x2e, 0x36) : C565(0x98, 0x6c, 0x60);
  uint16_t lava  = lerp565(C565(0xe8, 0x4a, 0x14), C565(0xff, 0x9a, 0x2a), (int)(pulse * 8), 8);
  uint16_t hot   = C565(0xff, 0xd0, 0x58);
  auto skyAt = [&](int y) { return lerp565(top, bot, y < 0 ? 0 : y, HORIZON); };
  auto hw = [&](int y) { return 26 + (y - VT) * 100 / (B - VT); };   // cone half-width at y
  auto seg = [&](int x0, int x1, int y, uint16_t c) { if (x1 > x0) gfx->fillRect(x0, y, x1 - x0, 2, c); };

  // heat glow along the horizon, then a jagged distant range and a small far cone
  gfx->fillRect(0, HORIZON - 12, 466, 14, lerp565(skyAt(HORIZON), lava, 1, 7));
  uint16_t far = lerp565(rock, skyAt(HORIZON - 40), 1, 2);
  for (int x = -10; x < 480; x += 14) {                      // ridge profile interpolated between noisy peaks
    int h1 = 14 + volNoise(x / 14, 11) % 30, h2 = 14 + volNoise(x / 14 + 1, 11) % 30;
    gfx->fillTriangle(x, B, x + 14, B, x, B - h1, far);
    gfx->fillTriangle(x + 14, B, x + 14, B - h2, x, B - h1, far);
  }
  gfx->fillTriangle(330, B, 480, B, 400, HORIZON - 54, far);                              // far second cone
  gfx->fillRect(393, HORIZON - 56, 14, 3, lerp565(far, lava, 1, 3 + (int)(pulse * 1)));  // its faint crater glow

  // smoke: puffs rise, grow and fade; each is a dark body with a lighter disc
  // low on it, so the young ones read as lit orange from the crater below
  uint16_t smoke = night ? C565(0x34, 0x2c, 0x3c) : C565(0x5c, 0x4a, 0x50);
  for (int k = 0; k < 7; k++) {
    int t = (int)((now / 36 + k * 31) % 217);               // 0..216 life of one puff
    int y = VT - 6 - t;
    int x = VX + 6 + t / 3 + (int)(sinf((t + k * 20) / 22.0f) * 8);
    int r = 10 + t / 8;
    uint16_t c = lerp565(smoke, skyAt(y), t, 217);
    uint16_t glowC = t < 90 ? lerp565(c, lava, 90 - t, 260) : lerp565(c, C565(0xff, 0xff, 0xff), 1, night ? 14 : 8);
    gfx->fillCircle(x, y, r, c);
    gfx->fillCircle(x + 1, y + r / 4, r * 65 / 100, glowC);
  }

  // lightning flickering inside the plume every few seconds
  if (now % 5200 < 140) {
    int lx = VX + 30, ly = VT - 120;
    uint16_t bolt = C565(0xff, 0xf4, 0xc8);
    static const int8_t Z[5][2] = { { 0, 0 }, { -9, 14 }, { 6, 28 }, { -8, 44 }, { 2, 62 } };
    for (int i = 0; i < 4; i++) {
      gfx->drawLine(lx + Z[i][0], ly + Z[i][1], lx + Z[i + 1][0], ly + Z[i + 1][1], bolt);
      gfx->drawLine(lx + Z[i][0] + 1, ly + Z[i][1], lx + Z[i + 1][0] + 1, ly + Z[i + 1][1], bolt);
    }
  }

  // main cone, one 2 px scanline at a time: noisy edges, four rock bands whose
  // borders wobble, lava warmth near the rim, and rock/light specks
  for (int y = VT; y <= B; y += 2) {
    int w = hw(y);
    int xl = VX - w + volNoise(y / 4, 1) % 5 - 2, xr = VX + w + volNoise(y / 4, 2) % 5 - 2, W = xr - xl;   // noise per 8 px: craggy, not stair-stepped
    int wob = (int)(sinf(y / 9.0f) * 4.0f);
    int b1 = xl + W * 30 / 100 + wob + volNoise(y, 3) % 7 - 3;
    int b2 = xl + W * 55 / 100 - wob + volNoise(y, 4) % 7 - 3;
    int b3 = xl + W * 76 / 100 + wob + volNoise(y, 5) % 7 - 3;
    int k = y < VT + 30 ? (30 - (y - VT)) * (50 + (int)(pulse * 14)) / 30 : 0;   // lava warmth, 0..~64
    seg(xl, b1, y, k ? lerp565(rockD, lava, k, 160) : rockD);
    seg(b1, b2, y, k ? lerp565(rock, lava, k, 160) : rock);
    seg(b2, b3, y, k ? lerp565(rockM, lava, k, 160) : rockM);
    seg(b3, xr, y, k ? lerp565(rockL, lava, k, 160) : rockL);
    if (volNoise(y, 6) < 70 && W > 4) gfx->fillRect(xl + volNoise(y, 7) % W, y, 3, 2, rockD);
    if (volNoise(y, 8) < 60 && xr > b3 + 3) gfx->fillRect(b3 + volNoise(y, 9) % (xr - b3 - 2), y, 2, 2, lerp565(rockL, C565(0xff, 0xff, 0xff), 1, 6));
  }
  for (int g = 0; g < 6; g++)                                // eroded gullies fanning from the rim
    for (int y = VT + 12; y < B - 4; y += 3) {
      int x = VX + (g * 46 - 115) * (y - VT) / (B - VT) + volNoise(y + g * 31, 12) % 5 - 2;
      gfx->fillRect(x, y, 2, 3, rockD);
    }
  volBoulder(VX - 98, B + 6, 8, 5, night, lava);              // a few boulders at the foot
  volBoulder(VX + 58, B + 8, 9, 6, night, lava);
  volBoulder(VX + 108, B + 4, 6, 7, night, lava);

  // crater: a rocky lip, a dark throat, a lava lake with a hot centre and bubbles
  gfx->fillRoundRect(VX - 34, VT - 9, 68, 17, 8, rockM);
  gfx->fillRoundRect(VX - 34, VT - 9, 68, 5, 3, rockL);                       // lit lip
  gfx->fillRoundRect(VX - 28, VT - 6, 56, 11, 5, rockD);
  gfx->fillRoundRect(VX - 25, VT - 5, 50, 9, 4, lava);
  gfx->fillRoundRect(VX - 13, VT - 3, 26, 4, 2, hot);
  for (int i = 0; i < 3; i++)                                                  // bubbles popping
    if ((now / 260 + i * 2) % 5 < 2) gfx->fillCircle(VX - 16 + i * 16 + (int)(sinf(now / 300.0f + i) * 3), VT - 3, 2, hot);

  // lava streams, wiggling, white-hot at the top, with a bright core and a glow at the foot
  const int SX[3] = { VX - 10, VX + 8, VX + 18 };
  const int SD[3] = { -34, -4, 40 };                         // total drift of each stream
  const int SL[3] = { 96, 70, 100 };                         // length
  for (int i = 0; i < 3; i++) {
    for (int y = 0; y < SL[i]; y += 2) {
      int x = SX[i] + SD[i] * y / SL[i] + (int)(sinf(y / 9.0f + i * 2) * 3);
      gfx->fillRect(x - 3, VT + 4 + y, 7, 3, lerp565(lava, rockD, 1, 5));   // dark crust edge
      gfx->fillRect(x - 2, VT + 4 + y, 5, 3, y < 10 ? hot : lava);
      gfx->fillRect(x - 1, VT + 4 + y, 2, 3, lerp565(lava, hot, 1, 2));     // core
      if (y > 20 && volNoise(y + i * 17, 16) < 50) gfx->fillRect(x - 2, VT + 4 + y, 5, 3, lerp565(lava, rockD, 2, 3));   // cooled crust patches
    }
    int fx = SX[i] + SD[i];
    if (VT + 4 + SL[i] > B - 14) gfx->fillCircle(fx, B - 2, 6 + (int)(pulse * 2), lerp565(rock, lava, 1, 2));
  }

  // every ~9 s the crater erupts for a second: a fountain of sparks and a flare
  uint32_t ep = now % 9000;
  if (ep < 1100) {
    int et = (int)(ep * 100 / 1100);                         // 0..99
    gfx->fillCircle(VX, VT - 2, 16 * (100 - et) / 100 + 4, lerp565(lava, hot, 1, 2));
    for (int i = 0; i < 16; i++) {
      int dx = (volNoise(i, 17) % 121) - 60, vy = 70 + volNoise(i, 18) % 70;
      int x = VX + dx * et / 100, y = VT - vy * et / 100 + 90 * et * et / 10000;
      if (y > 14 && y < B - 4) gfx->fillRect(x, y, 3, 3, i & 1 ? hot : lava);
    }
  }

  // lava bombs: thrown from the crater on arcs, trailing sparks
  static const int8_t BVX[4] = { -92, -40, 56, 104 };         // horizontal reach
  static const uint8_t BH[4] = { 130, 104, 120, 90 };         // arc height
  for (int k = 0; k < 4; k++) {
    for (int tr = 0; tr < 3; tr++) {                         // head, then two fading trail dots
      int ph = (int)((now / 12 + k * 50) % 210) - tr * 5;     // 0..209, tr steps back in time
      if (ph < 0 || ph >= 150) continue;
      int x = VX + BVX[k] * ph / 150;
      int y = VT - 4 * BH[k] * ph * (150 - ph) / (150 * 150);
      uint16_t c = tr == 0 ? hot : (tr == 1 ? lava : lerp565(skyAt(y), lava, 1, 2));
      int sz = tr == 0 ? 5 : (tr == 1 ? 4 : 3);
      if (y > 14 && y < B - 4) gfx->fillRect(x - sz / 2, y - sz / 2, sz, sz, c);
    }
  }

  // cracked ground: thin jagged fissures with dim lava showing through, kept to
  // the edges and well under the stream brightness so the pet stays the focus
  static const int16_t CK[5][8][2] = {                        // x,y points, x < 0 ends the line
    { { 332, 236 }, { 348, 248 }, { 338, 262 }, { 362, 274 }, { 354, 290 }, { 378, 304 }, { -1, 0 } },
    { { 348, 248 }, { 372, 254 }, { 390, 246 }, { -1, 0 } },
    { { 414, 240 }, { 426, 256 }, { 416, 270 }, { 442, 284 }, { -1, 0 } },
    { { 112, 238 }, { 126, 250 }, { 116, 262 }, { 138, 272 }, { -1, 0 } },
    { { 262, 246 }, { 274, 260 }, { 266, 274 }, { 286, 286 }, { -1, 0 } } };
  uint16_t crack = lerp565(lerp565(rockD, lava, 5, 8), lava, (int)(pulse * 3), 8);
  for (int c = 0; c < 5; c++)
    for (int i = 0; CK[c][i + 1][0] >= 0; i++) {
      int x0 = CK[c][i][0], y0 = CK[c][i][1], x1 = CK[c][i + 1][0], y1 = CK[c][i + 1][1];
      gfx->drawLine(x0 - 1, y0, x1 - 1, y1, rockD);           // dark lip either side
      gfx->drawLine(x0 + 1, y0, x1 + 1, y1, rockD);
      gfx->drawLine(x0, y0, x1, y1, crack);
    }

  // a SLUGMA creeping along behind the pet, slowly
  if (!gVolcanoTried) { gVolcanoTried = true; gVolcanoMon.load(218, false); }
  if (gVolcanoMon.loaded) {
    const uint32_t P = 34000;
    uint32_t u = now % (2 * P);
    bool right = u < P;
    uint32_t tri = right ? u : 2 * P - u;
    int x = 250 + (int)(100ULL * tri / P);
    uint8_t act = right ? PMD_WALKR : PMD_WALKL;
    if (!gVolcanoMon.has(act)) act = PMD_IDLE;
    drawPmdActZ(gVolcanoMon, act, x, 262, now, true, false, 2, 70, 220);
  }

  // faceted boulders in front, on the right and the middle ground
  volBoulder(412, 296, 17, 1, night, lava);
  volBoulder(380, 302, 10, 2, night, lava);
  volBoulder(306, 292, 11, 3, night, lava);
  volBoulder(452, 300, 12, 4, night, lava);
  // the charred tree last, so it stands in front
  volDeadTree(436, 274, now, sinf(now / 1700.0f) * 2.0f, night, lava);

  // ash drifting down across the sky, embers rising from the crater
  for (int a = 0; a < 14; a++) {
    int x = (a * 67 + (int)(now / 70) + a * a * 5) % 466;
    int y = (a * 41 + (int)(now / 34)) % (HORIZON - 30) + 24;
    gfx->fillRect(x, y, 2, 2, lerp565(skyAt(y), rockD, 1, 2));
  }
  for (int e = 0; e < 8; e++) {
    int life = (int)((now / (14 + e * 2) + e * 53) % 190);
    int x0 = VX - 20 + e * 6;
    int y0 = VT;
    int x = x0 + (int)(sinf((life + e * 17) / 14.0f) * 10);
    int y = y0 - life;
    if (y < 20) continue;
    gfx->fillRect(x, y, life < 120 ? 3 : 2, life < 120 ? 3 : 2, life < 120 ? hot : lava);
  }
}

// Beach biome: a hazy island and a sailboat on a banded sea whose crests drift
// at depth-scaled speeds, a glitter path under the sun or moon, gulls by day, a
// tide that washes foam in and out over wet sand, an EXEGGUTOR pacing the
// shore, a WINGULL overhead and shells.
// The sea horizon is higher than HORIZON so there is room for water above the
// pet; the lower left stays bare (poops land there, see drawPoops).
#define SEA_TOP 176   // sea horizon y

// A small EXEGGUTOR strolls the shore far behind the pet and a WINGULL flies
// over. Each PMD sprite (~140 KB of PSRAM) is loaded once on entering the beach
// and freed when the biome changes.
static PmdMon gBeachMon;
static PmdMon gBeachBird;          // WINGULL, wheeling across the sky by day
static bool gBeachBirdTried = false;
static bool gBeachTried = false;   // one load attempt per visit: no SD must not retry every frame

static void drawBeach(uint32_t now, bool night, int h, uint16_t top, uint16_t bot, uint16_t soil) {
  bool sunset = !night && h >= 18, sunrise = !night && h < 8;
  auto skyAt = [&](int y) { return lerp565(top, bot, y < 0 ? 0 : y, HORIZON); };

  uint16_t farC, nearC;
  if (night)  { farC = C565(0x1e, 0x38, 0x58); nearC = C565(0x0c, 0x1c, 0x34); }
  else        { farC = C565(0x86, 0xcc, 0xdc); nearC = C565(0x2a, 0x82, 0xb0); }
  if (sunset || sunrise) {                                  // tint the water by the sky
    farC = lerp565(farC, bot, 1, 3);
    nearC = lerp565(nearC, bot, 1, 5);
  }
  uint16_t crest = night ? lerp565(nearC, C565(0x8a, 0xa8, 0xd0), 1, 3) : lerp565(farC, C565(0xff, 0xff, 0xff), 2, 3);

  // distant island and sailboat sit on the horizon, hazed toward the sky
  uint16_t isl = lerp565(night ? C565(0x10, 0x20, 0x1c) : C565(0x3e, 0x72, 0x56), skyAt(SEA_TOP), 1, 3);
  gfx->fillCircle(408, SEA_TOP + 2, 24, isl);
  gfx->fillCircle(380, SEA_TOP + 4, 15, isl);
  if (!night) {
    int bob = (int)(sinf(now / 700.0f) * 1.5f);
    int bx = 172;
    gfx->fillTriangle(bx - 1, SEA_TOP - 22 + bob, bx - 1, SEA_TOP - 4 + bob, bx + 11, SEA_TOP - 4 + bob, C565(0xff, 0xff, 0xff));
    gfx->fillTriangle(bx - 3, SEA_TOP - 17 + bob, bx - 3, SEA_TOP - 4 + bob, bx - 13, SEA_TOP - 4 + bob, lerp565(C565(0xff, 0xff, 0xff), skyAt(SEA_TOP), 1, 4));
    gfx->fillRect(bx - 12, SEA_TOP - 3 + bob, 26, 3, C565(0x7a, 0x4a, 0x30));
  }

  // sea: depth bands, haze at the horizon
  const int ROWS = 6, RH = 11;
  for (int r = 0; r < ROWS; r++)
    gfx->fillRect(0, SEA_TOP + r * RH, 466, RH, lerp565(farC, nearC, r, ROWS - 1));
  gfx->fillRect(0, SEA_TOP, 466, 3, lerp565(skyAt(SEA_TOP), farC, 1, 2));

  // drifting crests: farther rows are slower and shorter (parallax)
  for (int r = 0; r < ROWS; r++) {
    int y0 = SEA_TOP + r * RH;
    for (int k = 0; k < 7; k++) {
      int x = ((k * 83 + r * 37) + (int)(now / (52 - r * 6))) % 540 - 40;
      int yy = y0 + 5 + (int)(sinf(now / 520.0f + k + r) * 2);
      int w = 10 + r * 5;
      gfx->fillRect(x, yy, w, 2, crest);
      gfx->fillRect(x + w / 3, yy + 2, w / 3, 1, lerp565(lerp565(farC, nearC, r, ROWS - 1), crest, 1, 2));
    }
  }

  // glitter path under the sun (or moon): flickering dashes that widen toward us
  int gx = sunset ? 233 : 360;
  uint16_t gl = night ? C565(0xd8, 0xe0, 0xf0) : C565(0xff, 0xf4, 0xd0);
  for (int r = 0; r < ROWS; r++)
    for (int k = 0; k < 4; k++) {
      if ((now / 140 + k * 2 + r * 3) % 4 == 0) continue;     // flicker
      int dx = (int)(sinf(now / 420.0f + k * 1.9f + r) * (5 + r * 5));
      int w = 4 + r * 2;
      gfx->fillRect(gx + dx - w / 2, SEA_TOP + r * RH + 2 + k * 2, w, 1, gl);
    }

  // sand, then the tide: per column the water reaches ye(x), wet sand just beyond
  gfx->fillRect(0, SEA_TOP + ROWS * RH, 466, 466 - (SEA_TOP + ROWS * RH), soil);
  uint16_t wet = lerp565(soil, night ? C565(0x08, 0x0c, 0x18) : C565(0x70, 0x5a, 0x3c), 1, 4);
  for (int x = 0; x < 466; x += 4) {
    int ye = 252 + (int)(sinf(now / 1100.0f + x / 46.0f) * 6);
    gfx->fillRect(x, SEA_TOP + ROWS * RH, 4, ye - (SEA_TOP + ROWS * RH), nearC);
    gfx->fillRect(x, ye, 4, 14, wet);
    gfx->fillRect(x, ye - 1, 4, 3, night ? C565(0xa8, 0xc0, 0xe0) : C565(0xff, 0xff, 0xff));      // foam line
    if (((x / 4) + (int)(now / 300)) % 3) gfx->fillRect(x, ye + 5, 4, 1, lerp565(wet, crest, 1, 2));  // thin trail
  }

  // a WINGULL crossing the sky by day, turning round at each edge: the same
  // triangle-wave beat as the walkers, with a slow bob. Its walk cycle is the
  // wingbeat, so the walk action doubles as flying.
  if (!night && !gBeachBirdTried) { gBeachBirdTried = true; gBeachBird.load(278, false); }
  if (!night && gBeachBird.loaded) {
    const uint32_t P = 17000;
    uint32_t u = (now + 5000) % (2 * P);
    bool right = u < P;
    uint32_t tri = right ? u : 2 * P - u;
    int x = -40 + (int)(540ULL * tri / P);
    int y = 156 + (int)(sinf(now / 900.0f) * 9.0f);
    uint8_t act = right ? PMD_WALKR : PMD_WALKL;
    if (!gBeachBird.has(act)) act = PMD_IDLE;
    drawPmdActZ(gBeachBird, act, x, y, now, true, false, 1, 140, 220);
  }

  // an EXEGGUTOR pacing the waterline, small and far, turning at each end of its
  // beat. Behind the pet, in front of the sea.
  if (!gBeachTried) { gBeachTried = true; gBeachMon.load(103, false); }
  if (gBeachMon.loaded) {
    static const struct { int16_t y; uint16_t zoom; uint32_t period; uint32_t phase; int16_t lo, hi; } WK[1] = {
      { 262, 125, 30000, 0, 50, 420 } };
    for (int i = 0; i < 1; i++) {
      uint32_t u = (now + WK[i].phase) % (2 * WK[i].period);
      bool right = u < WK[i].period;
      uint32_t tri = right ? u : 2 * WK[i].period - u;
      int x = WK[i].lo + (int)((WK[i].hi - WK[i].lo) * (uint64_t)tri / WK[i].period);
      uint8_t act = right ? PMD_WALKR : PMD_WALKL;
      if (!gBeachMon.has(act)) act = PMD_IDLE;
      drawPmdActZ(gBeachMon, act, x, WK[i].y, now, true, false, 1, WK[i].zoom, 220);
    }
  }

  // shells and a starfish on the dry sand, on the right where the pet is not
  gfx->fillCircle(366, 296, 5, night ? C565(0x70, 0x58, 0x60) : C565(0xf0, 0xb8, 0xb0));
  gfx->fillCircle(366, 296, 2, lerp565(soil, C565(0xff, 0xff, 0xff), 1, 3));
  uint16_t star = night ? C565(0x80, 0x48, 0x30) : C565(0xf0, 0x7a, 0x3a);
  for (int a = 0; a < 5; a++) {
    float an = a * 1.2566f - 1.5708f;
    gfx->fillTriangle(424, 292, 424 + (int)(cosf(an) * 11), 292 + (int)(sinf(an) * 11),
                      424 + (int)(cosf(an + 0.6f) * 4), 292 + (int)(sinf(an + 0.6f) * 4), star);
  }

  // gulls drifting across the sky by day, clear of the header text above y 120
  if (!night)
    for (int g = 0; g < 2; g++) {
      int x = (int)(now / 30 + g * 260) % 540 - 40;
      int y = 130 + g * 18 + (int)(sinf(now / 600.0f + g) * 4);
      int up = ((now / 200 + g) & 1) ? -4 : 2;
      uint16_t gc = lerp565(C565(0x30, 0x38, 0x48), skyAt(y), 1, 4);
      gfx->drawLine(x - 7, y + up, x, y, gc);
      gfx->drawLine(x, y, x + 7, y + up, gc);
    }
}

// Forest biome, back to front: two hazy tree lines, drifting mist, a small
// BEEDRILL and CATERPIE, two big trees on the right that sway, ferns and mushrooms on the ground, leaves
// drifting down by day and fireflies by night. The big trees stay right of the
// pet and below the sun and moon; the lower left is bare (poops land there, see
// drawPoops) and the step counter covers the far left.
// Tree-line layer: a mix of spiky pines and rounded leafy crowns, the kind and
// height fixed per x so nothing flickers. Crowns are two overlapping circles on
// a filled base; pines are single triangles.
static void forestRidge(int baseY, int step, int w, int hmin, int hmax, int seed, int x0, uint16_t col) {
  for (int x = x0; x < 480; x += step) {
    int hsh = (x * 37 + seed * 91) & 0x7fff;
    int ht = hmin + hsh % (hmax - hmin + 1);
    if ((hsh / 7) % 3 == 0) {                                // pine
      gfx->fillTriangle(x, baseY, x + w, baseY, x + w / 2, baseY - ht, col);
    } else {                                                 // leafy crown
      int r = ht * 2 / 5 + 4, cy = baseY - ht + r;
      gfx->fillCircle(x + w / 2 - r / 2, cy + r / 4, r, col);
      gfx->fillCircle(x + w / 2 + r / 2, cy, r - 1, col);
      gfx->fillRect(x + w / 2 - r, cy, 2 * r, baseY - cy, col);
    }
  }
}

// Leaf canopy tones, dark to bright, by day or night.
static void forestTones(bool night, uint16_t t[4]) {
  if (night) { t[0] = C565(0x08, 0x18, 0x12); t[1] = C565(0x0e, 0x26, 0x1a); t[2] = C565(0x16, 0x36, 0x24); t[3] = C565(0x20, 0x46, 0x30); }
  else       { t[0] = C565(0x24, 0x62, 0x38); t[1] = C565(0x38, 0x80, 0x44); t[2] = C565(0x5c, 0xa6, 0x4a); t[3] = C565(0x92, 0xcc, 0x58); }
}

// A leafy clump lit from the upper right: dark body, then mid, light and
// highlight discs stepping toward the sun, with a few leaf specks.
static void forestClump(int cx, int cy, int r, int seed, bool night) {
  uint16_t t[4]; forestTones(night, t);
  gfx->fillCircle(cx, cy, r, t[0]);
  gfx->fillCircle(cx + r / 8, cy - r / 8, r * 85 / 100, t[1]);
  gfx->fillCircle(cx + r / 4, cy - r / 4, r * 58 / 100, t[2]);
  gfx->fillCircle(cx + r * 3 / 8, cy - r * 3 / 8, r * 30 / 100, t[3]);
  for (int i = 0; i < 5; i++) {                              // specks of light and shade
    int hsh = (seed * 53 + i * 29) & 0xff;
    int dx = (hsh % (r + 1)) - r / 3, dy = ((hsh * 7) % (r + 1)) - r * 2 / 3;
    if (dx * dx + dy * dy < r * r * 7 / 10) gfx->fillRect(cx + dx, cy + dy, 2, 2, i & 1 ? t[3] : t[0]);
  }
}

// Broadleaf tree: flared roots, a barked trunk that forks, and a crown of
// clumps, with Oran berries in it. The whole crown sways; each clump also
// flutters a little on its own.
static void forestOak(int cx, int footY, uint32_t now, float sway, bool night) {
  uint16_t bark  = night ? C565(0x1c, 0x14, 0x12) : C565(0x5a, 0x3c, 0x28);
  uint16_t barkD = night ? C565(0x10, 0x0c, 0x0a) : C565(0x3c, 0x26, 0x1a);
  uint16_t barkL = night ? C565(0x2a, 0x1e, 0x1a) : C565(0x84, 0x5c, 0x3a);
  const int FORK = footY - 74;
  gfx->fillTriangle(cx - 16, footY + 2, cx - 6, footY - 16, cx - 6, footY + 2, bark);   // roots
  gfx->fillTriangle(cx + 16, footY + 2, cx + 6, footY - 16, cx + 6, footY + 2, bark);
  gfx->fillRect(cx - 7, FORK, 14, footY - FORK + 2, bark);
  gfx->fillRect(cx + 3, FORK, 4, footY - FORK + 2, barkL);                              // lit edge
  gfx->fillRect(cx - 7, FORK, 3, footY - FORK + 2, barkD);                              // shaded edge
  for (int i = 0; i < 5; i++)                                                           // bark grooves
    gfx->fillRect(cx - 2 + (i % 2) * 3, FORK + 8 + i * 13, 1, 9, barkD);
  int csx = (int)sway, ctop = FORK - 38;                                                // crown centre
  for (int k = 0; k < 2; k++) {                                                         // the two limbs
    int ex = cx + (k ? 24 : -22) + csx, ey = FORK - 26;
    for (int w = -1; w <= 1; w++) gfx->drawLine(cx + w, FORK + 2, ex + w, ey, bark);
  }
  static const int8_t CL[8][3] = { { -34, 26, 20 }, { 32, 28, 21 }, { -16, 6, 26 }, { 22, 4, 24 },
                                   { 0, -18, 24 }, { -40, 4, 16 }, { 38, 2, 16 }, { 0, 30, 20 } };
  for (int i = 0; i < 8; i++)                                                           // back to front, lower first
    forestClump(cx + CL[i][0] + csx + (int)(sinf(now / 1100.0f + i) * 1.5f),
                ctop + 28 + CL[i][1], CL[i][2], i + 3, night);
  uint16_t berry = night ? C565(0x20, 0x30, 0x70) : C565(0x4a, 0x78, 0xe0);
  static const int8_t BERRY[4][2] = { { -18, 18 }, { 14, 30 }, { 30, 14 }, { -4, 2 } };
  for (int i = 0; i < 4; i++) {
    int bx = cx + BERRY[i][0] + csx, by = ctop + 28 + BERRY[i][1];
    gfx->fillCircle(bx, by, 3, berry);
    gfx->fillRect(bx - 1, by - 1, 1, 1, night ? berry : C565(0xc8, 0xe0, 0xff));
  }
}

// A ragged pine: trunk plus four tiers with a jagged hem, three tones, the top
// tiers swaying most. The sun-facing (right) side is lit by day.
static void forestPine(int cx, int footY, int h, int w, float sway, bool night) {
  uint16_t trunk = night ? C565(0x20, 0x18, 0x14) : C565(0x5a, 0x3c, 0x28);
  uint16_t dark  = night ? C565(0x08, 0x14, 0x0e) : C565(0x1a, 0x4c, 0x32);
  uint16_t mid   = night ? C565(0x0c, 0x1e, 0x16) : C565(0x2a, 0x6c, 0x40);
  uint16_t lit   = night ? C565(0x12, 0x2c, 0x20) : C565(0x44, 0x92, 0x4c);
  int top = footY - 22 - h, tierH = h * 45 / 100, step = (h - tierH) / 3;
  gfx->fillRect(cx - 4, footY - 26, 8, 28, trunk);
  gfx->fillRect(cx + 1, footY - 26, 3, 28, night ? C565(0x2a, 0x1e, 0x1a) : C565(0x84, 0x5c, 0x3a));
  for (int i = 0; i < 4; i++) {
    int ay = top + i * step, by = ay + tierH;
    int hw = w * (45 + 18 * i) / 200;
    int sx = (int)(sway * (4 - i) / 4.0f);
    gfx->fillTriangle(cx + sx, ay, cx - hw, by, cx + hw, by, dark);
    gfx->fillTriangle(cx + sx, ay, cx + hw, by, cx - hw / 4, by, mid);
    gfx->fillTriangle(cx + sx, ay, cx + hw, by, cx + hw / 2, by, lit);
    for (int x = cx - hw; x < cx + hw; x += 7) {             // jagged hem: drooping boughs
      int t = x - cx + hw;
      uint16_t c = t > hw * 3 / 2 ? lit : (t > hw * 3 / 4 ? mid : dark);
      gfx->fillTriangle(x, by - 1, x + 7, by - 1, x + 3, by + 5 + (x & 3), c);
    }
  }
}

// A low bush: three clumps.
static void forestBush(int x, int y, int r, bool night) {
  forestClump(x - r * 2 / 3, y, r * 3 / 4, 1, night);
  forestClump(x + r * 2 / 3, y + 1, r * 3 / 4, 2, night);
  forestClump(x, y - r / 3, r, 3, night);
}

// A small BEEDRILL hovers and a CATERPIE crawls far behind the pet by day; a
// ZUBAT flutters about at night, swapped in as the hour changes. Each
// PMD sprite (~140 KB of PSRAM) is loaded once on entering the forest and freed
// when the biome changes.
static PmdMon gForestBee, gForestBug, gForestBat;   // bat: ZUBAT, night only
static bool gForestTried = false, gForestBatTried = false;

static void drawForest(uint32_t now, bool night, int h, uint16_t top, uint16_t bot, uint16_t soil) {
  auto skyAt = [&](int y) { return lerp565(top, bot, y < 0 ? 0 : y, HORIZON); };
  uint16_t farC = lerp565(night ? C565(0x10, 0x24, 0x2c) : C565(0x4a, 0x8c, 0x6c), skyAt(HORIZON - 40), 1, 2);
  uint16_t midC = lerp565(night ? C565(0x0c, 0x1c, 0x1c) : C565(0x2e, 0x6c, 0x4a), skyAt(HORIZON - 40), 1, 5);
  float sway = sinf(now / 1500.0f) * 3.0f;

  forestRidge(HORIZON + 2, 20, 30, 28, 50, 1, -10, farC);

  // mist: long soft streaks drifting slowly along the tree line
  uint16_t mist = lerp565(skyAt(HORIZON - 8), C565(0xff, 0xff, 0xff), 1, night ? 12 : 5);
  for (int k = 0; k < 4; k++) {
    int x = (int)((k * 170 + now / 70) % 640) - 140;
    gfx->fillRoundRect(x, HORIZON - 22 + (k & 1) * 12, 130, 9, 4, mist);
  }

  forestRidge(HORIZON + 2, 26, 38, 40, 72, 2, -4, midC);

  // the BEEDRILL drifts on a slow lissajous across the mid air, facing the way it
  // is heading; the CATERPIE crawls back and forth on the ground behind the ferns
  if (night) {                                               // day critters out, bat in
    if (gForestBee.loaded || gForestBug.loaded) { gForestBee.unload(); gForestBug.unload(); }
    gForestTried = false;
    if (!gForestBatTried) { gForestBatTried = true; gForestBat.load(41, false); }
  } else {
    if (gForestBat.loaded) gForestBat.unload();
    gForestBatTried = false;
  }
  if (night && gForestBat.loaded) {                          // erratic: two beats of different speed
    float a = now / 3100.0f, b = now / 1300.0f;
    int x = 190 + (int)(120.0f * sinf(a) + 30.0f * sinf(b * 1.7f));
    int y = 178 + (int)(22.0f * sinf(b) + 8.0f * sinf(a * 3.0f));
    uint8_t act = cosf(a) > 0 ? PMD_WALKR : PMD_WALKL;
    if (!gForestBat.has(act)) act = PMD_IDLE;
    drawPmdActZ(gForestBat, act, x, y, now, true, false, 1, 100, 220);
  }
  if (!night && !gForestTried) { gForestTried = true; gForestBee.load(15, false); gForestBug.load(10, false); }
  if (!night && gForestBug.loaded) {
    const uint32_t P = 26000;
    uint32_t u = now % (2 * P);
    bool right = u < P;
    uint32_t tri = right ? u : 2 * P - u;
    int x = 230 + (int)(150ULL * tri / P);
    uint8_t act = right ? PMD_WALKR : PMD_WALKL;
    if (!gForestBug.has(act)) act = PMD_IDLE;
    drawPmdActZ(gForestBug, act, x, 258, now, true, false, 2, 70, 220);
  }
  if (!night && gForestBee.loaded) {
    float ph = now / 5200.0f;
    int x = 190 + (int)(130.0f * sinf(ph));
    int y = 176 + (int)(16.0f * sinf(now / 1700.0f));
    uint8_t act = cosf(ph) > 0 ? PMD_WALKR : PMD_WALKL;
    if (!gForestBee.has(act)) act = PMD_IDLE;
    drawPmdActZ(gForestBee, act, x, y, now, true, false, 1, 110, 220);
  }

  // ferns and mushrooms, to the right of the pet
  uint16_t fern = night ? C565(0x16, 0x3a, 0x28) : C565(0x4c, 0xa0, 0x58);
  static const int16_t FN[3][2] = { { 306, 266 }, { 322, 288 }, { 338, 262 } };
  for (int f = 0; f < 3; f++)
    for (int b = -2; b <= 2; b++) {
      int ex = FN[f][0] + b * 7, ey = FN[f][1] - 16 + abs(b) * 4 + (int)(sway * 0.3f);
      gfx->drawLine(FN[f][0], FN[f][1], ex, ey, fern);
      gfx->drawLine(FN[f][0] + 1, FN[f][1], ex + 1, ey, fern);
    }
  uint16_t cap = night ? C565(0x70, 0x20, 0x28) : C565(0xe0, 0x44, 0x40);
  uint16_t stem = night ? C565(0x80, 0x78, 0x70) : C565(0xf4, 0xec, 0xdc);
  static const int16_t MU[3][3] = { { 360, 298, 7 }, { 376, 304, 5 }, { 346, 306, 4 } };
  for (int m = 0; m < 3; m++) {
    int x = MU[m][0], y = MU[m][1], r = MU[m][2];
    gfx->fillRect(x - r / 3, y - 2, r * 2 / 3 + 1, r, stem);
    gfx->fillRoundRect(x - r, y - r, r * 2, r + 1, r / 2 + 1, cap);
    gfx->fillRect(x - r / 2, y - r + 2, 2, 2, stem);
    gfx->fillRect(x + r / 3, y - r + 3, 2, 2, stem);
  }

  // the two big pines last, so they stand in front of everything else
  forestPine(384, 262, 66, 44, sway * 0.7f, night);
  forestOak(440, 272, now, sway, night);
  forestBush(404, 296, 13, night);

  if (!night) {  // leaves drifting down on a slow slant
    static const uint16_t LC[3] = { C565(0x6c, 0xb8, 0x4c), C565(0xd8, 0xc0, 0x40), C565(0xd8, 0x80, 0x38) };
    for (int i = 0; i < 6; i++) {
      int x = (i * 83 + (int)(now / 55) + (int)(sinf(now / 600.0f + i * 2.0f) * 12)) % 520 - 30;
      int y = (i * 47 + (int)(now / 30)) % 270 + 36;
      gfx->fillRect(x, y, 4, 2, LC[i % 3]);
      gfx->fillRect(x + 1, y + 2, 2, 1, LC[i % 3]);
    }
  } else {       // fireflies: bob about, each pulsing on its own beat
    uint16_t glow = C565(0xd8, 0xff, 0x70);
    for (int i = 0; i < 10; i++) {
      float pulse = (sinf(now / 350.0f + i * 2.0f) + 1.0f) * 0.5f;
      if (pulse < 0.25f) continue;
      int x = 40 + (i * 97) % 400 + (int)(sinf(now / 700.0f + i) * 14);
      int y = 170 + (i * 53) % 120 + (int)(cosf(now / 900.0f + i * 1.3f) * 10);
      gfx->fillRect(x - 1, y, 5, 3, lerp565(soil, glow, (int)(pulse * 4), 16));   // halo
      gfx->fillRect(x, y - 1, 3, 5, lerp565(soil, glow, (int)(pulse * 4), 16));
      gfx->fillRect(x, y, 3, 3, lerp565(soil, glow, (int)(pulse * 16), 16));
    }
  }
}

// Snow biome, drawn as the POLAR ICE: a flat pale sheet under a wide cold sky,
// a few faceted icebergs standing on it, one open lead, soft pressure ridges and
// cracks, and a thin wind-blown snowfall. At night a full aurora: swaying
// curtains of rays, bright at the base and fading green to cyan to violet,
// mirrored faintly in the ice. Deliberately sparse. Critters: a PIPLUP waddling
// slowly.
// Keep the lower left bare (poops land there, see drawPoops) and everything below
// the sun and moon.

// scanline ellipse (the emulator's GFX has no fillEllipse, and 1 px rows are cheap here)
static void snowEll(int cx, int cy, int rx, int ry, uint16_t c) {
  for (int dy = -ry; dy <= ry; dy++) {
    int w = (int)(rx * sqrtf(1.0f - (float)(dy * dy) / (float)(ry * ry)));
    if (w > 0) gfx->fillRect(cx - w, cy + dy, 2 * w, 1, c);
  }
}

// An iceberg: a fan of seven facets around a centre point, dark on the left to
// bright on the lit right, a darker waterline band and a turquoise glow where it
// meets the ice. 'haze' (0..8) fades it toward the sky for the distant ones.
static void iceberg(int cx, int baseY, int w, int h, int haze, uint16_t sky, uint16_t soil, bool night) {
  static const int8_t P[8][2] = {                              // x, y as percent of w, h (y up)
    { -50, 0 }, { -34, 50 }, { -12, 68 }, { 8, 100 }, { 30, 62 }, { 50, 0 }, { 0, 0 }, { -5, 25 } };
  uint16_t tone[4];
  if (night) { tone[0] = C565(0x20, 0x30, 0x58); tone[1] = C565(0x30, 0x44, 0x74); tone[2] = C565(0x44, 0x5c, 0x90); tone[3] = C565(0x64, 0x80, 0xb4); }
  else       { tone[0] = C565(0x8c, 0xb0, 0xd4); tone[1] = C565(0xb4, 0xd0, 0xe8); tone[2] = C565(0xd8, 0xea, 0xf6); tone[3] = C565(0xff, 0xff, 0xff); }
  for (int i = 0; i < 4; i++) tone[i] = lerp565(tone[i], sky, haze, 10);
  auto X = [&](int i) { return cx + P[i][0] * w / 100; };
  auto Y = [&](int i) { return baseY - P[i][1] * h / 100; };
  static const uint8_t FACE[7][3] = { { 7, 0, 1 }, { 7, 1, 2 }, { 7, 2, 3 }, { 7, 3, 4 }, { 7, 4, 5 }, { 7, 5, 6 }, { 7, 6, 0 } };
  static const uint8_t TONE[7] = { 0, 1, 2, 3, 2, 1, 0 };
  snowEll(cx, baseY + 2, w * 55 / 100, 4, lerp565(soil, night ? C565(0x30, 0x60, 0x90) : C565(0x70, 0xc8, 0xe0), 1, 3 + haze / 2));   // glow in the ice
  for (int f = 0; f < 7; f++)
    gfx->fillTriangle(X(FACE[f][0]), Y(FACE[f][0]), X(FACE[f][1]), Y(FACE[f][1]), X(FACE[f][2]), Y(FACE[f][2]), tone[TONE[f]]);
  gfx->fillRect(cx - w / 2, baseY - 2, w, 3, lerp565(tone[0], night ? C565(0x10, 0x20, 0x50) : C565(0x40, 0x78, 0xb0), 1, 2));   // waterline band
}

// Aurora: swaying curtains of vertical rays. Each column has its own base height,
// ray length and brightness, all moving; rays are brightest at the base, fade
// upward, and shift green -> cyan -> violet. Two layers at different phases give
// depth. Kept clear of the moon by dimming near it. Returns nothing; also tints
// the ice faintly through 'glowAt' so the sky seems to light the ground.
static void drawAurora(uint32_t now, uint16_t top, uint16_t bot, int moonX, int moonY) {
  float t = now / 1000.0f;
  for (int layer = 0; layer < 2; layer++)
    for (int x = 12; x < 454; x += 4) {
      float ph = layer * 1.9f;
      int base = 118 + layer * 14 + (int)(20.0f * sinf(x / 71.0f + t * 0.35f + ph) + 9.0f * sinf(x / 23.0f - t * 0.9f + ph));
      int len = 34 + (int)(24.0f * sinf(x / 43.0f + t * 0.5f + ph) + 12.0f * sinf(x / 15.0f + t * 1.3f));
      float br = 0.55f + 0.45f * sinf(x / 19.0f + t * 1.1f + ph * 2.0f);          // flicker along the curtain
      int dx = x - moonX, dy = base - len / 2 - moonY;
      float d2 = (float)(dx * dx + dy * dy);
      if (d2 < 3600.0f) continue;                                                    // inside 60 px of the moon: leave it alone
      if (d2 < 10000.0f) br *= (d2 - 3600.0f) / 6400.0f;                             // fade in out to 100 px
      if (len < 8 || br < 0.12f) continue;
      for (int j = 0; j < len; j += 6) {
        float f = (float)j / len;                                                    // 0 at the base, 1 at the tip
        int a = (int)(br * (1.0f - f) * (1.0f - f * 0.3f) * 20.0f) + 1;              // brighter at the base
        uint16_t c = f < 0.5f ? lerp565(C565(0x40, 0xff, 0x98), C565(0x40, 0xd8, 0xff), (int)(f * 20), 10)
                              : lerp565(C565(0x40, 0xd8, 0xff), C565(0xb0, 0x60, 0xff), (int)((f - 0.5f) * 20), 10);
        int y = base - j - 6;
        if (y < 18) break;
        gfx->fillRect(x, y, 4, 6, lerp565(lerp565(top, bot, y, HORIZON), c, a, 28));
      }
    }
}

// small walker (PIPLUP, or SEEL without the Sinnoh pack). The sprite is resident
// only while the biome is on screen (~110 KB of PSRAM).
static PmdMon gSnowMon;
static int16_t gSnowMonDex = 0;

static void drawSnow(uint32_t now, bool night, int h, uint16_t top, uint16_t bot, uint16_t soil) {
  auto skyAt = [&](int y) { return lerp565(top, bot, y < 0 ? 0 : y, HORIZON); };
  const int B = HORIZON + 2;
  uint16_t sW = night ? C565(0x98, 0xaa, 0xd0) : C565(0xf6, 0xfb, 0xff);
  uint16_t haze = skyAt(HORIZON - 30);

  if (night) drawAurora(now, top, bot, 360, 122);

  // distant icebergs on the horizon, hazed toward the sky
  iceberg(92, B, 120, 62, 3, haze, soil, night);
  iceberg(300, B, 80, 40, 4, haze, soil, night);
  gfx->fillRect(0, B - 1, 466, 3, lerp565(soil, haze, 1, 3));            // soft horizon line

  // the ice sheet: faint aurora glow in it at night, soft ridges, cracks, one open lead
  if (night) {
    float t = now / 1000.0f;
    for (int x = 0; x < 466; x += 8) {
      int a = 1 + (int)((sinf(x / 40.0f + t * 0.5f) + 1.0f) * 2.5f);
      gfx->fillRect(x, B + 2, 8, 22, lerp565(soil, C565(0x40, 0xe0, 0x98), a, 40));
    }
  }
  uint16_t shade = night ? C565(0x30, 0x40, 0x70) : C565(0xc0, 0xd4, 0xea);
  uint16_t lite = night ? C565(0x78, 0x8c, 0xb8) : C565(0xff, 0xff, 0xff);
  snowEll(240, 256, 84, 4, shade);                                      // two long, low pressure ridges
  snowEll(244, 254, 80, 3, lite);
  snowEll(150, 284, 60, 3, shade);
  snowEll(153, 283, 56, 2, lite);
  uint16_t crack = night ? C565(0x28, 0x38, 0x68) : C565(0x88, 0xa8, 0xd0);
  static const int16_t CK[2][6][2] = { { { 296, 246 }, { 312, 258 }, { 306, 270 }, { 330, 282 }, { 326, 296 }, { -1, 0 } },
                                       { { 100, 248 }, { 118, 256 }, { 112, 266 }, { -1, 0 } } };
  for (int c = 0; c < 2; c++)
    for (int i = 0; CK[c][i + 1][0] >= 0; i++)
      gfx->drawLine(CK[c][i][0], CK[c][i][1], CK[c][i + 1][0], CK[c][i + 1][1], crack);
  uint16_t water = night ? C565(0x10, 0x20, 0x4c) : C565(0x3c, 0x6c, 0x9c);   // the open lead, ice-rimmed
  snowEll(398, 272, 62, 6, night ? C565(0x70, 0x84, 0xb0) : C565(0xe8, 0xf2, 0xfa));
  snowEll(398, 272, 56, 4, water);
  snowEll(404, 271, 28, 1, lerp565(water, sW, 1, 3));                    // sky reflected in it
  iceberg(418, 276, 56, 42, 1, haze, soil, night);                       // one nearer berg beside it

  // sparkles on the ice: a few fixed spots, each twinkling on its own beat
  for (int i = 0; i < 8; i++) {
    int x = 130 + volNoise(i, 23) % 320, y = 244 + volNoise(i, 24) % 54;
    if (x < 200 && y > 262) continue;                        // poops land bottom left
    if ((now / 260 + i * 3) % 8 != 0) continue;
    gfx->fillRect(x, y, 2, 2, sW);
    gfx->fillRect(x - 2, y, 6, 1, lerp565(soil, sW, 1, 2));
    gfx->fillRect(x, y - 2, 1, 6, lerp565(soil, sW, 1, 2));
  }

  // the walker: a PIPLUP waddling slowly behind the pet at any hour (SEEL
  // instead if the Sinnoh pack is not on the card, so it is not left empty)
  if (!gSnowMonDex) {
    gSnowMonDex = 393;
    if (!gSnowMon.load(393, false)) { gSnowMonDex = 86; gSnowMon.load(86, false); }
  }
  if (gSnowMon.loaded) {
    const uint32_t P = 30000;
    uint32_t u = now % (2 * P);
    bool right = u < P;
    uint32_t tri = right ? u : 2 * P - u;
    int x = 250 + (int)(80ULL * tri / P);
    uint8_t act = right ? PMD_WALKR : PMD_WALKL;
    if (!gSnowMon.has(act)) act = PMD_IDLE;
    drawPmdActZ(gSnowMon, act, x, 262, now, true, false, 2, 70, 220);
  }

  // heavy snowfall in three depths, blown sideways by the wind: many small far
  // flakes, fewer big near ones, each with its own speed and a little wobble
  for (int d = 0; d < 3; d++) {
    int n = 46 - d * 12, sz = 2 + d, drift = 22 - d * 5, fall = 60 + d * 25;
    for (int i = 0; i < n; i++) {
      int x = (i * 71 + d * 37 + 466 + (int)(now / drift) + (int)(sinf(now / 700.0f + i) * 5.0f)) % 466;
      int y = (i * 53 + d * 29 + (int)(now / (38 - d * 9 - i % 3 * 3))) % (HORIZON + fall) - 10;
      if (night) { gfx->fillRect(x, y, sz, sz, d == 0 ? lerp565(skyAt(y), sW, 2, 3) : sW); continue; }
      uint16_t tint = C565(0xa8, 0xc4, 0xe4);                // by day white-on-pale is invisible: tint, plus a shadow
      if (d == 0) { gfx->fillRect(x, y, sz, sz, lerp565(skyAt(y), tint, 2, 3)); continue; }
      gfx->fillRect(x + 1, y + 1, sz, sz, tint);
      gfx->fillRect(x, y, sz, sz, C565(0xff, 0xff, 0xff));
    }
  }
}

// Meadow biome: an open flower meadow of tall grass in the wind. Layered rolling
// hills behind; in front, seven rows of long curved blades whose tips sway in a
// wave that travels across the field (brighter where it crests, stronger in
// gusts), with wildflowers standing above the grass and seed fluff drifting.
// Day: a small BUTTERFREE overhead and a RATTATA scurrying through the grass;
// night: fireflies and a VENOMOTH, everything darker. Kept calm. The lower left
// stays short and bare (poops land there, see drawPoops), the sun and moon clear.

// small residents: a flyer (BUTTERFREE by day, VENOMOTH at night) and a RATTATA
// by day, each loaded only while wanted and freed when the biome changes.
static PmdMon gMeadowFly, gMeadowWalk;
static int16_t gMeadowFlyDex = 0;
static bool gMeadowWalkTried = false;

static void drawMeadow(uint32_t now, bool night, int h, uint16_t top, uint16_t bot, uint16_t soil) {
  auto skyAt = [&](int y) { return lerp565(top, bot, y < 0 ? 0 : y, HORIZON); };
  const int B = HORIZON + 2;
  float gust = 1.0f + 0.6f * sinf(now / 3300.0f);             // 0.4..1.6: the wind comes and goes

  // layered hills: pale and hazy far away, richer green near, tiny bushes on the middle one
  uint16_t farH = lerp565(night ? C565(0x18, 0x34, 0x34) : C565(0x6c, 0xaa, 0x8c), skyAt(HORIZON - 30), 1, 3);
  uint16_t midH = night ? C565(0x14, 0x38, 0x2a) : C565(0x4c, 0x98, 0x58);
  snowEll(70, B, 150, 26, farH);
  snowEll(330, B, 170, 22, farH);
  snowEll(455, B, 100, 30, farH);
  snowEll(190, B + 2, 165, 18, midH);
  snowEll(425, B + 2, 125, 20, midH);
  forestBush(150, B - 14, 9, night);
  forestBush(322, B - 12, 8, night);
  forestBush(262, B - 8, 6, night);

  // residents: the flyer by day/night (the rattata is drawn mid-grass below)
  int16_t wantFly = night ? 49 : 12;
  if (gMeadowFlyDex != wantFly) { gMeadowFly.unload(); gMeadowFlyDex = wantFly; gMeadowFly.load(wantFly, false); }
  if (gMeadowFly.loaded) {
    float ph = now / 6200.0f;
    int x = 200 + (int)(120.0f * sinf(ph)), y = 188 + (int)(14.0f * sinf(now / 1500.0f));
    uint8_t act = cosf(ph) > 0 ? PMD_WALKR : PMD_WALKL;
    if (!gMeadowFly.has(act)) act = PMD_IDLE;
    drawPmdActZ(gMeadowFly, act, x, y, now, true, false, 1, 110, 220);
  }
  if (night) { if (gMeadowWalk.loaded) gMeadowWalk.unload(); gMeadowWalkTried = false; }
  else if (!gMeadowWalkTried) { gMeadowWalkTried = true; gMeadowWalk.load(19, false); }

  // grass tones, dark to bright, and the flower palette (day / night)
  uint16_t gT[4];
  if (night) { gT[0] = C565(0x0e, 0x24, 0x1a); gT[1] = C565(0x18, 0x38, 0x28); gT[2] = C565(0x26, 0x50, 0x36); gT[3] = C565(0x5a, 0x7c, 0x5a); }
  else       { gT[0] = C565(0x34, 0x7c, 0x3c); gT[1] = C565(0x4c, 0x9c, 0x46); gT[2] = C565(0x70, 0xbc, 0x54); gT[3] = C565(0xdc, 0xf2, 0x8c); }
  static const uint16_t FC[2][4] = {
    { C565(0xff, 0xff, 0xff), C565(0xe8, 0x40, 0x3c), C565(0x58, 0x88, 0xf0), C565(0xff, 0xd8, 0x3c) },
    { C565(0xa0, 0xa8, 0xc0), C565(0x80, 0x34, 0x40), C565(0x34, 0x4c, 0x90), C565(0xa0, 0x90, 0x40) } };
  uint16_t lav = night ? C565(0x58, 0x40, 0x80) : C565(0xa8, 0x70, 0xe0);

  // seven rows of grass, back to front, each with the flowers that stand in it
  for (int r = 0; r < 7; r++) {
    int y0 = 238 + r * 11, len = 10 + r * 4, sp = 9 + r / 2;
    float amp = 2.0f + r * 0.8f;
    gfx->fillRect(0, y0 - 2, 466, 8, lerp565(soil, gT[0], 1, 3));        // shadowed root band under the blades
    if (r == 3 && gMeadowWalk.loaded && !night) {                         // the rattata runs through the middle of the grass
      const uint32_t P = 22000;
      uint32_t u = now % (2 * P);
      bool right = u < P;
      uint32_t tri = right ? u : 2 * P - u;
      int rx = 236 + (int)(90ULL * tri / P);
      uint8_t act = right ? PMD_WALKR : PMD_WALKL;
      if (!gMeadowWalk.has(act)) act = PMD_IDLE;
      drawPmdActZ(gMeadowWalk, act, rx, 262, now, true, false, 2, 70, 220);
    }
    for (int i = -1; i * sp < 480; i++) {
      int x = i * sp + volNoise(i + r * 17, 45) % sp;
      if (x < 170 && y0 > 262) continue;                                  // keep the poop corner short and bare
      float wv = sinf(now / 560.0f + x / 48.0f + r * 0.5f);              // the travelling wave
      int off = (int)(wv * amp * gust) + volNoise(i + r * 7, 46) % 5 - 2;
      int bl = len - volNoise(i + r * 11, 47) % (len / 3 + 1);
      int mx = x + off * 2 / 5, my = y0 - bl * 55 / 100, tx = x + off, ty = y0 - bl;
      uint16_t c = gT[volNoise(i + r * 5, 48) % 3];
      uint16_t tip = (wv * gust > 0.8f) ? gT[3] : lerp565(c, gT[3], 1, 4); // crests glint
      gfx->drawLine(x, y0 + 4, mx, my, c);
      gfx->drawLine(mx, my, tx, ty, tip);
      if (r >= 3) { gfx->drawLine(x + 1, y0 + 4, mx + 1, my, c); gfx->drawLine(mx + 1, my, tx + 1, ty, tip); }
    }
    for (int f = 0; f < 44; f++) {                                       // wildflowers rooted in this row
      int fy = 240 + volNoise(f, 42) % 66;
      if (fy < y0 || fy >= y0 + 11) continue;
      int fx = 14 + volNoise(f, 43) % 440;
      if (fx < 170 && fy > 262) continue;
      float wv = sinf(now / 560.0f + fx / 48.0f + r * 0.5f);
      int sw = (int)(wv * (amp + 1.0f) * gust), fl = len + 8 + volNoise(f, 49) % 8;
      int hx = fx + sw, hy = fy - fl, kind = volNoise(f, 44) % 6;
      gfx->drawLine(fx, fy + 2, fx + sw / 2, fy - fl / 2, gT[1]);
      gfx->drawLine(fx + sw / 2, fy - fl / 2, hx, hy, gT[1]);
      if (kind == 5) {                                                    // lavender: a tall violet spike
        gfx->fillRect(hx - 1, hy - 7, 3, 9, lav);
        gfx->fillRect(hx - 2, hy - 4, 5, 2, lav);
      } else {
        uint16_t fc = FC[night][kind % 4];
        if (kind == 1) { gfx->fillRect(hx - 3, hy - 2, 7, 5, fc); gfx->fillRect(hx - 1, hy - 1, 3, 3, night ? C565(0x20, 0x10, 0x14) : C565(0x30, 0x20, 0x20)); }   // poppy
        else if (kind == 3) { gfx->fillRect(hx - 2, hy - 2, 5, 5, fc); gfx->fillRect(hx - 1, hy - 2, 2, 1, C565(0xff, 0xf4, 0xa0)); }                              // buttercup
        else { gfx->fillRect(hx - 3, hy - 1, 7, 3, fc); gfx->fillRect(hx - 1, hy - 3, 3, 7, fc); gfx->fillRect(hx - 1, hy - 1, 3, 3, night ? C565(0x80, 0x70, 0x30) : C565(0xff, 0xc0, 0x20)); }   // daisy / cornflower
      }
    }
  }

  if (!night) {  // seed fluff and pollen carried along on the wind
    for (int i = 0; i < 10; i++) {
      int x = (i * 53 + (int)(now / 14) + (int)(sinf(now / 600.0f + i) * 6.0f)) % 520 - 30;
      int y = 190 + (i * 11) % 90 + (int)(sinf(now / 450.0f + i * 1.7f) * 5.0f);
      gfx->fillRect(x, y, 2, 2, C565(0xff, 0xf6, 0xd0));
      gfx->fillRect(x + 2, y - 1, 1, 1, C565(0xff, 0xff, 0xff));
    }
  } else {       // fireflies: bob about, each pulsing on its own beat
    uint16_t glow = C565(0xd8, 0xff, 0x70);
    for (int i = 0; i < 10; i++) {
      float pulse = (sinf(now / 350.0f + i * 2.0f) + 1.0f) * 0.5f;
      if (pulse < 0.25f) continue;
      int x = 40 + (i * 97) % 400 + (int)(sinf(now / 700.0f + i) * 14);
      int y = 200 + (i * 53) % 100 + (int)(cosf(now / 900.0f + i * 1.3f) * 10);
      gfx->fillRect(x - 1, y, 5, 3, lerp565(soil, glow, (int)(pulse * 4), 16));
      gfx->fillRect(x, y - 1, 3, 5, lerp565(soil, glow, (int)(pulse * 4), 16));
      gfx->fillRect(x, y, 3, 3, lerp565(soil, glow, (int)(pulse * 16), 16));
    }
  }
}

// Mountain biome: high alpine country. Back to front: a hazy range, a mid range,
// one big near peak on the left (all faceted fans with snow caps and ragged snow
// hems, lit from the right), drifting fog banks, a rocky cliff on the right with
// a waterfall into a misty pool, one small pine, boulders and scree. Day: a
// FEAROW soaring and a GEODUDE trundling behind the pet; night: a GOLBAT and a
// CUBONE. The peaks stay below the sun and moon; the lower left is bare (poops
// land there, see drawPoops).

// A peak: a fan of eight facets around a centre point, dark on the left to bright
// on the lit right, then a snow cap (shaded left, lit right) with a ragged hem.
// 'haze' (0..10) fades it toward the sky for the far ones; snowPct is how far down
// the cap reaches.
static void mtnPeak(int cx, int baseY, int w, int H, int seed, int haze, uint16_t sky, int snowPct, bool night) {
  static const int8_t V[8][2] = { { -100, 0 }, { -52, 46 }, { -26, 70 }, { 0, 100 }, { 24, 72 }, { 50, 44 }, { 100, 0 }, { 12, 0 } };
  uint16_t tone[4], sW, sS;
  if (night) { tone[0] = C565(0x14, 0x18, 0x2c); tone[1] = C565(0x1e, 0x24, 0x40); tone[2] = C565(0x2c, 0x34, 0x54); tone[3] = C565(0x40, 0x4a, 0x70); sW = C565(0xa0, 0xb0, 0xd8); sS = C565(0x5c, 0x6c, 0x9c); }
  else       { tone[0] = C565(0x4a, 0x4e, 0x6a); tone[1] = C565(0x6a, 0x6e, 0x86); tone[2] = C565(0x8a, 0x8e, 0xa4); tone[3] = C565(0xb4, 0xb6, 0xc8); sW = C565(0xf8, 0xfc, 0xff); sS = C565(0xc0, 0xd0, 0xea); }
  for (int i = 0; i < 4; i++) tone[i] = lerp565(tone[i], sky, haze, 10);
  sW = lerp565(sW, sky, haze, 12); sS = lerp565(sS, sky, haze, 12);
  int px[8], py[8];
  for (int i = 0; i < 8; i++) {
    int jx = volNoise(i, seed) % 9 - 4, jy = (i == 0 || i == 6 || i == 7) ? 0 : volNoise(i + 9, seed) % 7 - 3;
    px[i] = cx + (V[i][0] + jx) * w / 100;
    py[i] = baseY - (V[i][1] + jy) * H / 100;
  }
  int ccx = cx, ccy = baseY - 34 * H / 100;
  static const uint8_t TN[8] = { 0, 1, 2, 3, 2, 1, 0, 0 };         // tone of the facet starting at vertex i
  for (int i = 0; i < 8; i++) {
    int j = (i + 1) & 7;
    gfx->fillTriangle(ccx, ccy, px[i], py[i], px[j], py[j], tone[TN[i]]);
  }
  // snow cap, a fraction of the way down each ridge from the summit
  auto lx = [&](int a, int b) { return px[3] + (px[a] - px[3]) * snowPct / 100; };
  auto ly = [&](int a, int b) { return py[3] + (py[a] - py[3]) * snowPct / 100; };
  int sx[5] = { lx(1, 0), lx(2, 0), px[3], lx(4, 0), lx(5, 0) };    // lower edge of the cap, left to right
  int sy[5] = { ly(1, 0), ly(2, 0), py[3] + (baseY - py[3]) * snowPct / 160, ly(4, 0), ly(5, 0) };
  gfx->fillTriangle(px[3], py[3], sx[0], sy[0], sx[1], sy[1], sS);
  gfx->fillTriangle(px[3], py[3], sx[1], sy[1], sx[2], sy[2], sS);
  gfx->fillTriangle(px[3], py[3], sx[2], sy[2], sx[3], sy[3], sW);
  gfx->fillTriangle(px[3], py[3], sx[3], sy[3], sx[4], sy[4], sW);
  for (int k = 0; k < 4; k++)                                        // ragged hem: teeth hanging off the lower edge
    for (int t = 0; t < 3; t++) {
      int ax = sx[k] + (sx[k + 1] - sx[k]) * t / 3, ay = sy[k] + (sy[k + 1] - sy[k]) * t / 3;
      int bx = sx[k] + (sx[k + 1] - sx[k]) * (t + 1) / 3, by = sy[k] + (sy[k + 1] - sy[k]) * (t + 1) / 3;
      gfx->fillTriangle(ax, ay, bx, by, (ax + bx) / 2, (ay + by) / 2 + 3 + volNoise(k * 3 + t, seed + 3) % 6, k < 2 ? sS : sW);
    }
}

// A grey boulder with a lit upper right, shaded lower left, and a tuft on top.
static void mtnBoulder(int cx, int cy, int r, int seed, bool night) {
  uint16_t t[4];
  if (night) { t[0] = C565(0x18, 0x1c, 0x2c); t[1] = C565(0x28, 0x2e, 0x44); t[2] = C565(0x3a, 0x42, 0x5c); t[3] = C565(0x50, 0x5a, 0x78); }
  else       { t[0] = C565(0x5c, 0x58, 0x5c); t[1] = C565(0x7c, 0x78, 0x78); t[2] = C565(0x9c, 0x96, 0x92); t[3] = C565(0xc0, 0xb8, 0xae); }
  const int N = 8;
  int vx[N + 1], vy[N + 1];
  for (int i = 0; i < N; i++) {
    float an = i * 6.2832f / N;
    int rr = r * (80 + volNoise(i, seed) % 26) / 100;
    vx[i] = cx + (int)(cosf(an) * rr * 1.25f);
    vy[i] = cy + (int)(sinf(an) * rr * 0.8f);
  }
  vx[N] = vx[0]; vy[N] = vy[0];
  for (int i = 0; i < N; i++) {
    float an = (i + 0.5f) * 6.2832f / N, lit = cosf(an) * 0.6f - sinf(an) * 0.8f;
    gfx->fillTriangle(cx, cy - r / 6, vx[i], vy[i], vx[i + 1], vy[i + 1], lit > 0.75f ? t[3] : (lit > 0.2f ? t[2] : (lit > -0.4f ? t[1] : t[0])));
  }
  uint16_t g = night ? C565(0x1c, 0x3a, 0x2c) : C565(0x58, 0x9c, 0x4c);                // moss on top
  gfx->fillRect(cx - r / 3, cy - r * 4 / 5, r * 2 / 3, 2, g);
  gfx->fillRect(cx - r / 4, cy - r * 4 / 5 - 2, r / 2, 2, g);
}

static PmdMon gMtnFly, gMtnWalk;
static int16_t gMtnDay = -1;   // which set is loaded: 1 day, 0 night, -1 none

static void drawMountain(uint32_t now, bool night, int h, uint16_t top, uint16_t bot, uint16_t soil) {
  auto skyAt = [&](int y) { return lerp565(top, bot, y < 0 ? 0 : y, HORIZON); };
  const int B = HORIZON + 2;
  float sway = sinf(now / 1500.0f) * 3.0f;
  uint16_t sW = night ? C565(0xa0, 0xb0, 0xd8) : C565(0xf8, 0xfc, 0xff);

  // three ranges, back to front: hazy and low, mid, then the big near peak on the left
  uint16_t hz = skyAt(HORIZON - 50);
  for (int i = 0; i < 6; i++)
    mtnPeak(10 + i * 88, B, 56 + volNoise(i, 61) % 30, 46 + volNoise(i, 62) % 34, 61 + i, 7, hz, 42, night);
  mtnPeak(60, B, 110, 78, 71, 4, hz, 40, night);
  mtnPeak(300, B, 90, 52, 72, 4, hz, 44, night);                 // below the sun and moon
  mtnPeak(430, B, 80, 48, 73, 4, hz, 44, night);
  mtnPeak(172, B, 124, 118, 81, 0, hz, 44, night);                // the big one, lit from the right

  // fog banks drifting across the ranges
  uint16_t fog = lerp565(skyAt(HORIZON - 20), C565(0xff, 0xff, 0xff), 1, night ? 9 : 4);
  for (int k = 0; k < 3; k++) {
    int x = (int)((k * 190 + now / 90) % 640) - 150;
    snowEll(x, HORIZON - 18 + k * 9, 100 + k * 14, 4, fog);
    snowEll(x + 30, HORIZON - 21 + k * 9, 60, 3, fog);
  }

  // the cliff on the right: ragged-edged strata, shaded left edge, lit right side, grass on top
  uint16_t rc[4];
  if (night) { rc[0] = C565(0x14, 0x18, 0x28); rc[1] = C565(0x20, 0x26, 0x3c); rc[2] = C565(0x2e, 0x36, 0x50); rc[3] = C565(0x42, 0x4c, 0x6c); }
  else       { rc[0] = C565(0x4c, 0x44, 0x48); rc[1] = C565(0x6c, 0x62, 0x60); rc[2] = C565(0x88, 0x7c, 0x74); rc[3] = C565(0xa8, 0x98, 0x88); }
  const int CT = 178, CB = 266;                                     // cliff top and foot
  for (int y = CT; y < CB; y += 2) {
    int xl = 376 + volNoise(y / 4, 63) % 9 - (y - CT) / 14;          // ragged, flaring out toward the foot
    int band = (y / 12 + volNoise(y / 12, 64) % 2) % 3;               // strata
    gfx->fillRect(xl, y, 12, 2, rc[0]);
    gfx->fillRect(xl + 12, y, 466 - xl - 12, 2, rc[band == 2 ? 2 : 1]);
    gfx->fillRect(430, y, 40, 2, rc[band == 0 ? 2 : 3]);             // the lit side
    if (volNoise(y, 65) < 50) gfx->fillRect(xl + 14 + volNoise(y, 66) % 40, y, 3, 2, rc[0]);   // cracks and pits
  }
  uint16_t gTop = night ? C565(0x1c, 0x3c, 0x2a) : C565(0x58, 0xa0, 0x4c);
  uint16_t gTopL = night ? C565(0x2a, 0x54, 0x38) : C565(0x86, 0xcc, 0x58);
  gfx->fillRect(372, CT - 5, 100, 6, gTop);
  gfx->fillRect(420, CT - 5, 50, 3, gTopL);
  for (int x = 374; x < 466; x += 6)                                 // grass hanging over the edge
    gfx->fillTriangle(x, CT, x + 6, CT, x + 3, CT + 4 + volNoise(x, 67) % 5, gTop);

  // the waterfall: a pale ribbon from a notch in the lip to a misty pool, with bright
  // streaks racing down it and spray rising at the foot
  const int WX = 414;
  uint16_t wt = night ? C565(0x70, 0x90, 0xc8) : C565(0xb8, 0xdc, 0xf4);
  gfx->fillRect(WX - 5, CT - 3, 10, 6, lerp565(rc[0], wt, 1, 2));    // the notch
  for (int y = CT + 2; y < CB + 6; y += 2) {
    int wob = (int)(sinf(y / 14.0f + now / 500.0f) * 1.0f);
    gfx->fillRect(WX - 4 + wob, y, 8, 2, wt);
    gfx->fillRect(WX + 2 + wob, y, 2, 2, lerp565(wt, C565(0x30, 0x58, 0x88), 1, 4));   // shaded edge
  }
  int wlen = CB - CT;
  for (int k = 0; k < 5; k++) {
    int yy = CT + 4 + (int)((now / 9 + k * 37) % wlen);
    gfx->fillRect(WX - 3 + (k * 3) % 5, yy, 2, 8, C565(0xff, 0xff, 0xff));
  }
  snowEll(WX + 4, 270, 46, 8, night ? C565(0x3a, 0x4a, 0x70) : C565(0x78, 0x9c, 0xc0));            // pool rim
  snowEll(WX + 4, 270, 42, 6, night ? C565(0x1a, 0x2c, 0x58) : C565(0x4c, 0x80, 0xb4));            // water
  for (int k = 0; k < 3; k++) {                                                                      // ripples spreading out from the splash
    int r = (int)((now / 40 + k * 14) % 42);
    gfx->fillRect(WX + 4 - r, 270, 1, 1, lerp565(C565(0x4c, 0x80, 0xb4), sW, 2, 3));
    gfx->fillRect(WX + 4 + r, 270, 1, 1, lerp565(C565(0x4c, 0x80, 0xb4), sW, 2, 3));
  }
  for (int k = 0; k < 6; k++) {                                                                      // spray: puffs rising and thinning
    int life = (int)((now / 26 + k * 40) % 120);
    int px = WX + (int)(sinf(k * 2.1f + now / 400.0f) * (8 + life / 8)), py = 266 - life / 3;
    gfx->fillCircle(px, py, 3 + life / 24, lerp565(skyAt(py), C565(0xff, 0xff, 0xff), 8 - life / 18, 14));
  }

  // an alpine pine at the cliff foot, boulders around it; tufts and scree on the ground
  forestPine(380, 270, 52, 34, sway * 0.6f, night);
  mtnBoulder(352, 292, 12, 1, night);
  mtnBoulder(300, 300, 10, 2, night);
  mtnBoulder(460, 296, 11, 3, night);
  uint16_t gD = night ? C565(0x14, 0x30, 0x24) : C565(0x4c, 0x86, 0x44);
  for (int i = 0; i < 16; i++) {
    int x = 190 + volNoise(i, 68) % 220, y = 250 + volNoise(i, 69) % 50;
    if (x > 372 && y < 270) continue;
    int sw = (int)(sinf(now / 600.0f + x / 40.0f) * 1.5f);
    gfx->drawLine(x, y, x - 3 + sw, y - 6, gD);
    gfx->drawLine(x + 1, y, x + 1 + sw, y - 8, gD);
    gfx->drawLine(x + 2, y, x + 5 + sw, y - 5, gD);
  }
  for (int i = 0; i < 26; i++) {                                    // scree: scattered pebbles
    int x = 140 + volNoise(i, 70) % 320, y = 240 + volNoise(i, 71) % 62;
    if ((x < 200 && y > 262) || (x > 366 && y < 274)) continue;
    gfx->fillRect(x, y, 2 + i % 2, 2, night ? C565(0x2a, 0x30, 0x48) : (i & 1 ? C565(0x84, 0x7c, 0x78) : C565(0xb8, 0xae, 0xa0)));
  }
  static const int16_t EW[5][2] = { { 268, 262 }, { 318, 278 }, { 232, 296 }, { 340, 258 }, { 280, 292 } };   // edelweiss
  for (int i = 0; i < 5; i++) {
    int x = EW[i][0], y = EW[i][1];
    gfx->drawLine(x, y + 2, x, y - 4, gD);
    gfx->fillRect(x - 2, y - 6, 5, 3, night ? C565(0x90, 0xa0, 0xc0) : C565(0xff, 0xff, 0xf0));
    gfx->fillRect(x, y - 5, 1, 1, C565(0xe0, 0xc0, 0x40));
  }

  // residents: FEAROW soars by day / GOLBAT at night, a GEODUDE or CUBONE trundles behind the pet
  int16_t day = night ? 0 : 1;
  if (gMtnDay != day) {
    gMtnFly.unload(); gMtnWalk.unload(); gMtnDay = day;
    gMtnFly.load(day ? 22 : 42, false);
    gMtnWalk.load(day ? 74 : 104, false);
  }
  if (gMtnFly.loaded) {                                            // a long slow glide, turning at each end, clear of the moon
    const uint32_t P = 20000;
    uint32_t u = now % (2 * P);
    bool right = u < P;
    uint32_t tri = right ? u : 2 * P - u;
    int x = 60 + (int)(250ULL * tri / P), y = 168 + (int)(sinf(now / 1400.0f) * 8.0f);
    uint8_t act = right ? PMD_WALKR : PMD_WALKL;
    if (!gMtnFly.has(act)) act = PMD_IDLE;
    drawPmdActZ(gMtnFly, act, x, y, now, true, false, 1, 100, 220);
  }
  if (gMtnWalk.loaded) {
    const uint32_t P = 26000;
    uint32_t u = now % (2 * P);
    bool right = u < P;
    uint32_t tri = right ? u : 2 * P - u;
    int x = 240 + (int)(80ULL * tri / P);
    uint8_t act = right ? PMD_WALKR : PMD_WALKL;
    if (!gMtnWalk.has(act)) act = PMD_IDLE;
    drawPmdActZ(gMtnWalk, act, x, 262, now, true, false, 2, 70, 220);
  }
}

// Graveyard biome for ghost types: always dusky, never cheerful. Back to front:
// bare gnarled trees on the horizon, a haunted house with flickering windows on a
// far hill, drifting fog, an iron fence, weathered gravestones (round, cross,
// obelisk, slab) with moss and carved lines, scattered bones, more fog, and a few
// will-o'-wisps. A small GASTLY (HAUNTER at night) drifts about; at night two bats
// cross the sky. The lower left is bare (poops land there, see
// drawPoops), and the sun and moon stay clear.

// One gravestone, lit cold from the upper right: a stone body per 'kind', a lit
// right edge, a shadowed left, moss at the foot, a hairline crack, carved lines.
// kind: 0 rounded, 1 cross, 2 obelisk, 3 slab (leaning by 'lean' px).
static void graveStone(int cx, int footY, int kind, int w, int h, int lean, int seed, bool night) {
  uint16_t stL = night ? C565(0x5c, 0x64, 0x88) : C565(0xa8, 0xa2, 0xb8);
  uint16_t stM = night ? C565(0x40, 0x48, 0x68) : C565(0x84, 0x7e, 0x98);
  uint16_t stD = night ? C565(0x26, 0x2c, 0x48) : C565(0x5a, 0x56, 0x6c);
  uint16_t moss = night ? C565(0x1e, 0x3a, 0x34) : C565(0x5c, 0x8c, 0x58);
  uint16_t earth = night ? C565(0x1c, 0x1a, 0x2a) : C565(0x44, 0x40, 0x52);
  snowEll(cx, footY + 1, w * 70 / 100, 4, earth);                              // the mound it stands in
  int x0 = cx - w / 2, top = footY - h;
  if (kind == 0) {                                                            // rounded headstone
    gfx->fillRect(x0, top + w / 2, w, h - w / 2, stM);
    gfx->fillCircle(cx, top + w / 2, w / 2, stM);
    gfx->fillRect(x0 + w - 3, top + w / 2, 3, h - w / 2, stL);
    gfx->fillRect(x0, top + w / 2, 3, h - w / 2, stD);
    gfx->fillRect(cx - 2, top + 4, 4, 5, stD);                                // a small carved cross
    gfx->fillRect(cx - 1, top + 2, 2, 9, stD);
  } else if (kind == 1) {                                                     // a cross
    int bw = w / 3;
    gfx->fillRect(cx - bw / 2, top, bw, h, stM);
    gfx->fillRect(x0, top + h / 4, w, bw, stM);
    gfx->fillRect(cx + bw / 2 - 2, top, 2, h, stL);
    gfx->fillRect(x0 + w - 2, top + h / 4, 2, bw, stL);
    gfx->fillRect(cx - bw / 2, top + h / 4 + bw, 2, h - h / 4 - bw, stD);
  } else if (kind == 2) {                                                     // an obelisk on a plinth
    int pw = w, ph = h / 5;
    gfx->fillRect(cx - pw / 2, footY - ph, pw, ph, stM);
    gfx->fillRect(cx - pw / 2, footY - ph, pw, 2, stL);
    int bw = w * 60 / 100;
    gfx->fillRect(cx - bw / 2, top + bw, bw, h - ph - bw, stM);
    gfx->fillTriangle(cx - bw / 2, top + bw, cx + bw / 2, top + bw, cx, top, stL);
    gfx->fillRect(cx + bw / 2 - 3, top + bw, 3, h - ph - bw, stL);
    gfx->fillRect(cx - bw / 2, top + bw, 3, h - ph - bw, stD);
  } else {                                                                    // a slab, leaning, a corner chipped off
    for (int y = 0; y < h; y += 2) {
      int xo = x0 + lean * (h - y) / h;
      gfx->fillRect(xo, top + y, w, 2, stM);
      gfx->fillRect(xo + w - 3, top + y, 3, 2, stL);
      gfx->fillRect(xo, top + y, 3, 2, stD);
    }
    gfx->fillTriangle(x0 + w - 5 + lean, top, x0 + w + lean, top, x0 + w + lean, top + 5, earth);
  }
  gfx->fillRect(cx - w / 2, footY - 4, w, 4, moss);                           // moss creeping up the foot
  for (int i = 0; i < 4; i++) gfx->fillRect(cx - w / 2 + volNoise(i, seed) % w, footY - 4 - volNoise(i + 5, seed) % 5, 2, 2, moss);
  gfx->drawLine(cx - 2, top + h / 2, cx + 3, top + h * 3 / 4, stD);           // a hairline crack
  if (kind != 1) for (int i = 0; i < 2; i++) gfx->fillRect(cx - w / 4, top + h / 2 + i * 4 - 2, w / 2, 1, stD);   // carved lines
}

// A will-o'-wisp: a flickering teardrop flame, violet outside, white-hot inside.
static void graveWisp(int x, int y, uint32_t now, int seed, bool night) {
  float fl = sinf(now / 90.0f + seed * 2.3f);
  int r = 3 + (fl > 0.3f);
  uint16_t out = night ? C565(0x90, 0x70, 0xe8) : C565(0xa8, 0x98, 0xd0);
  gfx->fillTriangle(x - r, y, x + r, y, x + (int)(fl * 2), y - r * 3, out);
  gfx->fillCircle(x, y + 1, r, out);
  gfx->fillTriangle(x - r / 2, y, x + r / 2, y, x + (int)(fl * 1.5f), y - r * 2, C565(0xe4, 0xd8, 0xff));
  gfx->fillRect(x - 1, y, 2, 2, C565(0xff, 0xff, 0xff));
}

// Bones for the graveyard floor. Ivory, lit on the upper right, shaded below.
static void graveBoneCols(bool night, uint16_t c[3]) {
  if (night) { c[0] = C565(0xb4, 0xbc, 0xd4); c[1] = C565(0x7c, 0x86, 0xa4); c[2] = C565(0x2a, 0x30, 0x4c); }
  else       { c[0] = C565(0xf0, 0xe8, 0xd0); c[1] = C565(0xbc, 0xb0, 0x94); c[2] = C565(0x60, 0x56, 0x4a); }
}

// A long bone (femur): a shaded shaft with a lit edge and a knobbed pair at each end.
static void graveFemur(int x0, int y0, int x1, int y1, bool night) {
  uint16_t c[3]; graveBoneCols(night, c);
  gfx->drawLine(x0, y0 + 1, x1, y1 + 1, c[1]);
  gfx->drawLine(x0, y0, x1, y1, c[0]);
  int dx = x1 - x0, dy = y1 - y0, len = (int)sqrtf((float)(dx * dx + dy * dy));
  if (len < 1) return;
  int px = -dy * 2 / len, py = dx * 2 / len;                                 // perpendicular, 2 px
  for (int e = 0; e < 2; e++) {
    int ex = e ? x1 : x0, ey = e ? y1 : y0;
    gfx->fillCircle(ex + px, ey + py, 2, c[0]);
    gfx->fillCircle(ex - px, ey - py, 2, c[1]);
  }
}

// A skull, optionally sunk into the ground up to the jaw.
static void graveSkull(int x, int y, int r, bool buried, bool night, uint16_t earth) {
  uint16_t c[3]; graveBoneCols(night, c);
  gfx->fillCircle(x, y, r, c[0]);
  gfx->fillCircle(x - r / 4, y + r / 4, r * 3 / 4, c[1]);                    // shaded lower left
  gfx->fillCircle(x + r / 5, y - r / 5, r * 3 / 4, c[0]);                    // lit upper right
  gfx->fillRect(x - r * 2 / 3, y + r / 2, r * 4 / 3, r / 2 + 1, c[1]);       // jaw
  for (int t = 0; t < 4; t++) gfx->fillRect(x - r / 2 + t * (r / 3 + 1), y + r / 2 + 1, 1, r / 3, c[2]);   // teeth
  gfx->fillRect(x - r / 2 - 1, y - r / 6, r * 2 / 5 + 2, r / 2 + 1, c[2]);   // eye sockets
  gfx->fillRect(x + r / 10, y - r / 6, r * 2 / 5 + 2, r / 2 + 1, c[2]);
  gfx->fillTriangle(x - 1, y + r / 3, x + 2, y + r / 3, x, y + r / 6, c[2]);   // nose
  if (buried) snowEll(x, y + r, r + 3, r / 2 + 1, earth);
}

// Half a ribcage: a short spine with curved ribs both sides, shrinking toward the bottom.
static void graveRibs(int x, int y, bool night) {
  uint16_t c[3]; graveBoneCols(night, c);
  gfx->drawLine(x, y, x, y + 20, c[1]);
  gfx->drawLine(x + 1, y, x + 1, y + 20, c[0]);
  for (int k = 0; k < 5; k++)
    for (int side = -1; side <= 1; side += 2) {
      int ry = y + 2 + k * 4, w = 11 - k;
      gfx->drawLine(x, ry, x + side * w, ry + 3, side > 0 ? c[0] : c[1]);
      gfx->drawLine(x + side * w, ry + 3, x + side * (w - 2), ry + 8, side > 0 ? c[0] : c[1]);
    }
}

// A row of vertebrae curving across the ground.
static void graveSpine(int x, int y, bool night) {
  uint16_t c[3]; graveBoneCols(night, c);
  for (int i = 0; i < 7; i++) {
    int vx = x + i * 5, vy = y + (int)(sinf(i * 0.7f) * 3.0f);
    gfx->fillRect(vx, vy, 4, 3, c[i & 1 ? 1 : 0]);
    gfx->fillRect(vx + 1, vy - 2, 2, 2, c[1]);                              // the spinous process
  }
}

static PmdMon gGhostMon;
static int16_t gGhostDex = 0;

static void drawGraveyard(uint32_t now, bool night, int h, uint16_t top, uint16_t bot, uint16_t soil) {
  auto skyAt = [&](int y) { return lerp565(top, bot, y < 0 ? 0 : y, HORIZON); };
  const int B = HORIZON + 2;
  uint16_t hz = skyAt(HORIZON - 30);
  uint16_t dark = night ? C565(0x0c, 0x0a, 0x1c) : C565(0x30, 0x2a, 0x40);

  // bare gnarled trees along the horizon, hazed toward the sky
  uint16_t farT = lerp565(dark, hz, 1, 3);
  for (int i = 0; i < 9; i++) {
    int x = 14 + i * 56 + volNoise(i, 81) % 20, ht = 34 + volNoise(i, 82) % 30;
    gfx->drawLine(x, B, x + volNoise(i, 83) % 5 - 2, B - ht, farT);
    gfx->drawLine(x + 1, B, x + 1 + volNoise(i, 83) % 5 - 2, B - ht, farT);
    for (int b = 0; b < 4; b++) {                                              // crooked branches, alternating sides
      int by = B - ht * (30 + b * 18) / 100, dir = (b & 1) ? 1 : -1, len = 8 + volNoise(i + b, 84) % 10;
      gfx->drawLine(x, by, x + dir * len, by - len / 2 - 3, farT);
      gfx->drawLine(x + dir * len, by - len / 2 - 3, x + dir * (len + 5), by - len - 4, farT);
    }
  }

  // the haunted house on a far hill: a main block, a roof with a gable, a tower, lit windows
  snowEll(280, B, 100, 12, lerp565(dark, hz, 1, 4));
  uint16_t hs = lerp565(dark, hz, 1, 5);
  gfx->fillRect(246, B - 40, 70, 40, hs);                                      // main block
  gfx->fillTriangle(240, B - 40, 322, B - 40, 281, B - 62, hs);               // roof
  gfx->fillRect(252, B - 66, 16, 26, hs);                                      // tower
  gfx->fillTriangle(249, B - 66, 271, B - 66, 260, B - 88, hs);               // its spire
  gfx->fillRect(300, B - 58, 6, 14, hs);                                       // chimney
  uint16_t win = night ? C565(0xff, 0xd0, 0x70) : C565(0xd8, 0xc0, 0x80);
  static const int16_t WN[5][2] = { { 256, 56 }, { 262, 28 }, { 274, 24 }, { 290, 24 }, { 303, 24 } };   // x, height above the base
  for (int i = 0; i < 5; i++) {
    int flick = volNoise((int)(now / 160) + i * 7, 85);                         // some windows flicker out for a beat
    if (flick < (night ? 26 : 90)) continue;
    gfx->fillRect(WN[i][0], B - WN[i][1], 5, 7, i == 1 ? C565(0xa8, 0x80, 0xff) : win);
  }

  // low fog behind the fence
  uint16_t fog = lerp565(soil, C565(0xd0, 0xc8, 0xf0), 1, night ? 7 : 4);
  for (int k = 0; k < 3; k++) {
    int x = (int)((k * 220 + now / (60 + k * 17)) % 700) - 170;
    snowEll(x, B + 6 + k * 6, 110 + k * 10, 5, fog);
  }

  // iron fence along the back: pointed bars between two rails, with taller posts
  uint16_t fc = night ? C565(0x10, 0x10, 0x20) : C565(0x2e, 0x2a, 0x3c);
  uint16_t fl = night ? C565(0x34, 0x3c, 0x60) : C565(0x6c, 0x66, 0x80);
  gfx->fillRect(0, B + 6, 466, 2, fc);
  gfx->fillRect(0, B + 16, 466, 2, fc);
  for (int x = 4; x < 466; x += 9) {
    gfx->fillRect(x, B, 2, 22, fc);
    gfx->fillTriangle(x - 1, B, x + 3, B, x + 1, B - 5, fc);
    gfx->fillRect(x + 1, B + 1, 1, 18, fl);                                    // lit edge
  }
  for (int x = 40; x < 466; x += 117) {                                          // taller posts with ball tops
    gfx->fillRect(x, B - 8, 5, 30, fc);
    gfx->fillCircle(x + 2, B - 10, 4, fc);
    gfx->fillRect(x + 3, B - 6, 2, 26, fl);
  }

  // gravestones: three rows back to front, nothing in the poop corner
  graveStone(196, B + 20, 0, 22, 28, 0, 1, night);
  graveStone(262, B + 18, 1, 26, 34, 0, 2, night);
  graveStone(330, B + 20, 2, 22, 40, 0, 3, night);
  graveStone(404, B + 22, 3, 24, 28, 4, 4, night);
  graveStone(300, B + 40, 3, 26, 28, -5, 5, night);
  graveStone(372, B + 46, 0, 30, 36, 0, 6, night);
  graveStone(442, B + 40, 1, 26, 32, 0, 7, night);

  // bones scattered about the ground, clear of the poop corner
  {
    uint16_t earth = night ? C565(0x1c, 0x1a, 0x2a) : C565(0x44, 0x40, 0x52);
    graveSpine(178, 274, night);
    graveFemur(288, 268, 312, 261, night);
    graveSkull(356, 262, 6, true, night, earth);
    graveSkull(330, 284, 8, false, night, earth);
    graveFemur(380, 288, 406, 280, night);
    graveFemur(388, 280, 402, 292, night);                                  // the two cross in the middle
    graveRibs(422, 262, night);
  }

  // fog drifting in front of the stones
  for (int k = 0; k < 3; k++) {
    int x = (int)((k * 240 + 200 + now / (45 + k * 13)) % 720) - 180;
    snowEll(x, 286 + k * 8, 130 + k * 12, 6, lerp565(soil, C565(0xd0, 0xc8, 0xf0), 1, night ? 6 : 4));
  }

  // wisps drifting among the graves, more of them at night
  for (int i = 0; i < (night ? 5 : 2); i++) {
    int x = 190 + (int)(sinf(now / 2100.0f + i * 1.9f) * 80.0f) + i * 36;
    int y = 262 - (int)((sinf(now / 1300.0f + i * 2.4f) + 1.0f) * 12.0f) - i * 4;
    if (x < 170 && y > 250) continue;
    graveWisp(x, y, now, i, night);
  }

  // the small ghost: GASTLY by day, HAUNTER at night, drifting about the upper air
  int16_t want = night ? 93 : 92;
  if (gGhostDex != want) { gGhostMon.unload(); gGhostDex = want; gGhostMon.load(want, false); }
  if (gGhostMon.loaded) {
    float ph = now / 7400.0f;
    int x = 180 + (int)(110.0f * sinf(ph)), y = 176 + (int)(12.0f * sinf(now / 1900.0f));
    uint8_t act = cosf(ph) > 0 ? PMD_WALKR : PMD_WALKL;
    if (!gGhostMon.has(act)) act = PMD_IDLE;
    drawPmdActZ(gGhostMon, act, x, y, now, true, false, 1, night ? 80 : 100, 220);
  }

  // two bats crossing the night sky
  if (night)
    for (int g = 0; g < 2; g++) {
      int x = 520 - (int)(now / 22 + g * 300) % 640, y = 96 + g * 30 + (int)(sinf(now / 500.0f + g * 2.0f) * 8.0f);
      int up = ((now / 110 + g) & 1) ? -5 : 3;
      uint16_t bc = C565(0x0a, 0x08, 0x14);
      gfx->fillRect(x - 1, y - 1, 3, 3, bc);
      gfx->drawLine(x - 8, y + up, x - 1, y, bc);
      gfx->drawLine(x + 1, y, x + 8, y + up, bc);
      gfx->drawLine(x - 8, y + up, x - 5, y + up + 3, bc);
      gfx->drawLine(x + 8, y + up, x + 5, y + up + 3, bc);
    }
}

void drawScene(uint8_t biome, uint32_t now, bool night) {
  int h = sceneHour();
  uint16_t top, bot;
  if (night)            { top = C565(0x0c, 0x12, 0x24); bot = C565(0x1e, 0x26, 0x46); }
  else if (h < 8)       { top = C565(0xd1, 0x6a, 0x86); bot = C565(0xf3, 0xb8, 0x7c); }
  else if (h < 18)      { top = C565(0x8f, 0xc8, 0xea); bot = C565(0xdc, 0xee, 0xe6); }
  else                  { top = C565(0xc7, 0x5a, 0x4a); bot = C565(0xf0, 0xae, 0x64); }

  for (int y = 0; y < HORIZON; y += 8)
    gfx->fillRect(0, y, 466, 8, lerp565(top, bot, y, HORIZON));

  if (night) {
    const int moonY = 122;
    drawStars(now, top, bot, HORIZON - 10);
    drawMoon(360, moonY, lerp565(top, bot, moonY, HORIZON));
  } else if (h < 18) {
    drawSun(360, 84, 24, h < 8 ? C565(0xff, 0xc8, 0x6a) : C565(0xff, 0xd9, 0x5c),
            lerp565(top, bot, 84, HORIZON), now);
    drawClouds(now, biome == BIOME_VOLCANO ? C565(0xc8, 0x9c, 0x90) : C565(0xff, 0xff, 0xff),
               lerp565(top, bot, 150, HORIZON));
  } else {
    drawSun(233, biome == BIOME_BEACH ? SEA_TOP : HORIZON - 6, 32, C565(0xff, 0xe6, 0xa0),
            lerp565(top, bot, biome == BIOME_BEACH ? SEA_TOP : HORIZON - 6, HORIZON), now);
  }

  uint16_t soil = BIOME_SOIL[biome < BIOME_COUNT ? biome : 0];
  if (night) soil = lerp565(soil, C565(0x16, 0x1c, 0x30), 9, 16);
  if (biome != BIOME_BEACH && (gBeachMon.loaded || gBeachTried || gBeachBird.loaded || gBeachBirdTried)) {
    gBeachMon.unload(); gBeachTried = false;
    gBeachBird.unload(); gBeachBirdTried = false;
  }
  if (biome != BIOME_GRAVEYARD && (gGhostMon.loaded || gGhostDex)) { gGhostMon.unload(); gGhostDex = 0; }
  if (biome != BIOME_MOUNTAIN && (gMtnFly.loaded || gMtnWalk.loaded || gMtnDay != -1)) {
    gMtnFly.unload(); gMtnWalk.unload(); gMtnDay = -1;
  }
  if (biome != BIOME_MEADOW && (gMeadowFly.loaded || gMeadowWalk.loaded || gMeadowFlyDex || gMeadowWalkTried)) {
    gMeadowFly.unload(); gMeadowWalk.unload(); gMeadowFlyDex = 0; gMeadowWalkTried = false;
  }
  if (biome != BIOME_SNOW && (gSnowMon.loaded || gSnowMonDex)) { gSnowMon.unload(); gSnowMonDex = 0; }
  if (biome != BIOME_VOLCANO && (gVolcanoMon.loaded || gVolcanoTried)) { gVolcanoMon.unload(); gVolcanoTried = false; }
  if (biome != BIOME_FOREST && (gForestBee.loaded || gForestBug.loaded || gForestBat.loaded || gForestTried || gForestBatTried)) {
    gForestBee.unload(); gForestBug.unload(); gForestBat.unload();
    gForestTried = gForestBatTried = false;
  }
  if (biome == BIOME_BEACH) {
    drawBeach(now, night, h, top, bot, soil);
    return;
  }

  gfx->fillRect(0, HORIZON, 466, 466 - HORIZON, soil);
  uint16_t hill = lerp565(soil, night ? C565(0x0c, 0x12, 0x24) : C565(0xff, 0xff, 0xff), 3, 16);
  gfx->fillRoundRect(-60, HORIZON - 14, 586, 60, 30, hill);

  uint16_t dk = lerp565(soil, C565(0x10, 0x18, 0x20), night ? 11 : 7, 16);
  (void)dk;
  if (biome == BIOME_FOREST) {
    drawForest(now, night, h, top, bot, soil);
  } else if (biome == BIOME_VOLCANO) {
    drawVolcano(now, night, top, bot);
  } else if (biome == BIOME_MOUNTAIN) {
    drawMountain(now, night, h, top, bot, soil);
  } else if (biome == BIOME_SNOW) {
    drawSnow(now, night, h, top, bot, soil);
  } else if (biome == BIOME_GRAVEYARD) {
    drawGraveyard(now, night, h, top, bot, soil);
  } else if (biome == BIOME_MEADOW) {
    drawMeadow(now, night, h, top, bot, soil);
  }
}

// primera partida: elige inicial entre Bulbasaur / Charmander / Squirtle
void renderStarterSelect() {
  gfx->fillScreen(RGB565_BLACK);
  gfx->fillCircle(CX, CY, 231, UI_BG_DAY);
  const char *t = T(S_CHOOSE_STARTER);
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(2);
  gfx->setCursor(CX - strlen(t) * 6, 68);
  gfx->print(t);
  for (int i = 0; i < starterCountShown(pet.region); i++) {
    int16_t d = starterOf(pet.region, i);
    const DexEntry &de = DEX_TBL[d];
    int ry = STARTER_ROW_Y + i * (STARTER_ROW_H + STARTER_ROW_GAP);
    gfx->fillRoundRect(70, ry, 326, STARTER_ROW_H, 14, lerp565(de.accent, UI_WHITE, 6, 8));
    gfx->drawRoundRect(70, ry, 326, STARTER_ROW_H, 14, de.accent);
    const uint8_t *th = thumbs.get(d);     // miniatura del inicial (si la SD esta lista)
    if (th) drawThumb(th, 76, ry - 5, 3, false);
    uiDrawTextLeft(178, ry, STARTER_ROW_H, 204, UIT_MID, UIT_SMALL, de.name, UI_INK);
  }
  {
    const char *rl = T(S_STARTER_RANDOM);
    gfx->fillRoundRect(STARTER_RAND_X, STARTER_RAND_Y, STARTER_RAND_W, STARTER_RAND_H, 14, UI_WHITE);
    gfx->drawRoundRect(STARTER_RAND_X, STARTER_RAND_Y, STARTER_RAND_W, STARTER_RAND_H, 14, UI_INK);
    gfx->setTextColor(UI_INK);
    gfx->setTextSize(2);
    gfx->setCursor(CX - (int)strlen(rl) * 6, STARTER_RAND_Y + STARTER_RAND_H / 2 - 8);
    gfx->print(rl);
  }
  gfx->flush();
}

// ---------- crash breadcrumbs ----------
//
// "It has a mini crash" is not a bug report you can act on, because the board
// never says WHY it restarted. These three live in RTC memory, which survives
// a panic, a watchdog and a software reset -- everything except pulling the
// power -- so the next boot can say what the firmware was doing when it died.
//
// Written every frame. That is one word to RTC RAM per render, which costs
// nothing next to a full-screen redraw, and it means the crumb always names
// the screen that was actually on the panel rather than the last one opened.
#define CRUMB_MAGIC 0x7AABE10C
RTC_NOINIT_ATTR uint32_t gCrumbMagic;
RTC_NOINIT_ATTR uint32_t gCrumbScreen;
RTC_NOINIT_ATTR uint32_t gCrumbHeap;


// Which screen is on the panel RIGHT NOW, in the same order render() tests.
// Fork (ryanstiltz): the PWR button. With the screen on, a click goes to the
// next page on the swipe row, wrapping from the last back to the first; with it
// off, a click wakes it. A double-click turns the screen off (the job a single
// click used to do), putting back the page the first click moved to. Off the
// row -- a game, a fight, a menu, a sheet or popup on top of a page -- a click
// does nothing, so a stray press cannot quit anything.
int uiTileCount() { return TILE_COUNT; }   // for the tests
static int8_t gPwrPrevTile = -1;   // where the last click came from, for a double
static bool pwrSheetOpen() {
  return galleryDetail || partyDetail || partyPick || avatarPickOpen || bagInfo != ITEM_NONE ||
         feedMenuUntil || confirmUntil || choiceKind || pet.ceremony;
}
void pwrButton(uint8_t act, uint32_t now) {
  if (act == PWR_SINGLE) {
    if (screenOff) {
      screenOff = false;
      pet.setScreenOff(false);
      lastInteract = now;
      gPwrClicks.armed = false;   // a wake is not half of a double-click
      gPwrPrevTile = -1;
      return;
    }
    lastInteract = now;
    gPwrPrevTile = -1;
    const int t = uiTileIndex();
    if (t < 0 || pwrSheetOpen()) return;
    gPwrPrevTile = (int8_t)t;
    uiTileGo((t + 1) % TILE_COUNT);
  } else if (act == PWR_DOUBLE) {
    if (gPwrPrevTile >= 0) uiTileGo(gPwrPrevTile);
    gPwrPrevTile = -1;
    screenOff = true;
    pet.setScreenOff(true);   // asleep only if it is also night
  }
}

uint8_t uiCurrentScreen() {
  if (transferMode()) return SCR_TRANSFER;
  if (cmdrOpen) return SCR_CMDR;   // fork: the table tracker owns the whole glass
  if (cmdrSetupOpen) return SCR_CMDRSETUP;   // fork
  if (pet.awaitingStarter()) return starterRegionDone ? SCR_STARTER : SCR_REGION;
  if (evoPickOpen) return SCR_EVOPICK;
  if (galleryOpen) return galleryPick ? SCR_DEXPICK : SCR_GALLERY;
  if (movePickOpen) return SCR_MOVEPICK;
  if (partyOpen) return boxOpen ? SCR_BOX : SCR_PARTY;
  if (bagOpen) return SCR_BAGSCR;
  if (kbOpen) return SCR_KEYBOARD;
  if (cardOpen) return SCR_CARD;
  if (playerOpen) return SCR_PLAYER;
  if (medalsOpen) return SCR_MEDALS;
  if (clockOpen) return SCR_CLOCK;
  if (btlWinUntil) return SCR_WIN;
  if (battleOpen) return SCR_BATTLE;
  if (pickOpen) return SCR_PICK;
  if (lanOpen) return SCR_LAN;
  if (exploreOpen) return SCR_EXPLORE;
  if (advOpen) return SCR_ADVENTURE;
  if (towerOpen) return SCR_TOWER;   // fork
  if (chalOpen) return SCR_CHAL;     // fork
  if (heldOpen) return SCR_HELD;         // fork
  if (friendsOpen) return SCR_FRIENDS;   // fork
  if (martOpen) return SCR_MART;     // fork
  if (roomOpen) return SCR_ROOM;     // fork
  if (gymOpen) return gymPick ? SCR_GYMPICK : SCR_GYM;
  if (pet.hasLearnOffer()) return SCR_LEARN;
  if (gameOpen || sackOpen || spdOpen || forkGameOpen()) return SCR_GAME;
  if (trainOpen) return SCR_TRAIN;
  if (jukeOpen) return SCR_JUKEBOX;
  if (menuOpen) return SCR_MENU;
  return SCR_MAIN;
}

// ---------------------------------------------------------------------------
// The tile axis and the rim.
//
// Two rules replace the pile of per-screen opinions that used to live in
// onSwipe(), and between them they close the bug this project shipped FOUR
// times -- a paged screen that CLOSED instead of paging:
//
//   HORIZONTAL is the tile axis. Seven peer screens with the pet in the middle,
//   and it BUMPS at the ends. It can no longer close anything, so the gesture
//   that means "next page" and the gesture that means "exit" are different
//   gestures, which they never were before.
//
//   THE RIM is paging. A drag that starts outside RIM_R0 pages whatever is in
//   front of you, and CLAMPS at both ends. This is what frees the horizontal
//   axis -- A and C only work as a pair, and this is the joint.
//
// Vertical stays depth: up opens, down goes back.

// A tile's screen, and the chooser it opens on where it has one. Both belong to
// the same tile: the region choosers are not a level of depth, they ARE the gym
// and Pokedex tiles until a region is picked. One table, so uiTileIndex() and
// uiTileGo() cannot end up with different ideas of what is on the axis.
//
// PLAYER . BAG . PARTY . EXPLORE . [PET] . ROOM . GYM . DEX -- yours on the left, the world
// on the right. Exploration is a primary loop, not a gym action, so (fork, 2026-12-28) it is
// the stop right beside the pet, one swipe away, and the main screen names it on the left.
struct TileDef { uint8_t scr, alt; };
static const TileDef TILE[TILE_COUNT] = {
  // fork: the bag one further out than the party (2026-12-09): the party
  // is the one checked most, so it sits next to the pet
  { SCR_PLAYER, SCR_MEDALS }, { SCR_BAGSCR, SCR_BAGSCR },
  { SCR_PARTY, SCR_PARTY },   // fork: also the held items, the stop's second section (TILE_GROUP)
  // fork (2026-12-28): Explore beside the pet on its left, so it is one swipe from the main screen
  { SCR_EXPLORE, SCR_ADVENTURE },   // fork (2026-12-20): OUTING opens on Explore again
  { SCR_MAIN, SCR_MAIN },
  // fork (2026-12-09): the room right beside the pet, its home
  { SCR_ROOM, SCR_ROOM },
  { SCR_GYM, SCR_GYMPICK },
  { SCR_GALLERY, SCR_DEXPICK },
};

// ---------------------------------------------------------------------------
// Fork (ryanstiltz): grouped stops. Two screens share one stop on the swipe row,
// and the rim pages straight through both as one run of SECTIONS, each named on
// a tab strip across the top. A section is a screen and a run of its own pages,
// so the trainer card's one-page-per-region badges stay one section.
struct TileSection { uint8_t scr, page0, pages; StrId label; };
struct TileGroup { uint8_t n; TileSection sec[5]; };
static const TileGroup TILE_GROUP[] = {
  // fork (2026-12-19): the held items moved here from the bag's last page
  { 2, { { SCR_PARTY, 0, 1, S_PARTY }, { SCR_HELD, 0, 1, S_HELD_TAB } } },
  { 4, { { SCR_PLAYER, 0, PLAYER_PAGES, S_TRAINER }, { SCR_MEDALS, 0, 1, S_GOALS },
         { SCR_MEDALS, 1, 1, S_MEDALS_TAB }, { SCR_MEDALS, 2, 1, S_STONES } } },
  // OUTING: Explore, Adventure and its journal (Explore moved back here from BATTLE, 2026-12-20)
  { 3, { { SCR_EXPLORE, 0, 1, S_EXPLORE }, { SCR_ADVENTURE, 0, 1, S_ADVENTURE }, { SCR_ADVENTURE, 1, 1, S_ADV_JOURNAL } } },
  // fork (2026-12-19): everything about fighting in one stop. Its first section is
  // the region chooser (which opens the gym ladders, the LAN battle and the Tower),
  // then going looking for a wild creature, then the weekly challenge.
  { 3, { { SCR_GYM, 0, 1, S_BATTLE }, { SCR_TOWER, 0, 1, S_TOWER }, { SCR_CHAL, 0, 1, S_WEEKLY } } },
  // fork (2026-12-15): the Poke Mart beside the room, where furniture comes from
  // fork (2026-12-19): and the friends nearby, after the Mart
  { 3, { { SCR_ROOM, 0, 1, S_ROOM }, { SCR_MART, 0, 1, S_MART }, { SCR_FRIENDS, 0, 1, S_FRIENDS } } },
};
static_assert(MEDALS_PAGES == 3 && ADV_PAGES == 2, "TILE_GROUP names each of these pages");
#define TILE_GROUPS (int)(sizeof(TILE_GROUP) / sizeof(TILE_GROUP[0]))

// fork: a stop busy with something of its own (decorating, paying) does not
// page or show its neighbours' tabs until that is closed
static bool tileGroupPaused() {
  // a gym ladder is a level deeper than the chooser: it has its own paging, and
  // its bottom row is LAN BATTLE and TOWER, so the tabs and the rim leave it be
  return (roomOpen && (roomEdit || roomPick || roomFriends)) || (martOpen && martSlot >= 0) ||
         (friendsOpen && (friendsView != FV_LIST || gMeetAskUp())) || (gymOpen && !gymPick) ||
         (partyOpen && (partyDetail || partyPick)) || avatarPickOpen;   // a creature's sheet, or a newcomer waiting, is not a page to leave
}
// The gym chooser and the gym ladder are one section of the Battle stop.
static inline uint8_t tileScr(uint8_t scr) { return scr == SCR_GYMPICK ? (uint8_t)SCR_GYM : scr; }
static int tileGroupOf(uint8_t scr) {
  scr = tileScr(scr);
  for (int g = 0; g < TILE_GROUPS; g++)
    for (int k = 0; k < TILE_GROUP[g].n; k++)
      if (TILE_GROUP[g].sec[k].scr == scr) return g;
  return -1;
}
// The page variable of a grouped screen (Explore has none: it is one page).
static uint8_t tileScreenPage(uint8_t scr) {
  switch (scr) {
    case SCR_PLAYER: return playerPage;
    case SCR_MEDALS: return medalsPage;
    case SCR_ADVENTURE: return advPage;
    default: return 0;
  }
}
static int tileGroupPages(int g) {
  int n = 0;
  for (int k = 0; k < TILE_GROUP[g].n; k++) n += TILE_GROUP[g].sec[k].pages;
  return n;
}
// Where the screen in front of you is in its group: the run-wide page, and
// which section that is.
static int tileGroupPos(int g, int *section) {
  const uint8_t scr = tileScr(uiCurrentScreen()), pg = tileScreenPage(scr);
  int pos = 0;
  for (int k = 0; k < TILE_GROUP[g].n; k++) {
    const TileSection &s = TILE_GROUP[g].sec[k];
    if (s.scr == scr && pg >= s.page0 && pg < s.page0 + s.pages) {
      if (section) *section = k;
      return pos + (pg - s.page0);
    }
    pos += s.pages;
  }
  if (section) *section = 0;
  return 0;
}
// Show run-wide page `pos` of group g, switching screens if it is in the other.
static void tileGroupGo(int g, int pos) {
  for (int k = 0; k < TILE_GROUP[g].n; k++) {
    const TileSection &s = TILE_GROUP[g].sec[k];
    if (pos >= s.pages) { pos -= s.pages; continue; }
    const uint8_t pg = (uint8_t)(s.page0 + pos);
    const uint8_t was = uiCurrentScreen();
    playerOpen = medalsOpen = exploreOpen = advOpen = towerOpen = chalOpen = roomOpen = gymOpen = false;
    partyOpen = heldOpen = avatarPickOpen = false;
    roomEdit = roomPick = roomFriends = false; roomSel = -1;
    martOpen = false; martSlot = -1;
    friendsClose();
    switch (s.scr) {
      case SCR_GYM: gymOpen = true; gymPick = true; gymPage = 0; rpickPage = 0; break;   // fork: the chooser
      case SCR_PLAYER: playerOpen = true; playerPage = pg; break;
      case SCR_MEDALS: medalsOpen = true; medalsPage = pg; break;
      case SCR_EXPLORE: exploreOpen = true; break;
      case SCR_TOWER: towerOpen = true; break;   // fork: the Battle Tower is a page of BATTLE
      case SCR_ADVENTURE:
        advOpen = true; advPage = pg;
        if (was != SCR_ADVENTURE) advGotUntil = advMsgUntil = 0;
        break;
      case SCR_CHAL: chalOpen = true; break;     // fork
      case SCR_ROOM: roomOpen = true; break;     // fork
      case SCR_MART: martOpen = true; break;     // fork
      case SCR_FRIENDS: friendsOpen = true; break;   // fork
      case SCR_PARTY: partyOpen = true; break;       // fork
      case SCR_HELD: heldOpen = true; break;         // fork
      default: break;
    }
    return;
  }
}
// For the tests: how many sections the stop in front of you has, and which.
int uiGroupSections() { int g = tileGroupOf(uiCurrentScreen()); return g < 0 ? 0 : TILE_GROUP[g].n; }
int uiGroupSection() { int g = tileGroupOf(uiCurrentScreen()), k = 0; if (g >= 0) tileGroupPos(g, &k); return k; }

int uiTileIndex() {
  uint8_t s = uiCurrentScreen();
  // fork: a grouped stop's later sections live on its first section's tile
  const int g = tileGroupOf(s);
  if (g >= 0) s = TILE_GROUP[g].sec[0].scr;
  for (int i = 0; i < TILE_COUNT; i++)
    if (TILE[i].scr == s || TILE[i].alt == s) return i;
  return -1;   // not on the axis: a modal, a minigame, a fight
}

// Jump to tile i. Every stop on the axis is a top-level screen, so this closes
// the others rather than stacking on them.
static bool gTileGoQuiet = false;   // fork: a move nobody tapped for makes no sound
void uiTileGo(int i) {
  if (i < 0) i = 0;
  if (i >= TILE_COUNT) i = TILE_COUNT - 1;
  exploreOpen = gymOpen = partyOpen = galleryOpen = playerOpen = medalsOpen = false;
  advOpen = false;
  towerOpen = chalOpen = roomOpen = false;
  roomEdit = roomPick = roomFriends = false; roomSel = -1;
  martOpen = false; martSlot = -1;   // fork
  friendsClose();                    // fork: its radio goes off with it
  heldOpen = avatarPickOpen = false; // fork
  bagOpen = false; bagInfo = ITEM_NONE; bagGive = ITEM_NONE;
  boxOpen = false;
  boxJumpOpen = false;
  boxDetail = partyDetail = 0;
  galleryDetail = 0;
  switch (TILE[i].scr) {
    // The two multi-region screens land on their CHOOSER, never on whichever
    // region was last set. Opening straight into it is how Johto and Hoenn came
    // to be built, reachable, and completely invisible.
    case SCR_GYM: gymOpen = true; gymPick = true; gymPage = 0; rpickPage = 0; break;
    case SCR_EXPLORE: exploreOpen = true; break;
    case SCR_ADVENTURE: advOpen = true; advPage = 0; advGotUntil = advMsgUntil = 0; break;
    case SCR_PARTY: partyOpen = true; break;
    case SCR_BAGSCR: bagOpen = true; bagPage = 0; bagInfo = ITEM_NONE; bagGive = ITEM_NONE; bagMsgUntil = 0; break;
    case SCR_GALLERY:
      galleryOpen = true; galleryPick = true; galleryPage = 0; rpickPage = 0;
      galleryDirty = true;
      break;
    case SCR_PLAYER: playerOpen = true; playerPage = 0; break;
    case SCR_MEDALS: medalsOpen = true; medalsPage = 0; break;   // opens on TODAY
    case SCR_ROOM: roomOpen = true; break;   // fork
    default: break;   // the pet tile is everything else being shut
  }
  if (!gTileGoQuiet) sfxPlay(SFX_TAP);
}

// fork: on the charger and left alone on another stop of the row (the room, the
// Mart, the bag...), back to the pet after the standby clock's wait, so the clock
// comes up there rather than the screen fading to dark. Never from anything
// under way: a sheet or popup, decorating, paying, or anything off the row (a
// fight, a game, a menu, a transfer). Returns whether it went.
bool standbyGoHome(uint32_t now) {
  if (!gStandbyClock || !usbPresent() || screenOff) return false;
  if (idleSince(now, lastInteract) <= STANDBY_IDLE_MS) return false;
  const int t = uiTileIndex();
  if (t < 0 || t == TILE_PET || pwrSheetOpen() || tileGroupPaused()) return false;
  gTileGoQuiet = true;
  uiTileGo(TILE_PET);
  gTileGoQuiet = false;
  return true;
}

// ---------- the rim ----------

// The paged screens as ONE table: which variable holds the page, and how many
// there are. Three separate switches over the same list -- one to draw the
// scrollbar, one to page, one for the test -- is precisely the shape CLAUDE.md
// warns about, so draw, input and test all come through here.
static uint8_t *uiRimTarget(uint8_t *pages) {
  uint8_t n = 1;
  uint8_t *p = nullptr;
  switch (uiCurrentScreen()) {
    case SCR_GYM:     p = &gymPage;     n = (TRAINER_COUNT + GYM_ROWS - 1) / GYM_ROWS; break;
    // galleryPages(), not GAL_PAGES: with a filter on, the grid is shorter than
    // the region, and paging past the filtered end draws an empty screen.
    case SCR_GALLERY: p = &galleryPage; n = galleryPages(); break;
    case SCR_PLAYER:
      if (avatarPickOpen) { p = &avatarPickPage; n = (uint8_t)((AVATAR_COUNT + 15) / 16); break; }   // fork
      p = &playerPage; n = PLAYER_PAGES; break;
    case SCR_MEDALS:  p = &medalsPage;  n = MEDALS_PAGES; break;
    case SCR_ADVENTURE: p = &advPage; n = ADV_PAGES; break;
    case SCR_MART: if (martSlot >= 0) { p = &martPage; n = martPages(); } break;   // fork: paying, its rows
    case SCR_BOX:
      if (!boxJumpOpen) { p = &boxPage; n = BOX_SLOTS / BOX_PER_PAGE; }
      break;
    case SCR_BAGSCR:  p = &bagPage;     n = bagPages(); break;
    case SCR_CARD:    p = &cardPage;    n = CARD_PAGES; break;
    // Only while the bag is open; the move grid and the switch list never page.
    case SCR_BATTLE:
      if (btlMenu == 3) { p = &btlBagPage; n = btlBagPages(); }
      break;
    // Settings became two pages when brightness and the reset arrived; the rim
    // is how every other paged screen here works, and uiDrawRimBar() reads the
    // same table, so the second page advertises itself with no new control.
    case SCR_CLOCK:   if (!faceEdit) { p = &clockPage; n = CLOCK_PAGES; } break;   // fork: not under the face picker
    case SCR_JUKEBOX: p = &jukePage;    n = JUKE_PAGES;  break;
    case SCR_MOVEPICK: {
      uint8_t all[MOVE_COUNT];
      uint8_t k = learnableList(all, sizeof(all));
      p = &movePickPage;
      n = k ? (uint8_t)((k + MOVE_PICK_PER_PAGE - 1) / MOVE_PICK_PER_PAGE) : 1;
      break;
    }
    case SCR_PICK: {
      uint8_t k = pickCandidates();
      p = &pickPage;
      n = k ? (uint8_t)((k + PICK_PER_PAGE - 1) / PICK_PER_PAGE) : 1;
      break;
    }
    case SCR_EVOPICK: {
      int16_t options[EVO_BRANCH_MAX];
      uint8_t k = pet.evoOptions(pet.speciesId, options);
      p = &evoPickPage;
      n = k ? (uint8_t)((k + EVO_PICK_PER_PAGE - 1) / EVO_PICK_PER_PAGE) : 1;
      break;
    }
    default: break;
  }
  if (pages) *pages = n ? n : 1;
  return p;
}

uint8_t uiRimPages() {
  uint8_t n = 1;
  if (rpickModeNow() != 0xFF && rpickModeNow() != RPICK_FOR_GYMS) return rpickPageCount(rpickModeNow());
  { const int g = tileGroupOf(uiCurrentScreen()); if (g >= 0 && !tileGroupPaused()) return (uint8_t)tileGroupPages(g); }
  uiRimTarget(&n);
  return n;
}

uint8_t uiRimPage() {
  if (rpickModeNow() != 0xFF && rpickModeNow() != RPICK_FOR_GYMS) return rpickPage;
  { const int g = tileGroupOf(uiCurrentScreen()); if (g >= 0 && !tileGroupPaused()) return (uint8_t)tileGroupPos(g, nullptr); }
  uint8_t *p = uiRimTarget(nullptr);
  return p ? *p : 0;
}

// dir > 0 is clockwise, which is forwards.
void onRim(int dir) {
  if (rpickSwipe(-dir)) return;   // the chooser pages itself, and WRAPS
  {
    // a grouped stop pages straight through both its screens, and clamps
    const int g = tileGroupOf(uiCurrentScreen());
    if (g >= 0 && !tileGroupPaused()) {
      const int n = tileGroupPages(g), at = tileGroupPos(g, nullptr);
      int v = at + dir;
      if (v < 0) v = 0;
      if (v >= n) v = n - 1;
      if (v == at) return;
      tileGroupGo(g, v);
      sfxPlay(SFX_TAP);
      return;
    }
  }
  uint8_t n = 1;
  uint8_t *p = uiRimTarget(&n);
  if (!p || n < 2) return;
  int v = (int)(*p) + dir;
  if (v < 0) v = 0;
  if (v >= n) v = n - 1;          // CLAMPS: the rim can never close a screen
  if (v == (int)(*p)) return;
  *p = (uint8_t)v;
  if (uiCurrentScreen() == SCR_GALLERY) galleryDirty = true;
  sfxPlay(SFX_TAP);
}

bool uiOnRim(int16_t x, int16_t y) {
  int dx = x - CX, dy = y - CY;
  return dx * dx + dy * dy >= RIM_R0 * RIM_R0;
}

float uiRimAngle(int16_t x, int16_t y) {
  return atan2f((float)(y - CY), (float)(x - CX)) * 57.29578f;
}

// ---------- the chrome that makes both of the above visible ----------
#define TILE_DOT_Y 440

static inline uint16_t uiChromeInk() {
  return uiCurrentScreen() == SCR_MAIN ? inkColor() : UI_INK;
}

// The tile axis, drawn on every screen that is on it. Five bound gestures that
// nothing on the panel mentions is precisely how Johto and Hoenn came to be
// built, reachable and completely invisible; an axis nobody can see is that
// same mistake one level up.
void uiDrawSectionTabs();
void uiDrawTileDots() {
  int t = uiTileIndex();
  if (t < 0) return;
  uint16_t ink = uiChromeInk();
  if (t == TILE_PET) {
    char left[28], right[24];
    snprintf(left, sizeof(left), "< %s", T(S_EXPLORE));   // TILE[TILE_PET - 1]
    snprintf(right, sizeof(right), "%s >", T(S_ROOM));   // TILE[TILE_PET + 1]
    const int lW = uiTextWidth(UIT_SMALL, left);
    const int rW = uiTextWidth(UIT_SMALL, right);
    const int gap = 16;
    const int xLeft = CX - (lW + gap + rW) / 2;
    const int xRight = xLeft + lW + gap;
    uiDrawTextLeft(xLeft, 408, 16, lW + 4, UIT_SMALL, UIT_SMALL, left, ink);
    uiDrawTextLeft(xRight, 408, 16, rW + 4, UIT_SMALL, UIT_SMALL, right, ink);
  }
  // Fork: dots on an arc that follows the bottom rim, so the row fits the
  // round glass at any count; the pet's stop is a white ring, so home is
  // always findable. The current stop is the big dark dot.
  const float R = 216, step = 7.0f;
  for (int i = 0; i < TILE_COUNT; i++) {
    const float a = (90.0f + ((TILE_COUNT - 1) / 2.0f - i) * step) * 0.0174533f;
    const int x = CX + (int)lroundf(R * cosf(a)), y = CY + (int)lroundf(R * sinf(a));
    if (i == t) gfx->fillCircle(x, y, 5, ink);
    else if (i == TILE_PET) { gfx->fillCircle(x, y, 4, UI_WHITE); gfx->drawCircle(x, y, 4, UI_INK); }
    else gfx->fillCircle(x, y, 3, UI_TRACK);
  }
  uiDrawSectionTabs();
}

// Fork: on a grouped stop, the sections either side of this one, named on the
// back row either side of "tap: back" ("< TODAY  tap: back  MEDALS >"), the
// same way the pet screen names its neighbours. It says there is more here and
// what; a tap on one goes there, and so does the rim.
#define BACK_PILL_H 24
#define SEC_TAB_H 20
#define SEC_TAB_GAP 6           // between a tab and the back label
static int secTabY() {          // the centre of the back row, per screen
  switch (uiCurrentScreen()) {
    case SCR_EXPLORE: return EXPLORE_BACK_Y + BACK_PILL_H / 2;
    case SCR_ADVENTURE: return ADV_BACK_Y + BACK_PILL_H / 2;
    case SCR_TOWER: case SCR_CHAL: return 406 + BACK_PILL_H / 2;   // TW_BACK_Y, CH_BACK_Y
    case SCR_ROOM: case SCR_MART: case SCR_FRIENDS: case SCR_HELD: return 406 + BACK_PILL_H / 2;
    case SCR_PARTY: return PARTYCLOSE_Y + PARTYCLOSE_H / 2;   // fork: beside its CLOSE button
    default: return 400;        // the trainer card's and medals' own "tap: back"
  }
}
static int secBackHalf() {
  if (uiCurrentScreen() == SCR_PARTY) return PARTYCLOSE_W / 2;   // fork: the party's CLOSE button
  return uiTextWidth(UIT_SMALL, T(S_BACK)) / 2 + 8;
}
// The tab beside the back label on side `dir` (-1 left, +1 right), if any.
static bool secTab(int dir, int *x, int *w, char *txt, size_t n, int *pos) {
  const int g = tileGroupOf(uiCurrentScreen());
  if (g < 0 || tileGroupPaused()) return false;
  int cur = 0;
  tileGroupPos(g, &cur);
  const int k = cur + dir;
  if (k < 0 || k >= TILE_GROUP[g].n) return false;
  const char *l = T(TILE_GROUP[g].sec[k].label);
  if (dir < 0) snprintf(txt, n, "< %s", l);
  else snprintf(txt, n, "%s >", l);
  *w = uiTextWidth(UIT_MICRO, txt) + 12;
  const int in = secBackHalf() + SEC_TAB_GAP;
  *x = dir < 0 ? CX - in - *w : CX + in;
  if (pos) {
    *pos = 0;
    for (int i = 0; i < k; i++) *pos += TILE_GROUP[g].sec[i].pages;
  }
  return true;
}
void uiDrawSectionTabs() {
  const int y = secTabY();
  for (int dir = -1; dir <= 1; dir += 2) {
    char txt[28];
    int x, w;
    if (!secTab(dir, &x, &w, txt, sizeof(txt), nullptr)) continue;
    gfx->fillRoundRect(x, y - SEC_TAB_H / 2, w, SEC_TAB_H, SEC_TAB_H / 2, UI_WHITE);
    gfx->drawRoundRect(x, y - SEC_TAB_H / 2, w, SEC_TAB_H, SEC_TAB_H / 2, UI_INK);
    uiDrawTextCenter(x + w / 2, y - 6, 12, w, UIT_MICRO, UIT_MICRO, txt, UI_INK);
  }
}
// The tap half: true if it went to a neighbouring section. The hit box is the
// tab grown to UI_TAP_MIN tall and out to the glass.
bool uiSectionTap(int16_t x, int16_t y) {
  const int g = tileGroupOf(uiCurrentScreen());
  if (g < 0 || tileGroupPaused()) return false;
  const int cy = secTabY();
  if (y < cy - UI_TAP_MIN / 2 || y > cy + UI_TAP_MIN / 2) return false;
  const int dir = x < CX ? -1 : 1;
  char txt[28];
  int tx, w, pos;
  if (!secTab(dir, &tx, &w, txt, sizeof(txt), &pos)) return false;
  if (dir < 0 ? x > tx + w + 4 : x < tx - 4) return false;
  tileGroupGo(g, pos);
  sfxPlay(SFX_TAP);
  return true;
}

// Fork: "tap: back" on a pill, for the pages over scenery or a list, where the
// trainer card's bare text would be lost. A tap at or below `y` goes home.
void uiDrawBackPill(int y) {
  const char *t = T(S_BACK);
  const int w = uiTextWidth(UIT_SMALL, t) + 16;
  gfx->fillRoundRect(CX - w / 2, y, w, BACK_PILL_H, 11, UI_BG_DAY);
  gfx->drawRoundRect(CX - w / 2, y, w, BACK_PILL_H, 11, UI_INK_SOFT);
  uiDrawTextCenter(CX, y + 3, BACK_PILL_H - 6, w, UIT_SMALL, UIT_TINY, t, UI_INK_SOFT);
}

// The arc scrollbar, at 2-4 o'clock, replacing the dot rows the paged screens
// used to carry. A straight bar is at its thinnest exactly where a list is
// longest, and dots show position without showing extent. Both this and the
// rim drag read uiRimTarget(), so they cannot disagree about where you are.
void uiDrawRimBar() {
  uint8_t n = uiRimPages();
  if (n < 2) return;
  uint8_t p = uiRimPage();
  if (p >= n) p = n - 1;
  int span = RIM_BAR_A1 - RIM_BAR_A0;
  int thumb = span / n;
  if (thumb < 9) thumb = 9;
  int a0 = RIM_BAR_A0 + (span - thumb) * (int)p / (int)(n - 1);
  uiArc(CX, CY, RIM_BAR_R, RIM_BAR_A0, RIM_BAR_A1, 7, UI_TRACK);
  uiArc(CX, CY, RIM_BAR_R, a0, a0 + thumb, 7, uiChromeInk());
}

// Called by every renderer that is on the axis or pages, immediately before it
// flushes. One call, so a screen either has the chrome or visibly does not.
void uiChrome() {
  uiDrawTileDots();
  uiDrawRimBar();
}

uint8_t currentExploreRegion() {
  if (exploreRegion < REGION_COUNT && regionAvailable(exploreRegion)) return exploreRegion;
  uint8_t base = pet.region % REGION_COUNT;
  exploreRegion = regionAvailable(base) ? base : nextAvailableRegion(base);
  return exploreRegion;
}

int8_t exploreRegionHit(int16_t x, int16_t y) {
  // fork: the card is drawn 58 tall, but its arrows hit a full finger: the
  // extra is taken upward, over the hint window, which has nothing to tap
  if (y < EXPLORE_REGION_Y + EXPLORE_REGION_H - UI_TAP_FINGER || y > EXPLORE_REGION_Y + EXPLORE_REGION_H ||
      x < EXPLORE_REGION_X || x > EXPLORE_REGION_X + EXPLORE_REGION_W) return 0;
  if (x <= EXPLORE_REGION_X + EXPLORE_REGION_ARROW_W) return -1;
  if (x >= EXPLORE_REGION_X + EXPLORE_REGION_W - EXPLORE_REGION_ARROW_W) return 1;
  return 0;
}

void exploreStepRegion(int8_t step) {
  int region = currentExploreRegion();
  for (uint8_t i = 0; i < REGION_COUNT; i++) {
    region += step < 0 ? -1 : 1;
    if (region < 0) region = REGION_COUNT - 1;
    else if (region >= REGION_COUNT) region = 0;
    if (regionAvailable((uint8_t)region)) {
      exploreRegion = (uint8_t)region;
      return;
    }
  }
}

// Fork: a segmented switch -- one pill split n ways, each segment a label and a
// short note under it, the chosen one filled. Explore's EASY | HARD.
static void uiSegments(int y, int h, int w, int n, const char *const *lab, const char *const *note, int sel) {
  const int x0 = CX - w / 2, sw = w / n;
  gfx->fillRoundRect(x0, y, w, h, 16, UI_BG_DAY);
  for (int i = 0; i < n; i++) {
    const int x = x0 + i * sw;
    if (i == sel) gfx->fillRoundRect(x + 3, y + 3, sw - 6, h - 6, 13, UI_ACCENT);
    else if (i > 0 && i - 1 != sel) gfx->drawFastVLine(x, y + 10, h - 20, UI_TRACK);
    uiDrawTextCenter(x + sw / 2, y + 6, 20, sw - 8, UIT_SMALL, UIT_TINY, lab[i], i == sel ? UI_WHITE : UI_INK);
    uiDrawTextCenter(x + sw / 2, y + h - 21, 13, sw - 8, UIT_MICRO, UIT_MICRO, note[i], i == sel ? UI_WHITE : UI_INK_SOFT);
  }
  gfx->drawRoundRect(x0, y, w, h, 16, UI_INK);
  gfx->drawRoundRect(x0 + 1, y + 1, w - 2, h - 2, 15, UI_INK);
}

// Fork: a screen title as a full pill narrow enough that the round glass does
// not clip its corners (the old 310-wide card at y 28 lost both).
#define TITLE_PILL_W 262
#define TITLE_PILL_Y 30
#define TITLE_PILL_H 50
void drawTitlePill(const char *t) {
  const int x = CX - TITLE_PILL_W / 2;
  gfx->fillRoundRect(x, TITLE_PILL_Y, TITLE_PILL_W, TITLE_PILL_H, TITLE_PILL_H / 2, UI_BG_DAY);
  gfx->drawRoundRect(x, TITLE_PILL_Y, TITLE_PILL_W, TITLE_PILL_H, TITLE_PILL_H / 2, UI_INK);
  const int sz = strlen(t) * 18 <= TITLE_PILL_W - 30 ? 3 : 2;
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(sz);
  gfx->setCursor(CX - (int)strlen(t) * 3 * sz, TITLE_PILL_Y + (TITLE_PILL_H - 8 * sz) / 2);
  gfx->print(t);
}

// Fork: what is in the grass: Explore's sightings (wildSightings), three
// species the region offers at the level you would meet them, a new set every
// day, in colour if your dex has them, a shadow if not. They are not just a
// hint: WILD_SIGHT_PCT of Explore battles are one of them (startWildBattle).
// The window's corner says when the next set comes.
void drawThumbFitEx(const uint8_t *b, int cx, int bottomY, int maxW, int maxH, bool sil);
static uint32_t sightEpoch() {
  uint32_t ep = rtcEpoch();
  return ep ? ep : pet.lastSeenEpoch;
}
static void exploreHints(uint8_t region, int topY) {
  const uint32_t ep = sightEpoch();
  int16_t got[3];
  wildSightings(region, pet.level(), exploreHard, ep / WILD_SIGHT_PERIOD_S, got);
  // a light window onto the grass, so the shadows read over any scenery
  const int wx = CX - EXPLORE_HINT_W / 2, wy = topY, ww = EXPLORE_HINT_W, wh = EXPLORE_HINT_H;
  gfx->fillRoundRect(wx, wy, ww, wh, 18, UI_BG_DAY);
  const int base = wy + wh - 16;
  for (int i = 0; i < 3; i++) {
    if (!got[i]) continue;
    const uint8_t *th = thumbs.get(got[i]);
    if (th) drawThumbFitEx(th, CX + (i - 1) * 76, base + 2, 70, wh - 24, !pet.inDex(DEXV_COMPLETE, false, got[i]));
  }
  // the grass they stand in, over their feet
  for (int x = wx + 14; x <= wx + ww - 14; x += 11) {
    const int h = 10 + ((x * 7) % 7);
    gfx->fillTriangle(x - 7, base + 8, x + 7, base + 8, x - 1, base + 8 - h, 0x2DC6);
    gfx->fillTriangle(x - 2, base + 8, x + 10, base + 8, x + 5, base + 12 - h, 0x1C84);
  }
  gfx->fillRect(wx + 8, base + 8, ww - 16, wh - (base + 8 - wy) - 6, 0x1C84);
  gfx->drawRoundRect(wx, wy, ww, wh, 18, UI_INK);
  gfx->drawRoundRect(wx + 1, wy + 1, ww - 2, wh - 2, 17, UI_INK);
  const char *lab = T(S_EXPLORE_HINT);
  uiDrawTextCenter(CX, wy + 5, 12, ww - 100, UIT_MICRO, UIT_MICRO, lab, UI_INK_SOFT);
  // how long until the next set, in the top right corner: hours, then minutes
  char nx[8];
  const uint32_t left = WILD_SIGHT_PERIOD_S - ep % WILD_SIGHT_PERIOD_S;
  if (left > 3600) snprintf(nx, sizeof(nx), "%uh", (unsigned)((left + 3599) / 3600));
  else snprintf(nx, sizeof(nx), "%um", (unsigned)((left + 59) / 60));
  uiDrawTextRight(wx + ww - 18, wy + 5, 12, 50, UIT_MICRO, UIT_MICRO, nx, UI_INK_SOFT);
}

void renderExplore() {
  int h = sceneHour();
  gNight = pet.sleeping || h < 6 || h >= 20;
  drawScene(sceneBiome(), millis(), gNight);

  drawTitlePill(T(S_EXPLORE));
  const uint8_t reg = currentExploreRegion();
  exploreHints(reg, EXPLORE_HINT_Y);

  const char *region = REGIONS[reg].name;
  gfx->fillRoundRect(EXPLORE_REGION_X, EXPLORE_REGION_Y, EXPLORE_REGION_W,
                     EXPLORE_REGION_H, 16, UI_BG_DAY);
  gfx->drawRoundRect(EXPLORE_REGION_X, EXPLORE_REGION_Y, EXPLORE_REGION_W,
                     EXPLORE_REGION_H, 16, UI_INK);
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(3);
  const int ty = EXPLORE_REGION_Y + (EXPLORE_REGION_H - 24) / 2;
  gfx->setCursor(EXPLORE_REGION_X + 30, ty);
  gfx->print("<");
  gfx->setCursor(EXPLORE_REGION_X + EXPLORE_REGION_W - 48, ty);
  gfx->print(">");
  gfx->setTextSize(strlen(region) <= 10 ? 3 : 2);
  int regionCharHalf = strlen(region) <= 10 ? 9 : 6;
  gfx->setCursor(CX - (int)strlen(region) * regionCharHalf, strlen(region) <= 10 ? ty : ty + 4);
  gfx->print(region);

  // EASY | HARD, each with what a win is worth
  const char *lab[2] = { T(S_EASY), T(S_HARD) };
  const char *note[2] = { T(S_EXPLORE_ITEM1), T(S_EXPLORE_ITEM2) };
  uiSegments(EXPLORE_DIF_Y, EXPLORE_DIF_H, EXPLORE_DIF_W, 2, lab, note, exploreHard ? 1 : 0);

  bool live = pet.exploreCanStart();   // fork: greyed out when too tired
  gfx->fillRoundRect(EXPLORE_BTN_X, EXPLORE_BTN_Y, EXPLORE_BTN_W, EXPLORE_BTN_H,
                     16, live ? UI_ACCENT : UI_TRACK);
  gfx->drawRoundRect(EXPLORE_BTN_X, EXPLORE_BTN_Y, EXPLORE_BTN_W, EXPLORE_BTN_H,
                     16, live ? UI_INK : UI_INK_SOFT);
  gfx->setTextColor(live ? UI_WHITE : UI_INK_SOFT);
  gfx->setTextSize(3);
  gfx->setCursor(CX - (int)strlen(T(S_EXPLORE)) * 9, EXPLORE_BTN_Y + 12);
  gfx->print(T(S_EXPLORE));
  {   // fork: what it costs
    char c[32];
    snprintf(c, sizeof(c), T(S_EXPLORE_COST_FMT), (unsigned)EXPLORE_ENERGY);
    uiDrawTextCenter(CX, EXPLORE_BTN_Y + 42, 18, EXPLORE_BTN_W - 30, UIT_TINY, UIT_MICRO, c,
                     live ? UI_WHITE : UI_INK_SOFT);
  }
  if (deadlinePending(exploreMsgUntil)) {   // fork: why it would not go
    gfx->fillRoundRect(66, CY - 26, 334, 52, 12, UI_WHITE);
    gfx->drawRoundRect(66, CY - 26, 334, 52, 12, UI_INK);
    uiDrawTextCenter(CX, CY - 26, 52, 310, UIT_SMALL, UIT_TINY, T(S_EXPLORE_TIRED), UI_INK);
  }
  uiDrawBackPill(EXPLORE_BACK_Y);   // fork
  uiChrome();
  gfx->flush();
}

// ===========================================================================
// Adventure (fork). The trip rules are in adventure.h and on Pet; this is the
// screen: a stop on the tile axis right of Explore with two rim pages, PLAN
// (the TRIP instead while the pet is away or back) and JOURNAL. Drawn in the
// same cards as Explore, over the destination's own scenery.
// ===========================================================================
static_assert(ADV_BIOME_BEACH == BIOME_BEACH && ADV_BIOME_FOREST == BIOME_FOREST &&
              ADV_BIOME_VOLCANO == BIOME_VOLCANO && ADV_BIOME_MOUNTAIN == BIOME_MOUNTAIN &&
              ADV_BIOME_SNOW == BIOME_SNOW, "adventure.h biome ids follow enum Biome");

#define ADV_CARD_X 78
#define ADV_CARD_W 310
#define ADV_DEST_Y 96
#define ADV_DEST_H 64
#define ADV_FIND_Y 170
#define ADV_FIND_H 46
#define ADV_DUR_Y 226
#define ADV_DUR_H 66
#define ADV_DUR_X0 73
#define ADV_DUR_W 100
#define ADV_DUR_GAP 10
#define ADV_GO_Y 304
#define ADV_GO_H 64

static const StrId ADV_NAME[ADV_SITE_COUNT] = { S_ADV_COAST, S_ADV_FOREST, S_ADV_VOLCANO, S_ADV_MOUNTAIN, S_ADV_SNOW };

// Seconds since 1970, to the second for the countdown; 0 without a clock.
uint32_t advNow() {
  uint32_t e = rtcEpoch();
  return e ? e : pet.lastSeenEpoch;
}

// A bag item's picture (item_icons.h), centred on (cx, cy) at s x its 32 px
// frame. One fillRect per run of a colour, not per pixel.
void drawItemIcon(ItemKey k, int cx, int cy, uint8_t s) {
  if (!itemValid(k) || !s) return;
  const ItemIcon &ic = ITEM_ICONS[k];
  if (!ic.px) return;
  const int x0 = cx - ITEM_ICON_FRAME * s / 2 + ic.x * s;
  const int y0 = cy - ITEM_ICON_FRAME * s / 2 + ic.y * s;
  for (int y = 0; y < ic.h; y++) {
    int x = 0;
    while (x < ic.w) {
      const uint32_t at = (uint32_t)y * ic.w + x;
      const uint8_t c = (ic.px[at >> 1] >> ((at & 1) ? 0 : 4)) & 0x0F;
      int run = 1;
      while (x + run < ic.w) {
        const uint32_t a2 = at + run;
        if (((ic.px[a2 >> 1] >> ((a2 & 1) ? 0 : 4)) & 0x0F) != c) break;
        run++;
      }
      if (c && c <= ic.ncol) gfx->fillRect(x0 + x * s, y0 + y * s, run * s, s, ic.pal[c - 1]);
      x += run;
    }
  }
}

// The old call shape: a 16 x s square with its top-left at (x, y).
static void advItemIcon(ItemKey k, int x, int y, int s) {
  drawItemIcon(k, x + 8 * s, y + 8 * s, (uint8_t)(s > 1 ? s / 2 : 1));
}

static void advCard(int x, int y, int w, int h, uint16_t fill, uint16_t edge) {
  gfx->fillRoundRect(x, y, w, h, 14, fill);
  gfx->drawRoundRect(x, y, w, h, 14, edge);
}

static void advText(const char *s, int cx, int y, int size, uint16_t col) {
  gfx->setTextSize(size);
  gfx->setTextColor(col);
  gfx->setCursor(cx - (int)strlen(s) * 3 * size, y);
  gfx->print(s);
}

void drawTitlePill(const char *t);
static void advTitle(const char *s) { drawTitlePill(s); }   // fork: the unclipped pill

void roomThumb(uint16_t kind, int x, int y, int box);   // fork: the room's own picture of a piece
static void advOverlays() {
  if (deadlinePending(advGotUntil) && advGotN) {
    // up to four rows: the find, any extra finds, and the walk bonus last;
    // then (fork) a piece for the room, if one came
    const bool furn = advGotFurn != FURN_NONE;
    const int rows = advGotN + (furn ? 1 : 0);
    const int rowH = rows > 2 ? 40 : 48;
    int h = 62 + rows * rowH + (advGotBonus ? 22 : 8);
    int y = CY - h / 2;
    advCard(66, y, 334, h, UI_WHITE, UI_INK);
    advText(T(S_ADV_BACK), CX, y + 18, 2, UI_INK);
    for (uint8_t i = 0; i < advGotN; i++) {
      int ry = y + 50 + i * rowH;
      advItemIcon(advGot[i], 100, ry - (rowH < 48 ? 4 : 0), 2);
      gfx->setTextSize(2);
      gfx->setTextColor(UI_INK);
      gfx->setCursor(144, ry + 10 - (rowH < 48 ? 4 : 0));
      gfx->print(itemEntry(advGot[i]).name);
      if (advGotBonus && i == advGotN - 1) {   // the walk bonus is marked as such
        gfx->setTextSize(1);
        gfx->setTextColor(UI_BAR_OK);
        gfx->setCursor(144, ry + 28 - (rowH < 48 ? 4 : 0));
        gfx->print(T(S_ADV_BONUS_OK));
      }
    }
    if (furn) {
      const int ry = y + 50 + advGotN * rowH + (advGotBonus ? 14 : 0) - (rowH < 48 ? 4 : 0);
      roomThumb(advGotFurn, 96, ry - 2, 40);
      char name[32];
      furnName(advGotFurn, name, sizeof(name));
      uiDrawTextLeft(144, ry, 22, 246, UIT_SMALL, UIT_MICRO, name, UI_INK);
      uiDrawTextLeft(144, ry + 22, 14, 246, UIT_MICRO, UIT_MICRO, T(S_ROOM_NEW), UI_BAR_OK);
    }
  } else if (deadlinePending(advMsgUntil)) {
    advCard(66, CY - 26, 334, 52, UI_WHITE, UI_INK);
    advText(T(advMsg), CX, CY - 7, 2, UI_INK);
  }
}

static void renderAdvPlan(uint32_t now) {
  const AdvSite &site = ADV_SITES[advPickSite];
  drawScene(site.biome, now, gNight);
  advTitle(T(S_ADVENTURE));

  advCard(ADV_CARD_X, ADV_DEST_Y, ADV_CARD_W, ADV_DEST_H, UI_BG_DAY, UI_INK);
  gfx->setTextSize(3);
  gfx->setTextColor(UI_INK);
  gfx->setCursor(ADV_CARD_X + 26, ADV_DEST_Y + 21);
  gfx->print("<");
  gfx->setCursor(ADV_CARD_X + ADV_CARD_W - 44, ADV_DEST_Y + 21);
  gfx->print(">");
  advText(T(ADV_NAME[advPickSite]), CX, ADV_DEST_Y + 21, 3, UI_INK);

  // MAY FIND: today's find first (fork), on gold under a TODAY tag, then the
  // place's usual ones
  // (fork: wider, 320, to leave the themed set its own tile at the right)
  advCard(73, ADV_FIND_Y, 320, ADV_FIND_H, UI_BG_DAY, UI_INK);
  gfx->setTextSize(1);
  gfx->setTextColor(UI_INK_SOFT);
  gfx->setCursor(86, ADV_FIND_Y + 19);
  gfx->print(T(S_ADV_MAY_FIND));
  {
    const ItemKey today = now ? advSpecialItem(now / 86400UL, advPickSite) : ITEM_NONE;
    int x = 152;
    if (today != ITEM_NONE) {
      gfx->fillRoundRect(x - 3, ADV_FIND_Y + 4, 38, 38, 10, UI_BAR_WARN);
      gfx->drawRoundRect(x - 3, ADV_FIND_Y + 4, 38, 38, 10, UI_INK);
      advItemIcon(today, x, ADV_FIND_Y + 7, 2);
      const char *tg = T(S_ROOM_TODAY);
      const int tw = uiTextWidth(UIT_MICRO, tg) + 12;
      gfx->fillRoundRect(x + 16 - tw / 2, ADV_FIND_Y - 9, tw, 14, 7, UI_INK);
      uiDrawTextCenter(x + 16, ADV_FIND_Y - 9, 14, tw - 4, UIT_MICRO, UIT_MICRO, tg, UI_WHITE);
      x += 48;
    }
    for (int i = 0; i < 3 && site.icon[i] != ITEM_NONE; i++) {
      if (site.icon[i] == today) continue;
      advItemIcon(site.icon[i], x, ADV_FIND_Y + 7, 2);
      x += 42;
    }
    // fork: the place's themed set, its sign piece, and how much of it you have
    const uint16_t *set;
    roomSetTripDay((uint32_t)(pet.lastSeenEpoch / 86400));   // fork: a place with several sets brings one a day
    const uint8_t setN = roomTripTheme(advPickSite, &set);
    if (setN && roomArtReady()) {
      const int sx = 340, sy = ADV_FIND_Y + 5;
      const uint8_t have = roomTripThemeOwned(advPickSite);
      gfx->drawFastVLine(sx - 8, ADV_FIND_Y + 8, ADV_FIND_H - 16, UI_TRACK);
      gfx->fillRoundRect(sx, sy, 36, 36, 8, UI_WHITE);
      gfx->drawRoundRect(sx, sy, 36, 36, 8, UI_INK);
      roomThumb(set[ROOM_THEME_SIGN], sx + 2, sy + 2, 32);
      char c[8];
      snprintf(c, sizeof(c), "%u/%u", (unsigned)have, (unsigned)setN);
      const int tw = uiTextWidth(UIT_MICRO, c) + 12;
      gfx->fillRoundRect(sx + 18 - tw / 2, ADV_FIND_Y - 9, tw, 14, 7, have >= setN ? UI_ACCENT : UI_INK);
      uiDrawTextCenter(sx + 18, ADV_FIND_Y - 9, 14, tw - 4, UIT_MICRO, UIT_MICRO, c, UI_WHITE);
    }
  }

  for (int i = 0; i < ADV_DUR_COUNT; i++) {
    int x = ADV_DUR_X0 + i * (ADV_DUR_W + ADV_DUR_GAP);
    bool sel = i == advPickDur;
    bool afford = pet.energy >= ADV_ENERGY[i];
    advCard(x, ADV_DUR_Y, ADV_DUR_W, ADV_DUR_H, sel ? UI_ACCENT : UI_BG_DAY, UI_INK);
    if (sel) gfx->drawRoundRect(x + 2, ADV_DUR_Y + 2, ADV_DUR_W - 4, ADV_DUR_H - 4, 12, UI_WHITE);
    char b[16];
    snprintf(b, sizeof(b), T(S_ADV_MIN_FMT), (unsigned)ADV_MINUTES[i]);
    advText(b, x + ADV_DUR_W / 2, ADV_DUR_Y + 10, 2, sel ? UI_WHITE : UI_INK);
    snprintf(b, sizeof(b), T(S_ADV_ENE_FMT), (unsigned)ADV_ENERGY[i]);
    advText(b, x + ADV_DUR_W / 2, ADV_DUR_Y + 34, 1, sel ? UI_WHITE : afford ? UI_INK_SOFT : UI_BAR_BAD);
    // how many finds it brings, before the walk bonus
    snprintf(b, sizeof(b), T(S_ADV_FINDS_FMT), 1u + advExtraMin(i), 1u + advExtraMax(i));
    advText(b, x + ADV_DUR_W / 2, ADV_DUR_Y + 48, 1, sel ? UI_WHITE : UI_INK_SOFT);
  }

  bool live = pet.advCanStart(ADV_MINUTES[advPickDur], now) == ADV_OK;
  advCard(ADV_CARD_X, ADV_GO_Y, ADV_CARD_W, ADV_GO_H, live ? UI_ACCENT : UI_TRACK, live ? UI_INK : UI_INK_SOFT);
  advText(T(S_ADV_GO), CX, ADV_GO_Y + 21, 3, live ? UI_WHITE : UI_INK_SOFT);

  char w[40];
  if (gStepCounterEnabled)
    snprintf(w, sizeof(w), T(S_ADV_WALK_FMT), 0u,
             (unsigned)(pet.spongeMin ? ADV_STEP_GOAL[advPickDur] * 3 / 4 : ADV_STEP_GOAL[advPickDur]));
  else
    snprintf(w, sizeof(w), "%s", T(S_ADV_STEPS_OFF));
  int ww = (int)strlen(w) * 12 + 28;
  advCard(CX - ww / 2, 372, ww, 28, UI_BG_DAY, UI_INK);   // fork: up 6 for the back pill
  advText(w, CX, 379, 2, UI_INK);
  // fork: what care items lend the next trip: a Sponge (a shorter walk, by the
  // walk goal) and a packed lunch (more extra finds, by GO)
  if (pet.spongeMin) {
    gfx->fillCircle(CX - ww / 2 - 16, 386, 14, UI_WHITE);
    gfx->drawCircle(CX - ww / 2 - 16, 386, 14, UI_INK);
    drawItemIcon(IT_SPONGE, CX - ww / 2 - 16, 386, 1);
  }
  if (pet.lunchMin) {
    gfx->fillCircle(ADV_CARD_X + ADV_CARD_W - 30, ADV_GO_Y + ADV_GO_H / 2, 16, UI_WHITE);
    drawItemIcon(IT_SWEETAPPLE, ADV_CARD_X + ADV_CARD_W - 30, ADV_GO_Y + ADV_GO_H / 2, 1);
  }
}

static void renderAdvTrip(uint32_t now) {
  const uint8_t s = pet.advSite < ADV_SITE_COUNT ? pet.advSite : 0;
  const bool ready = pet.advReady(now);
  drawScene(ADV_SITES[s].biome, millis(), gNight);
  advTitle(T(ADV_NAME[s]));

  // the countdown, or the news that it is back
  advCard(113, 92, 240, 70, UI_BG_DAY, UI_INK);
  if (ready) {
    advText(T(S_ADV_BACK), CX, 119, 2, UI_INK);
  } else {
    uint32_t left = pet.advLeft(now);
    char b[12];
    snprintf(b, sizeof(b), "%02u:%02u", (unsigned)(left / 60), (unsigned)(left % 60));
    advText(b, CX, 108, 5, UI_INK);
  }

  // the route: from the ball to the chest, the walked part filled in
  advCard(70, 172, 326, 56, UI_BG_DAY, UI_INK);
  drawMap(SPR_ICON_PLAY, 16, 80, 184, 2, false);
  drawMap(SPR_MG_CHEST, 16, 354, 182, 2, false);
  uint32_t span = (uint32_t)pet.advMinutes * 60UL;
  uint32_t gone = ready || !span ? span : span - pet.advLeft(now);
  const int dots = 15;
  int lit = span ? (int)((uint64_t)gone * dots / span) : dots;
  for (int i = 0; i < dots; i++) {
    int x = 124 + i * 15;
    int y = 200 + (int)(5.0f * sinf(i * 0.9f));
    if (i < lit) gfx->fillCircle(x, y, 3, UI_BAR_OK);
    else gfx->fillCircle(x, y, 2, UI_INK_SOFT);
  }

  // the walk bonus
  uint16_t goal = pet.advGoal();   // fork: a Sponge before setting off shortens it
  advCard(98, 238, 270, 34, UI_BG_DAY, UI_INK);
  if (goal) {
    int fw = (int)((uint32_t)266 * (pet.advSteps > goal ? goal : pet.advSteps) / goal);
    if (fw > 0) gfx->fillRoundRect(100, 240, fw, 30, 12, pet.advBonusEarned() ? UI_BAR_OK : UI_TRACK);
  }
  char w[40];
  if (gStepCounterEnabled || pet.advSteps)
    snprintf(w, sizeof(w), T(S_ADV_WALK_FMT), (unsigned)pet.advSteps, (unsigned)goal);
  else
    snprintf(w, sizeof(w), "%s", T(S_ADV_STEPS_OFF));
  advText(w, CX, 248, 2, UI_INK);

  if (ready) {
    advCard(ADV_CARD_X, ADV_GO_Y, ADV_CARD_W, ADV_GO_H, UI_ACCENT, UI_INK);
    drawMap(SPR_MG_CHEST, 16, ADV_CARD_X + 24, ADV_GO_Y + 8, 3, false);
    advText(T(S_ADV_CLAIM), CX + 20, ADV_GO_Y + 21, 3, UI_WHITE);
  } else {
    // the pet out exploring, pacing the ground of the place it went
    uint32_t t = millis();
    float ph = (t % 9000) / 9000.0f * 6.2832f;
    int x = CX + (int)(95.0f * sinf(ph));
    drawGamePet(x, 408, cosf(ph) >= 0 ? PMD_WALKR : PMD_WALKL, 3);
    advText(T(S_ADV_EXPLORING), CX, 296, 2, UI_INK);
  }
}

static void renderAdvJournal() {
  gfx->fillScreen(RGB565_BLACK);
  gfx->fillCircle(CX, CY, 231, UI_BG_DAY);
  advText(T(S_ADV_JOURNAL), CX, 40, 3, UI_INK);

  char b[24];
  advCard(70, 80, 158, 70, UI_WHITE, UI_INK);
  advText(T(S_ADV_TODAY), 149, 92, 2, UI_INK_SOFT);
  snprintf(b, sizeof(b), "%lu", (unsigned long)pet.stepsToday());
  advText(b, 149, 116, 3, UI_INK);
  advCard(238, 80, 158, 70, UI_WHITE, UI_INK);
  advText(T(S_ADV_TRIPS), 317, 92, 2, UI_INK_SOFT);
  snprintf(b, sizeof(b), "%u", (unsigned)pet.advTrips);
  advText(b, 317, 116, 3, UI_INK);

  advText(T(S_ADV_DAILY), CX, 166, 2, UI_INK);
  uint32_t today = pet.stepsToday();
  for (uint8_t i = 0; i < STEP_MS_COUNT; i++) {
    int y = 192 + i * 52;
    bool done = (pet.stepClaim >> i) & 1 || today >= STEP_MS[i];
    advCard(76, y, 314, 44, UI_WHITE, done ? UI_BAR_OK : UI_INK);
    uint32_t got = today > STEP_MS[i] ? STEP_MS[i] : today;
    int fw = (int)((uint32_t)310 * got / STEP_MS[i]);
    if (fw > 24) gfx->fillRoundRect(78, y + 2, fw, 40, 12, done ? 0xCF39 : UI_TRACK);
    snprintf(b, sizeof(b), "%u", (unsigned)STEP_MS[i]);
    gfx->setTextSize(2);
    gfx->setTextColor(UI_INK);
    gfx->setCursor(96, y + 15);
    gfx->print(b);
    if (done) {
      gfx->fillCircle(358, y + 22, 13, UI_BAR_OK);
      gfx->drawLine(351, y + 22, 356, y + 28, UI_WHITE);
      gfx->drawLine(352, y + 22, 357, y + 28, UI_WHITE);
      gfx->drawLine(356, y + 28, 366, y + 15, UI_WHITE);
      gfx->drawLine(357, y + 28, 367, y + 15, UI_WHITE);
    } else {
      snprintf(b, sizeof(b), "%lu/%u", (unsigned long)got, (unsigned)STEP_MS[i]);
      gfx->setCursor(374 - (int)strlen(b) * 12, y + 15);
      gfx->print(b);
    }
  }
  if (!gStepCounterEnabled) advText(T(S_ADV_STEPS_OFF), CX, 356, 2, UI_BAR_BAD);
}

void renderAdventure() {
  int h = sceneHour();
  gNight = pet.sleeping || h < 6 || h >= 20;
  uint32_t now = advNow();
  if (advPage >= ADV_PAGES) advPage = 0;
  if (advPage == 1) renderAdvJournal();
  else if (pet.advOnTrip()) renderAdvTrip(now);
  else renderAdvPlan(now);
  uiDrawBackPill(ADV_BACK_Y);
  advOverlays();
  uiChrome();
  gfx->flush();
}

static bool advIn(int x, int y, int rx, int ry, int rw, int rh) {
  return x >= rx - 6 && x <= rx + rw + 6 && y >= ry - 6 && y <= ry + rh + 6;
}

void advTap(int x, int y) {
  if (deadlinePending(advGotUntil)) { advGotUntil = 0; sfxPlay(SFX_TAP); return; }
  if (y >= ADV_BACK_Y - 2) { uiTileGo(TILE_PET); return; }   // fork: the back pill
  if (advPage != 0) return;
  uint32_t now = advNow();
  if (pet.advOnTrip()) {
    if (pet.advReady(now) && advIn(x, y, ADV_CARD_X, ADV_GO_Y, ADV_CARD_W, ADV_GO_H)) {
      ItemKey got[ADV_GOT_MAX];
      advGotBonus = pet.advBonusEarned() && itemValid(pet.advBonus);
      const uint8_t site = pet.advSite, minutes = pet.advMinutes;
      const bool walked = pet.advBonusEarned();
      advGotN = pet.advClaim(now, got);
      if (!advGotN) advGotBonus = false;
      for (uint8_t i = 0; i < advGotN; i++) { advGot[i] = got[i]; bag.add(got[i]); }
      // fork: now and then, a piece for the room from a long trip
      advGotFurn = FURN_NONE;
      if (advGotN && (uint32_t)random(0, 100) < advFurnPct(minutes, walked)) {
        roomSetTripDay((uint32_t)(pet.lastSeenEpoch / 86400));
        advGotFurn = roomTripPiece(site, (uint32_t)random(0, 0x7fffffff));
        if (advGotFurn != FURN_NONE) furnGive(advGotFurn);
      }
      advGotUntil = deadlineIn(advGotFurn != FURN_NONE ? 6000 : 4000);
      sfxPlay(SFX_MEDAL);
    }
    return;
  }
  if (advIn(x, y, ADV_CARD_X, ADV_DEST_Y, ADV_CARD_W, ADV_DEST_H)) {
    advPickSite = (uint8_t)((advPickSite + (x < CX ? ADV_SITE_COUNT - 1 : 1)) % ADV_SITE_COUNT);
    sfxPlay(SFX_TAP);
    return;
  }
  for (int i = 0; i < ADV_DUR_COUNT; i++) {
    int cx = ADV_DUR_X0 + i * (ADV_DUR_W + ADV_DUR_GAP);
    if (x >= cx - 4 && x <= cx + ADV_DUR_W + 4 && y >= ADV_DUR_Y - 4 && y <= ADV_DUR_Y + ADV_DUR_H + 4) {
      advPickDur = (uint8_t)i;
      sfxPlay(SFX_TAP);
      return;
    }
  }
  if (advIn(x, y, ADV_CARD_X, ADV_GO_Y, ADV_CARD_W, ADV_GO_H)) {
    uint8_t minutes = ADV_MINUTES[advPickDur];
    uint8_t why = pet.advCanStart(minutes, now);
    if (why == ADV_OK &&
        pet.advStart(advPickSite, minutes, now, (uint16_t)random(0, 65536), (uint16_t)random(0, 65536),
                     ((uint32_t)random(0, 65536) << 16) | (uint32_t)random(0, 65536))) {
      sfxPlay(SFX_BYE);
      return;
    }
    advMsg = why == ADV_TIRED ? S_ADV_TIRED : why == ADV_NO_CLOCK ? S_ADV_NO_CLOCK : S_ADV_BUSY;
    advMsgUntil = deadlineIn(2200);
    sfxPlay(SFX_DENY);
  }
}

// The loop's half: a clock set backwards cannot stretch a trip, and the pet
// coming home makes a sound wherever you are.
void advLoopTick() {
  static bool wasAway = false;
  uint32_t now = advNow();
  pet.advTick(now);
  bool away = pet.advActive(now);
  if (wasAway && !away && pet.advOnTrip()) sfxPlay(SFX_MEDAL);
  wasAway = away;
}

// ---------- the streak stones (fork) ----------
// Nine cut gems, each in a gold setting -- this fork's own art. Three cuts
// take turns (a tall crystal, a round brilliant, a shield) so the row reads as
// a set of different stones, and an unearned one is a grey outline.
struct StoneInk { uint16_t base, light, dark; };
static const StoneInk STONE_INK[TOWER_STONE_COUNT] = {
  { C565(245, 150, 30), C565(255, 215, 130), C565(170, 85, 10) },    // amber
  { C565(40, 175, 90), C565(150, 235, 170), C565(10, 105, 50) },     // jade
  { C565(40, 120, 240), C565(140, 195, 255), C565(15, 60, 160) },    // azure
  { C565(235, 85, 150), C565(255, 175, 215), C565(150, 30, 90) },    // rose
  { C565(245, 205, 35), C565(255, 242, 160), C565(175, 135, 0) },    // topaz
  { C565(80, 55, 115), C565(160, 135, 195), C565(30, 20, 55) },      // onyx
  { C565(225, 232, 245), C565(255, 255, 255), C565(150, 170, 205) }, // opal
  { C565(60, 195, 200), C565(185, 150, 255), C565(25, 95, 140) },    // aurora
  { C565(240, 240, 255), C565(255, 255, 255), C565(120, 110, 200) }, // prism
};
static void stonePoly(const int *px, const int *py, int n, uint16_t col) {
  for (int i = 1; i + 1 < n; i++) gfx->fillTriangle(px[0], py[0], px[i], py[i], px[i + 1], py[i + 1], col);
}
static void stoneOutline(const int *px, const int *py, int n, uint16_t col) {
  for (int i = 0; i < n; i++) gfx->drawLine(px[i], py[i], px[(i + 1) % n], py[(i + 1) % n], col);
}
// The gem's outline at size r: up to 8 points.
static int stoneShape(uint8_t cut, int cx, int cy, int r, int *px, int *py) {
  if (cut == 0) {                       // tall crystal: a hexagon, pointed top and bottom
    const int w = r * 3 / 5;
    int x[6] = { cx, cx + w, cx + w, cx, cx - w, cx - w };
    int y[6] = { cy - r, cy - r / 2, cy + r / 2, cy + r, cy + r / 2, cy - r / 2 };
    for (int i = 0; i < 6; i++) { px[i] = x[i]; py[i] = y[i]; }
    return 6;
  }
  if (cut == 1) {                       // round brilliant: an octagon
    for (int i = 0; i < 8; i++) {
      const float a = (22.5f + 45.0f * i) * 0.0174533f;
      px[i] = cx + (int)lroundf(r * 0.85f * cosf(a));
      py[i] = cy + (int)lroundf(r * 0.85f * sinf(a));
    }
    return 8;
  }
  const int w = r * 4 / 5;              // shield: flat top, pointed foot
  int x[5] = { cx - w, cx + w, cx + w, cx, cx - w };
  int y[5] = { cy - r * 3 / 4, cy - r * 3 / 4, cy + r / 5, cy + r, cy + r / 5 };
  for (int i = 0; i < 5; i++) { px[i] = x[i]; py[i] = y[i]; }
  return 5;
}
void drawStone(uint8_t i, int cx, int cy, int r, bool earned) {
  if (i >= TOWER_STONE_COUNT) return;
  const uint8_t cut = i % 3;
  int px[8], py[8], qx[8], qy[8];
  // the setting: the same shape a little larger, in gold, with a darker rim
  const int ns = stoneShape(cut, cx, cy, r + 3, qx, qy);
  if (!earned) {
    stoneOutline(qx, qy, ns, UI_TRACK);
    stoneShape(cut, cx, cy, r - 1, px, py);
    stoneOutline(px, py, ns, UI_TRACK);
    return;
  }
  stonePoly(qx, qy, ns, C565(214, 170, 60));
  stoneOutline(qx, qy, ns, C565(120, 85, 20));
  const int n = stoneShape(cut, cx, cy, r, px, py);
  const StoneInk &k = STONE_INK[i];
  stonePoly(px, py, n, k.base);
  // facets: light from the top left, a dark lower right, a table in the middle
  for (int j = 0; j < n; j++) {
    const int a = j, b = (j + 1) % n;
    const int mx = (px[a] + px[b]) / 2, my = (py[a] + py[b]) / 2;
    const bool lit = mx <= cx && my <= cy + r / 4;
    const bool shade = mx > cx && my > cy - r / 4;
    if (lit || shade) gfx->fillTriangle(cx, cy, px[a], py[a], px[b], py[b], lit ? k.light : k.dark);
  }
  int tx[8], ty[8];
  const int nt = stoneShape(cut, cx, cy, r / 2, tx, ty);
  stonePoly(tx, ty, nt, k.base);
  if (i == TOWER_STONE_COUNT - 1) {     // the prism: a rainbow across its table
    static const uint16_t BAND[5] = { C565(255, 90, 90), C565(255, 200, 60), C565(90, 220, 110),
                                      C565(80, 160, 255), C565(190, 110, 255) };
    for (int b = 0; b < 5; b++)
      gfx->drawLine(cx - r / 2 + b * r / 5, cy + r / 3, cx - r / 4 + b * r / 5, cy - r / 3, BAND[b]);
  } else if (i == 6) {                  // the opal: flecks of colour
    gfx->fillCircle(cx - r / 5, cy - r / 6, r / 8 + 1, C565(255, 170, 200));
    gfx->fillCircle(cx + r / 5, cy + r / 6, r / 8 + 1, C565(150, 230, 210));
  }
  for (int j = 0; j < n; j++) gfx->drawLine(cx, cy, px[j], py[j], k.dark);
  stoneOutline(px, py, n, k.dark);
  gfx->fillCircle(cx - r / 3, cy - r / 3, r > 12 ? 3 : 1, UI_WHITE);   // the glint
}

// The row of all nine, small, earned ones in colour (the Tower page).
static void drawStoneRow(int cy) {
  const uint8_t got = towerStones();
  for (uint8_t i = 0; i < TOWER_STONE_COUNT; i++)
    drawStone(i, CX + (i - (TOWER_STONE_COUNT - 1) / 2) * 22, cy, 7, i < got);
}

// ---------- the Battle Tower page (fork) ----------
#define TW_CARD_X 70
#define TW_CARD_W 326
#define TW_CARD_Y 146
#define TW_CARD_H 122
#define TW_BTN_X 103
#define TW_BTN_W 260
#define TW_BTN_Y 304
#define TW_BTN_H 46
#define TW_STONES_Y 374
#define TW_BACK_Y 406

// The next floor's team, cached: building it scans the dex and builds a few
// scratch creatures, which is too much to do every frame.
static struct { bool valid, ok; uint16_t floor; uint32_t seed; TowerTeam team; } twCache = {};
static const TowerTeam *towerNextTeam() {
  const uint16_t f = towerFloor();
  const uint32_t sd = towerSeed();
  if (!twCache.valid || twCache.floor != f || twCache.seed != sd) {
    twCache.ok = towerTeamFor(f, sd, twCache.team);
    twCache.floor = f;
    twCache.seed = sd;
    twCache.valid = true;
  }
  return twCache.ok ? &twCache.team : nullptr;
}

// Thumbnails of a team in a row, centred, each with its held item (if any) at
// its foot. Shared by the Tower and the weekly challenge.
static void drawTeamRow(const TrainerMon *t, uint8_t n, int y, ItemKey held, uint8_t heldSlot) {
  if (!n) return;
  const int step = n > 4 ? 62 : 78;
  const int x0 = CX - (n - 1) * step / 2;
  for (uint8_t k = 0; k < n; k++) {
    const int cx = x0 + k * step;
    const uint8_t *th = thumbs.get((int16_t)t[k].dex);
    if (th) drawThumb(th, cx - 32, y, 2, false);
    if (held != ITEM_NONE && k == heldSlot) {
      gfx->fillCircle(cx + 22, y + 56, 12, UI_WHITE);
      gfx->drawCircle(cx + 22, y + 56, 12, UI_INK);
      drawItemIcon(held, cx + 22, y + 56, 1);
    }
  }
}

void renderTower() {
  gfx->fillScreen(RGB565_BLACK);
  gfx->fillCircle(CX, CY, 231, UI_BG_DAY);
  advTitle(T(S_TW_TITLE));
  if (!towerUnlocked()) {
    advCard(TW_CARD_X, TW_CARD_Y, TW_CARD_W, TW_CARD_H, UI_WHITE, UI_INK);
    uiDrawTextCenter(CX, TW_CARD_Y + 30, 24, TW_CARD_W - 20, UIT_SMALL, UIT_TINY, T(S_TW_LOCKED), UI_INK);
    uiDrawTextCenter(CX, TW_CARD_Y + 66, 20, TW_CARD_W - 20, UIT_TINY, UIT_MICRO, T(S_TW_RULES), UI_INK_SOFT);
  } else {
    char b[40];
    snprintf(b, sizeof(b), T(S_TW_FLOOR_FMT), (unsigned)towerFloor());
    advText(b, CX, 90, 3, UI_INK);
    snprintf(b, sizeof(b), T(S_TW_BEST_FMT), (unsigned)towerStreak(), (unsigned)towerBest());
    advText(b, CX, 122, 2, UI_INK_SOFT);
    advCard(TW_CARD_X, TW_CARD_Y, TW_CARD_W, TW_CARD_H, UI_WHITE, UI_INK);
    const TowerTeam *tt = towerNextTeam();
    uiDrawTextCenter(CX, TW_CARD_Y + 6, 20, TW_CARD_W - 30, UIT_SMALL, UIT_TINY, towerFoeName(towerFloor()), UI_INK);
    if (tt) drawTeamRow(tt->mon, tt->count, TW_CARD_Y + 30, tt->heldItem, tt->heldSlot);
    uiDrawTextCenter(CX, TW_CARD_Y + TW_CARD_H + 6, 16, 300, UIT_MICRO, UIT_MICRO, T(S_TW_RULES), UI_INK_SOFT);
    const uint16_t prize = (uint16_t)((towerStreak() / TOWER_REWARD_EVERY + 1) * TOWER_REWARD_EVERY);
    snprintf(b, sizeof(b), T(S_TW_PRIZE_FMT), (unsigned)prize);
    uiDrawTextCenter(CX, TW_CARD_Y + TW_CARD_H + 20, 16, 300, UIT_MICRO, UIT_MICRO, b, UI_INK_SOFT);
    const bool live = tt != nullptr && !pet.isEgg();
    advCard(TW_BTN_X, TW_BTN_Y, TW_BTN_W, TW_BTN_H, live ? UI_ACCENT : UI_TRACK, live ? UI_INK : UI_INK_SOFT);
    uiDrawTextCenter(CX, TW_BTN_Y, TW_BTN_H, TW_BTN_W - 20, UIT_MID, UIT_SMALL,
                     T(towerRunActive() ? S_TW_CONTINUE : S_TW_START), live ? UI_WHITE : UI_INK_SOFT);
  }
  drawStoneRow(TW_STONES_Y);
  uiDrawBackPill(TW_BACK_Y);
  uiChrome();
  gfx->flush();
}

// The picker's modes beyond a gym leader and LAN (fork).
#define PICK_TOWER 0xFE
#define PICK_CHAL 0xFD
void pickDefault(uint8_t cap);

void towerTap(int16_t x, int16_t y) {
  if (y >= TW_BACK_Y - 2) { uiTileGo(TILE_PET); return; }
  if (!towerUnlocked()) return;
  if (x < TW_BTN_X - 6 || x > TW_BTN_X + TW_BTN_W + 6 || y < TW_BTN_Y - 6 || y > TW_BTN_Y + TW_BTN_H + 6) return;
  if (pet.isEgg() || !towerNextTeam()) { sfxPlay(SFX_DENY); return; }
  sfxPlay(SFX_TAP);
  pickTrainer = PICK_TOWER;
  pickHard = false;
  pickRematch = false;
  pickPage = 0;
  pickDefault(TOWER_TEAM);
  pickOpen = true;
}

// ---------- the weekly challenge page (fork) ----------
#define CH_RULE_Y 140
#define CH_TEAM_Y 186
#define CH_BTN_Y 304
#define CH_BACK_Y 406

// The week in front of you, rolled to today if it is a new week. False when
// there is none to show (no clock, no badge yet, nothing drawable).
static bool chalReady() {
  if (!rtcEpoch() && !pet.lastSeenEpoch) return false;
  if (!challengeUnlockedFor(pet)) return false;
  return challengeRefreshFor(pet, party, advNow() / 86400) && challengeTeamDrawable(challengeCurrent());
}

static void chalRuleText(const ChalWeek &c, char *out, size_t n) {
  switch (c.rule) {
    case CR_TYPE: snprintf(out, n, T(S_CR_TYPE_FMT), typeName(c.param)); break;
    case CR_LEVEL: snprintf(out, n, T(S_CR_LEVEL_FMT), (unsigned)c.param); break;
    case CR_SOLO: snprintf(out, n, "%s", T(S_CR_SOLO)); break;
    case CR_NOITEMS: snprintf(out, n, "%s", T(S_CR_NOITEMS)); break;
    default: snprintf(out, n, "%s", T(S_CR_TRIO)); break;
  }
}

void renderChallenge() {
  gfx->fillScreen(RGB565_BLACK);
  gfx->fillCircle(CX, CY, 231, UI_BG_DAY);
  advTitle(T(S_CH_TITLE));
  const bool clock = rtcEpoch() || pet.lastSeenEpoch;
  if (!clock || !challengeUnlockedFor(pet) || !chalReady()) {
    advCard(TW_CARD_X, TW_CARD_Y, TW_CARD_W, TW_CARD_H, UI_WHITE, UI_INK);
    const StrId why = !clock ? S_CH_NOCLOCK : !challengeUnlockedFor(pet) ? S_CH_LOCKED : S_CH_NONE;
    uiDrawTextCenter(CX, TW_CARD_Y + 46, 24, TW_CARD_W - 20, UIT_SMALL, UIT_TINY, T(why), UI_INK);
  } else {
    const ChalWeek &c = challengeCurrent();
    const Trainer &tr = TRAINER_SETS[c.region % GYM_REGIONS].list[c.leader % TRAINER_GYMS];
    advText(tr.name, CX, 90, 3, UI_INK);
    uiDrawTextCenter(CX, 118, 16, 260, UIT_MICRO, UIT_MICRO, tr.place, UI_INK_SOFT);
    char rule[40];
    chalRuleText(c, rule, sizeof(rule));
    advCard(TW_CARD_X, CH_RULE_Y, TW_CARD_W, 38, DEX_TBL[tr.team[0].dex].accent, UI_INK);
    uiDrawTextCenter(CX, CH_RULE_Y, 38, TW_CARD_W - 20, UIT_SMALL, UIT_MICRO, rule, UI_WHITE);
    TrainerMon tm[TRAINER_TEAM_MAX];
    const uint8_t n = challengeTeam(c, tm);
    drawTeamRow(tm, n, CH_TEAM_Y, ITEM_NONE, 0);
    // the prize: ULTRA BALL x3 and this week's held item
    char q[8];
    snprintf(q, sizeof(q), "x%u", (unsigned)CHAL_BALLS);
    drawItemIcon(IT_ULTRABALL, CX - 56, 274, 1);
    advText(q, CX - 24, 270, 1, UI_INK);
    drawItemIcon(challengeRewardHeld(c.week), CX + 24, 274, 1);
    uiDrawTextLeft(CX + 40, 266, 16, 140, UIT_MICRO, UIT_MICRO, itemEntry(challengeRewardHeld(c.week)).name, UI_INK);
    const bool done = challengeDone();
    const bool live = !done && !pet.isEgg();
    advCard(TW_BTN_X, CH_BTN_Y, TW_BTN_W, TW_BTN_H, live ? UI_ACCENT : UI_TRACK, live ? UI_INK : UI_INK_SOFT);
    uiDrawTextCenter(CX, CH_BTN_Y, TW_BTN_H, TW_BTN_W - 20, done ? UIT_TINY : UIT_MID, UIT_MICRO,
                     done ? T(S_CH_DONE) : T(S_FIGHT), live ? UI_WHITE : UI_INK_SOFT);
    char w[32];
    snprintf(w, sizeof(w), T(S_CH_WINS_FMT), (unsigned)challengeWins());
    uiDrawTextCenter(CX, CH_BTN_Y + TW_BTN_H + 12, 16, 260, UIT_MICRO, UIT_MICRO, w, UI_INK_SOFT);
  }
  uiDrawBackPill(CH_BACK_Y);
  uiChrome();
  gfx->flush();
}

void chalTap(int16_t x, int16_t y) {
  if (y >= CH_BACK_Y - 2) { uiTileGo(TILE_PET); return; }
  if (x < TW_BTN_X - 6 || x > TW_BTN_X + TW_BTN_W + 6 || y < CH_BTN_Y - 6 || y > CH_BTN_Y + TW_BTN_H + 6) return;
  if (!chalReady() || challengeDone() || pet.isEgg()) { sfxPlay(SFX_DENY); return; }
  sfxPlay(SFX_TAP);
  pickTrainer = PICK_CHAL;
  pickHard = false;
  pickRematch = false;
  pickPage = 0;
  pickDefault(challengeSquadMax(challengeCurrent()));
  pickOpen = true;
}

// ===========================================================================
// Fork: the POKE MART (mart.h), the room's neighbour on its stop ("< ROOM |
// MART >"). An awning, a shelf of goods and the clerk behind the counter; under
// it the day's three offers. A tap on one opens its payment: the clerk has
// already put the biggest stacks on the counter, and each row's - / + changes
// how many of that item go (holding one keeps going); the key item is a switch
// that halves the price. TRADE asks once, then the deal is done.
#define MT_AWN_Y 84          // the awning
#define MT_BACK_Y 406        // as the room's (MT_BACK_Y): the tabs sit beside it
#define MT_AWN_X 90
#define MT_AWN_W 286
#define MT_CLERK_Y 98
#define MT_COUNTER_Y 164
#define MT_CARD_X 62
#define MT_CARD_W 342
#define MT_CARD_Y 188
#define MT_CARD_H 46
#define MT_CARD_STEP 50
// paying
#define MP_KEY_Y 86
#define MP_SUM_Y 130
#define MP_ROW_Y 158
#define MP_ROW_H 42
#define MP_ROW_STEP 46
#define MP_ROWS 4
#define MP_MINUS_X 268
#define MP_PLUS_X 356
#define MP_BTN_W 44
#define MP_CTL_Y 346
#define MP_CTL_H 40
#define MP_TRADE_Y 394
#define MP_TRADE_W 140
#define MP_TRADE_H 44
// the confirm card
#define MC_X 70
#define MC_Y 120
#define MC_W 326
#define MC_H 230

static MartPay martPayNow;
static bool martConfirm = false;
static uint64_t martMsgUntil = 0;
static char martMsgText[48];
static uint32_t martRepeatAt = 0;

static bool martClock() { return rtcEpoch() || pet.lastSeenEpoch; }
static uint32_t martDay() { return advNow() / 86400; }
static MartOffer martOfferNow(uint8_t slot) {
  MartOffer all[MART_OFFERS];
  martOffers(martDay(), all);
  return all[slot < MART_OFFERS ? slot : 0];
}
static void martSay(const char *s, uint32_t ms = 2000) {
  snprintf(martMsgText, sizeof(martMsgText), "%s", s);
  martMsgUntil = deadlineIn(ms);
  lastRender = 0;
}
static const char *martRewardName(const MartOffer &o, char *buf, size_t n) {
  if (o.kind == MO_FURN) return furnName(o.what, buf, n);
  snprintf(buf, n, "%s", itemEntry((ItemKey)o.what).name);
  return buf;
}
// The items that can go on the counter for this offer, in bag order.
static uint8_t martList(const MartOffer &o, ItemKey *out) {
  uint8_t n = 0;
  for (ItemKey k = 1; k < ITEM_COUNT; k++)
    if (martSpendable(k, o) && (martSpendCap(k, o, martPayNow.useKey) || martPayNow.n[k])) out[n++] = k;
  return n;
}
uint8_t martPages() {
  if (martSlot < 0) return 1;
  ItemKey l[ITEM_COUNT];
  const uint8_t n = martList(martOfferNow((uint8_t)martSlot), l);
  return n ? (uint8_t)((n + MP_ROWS - 1) / MP_ROWS) : 1;
}

// ---- drawing
static void martAwning() {
  const int n = 13, sw = MT_AWN_W / n;
  const uint16_t blue = C565(70, 120, 206), white = C565(250, 250, 246);
  for (int i = 0; i < n; i++) {
    const uint16_t c = (i & 1) ? white : blue;
    const int x = MT_AWN_X + i * sw;
    gfx->fillRect(x, MT_AWN_Y, sw, 14, c);
    gfx->fillCircle(x + sw / 2, MT_AWN_Y + 14, sw / 2, c);   // the scalloped edge
    gfx->drawCircle(x + sw / 2, MT_AWN_Y + 14, sw / 2, UI_INK);
  }
  gfx->fillRect(MT_AWN_X, MT_AWN_Y, n * sw, 14, blue);
  for (int i = 1; i < n; i += 2) gfx->fillRect(MT_AWN_X + i * sw, MT_AWN_Y, sw, 14, white);
  gfx->drawRect(MT_AWN_X, MT_AWN_Y, n * sw, 15, UI_INK);
}
static void martShelf() {
  const uint16_t wood = C565(176, 116, 70), dark = C565(120, 74, 44);
  const ItemKey top[3] = { IT_POTION, IT_POKEBALL, IT_ORANBERRY };
  const ItemKey low[3] = { IT_GREATBALL, IT_SUPERPOTION, IT_SOAP };
  for (int s = 0; s < 2; s++) {
    const int y = 132 + s * 30;
    for (int i = 0; i < 3; i++) drawItemIcon(s ? low[i] : top[i], 104 + i * 26, y - 13, 1);
    gfx->fillRect(86, y, 84, 5, wood);
    gfx->drawRect(86, y, 84, 5, dark);
  }
}
static void martClerk(int x0, int y0, int s) {
  for (int y = 0; y < MART_CLERK_H; y++)
    for (int x = 0; x < MART_CLERK_W; x++) {
      const uint8_t b = MART_CLERK_PX[(y * MART_CLERK_W + x) >> 1];
      const uint8_t v = (x & 1) ? (b & 15) : (b >> 4);
      if (v) gfx->fillRect(x0 + x * s, y0 + y * s, s, s, MART_CLERK_PAL[v]);
    }
}
static void martCounter() {
  const uint16_t top = C565(214, 160, 104), front = C565(176, 116, 70), dark = C565(120, 74, 44);
  gfx->fillRect(MT_CARD_X + 8, MT_COUNTER_Y, MT_CARD_W - 16, 6, top);
  gfx->fillRect(MT_CARD_X + 8, MT_COUNTER_Y + 6, MT_CARD_W - 16, 10, front);
  gfx->drawRect(MT_CARD_X + 8, MT_COUNTER_Y, MT_CARD_W - 16, 16, dark);
  gfx->drawFastHLine(MT_CARD_X + 9, MT_COUNTER_Y + 6, MT_CARD_W - 18, dark);
}
static void martBubble(const char *s) {
  const int x = 290, y = 102, w = 104, h = 58;
  advCard(x, y, w, h, UI_WHITE, UI_INK);
  gfx->fillTriangle(x + 2, y + 34, x - 12, y + 44, x + 2, y + 44, UI_WHITE);
  gfx->drawLine(x, y + 34, x - 12, y + 44, UI_INK);
  gfx->drawLine(x - 12, y + 44, x, y + 44, UI_INK);
  // in up to three lines, broken at the spaces nearest even thirds
  char t[48];
  snprintf(t, sizeof(t), "%s", s);
  const int len = (int)strlen(t);
  const int lines = len > 26 ? 3 : len > 11 ? 2 : 1;
  int cut[3] = { 0 }, at = 0;
  for (int l = 1; l < lines; l++) {
    const int want = len * l / lines;
    int best = -1;
    for (int i = at; i < len; i++)
      if (t[i] == ' ' && (best < 0 || abs(i - want) < abs(best - want))) best = i;
    if (best < 0) break;
    t[best] = 0;
    cut[l] = best + 1;
    at = best + 1;
  }
  const int lh = 16, top = y + (h - lines * lh) / 2;
  for (int l = 0; l < lines; l++)
    uiDrawTextCenter(x + w / 2, top + l * lh, lh, w - 10, UIT_MICRO, UIT_MICRO, t + cut[l], UI_INK);
}
static void martToast() {
  if (!deadlinePending(martMsgUntil)) return;
  const int w = 320;
  advCard(CX - w / 2, MT_COUNTER_Y - 2, w, 30, UI_INK, UI_INK);
  uiDrawTextCenter(CX, MT_COUNTER_Y - 2, 30, w - 20, UIT_SMALL, UIT_MICRO, martMsgText, UI_WHITE);
}
static void martOfferCard(uint8_t i, const MartOffer &o) {
  const int y = MT_CARD_Y + i * MT_CARD_STEP;
  const bool sold = martSold(martDay(), i);
  advCard(MT_CARD_X, y, MT_CARD_W, MT_CARD_H, sold ? UI_TRACK : UI_WHITE, UI_INK);
  if (o.kind == MO_FURN) roomThumb(o.what, MT_CARD_X + 6, y + 3, 40);
  else drawItemIcon((ItemKey)o.what, MT_CARD_X + 26, y + MT_CARD_H / 2, 1);
  char name[32], line[48];
  martRewardName(o, name, sizeof(name));
  const uint16_t ink = sold ? UI_INK_SOFT : UI_INK;
  uiDrawTextLeft(MT_CARD_X + 54, y + 4, 18, 200, UIT_SMALL, UIT_MICRO, name, ink);
  if (o.key) {
    char any[24];
    snprintf(any, sizeof(any), T(S_MART_ANY_FMT), (unsigned)martPrice(o, true));
    snprintf(line, sizeof(line), "%s %s", any, itemEntry(o.key).name);
  } else {
    snprintf(line, sizeof(line), T(S_MART_ANY_FMT), (unsigned)martPrice(o, false));
  }
  uiDrawTextLeft(MT_CARD_X + 54, y + 24, 16, 206, UIT_MICRO, UIT_MICRO, line, UI_INK_SOFT);
  if (sold) {
    uiDrawTextCenter(MT_CARD_X + MT_CARD_W - 40, y, MT_CARD_H, 72, UIT_SMALL, UIT_MICRO, T(S_MART_SOLD), UI_INK);
  } else if (o.key) {
    snprintf(line, sizeof(line), T(S_MART_OR_FMT), (unsigned)martPrice(o, false));
    uiDrawTextCenter(MT_CARD_X + MT_CARD_W - 40, y, MT_CARD_H, 74, UIT_MICRO, UIT_MICRO, line, UI_INK_SOFT);
  }
}
static void renderMartPay();
void renderMart() {
  if (martSlot >= 0) { renderMartPay(); return; }
  gfx->fillScreen(RGB565_BLACK);
  gfx->fillCircle(CX, CY, 231, UI_BG_DAY);
  drawTitlePill(T(S_MART_TITLE));
  martAwning();
  martShelf();
  martClerk(CX - MART_CLERK_W, MT_CLERK_Y, 2);
  martCounter();
  if (!martClock()) {
    advCard(MT_CARD_X, MT_CARD_Y + 20, MT_CARD_W, 70, UI_WHITE, UI_INK);
    uiDrawTextCenter(CX, MT_CARD_Y + 30, 50, MT_CARD_W - 24, UIT_SMALL, UIT_TINY, T(S_MART_NOCLOCK), UI_INK);
  } else {
    martBubble(T(S_MART_HELLO));
    MartOffer all[MART_OFFERS];
    martOffers(martDay(), all);
    for (uint8_t i = 0; i < MART_OFFERS; i++) martOfferCard(i, all[i]);
  }
  martToast();
  uiDrawBackPill(MT_BACK_Y);
  uiChrome();
  gfx->flush();
}

static void martButton(int x, int y, int w, int h, const char *t, bool on, bool hot) {
  advCard(x, y, w, h, hot && on ? UI_ACCENT : on ? UI_WHITE : UI_TRACK, on ? UI_INK : UI_INK_SOFT);
  uiDrawTextCenter(x + w / 2, y, h, w - 8, UIT_SMALL, UIT_MICRO, t, hot && on ? UI_WHITE : on ? UI_INK : UI_INK_SOFT);
}
static void renderMartConfirm(const MartOffer &o) {
  char name[32], b[48];
  martRewardName(o, name, sizeof(name));
  advCard(MC_X, MC_Y, MC_W, MC_H, UI_WHITE, UI_INK);
  snprintf(b, sizeof(b), T(S_MART_CONFIRM_FMT), name);
  uiDrawTextCenter(CX, MC_Y + 8, 26, MC_W - 24, UIT_SMALL, UIT_MICRO, b, UI_INK);
  // what goes: the key, then the biggest amounts, as many lines as fit
  int y = MC_Y + 40, lines = 0;
  if (martPayNow.useKey) {
    snprintf(b, sizeof(b), "-1 %s", itemEntry(o.key).name);
    uiDrawTextCenter(CX, y, 18, MC_W - 30, UIT_MICRO, UIT_MICRO, b, UI_INK);
    y += 20; lines++;
  }
  uint8_t left[ITEM_COUNT];
  memcpy(left, martPayNow.n, sizeof(left));
  int more = 0;
  for (;;) {
    ItemKey best = ITEM_NONE;
    for (ItemKey k = 1; k < ITEM_COUNT; k++) if (left[k] && (!best || left[k] > left[best])) best = k;
    if (!best) break;
    if (lines < 5) {
      snprintf(b, sizeof(b), "-%u %s", (unsigned)left[best], itemEntry(best).name);
      uiDrawTextCenter(CX, y, 18, MC_W - 30, UIT_MICRO, UIT_MICRO, b, UI_INK);
      y += 20; lines++;
    } else more += left[best];
    left[best] = 0;
  }
  if (more) {
    snprintf(b, sizeof(b), "-%u ...", (unsigned)more);
    uiDrawTextCenter(CX, y, 18, MC_W - 30, UIT_MICRO, UIT_MICRO, b, UI_INK_SOFT);
  }
  martButton(MC_X + 30, MC_Y + MC_H - 54, 120, 44, T(S_YES), true, true);
  martButton(MC_X + MC_W - 150, MC_Y + MC_H - 54, 120, 44, T(S_NO), true, false);
}
static void renderMartPay() {
  const MartOffer o = martOfferNow((uint8_t)martSlot);
  gfx->fillScreen(RGB565_BLACK);
  gfx->fillCircle(CX, CY, 231, UI_BG_DAY);
  char name[32], b[56];
  drawTitlePill(martRewardName(o, name, sizeof(name)));
  // the key: a switch, half price
  if (o.key) {
    const bool have = bag.count(o.key) > 0;
    advCard(78, MP_KEY_Y, 310, 38, martPayNow.useKey ? C565(220, 240, 214) : UI_WHITE, UI_INK);
    gfx->drawRect(88, MP_KEY_Y + 9, 20, 20, have ? UI_INK : UI_INK_SOFT);
    if (martPayNow.useKey) {
      gfx->drawLine(91, MP_KEY_Y + 19, 96, MP_KEY_Y + 24, UI_INK);
      gfx->drawLine(96, MP_KEY_Y + 24, 105, MP_KEY_Y + 12, UI_INK);
      gfx->drawLine(91, MP_KEY_Y + 20, 96, MP_KEY_Y + 25, UI_INK);
      gfx->drawLine(96, MP_KEY_Y + 25, 105, MP_KEY_Y + 13, UI_INK);
    }
    drawItemIcon(o.key, 130, MP_KEY_Y + 19, 1);
    snprintf(b, sizeof(b), T(have ? S_MART_KEY_FMT : S_MART_NO_KEY_FMT), itemEntry(o.key).name);
    uiDrawTextLeft(150, MP_KEY_Y, 38, 230, UIT_MICRO, UIT_MICRO, b, have ? UI_INK : UI_INK_SOFT);
  }
  const unsigned price = martPrice(o, martPayNow.useKey), paid = martPaid(martPayNow);
  snprintf(b, sizeof(b), T(S_MART_PAYING_FMT), paid, price);
  uiDrawTextCenter(CX, MP_SUM_Y, 24, 300, UIT_SMALL, UIT_MICRO, b, paid == price ? C565(40, 150, 70) : UI_INK);
  ItemKey l[ITEM_COUNT];
  const uint8_t n = martList(o, l);
  if (!n) uiDrawTextCenter(CX, MP_ROW_Y + 60, 30, 300, UIT_SMALL, UIT_MICRO, T(S_MART_NOTHING), UI_INK_SOFT);
  for (uint8_t r = 0; r < MP_ROWS; r++) {
    const int i = martPage * MP_ROWS + r;
    if (i >= n) break;
    const ItemKey k = l[i];
    const int y = MP_ROW_Y + r * MP_ROW_STEP;
    const uint8_t cap = martSpendCap(k, o, martPayNow.useKey), on = martPayNow.n[k];
    advCard(MT_CARD_X, y, MT_CARD_W, MP_ROW_H, on ? C565(220, 240, 214) : UI_WHITE, UI_INK);
    drawItemIcon(k, MT_CARD_X + 22, y + MP_ROW_H / 2, 1);
    uiDrawTextLeft(MT_CARD_X + 44, y + 2, 20, 160, UIT_SMALL, UIT_MICRO, itemEntry(k).name, UI_INK);
    snprintf(b, sizeof(b), T(S_MART_OF_FMT), (unsigned)bag.count(k));
    uiDrawTextLeft(MT_CARD_X + 44, y + 22, 16, 120, UIT_MICRO, UIT_MICRO, b, UI_INK_SOFT);
    martButton(MP_MINUS_X, y + 1, MP_BTN_W, MP_ROW_H - 2, "-", on > 0, false);
    snprintf(b, sizeof(b), "%u", (unsigned)on);
    uiDrawTextCenter((MP_MINUS_X + MP_BTN_W + MP_PLUS_X) / 2, y, MP_ROW_H, 40, UIT_SMALL, UIT_MICRO, b, UI_INK);
    martButton(MP_PLUS_X, y + 1, MP_BTN_W, MP_ROW_H - 2, "+", on < cap && paid < price, false);
  }
  const uint8_t pages = martPages();
  martButton(86, MP_CTL_Y, 46, MP_CTL_H, "<", martPage > 0, false);
  martButton(138, MP_CTL_Y, 92, MP_CTL_H, T(S_MART_AUTO), true, false);
  martButton(236, MP_CTL_Y, 92, MP_CTL_H, T(S_MART_CLEAR), paid > 0, false);
  martButton(334, MP_CTL_Y, 46, MP_CTL_H, ">", martPage + 1 < pages, false);
  martButton(CX - MP_TRADE_W / 2, MP_TRADE_Y, MP_TRADE_W, MP_TRADE_H, T(S_MART_TRADE), paid == price, true);
  if (martConfirm) renderMartConfirm(o);
  martToast();
  uiChrome();
  gfx->flush();
}

// ---- taps
static bool inBox(int16_t x, int16_t y, int bx, int by, int bw, int bh) {
  return x >= bx - 4 && x < bx + bw + 4 && y >= by - 3 && y < by + bh + 3;
}
static void martOpenPay(uint8_t slot) {
  const MartOffer o = martOfferNow(slot);
  martSlot = (int8_t)slot;
  martPage = 0;
  martConfirm = false;
  martPayClear(martPayNow, o.key && bag.count(o.key) > 0);
  martAutoFill(o, martPayNow);
}
// A row's - or + at (x, y): true if it was one (and it changed something).
static bool martStepAt(int16_t x, int16_t y) {
  if (martSlot < 0 || martConfirm) return false;
  const MartOffer o = martOfferNow((uint8_t)martSlot);
  ItemKey l[ITEM_COUNT];
  const uint8_t n = martList(o, l);
  for (uint8_t r = 0; r < MP_ROWS; r++) {
    const int i = martPage * MP_ROWS + r;
    if (i >= n) break;
    const int ry = MP_ROW_Y + r * MP_ROW_STEP;
    const ItemKey k = l[i];
    if (inBox(x, y, MP_MINUS_X, ry, MP_BTN_W, MP_ROW_H)) {
      if (!martPayNow.n[k]) return false;
      martPayNow.n[k]--;
      return true;
    }
    if (inBox(x, y, MP_PLUS_X, ry, MP_BTN_W, MP_ROW_H)) {
      if (martPayNow.n[k] >= martSpendCap(k, o, martPayNow.useKey) ||
          martPaid(martPayNow) >= martPrice(o, martPayNow.useKey)) return false;
      martPayNow.n[k]++;
      return true;
    }
  }
  return false;
}
// Called while a finger stays down: a held - or + keeps going.
bool martHoldStep(int16_t x, int16_t y) {
  if (!martOpen || martSlot < 0 || martConfirm) return false;
  if (martRepeatAt && (int32_t)(millis() - martRepeatAt) < 0) return true;
  martRepeatAt = millis() + 90;
  if (!martStepAt(x, y)) return false;
  sfxPlay(SFX_TAP);
  lastRender = 0;
  return true;
}
static StrId martWhy(uint8_t r) {
  return r == MR_SOLD ? S_MART_SOLD : r == MR_FULL ? S_MART_FULL : S_MART_SHORT;
}
static void martPayTap(int16_t x, int16_t y) {
  const MartOffer o = martOfferNow((uint8_t)martSlot);
  if (martConfirm) {
    if (inBox(x, y, MC_X + 30, MC_Y + MC_H - 54, 120, 44)) {
      martConfirm = false;
      const uint8_t r = martTrade(martDay(), (uint8_t)martSlot, martPayNow);
      if (r == MR_OK) {
        martSlot = -1;
        martSay(T(S_MART_THANKS), 2600);
        sfxPlay(SFX_MEDAL);
      } else {
        martSay(T(martWhy(r)));
        sfxPlay(SFX_DENY);
      }
    } else if (inBox(x, y, MC_X + MC_W - 150, MC_Y + MC_H - 54, 120, 44) || y < MC_Y || y > MC_Y + MC_H) {
      martConfirm = false;
      sfxPlay(SFX_TAP);
    }
    lastRender = 0;
    return;
  }
  martRepeatAt = 0;
  if (martStepAt(x, y)) { sfxPlay(SFX_TAP); lastRender = 0; return; }
  if (o.key && inBox(x, y, 78, MP_KEY_Y, 310, 38)) {
    if (!bag.count(o.key)) {
      char b[48];
      snprintf(b, sizeof(b), T(S_MART_NO_KEY_FMT), itemEntry(o.key).name);
      martSay(b);
      sfxPlay(SFX_DENY);
      return;
    }
    martPayNow.useKey = !martPayNow.useKey;
    martAutoFill(o, martPayNow);   // a new price: counted again from the top
    martPage = 0;
    sfxPlay(SFX_TAP);
    lastRender = 0;
    return;
  }
  const uint8_t pages = martPages();
  if (inBox(x, y, 86, MP_CTL_Y, 46, MP_CTL_H)) { if (martPage) { martPage--; sfxPlay(SFX_TAP); } }
  else if (inBox(x, y, 334, MP_CTL_Y, 46, MP_CTL_H)) { if (martPage + 1 < pages) { martPage++; sfxPlay(SFX_TAP); } }
  else if (inBox(x, y, 138, MP_CTL_Y, 92, MP_CTL_H)) { martAutoFill(o, martPayNow); sfxPlay(SFX_TAP); }
  else if (inBox(x, y, 236, MP_CTL_Y, 92, MP_CTL_H)) { martPayClear(martPayNow, martPayNow.useKey); sfxPlay(SFX_TAP); }
  else if (inBox(x, y, CX - MP_TRADE_W / 2, MP_TRADE_Y, MP_TRADE_W, MP_TRADE_H)) {
    const uint8_t r = martCheck(martDay(), (uint8_t)martSlot, o, martPayNow);
    if (r == MR_OK) { martConfirm = true; sfxPlay(SFX_TAP); }
    else { martSay(T(martWhy(r))); sfxPlay(SFX_DENY); }
  }
  lastRender = 0;
}
void martTap(int16_t x, int16_t y) {
  if (martSlot >= 0) { martPayTap(x, y); return; }
  if (y >= MT_BACK_Y - 2) { uiTileGo(TILE_PET); return; }
  if (!martClock()) return;
  for (uint8_t i = 0; i < MART_OFFERS; i++) {
    if (!inBox(x, y, MT_CARD_X, MT_CARD_Y + i * MT_CARD_STEP, MT_CARD_W, MT_CARD_H)) continue;
    if (martSold(martDay(), i)) { martSay(T(S_MART_SOLD)); sfxPlay(SFX_DENY); return; }
    martOpenPay(i);
    sfxPlay(SFX_TAP);
    lastRender = 0;
    return;
  }
}
// Down: the confirm, then the payment, then home.
void martBack() {
  if (martConfirm) martConfirm = false;
  else if (martSlot >= 0) martSlot = -1;
  else { uiTileGo(TILE_PET); return; }
  sfxPlay(SFX_TAP);
  lastRender = 0;
}

// ===========================================================================
// Fork: the trainer's room (room.h). Its own stop, right of the pet: the room
// fills the round screen like the home screen's scene, drawn at 2x on a
// ROOM_ART canvas, and the creature you look after lives in it with up to two
// of the party: they walk about, sit on the chairs and cushions, and sleep in
// the bed (or the tent) at night. A tap on one of them is a little pose, and
// a party member says who it is; HOLDING the room starts decorating: a tap on
// a bare tile opens the picker, a tap on a piece selects it, and with one
// selected a tap elsewhere moves it there. FRIENDS (who stays: pinned, or a
// daily draw) or PUT AWAY, and DONE, float along the bottom while decorating.
// The picker also lists what you have not won yet, greyed: a tap says how.
#define RM_BTN_Y 386
#define RM_BTN_H 44
#define RM_BACK_Y 406
#define RM_B2_W 112
#define RM_B2_GAP 12
#define RM_B1_W 150
// the picker
#define RP_ROW_Y 86                     // < category >
#define RP_GRID_X 118
#define RP_GRID_Y 138
#define RP_CELL 74
#define RP_GAP 4
#define RP_BOT_Y 372                    // < page  CLOSE  page >
#define RP_PER 9
// the friends sheet: a row a party member
#define RF_HINT_Y 80
#define RF_ROW_Y 100
#define RF_ROW_H 41
#define RF_ROW_STEP 45
#define RF_X 80
#define RF_W 306
#define RM_TOAST_Y 62
#define RM_TOAST_H 30

bool roomEdit = false;
bool roomPick = false;
bool roomFriends = false;               // the friends sheet, over the room while decorating
int8_t roomSel = -1;                    // the selected piece, while decorating
uint8_t roomPickCat = FC_DESK, roomPickPage = 0;
int8_t roomPickTx = 4, roomPickTy = 3;  // the tile the picker was opened from
bool roomPickStack = false;             // fork (2026-12-28): opened from a free spot on a desk or table: only what can stand on it
char roomMsg[56];            // not static: the emulator's presets set it
uint64_t roomMsgUntil = 0;
static bool roomGrey = false;           // draw greyed: a piece not won yet
// the newest win, for the banner on the main screen
static uint64_t roomNewUntil = 0;
static uint16_t roomNewKind = FURN_NONE;
static uint8_t roomNewN = 0;

// The banner's second line: the piece, or how many came at once.
void roomBannerText(char *out, size_t n) {
  if (roomNewN > 1) snprintf(out, n, T(S_ROOM_NEW_N_FMT), (unsigned)roomNewN);
  else furnName(roomNewKind, out, n);
}

static void roomSay(const char *s, uint32_t ms = 1800) {
  snprintf(roomMsg, sizeof(roomMsg), "%s", s);
  roomMsgUntil = deadlineIn(ms);
}

static void roomSelect(int i) {
  char name[32];
  roomSel = (int8_t)i;
  if (i >= 0 && i < room().n) {
    furnName(room().item[i].kind, name, sizeof(name));
    if (furnSurface(room().item[i].kind) && roomFreeSpots(i)) {   // fork: say there is room on top
      char b[56];
      snprintf(b, sizeof(b), T(S_ROOM_STACK_FMT), name);
      roomSay(b, 2400);
    } else roomSay(name);
  }
}

// Called from loop(): pays what has been earned since, and raises the banner.
void roomRewardTick() {
  uint16_t last = FURN_NONE;
  uint8_t n = roomCheckRewards(&last);
  int16_t dollDex = 0;
  const uint16_t dolls = pet.takeDollNews(&dollDex);   // fork: a farewell's dolls
  if (dolls) {
    if (!n) last = (uint16_t)(FURN_DOLL | dollDex);
    n = (uint8_t)(n + dolls > 255 ? 255 : n + dolls);
  }
  if (!n) return;
  roomNewKind = last;
  roomNewN = n;
  roomNewUntil = deadlineIn(4000);
  sfxPlay(SFX_MEDAL);
}
bool roomBannerUp() { return deadlinePending(roomNewUntil); }

// fork (2026-12-28): a 60-day care streak pays a COMFORT BELL (pet.bellOwed). Into the bag when it
// has room for one; if it has not, it stays owed and this tries again, so a full bag never loses it.
// Saved at once after the hand-over: a second boot must not pay the same bell twice.
void bellTick() {
  if (!pet.bellOwed || pet.isEgg()) return;
  if (!bag.add(IT_COMFORTBELL)) return;
  pet.bellOwed--;
  pet.bellGotUntil = deadlineIn(4500);
  pet.saveNow();
  sfxPlay(SFX_MEDAL);
}

// ---------- drawing ----------
static RoomDst roomDst(uint16_t *p, int w, int h, int s, int ox = 0, int oy = 0) {
  return { p, w, h, s, ox, oy, 0, 0, w, h };
}
static inline void dstPut(const RoomDst &d, int x, int y, uint16_t c) {
  const int sx = d.ox + x * d.s, sy = d.oy + y * d.s;
  for (int j = 0; j < d.s; j++) {
    const int yy = sy + j;
    if (yy < d.cy0 || yy >= d.cy1) continue;
    uint16_t *row = d.p + (size_t)yy * d.w;
    for (int i = 0; i < d.s; i++) {
      const int xx = sx + i;
      if (xx >= d.cx0 && xx < d.cx1) row[xx] = c;
    }
  }
}
static inline uint16_t darken565(uint16_t c, int k) {   // k of 256
  const int r = ((c >> 11) & 31) * k >> 8, g = ((c >> 5) & 63) * k >> 8, b = (c & 31) * k >> 8;
  return (uint16_t)((r << 11) | (g << 5) | b);
}
static void dstDarken(const RoomDst &d, int x, int y, int w, int h, int k) {
  for (int yy = y; yy < y + h; yy++)
    for (int xx = x; xx < x + w; xx++)
      for (int j = 0; j < d.s; j++)
        for (int i = 0; i < d.s; i++) {
          const int sx = d.ox + xx * d.s + i, sy = d.oy + yy * d.s + j;
          if (sx < d.cx0 || sx >= d.cx1 || sy < d.cy0 || sy >= d.cy1) continue;
          uint16_t &c = d.p[(size_t)sy * d.w + sx];
          c = darken565(c, k);
        }
}

static void furnGreyPal(uint16_t pal[16]) {
  if (roomGrey)   // not won yet: its own shading in grey, washed out, so a pattern still reads
    for (int i = 1; i < 16; i++) {
      const uint16_t c = pal[i];
      const int r = (c >> 11) << 3, g = ((c >> 5) & 63) << 2, b = (c & 31) << 3;
      const int y = (r * 77 + g * 150 + b * 29) >> 8, v = 96 + y * 100 / 255;
      pal[i] = C565(v, v, v + 4);
    }
}
static void furnPalette(const FurnShape &sh, uint8_t colour, uint16_t pal[16]) {
  pal[0] = 0;
  for (int i = 0; i < 5; i++) pal[1 + i] = FURN_COLOUR[colour < FURN_COLOURS ? colour : 0].ramp[i];
  for (int i = 0; i < 10; i++) pal[6 + i] = sh.fixed[i];
  if ((sh.flags & FURN_SKY) && gNight) { pal[6] = FURN_SKY_NIGHT0; pal[7] = FURN_SKY_NIGHT1; }
  furnGreyPal(pal);
}
static inline uint8_t furnPixel(const FurnShape &sh, int x, int y) {
  const uint8_t *base = sh.decor < ROOM_DECOR_MAX ? gDecorArt[sh.decor] : nullptr;
  if (!base) return 0;   // fork: no art on the card (or its theme's file is not on it), nothing to draw
  const uint8_t *a = base + sh.art + (size_t)y * ((sh.aw + 1) / 2) + x / 2;
  return (x & 1) ? (*a & 15) : (*a >> 4);
}
static void blitShape(const RoomDst &d, const FurnShape &sh, const uint16_t *pal, int x, int y) {
  for (int r = 0; r < sh.ah; r++)
    for (int c = 0; c < sh.aw; c++) {
      const uint8_t v = furnPixel(sh, c, r);
      if (v) dstPut(d, x + c, y + r, pal[v]);
    }
}
// fork: a piece's picture (FurnPic, roomart.h): the card's pack picture for it or ours.
static FurnPic furnPic(uint16_t kind) {
  FurnPic p;
  p.sh = &FURN_SHAPE[FURN_ENTRY[kind].shape];
  p.sk = roomSkin(kind);
  if (p.sk) { p.w = p.sk->w; p.h = p.sk->h; p.ox = p.sk->dx; p.oy = p.sk->dy; }
  else { p.w = p.sh->aw; p.h = p.sh->ah; p.ox = 0; p.oy = 0; }
  return p;
}
static inline uint8_t picPixel(const FurnPic &p, int x, int y) {
  if (x < 0 || y < 0 || x >= p.w || y >= p.h) return 0;
  if (!p.sk) return furnPixel(*p.sh, x, y);
  const uint8_t *a = p.sk->px + (size_t)y * ((p.w + 1) / 2) + x / 2;
  return (x & 1) ? (*a & 15) : (*a >> 4);
}
static void picPalette(const FurnPic &p, uint8_t colour, uint16_t pal[16]) {
  if (!p.sk) { furnPalette(*p.sh, colour, pal); return; }
  for (int i = 0; i < 16; i++) pal[i] = p.sk->pal[i];
  if (gNight && p.sk->sky)   // a window's glass, gone dark: towards the night sky
    for (int i = 1; i < 16; i++)
      if ((p.sk->sky >> i) & 1) {
        const uint16_t c = pal[i], n = FURN_SKY_NIGHT0;
        const int r = (((c >> 11) & 31) + 3 * ((n >> 11) & 31)) / 4;
        const int g = (((c >> 5) & 63) + 3 * ((n >> 5) & 63)) / 4;
        const int b = ((c & 31) + 3 * (n & 31)) / 4;
        pal[i] = (uint16_t)((r << 11) | (g << 5) | b);
      }
  furnGreyPal(pal);
}
// the picture with its own top-left at (x, y)
static void blitPic(const RoomDst &d, const FurnPic &p, const uint16_t *pal, int x, int y) {
  for (int r = 0; r < p.h; r++)
    for (int c = 0; c < p.w; c++) {
      const uint8_t v = picPixel(p, c, r);
      if (v) dstPut(d, x + c, y + r, pal[v]);
    }
}

// A tile pattern (wallpaper, trim, floor) over [x0, x1) x [y0, y1), lined up
// with the room's columns so it does not slide when the room scrolls.
// (ox, oy: where in the picture the first pixel is taken from; a thumbnail of a whole composed
// wall or floor shows the middle of it, not its corner)
static void tileShape(const RoomDst &d, uint16_t entry, int x0, int y0, int x1, int y1, int ox = 0, int oy = 0) {
  const FurnEntry &e = FURN_ENTRY[entry];
  const FurnPic p = furnPic(entry);
  uint16_t pal[16];
  picPalette(p, e.colour, pal);
  for (int y = y0; y < y1; y++) {
    const int ty = ((y - y0 + oy) % p.h + p.h) % p.h;
    for (int x = x0; x < x1; x++) {
      const int tx = ((x - ROOM_X0 + ox) % p.w + p.w) % p.w;
      const uint8_t v = picPixel(p, tx, ty);
      if (v) dstPut(d, x, y, pal[v]);
    }
  }
}

// A doll's thumbnail, trimmed to what is drawn: false if there is none.
static bool dollArt(int16_t dex, DollArt *a) {
  const uint8_t *b = thumbs.get(dex);
  if (!b) return false;
  const int w = b[0], h = b[1], n = b[2];
  a->pal = b + 3; a->idx = a->pal + n * 2; a->w = w;
  a->x0 = w; a->y0 = h; a->x1 = -1; a->y1 = -1;
  for (int r = 0; r < h; r++)
    for (int c = 0; c < w; c++)
      if (indexedKey(a->idx[r * w + c], false) >= 0) {
        if (c < a->x0) a->x0 = c;
        if (c > a->x1) a->x1 = c;
        if (r < a->y0) a->y0 = r;
        if (r > a->y1) a->y1 = r;
      }
  return a->x1 >= 0;
}
// A doll on its stand, the stand's foot on `bottom`, centred in the tile at x.
static void drawDoll(const RoomDst &d, int16_t dex, int x, int bottom) {
  uint16_t pal[16];
  const FurnShape &st = FURN_SHAPE[FS_DOLL_STAND];
  furnPalette(st, 13 /* CREAM */, pal);
  blitShape(d, st, pal, x + (FURN_TILE - st.aw) / 2, bottom - st.ah);
  DollArt a;
  if (!dollArt(dex, &a)) return;
  const int dw = a.x1 - a.x0 + 1, dh = a.y1 - a.y0 + 1;
  const int ox = x + (FURN_TILE - dw) / 2 - a.x0, oy = bottom - 4 - dh - a.y0;   // the feet on the stand's middle
  for (int r = a.y0; r <= a.y1; r++)
    for (int c = a.x0; c <= a.x1; c++) {
      const int k = indexedKey(a.idx[r * a.w + c], false);
      if (k >= 0) dstPut(d, ox + c, oy + r, (uint16_t)(a.pal[k * 2] | (a.pal[k * 2 + 1] << 8)));
    }
}

// The piece under a small thing, if it stands on a surface.
static int roomUnder(int i) {
  const RoomItem &it = room().item[i];
  if (furnLayer(it.kind) != FL_SMALL) return -1;
  for (int j = 0; j < room().n; j++) {
    const RoomItem &s = room().item[j];
    if (j != i && furnSurface(s.kind) && furnDecorOn(s.kind) && it.x >= s.x && it.x < s.x + furnW(s.kind) && it.y >= s.y && it.y < s.y + furnH(s.kind))
      return j;
  }
  return -1;
}

// Piece i's drawn box on the art canvas.
static void roomBox(int i, int *x, int *y, int *w, int *h) {
  const RoomItem &it = room().item[i];
  *x = roomTileX(it.x);
  if (furnIsDoll(it.kind)) {
    DollArt a;
    *w = FURN_TILE;
    *h = dollArt(furnDollDex(it.kind), &a) ? a.y1 - a.y0 + 1 + 4 : FURN_TILE;
  }
  else { const FurnShape &sh = FURN_SHAPE[FURN_ENTRY[it.kind].shape]; *w = sh.aw; *h = sh.ah; }
  if (furnLayer(it.kind) == FL_WALL) {   // fork: or lower, hung on the trim
    *y = ROOM_FLOOR_Y - FURN_TRIM_H - FURN_WALL_H + (it.y == ROOM_TRIM_ROW ? furnTrimDy(it.kind) : 0);
    return;
  }
  int bottom = roomTileY(it.y) + furnH(it.kind) * FURN_TILE;
  const int u = roomUnder(i);
  if (u >= 0) bottom -= furnLift(room().item[u].kind);
  *y = bottom - *h;
}

static void drawPiece(const RoomDst &d, int i) {
  const RoomItem &it = room().item[i];
  int x, y, w, h;
  roomBox(i, &x, &y, &w, &h);
  if (furnIsDoll(it.kind)) { drawDoll(d, furnDollDex(it.kind), x, y + h); return; }
  if (!furnDecorOn(it.kind)) {   // fork: its theme's file is not on the card: still kept, still in its place
    if (roomEdit || roomVisiting()) dstDarken(d, x, y, w, h, 200);   // a shadow where it stands, so a gap in the room is understood
    return;
  }
  const FurnEntry &e = FURN_ENTRY[it.kind];
  const FurnShape &sh = FURN_SHAPE[e.shape];
  if ((sh.flags & FURN_SHADOW) && roomUnder(i) < 0)
    dstDarken(d, x + 2, y + h - 3, w - 4, 3, 212);
  uint16_t pal[16];
  const FurnPic p = furnPic(it.kind);
  picPalette(p, e.colour, pal);
  blitPic(d, p, pal, x + p.ox, y + p.oy);
  if (sh.flags & FURN_BADGES) {   // the player's best region's gym badges
    uint8_t best = 0, rg = 0;
    for (uint8_t r = 0; r < GYM_REGIONS; r++) {
      uint8_t k = 0;
      for (uint8_t g = 0; g < TRAINER_GYMS; g++) k += pet.hasBadge(r, g, false) || pet.hasBadge(r, g, true);
      if (k > best) { best = k; rg = r; }
    }
    static const uint16_t GEM[8] = { 0xF9E7, 0xFE40, 0x5EAA, 0x4C9F, 0xC2DF, 0xFC80, 0x7FFF, 0xFBB7 };
    for (uint8_t g = 0; g < 8 && g < TRAINER_GYMS; g++) {
      if (!(pet.hasBadge(rg, g, false) || pet.hasBadge(rg, g, true))) continue;
      const int bx = x + FURN_BADGE_X + (g % 4) * FURN_BADGE_DX, by = y + FURN_BADGE_Y + (g / 4) * FURN_BADGE_DY;
      for (int yy = 0; yy < 3; yy++) for (int xx = 0; xx < 3; xx++) dstPut(d, bx + xx, by + yy, GEM[g]);
      dstPut(d, bx, by, 0xFFFF);
    }
  }
}

// Back to front: a standing piece by where its foot is (its base's, for a thing
// on a surface, which comes right after it), left to right; key = (bottom * 4
// + sub) * 16 + x. Sub 0 a piece, 1 a thing on a surface, 2 a creature on the
// floor (its feet a little past its tile's front, so after that row's
// pieces), 3 a creature sitting or sleeping on a piece (right after it).
static int roomPieceKey(int i) {
  const int u = roomUnder(i);
  const RoomItem &base = room().item[u >= 0 ? u : i];
  return (roomTileY(base.y + furnH(base.kind)) * 4 + (u >= 0 ? 1 : 0)) * 16 + room().item[i].x;
}

// ---------- who lives here ----------
enum : uint8_t { RA_IDLE, RA_WALK, RA_GLIDE, RA_SIT, RA_SLEEP, RA_FLAIR, RA_OFF };
#define ROOM_ACTORS (1 + ROOM_GUESTS)
PmdMon roomPmd[ROOM_GUESTS];            // the party members' sprites
static uint8_t roomPmdShiny[ROOM_GUESTS];
static RoomActor roomActors[ROOM_ACTORS];
static uint8_t roomActorN = 0;
static bool roomActorsBuilt = false;
// fork: a friend's room, visited (room.h's roomVisitSet): its creatures are not ours, so they
// have sprites of their own, loaded only while the visit lasts. who is -2, pm 100 + n.
static PmdMon visitPmd[ROOM_ACTORS];
static int16_t gVisitDex[ROOM_ACTORS];
static uint8_t gVisitShiny[ROOM_ACTORS];
static uint8_t gVisitN = 0;
void roomVisitCastSet(uint8_t n, const int16_t *dex, const uint8_t *shiny) {
  gVisitN = n > ROOM_ACTORS ? ROOM_ACTORS : n;
  for (uint8_t i = 0; i < gVisitN; i++) { gVisitDex[i] = dex[i]; gVisitShiny[i] = shiny[i]; }
  roomActorsBuilt = false;   // the next sync rebuilds who is home
}
static uint32_t roomActorRev = 0;
static uint32_t roomClock = 0, roomClockMs = 0;   // the room's own clock: it stops while you are away

// Today, for the party's daily draw.
static uint32_t roomDay() { return pet.lastSeenEpoch / 86400; }
static inline bool roomDue(uint32_t t) { return (int32_t)(roomClock - t) >= 0; }
static float roomFootX(int tx) { return (float)(roomTileX(tx) + FURN_TILE / 2); }
static float roomFootY(int ty) { return (float)(roomTileY(ty) + FURN_TILE - 3); }
static bool roomActorOnFloor(const RoomActor &a) {
  return a.mode == RA_IDLE || a.mode == RA_WALK || a.mode == RA_FLAIR || (a.mode == RA_SLEEP && a.seat < 0);
}
static int roomActorKey(const RoomActor &a) {
  if (a.seat >= 0 && (a.mode == RA_GLIDE || a.mode == RA_SIT || a.mode == RA_SLEEP))
    return ((roomPieceKey(a.seat) / 64) * 4 + 3) * 16 + 15;
  return (((int)a.y + 4) * 4 + 2) * 16 + 15;
}

// The standing pieces (and, unless `actors` is false, the creatures), back to
// front. who[]: a piece's index, or -1 - n for creature n.
static int roomSceneOrder(int *who, int *key, bool actors) {
  int n = 0;
  for (int i = 0; i < room().n; i++) {
    const uint8_t l = furnLayer(room().item[i].kind);
    if (l != FL_FURN && l != FL_SMALL) continue;
    key[n] = roomPieceKey(i);
    who[n++] = i;
  }
  if (actors)
    for (int a = 0; a < roomActorN; a++) { key[n] = roomActorKey(roomActors[a]); who[n++] = -1 - a; }
  for (int a = 1; a < n; a++)
    for (int b = a; b > 0 && key[b - 1] > key[b]; b--) {
      int t = key[b]; key[b] = key[b - 1]; key[b - 1] = t;
      t = who[b]; who[b] = who[b - 1]; who[b - 1] = t;
    }
  return n;
}
static int roomDrawOrder(int *who, int *key) { return roomSceneOrder(who, key, false); }

// A tile something stands on (a rug is walked over).
static bool roomTileStanding(int x, int y) {
  for (int i = 0; i < room().n; i++) {
    const RoomItem &it = room().item[i];
    const uint8_t l = furnLayer(it.kind);
    if ((l == FL_FURN || l == FL_SMALL) && x >= it.x && x < it.x + furnW(it.kind) && y >= it.y && y < it.y + furnH(it.kind))
      return true;
  }
  return false;
}
// Free for creature `self` to stand on: floor, nothing standing on it, and no
// one else on it or on their way to it.
static bool roomTileOpen(int x, int y, int self) {
  if (y < 1 || !roomUsable(x, y) || roomTileStanding(x, y)) return false;
  for (int i = 0; i < roomActorN; i++) {
    if (i == self) continue;
    const RoomActor &o = roomActors[i];
    if ((roomActorOnFloor(o) || o.mode == RA_OFF) && o.tx == x && o.ty == y) return false;
    if (o.mode == RA_WALK && o.plen && o.path[o.plen - 1][0] == x && o.path[o.plen - 1][1] == y) return false;
  }
  return true;
}

// ---- seats: where the shapes say a creature sits or sleeps
static uint8_t roomSeatKind(int i) {
  if (i < 0 || i >= room().n || furnIsDoll(room().item[i].kind)) return 0;
  return FURN_SHAPE[FURN_ENTRY[room().item[i].kind].shape].seat;
}
static uint8_t roomSeatPlaces(int i) {
  return roomSeatKind(i) ? (FURN_SHAPE[FURN_ENTRY[room().item[i].kind].shape].sx2 ? 2 : 1) : 0;
}
static void roomSeatPoint(int i, int n, float *x, float *y) {
  int bx, by, bw, bh;
  roomBox(i, &bx, &by, &bw, &bh);
  const FurnShape &sh = FURN_SHAPE[FURN_ENTRY[room().item[i].kind].shape];
  const RoomSkin *sk = roomSkin(room().item[i].kind);   // fork: a pack picture's own seat height
  *x = (float)(bx + (n ? sh.sx2 : sh.sx));
  *y = (float)(by + (sk && sk->seatY != 255 ? sk->seatY : sh.sy));
}
static bool roomSeatTaken(int i, int n, int self) {
  for (int k = 0; k < roomActorN; k++)
    if (k != self && roomActors[k].seat == i && roomActors[k].seatN == n) return true;
  return false;
}
// A floor tile right beside piece i (beside the desk, for a cushion on one).
static bool roomBesidePiece(int x, int y, int i) {
  const int u = roomUnder(i);
  const RoomItem &b = room().item[u >= 0 ? u : i];
  const int w = furnW(b.kind), h = furnH(b.kind);
  const bool inX = x >= b.x && x < b.x + w, inY = y >= b.y && y < b.y + h;
  return (inX && (y == b.y - 1 || y == b.y + h)) || (inY && (x == b.x - 1 || x == b.x + w));
}
static bool roomGoalTile(int x, int y, int arg) { return y * ROOM_W + x == arg; }
static bool roomGoalBeside(int x, int y, int arg) { return roomBesidePiece(x, y, arg); }

// The shortest walk for creature `self` to a tile `goal` accepts, through open
// floor; false if there is none.
static bool roomPathTo(RoomActor &a, int self, RoomGoal goal, int arg) {
  int8_t from[ROOM_H][ROOM_W];
  memset(from, -1, sizeof(from));
  uint8_t q[ROOM_W * ROOM_H];
  int qh = 0, qt = 0, found = -1;
  const int s = a.ty * ROOM_W + a.tx;
  from[a.ty][a.tx] = (int8_t)s;
  q[qt++] = (uint8_t)s;
  static const int8_t D[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
  while (qh < qt) {
    const int c = q[qh++], cx = c % ROOM_W, cy = c / ROOM_W;
    if (goal(cx, cy, arg)) { found = c; break; }
    for (const auto &d : D) {
      const int nx = cx + d[0], ny = cy + d[1];
      if (nx < 0 || ny < 0 || nx >= ROOM_W || ny >= ROOM_H || from[ny][nx] >= 0) continue;
      if (!roomTileOpen(nx, ny, self)) continue;
      from[ny][nx] = (int8_t)c;
      q[qt++] = (uint8_t)(ny * ROOM_W + nx);
    }
  }
  if (found < 0) return false;
  int8_t back[ROOM_W * ROOM_H][2];
  int n = 0;
  for (int c = found; c != s; c = from[c / ROOM_W][c % ROOM_W]) { back[n][0] = (int8_t)(c % ROOM_W); back[n][1] = (int8_t)(c / ROOM_W); n++; }
  if (n > 16) return false;
  for (int k = 0; k < n; k++) { a.path[k][0] = back[n - 1 - k][0]; a.path[k][1] = back[n - 1 - k][1]; }
  a.plen = (uint8_t)n;
  a.pi = 0;
  a.mode = RA_WALK;
  a.t0 = roomClock;
  return true;
}

// Puts creature `self` on its tile if that is still open, else the open tile
// nearest the room's middle.
static void roomActorPlace(RoomActor &a, int self) {
  if (!roomTileOpen(a.tx, a.ty, self)) {
    int best = -1, bd = 1 << 30;
    for (int y = 1; y < ROOM_H; y++)
      for (int x = 0; x < ROOM_W; x++) {
        if (!roomTileOpen(x, y, self)) continue;
        const int d = (x - 4) * (x - 4) * 4 + (y - 3) * (y - 3) * 5;
        if (d < bd) { bd = d; best = y * ROOM_W + x; }
      }
    if (best < 0) best = 3 * ROOM_W + 4;   // nowhere free: it stands in the middle anyway
    a.tx = (int8_t)(best % ROOM_W);
    a.ty = (int8_t)(best / ROOM_W);
  }
  a.x = roomFootX(a.tx);
  a.y = roomFootY(a.ty);
}

static PmdMon *roomActorPmd(const RoomActor &a) { return a.pm < 0 ? &pmd : a.pm >= 100 ? &visitPmd[a.pm - 100] : &roomPmd[a.pm]; }
static uint8_t roomFlairAct(const RoomActor &a) {
  static const uint8_t ACTS[] = { PMD_POSE, PMD_HOP, PMD_NOD };
  const PmdMon *m = roomActorPmd(a);
  uint8_t pick[3], n = 0;
  for (uint8_t f : ACTS) if (m->has(f)) pick[n++] = f;
  return n ? pick[random(n)] : PMD_IDLE;
}
static void roomActorFlair(RoomActor &a) {
  a.act = roomFlairAct(a);
  a.mode = RA_FLAIR;
  a.t0 = roomClock;
  const PmdMon *m = roomActorPmd(a);
  a.until = roomClock + (m->has(a.act) ? pmdActTotalMs(m->acts[a.act]) : 800);
}

static bool roomActorWander(RoomActor &a, int self) {
  for (int tries = 0; tries < 5; tries++) {
    const int x = random(ROOM_W), y = 1 + random(ROOM_H - 1);
    if ((x == a.tx && y == a.ty) || !roomTileOpen(x, y, self)) continue;
    a.seat = -1;
    if (roomPathTo(a, self, roomGoalTile, y * ROOM_W + x)) return true;
  }
  return false;
}
// Off to a free seat of this kind (FURN_SEAT_SIT / _SLEEP), if one is in reach.
static bool roomActorGoSeat(RoomActor &a, int self, uint8_t kind) {
  int8_t cand[ROOM_MAX * 2][2];
  int n = 0;
  for (int i = 0; i < room().n; i++) {
    if (roomSeatKind(i) != kind) continue;
    for (int p = 0; p < roomSeatPlaces(i); p++)
      if (!roomSeatTaken(i, p, self)) { cand[n][0] = (int8_t)i; cand[n][1] = (int8_t)p; n++; }
  }
  while (n) {
    const int k = random(n);
    a.seat = cand[k][0];
    a.seatN = cand[k][1];
    if (roomPathTo(a, self, roomGoalBeside, a.seat)) return true;
    cand[k][0] = cand[n - 1][0]; cand[k][1] = cand[n - 1][1];
    n--;
  }
  a.seat = -1;
  return false;
}
// Down off its seat onto a free tile beside it; false (and it stays a while
// longer) if it is boxed in.
static bool roomActorGetUp(RoomActor &a, int self) {
  if (a.seat < 0) { a.mode = RA_IDLE; a.t0 = roomClock; a.until = roomClock + 1500; return true; }
  int bx = -1, by = -1;
  if (roomTileOpen(a.tx, a.ty, self) && roomBesidePiece(a.tx, a.ty, a.seat)) { bx = a.tx; by = a.ty; }
  for (int y = 1; y < ROOM_H && bx < 0; y++)
    for (int x = 0; x < ROOM_W && bx < 0; x++)
      if (roomTileOpen(x, y, self) && roomBesidePiece(x, y, a.seat)) { bx = x; by = y; }
  if (bx < 0) { a.until = roomClock + 3000; return false; }
  a.tx = (int8_t)bx; a.ty = (int8_t)by;
  a.gx = roomFootX(bx); a.gy = roomFootY(by);
  a.seat = -1;
  a.mode = RA_OFF;
  a.t0 = roomClock;
  return true;
}

// Sleepy at night (and the creature you look after when it is asleep or worn
// out): off to bed, or a nap where it stands if no bed is free.
static bool roomActorSleepy(const RoomActor &a) {
  return gNight || (a.who == -1 && (pet.sleeping || pet.energy < 15));
}
static void roomActorThink(RoomActor &a, int self) {
  if (a.who == -1 && pet.isEgg()) { a.mode = RA_IDLE; return; }   // an egg stays put
  const bool sleepy = roomActorSleepy(a);
  if (a.mode == RA_SLEEP) {
    if (!sleepy) roomActorGetUp(a, self);
    return;
  }
  if (sleepy && (a.mode == RA_IDLE || a.mode == RA_FLAIR || a.mode == RA_SIT)) {
    if (a.mode == RA_SIT) { roomActorGetUp(a, self); return; }
    if (!roomActorGoSeat(a, self, FURN_SEAT_SLEEP)) { a.mode = RA_SLEEP; a.seat = -1; a.t0 = roomClock; }
    return;
  }
  if (!roomDue(a.until)) return;
  if (a.mode == RA_SIT) { roomActorGetUp(a, self); return; }
  if (a.mode != RA_IDLE && a.mode != RA_FLAIR) return;
  const int r = random(100);
  if (r < 35 && roomActorWander(a, self)) return;
  if (r < 65 && roomActorGoSeat(a, self, FURN_SEAT_SIT)) return;
  if (r < 80) { roomActorFlair(a); return; }
  a.mode = RA_IDLE;
  a.t0 = roomClock;
  a.until = roomClock + 2000 + random(3000);
}

static bool roomMoveToward(RoomActor &a, float tx, float ty, float sp) {
  const float dx = tx - a.x, dy = ty - a.y, d = sqrtf(dx * dx + dy * dy);
  if (fabsf(dx) > 0.3f) a.left = dx < 0;
  if (d <= sp) { a.x = tx; a.y = ty; return true; }
  a.x += dx / d * sp;
  a.y += dy / d * sp;
  return false;
}
static void roomActorStep(RoomActor &a, int self, uint32_t dt) {
  const float sp = 30.0f * dt / 1000.0f;   // art px a second
  if (a.mode == RA_WALK) {
    if (a.pi < a.plen) {
      if (roomMoveToward(a, roomFootX(a.path[a.pi][0]), roomFootY(a.path[a.pi][1]), sp)) {
        a.tx = a.path[a.pi][0]; a.ty = a.path[a.pi][1]; a.pi++;
      }
      return;
    }
    a.plen = a.pi = 0;
    if (a.seat >= 0) {   // beside it: up onto it
      if (!roomSeatKind(a.seat) || roomSeatTaken(a.seat, a.seatN, self)) {
        a.seat = -1; a.mode = RA_IDLE; a.until = roomClock + 1500; return;
      }
      roomSeatPoint(a.seat, a.seatN, &a.gx, &a.gy);
      a.mode = RA_GLIDE;
      a.t0 = roomClock;
      return;
    }
    a.mode = RA_IDLE;
    a.t0 = roomClock;
    a.until = roomClock + 1500 + random(3000);
  } else if (a.mode == RA_GLIDE) {
    if (roomMoveToward(a, a.gx, a.gy, sp * 0.8f)) {
      a.mode = roomSeatKind(a.seat) == FURN_SEAT_SLEEP ? RA_SLEEP : RA_SIT;
      a.t0 = roomClock;
      a.until = roomClock + 8000 + random(12000);
    }
  } else if (a.mode == RA_OFF) {
    if (roomMoveToward(a, a.gx, a.gy, sp * 0.8f)) {
      a.mode = RA_IDLE;
      a.t0 = roomClock;
      a.until = roomClock + 1000 + random(2000);
    }
  }
}

// Who is home: the creature you look after (unless it is out on an
// Adventure) and today's party guests; their sprites are loaded when they
// change. When the furniture changes, everyone stands up where they are.
static void roomActorsSync() {
  int8_t want[ROOM_ACTORS];
  uint32_t wprint[ROOM_ACTORS];
  uint8_t n = 0;
  const bool visiting = roomVisiting();
  if (visiting) {   // a friend's creatures: who they look after and the guests they have today
    for (uint8_t i = 0; i < gVisitN; i++) {
      want[n] = -2;
      wprint[n++] = (uint32_t)(uint16_t)gVisitDex[i] | ((uint32_t)gVisitShiny[i] << 16) | ((uint32_t)(i + 1) << 20);
    }
  } else if (!pet.advActive(advNow())) { want[n] = -1; wprint[n++] = 0; }
  uint8_t g[ROOM_GUESTS];
  const uint8_t k = visiting ? 0 : roomGuests(party.slots, PARTY_SLOTS, roomDay(), g);
  for (uint8_t i = 0; i < k; i++) { want[n] = (int8_t)g[i]; wprint[n++] = partyPrint(party.slots[g[i]]); }
  bool same = roomActorsBuilt && n == roomActorN;
  for (uint8_t i = 0; same && i < n; i++)
    same = roomActors[i].who == want[i] && roomActors[i].print == wprint[i] &&
           (want[i] != -1 || roomActors[i].dex == pet.speciesId);
  if (!same) {
    roomActorN = 0;
    int pm = 0, vi = 0;
    for (uint8_t i = 0; i < n; i++) {
      RoomActor &a = roomActors[roomActorN];
      memset(&a, 0, sizeof(a));
      a.who = want[i];
      a.print = wprint[i];
      a.seat = -1;
      a.tx = -1;
      if (want[i] == -2) {   // a visited creature
        a.pm = (int8_t)(100 + vi);
        a.dex = gVisitDex[vi];
        a.shiny = gVisitShiny[vi];
        if (!visitPmd[vi].loaded || visitPmd[vi].dex != a.dex) visitPmd[vi].load(a.dex, a.shiny);
        vi++;
      } else if (want[i] < 0) { a.pm = -1; a.dex = pet.speciesId; a.shiny = pet.shiny; }
      else {
        const PartyMon &m = party.slots[want[i]];
        a.pm = (int8_t)pm;
        a.dex = m.dex;
        a.shiny = m.shiny;
        if (!roomPmd[pm].loaded || roomPmd[pm].dex != m.dex || roomPmdShiny[pm] != m.shiny) {
          roomPmd[pm].load(m.dex, m.shiny);
          roomPmdShiny[pm] = m.shiny;
        }
        pm++;
      }
      a.mode = RA_IDLE;
      a.until = roomClock + 400 + i * 900;
      roomActorN++;
      roomActorPlace(a, roomActorN - 1);
    }
    for (; pm < ROOM_GUESTS; pm++) roomPmd[pm].unload();
    for (; vi < ROOM_ACTORS; vi++) visitPmd[vi].unload();
    roomActorsBuilt = true;
    roomActorRev = roomRevision();
  }
  if (roomActorRev != roomRevision()) {
    roomActorRev = roomRevision();
    for (int i = 0; i < roomActorN; i++) {
      RoomActor &a = roomActors[i];
      a.seat = -1;
      a.plen = a.pi = 0;
      a.mode = RA_IDLE;
      a.until = roomClock + 600;
      roomActorPlace(a, i);
    }
  }
}

static void roomActorsAdvance(uint32_t dt) {
  roomActorsSync();
  do {
    const uint32_t s = dt > 50 ? 50 : dt;
    dt -= s;
    roomClock += s;
    for (int i = 0; i < roomActorN; i++) {
      roomActorThink(roomActors[i], i);
      roomActorStep(roomActors[i], i, s);
    }
  } while (dt);
}
static void roomActorsUpdate() {
  const uint32_t ms = millis();
  uint32_t dt = roomClockMs ? ms - roomClockMs : 0;
  roomClockMs = ms;
  if (dt > 250) dt = 250;   // back from elsewhere: carry on, do not jump
  roomActorsAdvance(dt);
}
// For the tests and the screenshots: the room's life, fast-forwarded.
void roomActorsSimulate(uint32_t ms) { gNight = pet.sleeping || sceneHour() < 6 || sceneHour() >= 20; roomActorsAdvance(ms); }
int roomActorCount() { return roomActorN; }
// Creature i's feet on the screen, who it is (-1 yours) and what it is doing.
bool roomActorInfo(int i, int *sx, int *sy, int *who, int *mode) {
  if (i < 0 || i >= roomActorN) return false;
  const RoomActor &a = roomActors[i];
  if (sx) *sx = (int)lroundf(a.x * 2);
  if (sy) *sy = (int)lroundf(a.y * 2);
  if (who) *who = a.who;
  if (mode) *mode = a.mode;
  return true;
}

static void roomActorDraw(const RoomActor &a, const RoomDst &d) {
  uint8_t act = PMD_IDLE;
  switch (a.mode) {
    case RA_WALK: case RA_GLIDE: case RA_OFF: act = a.left ? PMD_WALKL : PMD_WALKR; break;
    case RA_SIT: break;   // the idle pose, on the seat: the sprites' own sit faces away from you
    case RA_SLEEP: act = PMD_SLEEP; break;
    case RA_FLAIR: act = a.act; break;
    default: break;
  }
  if (roomActorOnFloor(a) || a.mode == RA_OFF) dstDarken(d, (int)a.x - 8, (int)a.y - 1, 16, 3, 205);
  const int sx = (int)lroundf(a.x * 2), sy = (int)lroundf(a.y * 2) + 2;
  if (a.who == -1) {
    if (!pmd.has(act) && (act == PMD_WALKL || act == PMD_WALKR)) act = act == PMD_WALKL ? PMD_WALKR : PMD_WALKL;
    drawGamePet(sx, sy, act, 2);
    return;
  }
  PmdMon &m = *roomActorPmd(a);
  if (m.loaded) {
    if (!m.has(act)) {
      if (act == PMD_WALKL && m.has(PMD_WALKR)) act = PMD_WALKR;
      else if (act == PMD_WALKR && m.has(PMD_WALKL)) act = PMD_WALKL;
      else act = PMD_IDLE;
    }
    drawPmdActM(m, act, sx, sy, roomClock - a.t0, true, false, 2);
    return;
  }
  DollArt da;   // no sprite on the card: its thumbnail
  if (!dollArt(a.dex, &da)) return;
  const int ox = (int)a.x - (da.x0 + da.x1) / 2, oy = (int)a.y - da.y1;
  for (int r = da.y0; r <= da.y1; r++)
    for (int c = da.x0; c <= da.x1; c++) {
      const int k = indexedKey(da.idx[r * da.w + c], false);
      if (k >= 0) dstPut(d, ox + c, oy + r, (uint16_t)(da.pal[k * 2] | (da.pal[k * 2 + 1] << 8)));
    }
}

// The creature drawn at a screen point, front first; -1 if none.
int roomActorAt(int16_t sx, int16_t sy) {
  const float ax = sx / 2.0f, ay = sy / 2.0f;
  int who[ROOM_MAX + ROOM_ACTORS], key[ROOM_MAX + ROOM_ACTORS];
  const int n = roomSceneOrder(who, key, true);
  for (int k = n - 1; k >= 0; k--) {
    if (who[k] >= 0) continue;
    const RoomActor &a = roomActors[-1 - who[k]];
    if (ax >= a.x - 14 && ax <= a.x + 14 && ay >= a.y - 36 && ay <= a.y + 5) return -1 - who[k];
  }
  return -1;
}

// The room's backdrop, cached on the art canvas: the walls, the floor, what
// hangs on the wall and the rugs, redrawn only when the room or the time of
// day changes. Everything standing is drawn every frame, in turn with the
// creatures walking between it.
static uint16_t *roomCanvas = nullptr;
static uint32_t roomCanvasRev = 0;
static int8_t roomCanvasKey = -1;
static void roomCompose() {
  if (!roomCanvas) roomCanvas = (uint16_t *)ps_malloc((size_t)ROOM_ART * ROOM_ART * 2);
  if (!roomCanvas) return;
  const RoomDst d = roomDst(roomCanvas, ROOM_ART, ROOM_ART, 1);
  const Room &r = room();
  const int trimY = ROOM_FLOOR_Y - FURN_TRIM_H;
  // fork: a wallpaper, trim or floor from a theme whose file is not on the card
  // shows the starter's instead (the room keeps its own choice for when it is back)
  tileShape(d, furnDecorOn(r.wall) ? r.wall : FURN_CREAM_STRIPE_WALL, 0, 0, ROOM_ART, trimY);
  tileShape(d, furnDecorOn(r.trim) ? r.trim : FURN_OAK_PANEL_TRIM, 0, trimY, ROOM_ART, ROOM_FLOOR_Y);
  tileShape(d, furnDecorOn(r.floor) ? r.floor : FURN_PINE_PLANK_FLOOR, 0, ROOM_FLOOR_Y, ROOM_ART, ROOM_ART);
  dstDarken(d, 0, ROOM_FLOOR_Y, ROOM_ART, 3, 220);       // the wall's shadow on the floor
  dstDarken(d, 0, ROOM_FLOOR_Y + 3, ROOM_ART, 1, 238);
  for (int i = 0; i < r.n; i++) if (furnLayer(r.item[i].kind) == FL_WALL) drawPiece(d, i);
  for (int i = 0; i < r.n; i++) if (furnLayer(r.item[i].kind) == FL_MAT) drawPiece(d, i);
}

static void roomBlit() {
  uint16_t *fb = gfx->getFramebuffer();
  if (!fb || !roomCanvas) return;
  for (int y = 0; y < ROOM_ART && 2 * y + 1 < LCD_HEIGHT; y++) {
    const uint16_t *src = roomCanvas + (size_t)y * ROOM_ART;
    uint16_t *row = fb + (size_t)(2 * y) * LCD_WIDTH;
    for (int x = 0; x < ROOM_ART && 2 * x + 1 < LCD_WIDTH; x++) row[2 * x] = row[2 * x + 1] = src[x];
    memcpy(row + LCD_WIDTH, row, LCD_WIDTH * 2);
  }
}

static void roomPill(int x, int y, int w, const char *t, bool hot) {
  advCard(x, y, w, RM_BTN_H, hot ? UI_ACCENT : UI_WHITE, UI_INK);
  uiDrawTextCenter(x + w / 2, y, RM_BTN_H, w - 14, UIT_MID, UIT_MICRO, t, hot ? UI_WHITE : UI_INK);
}

static StrId roomCatName(uint8_t c) {
  static const StrId N[FC_COUNT] = { S_FC_DESK, S_FC_CHAIR, S_FC_PLANT, S_FC_ORNAMENT, S_FC_MAT, S_FC_CUSHION,
                                     S_FC_DOLL, S_FC_POSTER, S_FC_WINDOW, S_FC_WALL, S_FC_TRIM, S_FC_FLOOR };
  return c < FC_COUNT ? N[c] : S_ROOM;
}

static int roomPickList(uint8_t cat, int skip, uint16_t *out, int max);
// The next category along (dir +1 or -1). From a spot on a desk, the ones with nothing that can stand
// on it are passed over, so the arrows only stop where there is something to pick.
uint8_t roomPickStep(uint8_t cat, int dir) {
  for (int i = 0; i < FC_COUNT; i++) {
    cat = (uint8_t)((cat + FC_COUNT + dir) % FC_COUNT);
    if (!roomPickStack) return cat;
    uint16_t k[1];
    if (roomPickList(cat, 0, k, 0) > 0) return cat;
  }
  return cat;
}

// What the picker lists under a category: what you own of it, in catalogue
// order, then what you can still win of it; dolls (in dex order) only as a
// farewell earns them, and only those an installed pack can draw. `skip` entries are passed over, up to `max` out.
static int roomPickList(uint8_t cat, int skip, uint16_t *out, int max) {
  int n = 0, seen = 0;
  if (cat == FC_DOLL) {
    for (int16_t d = 1; d <= DEX_COUNT; d++) {
      const uint16_t k = FURN_DOLL | d;
      if (!furnOwned(k) || !speciesShowable(d)) continue;
      if (seen++ >= skip && n < max) out[n++] = k;
    }
    return seen;
  }
  for (int pass = 0; pass < 2; pass++)
    for (uint16_t k = 0; k < FURN_COUNT; k++) {
      if (furnCat(k) != cat || !furnListed(k)) continue;
      if (roomPickStack && !furnStackable(k)) continue;   // fork: a spot on a desk takes small pieces only
      if (roomPickTy == ROOM_TRIM_ROW && furnLayer(k) == FL_WALL && !furnTrimOk(k)) continue;   // fork: the trim
      const bool own = furnOwned(k) > 0;
      if (pass == 0 ? !own : (own || !roomHow(k, nullptr))) continue;
      if (seen++ >= skip && n < max) out[n++] = k;
    }
  return seen;
}

// fork (2026-12-28): the mark for "this stands on a desk or table": a block on a plank.
static void roomStackIcon(int x, int y) {
  gfx->fillRect(x, y + 10, 16, 5, UI_INK);
  gfx->fillRect(x + 3, y, 10, 10, UI_ACCENT);
  gfx->drawRect(x + 3, y, 10, 10, UI_INK);
}
// A "+" chip centred on screen point (cx, cy): a free spot on a desk or table.
static void roomSpotChip(int cx, int cy, bool hot) {
  const int r = hot ? 11 : 7;
  gfx->fillCircle(cx, cy, r + 2, UI_INK);
  gfx->fillCircle(cx, cy, r, hot ? C565(255, 214, 80) : UI_WHITE);
  const int a = hot ? 6 : 4, t = hot ? 3 : 2;
  gfx->fillRect(cx - a, cy - t / 2, a * 2 + 1, t, UI_INK);
  gfx->fillRect(cx - t / 2, cy - a, t, a * 2 + 1, UI_INK);
}

// Where a free spot's chip is on the screen: the middle of the tile, on the surface's top.
static void roomChipPos(int i, int x, int y, int *cx, int *cy) {
  *cx = (roomTileX(x) + FURN_TILE / 2) * 2;
  *cy = (roomTileY(y) + FURN_TILE - furnLift(room().item[i].kind) - 5) * 2;
}
// The surface whose free spot's chip is under a screen point (and the spot's tile), or -1.
static int roomChipAt(int16_t sx, int16_t sy, int *tx, int *ty) {
  for (int i = 0; i < room().n; i++) {
    const RoomItem &d = room().item[i];
    if (!furnSurface(d.kind)) continue;
    for (int y = d.y; y < d.y + furnH(d.kind); y++)
      for (int x = d.x; x < d.x + furnW(d.kind); x++) {
        if (roomSurfaceAt(x, y) != i || !roomSpotFree(x, y)) continue;
        int cx, cy;
        roomChipPos(i, x, y, &cx, &cy);
        if (abs(sx - cx) <= 24 && abs(sy - cy) <= 24) { *tx = x; *ty = y; return i; }
      }
  }
  return -1;
}

// A piece's picture in a box (x, y, box x box), as the picker draws it: a
// patch of a wallpaper, trim or floor, or the piece itself at 2x if it fits,
// else 1x. For screens other than the room's (the Adventure's results).
void roomThumb(uint16_t kind, int x, int y, int box) {
  if (kind >= FURN_COUNT) return;
  uint16_t *fb = gfx->getFramebuffer();
  if (!fb) return;
  if (furnApplied(kind)) {
    RoomDst d = roomDst(fb, LCD_WIDTH, LCD_HEIGHT, 2, x + 2, y + 2);
    d.cx0 = x + 2; d.cy0 = y + 2; d.cx1 = x + box - 2; d.cy1 = y + box - 2;
    const FurnPic bp = furnPic(kind);
    const int cw = (box - 4) / 2;
    const bool big = bp.w > 48 || bp.h > 48;   // fork: a composed wall or floor: its middle
    tileShape(d, kind, 0, 0, cw, cw, big ? (bp.w - cw) / 2 + ROOM_X0 : 0, big ? (bp.h - cw) / 2 : 0);
    gfx->drawRoundRect(x + 1, y + 1, box - 2, box - 2, 6, UI_INK);
    return;
  }
  const FurnEntry &e = FURN_ENTRY[kind];
  const FurnPic p = furnPic(kind);
  const int s = p.w * 2 <= box && p.h * 2 <= box ? 2 : 1;
  uint16_t pal[16];
  picPalette(p, e.colour, pal);
  RoomDst d = roomDst(fb, LCD_WIDTH, LCD_HEIGHT, s, x + (box - p.w * s) / 2, y + (box - p.h * s) / 2);
  d.cx0 = x - 4; d.cy0 = y - 4; d.cx1 = x + box + 4; d.cy1 = y + box + 4;
  blitPic(d, p, pal, 0, 0);
}
static void renderRoomPicker() {
  gfx->fillScreen(RGB565_BLACK);
  gfx->fillCircle(CX, CY, 231, UI_BG_DAY);
  drawTitlePill(T(roomCatName(roomPickCat)));
  advCard(CX - 140, RP_ROW_Y, 50, 44, UI_WHITE, UI_INK);
  advText("<", CX - 115, RP_ROW_Y + 14, 2, UI_INK);
  advCard(CX + 90, RP_ROW_Y, 50, 44, UI_WHITE, UI_INK);
  advText(">", CX + 115, RP_ROW_Y + 14, 2, UI_INK);
  char pg[12];
  snprintf(pg, sizeof(pg), "%u/%u", (unsigned)roomPickCat + 1, (unsigned)FC_COUNT);
  uiDrawTextCenter(CX, RP_ROW_Y, 44, 120, UIT_SMALL, UIT_MICRO, roomPickStack ? T(S_ROOM_ON_TOP) : pg,
                   roomPickStack ? UI_ACCENT : UI_INK_SOFT);   // fork: from a spot on a desk, say what is listed
  uint16_t k[RP_PER];
  const int total = roomPickList(roomPickCat, roomPickPage * RP_PER, k, RP_PER);
  const int n = total - roomPickPage * RP_PER < RP_PER ? total - roomPickPage * RP_PER : RP_PER;
  if (!total) uiDrawTextCenter(CX, RP_GRID_Y + 70, 60, 250, UIT_SMALL, UIT_MICRO,
                              T(roomPickCat == FC_DOLL ? S_DOLLS_HOW : S_ROOM_NONE_YET), UI_INK_SOFT);
  uint16_t *fb = gfx->getFramebuffer();
  for (int i = 0; i < n; i++) {
    const int x = RP_GRID_X + (i % 3) * (RP_CELL + RP_GAP), y = RP_GRID_Y + (i / 3) * (RP_CELL + RP_GAP);
    const bool applied = furnApplied(k[i]);
    const bool locked = !furnIsDoll(k[i]) && !furnOwned(k[i]);
    const bool current = applied && (k[i] == room().wall || k[i] == room().trim || k[i] == room().floor);
    const uint8_t left = furnFree(k[i]);
    advCard(x, y, RP_CELL, RP_CELL, !locked && (applied || left) ? UI_WHITE : UI_TRACK, current ? UI_ACCENT : UI_INK);
    if (current) gfx->drawRoundRect(x + 2, y + 2, RP_CELL - 4, RP_CELL - 4, 8, UI_ACCENT);
    if (!fb) continue;
    roomGrey = locked;
    if (applied) {   // a patch of the pattern
      RoomDst d = roomDst(fb, LCD_WIDTH, LCD_HEIGHT, 2, x + 7, y + 7);
      d.cx0 = x + 7; d.cy0 = y + 7; d.cx1 = x + RP_CELL - 7; d.cy1 = y + RP_CELL - 7;
      tileShape(d, k[i], 0, 0, 30, 30);
      roomGrey = false;
      if (locked) uiDrawTextLeft(x + RP_CELL - 20, y + RP_CELL - 19, 14, 14, UIT_SMALL, UIT_MICRO, "?", UI_INK);
      continue;
    }
    if (furnIsDoll(k[i])) {   // 2x when it fits the card, else 1x: never a blurry shrink
      DollArt da;
      const bool big = dollArt(furnDollDex(k[i]), &da) && da.x1 - da.x0 < 30 && da.y1 - da.y0 < 24;
      const int s = big ? 2 : 1;
      RoomDst d = roomDst(fb, LCD_WIDTH, LCD_HEIGHT, s, x + RP_CELL / 2 - FURN_TILE * s / 2, y + RP_CELL - 10 - 32 * s);
      d.cx0 = x + 3; d.cy0 = y + 3; d.cx1 = x + RP_CELL - 3; d.cy1 = y + RP_CELL - 3;
      drawDoll(d, furnDollDex(k[i]), 0, 32);
    } else {
      const FurnEntry &e = FURN_ENTRY[k[i]];
      const FurnShape &sh = FURN_SHAPE[e.shape];
      const FurnPic p = furnPic(k[i]);
      const int s = p.w * 2 <= RP_CELL - 8 && p.h * 2 <= RP_CELL - 14 ? 2 : 1;
      uint16_t pal[16];
      picPalette(p, e.colour, pal);
      // a wall piece's box has room above it (a pack picture is just the piece)
      const int top = sh.layer == FL_WALL && !p.sk ? -12 * s : 0;
      const RoomDst d = roomDst(fb, LCD_WIDTH, LCD_HEIGHT, s, x + (RP_CELL - p.w * s) / 2,
                                y + RP_CELL - 14 - p.h * s - top / 2);
      blitPic(d, p, pal, 0, 0);
    }
    roomGrey = false;
    char q[8];
    snprintf(q, sizeof(q), locked ? "?" : "x%u", (unsigned)left);
    uiDrawTextLeft(x + RP_CELL - 26, y + RP_CELL - 17, 14, 24, UIT_MICRO, UIT_MICRO, q, UI_INK);
    if (!roomPickStack && roomPickCat != FC_DOLL && furnStackable(k[i])) roomStackIcon(x + 6, y + 6);   // fork: it can stand on a desk
  }
  const int pages = (total + RP_PER - 1) / RP_PER;
  if (pages > 1) {
    advCard(CX - 135, RP_BOT_Y, 48, 44, UI_WHITE, UI_INK);
    advText("<", CX - 111, RP_BOT_Y + 14, 2, UI_INK);
    advCard(CX + 87, RP_BOT_Y, 48, 44, UI_WHITE, UI_INK);
    advText(">", CX + 111, RP_BOT_Y + 14, 2, UI_INK);
  }
  advCard(CX - 79, RP_BOT_Y, 158, 44, UI_ACCENT, UI_INK);
  uiDrawTextCenter(CX, RP_BOT_Y, 44, 140, UIT_MID, UIT_MICRO, T(S_CLOSE), UI_WHITE);
}

// A message along the top: what was picked, why it does not fit, how to win it.
static void roomToast() {
  if (!deadlinePending(roomMsgUntil)) return;
  const int w = 300;
  advCard(CX - w / 2, RM_TOAST_Y, w, RM_TOAST_H, UI_INK, UI_INK);
  uiDrawTextCenter(CX, RM_TOAST_Y, RM_TOAST_H, w - 20, UIT_SMALL, UIT_MICRO, roomMsg, UI_WHITE);
}

// How to win a piece, and how far along you are: "JOHTO BADGES 3/4".
static void roomHowText(uint16_t entry, char *out, size_t n) {
  RoomHow h;
  if (!roomHow(entry, &h)) { furnName(entry, out, n); return; }
  const char *rg = REGIONS[h.region % REGION_COUNT].name;
  const unsigned have = h.have, need = h.need;
  switch (h.src) {
    case RW_BADGES: snprintf(out, n, T(S_HOW_BADGES_FMT), rg, have, need); break;
    case RW_CHAMP: snprintf(out, n, T(h.hard ? S_HOW_CHAMP_HARD_FMT : S_HOW_CHAMP_FMT), rg); break;
    case RW_REMATCH: snprintf(out, n, T(S_HOW_REMATCH_FMT), rg); break;
    case RW_STREAK: snprintf(out, n, T(S_HOW_STREAK_FMT), have, need); break;
    case RW_TOWER: snprintf(out, n, T(S_HOW_TOWER_FMT), have, need); break;
    case RW_WEEKLY: snprintf(out, n, T(S_HOW_WEEKLY_FMT), have, need); break;
    case RW_MEDALS: snprintf(out, n, T(S_HOW_MEDALS_FMT), have, need); break;
    case RW_DEX: snprintf(out, n, T(S_HOW_DEX_FMT), have, need); break;
    case RW_TRIPS: snprintf(out, n, T(S_HOW_TRIPS_FMT), have, need); break;
    case RW_HATCHED: snprintf(out, n, T(S_HOW_HATCH_FMT), have, need); break;
    case RW_FOUND: snprintf(out, n, T(S_HOW_FOUND_FMT), T((StrId)(S_ADV_COAST + h.region % ADV_SITE_COUNT))); break;
    default: furnName(entry, out, n); break;
  }
}

// The friends sheet: the party, a row each. A tap pins or unpins; the pinned
// always stay, today's draw is marked.
static int roomFriendRows(int8_t slot[PARTY_SLOTS]) {
  int n = 0;
  for (int i = 0; i < PARTY_SLOTS; i++) if (!party.slots[i].empty()) slot[n++] = (int8_t)i;
  return n;
}
static void renderRoomFriends() {
  gfx->fillScreen(RGB565_BLACK);
  gfx->fillCircle(CX, CY, 231, UI_BG_DAY);
  drawTitlePill(T(S_ROOM_FRIENDS));
  uiDrawTextCenter(CX, RF_HINT_Y, 18, 300, UIT_MICRO, UIT_MICRO, T(S_ROOM_PIN_HINT), UI_INK_SOFT);
  int8_t slot[PARTY_SLOTS];
  const int n = roomFriendRows(slot);
  uint8_t g[ROOM_GUESTS];
  const uint8_t k = roomGuests(party.slots, PARTY_SLOTS, roomDay(), g);
  if (!n) uiDrawTextCenter(CX, 200, 40, 280, UIT_SMALL, UIT_MICRO, T(S_ROOM_NO_PARTY), UI_INK_SOFT);
  uint16_t *fb = gfx->getFramebuffer();
  for (int r = 0; r < n; r++) {
    const PartyMon &m = party.slots[slot[r]];
    const int y = RF_ROW_Y + r * RF_ROW_STEP;
    const bool pinned = roomPinned(partyPrint(m));
    bool today = false;
    for (uint8_t j = 0; j < k; j++) today |= g[j] == slot[r];
    advCard(RF_X, y, RF_W, RF_ROW_H, UI_WHITE, pinned ? UI_ACCENT : UI_INK);
    DollArt da;
    if (fb && dollArt(m.dex, &da)) {   // its thumbnail, its feet on the row's floor
      RoomDst d = roomDst(fb, LCD_WIDTH, LCD_HEIGHT, 1, RF_X + 26 - (da.x0 + da.x1) / 2, y + RF_ROW_H - 4 - da.y1);
      d.cx0 = RF_X + 4; d.cy0 = y + 2; d.cx1 = RF_X + 48; d.cy1 = y + RF_ROW_H - 2;
      for (int rr = da.y0; rr <= da.y1; rr++)
        for (int c = da.x0; c <= da.x1; c++) {
          const int ki = indexedKey(da.idx[rr * da.w + c], false);
          if (ki >= 0) dstPut(d, c, rr, (uint16_t)(da.pal[ki * 2] | (da.pal[ki * 2 + 1] << 8)));
        }
    }
    char name[24], lv[12];
    snprintf(name, sizeof(name), "%s", m.nick[0] ? m.nick : DEX_TBL[m.dex].name);
    snprintf(lv, sizeof(lv), "Lv.%u", (unsigned)m.level);
    uiDrawTextLeft(RF_X + 54, y + 3, 18, 140, UIT_SMALL, UIT_MICRO, name, UI_INK);
    uiDrawTextLeft(RF_X + 54, y + 22, 14, 80, UIT_MICRO, UIT_MICRO, lv, UI_INK_SOFT);
    if (pinned) {
      advCard(RF_X + RF_W - 104, y + 8, 96, 26, UI_ACCENT, UI_ACCENT);
      uiDrawTextCenter(RF_X + RF_W - 56, y + 8, 26, 88, UIT_MICRO, UIT_MICRO, T(S_ROOM_PINNED), UI_WHITE);
    } else if (today) {
      uiDrawTextCenter(RF_X + RF_W - 56, y + 8, 26, 88, UIT_MICRO, UIT_MICRO, T(S_ROOM_TODAY), UI_ACCENT);
    }
  }
  advCard(CX - 79, RP_BOT_Y, 158, 44, UI_ACCENT, UI_INK);
  uiDrawTextCenter(CX, RP_BOT_Y, 44, 140, UIT_MID, UIT_MICRO, T(S_CLOSE), UI_WHITE);
}

// fork: the room without its art on the card: what is wrong, and what to do.
static void renderRoomNoArt() {
  gfx->fillScreen(RGB565_BLACK);
  gfx->fillCircle(CX, CY, 231, UI_BG_DAY);
  drawTitlePill(T(S_ROOM));
  const StrId what = gRoomArtState == RA_OLD ? S_ROOM_ART_OLD : gRoomArtState == RA_BAD ? S_ROOM_ART_BAD : S_ROOM_ART_MISSING;
  uiDrawTextCenter(CX, 170, 40, 330, UIT_SMALL, UIT_MICRO, T(what), UI_INK);
  uiDrawTextCenter(CX, 214, 24, 330, UIT_MICRO, UIT_MICRO, T(S_ROOM_ART_HINT), UI_INK_SOFT);
  uiDrawTextCenter(CX, 240, 24, 330, UIT_MICRO, UIT_MICRO, ROOM_ART_PATH, UI_INK_SOFT);
  uiDrawBackPill(RM_BACK_Y);
  uiChrome();
  gfx->flush();
}

void renderRoom() {
  if (!roomArtReady()) {   // fork: the room needs its art from the SD card
    roomPick = roomFriends = roomEdit = false;
    renderRoomNoArt();
    return;
  }
  if (roomPick || roomFriends) {
    if (roomPick) renderRoomPicker(); else renderRoomFriends();
    roomToast();
    gfx->flush();
    return;
  }
  {   // fork (2026-12-29): a furniture pack from an older build is on the card; its pieces cannot be drawn, so say so on arriving
    static uint32_t lastDraw = 0;
    const uint32_t now = millis();
    if ((!lastDraw || now - lastDraw > 3000) && !roomVisiting() && roomPacksStale()) roomSay(T(S_ROOM_PACKS_OLD), 5000);
    lastDraw = now ? now : 1;
  }
  gNight = (!roomVisiting() && pet.sleeping) || sceneHour() < 6 || sceneHour() >= 20;
  const int8_t ckey = (int8_t)((gNight ? 1 : 0) | (roomEdit ? 2 : 0) | (roomVisiting() ? 4 : 0));   // fork: decorating also shows a missing theme's gaps
  if (!roomCanvas || roomCanvasRev != roomRevision() || roomCanvasKey != ckey) {
    roomCompose();
    roomCanvasRev = roomRevision();
    roomCanvasKey = ckey;
  }
  if (!roomEdit) roomActorsUpdate();   // decorating: everyone waits outside
  gfx->fillScreen(RGB565_BLACK);
  roomBlit();
  uint16_t *fb = gfx->getFramebuffer();
  if (fb) {
    const RoomDst d = roomDst(fb, LCD_WIDTH, LCD_HEIGHT, 2);
    int who[ROOM_MAX + ROOM_ACTORS], key[ROOM_MAX + ROOM_ACTORS];
    const int n = roomSceneOrder(who, key, !roomEdit);
    for (int k = 0; k < n; k++) {
      if (who[k] >= 0) drawPiece(d, who[k]);
      else roomActorDraw(roomActors[-1 - who[k]], d);
    }
  }
  if (roomEdit) {
    // the tiles that take furniture, marked at their corners
    for (int y = 0; y < ROOM_H; y++)
      for (int x = 0; x < ROOM_W; x++) {
        if (!roomUsable(x, y)) continue;
        const int sx = roomTileX(x) * 2, sy = (y ? roomTileY(y) : ROOM_FLOOR_Y - FURN_TRIM_H - FURN_TILE) * 2;
        for (int c = 0; c < 4; c++)
          gfx->fillRect(sx + (c & 1) * (FURN_TILE * 2 - 3) - 1 + 1, sy + (c >> 1) * (FURN_TILE * 2 - 3) - 1 + 1, 3, 3, UI_WHITE);
        if (y == 0) {   // fork: the trim's spot below, marked at its foot
          const int ty = (ROOM_FLOOR_Y - 3) * 2;
          gfx->fillRect(sx + 1, ty, 3, 3, UI_WHITE);
          gfx->fillRect(sx + FURN_TILE * 2 - 3, ty, 3, 3, UI_WHITE);
        }
      }
    {   // fork (2026-12-28): a "+" on every free spot of a desk or table; bigger and gold while a small piece is
        // held or that desk is selected, because that is when it is the next tap
      const bool held = roomSel >= 0 && roomSel < room().n && furnStackable(room().item[roomSel].kind);
      for (int i = 0; i < room().n; i++) {
        const RoomItem &d = room().item[i];
        if (!furnSurface(d.kind)) continue;
        for (int y = d.y; y < d.y + furnH(d.kind); y++)
          for (int x = d.x; x < d.x + furnW(d.kind); x++) {
            if (roomSurfaceAt(x, y) != i || !roomSpotFree(x, y)) continue;
            int cx, cy;
            roomChipPos(i, x, y, &cx, &cy);
            roomSpotChip(cx, cy, held || roomSel == i);
          }
      }
    }
    if (roomSel >= 0 && roomSel < room().n) {   // gold brackets round the selected piece
      int x, y, w, h;
      roomBox(roomSel, &x, &y, &w, &h);
      int t0, t1;   // fork: a wall piece's, round its picture (its box runs far below it)
      if (furnLayer(room().item[roomSel].kind) == FL_WALL && furnWallRows(room().item[roomSel].kind, &t0, &t1)) {
        y += t0 - 1; h = t1 - t0 + 3;
      }
      x *= 2; y *= 2; w *= 2; h *= 2;
      const int L = 14;
      const uint16_t gold = C565(255, 214, 80);
      for (int c = 0; c < 4; c++) {
        const int cx = c & 1 ? x + w - 1 : x, cy = c & 2 ? y + h - 1 : y;
        const int sx = c & 1 ? -1 : 1, sy = c & 2 ? -1 : 1;
        for (int pass = 0; pass < 2; pass++) {
          const int t = pass ? 2 : 4, o = pass ? 1 : 0;
          const uint16_t col = pass ? gold : UI_INK;
          gfx->fillRect(sx > 0 ? cx - o : cx - L + 1 + o, cy - t / 2, L, t, col);
          gfx->fillRect(cx - t / 2, sy > 0 ? cy - o : cy - L + 1 + o, t, L, col);
        }
      }
    }
    if (roomSel >= 0) {
      roomPill(CX - RM_B2_W - RM_B2_GAP / 2, RM_BTN_Y, RM_B2_W, T(S_ROOM_STORE), false);
      roomPill(CX + RM_B2_GAP / 2, RM_BTN_Y, RM_B2_W, T(S_ROOM_DONE), true);
    } else {
      roomPill(CX - RM_B2_W - RM_B2_GAP / 2, RM_BTN_Y, RM_B2_W, T(S_ROOM_FRIENDS), false);
      roomPill(CX + RM_B2_GAP / 2, RM_BTN_Y, RM_B2_W, T(S_ROOM_DONE), true);
    }
  } else if (roomVisiting()) {   // a friend's room: whose it is, and the way back
    const MeetProfile &vp = friendsVisitProfile();
    char t[40];
    snprintf(t, sizeof(t), T(S_FR_ROOM_OF), vp.name);
    const int w = uiTextWidth(UIT_SMALL, t) + 56;
    advCard(CX - w / 2, 34, w, 34, UI_WHITE, UI_INK);
    drawAvatar(vp.avatar, CX - w / 2 + 6, 42, 1);
    uiDrawTextCenter(CX + 10, 34, 34, w - 40, UIT_SMALL, UIT_MICRO, t, UI_INK);
    uiDrawBackPill(RM_BACK_Y);
    uiChrome();
  } else {
    if (pet.advActive(advNow())) {   // out on a trip: say so, and when it is back
      char b[32];
      const uint32_t l = pet.advLeft(advNow());
      snprintf(b, sizeof(b), T(S_ADV_AWAY_FMT), (unsigned)(l / 60), (unsigned)(l % 60));
      const int w = uiTextWidth(UIT_MICRO, b) + 24;
      advCard(CX - w / 2, RM_BACK_Y - 58, w, 24, UI_INK, UI_INK);
      uiDrawTextCenter(CX, RM_BACK_Y - 58, 24, w - 12, UIT_MICRO, UIT_MICRO, b, UI_WHITE);
    }
    const char *hint = T(S_ROOM_TAP_EDIT);
    const int w = uiTextWidth(UIT_MICRO, hint) + 24;
    advCard(CX - w / 2, RM_BACK_Y - 30, w, 24, UI_WHITE, UI_INK);
    uiDrawTextCenter(CX, RM_BACK_Y - 30, 24, w - 12, UIT_MICRO, UIT_MICRO, hint, UI_INK);
    uiDrawBackPill(RM_BACK_Y);
    uiChrome();
  }
  roomToast();
  gfx->flush();
}

// ---------- taps ----------
static StrId roomFitMsg(uint8_t r) {
  return r == RF_FULL ? S_ROOM_FULL : r == RF_NONE_LEFT ? S_ROOM_ALL_OUT : S_ROOM_NOFIT;
}

// The tile under a screen point (row 0 is the whole wall), false off the room.
static bool roomTileAt(int16_t sx, int16_t sy, int *tx, int *ty) {
  const int ax = sx / 2, ay = sy / 2;
  if (ax < ROOM_X0 || ax >= ROOM_X0 + ROOM_W * FURN_TILE || ay < 0) return false;
  *tx = (ax - ROOM_X0) / FURN_TILE;
  *ty = ay < ROOM_FLOOR_Y ? 0 : 1 + (ay - ROOM_FLOOR_Y) / FURN_TILE;
  if (ay >= ROOM_FLOOR_Y - FURN_TRIM_H && ay < ROOM_FLOOR_Y) *ty = ROOM_TRIM_ROW;   // fork: the trim's spots
  return *ty == ROOM_TRIM_ROW || *ty < ROOM_H;
}

// The piece drawn at a screen point, front first: what you see is what you
// get, so the top of a tall plant is the plant even over the wall.
int roomPieceAt(int16_t sx, int16_t sy) {
  const int ax = sx / 2, ay = sy / 2;
  int who[ROOM_MAX], key[ROOM_MAX];
  const int n = roomDrawOrder(who, key);
  auto hit = [&](int i) {
    int x, y, w, h;
    roomBox(i, &x, &y, &w, &h);
    const uint16_t kind = room().item[i].kind;
    if (furnIsDoll(kind)) return ax >= x && ay >= y && ax < x + w && ay < y + h;
    const FurnPic p = furnPic(kind);   // fork: the picture drawn, a pack one included
    return picPixel(p, ax - x - p.ox, ay - y - p.oy) != 0;
  };
  for (int k = n - 1; k >= 0; k--) if (hit(who[k])) return who[k];
  for (int i = 0; i < room().n; i++) if (furnLayer(room().item[i].kind) == FL_WALL && hit(i)) return i;
  for (int i = 0; i < room().n; i++) if (furnLayer(room().item[i].kind) == FL_MAT && hit(i)) return i;
  return -1;
}

// Place `kind` as near the tapped tile as it fits.
static uint8_t roomPlaceNear(uint16_t kind, int tx, int ty) {
  int sx, sy;
  uint8_t r = RF_OUT;
  if (roomSnap(kind, tx, ty, &sx, &sy)) {
    r = roomCanPlace(kind, sx, sy);
    if (r == RF_OK) return roomPlace(kind, sx, sy);
    if (r == RF_FULL || r == RF_NONE_LEFT || r == RF_INVALID) return r;
  }
  int bx = -1, by = -1, bd = 1 << 30;
  // fork: the trim's spots too, a half row under the wall's
  auto rowAt = [](int y) { return y == ROOM_TRIM_ROW ? 1 : y * 2; };
  for (int y = 0; y <= ROOM_H; y++)
    for (int x = 0; x < ROOM_W; x++) {
      const int yy = y == ROOM_H ? ROOM_TRIM_ROW : y;
      if (roomCanPlace(kind, x, yy) != RF_OK) continue;
      const int dy = rowAt(yy) - rowAt(ty);
      const int d = (x - tx) * (x - tx) * 4 + dy * dy;
      if (d < bd) { bd = d; bx = x; by = yy; }
    }
  return bx < 0 ? RF_OVERLAP : roomPlace(kind, bx, by);
}

static void roomPickTap(int16_t x, int16_t y) {
  if (y >= RP_ROW_Y && y < RP_ROW_Y + 44) {
    if (x < CX - 80) { roomPickCat = roomPickStep(roomPickCat, -1); roomPickPage = 0; sfxPlay(SFX_TAP); }
    else if (x > CX + 80) { roomPickCat = roomPickStep(roomPickCat, 1); roomPickPage = 0; sfxPlay(SFX_TAP); }
    return;
  }
  if (y >= RP_BOT_Y - 4) {
    uint16_t k[1];
    const int pages = (roomPickList(roomPickCat, 0, k, 0) + RP_PER - 1) / RP_PER;
    if (x < CX - 82 && pages > 1) roomPickPage = (uint8_t)((roomPickPage + pages - 1) % pages);
    else if (x > CX + 82 && pages > 1) roomPickPage = (uint8_t)((roomPickPage + 1) % pages);
    else roomPick = false;
    sfxPlay(SFX_TAP);
    return;
  }
  const int cx = (x - RP_GRID_X) / (RP_CELL + RP_GAP), cy = (y - RP_GRID_Y) / (RP_CELL + RP_GAP);
  if (x < RP_GRID_X || y < RP_GRID_Y || cx > 2 || cy > 2) return;
  uint16_t k[RP_PER];
  const int total = roomPickList(roomPickCat, roomPickPage * RP_PER, k, RP_PER);
  const int i = cy * 3 + cx;
  if (i >= total - roomPickPage * RP_PER) return;
  const uint16_t kind = k[i];
  char name[56];
  if (!furnIsDoll(kind) && !furnOwned(kind)) {   // not won yet: how to
    roomHowText(kind, name, sizeof(name));
    roomSay(name, 2800);
    sfxPlay(SFX_TAP);
    return;
  }
  if (furnApplied(kind)) {
    roomApply(kind);
    roomSay(furnName(kind, name, sizeof(name)));
    roomPick = false;
    sfxPlay(SFX_TAP);
    return;
  }
  const uint8_t r = roomPlaceNear(kind, roomPickTx, roomPickTy);
  if (r != RF_OK) { roomSay(T(roomFitMsg(r))); sfxPlay(SFX_DENY); if (r != RF_NONE_LEFT) roomPick = false; return; }
  roomPick = false;
  roomSelect(room().n - 1);   // selected: the next tap moves it
  sfxPlay(SFX_TAP);
}

static void roomFriendsTap(int16_t x, int16_t y) {
  if (y >= RP_BOT_Y - 4) { roomFriends = false; sfxPlay(SFX_TAP); return; }
  if (x < RF_X || x >= RF_X + RF_W || y < RF_ROW_Y) return;
  int8_t slot[PARTY_SLOTS];
  const int n = roomFriendRows(slot), r = (y - RF_ROW_Y) / RF_ROW_STEP;
  if (r >= n) return;
  if (roomTogglePin(partyPrint(party.slots[slot[r]]))) sfxPlay(SFX_TAP);
  else { roomSay(T(S_ROOM_PIN_FULL)); sfxPlay(SFX_DENY); }
}

// Holding the room (not one of its creatures, not the bottom pill) for
// CARE_HOLD_MS starts decorating, so a stray tap while watching them never
// does. Called from the touch loop while the finger is still down.
bool roomHold(int16_t x, int16_t y) {
  if (uiCurrentScreen() != SCR_ROOM || roomEdit || roomPick || roomFriends) return false;
  if (!roomArtReady()) return false;   // fork: nothing to decorate with
  if (y >= RM_BACK_Y - 2 || roomActorAt(x, y) >= 0) return false;
  roomEdit = true;
  roomSel = -1;
  roomSay(T(S_ROOM_TAP_ADD));
  sfxPlay(SFX_TAP);
  lastRender = 0;
  return true;
}
void roomTap(int16_t x, int16_t y) {
  if (!roomArtReady()) {   // fork: only the way back
    if (y >= RM_BACK_Y - 2) uiTileGo(TILE_PET);
    return;
  }
  if (roomFriends) { roomFriendsTap(x, y); return; }
  if (roomPick) { roomPickTap(x, y); return; }
  if (!roomEdit) {
    if (y >= RM_BACK_Y - 2) { uiTileGo(TILE_PET); return; }
    const int who = roomActorAt(x, y);
    if (who >= 0) {   // a little pose, not the editor; a guest says who it is
      RoomActor &a = roomActors[who];
      if (a.who >= 0) {
        const PartyMon &m = party.slots[a.who];
        char b[40];
        snprintf(b, sizeof(b), "%s  Lv.%u", m.nick[0] ? m.nick : DEX_TBL[m.dex].name, (unsigned)m.level);
        roomSay(b);
      }
      if (a.mode == RA_IDLE || a.mode == RA_FLAIR) roomActorFlair(a);
      sfxPlay(SFX_TAP);
      return;
    }
    roomSay(T(S_ROOM_TAP_EDIT));   // a tap on the room only reminds: decorating is a hold
    return;
  }
  if (y >= RM_BTN_Y - 4) {
    if (x < CX) {   // PUT AWAY, or with nothing selected, FRIENDS
      if (roomSel >= 0) { roomStore(roomSel); roomSel = -1; }
      else roomFriends = true;
      sfxPlay(SFX_TAP);
      return;
    }
    roomEdit = false; roomSel = -1; roomMsgUntil = 0;
    sfxPlay(SFX_TAP);
    return;
  }
  int tx, ty;
  bool onRoom = roomTileAt(x, y, &tx, &ty);
  int at = roomPieceAt(x, y);   // what is drawn there, or failing that, what stands on the tile
  if (at < 0 && onRoom) at = roomItemAt(tx, ty);
  {   // fork: a "+" chip is the spot it marks, wherever its edge falls
    int cx2, cy2;
    const int cs = roomChipAt(x, y, &cx2, &cy2);
    if (cs >= 0) { tx = cx2; ty = cy2; at = cs; onRoom = true; }
  }
  if (!onRoom) { if (at < 0) roomSel = -1; else roomSelect(at); return; }
  if (roomSel >= 0 && roomSel < room().n) {
    // fork (2026-12-28): a free spot on the selected desk or table asks what to stand on it: the picker, with
    // only what can
    if (at == roomSel && furnSurface(room().item[roomSel].kind) && roomSurfaceAt(tx, ty) == roomSel && roomSpotFree(tx, ty)) {
      if (room().n >= ROOM_MAX) { roomSay(T(S_ROOM_FULL)); sfxPlay(SFX_DENY); return; }
      roomPickTx = (int8_t)tx; roomPickTy = (int8_t)ty;
      roomPickStack = true;
      uint16_t k1[1];
      if (roomPickList(roomPickCat, 0, k1, 0) <= 0) roomPickCat = roomPickStep(roomPickCat, 1);
      roomPickPage = 0;
      roomSel = -1;
      roomPick = true;
      sfxPlay(SFX_TAP);
      return;
    }
    if (at == roomSel) { roomSel = -1; return; }   // tapped again: let go
    int sx, sy;
    const uint16_t kind = room().item[roomSel].kind;
    if (roomSnap(kind, tx, ty, &sx, &sy) && roomMove(roomSel, sx, sy) == RF_OK) { sfxPlay(SFX_TAP); return; }
    if (at >= 0) { roomSelect(at); sfxPlay(SFX_TAP); return; }
    roomSay(T(S_ROOM_NOFIT));
    sfxPlay(SFX_DENY);
    return;
  }
  if (at >= 0) { roomSelect(at); sfxPlay(SFX_TAP); return; }
  if (!roomSpotUsable(tx, ty)) return;   // the room's edge, behind the glass's curve
  roomPickTx = (int8_t)tx; roomPickTy = (int8_t)ty;
  roomPickStack = false;
  if (ty == ROOM_TRIM_ROW) roomPickCat = FC_WALLART;   // fork: the trim takes wall art, no windows
  else if (ty == 0) { if (roomPickCat != FC_WINDOW) roomPickCat = FC_WALLART; }
  else if (roomPickCat == FC_WALLART || roomPickCat == FC_WINDOW) roomPickCat = FC_DESK;
  roomPickPage = 0;
  roomPick = true;
  sfxPlay(SFX_TAP);
}

// ===========================================================================
// Fork: friends nearby (meet.h, meetnow.cpp). The ROOM stop's third section, after the
// Mart. Two boards that both have this page open find each other over the radio, add each
// other as friends (each player answers yes or no), and from then on can show each other
// a room or ask for a battle. What is shown of a friend is their trainer picture and name
// and the creature they are looking after. The radio is on only while this page is open,
// and it asks for nothing but what the player taps.
#define FR_ROW_Y 96
#define FR_ROW_H 62            // fork: three to a page, so the trainer and the creature can be seen
#define FR_ROW_STEP 68
#define FR_X 70
#define FR_W 326
#define FR_PER_PAGE 3
#define FR_CTL_Y 300
#define FR_CHIP_Y 352
#define FR_IDLE_MS 180000UL
static Meet gMeetLive;
static bool gMeetRadio = false;       // the radio is up for this page
static bool gMeetFail = false;        // it would not start (Wi-Fi busy with an update?); tried again shortly
static uint32_t gMeetRetryAt = 0;
// fork: opening the friends page opens the network for an hour. Leaving the page does not close it:
// a friend can still ask to visit, or for a battle, while this board is on any other screen, and
// whoever opens their own friends page later finds it there. Only a question needs the player,
// and it comes to them (friendsPopUp).
#define FR_WINDOW_MS 3600000UL
static bool gFriendsWin = false;
static uint32_t gFriendsUntil = 0;
static bool gFriendsWasOpen = false;
static bool gFriendsPopped = false;    // the page was opened by a question, not by the player: no new hour
static uint32_t friendsAskPopAt = 0;   // when a question brought the page up: its buttons wait a moment
static uint32_t friendsProfileAt = 0;
static bool friendsWindowOn(uint32_t now) { return gFriendsWin && (int32_t)(gFriendsUntil - now) > 0; }
static int8_t friendsSel = -1;        // the friend whose card is open
uint8_t friendsPage = 0;
static bool friendsConfirm = false;   // REMOVE asks first
static bool friendsAskSeen = false;
static char friendsMsg[48];
static uint32_t friendsMsgUntil = 0;
static uint8_t friendsMsgView = 0;   // a message belongs to the view it was said in

static void friendsSay(const char *s, uint32_t ms = 2200) {
  snprintf(friendsMsg, sizeof(friendsMsg), "%s", s);
  friendsMsgUntil = deadlineIn(ms);
  friendsMsgView = friendsView;
  lastRender = 0;
}
static uint8_t friendsPages() { const uint8_t n = meetFriendCount(); return n ? (uint8_t)((n + FR_PER_PAGE - 1) / FR_PER_PAGE) : 1; }

// what we tell the others: the trainer picture and name, the creature looked after, today's guests
static void friendsProfile(MeetProfile *p) {
  memset(p, 0, sizeof(*p));
  snprintf(p->name, sizeof(p->name), "%.12s", pet.trainerName[0] ? pet.trainerName : T(S_TRAINER));
  p->avatar = pet.avatar;
  p->dex = pet.isEgg() ? 0 : (int16_t)pet.speciesId;
  p->shiny = pet.shiny ? 1 : 0;
  p->level = (uint8_t)(pet.level() < 1 ? 1 : pet.level());
  uint8_t g[ROOM_GUESTS];
  const uint8_t k = roomGuests(party.slots, PARTY_SLOTS, roomDay(), g);
  for (uint8_t i = 0; i < k && i < 2; i++) {
    p->guest[i] = party.slots[g[i]].dex;
    if (party.slots[g[i]].shiny) p->guestShiny |= (uint8_t)(1 << i);
  }
}
static uint8_t friendsFlagsLoad() {
  Preferences p;
  uint8_t v = MF_VISITS | MF_BATTLES;
  if (p.begin("tpfriend", true)) { v = p.getUChar("fl", v) & (MF_VISITS | MF_BATTLES); p.end(); }
  return v;
}
static void friendsFlagsSave(uint8_t v) {
  Preferences p;
  if (p.begin("tpfriend", false)) { p.putUChar("fl", v); p.end(); }
}

static void friendsRadioOn() {
  gMeetLive.st = &meetStoreDefault();
  friendsProfile(&gMeetLive.me);
  gMeetLive.flags = friendsFlagsLoad();
  if (!meetNowBegin(&gMeetLive)) { gMeetFail = true; gMeetRetryAt = millis() + 8000; return; }
  gMeetLive.begin();
  gMeetRadio = true;
  gMeetFail = false;
  friendsAskSeen = false;
  friendsProfileAt = millis();
}
static void friendsRadioOff() {
  if (!gMeetRadio) return;
  gMeetLive.end();
  meetNowEnd();
  gMeetRadio = false;
  gMeetFail = false;
}
void friendsClose() {
  // fork: leaving the page leaves the radio up (friendsTick takes it down when the hour is over).
  // What we had asked of someone is dropped: its answer would land on a page that is gone.
  if (gMeetRadio && gMeetLive.out != MX_NONE && !gMeetLive.battleGo) gMeetLive.cancelOut();
  if (roomVisiting()) { roomVisitSet(nullptr); roomVisitCastSet(0, nullptr, nullptr); }
  friendsOpen = false;
  friendsView = FV_LIST;
  friendsSel = -1;
  friendsConfirm = false;
}
void lanGoPick(bool host);

static void friendsEnterVisit() {
  const MeetProfile &p = gMeetLive.visitProfile;
  int16_t dex[3]; uint8_t sh[3]; uint8_t n = 0;
  if (p.dex >= 1) { dex[n] = p.dex; sh[n++] = p.shiny; }
  for (int i = 0; i < 2; i++) if (p.guest[i] >= 1) { dex[n] = p.guest[i]; sh[n++] = (p.guestShiny >> i) & 1; }
  roomVisitCastSet(n, dex, sh);
  roomVisitSet(&gMeetLive.visitRoom);
  friendsView = FV_VISIT;
}
static void friendsLeaveVisit() {
  roomVisitSet(nullptr);
  roomVisitCastSet(0, nullptr, nullptr);
  friendsView = FV_CARD;
}

// What the other side said to something we asked.
static void friendsOutDone() {
  Meet &m = gMeetLive;
  const uint8_t kind = m.out, st = m.outState;
  StrId say = S_FR_NOANSWER;
  if (st == MS_DENIED) say = m.outDeny == MD_NOT_FRIENDS ? S_FR_NOT_KNOWN : m.outDeny == MD_CLOSED ? S_FR_CLOSED : S_FR_BUSY;
  else if (st == MS_REFUSED) say = S_FR_REFUSED;
  if (kind == MX_ADD && st == MS_DONE) {
    friendsView = FV_LIST;
    friendsPage = (uint8_t)((meetFriendCount() ? meetFriendCount() - 1 : 0) / FR_PER_PAGE);
    friendsSay(T(S_FR_ADDED));
    sfxPlay(SFX_MEDAL);
  } else if (kind == MX_VISIT && st == MS_DONE && m.visitGot) {
    friendsEnterVisit();
    sfxPlay(SFX_TAP);
  } else if (kind == MX_BATTLE && st == MS_DONE) {
    return;   // the battle hand-off below takes over (cancelOut is its job)
  } else {
    friendsSay(T(say));
    sfxPlay(SFX_DENY);
  }
  m.cancelOut();
}

// Both sides said yes to a battle: off to the squad picker of the LAN fight. The radio of
// this page goes down first; the LAN pairing brings up its own.
static void friendsToBattle() {
  const bool host = gMeetLive.battleHost;
  gMeetLive.battleGo = false;
  gMeetLive.cancelOut();
  friendsClose();
  friendsRadioOff();   // the LAN pairing brings up its own radio, so this one must be down first
  lan.state = LINK_OFF;
  lanGoPick(host);
}

// A question can come to the player only where it will not interrupt something: a stop of the
// swipe row, with no menu, sheet or ceremony over it. Anything else (a fight, a minigame, the
// keyboard) lets it wait; it is answered "no answer" on the other side after twenty seconds.
static bool friendsCalm() {
  return uiTileIndex() >= 0 && !tileGroupPaused() && !pwrSheetOpen() && !pet.awaitingStarter() &&
         !pet.evolving() && !pet.hasLearnOffer() && !menuOpen && !careMenuKind && !bathUntil &&
         !kbOpen && !clockOpen && !lanOpen && !pickOpen && !battleOpen;
}
// Brings the friends page up over whichever stop is showing.
static void friendsPopUp() {
  const int g = tileGroupOf(SCR_FRIENDS);
  if (g < 0) return;
  int pos = 0;
  for (int k = 0; k < TILE_GROUP[g].n && TILE_GROUP[g].sec[k].scr != SCR_FRIENDS; k++) pos += TILE_GROUP[g].sec[k].pages;
  bagOpen = false; bagInfo = ITEM_NONE; bagGive = ITEM_NONE;
  galleryOpen = false; galleryDetail = 0;
  boxOpen = false; boxJumpOpen = false; boxDetail = partyDetail = 0;
  gFriendsPopped = true;
  friendsAskPopAt = millis();
  tileGroupGo(g, pos);
}

// Called every frame from loop(). The radio follows the hour that opening the page started,
// and the page itself while it is open.
void friendsTick(uint32_t now) {
  if (friendsOpen && !gFriendsWasOpen) {
    if (gFriendsPopped) gFriendsPopped = false;          // a question brought us here: the hour is not renewed
    else { gFriendsWin = true; gFriendsUntil = now + FR_WINDOW_MS; }
  }
  gFriendsWasOpen = friendsOpen;
  if (gFriendsWin && !friendsWindowOn(now)) gFriendsWin = false;
  const bool onUpdates = clockOpen && (clockPage == 5 || clockPage == 6);    // a Wi-Fi update check (or a clock sync) has the radio
  const bool want = (friendsOpen || gFriendsWin) && !lanOpen && !pickOpen && !battleOpen && !onUpdates;
  if (want && !gMeetRadio && (!gMeetFail || (int32_t)(now - gMeetRetryAt) >= 0)) friendsRadioOn();
  if (!want && gMeetRadio) friendsRadioOff();
  if (!want) gMeetFail = false;
  if (friendsOpen && !screenOff && now - lastInteract > FR_IDLE_MS && !gMeetLive.askPending) {
    uiTileGo(TILE_PET);   // left alone: back to the pet (the radio stays up for the hour)
    return;
  }
  if (!gMeetRadio) return;
  if (now - friendsProfileAt > 5000) { friendsProfileAt = now; friendsProfile(&gMeetLive.me); }   // a name, a level, an evolution
  meetNowPoll(now);
  gMeetLive.tick(now);
  if (gMeetLive.askPending && !friendsAskSeen) { friendsAskSeen = true; sfxPlay(SFX_MEDAL); lastInteract = now; lastRender = 0; }
  if (!gMeetLive.askPending) friendsAskSeen = false;
  if (gMeetLive.askPending && !friendsOpen && friendsCalm()) {
    if (screenOff) { screenOff = false; pet.setScreenOff(false); }
    lastInteract = now;
    friendsPopUp();
    lastRender = 0;
  }
  if (friendsOpen && gMeetLive.out != MX_NONE && gMeetLive.outState != MS_WAITING && gMeetLive.outState != MS_IDLE) friendsOutDone();
  if (gMeetLive.battleGo) friendsToBattle();
}

// A creature's picture in a box, its feet on the box's floor (the room's friends sheet did this
// for its rows; now it is shared).
static void drawDollThumb(int16_t dex, int bx, int by, int bw, int bh, int sc = 0) {   // sc 0: as large as the box allows
  uint16_t *fb = gfx->getFramebuffer();
  DollArt da;
  if (!fb || dex < 1 || !dollArt(dex, &da)) return;
  if (sc <= 0) {   // the largest whole scale that fits the box (nearest-neighbour stays crisp)
    const int cw = da.x1 - da.x0 + 1, ch = da.y1 - da.y0 + 1;
    sc = 1;
    while (sc < 4 && cw * (sc + 1) <= bw && ch * (sc + 1) <= bh - 2) sc++;
  }
  RoomDst d = roomDst(fb, LCD_WIDTH, LCD_HEIGHT, sc, bx + bw / 2 - sc * (da.x0 + da.x1) / 2, by + bh - 2 - sc * da.y1);
  d.cx0 = bx; d.cy0 = by; d.cx1 = bx + bw; d.cy1 = by + bh;
  for (int rr = da.y0; rr <= da.y1; rr++)
    for (int c = da.x0; c <= da.x1; c++) {
      const int ki = indexedKey(da.idx[rr * da.w + c], false);
      if (ki >= 0) dstPut(d, c, rr, (uint16_t)(da.pal[ki * 2] | (da.pal[ki * 2 + 1] << 8)));
    }
}
static void friendsLine(char *o, size_t n, const MeetProfile &p) {
  snprintf(o, n, "Lv.%u %s%s", (unsigned)p.level, p.dex >= 1 ? DEX_TBL[p.dex].name : "-", p.shiny ? " *" : "");
}
static const MeetNear *friendsNearOf(const uint8_t *id) {
  const int i = gMeetLive.nearIndexOf(id);
  return i >= 0 ? &gMeetLive.nearby[i] : nullptr;
}

// one trainer: picture, creature, name and what it is. The picture is 3x and the creature as large
// as its box allows (it was 2x and 1x, and a small creature beside a small head was hard to make out).
static void friendsRow(int y, const MeetProfile &p, const char *tag, bool here) {
  advCard(FR_X, y, FR_W, FR_ROW_H, UI_WHITE, UI_INK);
  drawAvatar(p.avatar, FR_X + 8, y + (FR_ROW_H - AVATAR_PX * 3) / 2, 3);
  drawDollThumb(p.dex, FR_X + 60, y + 2, 88, FR_ROW_H - 4);
  char b[32];
  friendsLine(b, sizeof(b), p);
  uiDrawTextLeft(FR_X + 154, y + 5, 22, 164, UIT_SMALL, UIT_MICRO, p.name[0] ? p.name : "?", UI_INK);
  uiDrawTextLeft(FR_X + 154, y + 27, 16, 164, UIT_MICRO, UIT_MICRO, b, UI_INK_SOFT);
  if (tag) uiDrawTextLeft(FR_X + 154, y + 42, 16, 164, UIT_MICRO, UIT_MICRO, tag, here ? UI_ACCENT : UI_INK_SOFT);
}
static void friendsButton(int x, int y, int w, int h, const char *t, bool on, bool accent) {
  advCard(x, y, w, h, on ? (accent ? UI_ACCENT : UI_WHITE) : UI_TRACK, on ? UI_INK : UI_INK_SOFT);
  uiDrawTextCenter(x + w / 2, y, h, w - 10, UIT_SMALL, UIT_MICRO, t, on ? (accent ? UI_WHITE : UI_INK) : UI_INK_SOFT);
}
static void friendsToast() {
  if (!deadlinePending(friendsMsgUntil) || !friendsMsg[0] || friendsMsgView != friendsView) return;
  const int w = uiTextWidth(UIT_SMALL, friendsMsg) + 28, y = friendsView == FV_CARD ? 372 : 262;
  advCard(CX - w / 2, y, w, 30, UI_INK, UI_INK);
  uiDrawTextCenter(CX, y, 30, w - 12, UIT_SMALL, UIT_MICRO, friendsMsg, UI_WHITE);
}
static void friendsFrame(const char *title) {
  gfx->fillScreen(RGB565_BLACK);
  gfx->fillCircle(CX, CY, 231, UI_BG_DAY);
  drawTitlePill(title);
}

// someone asked us something: a yes or a no, on top of whatever is showing
#define FR_ASK_Y 150
static void friendsAskDraw() {
  Meet &m = gMeetLive;
  advCard(58, FR_ASK_Y, 350, 190, UI_WHITE, UI_INK);
  drawAvatar(m.askP.avatar, 84, FR_ASK_Y + 18, 3);
  drawDollThumb(m.askP.dex, 150, FR_ASK_Y + 8, 72, 66, 2);
  char b[56];
  snprintf(b, sizeof(b), T(m.askKind == MT_BATTLE ? S_FR_WANTS_BATTLE : S_FR_WANTS_FRIEND), m.askP.name);
  char l[32];
  friendsLine(l, sizeof(l), m.askP);
  uiDrawTextLeft(232, FR_ASK_Y + 20, 20, 160, UIT_SMALL, UIT_MICRO, m.askP.name, UI_INK);
  uiDrawTextLeft(232, FR_ASK_Y + 44, 16, 160, UIT_MICRO, UIT_MICRO, l, UI_INK_SOFT);
  uiDrawTextCenter(CX, FR_ASK_Y + 84, 24, 320, UIT_SMALL, UIT_MICRO, b, UI_INK);
  friendsButton(84, FR_ASK_Y + 124, 140, 48, T(S_YES), true, true);
  friendsButton(242, FR_ASK_Y + 124, 140, 48, T(S_NO), true, false);
}
static bool friendsAskTap(int16_t x, int16_t y) {
  Meet &m = gMeetLive;
  if (!m.askPending) return false;
  if (friendsAskPopAt && millis() - friendsAskPopAt < 700) return true;   // it came up by itself: not under a finger already on its way
  if (y >= FR_ASK_Y + 118 && y <= FR_ASK_Y + 180) {
    bool yes = x < CX;
    if (yes && m.askKind == MT_REQ && meetFriendIndex(m.askId) < 0 && meetFriendCount() >= MEET_FRIENDS_MAX) {
      friendsSay(T(S_FR_FULL)); yes = false;
    }
    m.answer(yes, millis());
    if (yes && m.askKind == MT_REQ) friendsPage = (uint8_t)((meetFriendCount() ? meetFriendCount() - 1 : 0) / FR_PER_PAGE);
    sfxPlay(yes ? SFX_MEDAL : SFX_TAP);
  }
  lastRender = 0;
  return true;   // the question has the whole screen until it is answered
}

static void friendsRenderList() {
  friendsFrame(T(S_FRIENDS));
  const uint8_t n = meetFriendCount(), pages = friendsPages();
  if (friendsPage >= pages) friendsPage = pages - 1;
  if (gMeetFail) uiDrawTextCenter(CX, 79, 16, 320, UIT_MICRO, UIT_MICRO, T(S_FR_RADIO), UI_INK_SOFT);
  else if (gMeetRadio && friendsWindowOn(millis())) {   // how long the network stays open after leaving the page
    char o[40];
    snprintf(o, sizeof(o), T(S_FR_OPEN_FMT), (unsigned)(((uint32_t)(gFriendsUntil - millis()) + 59999UL) / 60000UL));
    uiDrawTextCenter(CX, 79, 16, 320, UIT_MICRO, UIT_MICRO, o, UI_INK_SOFT);
  }
  if (!n) {
    uiDrawTextCenter(CX, 150, 30, 320, UIT_SMALL, UIT_MICRO, T(S_FR_NONE), UI_INK);
    uiDrawTextCenter(CX, 190, 40, 300, UIT_MICRO, UIT_MICRO, T(S_FR_NONE_HINT), UI_INK_SOFT);
  }
  for (uint8_t r = 0; r < FR_PER_PAGE; r++) {
    const uint8_t i = (uint8_t)(friendsPage * FR_PER_PAGE + r);
    const MeetFriend *f = meetFriendAt(i);
    if (!f) break;
    const MeetNear *nr = gMeetRadio ? friendsNearOf(f->id) : nullptr;
    friendsRow(FR_ROW_Y + r * FR_ROW_STEP, nr ? nr->p : f->p, T(nr ? S_FR_HERE : S_FR_AWAY), nr != nullptr);
  }
  const bool full = n >= MEET_FRIENDS_MAX;
  friendsButton(CX - 70, FR_CTL_Y, 140, 44, T(S_FR_ADD), !full && gMeetRadio, true);
  if (pages > 1) {
    friendsButton(FR_X + 4, FR_CTL_Y, 52, 44, "<", friendsPage > 0, false);
    friendsButton(FR_X + FR_W - 56, FR_CTL_Y, 52, 44, ">", friendsPage + 1 < pages, false);
  }
  const uint8_t fl = gMeetLive.flags;
  friendsButton(FR_X + 8, FR_CHIP_Y, 150, 40, T(fl & MF_VISITS ? S_FR_VISITS_ON : S_FR_VISITS_OFF), fl & MF_VISITS, false);
  friendsButton(FR_X + FR_W - 158, FR_CHIP_Y, 150, 40, T(fl & MF_BATTLES ? S_FR_BATTLES_ON : S_FR_BATTLES_OFF), fl & MF_BATTLES, false);
}
static void friendsRenderAdd() {
  friendsFrame(T(S_FR_ADD));
  int r = 0;
  for (int i = 0; i < MEET_NEAR_MAX && r < FR_PER_PAGE; i++) {
    const MeetNear &x = gMeetLive.nearby[i];
    if (!x.used || meetFriendIndex(x.id) >= 0) continue;
    friendsRow(FR_ROW_Y + r * FR_ROW_STEP, x.p, nullptr, true);
    r++;
  }
  if (!r) uiDrawTextCenter(CX, 190, 40, 320, UIT_SMALL, UIT_MICRO, T(S_FR_LOOKING), UI_INK_SOFT);
  if (gMeetLive.out == MX_ADD) {
    advCard(70, 296, 326, 50, UI_WHITE, UI_ACCENT);
    uiDrawTextCenter(CX, 296, 50, 300, UIT_SMALL, UIT_MICRO, T(S_FR_WAITING), UI_INK);
  }
}
static void friendsRenderCard() {
  const MeetFriend *f = meetFriendAt((uint8_t)friendsSel);
  if (!f) { friendsView = FV_LIST; return; }
  const MeetNear *nr = gMeetRadio ? friendsNearOf(f->id) : nullptr;
  const MeetProfile &p = nr ? nr->p : f->p;
  friendsFrame(p.name[0] ? p.name : "?");
  drawAvatar(p.avatar, 100, 80, 5);
  drawDollThumb(p.dex, 236, 70, 130, 100, 3);
  char b[32];
  friendsLine(b, sizeof(b), p);
  uiDrawTextCenter(CX, 176, 22, 300, UIT_SMALL, UIT_MICRO, b, UI_INK);
  uiDrawTextCenter(CX, 200, 20, 300, UIT_MICRO, UIT_MICRO, T(nr ? S_FR_HERE : S_FR_AWAY), nr ? UI_ACCENT : UI_INK_SOFT);
  const bool busy = gMeetLive.out != MX_NONE;
  const bool canVisit = nr && (nr->flags & MF_VISITS) && !busy;
  const bool canBattle = nr && (nr->flags & MF_BATTLES) && !busy;
  friendsButton(84, 226, 298, 44, T(S_FR_VISIT), canVisit, true);
  friendsButton(84, 276, 298, 44, T(S_FR_BATTLE), canBattle, false);
  friendsButton(150, 328, 166, 40, T(S_FR_REMOVE), !busy, false);
  if (busy) {
    advCard(70, 370, 326, 30, UI_WHITE, UI_ACCENT);
    uiDrawTextCenter(CX, 370, 30, 300, UIT_MICRO, UIT_MICRO, T(S_FR_WAITING), UI_INK);
  }
  if (friendsConfirm) {
    advCard(58, 170, 350, 150, UI_WHITE, UI_INK);
    char q[40];
    snprintf(q, sizeof(q), T(S_FR_REMOVE_Q), p.name);
    uiDrawTextCenter(CX, 188, 30, 320, UIT_SMALL, UIT_MICRO, q, UI_INK);
    friendsButton(84, 244, 140, 48, T(S_YES), true, true);
    friendsButton(242, 244, 140, 48, T(S_NO), true, false);
  }
}
static void friendsRenderVisit() {
  renderRoom();   // the visitor's view: roomVisitSet() has made room() theirs (see renderRoom)
}
void renderFriends() {
  if (friendsView == FV_VISIT && !gMeetLive.askPending) { friendsRenderVisit(); return; }
  if (gMeetLive.askPending) friendsFrame(T(S_FRIENDS));   // a question has the whole screen
  else if (friendsView == FV_ADD) friendsRenderAdd();
  else if (friendsView == FV_CARD) friendsRenderCard();
  else friendsRenderList();
  friendsToast();
  if (gMeetLive.askPending) friendsAskDraw();
  else uiDrawBackPill(RM_BACK_Y);
  uiChrome();
  gfx->flush();
}

void friendsBack() {
  if (gMeetLive.askPending) return;
  sfxPlay(SFX_TAP);
  lastRender = 0;
  if (friendsConfirm) { friendsConfirm = false; return; }
  if (friendsView == FV_VISIT) { friendsLeaveVisit(); return; }
  if (gMeetLive.out != MX_NONE) { gMeetLive.cancelOut(); return; }
  if (friendsView == FV_ADD || friendsView == FV_CARD) { friendsView = FV_LIST; friendsSel = -1; return; }
  uiTileGo(TILE_PET);
}

void friendsTap(int16_t x, int16_t y) {
  lastInteract = millis();
  if (friendsAskTap(x, y)) return;
  Meet &m = gMeetLive;
  const uint32_t now = millis();
  if (friendsView == FV_VISIT) {
    if (y >= RM_BACK_Y - 2) friendsBack();
    return;
  }
  if (y >= RM_BACK_Y - 2) { friendsBack(); return; }   // the back pill: one level up
  if (friendsView == FV_ADD) {
    if (m.out != MX_NONE) return;
    int r = 0;
    for (int i = 0; i < MEET_NEAR_MAX && r < FR_PER_PAGE; i++) {
      const MeetNear &nr = m.nearby[i];
      if (!nr.used || meetFriendIndex(nr.id) >= 0) continue;
      if (inBox(x, y, FR_X, FR_ROW_Y + r * FR_ROW_STEP, FR_W, FR_ROW_H)) {
        if (m.askToBeFriends((uint8_t)i, now)) sfxPlay(SFX_TAP);
        lastRender = 0;
        return;
      }
      r++;
    }
    return;
  }
  if (friendsView == FV_CARD) {
    const MeetFriend *f = meetFriendAt((uint8_t)friendsSel);
    if (!f) { friendsView = FV_LIST; return; }
    if (friendsConfirm) {
      if (inBox(x, y, 84, 244, 140, 60)) {   // YES
        meetFriendRemove((uint8_t)friendsSel);
        friendsConfirm = false; friendsView = FV_LIST; friendsSel = -1;
        sfxPlay(SFX_TAP);
      } else if (inBox(x, y, 242, 244, 140, 60)) { friendsConfirm = false; sfxPlay(SFX_TAP); }
      lastRender = 0;
      return;
    }
    if (m.out != MX_NONE) return;
    const MeetNear *nr = friendsNearOf(f->id);
    if (inBox(x, y, 84, 222, 298, 52)) {
      if (!nr) friendsSay(T(S_FR_AWAY));
      else if (!(nr->flags & MF_VISITS)) friendsSay(T(S_FR_CLOSED));
      else if (m.askToVisit((uint8_t)friendsSel, now)) { sfxPlay(SFX_TAP); return; }
      sfxPlay(SFX_DENY);
    } else if (inBox(x, y, 84, 276, 298, 48)) {
      if (!nr) friendsSay(T(S_FR_AWAY));
      else if (!(nr->flags & MF_BATTLES)) friendsSay(T(S_FR_CLOSED));
      else if (m.askToBattle((uint8_t)friendsSel, now)) { sfxPlay(SFX_TAP); return; }
      sfxPlay(SFX_DENY);
    } else if (inBox(x, y, 150, 326, 166, 48)) {
      friendsConfirm = true;
      sfxPlay(SFX_TAP);
    }
    lastRender = 0;
    return;
  }
  // the list
  if (inBox(x, y, FR_X, FR_CTL_Y - 4, 56, 52) && friendsPages() > 1 && friendsPage > 0) { friendsPage--; sfxPlay(SFX_TAP); lastRender = 0; return; }
  if (inBox(x, y, FR_X + FR_W - 60, FR_CTL_Y - 4, 56, 52) && friendsPage + 1 < friendsPages()) { friendsPage++; sfxPlay(SFX_TAP); lastRender = 0; return; }
  if (inBox(x, y, CX - 74, FR_CTL_Y - 4, 148, 52)) {
    if (meetFriendCount() >= MEET_FRIENDS_MAX) { friendsSay(T(S_FR_FULL)); sfxPlay(SFX_DENY); }
    else if (!gMeetRadio) { friendsSay(T(S_FR_RADIO)); sfxPlay(SFX_DENY); }
    else { friendsView = FV_ADD; sfxPlay(SFX_TAP); }
    lastRender = 0;
    return;
  }
  if (y >= FR_CHIP_Y - 4 && y < RM_BACK_Y - 2) {   // VISITS / BATTLES on or off
    m.flags ^= x < CX ? MF_VISITS : MF_BATTLES;
    friendsFlagsSave(m.flags);
    sfxPlay(SFX_TAP);
    lastRender = 0;
    return;
  }
  for (uint8_t r = 0; r < FR_PER_PAGE; r++) {
    const uint8_t i = (uint8_t)(friendsPage * FR_PER_PAGE + r);
    if (i >= meetFriendCount()) break;
    if (inBox(x, y, FR_X, FR_ROW_Y + r * FR_ROW_STEP, FR_W, FR_ROW_H)) {
      friendsSel = (int8_t)i; friendsConfirm = false; friendsView = FV_CARD;
      sfxPlay(SFX_TAP);
      lastRender = 0;
      return;
    }
  }
}

bool gMeetAskUp() { return gMeetRadio && gMeetLive.askPending; }
const MeetProfile &friendsVisitProfile() { return gMeetLive.visitProfile; }

static void crumbDrop() {
  gCrumbMagic = CRUMB_MAGIC;
  gCrumbScreen = uiCurrentScreen();
  gCrumbHeap = ESP.getFreeHeap();
}

static const char *resetReasonName(int r) {
  switch (r) {
    case ESP_RST_POWERON:  return "power on";
    case ESP_RST_EXT:      return "reset pin";
    case ESP_RST_SW:       return "software (our own restart)";
    case ESP_RST_PANIC:    return "PANIC -- a crash";
    case ESP_RST_INT_WDT:  return "INTERRUPT WATCHDOG";
    case ESP_RST_TASK_WDT: return "TASK WATCHDOG -- something blocked too long";
    case ESP_RST_WDT:      return "watchdog";
    case ESP_RST_BROWNOUT: return "BROWNOUT -- the supply sagged";
    case ESP_RST_DEEPSLEEP: return "deep sleep";
    default: return "unknown";
  }
}

// Printed once at boot. On a clean start it is one line; after a crash it says
// which screen was up and how much heap was left, which is the whole point.
void bootReport() {
  int r = (int)esp_reset_reason();
  bool bad = (r == ESP_RST_PANIC || r == ESP_RST_INT_WDT ||
              r == ESP_RST_TASK_WDT || r == ESP_RST_WDT || r == ESP_RST_BROWNOUT);
  Serial.printf("boot: reset=%s heap=%u psram=%u\n", resetReasonName(r),
                (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getFreePsram());
  if (bad && gCrumbMagic == CRUMB_MAGIC) {
    Serial.printf("CRASH: it died on the '%s' screen with heap=%u\n",
                  gCrumbScreen < SCR_COUNT ? SCREEN_NAME[gCrumbScreen] : "?",
                  (unsigned)gCrumbHeap);
  } else if (bad) {
    Serial.println("CRASH: no breadcrumb (RTC memory was lost too)");
  }
  gCrumbMagic = 0;   // one report per crash, not on every later boot
}

// Dark on purpose: it can sit on an AMOLED for the length of a whole install.
void renderTransfer() {
  gfx->fillScreen(RGB565_BLACK);
  gfx->setTextColor(UI_INK_NIGHT);
  gfx->setTextSize(2);
  gfx->setCursor(CX - (int)strlen(T(S_XFER)) * 6, 160);
  gfx->print(T(S_XFER));
  char n[32];
  snprintf(n, sizeof(n), T(S_XFER_FMT), (unsigned)sdTransferFiles);
  gfx->setTextSize(3);
  gfx->setCursor(CX - (int)strlen(n) * 9, 212);
  gfx->print(n);
  gfx->setTextColor(UI_SCROLL_NIGHT);
  gfx->setTextSize(2);
  gfx->setCursor(CX - (int)strlen(T(S_XFER_HINT)) * 6, 290);
  gfx->print(T(S_XFER_HINT));
  gfx->flush();
}

// ---------- fork: the standby clock (standby.h) ----------
// Each lit cell of a glyph is a rounded square a little smaller than its cell.
static void standbyDigits(const char *t, int x, int y, int cell, uint16_t col) {
  const int dot = cell - 1, r = dot / 4;
  for (; *t; t++) {
    if (*t == ':') {
      gfx->fillRoundRect(x, y + 2 * cell, dot, dot, r, col);
      gfx->fillRoundRect(x, y + 4 * cell, dot, dot, r, col);
      x += 2 * cell;
      continue;
    }
    if (*t < '0' || *t > '9') { x += (STANDBY_GLYPH_W + 1) * cell; continue; }
    const uint8_t *g = STANDBY_GLYPH[*t - '0'];
    for (int row = 0; row < STANDBY_GLYPH_H; row++)
      for (int c = 0; c < STANDBY_GLYPH_W; c++)
        if (g[row] & (0x10 >> c)) gfx->fillRoundRect(x + c * cell, y + row * cell, dot, dot, r, col);
    x += (STANDBY_GLYPH_W + 1) * cell;
  }
}

#define STANDBY_INK C565(0xEC, 0xEF, 0xF4)
#define STANDBY_DIM C565(0x8E, 0x95, 0xA6)
uint16_t standbyInkColor(uint8_t ink) {
  switch (ink) {
    case SB_INK_TYPE:
      if (!pet.isEgg() && pet.speciesId >= 1 && pet.speciesId <= DEX_COUNT)
        return lerp565(typeColor(DEX_TBL[pet.speciesId].type1), STANDBY_INK, 1, 3);
      return STANDBY_INK;
    case SB_INK_AMBER: return C565(0xFF, 0xB8, 0x4D);
    case SB_INK_MINT:  return C565(0x7E, 0xF0, 0xC2);
    case SB_INK_BLUE:  return C565(0x82, 0xBC, 0xFF);
    case SB_INK_ROSE:  return C565(0xFF, 0x96, 0xB9);
    default:           return STANDBY_INK;
  }
}
static void sbFrame(SbFrame &f, bool shift) {
  f.now = millis();
  f.e = pet.lastSeenEpoch ? pet.lastSeenEpoch : rtcEpoch();
  f.have = f.e != 0;
  f.dx = f.dy = 0;
  if (shift) standbyShift(f.e / 60, &f.dx, &f.dy);
  f.day = f.e / 86400;
  f.hour = (int)((f.e / 3600) % 24);
  f.minute = (int)((f.e / 60) % 60);
  f.ink = standbyInkColor(gStandbyInk);
  f.dim = gStandbyInk == SB_INK_WHITE ? STANDBY_DIM : lerp565(f.ink, RGB565_BLACK, 2, 5);
  f.faint = lerp565(f.ink, RGB565_BLACK, 7, 8);
}
// "WED  9 DEC", in the language's own names
static void sbDateLine(char *out, size_t n, const SbFrame &f) {
  int yy, mm, dd;
  standbyCivil(f.day, &yy, &mm, &dd);
  snprintf(out, n, "%s  %d %s", T((StrId)(S_WD_SUN + standbyWeekday(f.day))), dd, T((StrId)(S_MO_JAN + mm - 1)));
}
// The time in dot digits, centred on cx, with AM / PM after it in 12 h.
static void sbTimeDots(int cx, int y, int cell, const SbFrame &f) {
  char tt[8];
  bool pm = false;
  clockText(tt, sizeof(tt), f.hour, f.minute, gClock24, &pm);
  const bool big = cell >= 10;
  const int tw = standbyTextCells(tt) * cell, ah = big ? 26 : 20;
  const int apw = gClock24 ? 0 : uiTextWidth(big ? UIT_MID : UIT_SMALL, "PM") + cell;
  const int x0 = cx - (tw + apw) / 2;
  standbyDigits(tt, x0, y, cell, f.ink);
  if (!gClock24)
    uiDrawTextLeft(x0 + tw + cell, y + STANDBY_GLYPH_H * cell - ah, ah, apw, big ? UIT_MID : UIT_SMALL,
                   UIT_TINY, pm ? "PM" : "AM", f.dim);
}
// The creature (asleep if it is), or its egg, or nobody while it is away.
static void sbCreature(int cx, int ground, uint8_t scale, uint16_t zoom, uint16_t maxPx, uint8_t act, uint32_t now) {
  if (pet.isEgg()) {
    const int s = scale * zoom / 100;
    drawMap(SPR_EGG, SPRITE_H, cx - 16 * s, ground - 32 * s, s, false);
    return;
  }
  if (!pmd.loaded || pet.advActive(advNow())) return;
  uint8_t a = (pet.sleeping && pmd.has(PMD_SLEEP)) ? PMD_SLEEP : act;
  if (!pmd.has(a)) a = PMD_IDLE;
  drawPmdActZ(pmd, a, cx, ground, now, true, false, scale, zoom, maxPx);
}
static inline int sbPolarX(int cx, float deg, int r) { return cx + (int)lroundf(sinf(deg * 0.0174533f) * r); }
static inline int sbPolarY(int cy, float deg, int r) { return cy - (int)lroundf(cosf(deg * 0.0174533f) * r); }
// A hand: a thick line with round ends.
static void sbHand(int x0, int y0, int x1, int y1, int w, uint16_t c) {
  const float vx = (float)(x1 - x0), vy = (float)(y1 - y0), len = sqrtf(vx * vx + vy * vy);
  if (len < 1) return;
  const int nx = (int)lroundf(-vy / len * w / 2), ny = (int)lroundf(vx / len * w / 2);
  gfx->fillTriangle(x0 + nx, y0 + ny, x1 + nx, y1 + ny, x1 - nx, y1 - ny, c);
  gfx->fillTriangle(x0 + nx, y0 + ny, x1 - nx, y1 - ny, x0 - nx, y0 - ny, c);
  gfx->fillCircle(x0, y0, w / 2, c);
  gfx->fillCircle(x1, y1, w / 2, c);
}

// DOTS: the first face.
static void sbFaceDots(const SbFrame &f) {
  if (f.have) {
    char dl[32];
    sbDateLine(dl, sizeof(dl), f);
    uiDrawTextCenter(CX + f.dx, 112 + f.dy, 26, 320, UIT_MID, UIT_SMALL, dl, f.dim);
    sbTimeDots(CX + f.dx, 146 + f.dy, 12, f);
  }
  sbCreature(CX + f.dx, 380 + f.dy, 3, 100, 0, PMD_IDLE, f.now);
}

// DIAL: the round screen is the dial. Sixty ticks round the rim (the quarters
// biggest), the weekday and day under 12, the creature below the middle, and
// the hands over everything so the time always reads.
static void sbFaceDial(const SbFrame &f) {
  const int cx = CX + f.dx, cy = CY + f.dy;
  for (int i = 0; i < 60; i++) {
    const int x = sbPolarX(cx, i * 6.0f, 212), y = sbPolarY(cy, i * 6.0f, 212);
    if (i % 15 == 0) gfx->fillCircle(x, y, 6, f.ink);
    else if (i % 5 == 0) gfx->fillCircle(x, y, 4, f.dim);
    else gfx->fillCircle(x, y, 1, f.faint);
  }
  sbCreature(cx, cy + 168, 3, 100, 0, PMD_IDLE, f.now);
  if (!f.have) return;
  {
    int yy, mm, dd;
    standbyCivil(f.day, &yy, &mm, &dd);
    char b[24];
    snprintf(b, sizeof(b), "%s %d", T((StrId)(S_WD_SUN + standbyWeekday(f.day))), dd);
    uiDrawTextCenter(cx, cy - 132, 24, 200, UIT_SMALL, UIT_TINY, b, f.dim);
  }
  int hd, md;
  standbyHandsDeg(f.hour, f.minute, &hd, &md);
  sbHand(sbPolarX(cx, md + 180.0f, 20), sbPolarY(cy, md + 180.0f, 20), sbPolarX(cx, md, 176), sbPolarY(cy, md, 176), 7, f.ink);
  sbHand(cx, cy, sbPolarX(cx, hd, 112), sbPolarY(cy, hd, 112), 13, f.ink);
  gfx->fillCircle(cx, cy, 10, f.ink);
  gfx->fillCircle(cx, cy, 4, RGB565_BLACK);
}

// ORBIT: a ring of sixty minutes, the passed ones lit, and the creature walking
// it -- one step a minute, so it is the minute hand (and never sits still on
// the same pixels). The time and the date in the middle.
static void sbFaceOrbit(const SbFrame &f) {
  const int cx = CX + f.dx, cy = CY + f.dy, R = 176;
  const int m = f.have ? f.minute : 0;
  for (int i = 0; i < 60; i++) {
    const int x = sbPolarX(cx, i * 6.0f, R), y = sbPolarY(cy, i * 6.0f, R);
    const bool past = i <= m, major = i % 5 == 0;
    gfx->fillCircle(x, y, major ? (past ? 4 : 2) : (past ? 2 : 1), past ? (major ? f.ink : f.dim) : f.faint);
  }
  if (f.have) {
    sbTimeDots(cx, cy - 52, 10, f);
    char dl[32];
    sbDateLine(dl, sizeof(dl), f);
    uiDrawTextCenter(cx, cy + 34, 24, 240, UIT_SMALL, UIT_TINY, dl, f.dim);
  }
  // on the ring, its middle on the line; facing the way it walks (clockwise)
  const int px = sbPolarX(cx, m * 6.0f, R), py = sbPolarY(cy, m * 6.0f, R);
  const uint8_t walk = (m < 15 || m >= 45) ? PMD_WALKR : PMD_WALKL;
  sbCreature(px, py + 34, 2, 100, 0, walk, f.now);
}

// SKY: a horizon, the creature standing on it, and over it the sun by day (6:00
// to 18:00) or the moon and a few stars by night, along a dotted arc, rising on
// the left and setting on the right. The time under the horizon.
static void sbFaceSky(const SbFrame &f) {
  const int cx = CX + f.dx, hy = CY + 70 + f.dy, R = 182;
  int pmil = 500;
  const bool day = f.have ? standbySkyPos(f.hour, f.minute, &pmil) : true;
  if (!day) {   // the same stars every night: a fixed little generator
    uint32_t s = 0x2545F491u;
    for (int i = 0; i < 30; i++) {
      s = s * 1664525u + 1013904223u;
      const int sx = (int)(s >> 8) % 400 - 200, sy = (int)(s >> 20) % 200 + 20;
      if (sx * sx + (hy - sy - CY) * (hy - sy - CY) > 205 * 205) continue;
      gfx->fillRect(cx + sx, hy - sy, (i % 4) ? 1 : 2, (i % 4) ? 1 : 2, (i % 3) ? f.faint : f.dim);
    }
  }
  for (int a = 0; a <= 180; a += 12)   // the path
    gfx->fillCircle(cx - (int)lroundf(cosf(a * 0.0174533f) * R), hy - (int)lroundf(sinf(a * 0.0174533f) * R), 1, f.faint);
  const float th = 3.14159f * pmil / 1000.0f;
  const int bx = cx - (int)lroundf(cosf(th) * R), by = hy - (int)lroundf(sinf(th) * R);
  if (day) {
    const uint16_t sun = C565(0xFF, 0xC4, 0x57), ray = C565(0x9C, 0x74, 0x30);
    for (int k = 0; k < 8; k++)
      gfx->drawLine(sbPolarX(bx, k * 45.0f, 23), sbPolarY(by, k * 45.0f, 23), sbPolarX(bx, k * 45.0f, 29), sbPolarY(by, k * 45.0f, 29), ray);
    gfx->fillCircle(bx, by, 16, sun);
  } else {
    gfx->fillCircle(bx, by, 15, C565(0xE2, 0xE6, 0xEE));
    gfx->fillCircle(bx + 7, by - 5, 13, RGB565_BLACK);   // a crescent
  }
  {
    const int half = uiSafeHalfWidthFor(hy, hy + 1) - 6;
    gfx->drawFastHLine(cx - half, hy, 2 * half, f.dim);
    for (int x = cx - half + 10; x < cx + half - 10; x += 22) gfx->drawFastHLine(x, hy + 7, 8, f.faint);
  }
  sbCreature(cx, hy, 3, 100, 0, PMD_IDLE, f.now);
  if (f.have) {
    sbTimeDots(cx, hy + 22, 8, f);
    char dl[32];
    sbDateLine(dl, sizeof(dl), f);
    uiDrawTextCenter(cx, hy + 88, 22, 240, UIT_SMALL, UIT_TINY, dl, f.dim);
  }
}

// LCD: seven-segment digits over the ghosts of their unlit segments, like an
// old handheld's screen; AM / PM as two indicators, the weekdays in a row with
// today lit, and the creature below.
static void sbSeg7(int x, int y, int w, int h, int t, uint8_t bits, uint16_t on, uint16_t off) {
  const int r = t / 3, vh = h / 2 - 3 * t / 2 - 2;
  const int rects[7][4] = {
    { x + t, y, w - 2 * t, t },                                  // a
    { x + w - t, y + t + 1, t, vh },                             // b
    { x + w - t, y + h / 2 + t / 2 + 1, t, vh },                 // c
    { x + t, y + h - t, w - 2 * t, t },                          // d
    { x, y + h / 2 + t / 2 + 1, t, vh },                         // e
    { x, y + t + 1, t, vh },                                     // f
    { x + t, y + h / 2 - t / 2, w - 2 * t, t },                  // g
  };
  for (int s = 0; s < 7; s++)
    gfx->fillRoundRect(rects[s][0], rects[s][1], rects[s][2], rects[s][3], r, (bits >> s) & 1 ? on : off);
}
static void sbFaceLcd(const SbFrame &f) {
  const int cx = CX + f.dx, cy = CY + f.dy;
  // the weekdays, today lit
  {
    const int wd = f.have ? standbyWeekday(f.day) : -1, step = 52;
    uint8_t tier = UIT_SMALL;   // one size for all seven, the largest they all fit
    for (int d = 0; d < 7; d++)
      while (tier > UIT_MICRO && uiTextWidth(tier, T((StrId)(S_WD_SUN + d))) > step - 6) tier--;
    for (int d = 0; d < 7; d++)
      uiDrawTextCenter(cx + (d - 3) * step, cy - 136, 20, step - 4, tier, UIT_MICRO,
                       T((StrId)(S_WD_SUN + d)), d == wd ? f.ink : f.faint);
  }
  char tt[8] = "88:88";
  bool pm = false;
  if (f.have) {
    char raw[8];
    clockText(raw, sizeof(raw), f.hour, f.minute, gClock24, &pm);
    snprintf(tt, sizeof(tt), "%5s", raw);   // 12 h's "1:05" keeps the first digit's place, blank
  }
  const int w = 54, h = 100, t = 11, gap = 13, colW = 12;
  const int ind = gClock24 ? 0 : 40;
  const int tw = 4 * w + colW + 4 * gap;
  int x = cx - (tw + ind) / 2 + ind;
  const int y = cy - 92;
  if (!gClock24) {
    uiDrawTextCenter(x - ind / 2 - 4, y + 10, 20, 40, UIT_SMALL, UIT_MICRO, "AM", f.have && !pm ? f.ink : f.faint);
    uiDrawTextCenter(x - ind / 2 - 4, y + h - 30, 20, 40, UIT_SMALL, UIT_MICRO, "PM", f.have && pm ? f.ink : f.faint);
  }
  for (const char *c = tt; *c; c++) {
    if (*c == ':') {
      const uint16_t cc = f.have ? f.ink : f.faint;
      gfx->fillRoundRect(x, y + h / 3 - colW / 2, colW, colW, 3, cc);
      gfx->fillRoundRect(x, y + 2 * h / 3 - colW / 2, colW, colW, 3, cc);
      x += colW + gap;
      continue;
    }
    const uint8_t bits = (*c >= '0' && *c <= '9' && f.have) ? STANDBY_SEG7[*c - '0'] : 0;
    sbSeg7(x, y, w, h, t, bits, f.ink, f.faint);
    x += w + gap;
  }
  if (f.have) {
    int yy, mm, dd;
    standbyCivil(f.day, &yy, &mm, &dd);
    char b[24];
    snprintf(b, sizeof(b), "%d %s %d", dd, T((StrId)(S_MO_JAN + mm - 1)), yy);
    uiDrawTextCenter(cx, y + h + 16, 22, 240, UIT_SMALL, UIT_TINY, b, f.dim);
  }
  sbCreature(cx, cy + 160, 3, 100, 0, PMD_IDLE, f.now);
}

// PORTRAIT: the creature as big as it will go, the time small above it and the
// date under its feet.
static void sbFacePortrait(const SbFrame &f) {
  const int cx = CX + f.dx;
  if (f.have) sbTimeDots(cx, 50 + f.dy, 7, f);
  sbCreature(cx, 358 + f.dy, pet.isEgg() ? 5 : 4, pet.isEgg() ? 100 : 200, 264, PMD_IDLE, f.now);
  if (f.have) {
    char dl[32];
    sbDateLine(dl, sizeof(dl), f);
    uiDrawTextCenter(cx, 368 + f.dy, 22, 260, UIT_SMALL, UIT_TINY, dl, f.dim);
  }
}

// The face chosen in Settings > CLOCK > STYLE, on black. shift: the minute's
// burn-in shift (off in the picker, so it stays still while you choose).
void renderStandbyFace(bool shift) {
  SbFrame f;
  sbFrame(f, shift);
  gfx->fillScreen(RGB565_BLACK);
  switch (gStandbyFace) {
    case SB_FACE_DIAL:     sbFaceDial(f); break;
    case SB_FACE_ORBIT:    sbFaceOrbit(f); break;
    case SB_FACE_SKY:      sbFaceSky(f); break;
    case SB_FACE_LCD:      sbFaceLcd(f); break;
    case SB_FACE_PORTRAIT: sbFacePortrait(f); break;
    default:               sbFaceDots(f); break;
  }
}
// The whole screen while it is up. Everything moves with standbyShift() each minute.
void renderStandby() {
  renderStandbyFace(true);
  gfx->flush();
}

void render() {
  crumbDrop();   // so a crash can name the screen it happened on
  gStandbyOn = false;   // fork: set again below while the standby clock is up
  standbyGoHome(millis());   // fork: on the charger, an idle stop goes back to the pet (and its clock)
  if (transferMode()) {
    renderTransfer();
    return;
  }
  if (pet.awaitingStarter()) {  // primera partida: region y luego inicial
    if (!starterRegionDone) renderRegionPick(RPICK_FOR_START);
    else renderStarterSelect();
    return;
  }
  if (cmdrOpen) { cmdrRender(); return; }   // fork: COMMANDER
  if (cmdrSetupOpen) { renderCmdrSetupScreen(); return; }
  if (evoPickOpen) {
    renderEvoPick();
    return;
  }
  if (galleryOpen) {
    if (galleryPick) { renderRegionPick(RPICK_FOR_DEX); return; }
    renderGallery();
    return;
  }
  if (movePickOpen) {
    renderMovePick();
    return;
  }
  if (partyOpen) {
    if (boxOpen) {
      if (boxDetail) renderBoxDetail();
      else renderBox();
    } else if (partyDetail) renderPartyDetail();
    else renderParty();
    return;
  }
  if (gameOpen) {
    renderGame();
    return;
  }
  if (bagOpen) {
    renderBag();
    return;
  }
  if (sackOpen) {
    renderSack();
    return;
  }
  if (spdOpen) {
    renderSpeed();
    return;
  }
  if (forkGameOpen()) {
    renderForkGame();
    return;
  }
  if (trainOpen) {
    renderTrain();
    return;
  }
  if (jukeOpen) {
    renderJukebox();
    return;
  }
  if (kbOpen) {
    renderKeyboard();
    return;
  }
  if (clockOpen) {
    renderClock();
    return;
  }
  if (battleOpen) {
    btlLinkPoll();
    renderBattle();
    return;
  }
  if (pickOpen) {
    renderPick();
    return;
  }
  if (lanOpen) {
    renderLan();
    return;
  }
  if (exploreOpen) {
    renderExplore();
    return;
  }
  if (advOpen) {
    renderAdventure();
    return;
  }
  if (towerOpen) { renderTower(); return; }      // fork
  if (chalOpen) { renderChallenge(); return; }   // fork
  if (heldOpen) { renderHeld(); return; }        // fork
  if (friendsOpen) { renderFriends(); return; }  // fork
  if (martOpen) { renderMart(); return; }        // fork
  if (roomOpen) { renderRoom(); return; }        // fork
  if (gymOpen) {
    if (gymPick) renderGymPick();
    else renderGyms();
    return;
  }
  if (playerOpen) {
    if (avatarPickOpen) renderAvatarPick();   // fork
    else renderPlayer();
    return;
  }
  if (medalsOpen) {
    renderMedals();
    return;
  }
  if (pet.hasLearnOffer()) {
    renderLearn();
    return;
  }
  if (cardOpen) {
    renderCard();
    return;
  }
  // fork: plugged in and left alone on the home screen: the standby clock
  {
    const StandbyCtx sc = { gStandbyClock, usbPresent(), !screenOff, true,
                            pet.ceremony != CER_NONE || pet.evolving() || feedMenuUntil || careMenuKind ||
                                choiceKind || confirmUntil || bathUntil,
                            idleSince(millis(), lastInteract) };
    if (standbyDue(sc)) {
      gStandbyOn = true;
      renderStandby();
      return;
    }
  }
  int h = sceneHour();
  gNight = pet.sleeping || h < 6 || h >= 20;
  // drawScene cubre los 466x466 completos: sin fillScreen(NEGRO) previo para
  // que un flush DMA solapado nunca capture negro a medias (anti-parpadeo)
  drawScene(sceneBiome(), millis(), gNight);

  if (pet.ceremony) {
    const DexEntry &d = DEX_TBL[pet.speciesId];
    const char *msg = (pet.ceremony == CER_FAREWELL) ? T(S_FAREWELL)
                      : (pet.ceremony == CER_RUNAWAY) ? T(S_RUNAWAY)
                                                      : T(S_GOODBYE);
    drawHeader(d.name, d.accent, msg);
    drawCeremony();
    gfx->flush();
    return;
  }

  if (pet.isEgg()) {
    drawHeader(T(S_EGG_HDR), inkColor(), eggMsg());
    int s = 5, x = CX - 16 * s, y = PET_CY - 16 * s;
    drawMap(SPR_EGG, SPRITE_H, x, y, s, false);
    if (pet.eggCracks() >= 1)
      for (auto &c : CRACK1) gfx->fillRect(x + c[0] * s, y + c[1] * s, s, s, INK_K);
    if (pet.eggCracks() >= 2)
      for (auto &c : CRACK2) gfx->fillRect(x + c[0] * s, y + c[1] * s, s, s, INK_K);
    if (pet.eggRarity() >= R_RARO) {
      const char *rar = (pet.eggRarity() == R_LEGENDARIO) ? T(S_EGG_LEGEND) : T(S_EGG_RARE);
      gfx->setTextColor(pet.eggRarity() == R_LEGENDARIO ? UI_BAR_WARN : 0x4C98);
      gfx->setTextSize(2);
      gfx->setCursor(CX - strlen(rar) * 6, 316);
      gfx->print(rar);
    }
    char reg[24];
    snprintf(reg, sizeof(reg), T(S_POKEDEX_FMT),
             pet.dexCountIn(DEXV_COMPLETE, false, 1, DEX_COUNT), DEX_COUNT);
    gfx->fillRect(0, 312, 466, 154, gNight ? UI_BG_NIGHT : UI_BG_DAY);
    gfx->setTextColor(inkColor());
    gfx->setTextSize(2);
    gfx->setCursor(CX - strlen(reg) * 6, 344);
    gfx->print(reg);

    // Which generation this egg comes from. It lives HERE rather than in the
    // settings screen because this is the only moment it does anything: the
    // species is decided when the egg appears, so choosing the region is
    // something you do to the egg in front of you.
    drawEggRegion();
  } else {
    const DexEntry &d = DEX_TBL[pet.speciesId];
    char name[28];
    const char *base = pet.nick[0] ? pet.nick : d.name;
    snprintf(name, sizeof(name), T(S_NAME_FMT), pet.shiny ? "*" : "", base, pet.level());
    drawHeader(name, gNight ? UI_INK_NIGHT : d.accent, statusMsg());
    drawStreakBadge();
    drawStepPill();
    drawCareBuffs();
    drawPet();
    drawEatFood();
    drawBath();
    drawPoops();
    // panel inferior: base limpia para barras y botones sobre el paisaje
    gfx->fillRect(0, 312, 466, 154, gNight ? UI_BG_NIGHT : UI_BG_DAY);
    drawBars();
    drawButtons();
    drawCelebration();
    if (pet.wantEvolveButton()) drawEvolveButton();        // CTA rojo: evolucionar
    else if (pet.canRunawayNow()) drawRunawayButton();     // CTA sombrio: escapada (abandono)
    else if (pet.wantFarewellButton()) drawFarewellButton();  // CTA dorado: despedida
  }

  if (pet.sleeping) {
    gfx->setTextColor(UI_INK_NIGHT);
    gfx->setTextSize(3);
    gfx->setCursor(320, 130);
    gfx->print("Zz");
  }

  // selector de comida
  if (feedMenuUntil) {
    if (!deadlinePending(feedMenuUntil)) {
      feedMenuUntil = 0;
    } else {
      gfx->fillRoundRect(FEED_MENU_X, FEED_MENU_Y, FEED_MENU_W, FEED_MENU_H, 14, UI_WHITE);
      gfx->drawRoundRect(FEED_MENU_X, FEED_MENU_Y, FEED_MENU_W, FEED_MENU_H, 14, inkColor());
      // the bag's care pictures for the free versions: food, blue and green
      // berries; the free candy keeps its own wrapped sweet, so it is not
      // taken for the bag's SWEET HEART
      drawItemIcon(IT_SWEETAPPLE, FEED_MENU_X + 33, FEED_MENU_Y + 32, 2);
      drawItemIcon(IT_ORANBERRY, FEED_MENU_X + 99, FEED_MENU_Y + 32, 2);
      drawItemIcon(IT_LUMBERRY, FEED_MENU_X + 165, FEED_MENU_Y + 32, 2);
      drawMap(SPR_ICON_CANDY, 16, FEED_MENU_X + 231 - 24, FEED_MENU_Y + 32 - 24, 3, false);
    }
  }

  // fork: the care quick menu: the bag's items of that kind, with how many
  if (buffInfoUntil && !pet.isEgg()) drawCareBuffInfo();   // fork: on top of the creature
  if (careMenuKind) {
    if (!deadlinePending(careMenuUntil) || uiCurrentScreen() != SCR_MAIN) {
      careMenuKind = 0;
    } else {
      const int n = careMenuKind == 1 ? 4 : 2, slotW = FEED_MENU_W / 4;
      const int w = n * slotW, mx = CX - w / 2;
      gfx->fillRoundRect(mx, FEED_MENU_Y, w, FEED_MENU_H, 14, UI_WHITE);
      gfx->drawRoundRect(mx, FEED_MENU_Y, w, FEED_MENU_H, 14, inkColor());
      gfx->drawRoundRect(mx + 1, FEED_MENU_Y + 1, w - 2, FEED_MENU_H - 2, 13, UI_ACCENT);
      // a tab over it: these come out of the bag
      const char *lab = T(S_BAG);
      const int lw = uiTextWidth(UIT_MICRO, lab) + 16;
      gfx->fillRoundRect(CX - lw / 2, FEED_MENU_Y - 14, lw, 18, 6, UI_ACCENT);
      uiDrawTextCenter(CX, FEED_MENU_Y - 14, 18, lw - 4, UIT_MICRO, UIT_MICRO, lab, UI_WHITE);
      for (int i = 0; i < n; i++) {
        const ItemKey k = careMenuKind == 1 ? CARE_FOOD_ITEMS[i] : CARE_WASH_ITEMS[i];
        const int cx = mx + i * slotW + slotW / 2;
        const uint8_t c = bag.count(k);
        drawItemIcon(k, cx, FEED_MENU_Y + 28, 2);
        if (!c) {   // none: faded out
          for (int yy = FEED_MENU_Y + 8; yy < FEED_MENU_Y + 50; yy += 2)
            gfx->drawFastHLine(cx - 22, yy, 44, UI_WHITE);
        }
        char num[6];
        snprintf(num, sizeof(num), "x%u", (unsigned)c);
        uiDrawTextCenter(cx, FEED_MENU_Y + FEED_MENU_H - 17, 14, slotW - 6, UIT_MICRO, UIT_MICRO, num,
                         c ? UI_INK : UI_INK_SOFT);
      }
    }
  }

  // dialogo "soltar?" (pulsacion larga sobre el bicho)
  if (confirmUntil) {
    if (!deadlinePending(confirmUntil)) {
      confirmUntil = 0;
    } else {
      gfx->fillRoundRect(94, 168, 278, 152, 16, UI_WHITE);
      gfx->drawRoundRect(94, 168, 278, 152, 16, UI_INK);
      char q[28];
      snprintf(q, sizeof(q), T(S_RELEASE_FMT), DEX_TBL[pet.speciesId].name);
      gfx->setTextColor(UI_INK);
      gfx->setTextSize(2);
      gfx->setCursor(CX - strlen(q) * 6, 196);
      gfx->print(q);
      gfx->fillRoundRect(118, 252, 100, 52, 12, UI_ACCENT);
      gfx->setTextColor(UI_WHITE);
      gfx->setCursor(118 + (100 - (int)strlen(T(S_YES)) * 12) / 2, 270);
      gfx->print(T(S_YES));
      gfx->fillRoundRect(248, 252, 100, 52, 12, UI_BAR_BAD);
      gfx->setCursor(248 + (100 - (int)strlen(T(S_NO)) * 12) / 2, 270);
      gfx->print(T(S_NO));
    }
  }

  // dialogo de decision (evolucionar/mantener, despedirse/quedaros)
  if (choiceKind) {
    if (!deadlinePending(choiceUntil)) choiceKind = 0;
    else drawChoiceDialog();
  }

  // "<name> joined the party!" after a farewell or release
  if (partyBannerUntil) {
    if (!deadlinePending(partyBannerUntil)) {
      partyBannerUntil = 0;
    } else {
      char b[40];
      snprintf(b, sizeof(b), T(S_PARTY_JOINED), partyBannerName);
      gfx->fillRoundRect(53, 176, 360, 74, 16, UI_ACCENT);
      gfx->drawRoundRect(53, 176, 360, 74, 16, UI_INK);
      gfx->setTextColor(UI_WHITE);
      gfx->setTextSize(2);
      gfx->setCursor(CX - (int)strlen(b) * 6, 206);
      gfx->print(b);
    }
  }

  uiChrome();
  if (menuOpen) drawMenu();

  gfx->flush();
}

// ---------- minijuego: toques con la pokeball ----------

void startGame() {
  if (pet.isEgg() || pet.sleeping || pet.ceremony) return;
  gameOpen = true;
  gameOverUntil = 0;
  gameUntil = deadlineIn(GAME_MS);
  gameScore = 0;
  gameMisses = 0;
  gameNewHi = false;
  hitTime = 0;
  gamePetX = 233;
  respawnBall();
}

void respawnBall() {
  ballX = 150 + random(166);
  ballY = 96;
  float sp = 1.6f + gameScore * 0.05f;  // mas viva segun avanzas
  if (sp > 4.0f) sp = 4.0f;
  ballVX = random(2) ? sp : -sp;
  ballVY = 0;
}

// Leaving a minigame early banks what was actually earned rather than voiding
// it. Quitting used to forfeit everything, which mattered little when the ball
// game trained a stat you could grind back -- but it is now purely about
// happiness, and a pet that just played should be happier for it. The
// gameOver/over guards stop a swipe during the results screen paying twice.
void leaveGame() {
  if (!gameOverUntil) pet.playResult(gameScore);
  gameOpen = false;
}
void leaveSack() {
  if (!sackOverUntil) pet.trainStrength(sackHits);
  sackOpen = false;
}
void leaveSpeed() {
  if (!spdOverUntil) pet.trainSpeed(spdHits);
  spdOpen = false;
}

void gameTap(int16_t x, int16_t y) {
  if (gameOverUntil) return;
  // The ball is checked BEFORE the quit strip. The ball bounces inside a circle
  // of radius 205 about the centre, so it reaches y=28 -- well inside the y<72
  // header. Reaching up to hit a high ball used to abandon the game instead,
  // silently forfeiting the score, the speed training and the record.
  float dx = ballX - x, dy = ballY - y;
  bool onBall = (dx * dx + dy * dy < 74 * 74);
  if (!onBall && y < 72) {  // tocar la cabecera = salir, conservando lo ganado
    leaveGame();
    return;
  }
  if (onBall) {  // toque a la bola!
    gameScore++;
    sfxPlay(SFX_PLAY);
    // golpe mas suave: impulso moderado que crece poco a poco con la puntuacion
    float lift = 6.6f + (gameScore > 16 ? 3.5f : gameScore * 0.22f);
    ballVY = -lift;
    ballVX += dx * 0.12f;
    if (ballVX > 6.5f) ballVX = 6.5f;
    if (ballVX < -6.5f) ballVX = -6.5f;
    hitX = ballX;
    hitY = ballY;
    hitTime = millis();
  }
}

void stepGame() {
  float grav = 0.40f + gameScore * 0.013f;  // cae un poco mas rapido cada vez
  if (grav > 0.80f) grav = 0.80f;
  ballVY += grav;
  ballX += ballVX;
  ballY += ballVY;
  // rebote en la pared circular
  float dx = ballX - CX, dy = ballY - CY;
  float d = sqrtf(dx * dx + dy * dy);
  if (d > 205) {
    float nx = dx / d, ny = dy / d;
    float dot = ballVX * nx + ballVY * ny;
    if (dot > 0) {
      ballVX = (ballVX - 2 * dot * nx) * 0.85f;
      ballVY = (ballVY - 2 * dot * ny) * 0.85f;
    }
    ballX = CX + nx * 205;
    ballY = CY + ny * 205;
  }
  // the clock, or three misses, whichever lands first
  if (gameUntil && !deadlinePending(gameUntil) && !gameOverUntil) {
    gameNewHi = (gameScore > pet.gameHi);
    pet.playResult(gameScore);
    sfxPlay(gameNewHi && gameScore > 0 ? SFX_MEDAL : SFX_LEVEL);
    gameOverUntil = deadlineIn(4000);
    return;
  }
  if (ballY > 384) {  // al suelo
    if (++gameMisses >= 3) {
      gameNewHi = (gameScore > pet.gameHi);
      pet.playResult(gameScore);  // actualiza el record y da felicidad
      sfxPlay(gameNewHi && gameScore > 0 ? SFX_MEDAL : SFX_LEVEL);
      gameOverUntil = deadlineIn(4000);
    } else {
      respawnBall();
    }
  }
  // el bicho la sigue por abajo
  float chase = (ballX - gamePetX) * 0.12f;
  if (chase > 7) chase = 7;
  if (chase < -7) chase = -7;
  gamePetX += chase;
}

// ---------- saco de entrenamiento (entrena la fuerza) ----------

void startSack() {
  if (pet.isEgg() || pet.sleeping || pet.ceremony) return;
  sackOpen = true;
  sackUntil = deadlineIn(10000);
  sackOverUntil = 0;
  sackHits = 0;
  sackShake = 0;
  sackNewHi = false;
}

void sackTap() {
  if (!deadlinePending(sackUntil)) return;  // ya termino el tiempo
  sackHits++;
  sackShake = 16;  // sacude el saco
}

void drawGameScene();  // prototipo (definida mas abajo)

void renderSack() {
  uint32_t now = millis();
  drawGameScene();  // fondo del habitat
  bool night = sceneHour() < 6 || sceneHour() >= 20;
  uint16_t ink = night ? UI_INK_NIGHT : UI_INK;

  // pantalla de resultado
  if (sackOverUntil) {
    if (!deadlinePending(sackOverUntil)) { sackOpen = false; return; }
    char b[20];
    snprintf(b, sizeof(b), T(S_HITS_FMT), sackHits);
    gfx->setTextColor(ink);
    gfx->setTextSize(4);
    gfx->setCursor(CX - strlen(b) * 12, 150);
    gfx->print(b);
    char g[18];
    snprintf(g, sizeof(g), T(S_STR_GAIN_FMT), sackGain);
    gfx->setTextColor(UI_BAR_BAD);
    gfx->setTextSize(3);
    gfx->setCursor(CX - strlen(g) * 9, 210);
    gfx->print(g);
    gfx->setTextSize(2);
    if (sackNewHi && sackHits > 0) {
      gfx->setTextColor(UI_BAR_WARN);
      gfx->setCursor(CX - strlen(T(S_NEW_RECORD)) * 6, 256);
      gfx->print(T(S_NEW_RECORD));
    } else {
      char r[18];
      snprintf(r, sizeof(r), T(S_RECORD_FMT), pet.strHi);
      gfx->setTextColor(ink);
      gfx->setCursor(CX - strlen(r) * 6, 256);
      gfx->print(r);
    }
    gfx->flush();
    return;
  }

  // se acabaron los 10 s: aplicar entrenamiento
  if (!deadlinePending(sackUntil)) {
    sackNewHi = (sackHits > pet.strHi);
    sackGain = pet.trainStrength(sackHits);
    sfxPlay(sackNewHi ? SFX_MEDAL : SFX_PLAY);
    sackOverUntil = deadlineIn(3500);
    gfx->flush();
    return;
  }

  // aporreo activo
  sackShake *= 0.84f;
  int off = (int)(sackShake * sinf(now * 0.05f));
  int sx = CX + off, top = 86, sy = 150;
  gfx->fillRect(CX - 3, 56, 6, top - 56, ink);          // gancho/cuerda
  gfx->fillRect(sx - 4, top - 30, 8, 34, ink);          // cadena
  gfx->fillRoundRect(sx - 42, top, 84, 150, 26, C565(0xb5, 0x3a, 0x3a));  // saco
  gfx->fillRoundRect(sx - 42, top, 84, 22, 18, C565(0x7e, 0x28, 0x28));   // tapa
  gfx->drawRoundRect(sx - 42, top, 84, 150, 26, ink);
  gfx->fillRect(sx - 42, top + 70, 84, 4, C565(0x7e, 0x28, 0x28));        // costura

  // contador de golpes
  char buf[8];
  snprintf(buf, sizeof(buf), "%u", sackHits);
  gfx->setTextColor(ink);
  gfx->setTextSize(6);
  gfx->setCursor(CX - strlen(buf) * 18, 268);
  gfx->print(buf);

  gfx->setTextSize(2);
  gfx->setCursor(CX - strlen(T(S_HIT_FAST)) * 6, 322);
  gfx->print(T(S_HIT_FAST));

  // barra de tiempo
  uint32_t left = deadlineLeft(sackUntil);
  int bw = 280, fw = (int)((uint32_t)bw * left / 10000);
  gfx->fillRoundRect(CX - bw / 2, 350, bw, 16, 5, UI_TRACK);
  if (fw > 2) gfx->fillRoundRect(CX - bw / 2, 350, fw, 16, 5, UI_BAR_OK);

  gfx->flush();
}

// fondo del minijuego: hatibat del bicho (cielo por hora + suelo del bioma)
void drawGameScene() {
  int hh = sceneHour();
  bool night = hh < 6 || hh >= 20;
  uint16_t top, bot;
  if (night)       { top = C565(0x0c, 0x12, 0x24); bot = C565(0x1e, 0x26, 0x46); }
  else if (hh < 8) { top = C565(0xd1, 0x6a, 0x86); bot = C565(0xf3, 0xb8, 0x7c); }
  else if (hh < 18){ top = C565(0x8f, 0xc8, 0xea); bot = C565(0xdc, 0xee, 0xe6); }
  else             { top = C565(0xc7, 0x5a, 0x4a); bot = C565(0xf0, 0xae, 0x64); }
  int hor = 376;
  for (int y = 0; y < hor; y += 8)
    gfx->fillRect(0, y, 466, 8, lerp565(top, bot, y, hor));
  if (night)
    drawStars(millis(), top, bot, 225);
  uint8_t bio = sceneBiome();
  uint16_t soil = BIOME_SOIL[bio < BIOME_COUNT ? bio : 0];
  if (night) soil = lerp565(soil, C565(0x16, 0x1c, 0x30), 9, 16);
  gfx->fillRect(0, hor, 466, 466 - hor, soil);
}

void renderGame() {
  // sin fillScreen(NEGRO): drawGameScene cubre los 466x466 completos. Si el
  // DMA del flush anterior aun lee el buffer, vera contenido valido (no negro
  // a medio pintar), que era el parpadeo a 25 fps.
  bool night = sceneHour() < 6 || sceneHour() >= 20;
  uint16_t ink = night ? UI_INK_NIGHT : UI_INK;

  if (gameOverUntil) {
    drawGameScene();
    if (!deadlinePending(gameOverUntil)) {
      gameOpen = false;
      return;
    }
    char buf[22];
    snprintf(buf, sizeof(buf), T(S_SCORE_FMT), gameScore);
    gfx->setTextColor(ink);
    gfx->setTextSize(4);
    gfx->setCursor(CX - strlen(buf) * 12, 160);
    gfx->print(buf);
    gfx->setTextSize(2);
    if (gameNewHi && gameScore > 0) {
      gfx->setTextColor(UI_BAR_WARN);
      gfx->setCursor(CX - strlen(T(S_NEW_RECORD)) * 6, 214);
      gfx->print(T(S_NEW_RECORD));
    } else {
      char rec[20];
      snprintf(rec, sizeof(rec), T(S_RECORD_FMT), pet.gameHi);
      gfx->setTextColor(ink);
      gfx->setCursor(CX - strlen(rec) * 6, 214);
      gfx->print(rec);
    }
    const char *msg = gameScore >= 10 ? T(S_GREAT_JOY) : T(S_PLUS_JOY);
    gfx->setTextColor(ink);
    gfx->setCursor(CX - strlen(msg) * 6, 250);
    gfx->print(msg);
    gfx->flush();
    return;
  }

  drawGameScene();
  stepGame();

  // marcador, record y vidas
  char buf[8];
  snprintf(buf, sizeof(buf), "%u", gameScore);
  gfx->setTextColor(ink);
  gfx->setTextSize(4);
  gfx->setCursor(CX - strlen(buf) * 12, 30);
  gfx->print(buf);
  char rec[12];
  snprintf(rec, sizeof(rec), T(S_REC_FMT), pet.gameHi);
  gfx->setTextSize(2);
  gfx->setCursor(CX - strlen(rec) * 6, 76);
  gfx->print(rec);
  for (int i = 0; i < 3; i++) {
    if (i < 3 - gameMisses) gfx->fillCircle(180 + i * 28, 104, 6, UI_BAR_BAD);
    else gfx->drawCircle(180 + i * 28, 104, 6, UI_TRACK);
  }
  // The clock, drawn like the bag's and the reaction test's so all three games
  // read the same way. Thin and near the rim: the middle belongs to the ball.
  if (!gameOverUntil) {
    uint32_t left = deadlineLeft(gameUntil);
    int bw = 200, fw = (int)((uint32_t)bw * left / GAME_MS);
    gfx->fillRoundRect(CX - bw / 2, 124, bw, 10, 4, UI_TRACK);
    if (fw > 2)
      gfx->fillRoundRect(CX - bw / 2, 124, fw, 10, 4,
                         left < 5000 ? UI_BAR_WARN : UI_BAR_OK);
  }

  if (pmd.loaded) {
    uint8_t act = (ballX > gamePetX + 4) ? PMD_WALKR : (ballX < gamePetX - 4) ? PMD_WALKL : PMD_IDLE;
    if (!pmd.has(act)) act = PMD_IDLE;
    drawPmdAct(act, (int)gamePetX, 394, millis(), true, false, 3);
  } else if (mon.loaded) {
    int s = (mon.h * 2 > 130) ? 1 : 2;
    int w = mon.w * s, h = mon.h * s;
    uint16_t fm = mon.frameMs ? mon.frameMs : 100;
    uint16_t fi = (millis() / fm) % mon.frames;
    const uint8_t *fr = mon.data + (uint32_t)fi * mon.w * mon.h;
    int px = (int)gamePetX - w / 2, py = 394 - h;
    for (int r = 0; r < mon.h; r++) {
      const uint8_t *row = fr + r * mon.w;
      forRuns(mon.w, [&](int c) { return indexedKey(row[c], false); },
              [&](int c0, int len, int k) { gfx->fillRect(px + c0 * s, py + r * s, len * s, s, mon.pal[k]); });
    }
  }

  // anillo de impacto que se expande y desvanece (feedback suave del golpe)
  uint32_t ht = millis() - hitTime;
  if (hitTime && ht < 260) {
    int rad = 22 + (int)(ht / 6);
    gfx->drawCircle((int)hitX, (int)hitY, rad, C565(0xff, 0xe7, 0x9f));
    gfx->drawCircle((int)hitX, (int)hitY, rad - 2, C565(0xff, 0xd9, 0x8a));
  }

  // la pokeball
  drawMap(SPR_ICON_PLAY, 16, (int)ballX - 24, (int)ballY - 24, 3, false);

  gfx->flush();
}

// ---------- ficha del bicho (deslizar vertical) ----------

// ---------- ajuste de hora en pantalla (deslizar abajo) ----------
// El usuario pone su hora LOCAL a ojo; el firmware la usa tal cual, asi que
// no hay que gestionar zona horaria. Preserva el dia (no rompe racha/edad).

void openClock() {
  faceEdit = false;
  uint32_t e = pet.lastSeenEpoch ? pet.lastSeenEpoch : rtcEpoch();
  clockH = (e / 3600) % 24;
  clockM = (e / 60) % 60;
  dateFieldsFrom(e);
  gDateSynced = false;
  clockOpen = true;
  clockPage = 0;         // always opens on the clock, never on wherever it was
  resetConfirm = false;  // and never with a wipe half-asked
}

void applyClock() {
  uint32_t base = pet.lastSeenEpoch ? pet.lastSeenEpoch : rtcEpoch();
  uint32_t e = (base / 86400) * 86400 + (uint32_t)clockH * 3600 + (uint32_t)clockM * 60;
  rtcSetEpoch(e);
  pet.setClock(e);
  clockOpen = false;
}

void drawClockBtn(int x, int y, const char *l) {
  gfx->fillRoundRect(x, y, 58, 58, 12, UI_WHITE);
  gfx->drawRoundRect(x, y, 58, 58, 12, UI_INK);
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(4);
  gfx->setCursor(x + 17, y + 15);
  gfx->print(l);
}

// ---------------------------------------------------------------------------
// SETTINGS IS TWO PAGES NOW, and it had to become two.
//
// It was one, and full: the clock took the top half and a single 30 px strip at
// y 296 carried the sound switch, the volume mixer and the language pill across
// 34..432 with nothing between them. There was no room for brightness, let alone
// an in-game reset, and the strip's controls were already only 30 px tall --
// under the finger floor CLAUDE.md section 4 keeps warning about.
//
// It pages through the RIM, like every other paged screen, so no new gesture is
// invented and the arc scrollbar advertises the second page by itself. Splitting
// on the OK button is what makes the split honest: only the TIME needs applying,
// and everything on page 1 takes effect the moment it is touched.
//
// CLOCK_PAGES and clockPage live up with the other screen state, because
// uiRimTarget() reaches them ~900 lines above here.

// Page 1's rows. As wide as the glass allows AT THEIR OWN HEIGHT, the same rule
// gymRowRect() follows -- one width for every row wastes the middle and hangs the
// bottom row's corners off the bezel.
// Its metrics live up with the other layout constants, because uiButtonHeights()
// holds SET_ROW_H to the finger floor ~1700 lines above here.
// The -/+ pair on a stepper row sits at its two ends, so the label and the bar
// own the middle.
#define SET_STEP_W 54
#define SET_NAV_Y 372
#define SET_NAV_H UI_TAP_MIN
#define SET_NAV_BTN_W 54
#define SET_NAV_GAP 8

// One answer for where a settings row is, asked by the draw path, the tap path
// and hit_test. Three copies of this arithmetic is how a control ends up
// somewhere its graphic is not.
void setRowRect(int i, int *x, int *y, int *w, int *h) {
  int ry = SET_ROW_Y(i);
  int half = uiSafeHalfWidthFor(ry, ry + SET_ROW_H) - SET_ROW_INSET;
  if (x) *x = CX - half;
  if (y) *y = ry;
  if (w) *w = half * 2;
  if (h) *h = SET_ROW_H;
}
void setNavRect(int which, int *x, int *y, int *w, int *h) {
  int half = uiSafeHalfWidthFor(SET_NAV_Y, SET_NAV_Y + SET_NAV_H) - 20;
  if (which < 0) {
    if (x) *x = CX - half;
    if (w) *w = SET_NAV_BTN_W;
  } else if (which > 0) {
    if (x) *x = CX + half - SET_NAV_BTN_W;
    if (w) *w = SET_NAV_BTN_W;
  } else {
    if (x) *x = CX - half + SET_NAV_BTN_W + SET_NAV_GAP;
    if (w) *w = half * 2 - 2 * (SET_NAV_BTN_W + SET_NAV_GAP);
  }
  if (y) *y = SET_NAV_Y;
  if (h) *h = SET_NAV_H;
}
int uiSettingsRowCenterY(int i) { return SET_ROW_Y(i) + SET_ROW_H / 2; }
int uiSettingsRows() { return SET_ROWS; }
int uiBrightMax() { return BRIGHT_LEVELS; }
int uiBrightDefault() { return BRIGHT_DEFAULT; }

// The training menu geometry, published for hit_test
// so it holds them to the finger floor and the round bezel without keeping its own
// copy of either -- a test that restates a layout proves the transcription and
// then drifts from it.
int uiTrainRows() { return TRAIN_ROWS; }
int uiTrainRowH() { return TRAIN_ROW_H; }
void uiTrainTileRect(int i, int *x, int *y, int *w, int *h) { trainTileRect(i, x, y, w, h); }
void uiTrainNavRect(int dir, int *x, int *y, int *w, int *h) { trainNavRect(dir, x, y, w, h); }
int uiTrainPageOf(int i) { return trainPageOf(i); }
int uiTrainPages() { return TRAIN_PAGES; }
int uiTrainPanelTop() { return TRAIN_Y; }
int uiTrainPanelBot() { return TRAIN_Y + TRAIN_H; }
int uiTrainPanelHalfW() { return TRAIN_W / 2; }

static const char *const LANG_CODES[LANG_COUNT] = { "ES", "EN", "FR", "DE", "IT", "PT", "NL" };

// Display-flip toggle (right of OK on the clock page): a circular arrow,
// filled when the picture is flipped.
#define FLIP_BTN_X 345
#define FLIP_BTN_Y 311
#define FLIP_BTN_S 46
static void drawFlipBtn() {
  const uint16_t bg = gFlip180 ? UI_INK : UI_WHITE, fg = gFlip180 ? UI_WHITE : UI_INK;
  gfx->fillRoundRect(FLIP_BTN_X, FLIP_BTN_Y, FLIP_BTN_S, FLIP_BTN_S, 12, bg);
  gfx->drawRoundRect(FLIP_BTN_X, FLIP_BTN_Y, FLIP_BTN_S, FLIP_BTN_S, 12, UI_INK);
  const int cx = FLIP_BTN_X + FLIP_BTN_S / 2, cy = FLIP_BTN_Y + FLIP_BTN_S / 2;
  for (int r = 11; r <= 13; r++) gfx->drawCircle(cx, cy, r, fg);
  gfx->fillRect(cx + 2, cy - 15, 14, 9, bg);              // gap in the ring
  gfx->fillTriangle(cx + 2, cy - 17, cx + 2, cy - 7, cx + 10, cy - 12, fg);  // arrow head
}

// Page 1: the clock.
static void renderClockTime() {
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(3);
  gfx->setCursor(CX - strlen(T(S_SET_TIME)) * 9, 30);
  gfx->print(T(S_SET_TIME));

  char t[8];
  if (gClock24) {
    snprintf(t, sizeof(t), "%02d:%02d", clockH, clockM);
  } else {   // fork: 12 h -- the hour space-padded so the digits stay over their buttons
    snprintf(t, sizeof(t), "%2d:%02d", clockH % 12 ? clockH % 12 : 12, clockM);
  }
  gfx->setTextSize(7);
  gfx->setCursor(CX - 105, 100);
  gfx->print(t);
  if (!gClock24) {
    gfx->setTextSize(2);
    gfx->setCursor(CX + 110, 128);
    gfx->print(clockH >= 12 ? "PM" : "AM");
  }

  drawClockBtn(104, 184, "-");  // hora -
  drawClockBtn(170, 184, "+");  // hora +
  drawClockBtn(252, 184, "-");  // min -
  drawClockBtn(318, 184, "+");  // min +
  gfx->setTextSize(2);
  gfx->setTextColor(UI_INK_SOFT);
  gfx->setCursor(120, 250);
  gfx->print(T(S_HOUR));
  gfx->setCursor(276, 250);
  gfx->print(T(S_MIN));

  gfx->fillRoundRect(133, 310, 200, 48, 14, UI_ACCENT);
  gfx->setTextColor(UI_CREAM);
  gfx->setTextSize(3);
  gfx->setCursor(CX - 18, 322);
  gfx->print("OK");
  drawFlipBtn();
}

// A stepper row: label, a level bar, and -/+ at the two ends. Volume and
// brightness are the same control over different state, so they are drawn by the
// same function -- two copies would drift the moment one of them was retuned.
// `fmt` carries its own %u, so the volume row keeps using the string it always
// had ("VOL %u") rather than needing a bare label added beside it in all six
// languages -- and STRINGS is positional, so every avoidable entry is one fewer
// chance to shift a row.
static void drawStepperRow(int i, const char *fmt, uint8_t v, uint8_t vmax,
                           uint16_t barCol) {
  int rx, ry, rw, rh;
  setRowRect(i, &rx, &ry, &rw, &rh);
  gfx->fillRoundRect(rx, ry, rw, rh, 10, UI_BG_DAY);
  gfx->drawRoundRect(rx, ry, rw, rh, 10, UI_INK);
  for (int b = 0; b < 2; b++) {
    const bool plus = (b != 0);
    const int bx = plus ? rx + rw - SET_STEP_W : rx;
    const bool live = plus ? (v < vmax) : (v > 0);
    gfx->fillRoundRect(bx, ry, SET_STEP_W, rh, 10, live ? UI_WHITE : UI_TRACK);
    gfx->drawRoundRect(bx, ry, SET_STEP_W, rh, 10, UI_INK);
    gfx->setTextColor(live ? UI_INK : 0x8410);
    gfx->setTextSize(3);
    gfx->setCursor(bx + SET_STEP_W / 2 - 8, ry + rh / 2 - 11);
    gfx->print(plus ? "+" : "-");
  }
  const int mid = rx + SET_STEP_W, midW = rw - SET_STEP_W * 2;
  char l[24];
  snprintf(l, sizeof(l), fmt, (unsigned)v);
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(2);
  gfx->setCursor(mid + (midW - (int)strlen(l) * 12) / 2, ry + 6);
  gfx->print(l);
  const int barW = midW - 24;
  gfx->fillRoundRect(mid + 12, ry + rh - 14, barW, 8, 3, UI_TRACK);
  if (v) gfx->fillRoundRect(mid + 12, ry + rh - 14, barW * v / vmax, 8, 3, barCol);
}

// Page 0: everything that takes effect the moment it is touched (opens first).
static void renderClockOptions() {
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(3);
  gfx->setCursor(CX - strlen(T(S_SETTINGS)) * 9, 30);
  gfx->print(T(S_SETTINGS));

  int rx, ry, rw, rh;
  // sound: a full-width switch, so the master control is unmissable
  {
    setRowRect(SET_SOUND, &rx, &ry, &rw, &rh);
    const bool snd = audioEnabled();
    const char *sl = snd ? T(S_SND_ON) : T(S_SND_OFF);
    gfx->fillRoundRect(rx, ry, rw, rh, 10, snd ? UI_ACCENT : UI_WHITE);
    gfx->drawRoundRect(rx, ry, rw, rh, 10, UI_INK);
    gfx->setTextColor(snd ? UI_CREAM : UI_INK);
    gfx->setTextSize(2);
    gfx->setCursor(CX - (int)strlen(sl) * 6, ry + rh / 2 - 8);
    gfx->print(sl);
  }
  drawStepperRow(SET_VOL, T(S_VOL_FMT), audioVolume(), 10, UI_ACCENT);
  drawStepperRow(SET_BRIGHT, T(S_BRIGHT_FMT), gBrightLevel, BRIGHT_LEVELS,
                 UI_BAR_WARN);
  // language: a pill that cycles
  {
    setRowRect(SET_LANG, &rx, &ry, &rw, &rh);
    gfx->fillRoundRect(rx, ry, rw, rh, 10, UI_WHITE);
    gfx->drawRoundRect(rx, ry, rw, rh, 10, UI_INK);
    char lp[24];
    snprintf(lp, sizeof(lp), "%s  %s >", T(S_LANG_LABEL), LANG_CODES[gLang]);
    gfx->setTextColor(UI_INK);
    gfx->setTextSize(2);
    gfx->setCursor(CX - (int)strlen(lp) * 6, ry + rh / 2 - 8);
    gfx->print(lp);
  }
  // steps: a full-width switch alongside Sound and Brightness
  {
    setRowRect(SET_STEPS, &rx, &ry, &rw, &rh);
    const char *sl = T(gStepCounterEnabled ? S_STEP_ON : S_STEP_OFF);
    gfx->fillRoundRect(rx, ry, rw, rh, 10, gStepCounterEnabled ? UI_ACCENT : UI_WHITE);
    gfx->drawRoundRect(rx, ry, rw, rh, 10, UI_INK);
    gfx->setTextColor(gStepCounterEnabled ? UI_CREAM : UI_INK);
    gfx->setTextSize(2);
    gfx->setCursor(CX - (int)strlen(sl) * 6, ry + rh / 2 - 8);
    gfx->print(sl);
  }
}

// ---------- page 3: GAME ----------------------------------------------------
// The settings that change how a life runs: real minutes per level (1..60),
// farewell level (50..100), whether eggs prefer unfinished lines, and RESET GAME
// (tucked onto page 3 so the destructive wipe is two page turns away). Each
// numeric value sits between four buttons (-10, -1, +1, +10) that stop at the
// ends rather than wrapping, with a "ONE LIFE" duration readout underneath.
#define GAME_ROW_H 44
#define GAME_BTN_W 48
#define GAME_BTN_GAP 4
#define GAME_HALF 170          // the row spans CX - 170 .. CX + 170
#define GAME_LBL_Y(r) (80 + (r) * 74)
#define GAME_ROW_Y(r) (GAME_LBL_Y(r) + 20)
#define GAME_LIFE_Y 226
#define GAME_EGG_Y 252
#define GAME_EGG_H UI_TAP_MIN
#define GAME_RESET_Y 308
#define GAME_RESET_H UI_TAP_MIN

void setStepCounter(bool on) {
  stepCounterSet(on);
  imuSetEnabled(on);
}

static void gameToggleRect(int y, int h, int *rx, int *rw) {
  int half = uiSafeHalfWidthFor(y, y + h) - 18;
  *rx = CX - half;
  *rw = half * 2;
}

int gameStepAt(int r, int16_t x, int16_t y) {
  if (y < GAME_ROW_Y(r) || y > GAME_ROW_Y(r) + GAME_ROW_H) return 0;
  const int l0 = CX - GAME_HALF, l1 = l0 + GAME_BTN_W + GAME_BTN_GAP;
  const int r1 = CX + GAME_HALF - GAME_BTN_W, r0 = r1 - GAME_BTN_W - GAME_BTN_GAP;
  if (x >= l0 && x < l0 + GAME_BTN_W) return -10;
  if (x >= l1 && x < l1 + GAME_BTN_W) return -1;
  if (x >= r0 && x < r0 + GAME_BTN_W) return 1;
  if (x >= r1 && x < r1 + GAME_BTN_W) return 10;
  return 0;
}
int uiGameRowY(int r) { return GAME_ROW_Y(r) + GAME_ROW_H / 2; }
int uiGameEggY() { return GAME_EGG_Y + GAME_EGG_H / 2; }
int uiGameResetY() { return GAME_RESET_Y + GAME_RESET_H / 2; }
bool gameEggAt(int16_t x, int16_t y) {
  int rx, rw;
  gameToggleRect(GAME_EGG_Y, GAME_EGG_H, &rx, &rw);
  return y >= GAME_EGG_Y && y <= GAME_EGG_Y + GAME_EGG_H && x >= rx && x <= rx + rw;
}
bool gameResetAt(int16_t x, int16_t y) {
  int rx, rw;
  gameToggleRect(GAME_RESET_Y, GAME_RESET_H, &rx, &rw);
  return y >= GAME_RESET_Y && y <= GAME_RESET_Y + GAME_RESET_H && x >= rx && x <= rx + rw;
}
int uiGameBtnX(int step) {
  const int l0 = CX - GAME_HALF, l1 = l0 + GAME_BTN_W + GAME_BTN_GAP;
  const int r1 = CX + GAME_HALF - GAME_BTN_W, r0 = r1 - GAME_BTN_W - GAME_BTN_GAP;
  const int x = step == -10 ? l0 : step == -1 ? l1 : step == 1 ? r0 : r1;
  return x + GAME_BTN_W / 2;
}

static void drawGameRow(int r, const char *label, int v, int lo, int hi) {
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(2);
  gfx->setCursor(CX - (int)strlen(label) * 6, GAME_LBL_Y(r));
  gfx->print(label);
  const int y = GAME_ROW_Y(r);
  static const int steps[4] = { -10, -1, 1, 10 };
  static const char *const glyph[4] = { "<<", "<", ">", ">>" };
  for (int k = 0; k < 4; k++) {
    const int bx = uiGameBtnX(steps[k]) - GAME_BTN_W / 2;
    const bool live = steps[k] < 0 ? v > lo : v < hi;
    gfx->fillRoundRect(bx, y, GAME_BTN_W, GAME_ROW_H, 10, live ? UI_WHITE : UI_TRACK);
    gfx->drawRoundRect(bx, y, GAME_BTN_W, GAME_ROW_H, 10, UI_INK);
    gfx->setTextColor(live ? UI_INK : 0x8410);
    gfx->setTextSize(2);
    gfx->setCursor(bx + GAME_BTN_W / 2 - (int)strlen(glyph[k]) * 6, y + GAME_ROW_H / 2 - 8);
    gfx->print(glyph[k]);
  }
  char val[8];
  snprintf(val, sizeof(val), "%d", v);
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(3);
  gfx->setCursor(CX - (int)strlen(val) * 9, y + GAME_ROW_H / 2 - 11);
  gfx->print(val);
}

// "2 d 11 h", "5 h 40 min", "49 min": a life from hatching to the farewell.
void lifeSpanText(char *out, size_t cap) {
  const uint32_t mins = (uint32_t)(gFarewellLevel - 1) * gLevelMins;
  const uint32_t d = mins / 1440, h = (mins % 1440) / 60, m = mins % 60;
  if (d) snprintf(out, cap, "%lu d %lu h", (unsigned long)d, (unsigned long)h);
  else if (h) snprintf(out, cap, "%lu h %lu min", (unsigned long)h, (unsigned long)m);
  else snprintf(out, cap, "%lu min", (unsigned long)m);
}

void renderGameOptions() {
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(3);
  gfx->setCursor(CX - (int)strlen(T(S_GAME_TITLE)) * 9, 30);
  gfx->print(T(S_GAME_TITLE));
  drawGameRow(0, T(S_LEVEL_SPEED_FMT), gLevelMins, LEVEL_SPEED_MIN, LEVEL_SPEED_MAX);
  drawGameRow(1, T(S_FAREWELL_LVL), gFarewellLevel, FAREWELL_LVL_MIN, FAREWELL_LVL_MAX);
  char span[24], life[40];
  lifeSpanText(span, sizeof(span));
  snprintf(life, sizeof(life), T(S_LIFE_FMT), span);
  gfx->setTextColor(UI_INK_SOFT);
  gfx->setTextSize(2);
  gfx->setCursor(CX - (int)strlen(life) * 6, GAME_LIFE_Y);
  gfx->print(life);

  // Eggs toggle pill
  {
    int rx, rw;
    gameToggleRect(GAME_EGG_Y, GAME_EGG_H, &rx, &rw);
    const char *lbl = T(S_EGG_NEW);
    const char *yn = T(gEggPreferNew ? S_YES : S_NO);
    gfx->fillRoundRect(rx, GAME_EGG_Y, rw, GAME_EGG_H, 10, gEggPreferNew ? UI_ACCENT : UI_WHITE);
    gfx->drawRoundRect(rx, GAME_EGG_Y, rw, GAME_EGG_H, 10, UI_INK);
    const uint16_t ink = gEggPreferNew ? UI_CREAM : UI_INK;
    const int lw = uiTextWidth(UIT_SMALL, lbl), yw = uiTextWidth(UIT_SMALL, yn);
    if (lw + yw + 36 <= rw) {
      uiDrawTextLeft(rx + 14, GAME_EGG_Y, GAME_EGG_H, rw - yw - 36, UIT_SMALL, UIT_TINY, lbl, ink);
      uiDrawTextRight(rx + rw - 14, GAME_EGG_Y, GAME_EGG_H, yw + 4, UIT_SMALL, UIT_TINY, yn, ink);
    } else {
      char comb[48];
      snprintf(comb, sizeof(comb), "%s %s", lbl, yn);
      uiDrawTextCenter(CX, GAME_EGG_Y, GAME_EGG_H, rw - 16, UIT_SMALL, UIT_TINY, comb, ink);
    }
  }

  // Reset game: drawn as the destructive thing it is, and it only ever OPENS
  // the confirm -- see gameOptionsTap() / clockTap()
  {
    int rx, rw;
    gameToggleRect(GAME_RESET_Y, GAME_RESET_H, &rx, &rw);
    gfx->fillRoundRect(rx, GAME_RESET_Y, rw, GAME_RESET_H, 10, UI_TRACK);
    gfx->drawRoundRect(rx, GAME_RESET_Y, rw, GAME_RESET_H, 10, UI_BAR_BAD);
    gfx->setTextColor(UI_BAR_BAD);
    gfx->setTextSize(2);
    gfx->setCursor(CX - (int)strlen(T(S_RESET)) * 6, GAME_RESET_Y + GAME_RESET_H / 2 - 8);
    gfx->print(T(S_RESET));
  }
}

void gameOptionsTap(int16_t x, int16_t y) {
  if (gameEggAt(x, y)) {
    eggPreferNewSet(!gEggPreferNew);
    sfxPlay(SFX_TAP);
    return;
  }
  if (gameResetAt(x, y)) {                       // ASKS. Always.
    resetConfirm = true;
    sfxPlay(SFX_DENY);
    return;
  }
  for (int r = 0; r < 2; r++) {
    const int step = gameStepAt(r, x, y);
    if (!step) continue;
    if (r == 0) {
      const uint8_t before = gLevelMins;
      levelSpeedSet((int)gLevelMins + step);
      sfxPlay(gLevelMins != before ? SFX_TAP : SFX_DENY);
    } else {
      const uint8_t before = gFarewellLevel;
      farewellLevelSet((int)gFarewellLevel + step);
      sfxPlay(gFarewellLevel != before ? SFX_TAP : SFX_DENY);
    }
    return;
  }
}

// Fork: the THEME page. The page itself is drawn in the theme (it is all
// UI_BG_DAY), so stepping through them IS the preview; the middle shows the
// accent, both colours' names as Wada gives them, and his number for the pair.
#define THEME_ROW_Y 168
#define THEME_ROW_H 104
void themeSet(uint8_t i);
void renderThemePage() {
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(3);
  gfx->setCursor(CX - (int)strlen(T(S_THEME)) * 9, 30);
  gfx->print(T(S_THEME));
  const UiTheme &th = UI_THEMES[gTheme];
  uiDrawTextCenter(CX, 92, 20, 300, UIT_SMALL, UIT_TINY, th.bgName, UI_INK);
  if (th.combo) {
    char a[40], n[24];
    snprintf(a, sizeof(a), "& %s", th.accentName);
    uiDrawTextCenter(CX, 114, 20, 300, UIT_SMALL, UIT_TINY, a, UI_ACCENT);
    snprintf(n, sizeof(n), T(S_THEME_WADA_FMT), (unsigned)th.combo);
    uiDrawTextCenter(CX, 140, 14, 300, UIT_MICRO, UIT_MICRO, n, UI_INK_SOFT);
  } else {
    uiDrawTextCenter(CX, 118, 14, 300, UIT_MICRO, UIT_MICRO, T(S_THEME_ORIGINAL), UI_INK_SOFT);
  }
  // < [sample button] >
  const int cy = THEME_ROW_Y + THEME_ROW_H / 2;
  for (int d = -1; d <= 1; d += 2) {
    const int ax = CX + d * 128;
    gfx->fillCircle(ax, cy, 28, UI_WHITE);
    gfx->drawCircle(ax, cy, 28, UI_INK);
    gfx->drawCircle(ax, cy, 27, UI_INK);
    uiDrawTextCenter(ax, cy - 12, 24, 40, UIT_MID, UIT_SMALL, d < 0 ? "<" : ">", UI_INK);
  }
  gfx->fillRoundRect(CX - 84, cy - 30, 168, 60, 16, UI_ACCENT);
  gfx->drawRoundRect(CX - 84, cy - 30, 168, 60, 16, UI_INK);
  uiDrawTextCenter(CX, cy - 12, 26, 150, UIT_MID, UIT_SMALL, T(S_ADV_GO), UI_WHITE);
  // every theme as a two-tone dot, the current one ringed
  const int gap = 22, x0 = CX - (UI_THEME_COUNT - 1) * gap / 2, dy = 310;
  for (uint8_t i = 0; i < UI_THEME_COUNT; i++) {
    const int x = x0 + i * gap;
    gfx->fillCircle(x, dy, 8, UI_THEMES[i].bg);
    for (int yy = 0; yy <= 8; yy++) {
      const int w = (int)sqrtf((float)(64 - yy * yy));
      gfx->drawFastHLine(x - w, dy + yy, 2 * w + 1, UI_THEMES[i].accent);
    }
    gfx->drawCircle(x, dy, 8, UI_INK);
    if (i == gTheme) { gfx->drawCircle(x, dy, 11, UI_INK); gfx->drawCircle(x, dy, 12, UI_INK); }
  }
}
void themeTap(int16_t x, int16_t y) {
  if (y < THEME_ROW_Y || y > THEME_ROW_Y + THEME_ROW_H) return;
  if (x > CX - 60 && x < CX + 60) return;   // the sample is not a button
  const uint8_t n = UI_THEME_COUNT;
  themeSet((uint8_t)((gTheme + (x < CX ? n - 1 : 1)) % n));
  sfxPlay(SFX_TAP);
}

// ---------- page 5: CLOCK (fork) ----------
// The time in 24 h or 12 h, the standby clock on or off (standby.h), and its
// STYLE. The first two rows are switches: a tap flips them, at once, like
// everything off the time page. STYLE opens the face picker: the standby clock
// itself, full screen, live, with < > for the face and a COLOUR button.
#define CLKSET_ROW_Y(i) (96 + (i) * (UI_TAP_MIN + 18))
#define CLKSET_ROW_H UI_TAP_MIN
#define CLKSET_HINT_Y 284
int uiClockSetRowY(int i) { return CLKSET_ROW_Y(i) + CLKSET_ROW_H / 2; }
static void clockSetRowRect(int i, int *rx, int *rw) { gameToggleRect(CLKSET_ROW_Y(i), CLKSET_ROW_H, rx, rw); }
// A switch row: its label on the left, its value on the right, filled while on.
static void drawSwitchRow(int y, int rx, int rw, const char *lbl, const char *val, bool on) {
  gfx->fillRoundRect(rx, y, rw, CLKSET_ROW_H, 10, on ? UI_ACCENT : UI_WHITE);
  gfx->drawRoundRect(rx, y, rw, CLKSET_ROW_H, 10, UI_INK);
  const uint16_t ink = on ? UI_CREAM : UI_INK;
  const int lw = uiTextWidth(UIT_SMALL, lbl), vw = uiTextWidth(UIT_SMALL, val);
  if (lw + vw + 36 <= rw) {
    uiDrawTextLeft(rx + 14, y, CLKSET_ROW_H, rw - vw - 36, UIT_SMALL, UIT_TINY, lbl, ink);
    uiDrawTextRight(rx + rw - 14, y, CLKSET_ROW_H, vw + 4, UIT_SMALL, UIT_TINY, val, ink);
  } else {
    char comb[48];
    snprintf(comb, sizeof(comb), "%s %s", lbl, val);
    uiDrawTextCenter(CX, y, CLKSET_ROW_H, rw - 16, UIT_SMALL, UIT_TINY, comb, ink);
  }
}
void renderClockFormat() {
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(3);
  gfx->setCursor(CX - (int)strlen(T(S_CLK_TITLE)) * 9, 30);
  gfx->print(T(S_CLK_TITLE));
  int rx, rw;
  clockSetRowRect(0, &rx, &rw);
  drawSwitchRow(CLKSET_ROW_Y(0), rx, rw, T(S_CLK_FORMAT), gClock24 ? "24 H" : "12 H", gClock24);
  clockSetRowRect(1, &rx, &rw);
  drawSwitchRow(CLKSET_ROW_Y(1), rx, rw, T(S_STANDBY), T(gStandbyClock ? S_YES : S_NO), gStandbyClock);
  clockSetRowRect(2, &rx, &rw);
  {
    char v[32];
    snprintf(v, sizeof(v), "%s >", T((StrId)(S_SBF_DOTS + gStandbyFace)));
    drawSwitchRow(CLKSET_ROW_Y(2), rx, rw, T(S_SB_STYLE), v, false);
    // the ink, as a dot before the face's name
    const int dx = rx + rw - 14 - uiTextWidth(UIT_SMALL, v) - 16;
    if (dx > rx + uiTextWidth(UIT_SMALL, T(S_SB_STYLE)) + 30) {
      gfx->fillCircle(dx, CLKSET_ROW_Y(2) + CLKSET_ROW_H / 2, 8, standbyInkColor(gStandbyInk));
      gfx->drawCircle(dx, CLKSET_ROW_Y(2) + CLKSET_ROW_H / 2, 8, UI_INK);
    }
  }
  uiDrawTextCenter(CX, CLKSET_HINT_Y, 20, 330, UIT_SMALL, UIT_TINY, T(S_STANDBY_HINT1), UI_INK_SOFT);
  uiDrawTextCenter(CX, CLKSET_HINT_Y + 24, 20, 330, UIT_SMALL, UIT_TINY, T(S_STANDBY_HINT2), UI_INK_SOFT);
}
void clockFormatTap(int16_t x, int16_t y) {
  for (int i = 0; i < 3; i++) {
    int rx, rw;
    clockSetRowRect(i, &rx, &rw);
    if (y < CLKSET_ROW_Y(i) || y > CLKSET_ROW_Y(i) + CLKSET_ROW_H || x < rx || x > rx + rw) continue;
    if (i == 0) clock24Set(!gClock24);
    else if (i == 1) standbyClockSet(!gStandbyClock);
    else faceEdit = true;
    sfxPlay(SFX_TAP);
    return;
  }
}

// ---------- page 6: UPDATES (fork) ----------
// A newer firmware without a cable (netupdate.h). The radio is on only while a
// check or an install runs, never by itself, so it costs no battery the rest of
// the time. Rows: the Wi-Fi to use (tap: type its name, then its password), CHECK
// (CANCEL while it runs), the status, and under it one action: INSTALL when a
// newer build is ready, RESTART once it is in, FORGET WI-FI otherwise.
#define UPD_Y_WIFI 92
#define UPD_Y_CHECK 146
#define UPD_Y_STATUS 204
#define UPD_BAR_Y 270
#define UPD_Y_ACT 312
static void updRect(int y, int *rx, int *rw) { gameToggleRect(y, UI_TAP_MIN, rx, rw); }
static bool updHit(int y, int16_t tx, int16_t ty) {
  int rx, rw;
  updRect(y, &rx, &rw);
  return tx >= rx && tx <= rx + rw && ty >= y && ty <= y + UI_TAP_MIN;
}
static void updButton(int y, const char *label, uint16_t fill, uint16_t ink) {
  int rx, rw;
  updRect(y, &rx, &rw);
  gfx->fillRoundRect(rx, y, rw, UI_TAP_MIN, 10, fill);
  gfx->drawRoundRect(rx, y, rw, UI_TAP_MIN, 10, UI_INK);
  uiDrawTextCenter(CX, y, UI_TAP_MIN, rw - 16, UIT_SMALL, UIT_TINY, label, ink);
}
static const char *updErrText(NuError e) {
  switch (e) {
    case NUE_NO_CREDS: return T(S_UPD_E_NOCREDS);
    case NUE_NO_SSID:  return T(S_UPD_E_NOSSID);
    case NUE_BAD_PASS: return T(S_UPD_E_PASS);
    case NUE_SERVER:   return T(S_UPD_E_SERVER);
    case NUE_BAD_SIG:  return T(S_UPD_E_SIG);
    case NUE_BAD_FORMAT: return T(S_UPD_E_FORMAT);
    case NUE_BAD_HASH: return T(S_UPD_E_HASH);
    case NUE_WRITE:    return T(S_UPD_E_WRITE);
    case NUE_BATTERY:  return T(S_UPD_E_BATT);
    case NUE_LAYOUT:   return T(S_UPD_E_LAYOUT);
    case NUE_BUSY:     return T(S_UPD_E_BUSY);
    case NUE_TIMEOUT:  return T(S_UPD_E_TIMEOUT);
    default:           return T(S_UPD_E_NONET);
  }
}
// The networks in range: three-letter bars for the signal, a padlock when it has a
// password. Four a page, < > to page, and TYPE A NAME for a hidden one.
#define UPD_PICK_ROWS 4
#define UPD_PICK_PITCH 54
#define UPD_Y_PICKBAR 308
#define UPD_PICK_ARROW_W 56
static void drawSignal(int x, int y, int rssi, uint16_t ink) {     // 4 bars, bottom-left at (x, y)
  const int lit = rssi > -55 ? 4 : rssi > -65 ? 3 : rssi > -75 ? 2 : 1;
  for (int b = 0; b < 4; b++)
    gfx->fillRect(x + b * 6, y - 4 - b * 4, 4, 4 + b * 4, b < lit ? ink : UI_TRACK);
}
static void drawLock(int x, int y, uint16_t ink) {                 // padlock, body's top-left at (x, y)
  gfx->drawCircle(x + 5, y - 1, 4, ink);
  gfx->fillRect(x + 1, y + 1, 9, 2, UI_WHITE);
  gfx->fillRoundRect(x, y + 2, 11, 9, 2, ink);
}
static void renderWifiPicker() {
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(3);
  gfx->setCursor(CX - (int)strlen(T(S_UPD_WIFI)) * 9, 30);
  gfx->print(T(S_UPD_WIFI));
  const int n = nuScanCount();
  int rx, rw;
  if (n < 0 || n == 0) {
    uiDrawTextCenter(CX, 150, 28, 330, UIT_SMALL, UIT_TINY, T(n == NU_SCAN_RUNNING ? S_UPD_SEARCHING : S_UPD_NONE_FOUND), UI_INK);
  }
  const int pages = n > 0 ? (n + UPD_PICK_ROWS - 1) / UPD_PICK_ROWS : 1;
  if (updPickPage >= pages) updPickPage = pages - 1;
  for (int i = 0; i < UPD_PICK_ROWS; i++) {
    const int idx = updPickPage * UPD_PICK_ROWS + i;
    if (n <= 0 || idx >= n) break;
    const int y = UPD_Y_WIFI + i * UPD_PICK_PITCH;
    char name[33]; int rssi = -90; bool secure = true;
    nuScanGet(idx, name, sizeof(name), &rssi, &secure);
    updRect(y, &rx, &rw);
    gfx->fillRoundRect(rx, y, rw, UI_TAP_MIN, 10, UI_WHITE);
    gfx->drawRoundRect(rx, y, rw, UI_TAP_MIN, 10, UI_INK);
    uiDrawTextLeft(rx + 14, y, UI_TAP_MIN, rw - 84, UIT_SMALL, UIT_TINY, name, UI_INK);
    drawSignal(rx + rw - 38, y + 30, rssi, UI_INK);
    if (secure) drawLock(rx + rw - 58, y + 16, UI_INK);
  }
  // the bar under the list: < TYPE A NAME >
  updRect(UPD_Y_PICKBAR, &rx, &rw);
  const int gap = 6, mid = rw - 2 * (UPD_PICK_ARROW_W + gap);
  const bool canPrev = updPickPage > 0, canNext = updPickPage + 1 < pages;
  for (int k = 0; k < 3; k++) {
    const int x = k == 0 ? rx : k == 1 ? rx + UPD_PICK_ARROW_W + gap : rx + rw - UPD_PICK_ARROW_W;
    const int w = k == 1 ? mid : UPD_PICK_ARROW_W;
    const bool live = k == 1 || (k == 0 ? canPrev : canNext);
    gfx->fillRoundRect(x, UPD_Y_PICKBAR, w, UI_TAP_MIN, 10, live ? UI_WHITE : UI_TRACK);
    gfx->drawRoundRect(x, UPD_Y_PICKBAR, w, UI_TAP_MIN, 10, UI_INK);
    if (k == 1) uiDrawTextCenter(x + w / 2, UPD_Y_PICKBAR, UI_TAP_MIN, w - 12, UIT_SMALL, UIT_TINY, T(S_UPD_TYPE_NAME), UI_INK);
    else { gfx->setTextColor(live ? UI_INK : 0x8410); gfx->setTextSize(3); gfx->setCursor(x + w / 2 - 9, UPD_Y_PICKBAR + 11); gfx->print(k == 0 ? "<" : ">"); }
  }
}
void renderUpdates() {
  if (updPick) { renderWifiPicker(); return; }
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(3);
  gfx->setCursor(CX - (int)strlen(T(S_UPD_TITLE)) * 9, 30);
  gfx->print(T(S_UPD_TITLE));
  const NuStatus &st = nuStatus();
  const NuState state = st.state;
  const bool busy = nuBusy();
  char ssid[33];
  nuSsid(ssid, sizeof(ssid));
  const bool have = ssid[0] != 0;
  int rx, rw;
  updRect(UPD_Y_WIFI, &rx, &rw);
  drawSwitchRow(UPD_Y_WIFI, rx, rw, T(S_UPD_WIFI), have ? ssid : T(S_UPD_NOT_SET), false);
  if (busy) updButton(UPD_Y_CHECK, T(S_UPD_CANCEL), UI_BAR_BAD, UI_WHITE);
  else updButton(UPD_Y_CHECK, T(S_UPD_CHECK), have ? UI_ACCENT : UI_TRACK, have ? UI_CREAM : UI_INK_SOFT);

  char l1[72] = "", l2[72] = "";
  switch (state) {
    case NU_CONNECTING: snprintf(l1, sizeof(l1), "%s", T(S_UPD_CONNECTING)); break;
    case NU_CHECKING:   snprintf(l1, sizeof(l1), "%s", T(S_UPD_CHECKING)); break;
    case NU_UP_TO_DATE:
      snprintf(l1, sizeof(l1), "%s", T(S_UPD_UPTODATE));
      snprintf(l2, sizeof(l2), "v%s", FW_VERSION);
      break;
    case NU_AVAILABLE:
      snprintf(l1, sizeof(l1), T(S_UPD_AVAIL_FMT), st.version);
      snprintf(l2, sizeof(l2), T(S_UPD_SIZE_FMT), (unsigned)(st.bytes / 1048576UL), (unsigned)((st.bytes % 1048576UL) * 10 / 1048576UL));
      break;
    case NU_DOWNLOADING:
      snprintf(l1, sizeof(l1), T(S_UPD_DOWNLOADING_FMT), st.total ? (unsigned)((uint64_t)st.done * 100 / st.total) : 0u);
      break;
    case NU_VERIFYING:  snprintf(l1, sizeof(l1), "%s", T(S_UPD_VERIFYING)); break;
    case NU_PACKS_AVAILABLE: snprintf(l1, sizeof(l1), T(S_UPD_PACKS_FMT), (unsigned)st.packs); snprintf(l2, sizeof(l2), "v%s", FW_VERSION); break;
    case NU_PACKS_DONE: snprintf(l1, sizeof(l1), "%s", T(S_UPD_PACKS_DONE)); break;
    case NU_DONE:
      snprintf(l1, sizeof(l1), T(S_UPD_DONE_FMT), st.version);
      snprintf(l2, sizeof(l2), "%s", T(S_UPD_DONE_HINT));
      break;
    case NU_ERROR:
      snprintf(l1, sizeof(l1), "%s", updErrText(st.error));
      if (st.error == NUE_SERVER && nuLastHttp()) snprintf(l2, sizeof(l2), "HTTP %d", nuLastHttp());   // what the server (or the library) said
      break;
    default:
      snprintf(l1, sizeof(l1), "TamaPoke v%s", FW_VERSION);
      snprintf(l2, sizeof(l2), "%s", T(S_UPD_HINT));
      break;
  }
  uiDrawTextCenter(CX, UPD_Y_STATUS, 28, 330, UIT_SMALL, UIT_TINY, l1, UI_INK);
  if (l2[0]) uiDrawTextCenter(CX, UPD_Y_STATUS + 30, 24, 330, UIT_SMALL, UIT_TINY, l2, UI_INK_SOFT);
  if (state == NU_DOWNLOADING && st.total) {
    const int bw = 260, bx = CX - bw / 2;
    gfx->fillRoundRect(bx, UPD_BAR_Y, bw, 14, 7, UI_TRACK);
    const int fw = (int)((uint64_t)st.done * bw / st.total);
    if (fw > 0) gfx->fillRoundRect(bx, UPD_BAR_Y, fw < 14 ? 14 : fw, 14, 7, UI_ACCENT);
    gfx->drawRoundRect(bx, UPD_BAR_Y, bw, 14, 7, UI_INK);
  }
  char b[40];
  if (state == NU_AVAILABLE && !busy) {
    snprintf(b, sizeof(b), T(S_UPD_INSTALL_FMT), st.version);
    updButton(UPD_Y_ACT, b, UI_ACCENT, UI_CREAM);
  } else if (state == NU_PACKS_AVAILABLE && !busy) {
    updButton(UPD_Y_ACT, T(S_UPD_PACKS_GO), UI_ACCENT, UI_CREAM);
  } else if (state == NU_DONE) {
    updButton(UPD_Y_ACT, T(S_UPD_RESTART), UI_ACCENT, UI_CREAM);
  } else if (!busy && have) {
    updButton(UPD_Y_ACT, T(S_UPD_FORGET), UI_TRACK, UI_INK);
  }
}
void openWifiPicker() {
  updPick = true;
  updPickPage = 0;
  nuScanStart();
}
static void updPickTap(int16_t x, int16_t y) {
  const int n = nuScanCount();
  int rx, rw;
  for (int i = 0; i < UPD_PICK_ROWS; i++) {
    const int idx = updPickPage * UPD_PICK_ROWS + i;
    if (n <= 0 || idx >= n) break;
    if (!updHit(UPD_Y_WIFI + i * UPD_PICK_PITCH, x, y)) continue;
    char name[33]; bool secure = true;
    nuScanGet(idx, name, sizeof(name), nullptr, &secure);
    updPick = false;
    nuScanEnd();
    sfxPlay(SFX_TAP);
    if (!secure) { nuSetCreds(name, ""); nuReset(); return; }   // an open network needs nothing typed
    strncpy(wifiTmp, name, sizeof(wifiTmp) - 1);
    wifiTmp[sizeof(wifiTmp) - 1] = 0;
    kbTarget = KB_WIFI_PASS;
    kbOpen = true;
    kbPage = 0;
    textBuf[0] = 0;
    textLen = 0;
    return;
  }
  updRect(UPD_Y_PICKBAR, &rx, &rw);
  if (y < UPD_Y_PICKBAR || y > UPD_Y_PICKBAR + UI_TAP_MIN || x < rx || x > rx + rw) return;
  const int pages = n > 0 ? (n + UPD_PICK_ROWS - 1) / UPD_PICK_ROWS : 1;
  if (x < rx + UPD_PICK_ARROW_W + 3) {
    if (updPickPage > 0) { updPickPage--; sfxPlay(SFX_TAP); } else sfxPlay(SFX_DENY);
  } else if (x > rx + rw - UPD_PICK_ARROW_W - 3) {
    if (updPickPage + 1 < pages) { updPickPage++; sfxPlay(SFX_TAP); } else sfxPlay(SFX_DENY);
  } else {
    updPick = false;
    nuScanEnd();
    sfxPlay(SFX_TAP);
    openWifiEntry();
  }
}
void updatesTap(int16_t x, int16_t y) {
  if (updPick) { updPickTap(x, y); return; }
  const NuStatus &st = nuStatus();
  const bool busy = nuBusy();
  char ssid[33];
  nuSsid(ssid, sizeof(ssid));
  const bool have = ssid[0] != 0;
  if (updHit(UPD_Y_WIFI, x, y)) {
    if (busy) { sfxPlay(SFX_DENY); return; }
    sfxPlay(SFX_TAP);
    openWifiPicker();
  } else if (updHit(UPD_Y_CHECK, x, y)) {
    sfxPlay(SFX_TAP);
    if (busy) nuCancel();
    else if (!have) openWifiPicker();
    else { nuReset(); nuCheck(); }
  } else if (updHit(UPD_Y_ACT, x, y)) {
    if (st.state == NU_AVAILABLE && !busy) { sfxPlay(SFX_TAP); nuInstall(); }
    else if (st.state == NU_PACKS_AVAILABLE && !busy) { sfxPlay(SFX_TAP); nuPacksGet(); }
    else if (st.state == NU_DONE) { sfxPlay(SFX_TAP); delay(150); ESP.restart(); }   // the shutdown hook saves first
    else if (!busy && have) { sfxPlay(SFX_TAP); nuClearCreds(); nuReset(); }
  }
}

// ---------- page 7: DATE (fork, 2026-12-29) ----------
// The clock page sets the hour and the minute and keeps the day it had, so a board whose battery-backed
// clock started on the wrong day (a blank one begins on 1 January 2026) showed the wrong date for good.
// This page sets the date by hand (DAY, MONTH, YEAR, then SET DATE), or reads it from the internet:
// SYNC FROM WI-FI asks the update server what time it is (the Date header of its answer), adds the
// UTC offset set on the row above, and sets the clock to that. The offset steps by half hours (UTC-08:00
// ... UTC+14:00) and is guessed on the first sync from the hour the board was showing; daylight saving is
// one step of the offset. After the first offset is known, every successful update check also corrects a
// clock that has drifted by more than a minute and a half. The radio is on only while a sync runs.
#define DATE_Y0 80
#define DATE_PITCH 48
enum : uint8_t { DR_DAY = 0, DR_MON, DR_YEAR, DR_SET, DR_TZ, DR_SYNC, DR_ROWS };
static int dateRowY(int i) { return DATE_Y0 + i * DATE_PITCH; }
int uiDateRowCenterY(int i) { return dateRowY(i) + UI_TAP_MIN / 2; }
int uiDateRows() { return DR_ROWS; }
int uiDateStepX(int i, int dir) { int rx, rw; gameToggleRect(dateRowY(i), UI_TAP_MIN, &rx, &rw); return dir < 0 ? rx + SET_STEP_W / 2 : rx + rw - SET_STEP_W / 2; }   // the middle of a stepper's - or +
static uint32_t gDateUtc = 0, gDateUtcMs = 0;   // the last UTC time the server gave, and when (to re-apply it after the zone changes)

void dateFieldsFrom(uint32_t e) {
  int32_t y; uint32_t m, d;
  dmCivilFromDays((int32_t)(e / 86400UL), &y, &m, &d);
  clockYear = y < 2026 ? 2026 : (y > 2099 ? 2099 : y);
  clockMon = (int)m; clockDay = (int)d;
}
static void dateSetLocal(uint32_t local) {   // the clock, to this local time: no aging (pet.setClock does not judge it)
  if (local < CLOCK_EPOCH_FLOOR) return;
  rtcSetEpoch(local);
  pet.setClock(local);
  dateFieldsFrom(local);
}
static uint32_t dateNowLocal() { return pet.lastSeenEpoch ? pet.lastSeenEpoch : rtcEpoch(); }
void dateNetTick() {
  const bool asked = nuStatus().state == NU_TIME_DONE;   // the SYNC button, as opposed to a time seen in passing
  const uint32_t utc = nuTimeTake();
  if (!utc) { if (asked) nuReset(); return; }
  if (!asked && !gTzSet) return;                          // no zone chosen yet: a check on its own never moves the clock
  const uint32_t cur = dateNowLocal();
  if (!gTzSet) {   // the first sync: the zone is whatever makes the hour the board shows agree with the server's
    int d = (int)((cur / 60) % 1440) - (int)((utc / 60) % 1440);   // minutes east, modulo a day
    while (d > 720) d -= 1440;
    while (d < -720) d += 1440;
    d = (d >= 0 ? d + 15 : d - 15) / 30 * 30;
    tzPut((int16_t)(d < -720 ? -720 : (d > 840 ? 840 : d)));
  }
  const uint32_t local = (uint32_t)((int64_t)utc + (int64_t)gTzMin * 60);
  const uint32_t diff = local > cur ? local - cur : cur - local;
  if (asked || diff >= 90) dateSetLocal(local);
  if (asked) { gDateUtc = utc; gDateUtcMs = millis(); gDateSynced = true; nuReset(); }
}
static void dateZoneText(char *out, size_t n) {
  const int a = gTzMin < 0 ? -gTzMin : gTzMin;
  snprintf(out, n, "UTC%c%02d:%02d", gTzMin < 0 ? '-' : '+', a / 60, a % 60);
}
static void dateStepper(int y, const char *text) {
  int rx, rw;
  updRect(y, &rx, &rw);
  gfx->fillRoundRect(rx, y, rw, UI_TAP_MIN, 10, UI_BG_DAY);
  gfx->drawRoundRect(rx, y, rw, UI_TAP_MIN, 10, UI_INK);
  for (int b = 0; b < 2; b++) {
    const int bx = b ? rx + rw - SET_STEP_W : rx;
    gfx->fillRoundRect(bx, y, SET_STEP_W, UI_TAP_MIN, 10, UI_WHITE);
    gfx->drawRoundRect(bx, y, SET_STEP_W, UI_TAP_MIN, 10, UI_INK);
    gfx->setTextColor(UI_INK);
    gfx->setTextSize(3);
    gfx->setCursor(bx + SET_STEP_W / 2 - 8, y + UI_TAP_MIN / 2 - 11);
    gfx->print(b ? "+" : "-");
  }
  uiDrawTextCenter(CX, y, UI_TAP_MIN, rw - 2 * SET_STEP_W - 8, UIT_SMALL, UIT_TINY, text, UI_INK);
}
static int dateStepHit(int y, int16_t x, int16_t ty) {   // -1 / +1 on the ends of a stepper, 0 elsewhere
  int rx, rw;
  updRect(y, &rx, &rw);
  if (!updHit(y, x, ty)) return 0;
  return x < rx + SET_STEP_W ? -1 : (x > rx + rw - SET_STEP_W ? 1 : 0);
}
void renderClockDate() {
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(3);
  gfx->setCursor(CX - (int)strlen(T(S_DATE_TITLE)) * 9, 30);
  gfx->print(T(S_DATE_TITLE));
  char b[40];
  snprintf(b, sizeof(b), T(S_DAY_FMT), (unsigned)clockDay);
  dateStepper(dateRowY(DR_DAY), b);
  snprintf(b, sizeof(b), T(S_MONTH_FMT), T((StrId)(S_MO_JAN + clockMon - 1)));
  dateStepper(dateRowY(DR_MON), b);
  snprintf(b, sizeof(b), T(S_YEAR_FMT), (unsigned)clockYear);
  dateStepper(dateRowY(DR_YEAR), b);
  updButton(dateRowY(DR_SET), T(S_DATE_SET), UI_ACCENT, UI_CREAM);
  dateZoneText(b, sizeof(b));
  dateStepper(dateRowY(DR_TZ), b);
  const NuStatus &st = nuStatus();
  char ssid[33];
  nuSsid(ssid, sizeof(ssid));
  const bool have = ssid[0] != 0;
  if (nuBusy()) updButton(dateRowY(DR_SYNC), T(S_UPD_CONNECTING), UI_BAR_BAD, UI_WHITE);
  else if (st.state == NU_ERROR) updButton(dateRowY(DR_SYNC), updErrText(st.error), UI_TRACK, UI_INK);
  else if (gDateSynced) updButton(dateRowY(DR_SYNC), T(S_DATE_SYNCED), UI_WHITE, UI_INK);
  else updButton(dateRowY(DR_SYNC), T(S_DATE_SYNC), have ? UI_ACCENT : UI_TRACK, have ? UI_CREAM : UI_INK_SOFT);
}
void clockDateTap(int16_t x, int16_t y) {
  int dir;
  if ((dir = dateStepHit(dateRowY(DR_DAY), x, y))) {
    const int n = dmMonthDays(clockYear, (uint32_t)clockMon);
    clockDay = (clockDay - 1 + dir + n) % n + 1;
    sfxPlay(SFX_TAP);
  } else if ((dir = dateStepHit(dateRowY(DR_MON), x, y))) {
    clockMon = (clockMon - 1 + dir + 12) % 12 + 1;
    const int n = dmMonthDays(clockYear, (uint32_t)clockMon);
    if (clockDay > n) clockDay = n;
    sfxPlay(SFX_TAP);
  } else if ((dir = dateStepHit(dateRowY(DR_YEAR), x, y))) {
    const int ny = clockYear + dir;
    if (ny < 2026 || ny > 2099) { sfxPlay(SFX_DENY); return; }
    clockYear = ny;
    const int n = dmMonthDays(clockYear, (uint32_t)clockMon);
    if (clockDay > n) clockDay = n;
    sfxPlay(SFX_TAP);
  } else if (updHit(dateRowY(DR_SET), x, y)) {
    const uint32_t e = dmEpoch(clockYear, (uint32_t)clockMon, (uint32_t)clockDay, dateNowLocal() % 86400UL);   // the hour and minute stay
    dateSetLocal(e);
    gDateSynced = false;
    clockOpen = false;
    sfxPlay(SFX_TAP);
  } else if ((dir = dateStepHit(dateRowY(DR_TZ), x, y))) {
    int m = gTzMin + dir * 30;
    if (m < -720 || m > 840) { sfxPlay(SFX_DENY); return; }
    tzPut((int16_t)m);
    if (gDateUtc && millis() - gDateUtcMs < 3600000UL)   // a time the server gave this hour: the new zone is applied to it at once
      dateSetLocal((uint32_t)((int64_t)gDateUtc + (millis() - gDateUtcMs) / 1000 + (int64_t)gTzMin * 60));
    sfxPlay(SFX_TAP);
  } else if (updHit(dateRowY(DR_SYNC), x, y)) {
    char ssid[33];
    nuSsid(ssid, sizeof(ssid));
    sfxPlay(SFX_TAP);
    if (nuBusy()) nuCancel();
    else if (!ssid[0]) { clockPage = 5; openWifiPicker(); }   // no Wi-Fi yet: pick one on the UPDATES page
    else { nuReset(); gDateSynced = false; nuTimeSync(); }
  }
}

// The face picker: the standby clock as it will look (held still), with the
// face's name and n/6 at the top, < > at the sides (or swipe sideways), and
// COLOUR and DONE at the bottom. Down backs out, like DONE.
#define SBP_PILL_Y 24
#define SBP_PILL_H 38
#define SBP_ARROW_X 46
#define SBP_ARROW_R 26
#define SBP_BTN_Y 392
#define SBP_BTN_H UI_TAP_MIN
#define SBP_BTN_W 104
#define SBP_BTN_GAP 8
#define SBP_PANEL C565(0x22, 0x25, 0x2C)
#define SBP_EDGE C565(0x6A, 0x70, 0x7E)
int uiFacePickArrowX(int dir) { return dir < 0 ? SBP_ARROW_X : 2 * CX - SBP_ARROW_X; }
int uiFacePickBtnX(int which) { return which == 0 ? CX - SBP_BTN_GAP / 2 - SBP_BTN_W / 2 : CX + SBP_BTN_GAP / 2 + SBP_BTN_W / 2; }
int uiFacePickBtnY() { return SBP_BTN_Y + SBP_BTN_H / 2; }
static void sbpButton(int x, int y, int w, int h, const char *label, uint16_t fill, uint16_t ink) {
  gfx->fillRoundRect(x, y, w, h, h / 2, fill);
  gfx->drawRoundRect(x, y, w, h, h / 2, SBP_EDGE);
  uiDrawTextCenter(x + w / 2, y, h, w - 16, UIT_SMALL, UIT_MICRO, label, ink);
}
void renderFacePicker() {
  renderStandbyFace(false);
  {
    char b[32];
    snprintf(b, sizeof(b), "%s  %u/%u", T((StrId)(S_SBF_DOTS + gStandbyFace)), (unsigned)(gStandbyFace + 1),
             (unsigned)SB_FACE_COUNT);
    int w = uiTextWidth(UIT_SMALL, b) + 32;
    if (w > 200) w = 200;
    sbpButton(CX - w / 2, SBP_PILL_Y, w, SBP_PILL_H, b, SBP_PANEL, UI_WHITE);
  }
  for (int d = -1; d <= 1; d += 2) {
    const int ax = uiFacePickArrowX(d);
    gfx->fillCircle(ax, CY, SBP_ARROW_R, SBP_PANEL);
    gfx->drawCircle(ax, CY, SBP_ARROW_R, SBP_EDGE);
    uiDrawTextCenter(ax, CY - 12, 24, 40, UIT_MID, UIT_SMALL, d < 0 ? "<" : ">", UI_WHITE);
  }
  // COLOUR: its name, on a chip of the ink itself
  {
    const int x = CX - SBP_BTN_GAP / 2 - SBP_BTN_W;
    const uint16_t ink = standbyInkColor(gStandbyInk);
    sbpButton(x, SBP_BTN_Y, SBP_BTN_W, SBP_BTN_H, "", SBP_PANEL, UI_WHITE);
    gfx->fillCircle(x + 22, SBP_BTN_Y + SBP_BTN_H / 2, 9, ink);
    uiDrawTextCenter(x + 22 + (SBP_BTN_W - 22) / 2, SBP_BTN_Y, SBP_BTN_H, SBP_BTN_W - 40, UIT_SMALL, UIT_MICRO,
                     T((StrId)(S_SBI_WHITE + gStandbyInk)), UI_WHITE);
  }
  sbpButton(CX + SBP_BTN_GAP / 2, SBP_BTN_Y, SBP_BTN_W, SBP_BTN_H, T(S_ROOM_DONE), UI_ACCENT, UI_WHITE);
}
void faceStep(int dir) {
  standbyFaceSet((uint8_t)((gStandbyFace + SB_FACE_COUNT + dir) % SB_FACE_COUNT));
  sfxPlay(SFX_TAP);
}
void facePickTap(int16_t x, int16_t y) {
  for (int d = -1; d <= 1; d += 2) {
    const int dx = x - uiFacePickArrowX(d), dy = y - CY;
    if (dx * dx + dy * dy <= 40 * 40) { faceStep(d); return; }
  }
  if (y >= SBP_PILL_Y - 6 && y <= SBP_PILL_Y + SBP_PILL_H + 6 && x > CX - 110 && x < CX + 110) { faceStep(1); return; }
  if (y >= SBP_BTN_Y - 4 && y <= SBP_BTN_Y + SBP_BTN_H + 4) {
    if (x >= CX - SBP_BTN_GAP / 2 - SBP_BTN_W && x < CX) {
      standbyInkSet((uint8_t)((gStandbyInk + 1) % SB_INK_COUNT));
      sfxPlay(SFX_TAP);
      return;
    }
    if (x >= CX && x <= CX + SBP_BTN_GAP / 2 + SBP_BTN_W) { faceEdit = false; sfxPlay(SFX_TAP); return; }
  }
}

// ===========================================================================
// COMMANDER: a life, poison and commander-damage tracker for a table of 2..6.
//
// One board lies flat in the middle and every player reads it from their own
// seat, so nothing here is "upright": the glass is cut into one wedge per player,
// and each wedge's creature and number are turned to face the seat at its outer
// edge. The rules are cmdr.cpp's; this is the picture and the finger.
//
// THE GESTURES (the whole point of a table counter is that nobody looks twice):
//   tap a wedge ........ -1 life
//   drag a wedge ....... round the rim, like the scroll: a big number follows the
//                        finger, release to apply it. Clockwise adds, counter-
//                        clockwise takes.
//   flick a wedge ...... quickly, along the line to the player: away from them +1,
//                        toward them -1
//   hold a wedge ....... that player's card, in that wedge's colour and turned to
//                        that seat: life +-1/+-5, poison, and the damage taken from
//                        ONE opponent's commander at a time (< > or a swipe pages
//                        round the table)
//   the middle button .. RESUME / UNDO LAST / RESET GAME / LEAVE
//
// WHILE IT IS IN USE the creature's needs do not fall (Pet::tableHold); ten minutes
// without a touch, or the board being off, and they fall as usual. Leaving
// asks first, resumes care and KEEPS the game; only RESET GAME wipes it. The game
// is written a couple of seconds after a change, so a power cut costs at most
// the last tap, and a reboot lands straight back on the table.
//
// It bypasses the rim and the swipes on purpose (handleTouch hands it every
// touch): a drag on this screen is a number, not a page.
// ===========================================================================
#define CM_HUB 100           // a touch target that is not a wedge
#define CM_R 227             // the wedges' outer radius (the glass is 233)
#define CM_HUB_R 44
#define CM_HUB_TOUCH 52      // a 104 px circle: the one control every seat shares
#define CM_HOLD_MS 650
#define CM_SAVE_MS 2500
#define CM_MAP_GAP 254
#define CM_MAP_OUT 255

CmdrGame gCmdr;
enum : uint8_t { CMV_PIE = 0, CMV_CARD, CMV_MENU, CMV_RESET, CMV_LEAVE };
uint8_t cmdrView = CMV_PIE;   // (not static: the tests read the view)
uint8_t cmdrCardP = 0;
static bool cmdrDown = false, cmdrDragging = false, cmdrHeld = false, cmdrMoved = false, cmdrSwallow = false;
static int16_t cmdrX0 = 0, cmdrY0 = 0, cmdrXl = 0, cmdrYl = 0;
static uint32_t cmdrT0 = 0, cmdrSaveAt = 0, cmdrLastFlush = 0, cmdrSureUntil = 0;
uint32_t cmdrLastHash = 0;
static int cmdrTarget = -1, cmdrDelta = 0;
// The drag is an ANGLE round the middle, exactly like the rim scroll: clockwise adds,
// counter-clockwise takes. Finger travel along the rim is reckoned at one fixed radius, so
// a lap is the same number of points wherever on the wedge it is made.
static float cmdrAngPrev = 0, cmdrAngAcc = 0;
#define CM_DRAG_R 190.0f
// A quick FLICK along the line to the player is the one-point shortcut: away from them (toward
// the middle) is +1, toward them is -1. It has to be quick and mostly straight, which is exactly
// what a rim drag is not, so the two never fight over a gesture.
#define CM_FLICK_MS 350
#define CM_FLICK_MIN 28.0f
uint8_t cmdrOppIdx = 0;   // (not static: the tests read it) which opponent the card's commander-damage control is showing
uint8_t cmdrSetN = 4;
int16_t cmdrSetLife = 40;

bool cmdrFingerDown() { return cmdrDown; }

static inline uint16_t cmMix(uint16_t a, uint16_t b, int t256) {   // a toward b
  const int ar = a >> 11, ag = (a >> 5) & 63, ab = a & 31, br = b >> 11, bg = (b >> 5) & 63, bb = b & 31;
  return (uint16_t)(((ar + (br - ar) * t256 / 256) << 11) | ((ag + (bg - ag) * t256 / 256) << 5) | (ab + (bb - ab) * t256 / 256));
}
static const uint16_t CM_COL[CMDR_MAX_PLAYERS] = {
  C565(240, 120, 120), C565(110, 170, 235), C565(245, 200, 90),
  C565(120, 205, 140), C565(190, 140, 225), C565(245, 160, 100)
};
#define CM_GREY C565(205, 205, 205)

// ---- saving ----------------------------------------------------------------
static void cmdrSaveSoon() { cmdrSaveAt = millis() + CM_SAVE_MS; if (!cmdrSaveAt) cmdrSaveAt = 1; }
void cmdrFlush() {
  if (!cmdrSaveAt) return;
  cmdrSaveAt = 0;
  cmdrSave(gCmdr);
}
// Care is on hold only while the table is being USED: open, and touched within the
// last CM_HOLD_IDLE_MS. A tracker left open on a sleeping screen, or while the board
// is off, does not freeze the creature for hours.
#define CM_HOLD_IDLE_MS 600000UL
void cmdrTick(uint32_t now) {
  pet.tableHold = cmdrOpen && idleSince(now, lastInteract) <= CM_HOLD_IDLE_MS;   // the one place that says whether care is on hold
  if (cmdrSaveAt && (int32_t)(now - cmdrSaveAt) >= 0) cmdrFlush();
}

// ---- which wedge is under a pixel: one table, for the picture and the finger ----
static uint8_t *cmMap = nullptr;
static uint8_t cmMapN = 0;
static void cmMapFree() { if (cmMap) { free(cmMap); cmMap = nullptr; } cmMapN = 0; }
static bool cmMapEnsure() {
  if (cmMap && cmMapN == gCmdr.n) return true;
  if (!cmMap) {
    cmMap = (uint8_t *)ps_malloc((size_t)LCD_WIDTH * LCD_HEIGHT);
    if (!cmMap) cmMap = (uint8_t *)malloc((size_t)LCD_WIDTH * LCD_HEIGHT);
    if (!cmMap) return false;
  }
  const uint8_t n = gCmdr.n;
  for (int y = 0; y < LCD_HEIGHT; y++)
    for (int x = 0; x < LCD_WIDTH; x++) {
      const int dx = x - CX, dy = y - CY;
      const int r2 = dx * dx + dy * dy;
      uint8_t v = CM_MAP_OUT;
      if (r2 <= CM_R * CM_R) {
        float edge = 99.0f;
        v = cmdrWedgeAt(n, dx, dy, &edge);
        // the seam between two wedges: 2 px each side of the boundary ray
        if (r2 > (CM_HUB_R + 2) * (CM_HUB_R + 2) && sqrtf((float)r2) * edge * 0.0174533f < 2.0f) v = CM_MAP_GAP;
      }
      cmMap[(size_t)y * LCD_WIDTH + x] = v;
    }
  cmMapN = n;
  return true;
}

// ---- the offscreen card -----------------------------------------------------
// The card and the menus are drawn upright into a second canvas and then turned
// to the seat, which keeps every button's geometry in ONE upright frame -- the
// draw path and the tap path both work in it, the touch is turned back.
static Arduino_Canvas *cmCv = nullptr;
static void cmCanvasFree() { if (cmCv) { delete cmCv; cmCv = nullptr; } }
static Arduino_Canvas *cmCanvas() {
  if (cmCv) return cmCv;
  cmCv = new UiCanvas(LCD_WIDTH, LCD_HEIGHT, nullptr);
  if (!cmCv->begin(GFX_SKIP_OUTPUT_BEGIN)) { delete cmCv; cmCv = nullptr; }
  return cmCv;
}

// ---- turning things: upright (the seat's own frame) -> glass ---------------------
// local (lx right, ly DOWN = toward the player) -> glass offset: M = [[c,-s],[s,c]]
static inline void cmRot(float deg, float *c, float *s) { const float r = deg * 0.01745329252f; *c = cosf(r); *s = sinf(r); }

// A creature's thumbnail, cropped to what is drawn, turned by `deg` about its centre.
static const uint8_t *cmThumb(int16_t dex) {
  if (!thumbs.loaded) return nullptr;
  const uint8_t *b = thumbs.get(dex);
  if (!b || !b[0] || b[0] > 64 || !b[1] || b[1] > 64 || !b[2]) return nullptr;
  return b;
}
static bool cmThumbBox(const uint8_t *b, int *x0, int *y0, int *cw, int *ch) {
  const uint8_t w = b[0], h = b[1], n = b[2];
  const uint8_t *d = b + 3 + n * 2;
  int ax = w, ay = h, bx = -1, by = -1;
  for (int r = 0; r < h; r++)
    for (int c = 0; c < w; c++)
      if (d[r * w + c] != 0xFF) {
        if (c < ax) ax = c;
        if (c > bx) bx = c;
        if (r < ay) ay = r;
        if (r > by) by = r;
      }
  if (bx < 0) return false;
  *x0 = ax; *y0 = ay; *cw = bx - ax + 1; *ch = by - ay + 1;
  return true;
}
static uint16_t cmGrey(uint16_t c) {
  const int l = (((c >> 11) * 2 * 30) + (((c >> 5) & 63) * 59) + ((c & 31) * 2 * 11)) / 100;   // 0..63
  const int g = 14 + l * 3 / 5;
  return (uint16_t)(((g >> 1) << 11) | (g << 5) | (g >> 1));
}
static void cmBlitThumb(const uint8_t *b, float cx, float cy, float scale, float deg, bool grey) {
  int x0, y0, cw, ch;
  if (!cmThumbBox(b, &x0, &y0, &cw, &ch)) return;
  const uint8_t w = b[0], n = b[2];
  const uint8_t *pal = b + 3, *d = pal + n * 2;
  float c, s;
  cmRot(deg, &c, &s);
  const float hw = cw * scale * 0.5f, hh = ch * scale * 0.5f;
  const float ex = fabsf(c) * hw + fabsf(s) * hh + 1, ey = fabsf(s) * hw + fabsf(c) * hh + 1;
  uint16_t *fb = gfx->getFramebuffer();
  const int xa = (int)floorf(cx - ex), xb = (int)ceilf(cx + ex), ya = (int)floorf(cy - ey), yb = (int)ceilf(cy + ey);
  for (int y = ya < 0 ? 0 : ya; y <= yb && y < LCD_HEIGHT; y++)
    for (int x = xa < 0 ? 0 : xa; x <= xb && x < LCD_WIDTH; x++) {
      const float dx = x + 0.5f - cx, dy = y + 0.5f - cy;
      const float lx = c * dx + s * dy, ly = -s * dx + c * dy;      // inverse: glass -> upright
      const float u = lx / scale + cw * 0.5f, v = ly / scale + ch * 0.5f;
      if (u < 0 || v < 0 || u >= cw || v >= ch) continue;
      const uint8_t k = d[(y0 + (int)v) * w + x0 + (int)u];
      if (k == 0xFF) continue;
      uint16_t col = (uint16_t)(pal[k * 2] | (pal[k * 2 + 1] << 8));
      fb[(size_t)y * LCD_WIDTH + x] = grey ? cmGrey(col) : col;
    }
}

// Text, turned and scaled. The glyphs are the UI font's own 4-bit alpha; they are
// rendered once into a mask and sampled bilinearly, so a turned number is smooth.
#define CM_MASK_W 200
#define CM_MASK_H 72
static uint8_t cmMask[CM_MASK_W * CM_MASK_H];
static CmText cmTextMask(uint8_t tier, const char *s) {
  const UiFont &f = uiFontForTier(tier);
  memset(cmMask, 0, sizeof(cmMask));
  CmText t = { 0, f.height + 2, CM_MASK_W, CM_MASK_H, -1, -1 };
  if (t.h > CM_MASK_H) t.h = CM_MASK_H;
  const int baseY = f.ascent + 1;
  int x = 2;
  for (const char *p = s; *p; p++) {
    const uint8_t ch = (uint8_t)*p;
    if (ch < 32 || ch >= 127) continue;
    const UiGlyph &g = f.g[ch - 32];
    for (int j = 0; j < g.h; j++) {
      const int py = baseY + g.yo + j;
      if (py < 0 || py >= t.h) continue;
      for (int i = 0; i < g.w; i++) {
        const int px = x + g.xo + i;
        if (px < 0 || px >= CM_MASK_W) continue;
        const int q = j * g.w + i;
        const uint8_t a = (f.bits[g.off + (q >> 1)] >> ((q & 1) ? 0 : 4)) & 15;
        if (!a) continue;
        cmMask[py * CM_MASK_W + px] = (uint8_t)(a * 17);
        if (px < t.ix0) t.ix0 = px;
        if (px > t.ix1) t.ix1 = px;
        if (py < t.iy0) t.iy0 = py;
        if (py > t.iy1) t.iy1 = py;
      }
    }
    x += g.adv;
  }
  t.w = x + 2 > CM_MASK_W ? CM_MASK_W : x + 2;
  if (t.ix1 < 0) { t.ix0 = t.iy0 = 0; t.ix1 = t.iy1 = 0; }
  return t;
}
static void cmBlitMask(const CmText &t, float cx, float cy, float scale, float deg, uint16_t col) {
  float c, s;
  cmRot(deg, &c, &s);
  const float mcx = (t.ix0 + t.ix1 + 1) * 0.5f, mcy = (t.iy0 + t.iy1 + 1) * 0.5f;
  const float hw = (t.ix1 - t.ix0 + 1) * 0.5f * scale + 2, hh = (t.iy1 - t.iy0 + 1) * 0.5f * scale + 2;
  const float ex = fabsf(c) * hw + fabsf(s) * hh, ey = fabsf(s) * hw + fabsf(c) * hh;
  uint16_t *fb = gfx->getFramebuffer();
  const int fr = col >> 11, fg = (col >> 5) & 63, fbl = col & 31;
  const int xa = (int)floorf(cx - ex), xb = (int)ceilf(cx + ex), ya = (int)floorf(cy - ey), yb = (int)ceilf(cy + ey);
  for (int y = ya < 0 ? 0 : ya; y <= yb && y < LCD_HEIGHT; y++)
    for (int x = xa < 0 ? 0 : xa; x <= xb && x < LCD_WIDTH; x++) {
      const float dx = x + 0.5f - cx, dy = y + 0.5f - cy;
      const float u = (c * dx + s * dy) / scale + mcx - 0.5f, v = (-s * dx + c * dy) / scale + mcy - 0.5f;
      const int iu = (int)floorf(u), iv = (int)floorf(v);
      if (iu < -1 || iv < -1 || iu >= t.w || iv >= t.h) continue;
      const float fu = u - iu, fv = v - iv;
      auto at = [&](int xx, int yy) -> float { return (xx < 0 || yy < 0 || xx >= t.w || yy >= t.h) ? 0.0f : (float)cmMask[yy * CM_MASK_W + xx]; };
      const float a = (at(iu, iv) * (1 - fu) + at(iu + 1, iv) * fu) * (1 - fv) + (at(iu, iv + 1) * (1 - fu) + at(iu + 1, iv + 1) * fu) * fv;
      const int ai = (int)(a * (16.0f / 255.0f) + 0.5f);   // 0..16
      if (ai <= 0) continue;
      uint16_t &dst = fb[(size_t)y * LCD_WIDTH + x];
      if (ai >= 16) { dst = col; continue; }
      const int dr = dst >> 11, dg = (dst >> 5) & 63, db = dst & 31;
      dst = (uint16_t)(((dr + (fr - dr) * ai / 16) << 11) | ((dg + (fg - dg) * ai / 16) << 5) | (db + (fbl - db) * ai / 16));
    }
}
static void cmText(uint8_t tier, const char *s, float cx, float cy, float scale, float deg, uint16_t col, uint16_t outline = 0, bool hasOutline = false) {
  const CmText t = cmTextMask(tier, s);
  if (hasOutline)
    for (int k = 0; k < 8; k++) {
      const float ox = (k & 1 ? 1.0f : -1.0f) * ((k & 4) ? 0.0f : 2.0f), oy = (k & 2 ? 1.0f : -1.0f) * ((k & 4) ? 2.0f : 2.0f);
      float c, sn;
      cmRot(deg, &c, &sn);
      cmBlitMask(t, cx + c * ox - sn * oy, cy + sn * ox + c * oy, scale, deg, outline);
    }
  cmBlitMask(t, cx, cy, scale, deg, col);
}
static void cmFillRRect(float cx, float cy, float w, float h, float r, float deg, uint16_t col) {
  float c, s;
  cmRot(deg, &c, &s);
  const float hw = w * 0.5f, hh = h * 0.5f;
  const float ex = fabsf(c) * hw + fabsf(s) * hh + 1, ey = fabsf(s) * hw + fabsf(c) * hh + 1;
  uint16_t *fb = gfx->getFramebuffer();
  const int xa = (int)floorf(cx - ex), xb = (int)ceilf(cx + ex), ya = (int)floorf(cy - ey), yb = (int)ceilf(cy + ey);
  for (int y = ya < 0 ? 0 : ya; y <= yb && y < LCD_HEIGHT; y++)
    for (int x = xa < 0 ? 0 : xa; x <= xb && x < LCD_WIDTH; x++) {
      const float dx = x + 0.5f - cx, dy = y + 0.5f - cy;
      const float lx = fabsf(c * dx + s * dy), ly = fabsf(-s * dx + c * dy);
      if (lx > hw || ly > hh) continue;
      const float qx = lx - (hw - r), qy = ly - (hh - r);
      if (qx > 0 && qy > 0 && qx * qx + qy * qy > r * r) continue;
      fb[(size_t)y * LCD_WIDTH + x] = col;
    }
}

// The whole upright canvas, turned about the centre of the glass and copied onto
// the real framebuffer. Bilinear, so a card at 60 degrees is readable; at the
// four right angles the weights collapse and it is an exact copy.
static void cmBlitScreen(const uint16_t *src, uint16_t *dst, float deg) {
  // The card's one expensive step: every pixel of a 466 x 466 disc. While it runs the loop is
  // deaf to the touch panel, so a slow turn eats a quick second tap. Hence integer maths only:
  // the four right angles are plain copies, anything else is an incremental fixed-point
  // bilinear that copies the (large, flat) background without multiplying.
  const int W = LCD_WIDTH, H = LCD_HEIGHT;
  const int q = (int)lroundf(deg);
  if (fabsf(deg - (float)q) < 0.01f && (q % 90) == 0) {
    const int qq = ((q % 360) + 360) % 360;
    if (qq == 0) { memcpy(dst, src, (size_t)W * H * sizeof(uint16_t)); return; }
    if (qq == 180) {
      for (int y = 0; y < H; y++) {
        const uint16_t *r = src + (size_t)(H - 1 - y) * W;
        uint16_t *d = dst + (size_t)y * W;
        for (int x = 0; x < W; x++) d[x] = r[W - 1 - x];
      }
      return;
    }
    // 90 and 270: in 16 x 16 tiles, so both sides are walked a cache line at a time
    for (int ty = 0; ty < H; ty += 16)
      for (int tx = 0; tx < W; tx += 16) {
        const int ye = ty + 16 < H ? ty + 16 : H, xe = tx + 16 < W ? tx + 16 : W;
        for (int y = ty; y < ye; y++)
          for (int x = tx; x < xe; x++)
            dst[(size_t)y * W + x] = qq == 90 ? src[(size_t)(W - 1 - x) * W + y] : src[(size_t)x * W + (H - 1 - y)];
      }
    return;
  }
  float c, s;
  cmRot(deg, &c, &s);
  const float C0 = (W - 1) * 0.5f;
  const int32_t ci = (int32_t)lroundf(c * 65536.0f), si = (int32_t)lroundf(s * 65536.0f);
  for (int y = 0; y < H; y++) {
    const float dy = y - C0;
    const float h = sqrtf(fmaxf(0.0f, 233.0f * 233.0f - dy * dy));
    int xa = (int)ceilf(C0 - h), xb = (int)floorf(C0 + h);
    if (xa < 0) xa = 0;
    if (xb > W - 1) xb = W - 1;
    const float dx0 = xa - C0;
    int32_t U = (int32_t)lroundf((c * dx0 + s * dy + C0) * 65536.0f);
    int32_t V = (int32_t)lroundf((-s * dx0 + c * dy + C0) * 65536.0f);
    uint16_t *d = dst + (size_t)y * W;
    for (int x = xa; x <= xb; x++, U += ci, V -= si) {
      const int iu = U >> 16, iv = V >> 16;
      if ((unsigned)iu > (unsigned)(W - 2) || (unsigned)iv > (unsigned)(H - 2)) continue;
      const uint16_t *p = src + (size_t)iv * W + iu;
      const uint16_t p00 = p[0], p10 = p[1], p01 = p[W], p11 = p[W + 1];
      if (p00 == p10 && p00 == p01 && p00 == p11) { d[x] = p00; continue; }
      const int fu = (U >> 12) & 15, fv = (V >> 12) & 15;
      const int w11 = fu * fv, w10 = fu * (16 - fv), w01 = (16 - fu) * fv, w00 = 256 - w11 - w10 - w01;
      const int r = ((p00 >> 11) * w00 + (p10 >> 11) * w10 + (p01 >> 11) * w01 + (p11 >> 11) * w11 + 128) >> 8;
      const int g = (((p00 >> 5) & 63) * w00 + ((p10 >> 5) & 63) * w10 + ((p01 >> 5) & 63) * w01 + ((p11 >> 5) & 63) * w11 + 128) >> 8;
      const int b = ((p00 & 31) * w00 + (p10 & 31) * w10 + (p01 & 31) * w01 + (p11 & 31) * w11 + 128) >> 8;
      d[x] = (uint16_t)((r << 11) | (g << 5) | b);
    }
  }
}
// and a touch, the other way: glass -> the upright frame the card was drawn in
static void cmLocal(int16_t x, int16_t y, float deg, int *lx, int *ly) {
  float c, s;
  cmRot(deg, &c, &s);
  const float C0 = (LCD_WIDTH - 1) * 0.5f, dx = x - C0, dy = y - C0;
  *lx = (int)lroundf(c * dx + s * dy + C0);
  *ly = (int)lroundf(-s * dx + c * dy + C0);
}

// ---- the pie ---------------------------------------------------------------------
static const int16_t CM_RAD[7] = { 0, 0, 118, 126, 140, 146, 148 };       // block centre, from the middle
static const int16_t CM_SPR_H[7] = { 0, 0, 120, 110, 100, 84, 74 };       // creature height
static const float CM_NUM_SCALE[7] = { 0, 0, 2.0f, 1.8f, 1.45f, 1.25f, 1.15f };

static void cmDrawSweat(float cx, float cy, float deg, int size) {
  float c, s;
  cmRot(deg, &c, &s);
  const float r = size * 0.5f;
  const float px = cx + c * 0 - s * (r * 0.5f), py = cy + s * 0 + c * (r * 0.5f);
  gfx->fillCircle((int)px, (int)py, (int)(r * 0.8f), C565(120, 190, 255));
  const float tx = cx - s * (-r * 0.9f), ty = cy + c * (-r * 0.9f);
  gfx->fillTriangle((int)(px - c * r * 0.7f), (int)(py - s * r * 0.7f), (int)(px + c * r * 0.7f), (int)(py + s * r * 0.7f), (int)tx, (int)ty, C565(120, 190, 255));
}

// One seat's creature and number. `shown` is a creature's lean/lie and so on.
static void cmDrawSeat(uint8_t k) {
  const uint8_t n = gCmdr.n;
  const float a = cmdrSeatDeg(n, k);
  float c, s;
  cmRot(a, &c, &s);
  const CmdrMood mood = cmdrMood(gCmdr, k);
  const bool fainted = mood == CM_FAINTED;
  const uint8_t *th = cmThumb(gCmdr.dex[k]);
  int x0 = 0, y0 = 0, cw = 64, chh = 64, sc = 1;
  if (th && cmThumbBox(th, &x0, &y0, &cw, &chh)) {
    sc = CM_SPR_H[n] / chh;
    if (sc < 1) sc = 1;
  } else {
    th = nullptr;
    cw = chh = 64;
  }
  const float spW = (float)cw * (th ? sc : 1), spH = (float)chh * (th ? sc : 1);
  char num[8];
  snprintf(num, sizeof(num), "%d", gCmdr.life[k]);
  const CmText tm = cmTextMask(UIT_HUGE, num);
  float ns = CM_NUM_SCALE[n];
  const float wedgeW = n >= 4 ? 2.0f * CM_RAD[n] * tanf(3.14159265f / n) * 0.78f : 230.0f;
  if ((tm.ix1 - tm.ix0 + 1) * ns > wedgeW * (n >= 4 ? 1.0f : 0.5f)) ns = wedgeW * (n >= 4 ? 1.0f : 0.5f) / (tm.ix1 - tm.ix0 + 1);
  const float numW = (tm.ix1 - tm.ix0 + 1) * ns, numH = (tm.iy1 - tm.iy0 + 1) * ns;
  const int rad = CM_RAD[n];
  const float px = CX + (-s) * rad, py = CY + c * rad;       // block centre: out toward the seat
  float sprLx, sprLy, numLx, numLy;
  if (n >= 4) {   // the creature above the number
    const float H = spH + 4 + numH;
    sprLx = 0; sprLy = -H * 0.5f + spH * 0.5f;
    numLx = 0; numLy = H * 0.5f - numH * 0.5f;
  } else {        // side by side
    const float tot = spW + 12 + numW;
    sprLx = -tot * 0.5f + spW * 0.5f; sprLy = 0;
    numLx = tot * 0.5f - numW * 0.5f; numLy = 0;
  }
  const float sx = px + c * sprLx - s * sprLy, sy = py + s * sprLx + c * sprLy;
  const float nx = px + c * numLx - s * numLy, ny = py + s * numLx + c * numLy;
  const float lean = fainted ? 90.0f : mood == CM_WORRIED ? -8.0f : 0.0f;
  if (th) cmBlitThumb(th, sx, sy, sc, a + lean, fainted);
  else {
    gfx->fillCircle((int)sx, (int)sy, 30, fainted ? CM_GREY : UI_WHITE);
    gfx->drawCircle((int)sx, (int)sy, 30, UI_INK);
    char d[8];
    snprintf(d, sizeof(d), "%d", (int)gCmdr.dex[k]);
    cmText(UIT_SMALL, d, sx, sy, 1.0f, a, UI_INK);
  }
  if (mood == CM_WORRIED) {   // a drop at the creature's shoulder, nearer the number's side
    const float dlx = spW * 0.5f - 2, dly = -spH * 0.5f + 10;
    cmDrawSweat(sx + c * dlx - s * dly, sy + s * dlx + c * dly, a, 14);
  }
  cmText(UIT_HUGE, num, nx, ny, ns, a, fainted ? C565(150, 150, 150) : UI_WHITE);
}

// The seat being dragged: its number, big, and what it will become.
static void cmDrawDrag(uint8_t k) {
  const uint8_t n = gCmdr.n;
  const float a = cmdrSeatDeg(n, k);
  float c, s;
  cmRot(a, &c, &s);
  const int rad = CM_RAD[n] + 4;
  const float px = CX + (-s) * rad, py = CY + c * rad;
  auto at = [&](float lx, float ly, float *x, float *y) { *x = px + c * lx - s * ly; *y = py + s * lx + c * ly; };
  char big[8], pill[24];
  snprintf(big, sizeof(big), "%+d", cmdrDelta);
  snprintf(pill, sizeof(pill), "%d > %d", (int)gCmdr.life[k], (int)gCmdr.life[k] + cmdrDelta);
  const float f = n >= 5 ? 0.82f : 1.0f;
  float x, y;
  const CmText tb = cmTextMask(UIT_HUGE, big);
  float bs = (n <= 3 ? 2.5f : 2.0f) * f;
  const float maxW = n >= 4 ? 2.0f * rad * tanf(3.14159265f / n) * 0.7f : 260.0f;
  if ((tb.ix1 - tb.ix0 + 1) * bs > maxW) bs = maxW / (tb.ix1 - tb.ix0 + 1);
  at(0, -14 * f, &x, &y);
  cmText(UIT_HUGE, big, x, y, bs, a, UI_WHITE, UI_INK, true);
  at(0, 44 * f, &x, &y);
  const CmText tp = cmTextMask(UIT_SMALL, pill);
  const float pw = (tp.ix1 - tp.ix0 + 1) + 28, ph = 34;
  cmFillRRect(x, y, pw * f, ph * f, 17 * f, a, UI_INK);
  cmText(UIT_SMALL, pill, x, y, f, a, UI_WHITE);
  // which way is which: round the rim CLOCKWISE adds, and from the player's own seat that
  // is toward THEIR LEFT; counter-clockwise takes, toward their right
  const float hx = (tb.ix1 - tb.ix0 + 1) * bs * 0.5f + 28.0f * f;
  const bool plus = cmdrDelta > 0, minus = cmdrDelta < 0;
  const uint16_t dim = C565(180, 170, 160);
  at(-hx, -14 * f, &x, &y);
  cmText(UIT_BIG, "+", x, y, 1.2f * f, a, minus ? dim : UI_INK);
  at(hx, -14 * f, &x, &y);
  cmText(UIT_BIG, "-", x, y, 1.2f * f, a, plus ? dim : UI_INK);
}

static void cmDrawPie() {
  gfx->fillScreen(RGB565_BLACK);
  gfx->fillCircle(CX, CY, 231, UI_BG_DAY);
  const bool drag = cmdrDragging && cmdrTarget >= 0 && cmdrTarget < gCmdr.n;
  if (cmMapEnsure()) {
    uint16_t colOf[CMDR_MAX_PLAYERS];
    for (uint8_t k = 0; k < gCmdr.n; k++) {
      uint16_t col = cmdrOut(gCmdr, k) ? CM_GREY : CM_COL[k];
      if (drag && k != cmdrTarget) col = cmMix(col, UI_BG_DAY, 150);
      colOf[k] = col;
    }
    for (int y = CY - CM_R; y <= CY + CM_R; y++) {
      const uint8_t *row = cmMap + (size_t)y * LCD_WIDTH;
      int x = 0;
      while (x < LCD_WIDTH) {
        const uint8_t v = row[x];
        int e = x + 1;
        while (e < LCD_WIDTH && row[e] == v) e++;
        if (v != CM_MAP_OUT && v != CM_MAP_GAP && v < gCmdr.n) gfx->drawFastHLine(x, y, e - x, colOf[v]);
        x = e;
      }
    }
  }
  // the middle button: three bars, for MENU
  gfx->fillCircle(CX, CY, CM_HUB_R, UI_BG_DAY);
  gfx->drawCircle(CX, CY, CM_HUB_R, UI_INK);
  gfx->drawCircle(CX, CY, CM_HUB_R - 1, UI_INK);
  for (int b = -1; b <= 1; b++) gfx->fillRoundRect(CX - 14, CY + b * 11 - 2, 28, 5, 2, UI_INK);
  for (uint8_t k = 0; k < gCmdr.n; k++) {
    if (drag && k == cmdrTarget) continue;
    cmDrawSeat(k);
  }
  if (drag) cmDrawDrag((uint8_t)cmdrTarget);
}

// ---- the upright screens: the card, the menu and the two confirms --------------------
static inline bool cmIn(const CmR &r, int x, int y) { return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h; }
static CmR cmLifeBtn(int i) {   // -5 -1 [life] +1 +5
  static const int16_t X[4] = { 46, 110, 300, 364 };
  return { X[i], 104, 58, 52 };
}
static CmR cmPoisonBtn(int i) { return { (int16_t)(i ? 302 : 182), 158, 56, 46 }; }
static CmR cmBackBtn() { return { 163, 374, 140, 46 }; }
// Commander damage: ONE opponent at a time, in big buttons, with arrows (or a swipe) to page
// round the table. < [ - ] ( who, how much ) [ + ] >   -- the row is 84 px tall.
static CmR cmOppPrev() { return { 39, 230, 52, 84 }; }
static CmR cmOppMinus() { return { 97, 230, 92, 84 }; }
static CmR cmOppCard() { return { 195, 230, 76, 84 }; }
static CmR cmOppPlus() { return { 277, 230, 92, 84 }; }
static CmR cmOppNext() { return { 375, 230, 52, 84 }; }
static CmR cmMenuRow(int i) { return { (int16_t)(CX - 135), (int16_t)(108 + i * 58), 270, 50 }; }
static CmR cmConfirmBtn(int i) { return { (int16_t)(CX - 120), (int16_t)(256 + i * 70), 240, 56 }; }

static void cmBtn(const CmR &r, const char *label, uint16_t fill, uint16_t ink, uint8_t tier = UIT_SMALL) {
  gfx->fillRoundRect(r.x, r.y, r.w, r.h, 12, fill);
  gfx->drawRoundRect(r.x, r.y, r.w, r.h, 12, UI_INK);
  uiDrawTextCenter(r.x + r.w / 2, r.y, r.h, r.w - 10, tier, UIT_MICRO, label, ink);
}

static void cmDrawCard(uint8_t p) {
  gfx->fillScreen(RGB565_BLACK);
  const bool fainted = cmdrOut(gCmdr, p);
  gfx->fillCircle(CX, CY, 231, fainted ? CM_GREY : CM_COL[p]);   // the card wears its wedge's colour
  const uint8_t n = gCmdr.n;
  if (const uint8_t *th = cmThumb(gCmdr.dex[p])) {
    int x0, y0, cw, ch;
    if (cmThumbBox(th, &x0, &y0, &cw, &ch)) {
      int sc = 72 / ch;
      if (sc < 1) sc = 1;
      cmBlitThumb(th, CX, 22 + ch * sc / 2.0f + 6, sc, fainted ? 90.0f : 0.0f, fainted);
    }
  }
  char b[16];
  snprintf(b, sizeof(b), "%d", (int)gCmdr.life[p]);
  uiDrawTextCenter(CX, 104, 52, 120, UIT_HUGE, UIT_BIG, b, UI_INK);
  static const char *const LB[4] = { "-5", "-1", "+1", "+5" };
  for (int i = 0; i < 4; i++) cmBtn(cmLifeBtn(i), LB[i], UI_WHITE, UI_INK, i == 1 || i == 2 ? UIT_MID : UIT_SMALL);
  // poison
  uiDrawTextLeft(60, 158, 46, 120, UIT_SMALL, UIT_MICRO, T(S_CMDR_POISON), UI_INK);
  cmBtn(cmPoisonBtn(0), "-", UI_WHITE, UI_INK, UIT_MID);
  cmBtn(cmPoisonBtn(1), "+", UI_WHITE, UI_INK, UIT_MID);
  gfx->fillRoundRect(242, 158, 56, 46, 10, UI_WHITE);
  snprintf(b, sizeof(b), "%u", (unsigned)gCmdr.poison[p]);
  uiDrawTextCenter(270, 158, 46, 50, UIT_MID, UIT_SMALL, b, gCmdr.poison[p] >= CMDR_LETHAL_POISON ? UI_BAR_BAD : UI_INK);
  // commander damage taken: one opponent, paged
  uiDrawTextCenter(CX, 208, 20, 330, UIT_TINY, UIT_MICRO, T(S_CMDR_DAMAGE), UI_INK);
  const int cnt = n - 1;
  if (cmdrOppIdx >= cnt) cmdrOppIdx = 0;
  const uint8_t o = cmdrOpponent(gCmdr, p, cmdrOppIdx);
  const uint8_t v = gCmdr.dmg[p][o];
  const bool lethal = v >= CMDR_LETHAL_DAMAGE, many = cnt > 1;
  cmBtn(cmOppPrev(), "<", many ? UI_WHITE : UI_TRACK, many ? UI_INK : UI_INK_SOFT, UIT_BIG);
  cmBtn(cmOppMinus(), "-", UI_WHITE, UI_INK, UIT_HUGE);
  cmBtn(cmOppPlus(), "+", UI_WHITE, UI_INK, UIT_HUGE);
  cmBtn(cmOppNext(), ">", many ? UI_WHITE : UI_TRACK, many ? UI_INK : UI_INK_SOFT, UIT_BIG);
  const CmR cc = cmOppCard();
  gfx->fillRoundRect(cc.x, cc.y, cc.w, cc.h, 12, CM_COL[o]);            // their colour: which wedge they are
  gfx->fillRoundRect(cc.x + 4, cc.y + 10, cc.w - 8, cc.h - 14, 8, UI_WHITE);
  gfx->drawRoundRect(cc.x, cc.y, cc.w, cc.h, 12, lethal ? UI_BAR_BAD : UI_INK);
  if (const uint8_t *th = cmThumb(gCmdr.dex[o])) {
    int x0, y0, cw, ch;
    if (cmThumbBox(th, &x0, &y0, &cw, &ch)) cmBlitThumb(th, cc.x + cc.w / 2.0f, cc.y + 32, ch > 40 ? 40.0f / ch : (float)(40 / ch), 0, false);
  }
  snprintf(b, sizeof(b), "%u", (unsigned)v);
  uiDrawTextCenter(cc.x + cc.w / 2, cc.y + 54, 26, 66, UIT_MID, UIT_SMALL, b, lethal ? UI_BAR_BAD : UI_INK);
  // which of the opponents this is, in their colours
  for (int j = 0; j < cnt; j++) {
    const uint8_t oj = cmdrOpponent(gCmdr, p, (uint8_t)j);
    const int dx = CX + (j * 2 - (cnt - 1)) * 11;
    gfx->fillCircle(dx, 328, j == cmdrOppIdx ? 8 : 5, CM_COL[oj]);
    if (j == cmdrOppIdx) gfx->drawCircle(dx, 328, 9, UI_INK);
  }
  cmBtn(cmBackBtn(), T(S_CLOSE), UI_ACCENT, UI_CREAM);
}

static void cmDrawMenu() {
  gfx->fillScreen(RGB565_BLACK);
  gfx->fillCircle(CX, CY, 231, UI_BG_DAY);
  uiDrawTextCenter(CX, 34, 40, 320, UIT_BIG, UIT_MID, T(S_CMDR), UI_INK);
  uiDrawTextCenter(CX, 76, 24, 320, UIT_TINY, UIT_MICRO, T(S_CMDR_HOLD), UI_INK_SOFT);
  cmBtn(cmMenuRow(0), T(S_CMDR_RESUME), UI_ACCENT, UI_CREAM);
  cmBtn(cmMenuRow(1), T(S_CMDR_UNDO), cmdrCanUndo() ? UI_WHITE : UI_TRACK, cmdrCanUndo() ? UI_INK : UI_INK_SOFT);
  cmBtn(cmMenuRow(2), T(S_CMDR_RESET), UI_WHITE, UI_INK);
  cmBtn(cmMenuRow(3), T(S_CMDR_LEAVE), UI_WHITE, UI_INK);
}

static void cmDrawConfirm(bool reset) {
  gfx->fillScreen(RGB565_BLACK);
  gfx->fillCircle(CX, CY, 231, UI_BG_DAY);
  uiDrawTextCenter(CX, 96, 56, 330, UIT_BIG, UIT_MID, T(reset ? S_CMDR_RESET_Q : S_CMDR_LEAVE_Q), UI_INK);
  uiDrawTextCenter(CX, 168, 28, 360, UIT_SMALL, UIT_MICRO, T(reset ? S_CMDR_RESET_NOTE : S_CMDR_LEAVE_NOTE), UI_INK_SOFT);
  cmBtn(cmConfirmBtn(0), T(reset ? S_CMDR_RESET_GO : S_CMDR_LEAVE), reset ? UI_BAR_BAD : UI_ACCENT, reset ? UI_WHITE : UI_CREAM, UIT_MID);
  cmBtn(cmConfirmBtn(1), T(reset ? S_CMDR_CANCEL : S_CMDR_STAY), UI_WHITE, UI_INK, UIT_MID);
}

// The seat a view is turned to: a card faces its owner, the menus the bottom seat.
static float cmViewDeg() { return cmdrView == CMV_CARD ? cmdrSeatDeg(gCmdr.n, cmdrCardP) : 0.0f; }

static uint32_t cmHash() {
  uint32_t h = 2166136261u;
  auto mix = [&](uint32_t v) { h = (h ^ v) * 16777619u; };
  mix(cmdrView); mix(cmdrCardP); mix(cmdrOppIdx); mix(gLang); mix(cmdrCanUndo() ? 1 : 0);
  mix(cmdrDragging ? (uint32_t)(1000 + cmdrTarget * 4096 + (cmdrDelta + 4096)) : 0);
  mix(gCmdr.n);
  for (int i = 0; i < CMDR_MAX_PLAYERS; i++) {
    mix((uint16_t)gCmdr.life[i]); mix(gCmdr.poison[i]); mix((uint16_t)gCmdr.dex[i]);
    for (int j = 0; j < CMDR_MAX_PLAYERS; j++) mix(gCmdr.dmg[i][j]);
  }
  return h;
}

void cmdrRender() {
  const uint32_t now = millis();
  const uint32_t h = cmHash();
  if (h == cmdrLastHash && now - cmdrLastFlush < 4000) return;   // nothing changed: leave the glass alone
  cmdrLastHash = h;
  const uint32_t t0 = millis();
  if (cmdrView == CMV_PIE) {
    cmDrawPie();
  } else {
    const float deg = cmViewDeg();
    Arduino_Canvas *cv = (deg != 0.0f) ? cmCanvas() : nullptr;
    Arduino_Canvas *real = gfx;
    if (cv) gfx = cv;
    if (cmdrView == CMV_CARD) cmDrawCard(cmdrCardP);
    else if (cmdrView == CMV_MENU) cmDrawMenu();
    else cmDrawConfirm(cmdrView == CMV_RESET);
    gfx = real;
    if (cv) cmBlitScreen(cv->getFramebuffer(), real->getFramebuffer(), deg);
  }
  gfx->flush();
  cmdrLastFlush = now;
  const uint32_t took = millis() - t0;   // while this runs the touch panel is not read: a slow redraw eats a quick tap
  if (took >= 40) Serial.printf("CMDR draw view=%u n=%u %lu ms\n", (unsigned)cmdrView, (unsigned)gCmdr.n, (unsigned long)took);
}

// ---- entering and leaving ------------------------------------------------------
static void cmdrEnter() {
  gCmdr.inTracker = true;
  cmdrOpen = true;
  pet.tableHold = true;
  cmdrView = CMV_PIE;
  cmdrCardP = 0;
  cmdrDown = cmdrDragging = cmdrHeld = false;
  cmdrLastHash = 0;
  cmdrSetupOpen = false;
  lastInteract = millis();
  cmMapEnsure();
  cmdrFlush();
  cmdrSave(gCmdr);
}
// out of the tracker, back to its Settings page; `wipe` is RESET GAME
static void cmdrExit(bool wipe) {
  if (wipe) { gCmdr = CmdrGame(); cmdrUndoClear(); }
  else gCmdr.inTracker = false;
  cmdrOpen = false;
  pet.tableHold = false;
  cmdrDown = cmdrDragging = cmdrHeld = false;
  cmMapFree();
  cmCanvasFree();
  cmdrFlush();
  cmdrSave(gCmdr);
  cmdrSetupOpen = wipe;   // RESET GAME lands on the setup for the next one; LEAVE lands back on the pet
  cmdrSureUntil = 0;
  lastInteract = millis();
}
void cmdrBoot() {   // setup(): a game left open reopens
  cmdrLoad(gCmdr);
  if (gCmdr.n >= CMDR_MIN_PLAYERS) { cmdrSetN = gCmdr.n; cmdrSetLife = gCmdr.startLife; }
  if (gCmdr.active && gCmdr.inTracker && !pet.awaitingStarter()) {
    cmdrOpen = true;   // the table reopens, but the minutes the board was off wear the creature down as usual
  } else {
    gCmdr.inTracker = false;
  }
}
static uint32_t cmdrRnd() { return ((uint32_t)random(65536) << 16) | (uint32_t)random(65536); }
static void cmdrStartNew() {
  int16_t pool[8], filler[48], dex[CMDR_MAX_PLAYERS];
  uint8_t pn = 0, fn = 0;
  if (!pet.isEgg()) pool[pn++] = pet.speciesId;                       // the one out on the table...
  for (int i = 0; i < PARTY_SLOTS && pn < 8; i++) if (!party.slots[i].empty()) pool[pn++] = party.slots[i].dex;   // ...and the party
  for (int16_t d = 1; d <= DEX_COUNT && fn < 48; d++) if (pet.inDex(DEXV_CAUGHT, false, d)) filler[fn++] = d;
  cmdrDeal(dex, cmdrSetN, pool, pn, filler, fn, cmdrRnd);
  cmdrNew(gCmdr, cmdrSetN, cmdrSetLife, dex);
  cmdrEnter();
}

// ---- the finger ------------------------------------------------------------------
static void cmdrChanged(bool wasOut, uint8_t who) {
  cmdrSaveSoon();
  if (!wasOut && cmdrOut(gCmdr, who)) sfxPlay(SFX_DENY);
  else sfxPlay(SFX_TAP);
}
static void cmdrCardTap(int lx, int ly) {
  const uint8_t p = cmdrCardP;
  const bool was = cmdrOut(gCmdr, p);
  static const int8_t STEP[4] = { -5, -1, 1, 5 };
  for (int i = 0; i < 4; i++)
    if (cmIn(cmLifeBtn(i), lx, ly)) { if (cmdrLife(gCmdr, p, STEP[i])) cmdrChanged(was, p); else sfxPlay(SFX_DENY); return; }
  for (int i = 0; i < 2; i++)
    if (cmIn(cmPoisonBtn(i), lx, ly)) { if (cmdrPoison(gCmdr, p, i ? 1 : -1)) cmdrChanged(was, p); else sfxPlay(SFX_DENY); return; }
  const int cnt = gCmdr.n - 1;
  if (cmdrOppIdx >= cnt) cmdrOppIdx = 0;
  const bool minus = cmIn(cmOppMinus(), lx, ly), plus = cmIn(cmOppPlus(), lx, ly);
  if (minus || plus) {
    if (cmdrDamage(gCmdr, p, cmdrOpponent(gCmdr, p, cmdrOppIdx), plus ? 1 : -1)) cmdrChanged(was, p); else sfxPlay(SFX_DENY);
    return;
  }
  const bool prev = cmIn(cmOppPrev(), lx, ly), next = cmIn(cmOppNext(), lx, ly) || cmIn(cmOppCard(), lx, ly);
  if (prev || next) {
    if (cnt > 1) { cmdrOppIdx = (uint8_t)((cmdrOppIdx + (next ? 1 : cnt - 1)) % cnt); sfxPlay(SFX_TAP); }
    return;
  }
  if (cmIn(cmBackBtn(), lx, ly)) { cmdrView = CMV_PIE; sfxPlay(SFX_TAP); }
}
static void cmdrMenuTap(int lx, int ly) {
  if (cmIn(cmMenuRow(0), lx, ly)) { cmdrView = CMV_PIE; sfxPlay(SFX_TAP); }
  else if (cmIn(cmMenuRow(1), lx, ly)) {
    if (cmdrUndo(gCmdr)) { cmdrSaveSoon(); sfxPlay(SFX_TAP); cmdrView = CMV_PIE; } else sfxPlay(SFX_DENY);
  }
  else if (cmIn(cmMenuRow(2), lx, ly)) { cmdrView = CMV_RESET; sfxPlay(SFX_TAP); }
  else if (cmIn(cmMenuRow(3), lx, ly)) { cmdrView = CMV_LEAVE; sfxPlay(SFX_TAP); }
}
static void cmdrConfirmTap(int lx, int ly) {
  const bool reset = cmdrView == CMV_RESET;
  if (cmIn(cmConfirmBtn(0), lx, ly)) { sfxPlay(SFX_TAP); cmdrExit(reset); }
  else if (cmIn(cmConfirmBtn(1), lx, ly)) { cmdrView = CMV_MENU; sfxPlay(SFX_TAP); }
}

void cmdrTouch(bool pressed, int16_t x, int16_t y) {
  const uint32_t now = millis();
  if (pressed && !cmdrDown) {                       // down
    cmdrDown = true;
    cmdrX0 = cmdrXl = x; cmdrY0 = cmdrYl = y;
    cmdrT0 = now;
    cmdrDragging = cmdrHeld = cmdrMoved = false;
    cmdrDelta = 0;
    cmdrAngPrev = atan2f(y - 232.5f, x - 232.5f); cmdrAngAcc = 0;
    cmdrSwallow = dimStage > 0 || screenOff;        // the touch that wakes the glass is not a point of damage
    if (gStandbyOn) { gStandbyOn = false; lastRender = 0; }
    if (screenOff) pet.setScreenOff(false);
    screenOff = false;
    lastInteract = now;
    cmdrTarget = -1;
    if (cmdrView == CMV_PIE) {
      const int dx = x - CX, dy = y - CY;
      if (dx * dx + dy * dy <= CM_HUB_TOUCH * CM_HUB_TOUCH) cmdrTarget = CM_HUB;
      else if (dx * dx + dy * dy <= 233 * 233) cmdrTarget = cmdrWedgeAt(gCmdr.n, dx, dy);
    }
    return;
  }
  if (pressed) {                                    // moving or holding
    cmdrXl = x; cmdrYl = y;
    lastInteract = now;
    if (cmdrSwallow || cmdrView != CMV_PIE || cmdrTarget < 0 || cmdrTarget == CM_HUB || cmdrHeld) return;
    // the angle round the middle, accumulated: clockwise (the rim scroll's "forwards") is positive
    const float ang = atan2f(y - 232.5f, x - 232.5f);
    float da = ang - cmdrAngPrev;
    if (da > 3.14159265f) da -= 6.28318531f;
    else if (da < -3.14159265f) da += 6.28318531f;
    cmdrAngPrev = ang;
    cmdrAngAcc += da;
    const float proj = cmdrAngAcc * CM_DRAG_R;
    const float travel = hypotf((float)(x - cmdrX0), (float)(y - cmdrY0));
    if (!cmdrDragging) {
      // it takes real finger travel as well as arc: near the middle a twitch is a big angle
      const float r0x = cmdrX0 - 232.5f, r0y = cmdrY0 - 232.5f, rl = fmaxf(1.0f, hypotf(r0x, r0y));
      const float ddx = (float)(x - cmdrX0), ddy = (float)(y - cmdrY0);
      const float radial = (ddx * r0x + ddy * r0y) / rl, tang = (-ddx * r0y + ddy * r0x) / rl;   // along / across the line to the middle
      if (travel >= 12.0f && cmdrDragPoints((int)proj) != 0 && fabsf(tang) >= 0.7f * fabsf(radial)) cmdrDragging = true;
      else if (travel > 14.0f) cmdrMoved = true;   // wandered, and not round the rim: neither a tap nor a drag
    }
    if (cmdrDragging) {
      int d = cmdrDragPoints((int)proj);
      const int life = gCmdr.life[cmdrTarget];
      if (life + d > CMDR_LIFE_MAX) d = CMDR_LIFE_MAX - life;
      if (life + d < CMDR_LIFE_MIN) d = CMDR_LIFE_MIN - life;
      cmdrDelta = d;
    } else if (!cmdrMoved && now - cmdrT0 >= CM_HOLD_MS) {   // held still on a wedge: that player's card
      cmdrHeld = true;
      cmdrCardP = (uint8_t)cmdrTarget;
      cmdrOppIdx = 0;
      cmdrView = CMV_CARD;
      sfxPlay(SFX_TAP);
    }
    return;
  }
  if (!cmdrDown) return;                            // up
  cmdrDown = false;
  lastInteract = now;
  const bool wasDrag = cmdrDragging;
  cmdrDragging = false;
  if (cmdrSwallow) return;
  const uint32_t dt = now - cmdrT0;
  if (cmdrView == CMV_PIE) {
    if (cmdrHeld) return;
    if (cmdrTarget >= 0 && cmdrTarget != CM_HUB) {   // a quick flick along the seat's own axis: +-1
      float c, s;
      cmRot(cmdrSeatDeg(gCmdr.n, (uint8_t)cmdrTarget), &c, &s);
      const float fx = (float)(cmdrXl - cmdrX0), fy = (float)(cmdrYl - cmdrY0);
      const float away = fx * s - fy * c;           // toward the middle: "up" for that player
      const float side = fx * c + fy * s;
      if (dt <= CM_FLICK_MS && fabsf(away) >= CM_FLICK_MIN && fabsf(side) <= 0.6f * fabsf(away)) {
        const uint8_t who = (uint8_t)cmdrTarget;
        const bool was = cmdrOut(gCmdr, who);
        cmdrDelta = 0;
        if (cmdrLife(gCmdr, who, away > 0 ? 1 : -1)) cmdrChanged(was, who); else sfxPlay(SFX_DENY);
        return;
      }
    }
    if (wasDrag) {
      const uint8_t who = (uint8_t)cmdrTarget;
      const bool was = cmdrOut(gCmdr, who);
      if (cmdrDelta && cmdrLife(gCmdr, who, cmdrDelta)) cmdrChanged(was, who);
      cmdrDelta = 0;
      return;
    }
    if (cmdrMoved || dt >= CM_HOLD_MS || cmdrTarget < 0) return;
    if (cmdrTarget == CM_HUB) { cmdrView = CMV_MENU; sfxPlay(SFX_TAP); return; }
    const uint8_t who = (uint8_t)cmdrTarget;
    const bool was = cmdrOut(gCmdr, who);
    if (cmdrLife(gCmdr, who, -1)) cmdrChanged(was, who);
    return;
  }
  if (cmdrHeld) return;   // the press that opened this card: lifting the finger is not a tap on what is now under it
  // the upright screens: a tap, or down to go back one step
  const float deg = cmViewDeg();
  int l0x, l0y, l1x, l1y;
  cmLocal(cmdrX0, cmdrY0, deg, &l0x, &l0y);
  cmLocal(cmdrXl, cmdrYl, deg, &l1x, &l1y);
  const int dx = l1x - l0x, dy = l1y - l0y;
  if (dy > 80 && abs(dx) < 70 && dt < 800) {         // down, in the card's own frame: back
    cmdrView = cmdrView == CMV_CARD || cmdrView == CMV_MENU ? CMV_PIE : CMV_MENU;
    sfxPlay(SFX_TAP);
    return;
  }
  if (cmdrView == CMV_CARD && gCmdr.n > 2 && abs(dx) >= 60 && abs(dy) < 60 && dt < 800) {   // a swipe along the card pages the opponents
    const int cnt = gCmdr.n - 1;
    cmdrOppIdx = (uint8_t)((cmdrOppIdx + (dx < 0 ? 1 : cnt - 1)) % cnt);
    sfxPlay(SFX_TAP);
    return;
  }
  if (dt >= 1500 || abs(dx) >= 40 || abs(dy) >= 40) return;
  if (cmdrView == CMV_CARD) cmdrCardTap(l0x, l0y);
  else if (cmdrView == CMV_MENU) cmdrMenuTap(l0x, l0y);
  else cmdrConfirmTap(l0x, l0y);
}

// ---- SETUP: its own screen, from the main menu (the row beside SETTINGS) ------------------------
#define CM_Y_PLAYERS 92
#define CM_Y_LIFE 146
#define CM_Y_HINT 202
#define CM_Y_BTN1 236
#define CM_Y_BTN2 292
#define CM_Y_BACK 356
#define CM_STEP_W 54
static void cmStepper(int y, const char *label, const char *value) {
  int rx, rw;
  updRect(y, &rx, &rw);
  gfx->fillRoundRect(rx, y, rw, UI_TAP_MIN, 10, UI_WHITE);
  gfx->drawRoundRect(rx, y, rw, UI_TAP_MIN, 10, UI_INK);
  gfx->fillRoundRect(rx, y, CM_STEP_W, UI_TAP_MIN, 10, UI_TRACK);
  gfx->fillRoundRect(rx + rw - CM_STEP_W, y, CM_STEP_W, UI_TAP_MIN, 10, UI_TRACK);
  gfx->drawRoundRect(rx, y, CM_STEP_W, UI_TAP_MIN, 10, UI_INK);
  gfx->drawRoundRect(rx + rw - CM_STEP_W, y, CM_STEP_W, UI_TAP_MIN, 10, UI_INK);
  uiDrawTextCenter(rx + CM_STEP_W / 2, y, UI_TAP_MIN, CM_STEP_W, UIT_MID, UIT_SMALL, "-", UI_INK);
  uiDrawTextCenter(rx + rw - CM_STEP_W / 2, y, UI_TAP_MIN, CM_STEP_W, UIT_MID, UIT_SMALL, "+", UI_INK);
  char b[40];
  snprintf(b, sizeof(b), "%s  %s", label, value);
  uiDrawTextCenter(CX, y, UI_TAP_MIN, rw - 2 * CM_STEP_W - 12, UIT_SMALL, UIT_MICRO, b, UI_INK);
}
void renderCmdrSetup() {
  uiDrawTextCenter(CX, 24, 34, 300, UIT_MID, UIT_SMALL, T(S_CMDR), UI_INK);
  char v[12];
  snprintf(v, sizeof(v), "%u", (unsigned)cmdrSetN);
  cmStepper(CM_Y_PLAYERS, T(S_CMDR_PLAYERS), v);
  snprintf(v, sizeof(v), "%d", (int)cmdrSetLife);
  cmStepper(CM_Y_LIFE, T(S_CMDR_LIFE), v);
  uiDrawTextCenter(CX, CM_Y_HINT, 24, 340, UIT_TINY, UIT_MICRO, T(S_CMDR_HINT), UI_INK_SOFT);
  if (gCmdr.active) {
    updButton(CM_Y_BTN1, T(S_CMDR_RESUME), UI_ACCENT, UI_CREAM);
    const bool sure = cmdrSureUntil && (int32_t)(millis() - cmdrSureUntil) < 0;
    updButton(CM_Y_BTN2, T(sure ? S_CMDR_SURE : S_CMDR_NEW), sure ? UI_BAR_BAD : UI_TRACK, sure ? UI_WHITE : UI_INK);
  } else {
    updButton(CM_Y_BTN1, T(S_CMDR_START), UI_ACCENT, UI_CREAM);
  }
  updButton(CM_Y_BACK, T(S_BACK), UI_WHITE, UI_INK);
}
void cmdrSetupEnter() { cmdrSetupOpen = true; cmdrSureUntil = 0; }
void renderCmdrSetupScreen() {
  gfx->fillScreen(RGB565_BLACK);
  gfx->fillCircle(CX, CY, 231, UI_BG_DAY);
  renderCmdrSetup();
  gfx->flush();
}
void cmdrSetupTap(int16_t x, int16_t y) {
  int rx, rw;
  updRect(CM_Y_PLAYERS, &rx, &rw);
  const bool minus = x < rx + CM_STEP_W, plus = x > rx + rw - CM_STEP_W;
  if ((minus || plus) && updHit(CM_Y_PLAYERS, x, y)) {
    const int v = cmdrSetN + (plus ? 1 : -1);
    if (v >= CMDR_MIN_PLAYERS && v <= CMDR_MAX_PLAYERS) { cmdrSetN = (uint8_t)v; sfxPlay(SFX_TAP); } else sfxPlay(SFX_DENY);
    return;
  }
  if ((minus || plus) && updHit(CM_Y_LIFE, x, y)) {
    const int v = cmdrSetLife + (plus ? 10 : -10);
    if (v >= 10 && v <= 100) { cmdrSetLife = (int16_t)v; sfxPlay(SFX_TAP); } else sfxPlay(SFX_DENY);
    return;
  }
  if (updHit(CM_Y_BACK, x, y)) { sfxPlay(SFX_TAP); cmdrSetupOpen = false; return; }
  if (updHit(CM_Y_BTN1, x, y)) {
    sfxPlay(SFX_TAP);
    if (gCmdr.active) cmdrEnter(); else cmdrStartNew();
    return;
  }
  if (gCmdr.active && updHit(CM_Y_BTN2, x, y)) {
    if (cmdrSureUntil && (int32_t)(millis() - cmdrSureUntil) < 0) { cmdrSureUntil = 0; sfxPlay(SFX_TAP); cmdrStartNew(); }
    else { cmdrSureUntil = millis() + 4000; sfxPlay(SFX_TAP); }
  }
}

// What a test (and hit_test) may ask, instead of keeping a second copy of the layout.
// Every card control, in the order: -5 -1 +1 +5, poison - +, the commander row < - + >, then CLOSE.
int uiCmdrCardButtons() { return 11; }
void uiCmdrCardButton(int i, int *x, int *y, int *w, int *h) {
  CmR r;
  if (i < 4) r = cmLifeBtn(i);
  else if (i < 6) r = cmPoisonBtn(i - 4);
  else if (i == 6) r = cmOppPrev();
  else if (i == 7) r = cmOppMinus();
  else if (i == 8) r = cmOppPlus();
  else if (i == 9) r = cmOppNext();
  else r = cmBackBtn();
  if (x) *x = r.x;
  if (y) *y = r.y;
  if (w) *w = r.w;
  if (h) *h = r.h;
}
void renderClock() {
  if (faceEdit) { renderFacePicker(); gfx->flush(); return; }   // fork: full screen
  gfx->fillScreen(RGB565_BLACK);
  gfx->fillCircle(CX, CY, 231, UI_BG_DAY);
  if (clockPage == 0) renderClockOptions();
  else if (clockPage == 1) renderClockTime();
  else if (clockPage == 2) renderGameOptions();
  else if (clockPage == 3) renderThemePage();
  else if (clockPage == 4) renderClockFormat();
  else if (clockPage == 6) renderClockDate();
  else renderUpdates();

  // page indicator (and battery readout on Audio & Display) under the title
  {
    char sub[28];
    int pc = (clockPage == 0) ? batPercent() : -1;
    if (clockPage == 0 && pc >= 0)
      snprintf(sub, sizeof(sub), "%u/%u  %s %d%%", (unsigned)(clockPage + 1),
               (unsigned)CLOCK_PAGES, batCharging() ? "CHG" : "BAT", pc);
    else
      snprintf(sub, sizeof(sub), "%u/%u", (unsigned)(clockPage + 1),
               (unsigned)CLOCK_PAGES);
    gfx->setTextColor(UI_INK_SOFT);
    gfx->setTextSize(2);
    gfx->setCursor(CX - (int)strlen(sub) * 6, 60);
    gfx->print(sub);
  }

  // shared footer navigation bar: <  CLOSE  >
  for (int which = -1; which <= 1; which++) {
    int nx, ny, nw, nh;
    setNavRect(which, &nx, &ny, &nw, &nh);
    const bool live = (which == 0) || (which < 0 ? clockPage > 0 : clockPage + 1 < CLOCK_PAGES);
    gfx->fillRoundRect(nx, ny, nw, nh, 10, live ? UI_WHITE : UI_TRACK);
    gfx->drawRoundRect(nx, ny, nw, nh, 10, UI_INK);
    gfx->setTextColor(live ? UI_INK : 0x8410);
    if (which == 0) {
      const char *bl = T(S_CLOSE);
      gfx->setTextSize(2);
      gfx->setCursor(nx + (nw - (int)strlen(bl) * 12) / 2, ny + nh / 2 - 8);
      gfx->print(bl);
    } else {
      gfx->setTextSize(3);
      gfx->setCursor(nx + nw / 2 - 9, ny + nh / 2 - 11);
      gfx->print(which < 0 ? "<" : ">");
    }
  }

  // version del firmware (discreta, abajo del todo)
  char ver[20];
  snprintf(ver, sizeof(ver), "TamaPoke v%s", FW_VERSION);
  gfx->setTextColor(UI_INK_SOFT);
  gfx->setTextSize(1);
  gfx->setCursor(CX - (int)strlen(ver) * 3, 436);
  gfx->print(ver);
  // the arc scrollbar and the tile dots, so the other pages advertise themselves
  uiChrome();
  // Drawn LAST and over everything, because it is modal: while it is up nothing
  // else on the screen responds (clockTap checks it first).
  if (resetConfirm)
    drawConfirmPanel(T(S_RESET_Q), T(S_RESET_COST), nullptr, UI_BAR_BAD,
                     T(S_RESET), UI_BAR_BAD, UI_WHITE, T(S_NO), UI_ACCENT, UI_WHITE);
  gfx->flush();
}

void clockTap(int16_t x, int16_t y) {
  if (faceEdit) { facePickTap(x, y); return; }   // fork: the face picker is the whole screen
  // MODAL FIRST. The confirm covers the rows underneath it, and its NO button
  // sits over the reset row -- so with the rows tested first, declining the wipe
  // would re-open the very dialog it was declining.
  if (resetConfirm) {
    int c1t, c1b, c2t, c2b;
    uiConfirmRects(&c1t, &c1b, &c2t, &c2b);
    if (x >= CONFIRM_BTN_X && x <= CONFIRM_BTN_X + CONFIRM_BTN_W) {
      if (y >= c1t && y <= c1b) {            // yes, wipe it
        resetConfirm = false;
        // Record the intent, stop anything writing the old creature back, and
        // restart. The wipe itself happens at the top of the next boot, before
        // any of this is loaded again -- see save.h section RESET_NS.
        resetArm();
        if (!resetArmed()) {
          Serial.println("reset: intent could not be verified; save left intact");
          sfxPlay(SFX_DENY);
          return;
        }
        saveInhibited = true;
        Serial.println("reset: armed by the player; restarting");
        delay(100);
        ESP.restart();
        return;
      }
      if (y >= c2t && y <= c2b) {            // no
        resetConfirm = false;
        sfxPlay(SFX_TAP);
        return;
      }
    }
    return;      // anything else while it is up does nothing at all
  }

  for (int which = -1; which <= 1; which++) {
    int nx, ny, nw, nh;
    setNavRect(which, &nx, &ny, &nw, &nh);
    if (x >= nx && x <= nx + nw && y >= ny && y <= ny + nh) {
      if (which < 0) {
        if (clockPage > 0) { clockPage--; sfxPlay(SFX_TAP); }
        else sfxPlay(SFX_DENY);
      } else if (which > 0) {
        if (clockPage + 1 < CLOCK_PAGES) { clockPage++; sfxPlay(SFX_TAP); }
        else sfxPlay(SFX_DENY);
      } else {
        clockOpen = false;
        sfxPlay(SFX_TAP);
      }
      return;
    }
  }

  if (clockPage == 2) { gameOptionsTap(x, y); return; }
  if (clockPage == 3) { themeTap(x, y); return; }
  if (clockPage == 4) { clockFormatTap(x, y); return; }
  if (clockPage == 5) { updatesTap(x, y); return; }
  if (clockPage == 6) { clockDateTap(x, y); return; }
  if (clockPage == 0) {
    for (int i = 0; i < SET_ROWS; i++) {
      int rx, ry, rw, rh;
      setRowRect(i, &rx, &ry, &rw, &rh);
      if (x < rx || x > rx + rw || y < ry || y > ry + rh) continue;
      if (i == SET_SOUND) {
        audioSetEnabled(!audioEnabled());
        if (audioEnabled()) sfxPlay(SFX_TAP);    // confirma al encender
        return;
      }
      if (i == SET_VOL || i == SET_BRIGHT) {
        const bool minus = (x < rx + SET_STEP_W);
        const bool plus = (x > rx + rw - SET_STEP_W);
        if (!minus && !plus) {
          const int barX0 = rx + SET_STEP_W + 12;
          const int barW = rw - SET_STEP_W * 2 - 24;
          int rel = x - barX0;
          if (rel < 0) rel = 0;
          if (rel > barW) rel = barW;
          if (i == SET_VOL) {
            uint8_t v = (uint8_t)((rel * 10 + barW / 2) / barW);
            if (v > 10) v = 10;
            audioSetVolume(v);
            sfxPlay(SFX_TAP);
          } else {
            uint8_t lv = (uint8_t)(1 + (rel * (BRIGHT_LEVELS - 1) + barW / 2) / barW);
            if (lv > BRIGHT_LEVELS) lv = BRIGHT_LEVELS;
            brightSetLevel(lv);
            sfxPlay(SFX_TAP);
          }
          return;
        }
        if (i == SET_VOL) {
          uint8_t v = audioVolume();
          if (plus && v < 10) audioSetVolume(v + 1);
          else if (minus && v > 0) audioSetVolume(v - 1);
          sfxPlay(SFX_TAP);                      // so the new level is audible
        } else {
          // 1, not 0: see brightBase(). A settings screen that could reach a
          // black panel would leave no visible way back from it.
          if (plus) brightSetLevel(gBrightLevel + 1);
          else if (gBrightLevel > 1) brightSetLevel(gBrightLevel - 1);
          sfxPlay(SFX_TAP);
        }
        return;
      }
      if (i == SET_LANG) {
        setLang((Lang)((gLang + 1) % LANG_COUNT));
        sfxPlay(SFX_TAP);
        return;
      }
      if (i == SET_STEPS) {
        setStepCounter(!gStepCounterEnabled);
        sfxPlay(SFX_TAP);
        return;
      }
    }
    return;
  }

  if (y >= 184 && y <= 242) {  // fila de botones +/-
    if (x >= 104 && x < 162) clockH = (clockH + 23) % 24;
    else if (x >= 170 && x < 228) clockH = (clockH + 1) % 24;
    else if (x >= 252 && x < 310) clockM = (clockM + 59) % 60;
    else if (x >= 318 && x < 376) clockM = (clockM + 1) % 60;
    return;
  }
  if (y >= 310 && y <= 358 && x >= 133 && x <= 333) { applyClock(); return; }
  if (y >= FLIP_BTN_Y - 4 && y <= FLIP_BTN_Y + FLIP_BTN_S + 4 &&
      x >= FLIP_BTN_X - 4 && x <= FLIP_BTN_X + FLIP_BTN_S + 6) {
    flipToggle();
    sfxPlay(SFX_TAP);
    return;
  }
}

// The care streak: a flame and the day count, at the top just left of the
// battery. Fork: it used to sit at (26, 16), the square frame's corner, which
// is outside the round panel -- on the watch it was never seen. And since a
// care item's streak guard belongs to the streak (the player's, not the
// creature's), its shield is drawn here too, just right of the battery,
// rather than among the creature's effects. Tapping here opens the effects
// card (streakHit, drawCareBuffInfo).
#define STREAK_Y 14        // beside the battery (drawBattery: y 12..23); any higher and a 3-digit streak's flame tip leaves the round panel
#define STREAK_RIGHT 210   // the number ends here, clear of the battery (x 219)
#define STREAK_SHIELD_X 262
static void drawGuardShield(int x, int y, uint16_t edge) {   // a small shield, (x, y) its top centre
  const uint16_t c = C565(0x4c, 0x98, 0xe0);
  gfx->fillRoundRect(x - 7, y, 14, 9, 3, c);
  gfx->fillTriangle(x - 7, y + 6, x + 7, y + 6, x, y + 16, c);
  gfx->drawLine(x, y + 2, x, y + 12, edge);
}
void drawStreakBadge() {
  if (pet.streak < 1) return;
  char s[6];
  snprintf(s, sizeof(s), "%u", pet.streak);
  const int nx = STREAK_RIGHT - (int)strlen(s) * 12;
  const int x = nx - 21, y = STREAK_Y - 1;
  gfx->fillTriangle(x + 8, y, x + 1, y + 17, x + 15, y + 17, UI_BAR_BAD);
  gfx->fillTriangle(x + 8, y + 7, x + 4, y + 17, x + 12, y + 17, UI_BAR_WARN);
  gfx->setTextColor(inkColor());
  gfx->setTextSize(2);
  gfx->setCursor(nx, STREAK_Y + 1);
  gfx->print(s);
  if (pet.careFlags & CF_GUARD) drawGuardShield(STREAK_SHIELD_X, STREAK_Y - 1, UI_WHITE);
}
// The streak's tap area: the top strip, flame to shield, 44 px tall from the
// top of the panel.
bool streakHit(int x, int y) {
  return pet.streak >= 1 && y >= 0 && y <= 44 && x >= STREAK_RIGHT - 90 && x <= STREAK_SHIELD_X + 30;
}

// Fork: the row under the status line: the step pill and the care effects
// pill, side by side, centred as a pair; either one alone is centred.
#define STATUS_ROW_Y 110    // the row's top: clear of the status line (ends ~106)
#define STATUS_ROW_H 32
#define STEP_PILL_W 132
#define STATUS_ROW_GAP 10   // between the two; more than BUFF_HIT_PAD, so their taps never meet
#define BUFF_GAP 30
#define BUFF_PILL_PAD 22   // from the end badges' centres to the pill's ends
uint8_t careBuffCount();
static int buffPillW(uint8_t n) { return n ? (n - 1) * BUFF_GAP + BUFF_PILL_PAD * 2 : 0; }
static void statusRowLayout(int *stepX, int *buffX, int *buffW) {
  const uint8_t n = careBuffCount();
  const int bw = buffPillW(n), sw = gStepCounterEnabled ? STEP_PILL_W : 0;
  const int total = sw + bw + (sw && bw ? STATUS_ROW_GAP : 0);
  const int x0 = CX - total / 2;
  if (stepX) *stepX = x0;
  if (buffX) *buffX = x0 + sw + (sw && bw ? STATUS_ROW_GAP : 0);
  if (buffW) *buffW = bw;
}
void stepPillRect(int *x, int *y, int *w, int *h) {
  statusRowLayout(x, nullptr, nullptr);
  *y = STATUS_ROW_Y; *w = STEP_PILL_W; *h = STATUS_ROW_H;
}

// Compact daily step counter pill below statusMsg(). Hidden whenever the
// player turns the step counter off in Settings -> GAME. Fork: it shares its
// row with the care effects pill (statusRowLayout), side by side and centred
// together, so it is no longer always at the centre.
void drawStepPill() {
  if (!gStepCounterEnabled) return;
  int x, y, w, h;
  stepPillRect(&x, &y, &w, &h);
  const uint32_t steps = pet.stepsToday();
  const uint16_t ink = inkColor();
  gfx->fillRoundRect(x, y, w, h, 10, gNight ? C565(0x1c, 0x26, 0x44) : UI_WHITE);
  gfx->drawRoundRect(x, y, w, h, 10, ink);

  // Two small staggered footprints on the left of the pill
  for (int f = 0; f < 2; f++) {
    int fx = x + 10 + f * 6;
    int fy = y + (f ? 11 : 8);
    gfx->fillRoundRect(fx, fy, 4, 6, 1, ink);
    gfx->fillRect(fx + 1, fy + 7, 2, 2, ink);
  }

  char buf[8];
  snprintf(buf, sizeof(buf), "%lu", (unsigned long)steps);
  const int tw = (int)strlen(buf) * 12;
  const int areaX = x + 28, areaW = w - 36;
  gfx->setTextColor(ink);
  gfx->setTextSize(2);
  gfx->setCursor(areaX + (areaW - tw) / 2, y + 6);
  gfx->print(buf);

  const int barX = x + 10, barY = y + h - 5, barW = w - 20;
  gfx->fillRoundRect(barX, barY, barW, 3, 1, UI_TRACK);
  const uint32_t capped = steps > STEP_GOAL ? STEP_GOAL : steps;
  int fillW = (int)(capped * (uint32_t)barW / STEP_GOAL);
  if (fillW > 0)
    gfx->fillRoundRect(barX, barY, fillW, 3, 1, steps >= STEP_GOAL ? UI_BAR_WARN : UI_BAR_OK);
}

// banner temporal: medalla nueva o hito de racha
void drawCelebration() {
  const char *l1 = nullptr, *l2 = nullptr;
  char buf[28];
  if (pet.showMedal() && pet.newMedal) {   // fork: no medal named, no medal banner
    for (int i = 0; i < MED_COUNT; i++)
      if (pet.newMedal & (1 << i)) { l2 = medalName(i); break; }
    l1 = T(S_MEDAL_BANNER);
  } else if (pet.showMilestone()) {
    snprintf(buf, sizeof(buf), T(S_STREAK_DAYS_FMT), pet.streak);
    l1 = T(S_GREAT);
    l2 = buf;
  } else if (pet.showBellSaved()) {   // fork: the COMFORT BELL rang
    l1 = ITEM_TBL[IT_COMFORTBELL].name;
    l2 = T(S_BELL_SAVED);
  } else if (pet.showBellGot()) {   // fork: a 60-day streak's bell, in the bag
    l1 = ITEM_TBL[IT_COMFORTBELL].name;
    l2 = T(S_BELL_GOT);
  } else if (roomBannerUp()) {   // fork: furniture won
    l1 = T(S_ROOM_NEW);
    roomBannerText(buf, sizeof(buf));
    l2 = buf;
  }
  if (!l1 || !l2) return;
  gfx->fillRoundRect(73, 150, 320, 96, 16, UI_BAR_WARN);
  gfx->drawRoundRect(73, 150, 320, 96, 16, UI_INK);
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(3);
  gfx->setCursor(CX - strlen(l1) * 9, 176);
  gfx->print(l1);
  gfx->setTextSize(2);
  gfx->setCursor(CX - strlen(l2) * 6, 212);
  gfx->print(l2);
}

// medallas en la ficha: badge con etiqueta, color si conseguida
void drawMedalBadge(int x, int y, int i) {
  bool got = pet.hasMedal(1 << i);
  gfx->fillRoundRect(x, y, 100, 24, 6, got ? UI_BAR_OK : UI_TRACK);
  if (!got) gfx->drawRoundRect(x, y, 100, 24, 6, UI_TRACK);
  gfx->setTextColor(got ? UI_CREAM : 0x9492);
  gfx->setTextSize(2);
  gfx->setCursor(x + (100 - (int)strlen(medalLabel(i)) * 12) / 2, y + 5);
  gfx->print(medalLabel(i));
}

// pagina 0: perfil. Fork: a summary page. The nickname in the title pill
// (tap it to rename, as the line under the rows says), the species and its
// types under it, the creature in a window tinted by its first type, then
// labelled rows that say what each thing is: the care streak, the bond, the
// favourite food as the feed menu draws it, its nature and its age.
#define PF_WIN_Y 108
#define PF_WIN_H 98
#define PF_ROWS_Y 214
#define PF_ROW_H 22
#define PF_ROWS 6
#define PF_W 300

static void pfFlame(int x, int y) {   // a small flame, 14 x 18, top-left at x, y
  gfx->fillCircle(x + 7, y + 12, 6, UI_BAR_BAD);
  gfx->fillTriangle(x + 1, y + 12, x + 13, y + 12, x + 7, y, UI_BAR_BAD);
  gfx->fillCircle(x + 7, y + 13, 3, UI_BAR_WARN);
  gfx->fillTriangle(x + 4, y + 13, x + 10, y + 13, x + 7, y + 6, UI_BAR_WARN);
}
static void pfHeart(int x, int y, uint16_t c) {   // 14 x 12
  gfx->fillCircle(x + 3, y + 3, 3, c);
  gfx->fillCircle(x + 10, y + 3, 3, c);
  gfx->fillTriangle(x, y + 4, x + 13, y + 4, x + 7, y + 11, c);
}

void renderCardProfile() {
  const DexEntry &d = DEX_TBL[pet.speciesId];
  const char *nm = pet.nick[0] ? pet.nick : d.name;

  // the title pill: the name, a level chip, and a pencil (tap: rename)
  {
    const int x = CX - TITLE_PILL_W / 2;
    gfx->fillRoundRect(x, TITLE_PILL_Y, TITLE_PILL_W, TITLE_PILL_H, TITLE_PILL_H / 2, UI_WHITE);
    gfx->drawRoundRect(x, TITLE_PILL_Y, TITLE_PILL_W, TITLE_PILL_H, TITLE_PILL_H / 2, UI_INK);
    gfx->drawRoundRect(x + 1, TITLE_PILL_Y + 1, TITLE_PILL_W - 2, TITLE_PILL_H - 2, TITLE_PILL_H / 2 - 1, UI_INK);
    char lv[8];
    snprintf(lv, sizeof(lv), "Lv%u", (unsigned)pet.level());
    const int lw = uiTextWidth(UIT_TINY, lv) + 12;
    const int lx = x + TITLE_PILL_W - 22 - lw, ly = TITLE_PILL_Y + (TITLE_PILL_H - 22) / 2;
    gfx->fillRoundRect(lx, ly, lw, 22, 8, UI_INK);
    uiDrawTextCenter(lx + lw / 2, ly, 22, lw, UIT_TINY, UIT_MICRO, lv, UI_WHITE);
    char head[24];
    snprintf(head, sizeof(head), "%s%s", pet.shiny ? "*" : "", nm);
    // judged: the lens at the pill's left end, and the name moves over for it
    const int nx = pet.judged ? x + 50 : x + 18;
    if (pet.judged) drawItemIcon(IT_JUDGELENS, x + 32, TITLE_PILL_Y + TITLE_PILL_H / 2, 1);
    uiDrawTextCenter(nx + (lx - 8 - nx) / 2, TITLE_PILL_Y, TITLE_PILL_H, lx - 8 - nx,
                     UIT_MID, UIT_SMALL, head, pet.shiny ? UI_BAR_WARN : UI_INK);
  }

  // the species (when it has a nickname) and its types
  {
    const char *sp = pet.nick[0] ? d.name : "";
    const int spw = sp[0] ? uiTextWidth(UIT_TINY, sp) + 10 : 0;
    const int t1w = uiTextWidth(UIT_MICRO, typeName(d.type1)) + 12;
    const int t2w = d.type2 != T_NONE ? uiTextWidth(UIT_MICRO, typeName(d.type2)) + 12 : 0;
    const int total = spw + (t1w < 42 ? 42 : t1w) + (t2w ? (t2w < 42 ? 42 : t2w) + 6 : 0);
    int x = CX - total / 2;
    const int y = TITLE_PILL_Y + TITLE_PILL_H + 6;
    if (sp[0]) { uiDrawTextLeft(x, y - 1, 19, spw, UIT_TINY, UIT_MICRO, sp, UI_INK_SOFT); x += spw; }
    x += drawTypeChip(x, y, d.type1) + 6;
    if (d.type2 != T_NONE) drawTypeChip(x, y, d.type2);
  }

  // the creature, in a window tinted by its first type, on a little shadow
  {
    const int ww = 236, wx = CX - ww / 2;
    const uint16_t tint = lerp565(typeColor(d.type1), UI_WHITE, 4, 5);
    gfx->fillRoundRect(wx, PF_WIN_Y, ww, PF_WIN_H, 16, tint);
    gfx->drawRoundRect(wx, PF_WIN_Y, ww, PF_WIN_H, 16, UI_INK);
    const int gy = PF_WIN_Y + PF_WIN_H - 14;
    const uint16_t sh = lerp565(typeColor(d.type1), UI_INK, 1, 3);
    for (int k = -6; k <= 6; k++) {
      const int w = (int)(52 * sqrtf(1.0f - (k * k) / 49.0f));
      gfx->drawFastHLine(CX - w, gy + k / 2, 2 * w, lerp565(tint, sh, 1, 2));
    }
    if (pmd.loaded) drawPmdAct(PMD_IDLE, CX, gy + 2, millis(), true, false, 3);
  }

  // the rows: label on the left, what it is on the right
  const int rx = CX - PF_W / 2;
  gfx->fillRoundRect(rx, PF_ROWS_Y - 4, PF_W, PF_ROWS * PF_ROW_H + 8, 14, UI_WHITE);
  gfx->drawRoundRect(rx, PF_ROWS_Y - 4, PF_W, PF_ROWS * PF_ROW_H + 8, 14, UI_INK);
  static const StrId LABEL[PF_ROWS] = { S_PF_STREAK, S_VIN, S_PF_FOOD, S_PF_WEIGHT, S_PF_NATURE, S_PF_AGE };
  for (int r = 0; r < PF_ROWS; r++) {
    const int y = PF_ROWS_Y + r * PF_ROW_H;
    if (r) gfx->drawFastHLine(rx + 12, y, PF_W - 24, UI_TRACK);
    uiDrawTextLeft(rx + 14, y, PF_ROW_H, 120, UIT_TINY, UIT_MICRO, T(LABEL[r]), UI_INK_SOFT);
    const int vr = rx + PF_W - 14;   // values end here
    char v[32];
    switch (r) {
      case 0: {   // care streak: a flame, the days, and the best
        snprintf(v, sizeof(v), T(S_PF_DAYS_FMT), (unsigned)pet.streak);
        char bst[16];
        snprintf(bst, sizeof(bst), T(S_PF_BEST_FMT), (unsigned)pet.bestStreak);
        const int bw = uiTextWidth(UIT_MICRO, bst);
        uiDrawTextRight(vr, y, PF_ROW_H, 80, UIT_MICRO, UIT_MICRO, bst, UI_INK_SOFT);
        const int vw = uiTextWidth(UIT_SMALL, v);
        uiDrawTextRight(vr - bw - 8, y, PF_ROW_H, 100, UIT_SMALL, UIT_TINY, v, UI_INK);
        pfFlame(vr - bw - 8 - vw - 20, y + PF_ROW_H / 2 - 9);
        break;
      }
      case 1: {   // bond: a heart, a bar, the number
        const uint16_t pink = C565(0xd4, 0x52, 0x7e);
        snprintf(v, sizeof(v), "%u", (unsigned)pet.bond);
        uiDrawTextRight(vr, y, PF_ROW_H, 40, UIT_SMALL, UIT_TINY, v, UI_INK);
        const int bw = 96, bx = vr - 40 - bw;
        gfx->fillRoundRect(bx, y + PF_ROW_H / 2 - 4, bw, 8, 4, UI_TRACK);
        const int fw = bw * (pet.bond > 100 ? 100 : pet.bond) / 100;
        if (fw > 3) gfx->fillRoundRect(bx, y + PF_ROW_H / 2 - 4, fw, 8, 4, pink);
        pfHeart(bx - 20, y + PF_ROW_H / 2 - 5, pink);
        break;
      }
      case 2: {   // fork: its favourites: the care item by name, the berry beside it
        static const ItemKey CARE_KEY[CARE_COUNT] = { IT_SWEETAPPLE, IT_ORANBERRY, IT_LUMBERRY,
                                                      IT_SWEETHEART, IT_SOAP, IT_SPONGE };
        int left;
        if (!pet.careFavKnown) {
          left = vr - uiTextWidth(UIT_SMALL, "???");
          uiDrawTextRight(vr, y, PF_ROW_H, 150, UIT_SMALL, UIT_TINY, "???", UI_INK_SOFT);
        } else {
          const ItemKey k = CARE_KEY[pet.favCare()];
          int nw = uiTextWidth(UIT_SMALL, itemEntry(k).name);
          if (nw > 130) nw = 130;
          uiDrawTextRight(vr, y, PF_ROW_H, 130, UIT_SMALL, UIT_TINY, itemEntry(k).name, UI_INK);
          drawItemIcon(k, vr - nw - 16, y + PF_ROW_H / 2, 1);
          left = vr - nw - 30;
        }
        if (pet.berryKnown) {   // the favourite berry, as the feed menu draws it
          static const ItemKey FAV[3] = { IT_SWEETAPPLE, IT_ORANBERRY, IT_LUMBERRY };
          const ItemKey k = FAV[pet.lovesBerry(0) ? 0 : pet.lovesBerry(1) ? 1 : 2];
          gfx->drawFastVLine(left - 8, y + 4, PF_ROW_H - 8, UI_TRACK);
          drawItemIcon(k, left - 24, y + PF_ROW_H / 2, 1);
        }
        break;
      }
      case 3: {   // weight: treats add it, training burns it, over 50 it tires
        const uint16_t brown = 0xB3C8;
        snprintf(v, sizeof(v), "%u", (unsigned)pet.weight);
        uiDrawTextRight(vr, y, PF_ROW_H, 40, UIT_SMALL, UIT_TINY, v, UI_INK);
        const int bw = 96, bx = vr - 40 - bw;
        gfx->fillRoundRect(bx, y + PF_ROW_H / 2 - 4, bw, 8, 4, UI_TRACK);
        const int fw = bw * (pet.weight > 100 ? 100 : pet.weight) / 100;
        if (fw > 3) gfx->fillRoundRect(bx, y + PF_ROW_H / 2 - 4, fw, 8, 4, pet.weight > 50 ? UI_BAR_WARN : brown);
        break;
      }
      case 4: {   // its nature, in the species' colour, and what it reads from
        uiDrawTextRight(vr, y, PF_ROW_H, 170, UIT_SMALL, UIT_TINY, personalityName(), d.accent);
        int nw = uiTextWidth(UIT_SMALL, personalityName());
        if (nw > 170) nw = 170;
        uiDrawTextRight(vr - nw - 10, y, PF_ROW_H, 120, UIT_MICRO, UIT_MICRO, personalityHint(), UI_INK_SOFT);
        break;
      }
      default:    // REAL days, at any speed
        snprintf(v, sizeof(v), T(S_PF_DAYS_FMT), (unsigned)(pet.realAgeMin / 1440));
        uiDrawTextRight(vr, y, PF_ROW_H, 170, UIT_SMALL, UIT_TINY, v, UI_INK);
        break;
    }
  }
  // how to rename it
  uiDrawTextCenter(CX, PF_ROWS_Y + PF_ROWS * PF_ROW_H + 8, 20, 280, UIT_TINY, UIT_MICRO, T(S_RENAME_HINT), UI_INK_SOFT);
}

// pagina 1: combate (4 barras + boton de entrenar)
// Fork: the battle page, the way the games' summary draws it: the six stats a
// fight actually uses (special moves use SP. ATK against SP. DEF, physical ones
// ATTACK against DEFENCE) on a six-sided chart, HP at the top and round the
// way the games go, each corner labelled with its name and value. The shape is
// scaled to this creature's own best stat, so it shows what it is good at.
// Each stat is base + level + IV x level / 100 + training (HP: +10 in place of
// training; SP. ATK and SP. DEF use the ATTACK and DEFENCE IV and training).
//
// A judged creature (a JUDGE LENS was used on it) also gets the judge's read
// of its IVs over the same chart: its overall potential under the title, a
// rating word at every corner and a star on its best. There are four IVs, so
// SP. ATK reads the ATTACK one and SP. DEF the DEFENCE one; their words match.
#define BS_CY 244
#define BS_R 74
uint8_t judgeGrade(uint8_t iv) {
  return iv >= 31 ? 5 : iv >= 30 ? 4 : iv >= 26 ? 3 : iv >= 16 ? 2 : iv >= 1 ? 1 : 0;
}
static uint16_t judgeGradeColor(uint8_t g) {
  return g == 5 ? UI_BAR_WARN : g >= 3 ? UI_BAR_OK : g == 2 ? UI_INK : g == 1 ? UI_INK_SOFT : UI_BAR_BAD;
}
static void judgeStar(int cx, int cy, uint16_t c) {   // a small six-point star
  gfx->fillTriangle(cx, cy - 6, cx - 5, cy + 3, cx + 5, cy + 3, c);
  gfx->fillTriangle(cx, cy + 6, cx - 5, cy - 3, cx + 5, cy - 3, c);
}
void renderCardStats() {
  drawTitlePill(T(S_BATTLE));
  // judged: the lens in the title, at its left end
  if (pet.judged) drawItemIcon(IT_JUDGELENS, CX - TITLE_PILL_W / 2 + 34, TITLE_PILL_Y + TITLE_PILL_H / 2, 1);
  const DexEntry &de = DEX_TBL[pet.speciesId];

  // its level and types, under the pill
  {
    char lv[8];
    snprintf(lv, sizeof(lv), "Lv%u", (unsigned)pet.level());
    const int lw = uiTextWidth(UIT_MICRO, lv) + 14;
    int t1w = uiTextWidth(UIT_MICRO, typeName(de.type1)) + 12;
    if (t1w < 42) t1w = 42;
    int t2w = 0;
    if (de.type2 != T_NONE) { t2w = uiTextWidth(UIT_MICRO, typeName(de.type2)) + 12; if (t2w < 42) t2w = 42; }
    int x = CX - (lw + 6 + t1w + (t2w ? 6 + t2w : 0)) / 2;
    const int y = TITLE_PILL_Y + TITLE_PILL_H + 8;
    gfx->fillRoundRect(x, y, lw, 17, 5, UI_INK);
    uiDrawTextCenter(x + lw / 2, y, 17, lw - 4, UIT_MICRO, UIT_MICRO, lv, UI_WHITE);
    x += lw + 6;
    x += drawTypeChip(x, y, de.type1) + 6;
    if (de.type2 != T_NONE) drawTypeChip(x, y, de.type2);
  }

  // the six, in the games' order round the chart, and the IV each one reads
  // (0 ATK, 1 DEF, 2 SPE, 3 HP)
  static const StrId LABEL[6] = { S_BS_HP, S_BS_ATK, S_BS_DEF, S_BS_SPE, S_BS_SPD, S_BS_SPA };
  static const uint8_t IVOF[6] = { 3, 0, 1, 2, 1, 0 };
  const uint16_t v[6] = { pet.vitStat(), pet.atkStat(), pet.defStat(),
                          pet.speStat(), pet.spdStat(), pet.spaStat() };
  const uint8_t iv[4] = { pet.ivAtk, pet.ivDef, pet.ivSpe, pet.ivHp };
  const bool judged = pet.judged;

  // under the chips: the judge's overall read, or how to get it
  const int py = TITLE_PILL_Y + TITLE_PILL_H + 30;
  if (judged) {
    const uint16_t sum = (uint16_t)iv[0] + iv[1] + iv[2] + iv[3];   // 32..124; 78 is usual
    const uint8_t g = sum >= 104 ? 3 : sum >= 88 ? 2 : sum >= 72 ? 1 : 0;
    const char *lab = T(S_JDG_POTENTIAL), *word = T((StrId)(S_JDG_V0 + g));
    const int lw = uiTextWidth(UIT_MICRO, lab), vw = uiTextWidth(UIT_TINY, word);
    const int x = CX - (lw + 6 + vw) / 2;
    uiDrawTextLeft(x, py, 18, lw, UIT_MICRO, UIT_MICRO, lab, UI_INK_SOFT);
    uiDrawTextLeft(x + lw + 6, py, 18, vw, UIT_TINY, UIT_MICRO, word,
                   g == 3 ? UI_BAR_WARN : g == 2 ? UI_BAR_OK : UI_INK);
  } else {   // the hint, with the lens's picture so it is known when found
    const char *hint = T(S_JDG_HINT);
    int tw = uiTextWidth(UIT_MICRO, hint);
    if (tw > 270) tw = 270;
    const int x = CX - (24 + tw) / 2;
    drawItemIcon(IT_JUDGELENS, x + 10, py + 9, 1);
    uiDrawTextLeft(x + 24, py, 18, tw, UIT_MICRO, UIT_MICRO, hint, UI_INK_SOFT);
  }

  // the chart: rings, spokes, and the shape
  int vx[6], vy[6];
  for (int k = 0; k < 6; k++) {
    const float a = (-90.0f + 60.0f * k) * 3.14159265f / 180.0f;
    vx[k] = CX + (int)lroundf(cosf(a) * BS_R);
    vy[k] = BS_CY + (int)lroundf(sinf(a) * BS_R);
  }
  for (int ring = 1; ring <= 3; ring++)
    for (int k = 0; k < 6; k++) {
      const int n = (k + 1) % 6;
      gfx->drawLine(CX + (vx[k] - CX) * ring / 3, BS_CY + (vy[k] - BS_CY) * ring / 3,
                    CX + (vx[n] - CX) * ring / 3, BS_CY + (vy[n] - BS_CY) * ring / 3, UI_TRACK);
    }
  for (int k = 0; k < 6; k++) gfx->drawLine(CX, BS_CY, vx[k], vy[k], UI_TRACK);
  uint16_t top = 1;
  for (int k = 0; k < 6; k++) if (v[k] > top) top = v[k];
  int px[6], py6[6];
  for (int k = 0; k < 6; k++) {
    int f = (int)((uint32_t)v[k] * 100 / top);
    if (f < 12) f = 12;
    px[k] = CX + (vx[k] - CX) * f / 100;
    py6[k] = BS_CY + (vy[k] - BS_CY) * f / 100;
  }
  const uint16_t fill = lerp565(typeColor(de.type1), UI_WHITE, 1, 3);
  const uint16_t edge = lerp565(typeColor(de.type1), UI_INK, 1, 3);
  for (int k = 0; k < 6; k++) {
    const int n = (k + 1) % 6;
    gfx->fillTriangle(CX, BS_CY, px[k], py6[k], px[n], py6[n], fill);
  }
  for (int k = 0; k < 6; k++) {
    const int n = (k + 1) % 6;
    gfx->drawLine(px[k], py6[k], px[n], py6[n], edge);
    gfx->drawLine(px[k] + 1, py6[k], px[n] + 1, py6[n], edge);
  }
  for (int k = 0; k < 6; k++) gfx->fillCircle(px[k], py6[k], 3, edge);

  // the corners' labels: name and value, and for a judged one the IV's word
  uint8_t best = 0;
  for (uint8_t i = 1; i < 4; i++) if (iv[i] > iv[best]) best = i;
  char num[8];
  for (int k = 0; k < 6; k++) {
    snprintf(num, sizeof(num), "%u", v[k]);
    const char *name = T(LABEL[k]);
    const uint8_t g = judgeGrade(iv[IVOF[k]]);
    const char *word = T((StrId)(S_JDG_G0 + g));
    const bool star = judged && iv[IVOF[k]] == iv[best];
    if (k == 0 || k == 3) {
      // top and bottom: one line, "NAME value" and, judged, the word after it
      const int nw = uiTextWidth(UIT_MICRO, name), ww = uiTextWidth(UIT_SMALL, num);
      const int gw = judged ? uiTextWidth(UIT_MICRO, word) + 8 + (star ? 16 : 0) : 0;
      const int x = CX - (nw + 6 + ww + gw) / 2;
      const int ly = k == 0 ? vy[k] - 8 - 20 : vy[k] + 8;
      uiDrawTextLeft(x, ly, 20, nw, UIT_MICRO, UIT_MICRO, name, UI_INK_SOFT);
      uiDrawTextLeft(x + nw + 6, ly, 20, ww, UIT_SMALL, UIT_SMALL, num, UI_INK);
      if (judged) {
        const int wx = x + nw + 6 + ww + 8;
        uiDrawTextLeft(wx, ly + 1, 20, 140, UIT_MICRO, UIT_MICRO, word, judgeGradeColor(g));
        if (star) judgeStar(wx + uiTextWidth(UIT_MICRO, word) + 10, ly + 11, UI_BAR_WARN);
      }
    } else {
      // the sides: three lines, centred on the corner, away from the chart
      const bool right = k == 1 || k == 2;
      const int h = judged ? 52 : 36;
      const int y0 = vy[k] - h / 2;
      const int ax = right ? vx[k] + 12 : vx[k] - 12;
      if (right) {
        uiDrawTextLeft(ax, y0, 16, 120, UIT_MICRO, UIT_MICRO, name, UI_INK_SOFT);
        uiDrawTextLeft(ax, y0 + 16, 20, 120, UIT_SMALL, UIT_SMALL, num, UI_INK);
        if (judged) {
          uiDrawTextLeft(ax, y0 + 36, 16, 120, UIT_MICRO, UIT_MICRO, word, judgeGradeColor(g));
          if (star) judgeStar(ax + uiTextWidth(UIT_MICRO, word) + 10, y0 + 44, UI_BAR_WARN);
        }
      } else {
        uiDrawTextRight(ax, y0, 16, 120, UIT_MICRO, UIT_MICRO, name, UI_INK_SOFT);
        uiDrawTextRight(ax, y0 + 16, 20, 120, UIT_SMALL, UIT_SMALL, num, UI_INK);
        if (judged) {
          uiDrawTextRight(ax, y0 + 36, 16, 120, UIT_MICRO, UIT_MICRO, word, judgeGradeColor(g));
          if (star) judgeStar(ax - uiTextWidth(UIT_MICRO, word) - 10, y0 + 44, UI_BAR_WARN);
        }
      }
    }
  }
}

// Draws one move as a row: name, its type in the type's own colour, and either
// power or a STATUS marker. Shared by the moves page and the picker so a move
// looks the same wherever you meet it.
// A filled chip in the type's own colour, label in whichever of black/white
// reads on it. Returns its width so a caller can lay out beside it.
int drawTypeChip(int x, int y, uint8_t type) {
  const char *nm = typeName(type);
  int w = uiTextWidth(UIT_MICRO, nm) + 12;
  if (w < 42) w = 42;
  gfx->fillRoundRect(x, y, w, 17, 5, typeColor(type));
  uiDrawTextCenter(x + w / 2, y, 17, w - 6, UIT_MICRO, UIT_MICRO, nm,
                   typeColorIsLight(type) ? UI_INK : UI_WHITE);
  return w;
}

void drawMoveRow(int y, uint8_t mv, bool highlight, int16_t dex) {
  gfx->fillRoundRect(70, y, 326, 50, 12, highlight ? UI_BAR_WARN : UI_BG_DAY);
  gfx->drawRoundRect(70, y, 326, 50, 12, UI_INK);
  if (!mv) {
    uiDrawTextCenter(CX, y, 50, 300, UIT_SMALL, UIT_TINY, T(S_MOVE_EMPTY), UI_INK_SOFT);
    return;
  }
  const MoveEntry &m = MOVE_TBL[mv];
  const char *name = moveName(mv);
  uiDrawTextLeft(82, y + 5, 20, 296, UIT_SMALL, UIT_TINY, name, UI_INK);
  // There is no per-type palette (DexEntry.accent is per species), and inventing
  // one by hand would duplicate what gen_dex.py generates. Colouring same-type
  // moves in the species accent is more useful anyway: STAB is a 1.5x damage
  // bonus, so this marks the moves that actually hit hardest for this creature.
  // The chip carries the TYPE; STAB moved onto the power figure, where it
  // belongs -- STAB is a damage bonus, so saying it next to the damage reads
  // straight, and it leaves the type free to be its own colour.
  bool stab = hasStab(dex, m.type) && m.cat != MC_STATUS;
  int cw = drawTypeChip(82, y + 28, m.type);
  if (stab) {
    uiDrawTextLeft(82 + cw + 6, y + 28, 17, 60, UIT_MICRO, UIT_MICRO, "STAB", DEX_TBL[dex].accent);
  }
  char pw[16];
  if (m.cat == MC_STATUS) snprintf(pw, sizeof(pw), "%s", T(S_MOVE_STATUS));
  else snprintf(pw, sizeof(pw), T(S_MOVE_PWR), m.power);
  uiDrawTextRight(384, y + 28, 17, 120, UIT_MICRO, UIT_MICRO, pw,
                  stab ? DEX_TBL[dex].accent : UI_INK);
}

// card page 4: the four known moves. Tapping a slot opens the picker.
void renderCardMoves() {
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(3);
  gfx->setCursor(CX - strlen(T(S_MOVES)) * 9, 44);
  gfx->print(T(S_MOVES));
  for (int i = 0; i < MOVE_SLOTS; i++) drawMoveRow(MOVE_ROW_Y(i), pet.moves[i], false, pet.speciesId);
  gfx->setTextColor(UI_INK_SOFT);
  gfx->setTextSize(1);
  gfx->setCursor(CX - (int)strlen(T(S_MOVE_TAP)) * 3, 340);
  gfx->print(T(S_MOVE_TAP));
}

// Every move the species can learn by this level, so a slot can be swapped for
// anything legal -- not just the handful a level-up would have offered. That
// includes what its earlier forms learn, each behind THEIR level: evolving late
// skips the prompts for the levels already passed, and some later forms drop a
// move the earlier one had (Sirfetch'd and Air Slash). Either way it stays here.
uint8_t learnableFor(int16_t dex, uint8_t lvl, uint8_t *out, uint8_t max) {
  if (dex < 1 || dex > DEX_COUNT) return 0;
  int16_t line[1 + PRE_EVO_MAX];
  line[0] = dex;
  const uint8_t forms = 1 + preEvolutions(dex, line + 1, PRE_EVO_MAX);
  uint8_t w = 0;
  for (uint8_t f = 0; f < forms; f++) {
    const int16_t sp = line[f];
    const uint8_t n = learnCount(sp);
    for (uint8_t i = 0; i < n && w < max; i++) {
      // moveUnlockLevel(), NOT learnLevel(): a TM is stored as level 0 and would
      // otherwise clear this check at level 1. That is how a level 22 Charmeleon
      // came to be offered FIRE BLAST -- the same class of bug as the level 1
      // Squirtle with SURF, in the one path that fix did not reach.
      if (moveUnlockLevel(sp, i) > lvl) continue;
      uint8_t mv = learnMove(sp, i);
      if (!mv || mv >= MOVE_COUNT) continue;
      bool dup = false;
      for (uint8_t j = 0; j < w; j++)
        if (out[j] == mv) { dup = true; break; }
      if (!dup) out[w++] = mv;
    }
  }
  return w;
}

// The picker targets either the live pet or a banked member. A banked one keeps
// its frozen level, so it can only relearn what it could have known back then.
uint8_t learnableList(uint8_t *out, uint8_t max) {
  if (movePickParty) {
    const PartyMon &m = party.slots[movePickParty - 1];
    return learnableFor(m.dex, (uint8_t)m.level, out, max);
  }
  return pet.isEgg() ? 0 : learnableFor(pet.speciesId, pet.level(), out, max);
}

uint8_t *pickTargetMoves() {
  return movePickParty ? party.slots[movePickParty - 1].moves : pet.moves;
}
int16_t pickTargetDex() {
  return movePickParty ? party.slots[movePickParty - 1].dex : pet.speciesId;
}

void renderMovePick() {
  gfx->fillScreen(RGB565_BLACK);
  gfx->fillCircle(CX, CY, 231, UI_BG_DAY);
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(2);
  gfx->setCursor(CX - strlen(T(S_MOVE_PICK)) * 6, 40);
  gfx->print(T(S_MOVE_PICK));

  uint8_t all[MOVE_COUNT];
  uint8_t n = learnableList(all, sizeof(all));
  uint8_t pages = n ? (n + MOVE_PICK_PER_PAGE - 1) / MOVE_PICK_PER_PAGE : 1;
  if (movePickPage >= pages) movePickPage = 0;
  for (uint8_t i = 0; i < MOVE_PICK_PER_PAGE; i++) {
    uint8_t idx = movePickPage * MOVE_PICK_PER_PAGE + i;
    if (idx >= n) break;
    // the move already in this slot is highlighted, so replacing like for like
    // is obvious rather than a guess
    drawMoveRow(MOVE_PICK_Y(i), all[idx], all[idx] == pickTargetMoves()[movePickSlot], pickTargetDex());
  }
  gfx->setTextColor(UI_INK_SOFT);
  gfx->setTextSize(2);
  gfx->setCursor(CX - strlen(T(S_BACK)) * 6, 402);
  gfx->print(T(S_BACK));
  uiChrome();
  gfx->flush();
}

void renderEvoPick() {
  gfx->fillScreen(RGB565_BLACK);
  gfx->fillCircle(CX, CY, 231, UI_BG_DAY);
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(2);
  gfx->setCursor(CX - (int)strlen(T(S_EVO_PICK)) * 6, 48);
  gfx->print(T(S_EVO_PICK));

  int16_t options[EVO_BRANCH_MAX];
  uint8_t count = pet.evoOptions(pet.speciesId, options);
  uint8_t pages = count ? (count + EVO_PICK_PER_PAGE - 1) / EVO_PICK_PER_PAGE : 1;
  if (evoPickPage >= pages) evoPickPage = 0;
  for (uint8_t i = 0; i < EVO_PICK_PER_PAGE; i++) {
    uint8_t index = evoPickPage * EVO_PICK_PER_PAGE + i;
    if (index >= count) break;
    const DexEntry &entry = DEX_TBL[options[index]];
    int x, y, w, h;
    evoPickRowRect(i, &x, &y, &w, &h);
    gfx->fillRoundRect(x, y, w, h, 18, entry.accent);
    gfx->drawRoundRect(x, y, w, h, 18, UI_INK);
    const uint16_t color = entry.accent;
    const int luminance = ((color >> 11) & 31) * 24 +
                          ((color >> 5) & 63) * 24 + (color & 31) * 8;
    const uint16_t text = luminance > 1400 ? UI_INK : UI_WHITE;
    gfx->setTextColor(text);
    gfx->setTextSize(2);
    gfx->setCursor(CX - (int)strlen(entry.name) * 6, y + (h - 16) / 2);
    gfx->print(entry.name);
    if (!pet.isRegistered(options[index])) gfx->fillCircle(x + 22, y + h / 2, 6, text);
  }
  gfx->setTextColor(UI_INK_SOFT);
  gfx->setTextSize(2);
  gfx->setCursor(CX - (int)strlen(T(S_BACK)) * 6, 406);
  gfx->print(T(S_BACK));
  uiChrome();
  gfx->flush();
}

bool evoPickRowRect(uint8_t row, int *x, int *y, int *w, int *h) {
  if (row >= EVO_PICK_PER_PAGE) return false;
  const int rowY = EVO_PICK_Y(row);
  const int half = uiSafeHalfWidthFor(rowY, rowY + EVO_PICK_ROW_H) - 6;
  if (x) *x = CX - half;
  if (y) *y = rowY;
  if (w) *w = half * 2;
  if (h) *h = EVO_PICK_ROW_H;
  return true;
}

void evoPickTap(int16_t x, int16_t y) {
  int16_t options[EVO_BRANCH_MAX];
  uint8_t count = pet.evoOptions(pet.speciesId, options);
  for (uint8_t i = 0; i < EVO_PICK_PER_PAGE; i++) {
    uint8_t index = evoPickPage * EVO_PICK_PER_PAGE + i;
    if (index >= count) break;
    int rowX, rowY, rowW, rowH;
    evoPickRowRect(i, &rowX, &rowY, &rowW, &rowH);
    if (x < rowX || x > rowX + rowW || y < rowY || y > rowY + rowH) continue;
    const int16_t oldSpecies = pet.speciesId;
    if (pet.evolveTo(options[index])) {
      evoPickOpen = false;
      evoPmd.load(oldSpecies, pet.shiny);
      sfxPlay(SFX_TAP);
    } else {
      sfxPlay(SFX_DENY);
    }
    return;
  }
  evoPickOpen = false;
  sfxPlay(SFX_TAP);
}

// ---------- battle ----------

// Draws a battle backdrop scaled 2x. Emitted as runs of identical indices
// rather than a write per pixel: this is flat pixel art with long horizontal
// runs, and 240x112 at 2x would otherwise be 26,880 fillRect calls a frame.
// The round bezel crops the overhang physically, so nothing is clipped here.
static void drawBack(const BackScene &b, int y0) {
  const int SC = 2;
  int x0 = CX - (b.w * SC) / 2;
  for (int r = 0; r < b.h; r++) {
    const uint8_t *row = b.idx + (uint32_t)r * b.w;
    int c = 0;
    while (c < b.w) {
      uint8_t v = row[c];
      int run = 1;
      while (c + run < b.w && row[c + run] == v) run++;
      uint16_t col = b.pal[v];
      gfx->fillRect(x0 + c * SC, y0 + r * SC, run * SC, SC, col);
      c += run;
    }
  }
}

// Which scene: the FOE's biome, since a battle happens where it lives, and the
// same day/night split the main screen already uses.
static void drawBattleBack() {
  int16_t dex = btlFoe.dex;
  if (dex < 1 || dex > DEX_COUNT) { gfx->fillCircle(CX, CY, 231, UI_BG_DAY); return; }
  uint8_t bi = speciesBiome(dex);
  if (bi >= BACK_BIOMES) bi = (bi == BIOME_GRAVEYARD) ? BIOME_FOREST : BIOME_MEADOW;
  bool night = sceneHour() < 6 || sceneHour() >= 20;
  drawBack(BACKS[bi][night ? 1 : 0], 30);
}

// Streams a side's sprite if it is not already the one loaded. Called whenever
// a creature steps in, never per frame.
static void btlSyncSprite(uint8_t who, const Combatant &c) {
  int16_t key = c.dex * (c.shiny ? -1 : 1);
  if (btlPmdDex[who] == key && btlPmd[who].loaded) return;
  btlPmd[who].unload();
  btlPmdDex[who] = 0;
  if (c.dex < 1 || c.dex > DEX_COUNT) return;
  if (btlPmd[who].load(c.dex, c.shiny)) btlPmdDex[who] = key;   // NOT (uint8_t): Hoenn runs past 255
}

static void btlFreeSprites() {
  for (int i = 0; i < 2; i++) { btlPmd[i].unload(); btlPmdDex[i] = 0; }
}

static void btlSay(const char *fmt, ...) {
  if (btlMsgCount >= BTL_MSG_MAX) return;
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(btlMsg[btlMsgCount], sizeof(btlMsg[0]), fmt, ap);
  va_end(ap);
  btlMsgItem[btlMsgCount] = ITEM_NONE;
  btlMsgCount++;
}
// "Found X!" with X's picture beside it.
static void btlSayItem(ItemKey k) {
  if (btlMsgCount >= BTL_MSG_MAX) return;
  btlSay(T(S_FOUND_ITEM), itemEntry(k).name);
  btlMsgItem[btlMsgCount - 1] = k;
}

// Turns a TurnLog into narration. Everything here was already decided by the
// engine -- nothing is recomputed, so the text can never disagree with the maths.
// Picks the cue for an action from the TurnLog, so the sound can never
// disagree with what actually happened.
static void btlSfxFor(const TurnLog &lg) {
  if (lg.targetFainted) { sfxPlay(SFX_FAINT); return; }
  if (lg.inflicted) { sfxPlay(SFX_STATUS); return; }
  if (lg.damage && lg.effPct > 100) { sfxPlay(SFX_SUPER); return; }
  if (lg.damage) {
    sfxPlay(lg.move && MOVE_TBL[lg.move].cat == MC_SPEC ? SFX_BEAM : SFX_HIT);
    return;
  }
  if (lg.move && MOVE_TBL[lg.move].cat == MC_STATUS && !lg.missed) sfxPlay(SFX_STATUS);
}

// Fork: a held item that fired, on whoever holds it.
static void btlSayHeld(const Combatant &c, ItemKey k) {
  if (k == ITEM_NONE) return;
  const char *nm = itemEntry(k).name;
  if (k == IT_LUMBERRY) btlSay(T(S_BTL_ITEM_CURE), c.name, nm);
  else if (k == IT_FOCUSSASH) btlSay(T(S_BTL_ITEM_SASH), c.name, nm);
  else btlSay(T(S_BTL_ITEM_HP), c.name, nm);
}

static void btlNarrate(const Combatant &actor, const Combatant &target, const TurnLog &lg) {
  if (lg.skipped) return;
  btlSfxFor(lg);
  if (lg.hurtSelf) { btlSay(T(S_BTL_HURTSELF)); btlSayHeld(actor, lg.atkItem); return; }
  if (lg.charged) { btlSay(T(S_BTL_USED), actor.name, moveName(lg.move)); return; }
  if (lg.move) btlSay(T(S_BTL_USED), actor.name, moveName(lg.move));
  if (lg.missed) { btlSay(T(S_BTL_MISS), actor.name); return; }
  if (lg.immune) { btlSay(T(S_BTL_IMMUNE)); return; }
  if (lg.crit) btlSay(T(S_BTL_CRIT));
  if (lg.damage && lg.effPct > 100) btlSay(T(S_BTL_SUPER));
  else if (lg.damage && lg.effPct < 100) btlSay(T(S_BTL_WEAK));
  if (lg.inflicted) {
    static const StrId AIL_STR[] = { S_AIL_PARA, S_AIL_PARA, S_AIL_BURN, S_AIL_POISON,
                                     S_AIL_SLEEP, S_AIL_FREEZE, S_AIL_CONFUSE };
    if (lg.inflicted < 7) btlSay(T(S_BTL_STATUS), target.name, T(AIL_STR[lg.inflicted]));
  }
  btlSayHeld(target, lg.defItem);   // fork: a sash or a berry, after what set it off
  btlSayHeld(actor, lg.atkItem);
  if (lg.targetFainted) btlSay(T(S_BTL_FAINT), target.name);
}

// Builds one opponent through Pet, so it gets the same stat formula and the
// same learnset-driven moveset the player's creatures do.
static void foeFromSpecies(Combatant &c, int16_t dex, uint8_t lvl, uint8_t iv) {
  Pet foe;
  foe.dbgHatchAs(dex, false);
  foe.ivAtk = foe.ivDef = foe.ivSpe = foe.ivHp = iv;
  foe.ageMinutes = (uint32_t)(lvl ? lvl - 1 : 0) * MINUTES_PER_LEVEL;
  foe.relearnFromLevel();
  combatantFromPet(c, foe);
}

// Your side: the live pet first, then the banked party.
//
// Both ladders cap your LEVEL to the leader's best, so a gym is always fought
// on its own terms and grinding is never the answer -- the type chart, the
// movesets and the choices are. Hard additionally caps your team SIZE to the
// leader's, so Brock is two-on-two. The caps are applied while BUILDING the
// combatants, so nothing is ever written back to the stored creature, exactly
// like ailments.
static void buildSquad(uint8_t maxLvl, uint8_t maxCount, uint16_t mask, uint8_t exactLvl = 0) {
  btlSquadN = 0;
  btlSquadAt = 0;
  btlPetIn = false;
  if (maxCount > TRAINER_TEAM_MAX) maxCount = TRAINER_TEAM_MAX;
  if (!pet.isEgg() && btlSquadN < maxCount && (mask & 1)) {
    Combatant &c = btlSquad[btlSquadN++];
    if (exactLvl) {   // fork: the Tower fights everyone at one level, up or down
      PartyMon m = pet.toPartyMon();
      m.level = exactLvl;
      combatantFromParty(c, m);
    } else {
      combatantFromPet(c, pet, maxLvl);
    }
    c.holder = 0;         // fork: whose held item it is
    btlPetIn = true;      // the training reward goes to whoever fought for it
  }
  for (int i = 0; i < PARTY_SLOTS && btlSquadN < maxCount; i++) {
    if (party.slots[i].empty() || !(mask & (1 << (i + 1)))) continue;
    PartyMon m = party.slots[i];
    if (exactLvl) m.level = exactLvl;
    else if (maxLvl && m.level > maxLvl) m.level = maxLvl;
    Combatant &c = btlSquad[btlSquadN++];
    combatantFromParty(c, m);
    c.holder = (int8_t)(i + 1);
  }
  // fork: the weekly NO HELD ITEMS rule -- nothing is held, so nothing is spent
  if (btlItemsOff)
    for (uint8_t i = 0; i < btlSquadN; i++) btlSquad[i].held = ITEM_NONE;
  if (btlSquadN) btlYou = btlSquad[0];
}

// Fork: a trainer's whole team, built up front (vunguyen2712's "the battle owns
// its foe team"), with at most one held item on it: `heldItem` on member
// `heldSlot`, or none.
static void btlFoeTeam(const TrainerMon *team, uint8_t n, uint8_t iv, ItemKey heldItem, uint8_t heldSlot) {
  btlFoeSquadN = 0;
  btlFoeAt = 0;
  for (uint8_t k = 0; k < n && k < TRAINER_TEAM_MAX; k++) {
    Combatant &c = btlFoeSquad[btlFoeSquadN++];
    foeFromSpecies(c, (int16_t)team[k].dex, team[k].level, iv);
    c.holder = -1;
    c.held = ITEM_NONE;
  }
  if (btlItemsOff) heldItem = ITEM_NONE;
  if (heldItem != ITEM_NONE && btlFoeSquadN) btlFoeSquad[heldSlot % btlFoeSquadN].held = heldItem;
  if (btlFoeSquadN) btlFoe = btlFoeSquad[0];
}

// The random one-item rule for a trainer team (tower.h foeHeldChance): which
// member and what, or ITEM_NONE.
static ItemKey btlRollFoeHeld(const TrainerMon *team, uint8_t n, bool hard, uint8_t *slot) {
  uint8_t top = 0;
  for (uint8_t k = 0; k < n; k++) if (team[k].level > top) top = team[k].level;
  *slot = 0;
  if (!n || (uint8_t)random(100) >= foeHeldChance(top, hard)) return ITEM_NONE;
  *slot = (uint8_t)random(n);
  return foeHeldPick((uint16_t)random(65536));
}

// Everything a trainer fight resets once both teams are built.
static void btlOpenTeamFight() {
  btlWild = false;
  btlLink = false;
  btlMsgCount = 0;
  btlOver = false;
  btlWon = false;
  btlMenu = 0;
  btlWinUntil = 0;
  btlWinItem = ITEM_NONE;
  btlSwapWho = -1;
  btlFaintUntil[0] = btlFaintUntil[1] = 0;
  btlEnterUntil[0] = btlEnterUntil[1] = 0;
  btlHpShown[0] = btlYou.maxHp;
  btlHpShown[1] = btlFoe.maxHp;
  btlSyncSprite(0, btlYou);
  btlSyncSprite(1, btlFoe);
  audioMusic(MUS_BATTLE);
  audioCry(btlFoe.dex);
  btlLungeUntil[0] = btlLungeUntil[1] = 0;
  btlHitUntil[0] = btlHitUntil[1] = 0;
  battleOpen = true;
}

// How many you may bring: the leader's own count in hard mode, six otherwise.
// PICK_TRAINERS, not TRAINERS -- this answers for the fight being set up, so it
// must read the region the picker was opened for.
uint8_t squadCap(uint8_t idx, bool hard) {
  if (idx >= TRAINER_COUNT) return TRAINER_TEAM_MAX;   // PICK_LAN: uncapped six
  return hard ? PICK_TRAINERS[idx].count : TRAINER_TEAM_MAX;
}

// A fight against another device. The squads are already exchanged; the host
// owns resolution and the guest renders what it is sent.
void startLinkBattle() {
  if (!lan.mineN || !lan.theirsN) return;
  // Rebuilt from lan.mine, NOT from squadMask. What we fight with has to be
  // exactly what the peer was told we have -- rebuilding from the party would
  // silently diverge if anything changed between offering and starting.
  btlSquadN = 0;
  btlSquadAt = 0;
  for (uint8_t i = 0; i < lan.mineN && i < TRAINER_TEAM_MAX; i++)
    linkMonTo(btlSquad[btlSquadN++], lan.mine[i]);
  if (!btlSquadN) return;
  btlYou = btlSquad[0];
  btlLink = true;
  btlLinkHost = lan.isHost;
  btlWild = false;
  btlTrainer = -1;
  btlHard = false;
  btlSmart = false;
  btlItemsOff = false;
  btlFoeAt = 0;
  btlFoeSquadN = 0;
  for (uint8_t i = 0; i < lan.theirsN && i < TRAINER_TEAM_MAX; i++)
    linkMonTo(btlFoeSquad[btlFoeSquadN++], lan.theirs[i]);
  btlFoe = btlFoeSquad[0];
  btlMyAct = 0;
  btlMsgCount = 0;
  btlOver = false;
  btlWon = false;
  btlMenu = 0;
  btlWinUntil = 0;
  btlWinItem = ITEM_NONE;
  btlSwapWho = -1;
  btlFaintUntil[0] = btlFaintUntil[1] = 0;
  btlEnterUntil[0] = btlEnterUntil[1] = 0;
  btlHpShown[0] = btlYou.maxHp;
  btlHpShown[1] = btlFoe.maxHp;
  btlSyncSprite(0, btlYou);
  btlSyncSprite(1, btlFoe);
  audioMusic(MUS_BATTLE);
  battleOpen = true;
}

void startTrainerBattle(uint8_t idx, bool hard) {
  if (idx >= TRAINER_COUNT || pet.isEgg() || pet.ceremony != CER_NONE) return;
  uint8_t region = gymRegion % GYM_REGIONS;
  const Trainer &tr = TRAINER_SETS[region].list[idx];
  uint8_t top = 0;
  for (int k = 0; k < tr.count; k++)
    if (tr.team[k].level > top) top = tr.team[k].level;
  // BOTH ladders cap your level to the leader's best. Without it a L73 team
  // walks every trainer at 100% and the type chart never matters. Hard adds the
  // size cap on top, plus a smarter AI and better opposing IVs.
  btlItemsOff = false;
  buildSquad(top, hard ? tr.count : TRAINER_TEAM_MAX, squadMask);
  if (!btlSquadN) return;
  btlTrainer = (int8_t)idx;
  btlRegion = region;
  btlHard = hard;
  btlSmart = hard;
  btlKind = BK_GYM;
  snprintf(btlFoeName, sizeof(btlFoeName), "%s", tr.name);
  uint8_t slot;
  const ItemKey held = btlRollFoeHeld(tr.team, tr.count, hard, &slot);
  btlFoeTeam(tr.team, tr.count, hard ? HARD_IV : EASY_IV, held, slot);
  btlOpenTeamFight();
}

// Fork: the Tower, a rematch or the weekly challenge. `team` is the foe's,
// already adjusted; your side is the picker's squad, capped to `yourCap`
// (0 = uncapped) or set to `exactLvl`, at most `maxCount` of them.
bool startTeamFight(uint8_t kind, const char *foeName, const TrainerMon *team, uint8_t n,
                    uint8_t iv, bool smart, ItemKey held, uint8_t heldSlot,
                    uint8_t yourCap, uint8_t exactLvl, uint8_t maxCount, bool itemsOff) {
  if (!n || pet.isEgg() || pet.ceremony != CER_NONE) return false;
  btlItemsOff = itemsOff;
  buildSquad(yourCap, maxCount, squadMask, exactLvl);
  if (!btlSquadN) { btlItemsOff = false; return false; }
  btlTrainer = -1;
  btlRegion = gymRegion % GYM_REGIONS;
  btlHard = false;
  btlSmart = smart;
  btlKind = kind;
  snprintf(btlFoeName, sizeof(btlFoeName), "%s", foeName);
  btlFoeTeam(team, n, iv, held, heldSlot);
  btlOpenTeamFight();
  return true;
}

void startBattle(int16_t dex, uint8_t lvl) {
  if (pet.isEgg() || pet.ceremony != CER_NONE) return;
  if (dex < 1 || dex > DEX_COUNT) return;
  btlItemsOff = false;
  buildSquad(0, TRAINER_TEAM_MAX, 0xFFFF);
  if (!btlSquadN) return;
  btlTrainer = -1;
  btlFoeSquadN = 0;
  btlSmart = false;
  // The opponent is built through Pet so it gets the same stat formula and the
  // same learnset-driven moveset the player's creature does -- no special-cased
  // "enemy" maths that could quietly diverge.
  Pet foe;
  foe.dbgHatchAs(dex, false);
  foe.ivAtk = foe.ivDef = foe.ivSpe = foe.ivHp = 20;
  foe.ageMinutes = (uint32_t)(lvl ? lvl - 1 : 0) * MINUTES_PER_LEVEL;
  foe.relearnFromLevel();
  combatantFromPet(btlFoe, foe);
  btlWild = false;
  btlMsgCount = 0;
  btlOver = false;
  btlWon = false;
  btlMenu = 0;
  btlWinUntil = 0;
  btlWinItem = ITEM_NONE;
  btlSwapWho = -1;
  btlFaintUntil[0] = btlFaintUntil[1] = 0;
  btlEnterUntil[0] = btlEnterUntil[1] = 0;
  btlHpShown[0] = btlYou.maxHp;
  btlHpShown[1] = btlFoe.maxHp;
  btlSyncSprite(0, btlYou);
  btlSyncSprite(1, btlFoe);
  audioMusic(MUS_BATTLE);
  audioCry(btlFoe.dex);
  btlLungeUntil[0] = btlLungeUntil[1] = 0;
  btlHitUntil[0] = btlHitUntil[1] = 0;
  battleOpen = true;
}

// The guest's whole turn: copy in what the host resolved and play the same
// animations the host is playing. It runs no battle logic at all -- that is the
// entire point of one side being authoritative (see link.h).
static void btlApplyResult() {
  if (lan.resultN < sizeof(LinkResult)) { lan.resultNew = false; return; }
  LinkResult r;
  memcpy(&r, lan.result, sizeof(r));
  lan.resultNew = false;

  // The wire says "host"/"guest"; here we are always the guest, so their fields
  // are the foe's and ours are ours.
  if (r.guestIdx < btlSquadN && r.guestIdx != btlSquadAt) {
    btlSquad[btlSquadAt] = btlYou;
    btlSquadAt = r.guestIdx;
    btlYou = btlSquad[btlSquadAt];
    btlSyncSprite(0, btlYou);
    btlLungeUntil[0] = btlHitUntil[0] = btlFaintUntil[0] = 0;
    btlEnterUntil[0] = deadlineIn(BTL_ENTER_MS);
  }
  if (r.hostIdx != btlFoeAt && r.hostIdx < lan.theirsN) {
    btlFoeAt = r.hostIdx;
    linkMonTo(btlFoe, lan.theirs[btlFoeAt]);
    btlHpShown[1] = btlFoe.maxHp;
    btlSyncSprite(1, btlFoe);
    btlLungeUntil[1] = btlHitUntil[1] = btlFaintUntil[1] = 0;
    btlEnterUntil[1] = deadlineIn(BTL_ENTER_MS);
  }
  btlYou.hp = r.guestHp > btlYou.maxHp ? btlYou.maxHp : r.guestHp;
  btlFoe.hp = r.hostHp > btlFoe.maxHp ? btlFoe.maxHp : r.hostHp;
  btlYou.ailment = r.guestAil;
  btlFoe.ailment = r.hostAil;

  btlMsgCount = 0;
  if (r.hostMove) btlSay(T(S_BTL_USED), btlFoe.name, moveName(r.hostMove));
  if (r.guestMove) btlSay(T(S_BTL_USED), btlYou.name, moveName(r.guestMove));
  if (r.guestDmg) { btlHitUntil[0] = deadlineIn(BTL_HIT_MS); sfxPlay(SFX_HIT); }
  if (r.hostDmg) { btlHitUntil[1] = deadlineIn(BTL_HIT_MS); sfxPlay(SFX_HIT); }
  if (btlYou.fainted()) {
    btlFaintUntil[0] = deadlineIn(BTL_FAINT_MS);
    btlSay(T(S_BTL_FAINT), btlYou.name);
  }
  if (btlFoe.fainted()) {
    btlFaintUntil[1] = deadlineIn(BTL_FAINT_MS);
    btlSay(T(S_BTL_FAINT), btlFoe.name);
  }
}

// Radio packets land on another task, so the guest picks them up here, once a
// frame, rather than rendering from inside an interrupt.
static void btlLinkPoll() {
  if (!btlLink) return;

  // A peer that stopped answering. Ending the fight is the only honest thing to
  // do -- there is no result coming, and pretending otherwise is the hang this
  // whole layer exists to remove.
  if (!lan.live() && !btlOver) {
    btlOver = true;
    btlWon = false;
    audioMusic(MUS_NONE);
    btlMsgCount = 0;
    btlSay("%s", T(S_LAN_GONE));
    return;
  }

  if (btlLinkHost) {
    // Our own action was latched when it was tapped; theirs arrives whenever
    // the radio manages it. Whichever is second sets the turn going.
    if (btlMyAct && lan.hasPeerAct() && !btlOver && !btlMsgCount &&
        btlSwapWho < 0) {
      uint8_t act = btlMyAct;
      btlMyAct = 0;
      if (LINK_ACT_IS_SWITCH(act)) btlSwitchTo(LINK_ACT_SLOT(act));
      else btlResolve(btlYou.moves[LINK_ACT_SLOT(act) % MOVE_SLOTS]);
    }
    return;
  }

  if (lan.resultNew) btlApplyResult();
  if (lan.state == LINK_DONE && !btlOver) {
    btlOver = true;
    btlWon = lan.youWon;
    audioMusic(btlWon ? MUS_VICTORY : MUS_NONE);
    if (btlWon) sfxPlay(SFX_VICTORY);
    btlSay("%s", btlWon ? T(S_BTL_WIN) : T(S_BTL_LOSE));
  }
}

// Packs the outcome for the guest. Only the host ever calls this.
static void btlShipResult(uint8_t yourMove, uint8_t theirMove,
                          uint16_t hp0You, uint16_t hp0Foe) {
  LinkResult r = {};
  r.hostHp = btlYou.hp;   r.guestHp = btlFoe.hp;
  r.hostAil = btlYou.ailment; r.guestAil = btlFoe.ailment;
  r.hostMove = yourMove;  r.guestMove = theirMove;
  r.hostDmg = (hp0You > btlYou.hp) ? hp0You - btlYou.hp : 0;
  r.guestDmg = (hp0Foe > btlFoe.hp) ? hp0Foe - btlFoe.hp : 0;
  r.hostIdx = btlSquadAt; r.guestIdx = btlFoeAt;
  if (btlYou.fainted() || btlFoe.fainted()) r.flags |= 0x04;
  lan.sendResult((const uint8_t *)&r, (uint8_t)sizeof(r));
}

// ---------- wild battle actions ----------

// What beating a wild creature is worth. Each draw EXCLUDES every earlier one,
// so a settlement can never list the same item twice -- which would read as a
// bug rather than as luck, the same reasoning that stops rewardTraining()
// picking a stat with no headroom.
// Fork: what an Explore result did to the pet, as the last line of narration.
// Called with the deciding pair still on the field: btlYou landed the KO, was
// out for the catch, or went down last; btlFoe is the wild one. The pet's own
// share is exploreCredit(): full for a win only if btlYou IS the pet, full for
// a loss only if the pet itself was knocked out at some point (switched out
// and never down, it is half); and scaled by how far apart the levels are.
static void exploreOutcome(bool won) {
  uint8_t dj = 0, db = 0;
  // the pet always goes first, as squad slot 0; btlSquad[0] holds its state
  // once it has been switched out, btlYou while it is on the field
  const bool petActive = btlPetIn && btlSquadAt == 0;
  const Combatant &petC = petActive ? btlYou : btlSquad[0];
  const bool petDown = btlPetIn && petC.fainted();
  // the level gap is measured from whoever it happened to: the winner, or for a
  // loss the pet when it was the one knocked out
  const uint8_t yourLv = (!won && petDown) ? petC.level : btlYou.level;
  pet.exploreResult(won, exploreCredit(won, won ? petActive : petDown, yourLv, btlFoe.level),
                    &dj, &db);
  if (!dj && !db) return;
  const char *nm = pet.nick[0] ? pet.nick : DEX_TBL[pet.speciesId].name;
  char d[24];
  if (db) snprintf(d, sizeof(d), T(won ? S_EXP_UP2_FMT : S_EXP_DOWN2_FMT), dj, db);
  else snprintf(d, sizeof(d), T(won ? S_EXP_UP1_FMT : S_EXP_DOWN1_FMT), dj);
  btlSay(T(won ? S_EXP_WIN_FMT : S_EXP_LOSE_FMT), nm);
  btlSay("%s", d);
}

static void wildGrantDrops() {
  wildDropN = 0;
  uint8_t n = wildDropCount(btlHard, (uint8_t)random(100));
  for (uint8_t i = 0; i < n && i < 4; i++) {
    ItemKey k = bag.grantWeightedDrop((uint32_t)random(0x7fffffff), wildDrops, wildDropN);
    if (!k) break;
    wildDrops[wildDropN++] = k;
    btlSayItem(k);
  }
}

// Where a caught creature goes. It reuses the SAME slot-finding path a farewell
// uses -- party, then box, then ask -- rather than growing a second copy of it.
// CLAUDE.md's most repeated bug is a rule enforced in one path but not its
// twin, and "which slot does a creature take" is exactly that shape.
static bool wildStoreCaught() {
  PartyMon m = wildToPartyMon();
  // NOT registered as raised here: switchTo() does that when the creature
  // actually becomes active. Once durable storage succeeds, noteCaught() records
  // it in the CAUGHT Pokedex (and CAUGHT SHINY if shiny).
  if (!party.writable()) return false;
  bool stored = false;
  if (party.firstFree() >= 0) stored = party.add(m);
  else if (party.boxFirstFree() >= 0) stored = party.boxAdd(m);
  else {
    // Both full: hand it to the chooser the endings already own.
    if (pet.endedKind != CER_NONE) return false;
    const uint32_t gen = pet.petGeneration();
    pet.setEnded(m, CER_RELEASE);
    if (pet.petGeneration() == gen) {
      pet.endedMon = PartyMon();
      pet.endedKind = CER_NONE;
      return false;
    }
    stored = true;
  }
  if (!stored) return false;
  pet.noteCaught(m.dex, m.shiny != 0);
  pet.saveNow();
  return true;
}

// Throwing a ball. Spends the turn either way: a free capture attempt every
// round would make weakening the target pointless.
static void btlThrowBall(ItemKey k) {
  if (!party.writable() || pet.endedKind != CER_NONE) {
    sfxPlay(SFX_DENY);
    return;
  }
  if (!bag.consume(k)) { sfxPlay(SFX_DENY); return; }
  btlMenu = 0;
  btlSay(T(S_THREW), itemEntry(k).name);
  uint8_t chance = wildCaptureChance(DEX_TBL[btlFoe.dex].rarity, btlFoe.hp,
                                     btlFoe.maxHp, btlFoe.ailment != AIL_NONE,
                                     itemEntry(k).param);
  if (random(100) < chance) {
    if (!wildStoreCaught()) {
      Serial.println("save: capture storage failed; encounter retained");
      sfxPlay(SFX_DENY);
      btlSay("%s", T(S_ITEM_NOUSE));
      return;
    }
    wildCaught = true;
    btlOver = true;
    btlWon = true;
    audioMusic(MUS_VICTORY);
    sfxPlay(SFX_VICTORY);
    btlSay(T(S_CAUGHT), btlFoe.name);
    wildGrantDrops();
    exploreOutcome(true);
    return;
  }
  sfxPlay(SFX_DENY);
  btlSay("%s", T(S_BROKE_FREE));
  btlResolve(0);   // move 0 = no attack, so only the foe acts
}

// A potion or a full heal, on whichever creature is out. It works on the
// Combatant, so like every ailment it is battle-only and is never written back.
static void btlUseItem(ItemKey k) {
  const ItemEntry &e = itemEntry(k);
  bool useful = (e.category == IC_HEAL) ? btlYou.hp < btlYou.maxHp
              : (e.category == IC_CURE) ? btlYou.ailment != AIL_NONE
              : false;
  if (!useful) { sfxPlay(SFX_DENY); btlSay("%s", T(S_ITEM_NOUSE)); btlMenu = 0; return; }
  if (!bag.consume(k)) { sfxPlay(SFX_DENY); return; }
  if (e.category == IC_HEAL) {
    uint32_t hp = (uint32_t)btlYou.hp + (uint16_t)e.param;
    btlYou.hp = hp > btlYou.maxHp ? btlYou.maxHp : (uint16_t)hp;
  } else {
    btlYou.ailment = AIL_NONE;
    btlYou.ailTurns = 0;
    btlYou.confuseTurns = 0;
  }
  btlMenu = 0;
  sfxPlay(SFX_TAP);
  btlSay(T(S_ITEM_USED), e.name);
  btlResolve(0);   // using an item costs the turn, as it does in the real games
}

// Fork: a Tower floor, a rematch or the weekly challenge (not a gym, the wild
// or a link fight).
bool btlTeamFight() { return !btlWild && !btlLink && btlTrainer < 0 && btlFoeSquadN > 0; }
// The battle bag: dead in a link fight (an item the peer was never told about
// would desync the two devices), and in the Tower and the weekly challenge,
// whose whole point is the team you brought.
bool btlBagAllowed() {
  if (btlLink) return false;
  return !(btlTeamFight() && (btlKind == BK_TOWER || btlKind == BK_CHAL));
}

// Fork: the next foe still standing after the one out, or btlFoeSquadN.
static uint8_t btlFoeNextStanding() {
  uint8_t nxt = btlFoeAt;
  while (++nxt < btlFoeSquadN && btlFoeSquad[nxt].fainted()) {}
  return nxt;
}

// Fork: a held berry or sash that fired is gone from the stored creature too,
// the moment it fires (vunguyen2712's rule). LEFTOVERS and the QUICK CLAW are
// never spent. Foes and link fights have no store (holder -1).
// The item `k` is gone from the creature this fighter was built from.
static void btlTakeHeldFromStore(const Combatant &c, ItemKey k) {
  if (c.holder == 0) {
    if (pet.held == k) { pet.held = ITEM_NONE; pet.saveNow(); }
  } else if (c.holder - 1 < PARTY_SLOTS && party.slots[c.holder - 1].held() == k) {
    PartyMon m = party.slots[c.holder - 1];
    m.setHeld(ITEM_NONE);
    party.replaceAt((uint8_t)(c.holder - 1), m);
  }
}
static void btlSpendHeld(Combatant &c) {
  if (!c.itemUsed || c.holder < 0 || !heldConsumable(c.held)) return;
  const ItemKey k = c.held;
  c.held = ITEM_NONE;   // spent, and synced only once
  btlTakeHeldFromStore(c, k);
}
// fork: a LEFTOVERS that healed, or a QUICK CLAW that jumped the order, may break (items.h,
// HELD_*_BREAK_PCT). It is gone from the creature for good, like a spent berry. `used` says it
// did something this turn. Returns true if it broke. Foes and link fights have no store.
static bool btlWearHeld(Combatant &c, bool used) {
  if (!used || c.holder < 0 || !heldCanBreak(c.held)) return false;
  const int pct = c.held == IT_LEFTOVERS ? HELD_LEFTOVERS_BREAK_PCT : HELD_CLAW_BREAK_PCT;
  if ((int)random(100) >= pct) return false;
  const ItemKey k = c.held;
  btlSay(T(S_BTL_ITEM_BREAK), c.name, itemEntry(k).name);
  c.held = ITEM_NONE;
  btlTakeHeldFromStore(c, k);
  return true;
}
// For the tests: one roll on a fighter built from `holder` holding `item`; says whether it broke
// and what the fighter holds afterwards.
bool btlWearHeldTest(int8_t holder, uint8_t item, bool used, uint8_t *heldAfter) {
  Combatant c;
  c.holder = holder;
  c.held = (ItemKey)item;
  const bool broke = btlWearHeld(c, used);
  *heldAfter = (uint8_t)c.held;
  return broke;
}

uint8_t btlTeamIdx = 0;   // fork: a rematch's trainer index (the ladder's region is btlRegion)

// Fork: "Got 3x ULTRA BALL" lines for what a fight paid into the bag.
static void btlSayReward(const TowerReward &r) {
  for (uint8_t i = 0; i < r.n; i++) {
    if (btlMsgCount >= BTL_MSG_MAX) return;
    btlSay(T(S_GOT_QTY_FMT), r.qty[i], itemEntry(r.item[i]).name);
    btlMsgItem[btlMsgCount - 1] = r.item[i];
  }
}

// Fork: how a Tower floor, a rematch or the weekly challenge ends. No badge
// and no win screen: what it paid is narrated, like a wild win's drops.
static void btlSettleTeamFight(bool won) {
  audioMusic(won ? MUS_VICTORY : MUS_NONE);
  if (won) sfxPlay(SFX_VICTORY);
  btlSay("%s", T(won ? S_BTL_WIN : S_BTL_LOSE));
  TowerReward r;
  r.n = 0;
  if (btlKind == BK_TOWER) {
    if (won) {
      uint8_t stone = 0;
      const uint16_t st = towerWin(&r, &stone);
      btlSay(T(S_TW_STREAK_FMT), (unsigned)st);
      if (stone) {
        btlSay(T(S_TW_STONE_FMT), stoneName(stone - 1));
        sfxPlay(SFX_MEDAL);
      }
    } else {
      btlSay(T(S_TW_ENDED_FMT), (unsigned)towerStreak());
      towerLoss();
    }
  } else if (btlKind == BK_REMATCH) {
    if (won) {
      rematchWin(btlRegion, btlTeamIdx, &r);
      // and the gym's own training reward, to the live pet if it fought
      if (btlPetIn) {
        const uint8_t amt = (uint8_t)(6 + random(5) + btlTeamIdx / 3);
        btlTrainGain = pet.rewardTraining(amt, btlTrainWhich);
        if (btlTrainGain) {
          static const StrId NAMES[3] = { S_TR_ATK, S_TR_DEF, S_TR_SPE };
          btlSay(T(S_WIN_TRAIN_FMT), T(NAMES[btlTrainWhich % 3]), btlTrainGain);
        }
      }
    }
  } else if (btlKind == BK_CHAL) {
    if (won && challengeWin()) {
      r.item[0] = IT_ULTRABALL; r.qty[0] = CHAL_BALLS;
      r.item[1] = challengeRewardHeld(challengeCurrent().week); r.qty[1] = 1;
      r.n = 2;
      btlSay("%s", T(S_CH_CLEARED));
    } else if (won) {
      btlSay("%s", T(S_CH_PAID));
    }
  }
  btlSayReward(r);
}

// One exchange: both sides act in speed order, then burn/poison chip.
static void btlResolve(uint8_t yourMove) {
  TurnLog lg;
  // Against another device the opponent's move comes off the wire, never from
  // the AI -- and the host is the only side that runs this at all.
  uint8_t foeMove;
  bool foeSwitched = false;
  if (btlLink) {
    // Off the wire, never from the AI. A switch is carried in the same message
    // as a move, and like our own switch it costs the turn: they change, we act.
    uint8_t act = lan.pendingAct;
    if (LINK_ACT_IS_SWITCH(act)) {
      uint8_t to = LINK_ACT_SLOT(act);
      if (to < btlFoeSquadN && to != btlFoeAt && !btlFoeSquad[to].fainted()) {
        btlFoeSquad[btlFoeAt] = btlFoe;     // remember how battered it was
        btlFoeAt = to;
        btlFoe = btlFoeSquad[to];
        btlHpShown[1] = btlFoe.hp;
        btlSyncSprite(1, btlFoe);
        btlLungeUntil[1] = btlHitUntil[1] = btlFaintUntil[1] = 0;
        btlEnterUntil[1] = deadlineIn(BTL_ENTER_MS);
        btlSay(T(S_BTL_SENDS), lan.peerName, btlFoe.name);
        foeSwitched = true;
      }
      foeMove = 0;
    } else {
      foeMove = btlFoe.moves[LINK_ACT_SLOT(act) % MOVE_SLOTS];
    }
    lan.pendingAct = 0;
  } else {
    foeMove = aiChooseMove(btlFoe, btlYou, btlHard || btlSmart);
    // A wild creature can leave. It spends its ACTION doing so rather than
    // fleeing and attacking in the same turn, so the fight simply ends -- with
    // no drops, which is what makes weakening it worth doing before it goes.
    if (btlWild && random(100) < wildFoeEscapeChance(btlFoe.hp, btlFoe.maxHp)) {
      btlOver = true;
      btlWon = false;
      audioMusic(MUS_NONE);
      btlSay(T(S_WILD_FLED), btlFoe.name);
      return;
    }
  }
  (void)foeSwitched;

  uint8_t claw = 0;
  bool youFirst = battleMovesFirst(btlYou, yourMove, btlFoe, foeMove, &claw);
  // fork: a QUICK CLAW that jumped the order says so, before the moves
  if (claw) btlSay(T(S_BTL_ITEM_CLAW), (claw == 1 ? btlYou : btlFoe).name, itemEntry(IT_QUICKCLAW).name);
  bool youWorked = claw == 1;   // fork: our LEFTOVERS or QUICK CLAW did something this turn
  Combatant *a = youFirst ? &btlYou : &btlFoe;
  Combatant *b = youFirst ? &btlFoe : &btlYou;
  uint8_t ma = youFirst ? yourMove : foeMove;
  uint8_t mb = youFirst ? foeMove : yourMove;

  uint16_t hp0You = btlYou.hp, hp0Foe = btlFoe.hp;
  battleAct(*a, *b, ma, lg);
  btlNarrate(*a, *b, lg);
  if (lg.damage && !lg.hurtSelf) btlLungeUntil[a == &btlYou ? 0 : 1] = deadlineIn(BTL_LUNGE_MS);
  if (!b->fainted()) {
    battleAct(*b, *a, mb, lg);
    btlNarrate(*b, *a, lg);
    if (lg.damage && !lg.hurtSelf)
      btlLungeUntil[b == &btlYou ? 0 : 1] = deadlineIn(BTL_LUNGE_MS + BTL_LUNGE_MS);
  }
  // whoever actually lost health flinches, whichever side dealt it
  if (btlYou.hp < hp0You) btlHitUntil[0] = deadlineIn(BTL_HIT_MS);
  if (btlFoe.hp < hp0Foe) btlHitUntil[1] = deadlineIn(BTL_HIT_MS);
  if (btlLink && btlLinkHost) btlShipResult(yourMove, foeMove, hp0You, hp0Foe);
  if (!btlYou.fainted() && !btlFoe.fainted()) {
    battleEndTurn(btlYou, lg);
    if (lg.atkItem == IT_LEFTOVERS) youWorked = true;
    if (lg.damage || lg.atkItem) btlNarrate(btlYou, btlYou, lg);
    battleEndTurn(btlFoe, lg);
    if (lg.damage || lg.atkItem) btlNarrate(btlFoe, btlFoe, lg);
  }
  btlSpendHeld(btlYou);   // fork: a berry or sash that fired is gone for good
  btlWearHeld(btlYou, youWorked);   // fork: a LEFTOVERS or QUICK CLAW that worked may break
  // Someone went down. The replacement is NOT swapped in here -- that made the
  // change instant and read as a jump cut. Flag it, let the sprite drop out of
  // frame, and swap when the player dismisses the message.
  // A link peer or a trainer (every trainer fight owns its whole team now)
  // with someone still standing sends the next one.
  if (btlFoe.fainted() && !btlWild && btlFoeNextStanding() < btlFoeSquadN) {
    btlFaintUntil[1] = deadlineIn(BTL_FAINT_MS);
    btlSwapWho = 1;
    return;
  }
  if (btlYou.fainted() && btlSquadAt + 1 < btlSquadN) {
    btlFaintUntil[0] = deadlineIn(BTL_FAINT_MS);
    btlSwapWho = 0;
    return;
  }
  if (btlFoe.fainted() || btlYou.fainted()) {
    btlOver = true;
    btlWon = btlFoe.fainted();
    btlNewBadge = false;
    btlTrainGain = 0;
    btlWinItem = ITEM_NONE;
    // fork: the Tower, a rematch or the weekly challenge settle on their own
    if (!btlWild && !btlLink && btlTrainer < 0 && btlFoeSquadN) { btlSettleTeamFight(btlWon); return; }
    if (btlWon && btlTrainer >= 0 && !pet.hasBadge(btlRegion, btlTrainer, btlHard)) {
      pet.winBadge(btlRegion, btlTrainer, btlHard);
      btlNewBadge = true;
    }
    // A badge and nothing else made the ladder a one-way checklist. A win now
    // trains the creature that fought for it -- so a leader you can already
    // beat is worth returning to. It goes to the LIVE pet only: banked members
    // are frozen at the level and training they were banked with, and battling
    // already costs the live pet energy, which is what rate-limits the grind
    // without needing a cooldown.
    if (btlWon && btlTrainer >= 0 && btlPetIn) {
      // Later leaders are worth more, and hard mode is worth roughly double.
      uint8_t amt = (btlHard ? 6 + random(5) : 3 + random(3)) + btlTrainer / 3;
      btlTrainGain = pet.rewardTraining(amt, btlTrainWhich);
    }
    if (btlWon && !btlLink && btlTrainer >= 0)
      btlWinItem = bag.grantWeightedDrop((uint32_t)random(0x7fffffff));
    audioMusic(btlWon ? MUS_VICTORY : MUS_NONE);
    if (btlWon) sfxPlay(SFX_VICTORY);
    // Tell the peer before anything else: if we stop here without sending, the
    // other device sits on a battle that will never take another turn.
    if (btlLink && btlLinkHost) lan.sendEnd(btlWon);
    if (btlLink) { btlSay("%s", btlWon ? T(S_BTL_WIN) : T(S_BTL_LOSE)); return; }
    // A wild win reports its drops as narration rather than on the win screen:
    // that screen is the badge ceremony, and it has no badge to show.
    if (btlWon && btlWild) { btlSay("%s", T(S_BTL_WIN)); wildGrantDrops(); exploreOutcome(true); return; }
    if (btlWon && btlTrainer >= 0) { btlWinUntil = deadlineIn(60000); return; }
    btlSay("%s", T(S_BTL_LOSE));
    if (btlWild) exploreOutcome(false);   // the whole team went down
  }
}

static void btlHpBar(int x, int y, int w, const Combatant &c, uint16_t shown) {
  int fw = c.maxHp ? (w - 4) * shown / c.maxHp : 0;
  uint16_t col = (shown * 2 > c.maxHp) ? UI_BAR_OK
                 : (shown * 4 > c.maxHp) ? UI_BAR_WARN : UI_BAR_BAD;
  gfx->fillRoundRect(x, y, w, 14, 4, UI_TRACK);
  if (fw > 0) gfx->fillRoundRect(x + 2, y + 2, fw, 10, 3, col);
  gfx->drawRoundRect(x, y, w, 14, 4, UI_INK);
}

// fork: the two marks the battle plate carries. Plain shapes, no art to ship.
// A Poke Ball, about 11 px: red over white with a dark band and a button.
static void drawOwnedBall(int cx, int cy) {
  for (int dy = -5; dy <= 5; dy++) {
    const int w = (int)(sqrtf((float)(25 - dy * dy)) + 0.5f);
    const uint16_t col = (dy < -1) ? UI_BAR_BAD : (dy > 1 ? UI_WHITE : UI_INK);
    gfx->fillRect(cx - w, cy + dy, 2 * w + 1, 1, col);
  }
  gfx->drawCircle(cx, cy, 5, UI_INK);
  gfx->fillCircle(cx, cy, 2, UI_WHITE);
  gfx->drawCircle(cx, cy, 2, UI_INK);
}

// A four-point sparkle in the shiny gold, with a dark rim so it reads on pale
// and dark plates alike.
static void drawShinySparkle(int cx, int cy) {
  for (int d = 0; d < 2; d++) {                 // d 0 = rim, 1 = gold
    const uint16_t col = d ? UI_BAR_WARN : UI_INK;
    const int r = d ? 5 : 6, t = d ? 1 : 2;
    gfx->fillTriangle(cx, cy - r, cx - t - 1, cy, cx + t + 1, cy, col);
    gfx->fillTriangle(cx, cy + r, cx - t - 1, cy, cx + t + 1, cy, col);
    gfx->fillTriangle(cx - r, cy, cx, cy - t - 1, cx, cy + t + 1, col);
    gfx->fillTriangle(cx + r, cy, cx, cy - t - 1, cx, cy + t + 1, col);
  }
}

static void btlSide(int tx, int ty, int sx, int sy, const Combatant &c, uint8_t who) {
  // the scenes are busy, so the name and bar sit on their own plate rather
  // than fighting the artwork for contrast
  int ph = (who == 0) ? 54 : 40;
  gfx->fillRoundRect(tx - 8, ty - 8, 158, ph, 8, UI_BG_DAY);
  gfx->drawRoundRect(tx - 8, ty - 8, 158, ph, 8, UI_INK);
  char l[28];
  snprintf(l, sizeof(l), "%s Lv.%u", c.name, c.level);
  const ItemKey held = c.heldNow();   // fork: what it holds, at the plate's corner
  // fork: two small marks before the name. A Poke Ball says "you already have
  // this one" (a wild creature whose species is in the Pokedex), a gold sparkle
  // says it is shiny. Either side, so your own shiny shows as well.
  const bool owned = btlWild && who == 1 && pet.inDex(DEXV_COMPLETE, false, c.dex);
  int mark = 0;
  if (owned)   { drawOwnedBall(tx + 5, ty + 3); mark += 14; }
  if (c.shiny) { drawShinySparkle(tx + mark + 5, ty + 3); mark += 14; }
  uiDrawTextLeft(tx + mark, ty - 3, 13, (held ? 124 : 142) - mark, UIT_MICRO, UIT_MICRO, l, UI_INK);
  if (held) drawItemIcon(held, tx + 136, ty + 3, 1);
  uiDrawTextLeft(tx, ty + 12, 14, 20, UIT_MICRO, UIT_MICRO, "HP", UI_BAR_WARN);
  btlHpBar(tx + 20, ty + 12, 120, c, btlHpShown[who]);
  if (who == 0) {                 // your own numbers, as the games do
    char hp[16];
    snprintf(hp, sizeof(hp), "%u/%u", btlHpShown[who], c.maxHp);
    uiDrawTextRight(tx + 140, ty + 28, 13, 76, UIT_MICRO, UIT_MICRO, hp, UI_INK);
  }
  if (c.ailment != AIL_NONE) {   // a status is the thing you most need to see
    static const StrId AIL_STR[] = { S_AIL_PARA, S_AIL_PARA, S_AIL_BURN, S_AIL_POISON,
                                     S_AIL_SLEEP, S_AIL_FREEZE, S_AIL_CONFUSE };
    uiDrawTextLeft(tx + 20, ty + 28, 13, 62, UIT_MICRO, UIT_MICRO, T(AIL_STR[c.ailment]), UI_BAR_BAD);
  }
  // a platform under each creature, so they stand in the scene rather than
  // floating over it
  uint32_t now = millis();
  int ox = 0, oy = 0;
  bool flash = false;
  if (deadlinePending(btlFaintUntil[who])) {  // sinks out of frame as it faints
    uint32_t left = deadlineLeft(btlFaintUntil[who]);
    oy += (int)((BTL_FAINT_MS - left) * 70 / BTL_FAINT_MS);
  } else if (c.fainted() && btlSwapWho == (int8_t)who) {
    return;                                // gone, waiting to be replaced
  }
  if (deadlinePending(btlEnterUntil[who])) {  // and the next one rises into place
    uint32_t left = deadlineLeft(btlEnterUntil[who]);
    oy += (int)(left * 70 / BTL_ENTER_MS);
  }
  if (deadlinePending(btlLungeUntil[who])) {  // lean in, then back out
    uint32_t left = deadlineLeft(btlLungeUntil[who]);
    int amt = (int)(left > BTL_LUNGE_MS / 2 ? BTL_LUNGE_MS - left : left) * 22 / (BTL_LUNGE_MS / 2);
    ox = who == 0 ? amt : -amt;            // you lunge right, the foe lunges left
    oy = who == 0 ? -amt / 2 : amt / 2;
  }
  if (deadlinePending(btlHitUntil[who])) {
    uint32_t left = deadlineLeft(btlHitUntil[who]);
    ox += ((left / 50) % 2) ? 5 : -5;      // jitter
  }

  // Real PMD playback when the sprite streamed: attack while lunging, hurt
  // while flinching, idle otherwise. `has()` guards every one, because not
  // every species ships every action -- falling through to idle, and to the
  // flat thumbnail if the sprite is missing entirely (no SD).
  if (btlPmd[who].loaded) {
    uint8_t act = PMD_IDLE;
    bool loop = true;
    uint32_t t = now;
    if (deadlinePending(btlHitUntil[who]) && btlPmd[who].has(PMD_HURT)) {
      act = PMD_HURT; loop = false; t = BTL_HIT_MS - deadlineLeft(btlHitUntil[who]);
    } else if (deadlinePending(btlLungeUntil[who]) && btlPmd[who].has(PMD_ATTACK)) {
      act = PMD_ATTACK; loop = false; t = BTL_LUNGE_MS - deadlineLeft(btlLungeUntil[who]);
    }
    drawPmdActM(btlPmd[who], act, sx + 24 + ox, sy + 78 + oy, t, loop, false, 4);
    return;
  }
  const uint8_t *th = thumbs.get(c.dex);
  if (!th) return;
  if (deadlinePending(btlHitUntil[who])) flash = (deadlineLeft(btlHitUntil[who]) / 60) % 2 == 0;
  drawThumb(th, sx + ox, sy + oy, 3, flash);
}

// Bars drain rather than snap: a hit that removes half your health should be
// visible as it happens, not as a value that was already different.
static void btlEaseBars() {
  const uint16_t real[2] = { btlYou.hp, btlFoe.hp };
  for (int i = 0; i < 2; i++) {
    int diff = (int)real[i] - (int)btlHpShown[i];
    if (!diff) continue;
    int step = diff / 5;
    if (!step) step = diff > 0 ? 1 : -1;
    btlHpShown[i] = (uint16_t)((int)btlHpShown[i] + step);
  }
}

// The moment the ladder builds toward. It used to be one more line in the same
// message box as "It's super effective!", with the badge awarded silently.
void renderWin() {
  const Trainer &t = BTL_TRAINERS[btlTrainer];
  gfx->fillScreen(RGB565_BLACK);
  gfx->fillCircle(CX, CY, 231, UI_BG_DAY);

  gfx->setTextColor(UI_BAR_WARN);
  gfx->setTextSize(3);
  gfx->setCursor(CX - strlen(T(S_BTL_WIN)) * 9, 54);
  gfx->print(T(S_BTL_WIN));

  char l[40];
  snprintf(l, sizeof(l), T(S_BTL_BEAT), t.name);
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(2);
  gfx->setCursor(CX - (int)strlen(l) * 6, 96);
  gfx->print(l);

  // the badge, large, with the hard-mode halo if that is how it was won
  if (btlTrainer < TRAINER_GYMS) {
    int by = 190;
    if (btlHard) {
      for (int r = 62; r >= 56; r--) gfx->drawCircle(CX, by, r, r % 2 ? 0xFEA0 : 0xFF60);
    }
    const BadgeArt *a = badgeArtFor(btlRegion, btlTrainer);
    if (a) {
      for (int r = 0; r < BADGE_PX; r++)
        for (int c = 0; c < BADGE_PX; c++) {
          uint8_t v = a->idx[r * BADGE_PX + c];
          if (v == 0xFF) continue;
          // 3x, so it reads as a prize rather than a list entry
          gfx->fillRect(CX - BADGE_PX * 3 / 2 + c * 3, by - BADGE_PX * 3 / 2 + r * 3,
                        3, 3, a->pal[v]);
        }
    } else {
      // This region has no badge art. Say so with a plain medal in the leader's
      // type colour rather than borrowing another region's badge.
      const Trainer &tr = TRAINER_SETS[btlRegion % GYM_REGIONS].list[btlTrainer];
      gfx->fillCircle(CX, by, 26, typeColor(tr.type));
      gfx->drawCircle(CX, by, 26, UI_INK);
      char n[4];
      snprintf(n, sizeof(n), "%u", (unsigned)(btlTrainer + 1));
      gfx->setTextSize(3);
      gfx->setTextColor(typeColorIsLight(tr.type) ? UI_INK : UI_WHITE);
      gfx->setCursor(CX - (int)strlen(n) * 9, by - 11);
      gfx->print(n);
    }
    if (btlNewBadge) {
      gfx->setTextColor(UI_BAR_OK);
      gfx->setTextSize(2);
      gfx->setCursor(CX - strlen(T(S_BTL_NEWBADGE)) * 6, 266);
      gfx->print(T(S_BTL_NEWBADGE));
    }
  }
  snprintf(l, sizeof(l), T(S_BADGES_FMT), pet.badgeCountIn(btlRegion, btlHard));
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(2);
  gfx->setCursor(CX - (int)strlen(l) * 6, 294);
  gfx->print(l);

  // what the win was worth beyond the badge
  if (btlTrainGain) {
    static const StrId NAMES[3] = { S_TR_ATK, S_TR_DEF, S_TR_SPE };
    snprintf(l, sizeof(l), T(S_WIN_TRAIN_FMT),
             T(NAMES[btlTrainWhich % 3]), btlTrainGain);
    gfx->setTextColor(UI_BAR_OK);
    gfx->setTextSize(2);
    gfx->setCursor(CX - (int)strlen(l) * 6, 322);
    gfx->print(l);
  } else if (btlPetIn && btlTrainer >= 0) {
    gfx->setTextColor(UI_INK_SOFT);
    gfx->setTextSize(1);
    gfx->setCursor(CX - (int)strlen(T(S_WIN_MAXED)) * 3, 326);
    gfx->print(T(S_WIN_MAXED));
  }
  if (btlWinItem != ITEM_NONE) {
    snprintf(l, sizeof(l), T(S_FOUND_ITEM), itemEntry(btlWinItem).name);
    gfx->setTextColor(UI_TEXT_WARN);
    gfx->setTextSize(2);
    const int tx = CX - (int)strlen(l) * 6 + 18;
    drawItemIcon(btlWinItem, tx - 22, 357, 1);
    gfx->setCursor(tx, 350);
    gfx->print(l);
  }

  gfx->setTextColor(UI_INK_SOFT);
  gfx->setTextSize(2);
  gfx->setCursor(CX - strlen(T(S_BACK)) * 6, 386);
  gfx->print(T(S_BACK));
  gfx->flush();
}

void renderBattle() {
  if (btlWinUntil) { renderWin(); return; }
  btlEaseBars();
  gfx->fillScreen(RGB565_BLACK);
  drawBattleBack();
  // the lower band stays flat so the move grid and the HP text keep their
  // contrast against it
  gfx->fillRect(0, 254, 466, 212, UI_BG_DAY);

  // x=82 not 58: at y=60 the round bezel starts around x=77, and a longer
  // name like BLASTOISE was losing its first characters off the edge
  btlSide(82, 82, 300, 54, btlFoe, 1);    // foe reads top-left, sprite top-right (fork: 14 px lower, so a tall one clears the rim)
  btlSide(250, 190, 76, 168, btlYou, 0);  // you read bottom-right, sprite bottom-left

  // Waiting on the other device. Without this the screen is identical to the
  // one where it is your turn, so a tap that has been sent and a tap that was
  // never registered look exactly the same.
  bool lanWait = btlLink && !btlOver &&
                 (btlLinkHost ? (btlMyAct && !lan.hasPeerAct())
                              : (lan.state == LINK_WAITING));
  if (lanWait && !btlMsgCount) {
    gfx->fillRoundRect(BTL_GRID_X, BTL_GRID_Y, 328, BTL_GRID_H, 12, UI_WHITE);
    gfx->drawRoundRect(BTL_GRID_X, BTL_GRID_Y, 328, BTL_GRID_H, 12, UI_INK);
    gfx->setTextColor(UI_INK_SOFT);
    gfx->setTextSize(2);
    const char *w = T(S_LAN_WAITFOE);
    gfx->setCursor(CX - (int)strlen(w) * 6, BTL_GRID_Y + 48);
    gfx->print(w);
  } else if (btlMsgCount) {            // narration takes over the menu area
    gfx->fillRoundRect(BTL_GRID_X, BTL_GRID_Y, 328, BTL_GRID_H, 12, UI_WHITE);
    gfx->drawRoundRect(BTL_GRID_X, BTL_GRID_Y, 328, BTL_GRID_H, 12, UI_INK);
    char lines[3][48] = {{0}};
    const char *p = btlMsg[0];
    uint8_t lineCount = 0;
    while (*p && lineCount < 3) {
      while (*p == ' ') p++;
      if (!*p) break;
      int full = (int)strlen(p);
      int take = full;
      if (take >= (int)sizeof(lines[0])) take = (int)sizeof(lines[0]) - 1;
      char cand[48];
      while (take > 1) {
        memcpy(cand, p, take);
        cand[take] = 0;
        if (uiTextWidth(UIT_SMALL, cand) <= 300 &&
            (p[take] == 0 || p[take] == ' ')) break;
        int word = take - 1;
        while (word > 0 && p[word] != ' ') word--;
        if (word > 0) take = word;
        else take--;
      }
      memcpy(lines[lineCount], p, take);
      lines[lineCount][take] = 0;
      p += take;
      lineCount++;
    }
    int firstY = BTL_GRID_Y + 14 + (3 - lineCount) * 10;
    const ItemKey pic = btlMsgItem[0];
    if (pic != ITEM_NONE) drawItemIcon(pic, BTL_GRID_X + 46, BTL_GRID_Y + BTL_GRID_H / 2 - 4, 2);
    for (uint8_t i = 0; i < lineCount; i++) {
      if (pic != ITEM_NONE) uiDrawTextCenter(CX + 34, firstY + i * 24, 22, 240, UIT_SMALL, UIT_TINY, lines[i], UI_INK);
      else uiDrawTextCenter(CX, firstY + i * 24, 22, 308, UIT_SMALL, UIT_TINY, lines[i], UI_INK);
    }
    uiDrawTextCenter(CX, BTL_GRID_Y + BTL_GRID_H - 17, 13, 120, UIT_MICRO, UIT_MICRO, "tap...", UI_INK_SOFT);
  } else if (btlMenu == 0) {
    // Four options on the 2x2 grid: FIGHT and BAG on top, POKEMON and RUN
    // below. FIGHT used to be a full-width row, which left nowhere for the bag;
    // all four now reuse the move grid's cells and so inherit its padded hit
    // areas -- the same padding that fixed POKEMON being hard to press.
    const char *opt[4] = { T(S_FIGHT), T(S_BAG), T(S_BTL_SWITCH), T(S_BTL_RUN) };
    uint8_t menuTier = uiUniformTier(UIT_SMALL, UIT_TINY, opt, 4, BTL_CELL_W - 16);
    for (int i = 0; i < 4; i++) {
      int x = BTL_CELL_X(i), y = BTL_CELL_Y(i);
      // The bag is dead in a link fight: an item the peer was never told about
      // would desync the two devices, and the host is authoritative.
      bool live = !(i == 1 && !btlBagAllowed());
      gfx->fillRoundRect(x, y, BTL_CELL_W, BTL_CELL_H, 10, live ? UI_BG_DAY : UI_TRACK);
      gfx->drawRoundRect(x, y, BTL_CELL_W, BTL_CELL_H, 10, live ? UI_INK : 0x8410);
      uiDrawTextCenter(x + BTL_CELL_W / 2, y, BTL_CELL_H, BTL_CELL_W - 16,
                       menuTier, menuTier, opt[i], live ? UI_INK : 0x8410);
    }
  } else if (btlMenu == 3) {
    drawBtlBack();
    // The battle bag: balls and medicine, never vitamins -- training is
    // permanent and belongs to the care sim.
    // Using up the last item of the last page leaves the page past the end.
    if (btlBagPage >= btlBagPages()) btlBagPage = btlBagPages() - 1;
    uint8_t shown = 0;
    uint8_t n = bag.distinctCount();
    for (uint8_t idx = 0; idx < n; idx++) {
      ItemKey k = bag.keyAt(idx);
      if (!itemUsableInBattle(k)) continue;
      if (shown < btlBagPage * 4) { shown++; continue; }
      int cell = shown - btlBagPage * 4;
      if (cell >= 4) break;
      int x = BTL_CELL_X(cell), y = BTL_CELL_Y(cell);
      bool live = !itemIsBall(k) || btlWild;   // a ball needs a wild target
      gfx->fillRoundRect(x, y, BTL_CELL_W, BTL_CELL_H, 10, live ? UI_BG_DAY : UI_TRACK);
      gfx->drawRoundRect(x, y, BTL_CELL_W, BTL_CELL_H, 10, live ? UI_INK : 0x8410);
      uint16_t ink = live ? UI_INK : 0x8410;
      drawItemIcon(k, x + 22, y + BTL_CELL_H / 2, 1);
      uiDrawTextLeft(x + 40, y + 7, 18, BTL_CELL_W - 48, UIT_TINY, UIT_MICRO, itemEntry(k).name, ink);
      char cnt[8];
      snprintf(cnt, sizeof(cnt), "x%u", bag.count(k));
      uiDrawTextLeft(x + 40, y + 29, 15, BTL_CELL_W - 48, UIT_MICRO, UIT_MICRO, cnt, ink);
      shown++;
    }
    if (!shown) {
      uiDrawTextCenter(CX, BTL_GRID_Y + 36, 16, 300, UIT_MICRO, UIT_MICRO, T(S_BAG_EMPTY), UI_INK_SOFT);
    }
  } else if (btlMenu == 2) {
    drawBtlBack();
    // who to bring on instead; the current one and anything fainted is inert
    for (uint8_t i = 0; i < btlSquadN && i < 4; i++) {
      int x = BTL_CELL_X(i), y = BTL_CELL_Y(i);
      const Combatant &m = (i == btlSquadAt) ? btlYou : btlSquad[i];
      bool usable = (i != btlSquadAt) && !m.fainted();
      gfx->fillRoundRect(x, y, BTL_CELL_W, BTL_CELL_H, 10, usable ? UI_BG_DAY : UI_TRACK);
      gfx->drawRoundRect(x, y, BTL_CELL_W, BTL_CELL_H, 10, usable ? UI_INK : 0x8410);
      uint16_t ink = usable ? UI_INK : 0x8410;
      uiDrawTextLeft(x + 10, y + 7, 18, BTL_CELL_W - 20, UIT_TINY, UIT_MICRO, m.name, ink);
      char hp[20];
      snprintf(hp, sizeof(hp), "%u/%u", m.hp, m.maxHp);
      uiDrawTextLeft(x + 10, y + 29, 15, BTL_CELL_W - 20, UIT_MICRO, UIT_MICRO, hp, ink);
    }
  } else {
    drawBtlBack();
    for (int i = 0; i < MOVE_SLOTS; i++) {
      int x = BTL_CELL_X(i), y = BTL_CELL_Y(i);
      uint8_t mv = btlYou.moves[i];
      gfx->fillRoundRect(x, y, BTL_CELL_W, BTL_CELL_H, 10, mv ? UI_BG_DAY : UI_TRACK);
      gfx->drawRoundRect(x, y, BTL_CELL_W, BTL_CELL_H, 10, UI_INK);
      if (!mv) continue;
      const char *name = moveName(mv);
      uiDrawTextLeft(x + 10, y + 6, 18, BTL_CELL_W - 20, UIT_TINY, UIT_MICRO, name, UI_INK);
      // Same chip as the move list: in a fight the type IS the decision, and
      // grey 6px text was the least visible thing on the busiest screen.
      int cw = drawTypeChip(x + 10, y + 30, MOVE_TBL[mv].type);
      if (hasStab(btlYou.dex, MOVE_TBL[mv].type) &&
          MOVE_TBL[mv].cat != MC_STATUS) {
        uiDrawTextLeft(x + 10 + cw + 5, y + 30, 17, 20, UIT_TINY, UIT_MICRO, "+", DEX_TBL[btlYou.dex].accent);
      }
    }
  }
  if (btlMenu == 3) uiDrawRimBar();   // the bag pages: say so, as every list does
  gfx->flush();
}

// Brings on the flagged replacement and starts its entrance.
static void btlDoSwap() {
  if (btlSwapWho == 1) {
    // fork: a link peer and every trainer alike -- the whole team is in
    // btlFoeSquad, so the next one is the next still standing
    btlFoeSquad[btlFoeAt] = btlFoe;
    const uint8_t nxt = btlFoeNextStanding();
    if (nxt >= btlFoeSquadN) { btlSwapWho = -1; return; }
    btlFoeAt = nxt;
    btlFoe = btlFoeSquad[btlFoeAt];
    btlHpShown[1] = btlFoe.hp;
    btlSyncSprite(1, btlFoe);
    btlLungeUntil[1] = btlHitUntil[1] = btlFaintUntil[1] = 0;
    btlEnterUntil[1] = deadlineIn(BTL_ENTER_MS);
    btlSay(T(S_BTL_SENDS), btlLink ? lan.peerName : btlFoeName, btlFoe.name);
  } else if (btlSwapWho == 0) {
    btlSquad[btlSquadAt] = btlYou;     // remember how battered it was
    btlSquadAt++;
    btlYou = btlSquad[btlSquadAt];
    btlHpShown[0] = btlYou.hp;
    btlSyncSprite(0, btlYou);
    btlLungeUntil[0] = btlHitUntil[0] = btlFaintUntil[0] = 0;
    btlEnterUntil[0] = deadlineIn(BTL_ENTER_MS);
    btlSay(T(S_BTL_GO), btlYou.name);
  }
  btlSwapWho = -1;
}

// Switching spends your turn: the opponent still acts. That is what stops it
// being a free look at the matchup every round.
static void btlSwitchTo(uint8_t i) {
  if (i >= btlSquadN || i == btlSquadAt) return;
  btlSquad[btlSquadAt] = btlYou;
  btlSquadAt = i;
  btlYou = btlSquad[i];
  btlHpShown[0] = btlYou.hp;
  btlSyncSprite(0, btlYou);
  btlLungeUntil[0] = btlHitUntil[0] = btlFaintUntil[0] = 0;
  btlEnterUntil[0] = deadlineIn(BTL_ENTER_MS);
  btlMenu = 0;
  btlSay(T(S_BTL_GO), btlYou.name);
  audioCry(btlYou.dex);      // it announces itself as it steps in
  btlResolve(0);          // move 0 = no attack, so only the foe acts
}

int btlCellIndexAt(int16_t x, int16_t y) {
  for (int i = 0; i < 4; i++)
    if (btlCellHit(i, x, y)) return i;
  return -1;
}

// The way out of the move and switch screens. Without it the only exits were
// choosing something or leaving the fight entirely.
static void drawBtlBack() {
  gfx->fillRoundRect(BTL_BACK_X, BTL_BACK_Y, BTL_BACK_W, BTL_BACK_H, 11, UI_TRACK);
  gfx->drawRoundRect(BTL_BACK_X, BTL_BACK_Y, BTL_BACK_W, BTL_BACK_H, 11, UI_INK);
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(2);
  gfx->setCursor(CX - (int)strlen(T(S_BACK)) * 6, BTL_BACK_Y + 14);
  gfx->print(T(S_BACK));
}

static bool btlBackTap(int16_t x, int16_t y) {
  if (x < BTL_BACK_X || x > BTL_BACK_X + BTL_BACK_W ||
      y < BTL_BACK_Y || y > BTL_BACK_Y + BTL_BACK_H) return false;
  btlMenu = 0;
  sfxPlay(SFX_TAP);
  return true;
}

// Running. A gym leader keeps their badge and the fight simply ends; against
// another device the peer is told, so it does not sit waiting for a move that
// will never come.
//
// A WILD fight is the exception: getting away is a roll, and failing it costs
// the turn. That is what stops a ball being risk-free -- you cannot throw one,
// see it fail and simply leave.
static void btlRun() {
  // fork: leaving a Tower floor ends the run, as losing it would
  if (btlTeamFight() && btlKind == BK_TOWER && !btlOver) towerLoss();
  if (btlWild && !btlOver) {
    btlMenu = 0;
    if (random(100) >= wildEscapeChance(btlYou.level, btlFoe.level)) {
      sfxPlay(SFX_DENY);
      btlSay("%s", T(S_NO_ESCAPE));
      btlResolve(0);   // move 0 = no attack, so only the foe acts
      return;
    }
    // Narrated and left OVER rather than closed here, so the message is
    // actually seen: battleTap() dismisses a finished fight, and closing on the
    // same beat would flash the line for one frame.
    sfxPlay(SFX_TAP);
    btlOver = true;
    btlWon = false;
    audioMusic(MUS_NONE);
    btlSay("%s", T(S_GOT_AWAY));
    return;
  }
  sfxPlay(SFX_DENY);
  btlFreeSprites();
  audioMusic(MUS_NONE);
  if (btlLink) { lanLeave(); btlLink = false; lanOpen = true; }
  battleOpen = false;
  btlWild = false;
  btlMenu = 0;
}

void battleTap(int16_t x, int16_t y) {
  if (btlWinUntil) {          // dismiss the win screen and leave the fight
    btlWinUntil = 0;
    btlFreeSprites();
    audioMusic(MUS_NONE);
    battleOpen = false;
    btlWild = false;
    if (btlLink) { btlLink = false; lanOpen = true; }
    return;
  }
  if (btlMsgCount) {          // one readable event per tap; never skip queued text
    for (uint8_t i = 1; i < btlMsgCount; i++)
    {
      memcpy(btlMsg[i - 1], btlMsg[i], sizeof(btlMsg[0]));
      btlMsgItem[i - 1] = btlMsgItem[i];
    }
    btlMsgCount--;
    if (btlMsgCount) return;
    if (btlOver) {
      btlFreeSprites();
      // Its twin above (the btlWinUntil dismiss) already stops the music; a
      // wild win/loss and a losing trainer fight end here instead and were the
      // one path that left MUS_BATTLE/MUS_VICTORY looping under the next screen.
      audioMusic(MUS_NONE);
      battleOpen = false;
      btlWild = false;
      // Back to the LAN screen rather than all the way out: that is where a
      // rematch is offered, and re-pairing for every fight would be tedious.
      if (btlLink) { btlLink = false; lanOpen = true; }
      return;
    }
    if (btlSwapWho >= 0) btlDoSwap();   // the replacement arrives on this beat
    return;
  }
  if (btlMenu == 0) {
    if (btlCellHit(0, x, y)) { sfxPlay(SFX_TAP); btlMenu = 1; return; }   // FIGHT
    if (btlCellHit(1, x, y)) {
      if (!btlBagAllowed()) {   // see renderBattle
        sfxPlay(SFX_DENY);
        if (!btlLink && !btlMsgCount) btlSay("%s", T(S_BTL_NO_BAG));   // fork: say why
        return;
      }
      sfxPlay(SFX_TAP); btlMenu = 3; btlBagPage = 0; return;
    }
    if (btlCellHit(2, x, y)) { sfxPlay(SFX_TAP); btlMenu = 2; return; }
    if (btlCellHit(3, x, y)) { btlRun(); return; }
    return;
  }
  if (btlMenu == 3) {
    if (btlBackTap(x, y)) return;
    if (btlBagPage >= btlBagPages()) btlBagPage = btlBagPages() - 1;   // as the draw does
    uint8_t shown = 0;
    uint8_t n = bag.distinctCount();
    for (uint8_t idx = 0; idx < n; idx++) {
      ItemKey k = bag.keyAt(idx);
      if (!itemUsableInBattle(k)) continue;
      if (shown < btlBagPage * 4) { shown++; continue; }
      int cell = shown - btlBagPage * 4;
      if (cell >= 4) break;
      shown++;
      if (!btlCellHit(cell, x, y)) continue;
      // ONE predicate decides whether a ball may be thrown, and the draw above
      // asks the same one -- a greyed cell that still worked is the exact fault
      // uiButtonDisabled() exists to prevent on the home row.
      if (itemIsBall(k)) {
        if (!btlWild) { sfxPlay(SFX_DENY); return; }
        btlThrowBall(k);
      } else {
        btlUseItem(k);
      }
      return;
    }
    btlMenu = 0;      // anywhere else backs out
    return;
  }
  if (btlMenu == 2) {
    if (btlBackTap(x, y)) return;
    for (uint8_t i = 0; i < btlSquadN && i < 4; i++) {
      if (!btlCellHit(i, x, y)) continue;
      const Combatant &m = (i == btlSquadAt) ? btlYou : btlSquad[i];
      if (i == btlSquadAt || m.fainted()) { sfxPlay(SFX_DENY); return; }
      sfxPlay(SFX_TAP);
      if (btlLink && !btlLinkHost) {
        // The guest asks; it never switches on its own. A switch rides the same
        // message as a move, so the host spends the turn on it exactly as it
        // would for us.
        lan.sendAct(LINK_ACT_SWITCH_TO(i));
        btlMenu = 0;
        return;
      }
      if (btlLink) {            // host: latched like a move, see btlLinkPoll
        btlMyAct = LINK_ACT_SWITCH_TO(i);
        btlMenu = 0;
        if (!lan.hasPeerAct()) return;
        btlMyAct = 0;
      }
      btlSwitchTo(i);
      return;
    }
    btlMenu = 0;      // anywhere else backs out
    return;
  }
  if (btlBackTap(x, y)) return;
  for (int i = 0; i < MOVE_SLOTS; i++) {
    if (!btlYou.moves[i]) continue;
    if (!btlCellHit(i, x, y)) continue;
    sfxPlay(SFX_TAP);
    btlMenu = 0;
    if (btlLink && !btlLinkHost) {
      lan.sendAct(LINK_ACT_MOVE(i));   // the guest asks; the host decides
      return;
    }
    if (btlLink) {
      // Latched, not discarded. The host used to throw the tap away when the
      // rival had not chosen yet, so you had to keep jabbing at the move until
      // the timing happened to line up.
      btlMyAct = LINK_ACT_MOVE(i);
      if (!lan.hasPeerAct()) return;   // resolved by btlLinkPoll when it lands
      btlMyAct = 0;
    }
    btlResolve(btlYou.moves[i]);
    return;
  }
  btlMenu = 0;        // a tap off the grid goes back to FIGHT/POKEMON
}

// ---------- player card (swipe down) ----------
// Everything here is player-wide and outlives the creature: badges, the daily
// streak, the Pokedex and the party. No player sprite yet -- the SD carries
// PMD creature sprites only, so a trainer portrait needs new art.
// Page 1: who you are -- avatar, badges, totals. Tap the avatar to cycle it;
// the four sprites are hand-drawn (see species.h) because SpriteCollab has no
// trainer art and ripped sprites would be unlicensed.
static void renderPlayerBadges() {
  // the player's name if they have set one, the generic title if not; either
  // way tapping it opens the keyboard
  const bool named = pet.trainerName[0] != 0;
  const char *tn = named ? pet.trainerName : T(S_TRAINER);
  gfx->setTextColor(named ? UI_INK : UI_INK_SOFT);
  gfx->setTextSize(3);
  gfx->setCursor(CX - (int)strlen(tn) * 9, 40);
  gfx->print(tn);
  if (playerBadgeRegion == 0) {
    // fork: it is a button, so it looks like one: an underline and a pencil after it
    // (this name was settable all along and nobody could tell)
    const int tw = (int)strlen(tn) * 18;
    gfx->fillRect(CX - tw / 2, 66, tw, 2, named ? UI_INK : UI_INK_SOFT);
    const int px = CX + tw / 2 + 10;
    for (int k = 0; k < 3; k++) gfx->drawLine(px + k, 58, px + 12 + k, 44, UI_INK);   // the shaft
    gfx->fillTriangle(px, 58, px + 3, 61, px - 1, 62, UI_INK);                         // the nib
  }

  // Pages 1 and 2 are the other regions' ladders: name them, and drop the
  // avatar so the badges have the room. Only page 0 is "you".
  if (playerBadgeRegion != 0) {
    const char *rn = TRAINER_SETS[playerBadgeRegion].region;
    gfx->setTextColor(UI_INK);
    gfx->setTextSize(2);
    gfx->setCursor(CX - (int)strlen(rn) * 6, 120);
    gfx->print(rn);
  } else if (gShowAllAvatars) {          // emulator only: every avatar at once
    for (uint8_t i = 0; i < AVATAR_COUNT; i++)
      drawAvatar(i, 60 + (i % 4) * 88, 60 + (i / 4) * 60, 3);
  } else {
    drawAvatar(pet.avatar, CX - AVATAR_PX * 2, 72, 4);
    // the sprite alone is not always obvious at 16x16, so it is named
    const char *an = AVATARS[pet.avatar % AVATAR_COUNT].name;
    gfx->setTextColor(UI_INK);
    gfx->setTextSize(1);
    gfx->setCursor(CX - (int)strlen(an) * 3, 143);
    gfx->print(an);
    gfx->setTextColor(UI_INK_SOFT);
    gfx->setCursor(CX - (int)strlen(T(S_AVATAR_HINT)) * 3, 154);
    gfx->print(T(S_AVATAR_HINT));
  }

  // The real badges, 2x4. Unearned ones draw as a faint outline so the shape
  // of what is missing is still visible.
  for (int i = 0; i < TRAINER_GYMS; i++) {
    int bx = 140 + (i % 4) * 62, by = 188 + (i / 4) * 62;
    bool got = pet.hasBadge(playerBadgeRegion, i, false);
    bool hard = pet.hasBadge(playerBadgeRegion, i, true);
    if (hard) {
      // Beaten on hard: a golden halo. Concentric rings, not a filled disc --
      // a disc sat behind the art and read as a gold coin rather than a glow.
      gfx->drawCircle(bx, by, 25, 0xFDE0);
      gfx->drawCircle(bx, by, 24, 0xFEA0);
      gfx->drawCircle(bx, by, 23, 0xFF60);
      gfx->drawCircle(bx, by, 22, 0xFEA0);
      gfx->drawCircle(bx, by, 21, 0xFDE0);
    }
    if (!got) {
      gfx->drawCircle(bx, by, 20, UI_TRACK);
      continue;
    }
    const BadgeArt *a = badgeArtFor(playerBadgeRegion, i);
    if (!a) {                 // no art for this region: a filled disc, won is won
      gfx->fillCircle(bx, by, 14, typeColor(TRAINER_SETS[playerBadgeRegion % GYM_REGIONS].list[i].type));
      gfx->drawCircle(bx, by, 14, UI_INK);
      continue;
    }
    for (int r = 0; r < BADGE_PX; r++)
      for (int c = 0; c < BADGE_PX; c++) {
        uint8_t v = a->idx[r * BADGE_PX + c];
        if (v == 0xFF) continue;
        gfx->fillRect(bx - BADGE_PX / 2 + c, by - BADGE_PX / 2 + r, 1, 1, a->pal[v]);
      }
  }
  char l[32];
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(2);
  snprintf(l, sizeof(l), T(S_STREAK_FMT), pet.streak, pet.bestStreak);
  gfx->setCursor(CX - (int)strlen(l) * 6, 286);
  gfx->print(l);
  snprintf(l, sizeof(l), T(S_POKEDEX_FMT),
           pet.dexCountIn(DEXV_COMPLETE, false, 1, DEX_COUNT), DEX_COUNT);
  gfx->setCursor(CX - (int)strlen(l) * 6, 312);
  gfx->print(l);
  snprintf(l, sizeof(l), T(S_PARTY_FMT), party.teamCount());
  gfx->setCursor(CX - (int)strlen(l) * 6, 338);
  gfx->print(l);
}

// The medals of the creature in front of you: the creature screen's second page.
// Fork: the streak stones, three by three: each Battle Tower best streak in
// TOWER_STONES earns one for good.
static void renderPlayerStones() {
  const uint8_t got = towerStones();
  char head[32];
  snprintf(head, sizeof(head), T(S_STONES_FMT), (unsigned)got, (unsigned)TOWER_STONE_COUNT);
  uiDrawTextCenter(CX, 34, 30, 280, UIT_MID, UIT_SMALL, head, UI_INK);
  for (uint8_t i = 0; i < TOWER_STONE_COUNT; i++) {
    const int cx = CX + ((int)(i % 3) - 1) * 124, cy = 104 + (i / 3) * 100;
    const bool g = i < got;
    drawStone(i, cx, cy, 24, g);
    char nm[16];
    snprintf(nm, sizeof(nm), "%s", stoneName(i));
    char *sp = strchr(nm, ' ');
    if (sp) *sp = 0;   // "AMBER", not "AMBER STONE": the heading says what they are
    uiDrawTextCenter(cx, cy + 30, 14, 116, UIT_MICRO, UIT_MICRO, nm, g ? UI_INK : UI_INK_SOFT);
    char need[24];
    snprintf(need, sizeof(need), T(S_STONE_NEED_FMT), (unsigned)TOWER_STONES[i]);
    uiDrawTextCenter(cx, cy + 44, 13, 120, UIT_MICRO, UIT_MICRO, need, g ? C565(0x2a, 0x7a, 0x3a) : UI_INK_SOFT);
  }
  char best[32];
  snprintf(best, sizeof(best), T(S_TW_BEST_FMT), (unsigned)towerStreak(), (unsigned)towerBest());
  uiDrawTextCenter(CX, 372, 16, 260, UIT_MICRO, UIT_MICRO, best, UI_INK_SOFT);
}

static void renderPlayerMedals() {
  int got = 0;
  for (int i = 0; i < MED_COUNT; i++)
    if (pet.hasMedal(1 << i)) got++;
  char head[24];
  snprintf(head, sizeof(head), T(S_MEDALS_FMT), got, MED_COUNT);
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(3);
  gfx->setCursor(CX - strlen(head) * 9, 44);
  gfx->print(head);

  for (int i = 0; i < MED_COUNT; i++) {
    int x = 46 + (i % 2) * 190, y = 96 + (i / 2) * 58;
    bool g = pet.hasMedal(1 << i);
    gfx->fillRoundRect(x, y, 180, 48, 10, g ? UI_BAR_OK : UI_TRACK);
    gfx->drawRoundRect(x, y, 180, 48, 10, UI_INK);
    uint16_t ink = g ? UI_CREAM : UI_INK;
    uiDrawTextCenter(x + 90, y + 4, 22, 168, UIT_SMALL, UIT_TINY, medalLabel(i), ink);
    uiDrawTextCenter(x + 90, y + 27, 15, 170, UIT_MICRO, UIT_MICRO, medalDesc(i), ink);
  }
  char tot[28];
  snprintf(tot, sizeof(tot), T(S_MEDALS_TOTAL_FMT), pet.totalMedals);
  gfx->setTextColor(UI_INK_SOFT);
  gfx->setTextSize(1);
  gfx->setCursor(CX - (int)strlen(tot) * 3, 344);
  gfx->print(tot);
}

// The trait's name. Indexed by the PERS_* value, in the same order as the enum,
// so there is no switch that could disagree with it.
// Fork: what the nature is read from, for the profile row: the standout IV
// ("top: DEF"), or, with none, whether the even spread is high or modest.
const char *personalityHint() {
  static char b[24];
  static const StrId STAT[4] = { S_STAT_ATK, S_STAT_DEF, S_STAT_SPE, S_STAT_VIT };
  const uint8_t p = pet.personality();
  if (p < 4) snprintf(b, sizeof(b), T(S_PF_TOP_FMT), T(STAT[p]));
  else snprintf(b, sizeof(b), "%s", T(p == PERS_EAGER ? S_PF_EVEN_HI : S_PF_EVEN_LO));
  return b;
}

const char *personalityName() {
  static const StrId NAMES[Pet::PERSONALITY_COUNT] = {
    S_PERS_BOLD, S_PERS_STURDY, S_PERS_BRISK, S_PERS_HARDY, S_PERS_EAGER, S_PERS_CALM,
  };
  return T(NAMES[pet.personality() % Pet::PERSONALITY_COUNT]);
}

// ---------------------------------------------------------------------------
// TODAY'S CARE CHECKLIST.
//
// NON-DESTRUCTIVE, and that is the whole design rather than a caveat. Every line
// is COMPUTED from state the save already holds, so:
//   * nothing new is written, no field is added, no migration exists to get wrong;
//   * the list resets itself with the day, because lastCareDay and the bars
//     already do;
//   * and there is deliberately NO REWARD. A reward would have to be marked as
//     claimed, which means a per-day persisted flag, which is the migration this
//     avoids -- and the fork this idea came from pays for its version by
//     CONSUMING A LIVING CREATURE, which is not a trade worth making. The value
//     here is answering "what does it need right now", and a checklist does that
//     without being a currency.
//
// Every check reads existing state rather than a separate "did you do X" counter.
struct GoalDef {
  StrId label;
  bool (*met)();
};
static bool goalCared()  { return pet.caredToday(); }
static bool goalFed()    { return pet.fullness >= 70; }
static bool goalClean()  { return pet.poops == 0 && pet.hygiene >= 70; }
static bool goalHappy()  { return pet.joy >= 70; }
static bool goalRested() { return pet.energy >= 70; }
static const GoalDef GOALS[] = {
  { S_GOAL_CARED,  goalCared  },
  { S_GOAL_FED,    goalFed    },
  { S_GOAL_CLEAN,  goalClean  },
  { S_GOAL_HAPPY,  goalHappy  },
  { S_GOAL_RESTED, goalRested },
};
#define GOAL_COUNT ((int)(sizeof(GOALS) / sizeof(GOALS[0])))
// Its metrics live up with the other layout constants; uiRowHeights() holds
// GOAL_ROW_H to the hard floor far above here.

// Published so a test can drive the firmware's own answers rather than
// re-implementing five predicates and proving only the transcription.
int uiGoalCount() { return GOAL_COUNT; }
bool uiGoalMet(int i) { return i >= 0 && i < GOAL_COUNT && GOALS[i].met(); }
int uiGoalsMet() {
  int n = 0;
  for (int i = 0; i < GOAL_COUNT; i++) if (GOALS[i].met()) n++;
  return n;
}

static void renderPlayerGoals() {
  const int done = uiGoalsMet();
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(3);
  gfx->setCursor(CX - strlen(T(S_GOALS)) * 9, 44);
  gfx->print(T(S_GOALS));
  char sub[24];
  snprintf(sub, sizeof(sub), T(S_GOALS_FMT), done, GOAL_COUNT);
  gfx->setTextColor(done == GOAL_COUNT ? UI_BAR_OK : UI_INK_SOFT);
  gfx->setTextSize(2);
  gfx->setCursor(CX - (int)strlen(sub) * 6, 76);
  gfx->print(sub);

  for (int i = 0; i < GOAL_COUNT; i++) {
    const int ry = GOAL_ROW_Y(i);
    // As wide as the glass allows AT THIS HEIGHT, the same rule every other row
    // list here follows -- one width for all five would hang the last one's
    // corners off the bezel.
    const int half = uiSafeHalfWidthFor(ry, ry + GOAL_ROW_H) - 18;
    const int rx = CX - half;
    const bool met = GOALS[i].met();
    gfx->fillRoundRect(rx, ry, half * 2, GOAL_ROW_H, 10, met ? UI_BAR_OK : UI_TRACK);
    gfx->drawRoundRect(rx, ry, half * 2, GOAL_ROW_H, 10, UI_INK);
    // A tick or an empty box, so the state does not rest on colour alone -- the
    // filled green and the grey track are close in luminance and this screen has
    // to read for somebody who cannot tell them apart.
    const int bx = rx + 14, by = ry + GOAL_ROW_H / 2;
    if (met) {
      gfx->fillCircle(bx + 8, by, 9, UI_CREAM);
      gfx->drawLine(bx + 4, by, bx + 7, by + 4, UI_INK);
      gfx->drawLine(bx + 5, by, bx + 8, by + 4, UI_INK);
      gfx->drawLine(bx + 7, by + 4, bx + 13, by - 5, UI_INK);
      gfx->drawLine(bx + 8, by + 4, bx + 14, by - 5, UI_INK);
    } else {
      gfx->drawCircle(bx + 8, by, 9, UI_INK_SOFT);
    }
    const char *l = T(GOALS[i].label);
    uiDrawTextLeft(bx + 30, ry, GOAL_ROW_H, rx + half * 2 - (bx + 30) - 10,
                   UIT_SMALL, UIT_TINY, l, met ? UI_CREAM : UI_INK);
  }
}

// ---------- fork (2026-12-20): the avatar picker ----------
// Tapping the avatar used to step to the NEXT one, blind, which with a hundred of them
// is a lottery. It opens a grid now: 16 to a page, tap the one you want. The rim and the
// < > arrows page, a sideways swipe or "tap: back" closes without changing anything.
#define AVP_COLS 4
#define AVP_PER 16
#define AVP_CW 76
#define AVP_CH 66
#define AVP_X0 (CX - AVP_COLS * AVP_CW / 2)
#define AVP_Y0 66
#define AVP_NAV_Y 340
#define AVP_NAV_W 84
static uint8_t avatarPickPages() { return (uint8_t)((AVATAR_COUNT + AVP_PER - 1) / AVP_PER); }

static void renderAvatarPick() {
  const uint8_t pages = avatarPickPages();
  if (avatarPickPage >= pages) avatarPickPage = (uint8_t)(pages - 1);
  gfx->fillScreen(RGB565_BLACK);
  gfx->fillCircle(CX, CY, 231, UI_BG_DAY);
  uiDrawTextCenter(CX, 24, 36, 260, UIT_MID, UIT_SMALL, AVATARS[pet.avatar % AVATAR_COUNT].name, UI_INK);
  for (int i = 0; i < AVP_PER; i++) {
    const int idx = avatarPickPage * AVP_PER + i;
    if (idx >= AVATAR_COUNT) break;
    const int x = AVP_X0 + (i % AVP_COLS) * AVP_CW, y = AVP_Y0 + (i / AVP_COLS) * AVP_CH;
    const bool mine = idx == pet.avatar % AVATAR_COUNT;
    gfx->fillRoundRect(x + 3, y + 2, AVP_CW - 6, AVP_CH - 4, 10, mine ? UI_WHITE : UI_BG_DAY);
    if (mine) {
      gfx->drawRoundRect(x + 3, y + 2, AVP_CW - 6, AVP_CH - 4, 10, UI_ACCENT);
      gfx->drawRoundRect(x + 4, y + 3, AVP_CW - 8, AVP_CH - 6, 9, UI_ACCENT);
    }
    drawAvatar((uint8_t)idx, x + (AVP_CW - AVATAR_PX * 3) / 2, y + 4, 3);
    uiDrawTextCenter(x + AVP_CW / 2, y + AVP_CH - 17, 14, AVP_CW - 6, UIT_MICRO, UIT_MICRO, AVATARS[idx].name, UI_INK_SOFT);
  }
  // < n/N >
  char pg[12];
  snprintf(pg, sizeof(pg), "%u/%u", avatarPickPage + 1, pages);
  uiDrawTextCenter(CX, AVP_NAV_Y, UI_TAP_MIN, 90, UIT_SMALL, UIT_TINY, pg, UI_INK);
  for (int k = 0; k < 2; k++) {
    const int x = k ? CX + 60 : CX - 60 - AVP_NAV_W;
    gfx->fillRoundRect(x, AVP_NAV_Y, AVP_NAV_W, UI_TAP_MIN, 12, UI_TRACK);
    gfx->drawRoundRect(x, AVP_NAV_Y, AVP_NAV_W, UI_TAP_MIN, 12, UI_INK);
    uiDrawTextCenter(x + AVP_NAV_W / 2, AVP_NAV_Y, UI_TAP_MIN, AVP_NAV_W - 8, UIT_MID, UIT_SMALL, k ? ">" : "<", UI_INK);
  }
  uiDrawBackPill(406);
  uiChrome();
  gfx->flush();
}

// Where a cell and the arrows are, for the test.
int uiAvatarCellX(int i) { return AVP_X0 + (i % AVP_COLS) * AVP_CW + AVP_CW / 2; }
int uiAvatarCellY(int i) { return AVP_Y0 + (i / AVP_COLS) * AVP_CH + AVP_CH / 2; }
int uiAvatarNavX(int dir) { return dir < 0 ? CX - 60 - AVP_NAV_W / 2 : CX + 60 + AVP_NAV_W / 2; }
int uiAvatarNavY() { return AVP_NAV_Y + UI_TAP_MIN / 2; }

static void avatarPickTap(int16_t x, int16_t y) {
  if (y >= AVP_NAV_Y - 4 && y <= AVP_NAV_Y + UI_TAP_MIN + 4) {
    const uint8_t pages = avatarPickPages();
    if (x >= CX - 60 - AVP_NAV_W - 6 && x <= CX - 60 + 6) avatarPickPage = (uint8_t)((avatarPickPage + pages - 1) % pages);
    else if (x >= CX + 60 - 6 && x <= CX + 60 + AVP_NAV_W + 6) avatarPickPage = (uint8_t)((avatarPickPage + 1) % pages);
    else return;
    sfxPlay(SFX_TAP);
    return;
  }
  if (y >= AVP_Y0 && y < AVP_Y0 + (AVP_PER / AVP_COLS) * AVP_CH && x >= AVP_X0 && x < AVP_X0 + AVP_COLS * AVP_CW) {
    const int idx = avatarPickPage * AVP_PER + ((y - AVP_Y0) / AVP_CH) * AVP_COLS + (x - AVP_X0) / AVP_CW;
    if (idx >= AVATAR_COUNT) return;
    pet.avatar = (uint8_t)idx;
    pet.saveNow();
    avatarPickOpen = false;
    sfxPlay(SFX_TAP);
    return;
  }
  if (y > 392) { avatarPickOpen = false; sfxPlay(SFX_TAP); }   // the back band; a miss on a cell does nothing
}

void renderPlayer() {
  gfx->fillScreen(RGB565_BLACK);
  gfx->fillCircle(CX, CY, 231, UI_BG_DAY);
  renderPlayerBadges();

  gfx->setTextColor(UI_INK_SOFT);
  gfx->setTextSize(2);
  gfx->setCursor(CX - strlen(T(S_BACK)) * 6, 392);
  gfx->print(T(S_BACK));
  uiChrome();
  gfx->flush();
}

// The creature screen: today's checklist, and on the rim its medals.
void renderMedals() {
  gfx->fillScreen(RGB565_BLACK);
  gfx->fillCircle(CX, CY, 231, UI_BG_DAY);
  if (medalsPage == 0) renderPlayerGoals();
  else if (medalsPage == 1) renderPlayerMedals();
  else renderPlayerStones();   // fork

  gfx->setTextColor(UI_INK_SOFT);
  gfx->setTextSize(2);
  gfx->setCursor(CX - strlen(T(S_BACK)) * 6, 392);
  gfx->print(T(S_BACK));
  uiChrome();
  gfx->flush();
}

// ---------- reaction test (trains SPEED) ----------
// The third training verb. The bag is a masher and the ball is a juggler, so
// this one is a reaction: a target appears somewhere on the panel and you tap
// it before it expires. The window shrinks as you go, which is what makes it
// read as speed rather than as endurance.
#define SPD_MS 15000UL       // session length
#define SPD_LIFE0 1100       // first target's window, ms
#define SPD_LIFE_MIN 380
#define SPD_R 46             // target radius

void spdSpawn() {
  // Keep the whole target inside the bezel: pick an angle and a radius that
  // leave SPD_R of margin, rather than a square that clips at the corners.
  int ang = random(360);
  int rad = random(150);
  float a = ang * 3.14159f / 180.0f;
  spdX = CX + (int)(cosf(a) * rad);
  spdY = CY + (int)(sinf(a) * rad);
  spdBorn = millis();
}

void startSpeedGame() {
  if (pet.isEgg() || pet.sleeping || pet.ceremony) return;
  spdOpen = true;
  spdUntil = deadlineIn(SPD_MS);
  spdOverUntil = 0;
  spdHits = 0;
  spdMisses = 0;
  spdGain = 0;
  spdNewHi = false;
  spdSpawn();
}

static uint16_t spdLife() {
  int life = SPD_LIFE0 - spdHits * 32;
  return life < SPD_LIFE_MIN ? SPD_LIFE_MIN : life;
}

void spdTap(int16_t x, int16_t y) {
  if (spdOverUntil) return;
  int dx = x - spdX, dy = y - spdY;
  if (dx * dx + dy * dy <= (SPD_R + 14) * (SPD_R + 14)) {
    spdHits++;
    sfxPlay(SFX_TAP);
    spdSpawn();
  }
}

void renderSpeed() {
  uint32_t now = millis();
  drawGameScene();
  bool night = sceneHour() < 6 || sceneHour() >= 20;
  uint16_t ink = night ? UI_INK_NIGHT : UI_INK;

  if (spdOverUntil) {
    if (!deadlinePending(spdOverUntil)) { spdOpen = false; return; }
    char b[24];
    snprintf(b, sizeof(b), T(S_SCORE_FMT), spdHits);
    gfx->setTextColor(ink);
    gfx->setTextSize(4);
    gfx->setCursor(CX - strlen(b) * 12, 150);
    gfx->print(b);
    char g[20];
    snprintf(g, sizeof(g), T(S_SPD_GAIN_FMT), spdGain);
    gfx->setTextColor(UI_BAR_WARN);
    gfx->setTextSize(3);
    gfx->setCursor(CX - strlen(g) * 9, 210);
    gfx->print(g);
    gfx->setTextSize(2);
    if (spdNewHi && spdHits > 0) {
      gfx->setTextColor(UI_BAR_WARN);
      gfx->setCursor(CX - strlen(T(S_NEW_RECORD)) * 6, 256);
      gfx->print(T(S_NEW_RECORD));
    } else {
      char r[20];
      snprintf(r, sizeof(r), T(S_RECORD_FMT), pet.spdHi);
      gfx->setTextColor(ink);
      gfx->setCursor(CX - strlen(r) * 6, 256);
      gfx->print(r);
    }
    gfx->flush();
    return;
  }

  // session over?
  if (!deadlinePending(spdUntil)) {
    spdNewHi = (spdHits > pet.spdHi);
    spdGain = pet.trainSpeed(spdHits);
    sfxPlay(spdNewHi ? SFX_MEDAL : SFX_PLAY);
    spdOverUntil = deadlineIn(3500);
    gfx->flush();
    return;
  }
  // target expired?
  if (now - spdBorn > spdLife()) {
    spdMisses++;
    spdSpawn();
  }

  // the target, shrinking as its window runs out so the urgency is visible
  uint32_t age = now - spdBorn;
  int life = spdLife();
  int r = SPD_R - (int)((uint32_t)SPD_R * age / (life ? life : 1) / 2);
  if (r < 8) r = 8;
  gfx->fillCircle(spdX, spdY, r, UI_BAR_BAD);
  gfx->fillCircle(spdX, spdY, r * 2 / 3, UI_WHITE);
  gfx->fillCircle(spdX, spdY, r / 3, UI_BAR_BAD);

  char b[12];
  snprintf(b, sizeof(b), "%u", spdHits);
  gfx->setTextColor(ink);
  gfx->setTextSize(4);
  gfx->setCursor(CX - strlen(b) * 12, 30);
  gfx->print(b);
  // seconds left
  uint32_t left = (deadlineLeft(spdUntil) + 999) / 1000;
  snprintf(b, sizeof(b), "%us", (unsigned)left);
  gfx->setTextSize(2);
  gfx->setCursor(CX - strlen(b) * 6, 76);
  gfx->print(b);
  gfx->flush();
}

// ===========================================================================
// Fork (ryanstiltz): more training games -- TILT (ATK), RHYTHM
// (SPE), MEMORY (DEF). Drawn only with this firmware's own art: the habitat
// scene, the creature's sprite, the Poke Ball, berry and candy icons, and
// primitives. Rewards and their scaling live in pet.cpp (trainTilt & co).
//
// Touch reaches these on the PRESS, not on release (see handleTouch), the way
// the bag does: rhythm needs the moment of the tap and tilt needs to know a
// finger is being held. A tap in the top band (y < 72) leaves, keeping what was
// earned, exactly as it does in the bag.
// ===========================================================================

// The creature standing in a minigame, the same way the ball game draws it:
// its PMD animation if it has one, the classic sprite if not.
void drawGamePet(int x, int ground, uint8_t act, uint8_t maxS) {
  if (pmd.loaded) {
    if (!pmd.has(act)) act = PMD_IDLE;
    drawPmdAct(act, x, ground, millis(), true, false, maxS);
  } else if (mon.loaded) {
    int s = (mon.h * 2 > 130) ? 1 : 2;
    int w = mon.w * s, h = mon.h * s;
    uint16_t fm = mon.frameMs ? mon.frameMs : 100;
    uint16_t fi = (millis() / fm) % mon.frames;
    const uint8_t *fr = mon.data + (uint32_t)fi * mon.w * mon.h;
    int px = x - w / 2, py = ground - h;
    for (int r = 0; r < mon.h; r++) {
      const uint8_t *row = fr + r * mon.w;
      forRuns(mon.w, [&](int c) { return indexedKey(row[c], false); },
              [&](int c0, int len, int k) { gfx->fillRect(px + c0 * s, py + r * s, len * s, s, mon.pal[k]); });
    }
  }
}

static uint16_t forkInk() {
  return (sceneHour() < 6 || sceneHour() >= 20) ? UI_INK_NIGHT : UI_INK;
}

// The shared results card: score, what the stat gained, and the record. Laid
// out exactly like the bag's and the reaction test's so all the games read the
// same. Returns false once the card has been shown long enough (the caller then
// closes its game).
static bool forkResultCard(uint64_t overUntil, uint16_t score, StrId gainFmt,
                           uint8_t gain, uint16_t gainCol, bool newHi, uint16_t hi) {
  if (!deadlinePending(overUntil)) return false;
  const uint16_t ink = forkInk();
  char b[28];
  snprintf(b, sizeof(b), T(S_SCORE_FMT), score);
  gfx->setTextColor(ink);
  gfx->setTextSize(3);
  gfx->setCursor(CX - strlen(b) * 9, 156);
  gfx->print(b);
  snprintf(b, sizeof(b), T(gainFmt), gain);
  gfx->setTextColor(gainCol);
  gfx->setTextSize(3);
  gfx->setCursor(CX - strlen(b) * 9, 210);
  gfx->print(b);
  // the stat is as high as this individual's IV lets it go: say so, so a
  // small (or zero) gain is not read as a poor session
  if (pet.trainAtCap) uiDrawTextCenter(CX, 236, 18, 300, UIT_SMALL, UIT_TINY, T(S_TRAIN_AT_LIMIT), UI_BAR_WARN);
  gfx->setTextSize(2);
  if (newHi && score > 0) {
    gfx->setTextColor(UI_BAR_WARN);
    gfx->setCursor(CX - strlen(T(S_NEW_RECORD)) * 6, 256);
    gfx->print(T(S_NEW_RECORD));
  } else {
    snprintf(b, sizeof(b), T(S_RECORD_FMT), hi);
    gfx->setTextColor(ink);
    gfx->setCursor(CX - strlen(b) * 6, 256);
    gfx->print(b);
  }
  return true;
}

// Score at the top and a time bar under it, as in the other games.
static void forkHud(uint16_t score, uint64_t until, uint32_t totalMs) {
  const uint16_t ink = forkInk();
  char b[8];
  snprintf(b, sizeof(b), "%u", score);
  gfx->setTextColor(ink);
  gfx->setTextSize(4);
  gfx->setCursor(CX - strlen(b) * 12, 26);
  gfx->print(b);
  if (!totalMs) return;
  uint32_t left = deadlineLeft(until);
  int bw = 200, fw = (int)((uint64_t)bw * left / totalMs);
  gfx->fillRoundRect(CX - bw / 2, 66, bw, 10, 4, UI_TRACK);
  if (fw > 2) gfx->fillRoundRect(CX - bw / 2, 66, fw, 10, 4, left < 5000 ? UI_BAR_WARN : UI_BAR_OK);
}

// The record to beat, small under the score: the endless games have no clock.
static void forkRec(uint16_t hi, int y) {
  char rec[22];
  snprintf(rec, sizeof(rec), T(S_REC_FMT), hi);
  gfx->setTextColor(forkInk());
  gfx->setTextSize(1);
  gfx->setCursor(CX - (int)strlen(rec) * 3, y);
  gfx->print(rec);
}

static void forkHint(StrId s, int y) {
  gfx->setTextColor(forkInk());
  gfx->setTextSize(2);
  gfx->setCursor(CX - (int)strlen(T(s)) * 6, y);
  gfx->print(T(s));
}

#define DEF_GAIN_COL C565(0x4c, 0xa8, 0xe0)

// ---------- TILT (trains ATTACK) ----------
// Roll the Poke Ball around a round plate and into the berries. Tilting the
// device steers it; with no accelerometer (or in the emulator) a held finger
// pulls the ball toward it instead. The first moment of a session takes the
// resting pose as level, since nobody holds a watch perfectly flat.
#define TILT_MS 20000UL
#define TILT_PCX CX
#define TILT_PCY 258
#define TILT_PR 158            // plate radius
#define TILT_BR 16             // ball radius (the 16x16 icon at 2x)
#define TILT_TR 24             // berry radius (at 3x)
#define TILT_CAL_MS 400

uint64_t tiltUntil = 0, tiltOverUntil = 0;
uint16_t tiltScore = 0;
uint8_t tiltGain = 0;
bool tiltNewHi = false;
float tiltBX, tiltBY, tiltVX, tiltVY;
int16_t tiltTX, tiltTY;
uint8_t tiltBerry = 0;          // which berry icon is out
uint32_t tiltStartMs = 0, tiltLastMs = 0, tiltAccAt = 0;
float tiltCalX = 0, tiltCalY = 0, tiltAccX = 0, tiltAccY = 0;
uint16_t tiltCalN = 0;
uint32_t tiltPopAt = 0;
int16_t tiltPopX = 0, tiltPopY = 0;

// Called from the main loop with every accelerometer sample while TILT is open.
// Board frame -> screen frame: the sensor sits rotated 90 degrees on this board,
// so screen-right is -ay and screen-down is +ax; a flipped display turns both.
void tiltFeedAccel(float ax, float ay, uint32_t now) {
  float sx = -ay, sy = ax;
  if (FLIP_SUPPORTED && gFlip180) { sx = -sx; sy = -sy; }
  if (now - tiltStartMs < TILT_CAL_MS) {
    tiltCalX += sx; tiltCalY += sy; tiltCalN++;
    return;
  }
  const float n = tiltCalN ? (float)tiltCalN : 1.0f;
  tiltAccX = sx - tiltCalX / n;
  tiltAccY = sy - tiltCalY / n;
  tiltAccAt = now;
}

static void tiltPlaceBerry() {
  for (int tries = 0; tries < 20; tries++) {
    float a = random(360) * 0.01745329f;
    int r = random(TILT_PR - TILT_TR - 6);
    int x = TILT_PCX + (int)(cosf(a) * r), y = TILT_PCY + (int)(sinf(a) * r);
    int dx = x - (int)tiltBX, dy = y - (int)tiltBY;
    if (dx * dx + dy * dy >= 95 * 95) { tiltTX = x; tiltTY = y; break; }
  }
  tiltBerry = (uint8_t)random(2);
}

void startTiltGame() {
  if (pet.isEgg() || pet.sleeping || pet.ceremony) return;
  tiltOpen = true;
  tiltUntil = deadlineIn(TILT_MS);
  tiltOverUntil = 0;
  tiltScore = 0; tiltGain = 0; tiltNewHi = false;
  tiltBX = TILT_PCX; tiltBY = TILT_PCY; tiltVX = tiltVY = 0;
  tiltStartMs = tiltLastMs = millis();
  tiltCalX = tiltCalY = tiltAccX = tiltAccY = 0; tiltCalN = 0; tiltAccAt = 0;
  tiltPopAt = 0;
  tiltPlaceBerry();
  if (!gStepCounterEnabled) imuSetEnabled(true);   // the step setting may have it off
}

static void tiltFinish() {
  if (tiltOverUntil) return;
  tiltNewHi = tiltScore > pet.tiltHi;
  tiltGain = pet.trainTilt(tiltScore);
  sfxPlay(tiltNewHi && tiltScore ? SFX_MEDAL : SFX_PLAY);
  tiltOverUntil = deadlineIn(3500);
  if (!gStepCounterEnabled) imuSetEnabled(false);
}

void renderTilt() {
  drawGameScene();
  if (tiltOverUntil) {
    if (!forkResultCard(tiltOverUntil, tiltScore, S_STR_GAIN_FMT, tiltGain, UI_BAR_BAD, tiltNewHi, pet.tiltHi))
      tiltOpen = false;
    gfx->flush();
    return;
  }
  if (!deadlinePending(tiltUntil)) { tiltFinish(); gfx->flush(); return; }

  const uint32_t now = millis();
  float dt = (now - tiltLastMs) / 1000.0f;
  tiltLastMs = now;
  if (dt > 0.06f) dt = 0.06f;
  // Steering: a fresh accelerometer sample wins; otherwise a held finger pulls.
  float ax = 0, ay = 0;
  const bool imuLive = tiltAccAt && now - tiltAccAt < 300;
  if (imuLive) {
    ax = tiltAccX * 1100.0f;
    ay = tiltAccY * 1100.0f;
  } else if (gGameTouch) {
    float dx = gGameTX - tiltBX, dy = gGameTY - tiltBY;
    float d = sqrtf(dx * dx + dy * dy);
    if (d > 6) { ax = dx / d * 650.0f; ay = dy / d * 650.0f; }
  }
  tiltVX = (tiltVX + ax * dt) * 0.985f;
  tiltVY = (tiltVY + ay * dt) * 0.985f;
  float sp = sqrtf(tiltVX * tiltVX + tiltVY * tiltVY);
  if (sp > 430) { tiltVX *= 430 / sp; tiltVY *= 430 / sp; }
  tiltBX += tiltVX * dt;
  tiltBY += tiltVY * dt;
  // The plate's rim: put the ball back on it and bounce off, losing half.
  float rx = tiltBX - TILT_PCX, ry = tiltBY - TILT_PCY;
  float rd = sqrtf(rx * rx + ry * ry);
  const float lim = TILT_PR - TILT_BR - 4;
  if (rd > lim) {
    float nx = rx / rd, ny = ry / rd;
    tiltBX = TILT_PCX + nx * lim;
    tiltBY = TILT_PCY + ny * lim;
    float vn = tiltVX * nx + tiltVY * ny;
    if (vn > 0) { tiltVX -= 1.5f * vn * nx; tiltVY -= 1.5f * vn * ny; }
  }
  // Into a berry?
  float bx = tiltBX - tiltTX, by = tiltBY - tiltTY;
  if (bx * bx + by * by < (TILT_BR + TILT_TR - 6) * (TILT_BR + TILT_TR - 6)) {
    tiltScore++;
    sfxPlay(SFX_PLAY);
    tiltPopAt = now; tiltPopX = tiltTX; tiltPopY = tiltTY;
    tiltPlaceBerry();
  }

  // the plate
  const uint16_t ink = forkInk();
  gfx->fillCircle(TILT_PCX, TILT_PCY, TILT_PR, C565(0xe9, 0xdf, 0xc4));
  gfx->drawCircle(TILT_PCX, TILT_PCY, TILT_PR, ink);
  gfx->drawCircle(TILT_PCX, TILT_PCY, TILT_PR - 1, ink);
  gfx->drawCircle(TILT_PCX, TILT_PCY, TILT_PR - 40, C565(0xd6, 0xca, 0xa8));
  gfx->drawCircle(TILT_PCX, TILT_PCY, TILT_PR - 90, C565(0xd6, 0xca, 0xa8));
  // the berry, and a ring where the last one was eaten
  drawMap(tiltBerry ? SPR_ICON_BERRY_G : SPR_ICON_BERRY_B, 16, tiltTX - 24, tiltTY - 24, 3, false);
  if (tiltPopAt && now - tiltPopAt < 260) {
    int r = 18 + (int)((now - tiltPopAt) / 6);
    gfx->drawCircle(tiltPopX, tiltPopY, r, C565(0xff, 0xe7, 0x9f));
  }
  // the ball, with a shadow so it reads as rolling on the plate
  gfx->fillCircle((int)tiltBX + 3, (int)tiltBY + 5, TILT_BR - 2, C565(0xc9, 0xbd, 0x9c));
  drawMap(SPR_ICON_PLAY, 16, (int)tiltBX - TILT_BR, (int)tiltBY - TILT_BR, 2, false);

  forkHud(tiltScore, tiltUntil, TILT_MS);
  if (now - tiltStartMs < 2500) forkHint(S_TILT_HINT, 84);
  gfx->flush();
}

// ---------- RHYTHM (trains SPEED) ----------
// Fork: a three-lane note highway. Notes fall down three lanes onto three
// pads; tap a pad as its note lands. Within 70 ms is PERFECT (2), within 150 ms
// GOOD (1). The 28 notes are a song's own notes: one of the jukebox tunes you
// have unlocked is charted from its two melody channels (rhythm_chart.h:
// further apart early on, closer together later), and each note's pitch picks
// its lane -- low left, high right -- so the lanes follow the tune. It plays
// while you tap if sound is on in Settings; with sound on, the game runs on the
// music's own clock, so the notes stay on what you hear. A tap in a lane with
// nothing near costs nothing.
#define RHY_NOTES 28
#define RHY_FIRST_MS 1800      // no note lands sooner than this into the song
#define RHY_APPROACH 1300      // how long a note takes to fall to its pad
#define RHY_PERFECT_MS 70
#define RHY_GOOD_MS 150
#define RHY_AUDIO_LAG 60       // the codec's queue: a note is heard this long after it is made
#define RHY_LANES 3
#define RHY_LANE_DX 96         // lane centres: CX - 96, CX, CX + 96
#define RHY_TOP 118            // where the notes appear
#define RHY_HIT_Y 352          // the pads
#define RHY_PAD_R 34
#define RHY_NOTE_R 22
#define RHY_FAR 14              // the highway's far end starts this far above RHY_TOP

uint64_t rhyOverUntil = 0;
uint32_t rhyAt[RHY_NOTES];      // when each note lands, ms into the song
uint8_t rhyJudged[RHY_NOTES];   // 0 pending, 1 miss, 2 good, 3 perfect
uint8_t rhyLane[RHY_NOTES];     // 0 left (low) .. 2 right (high)
uint32_t rhyPadAt[RHY_LANES];   // when each pad was last pressed, for its flash
uint8_t rhyFlashLane = 1;
uint16_t rhyScore = 0;
uint8_t rhyGain = 0, rhyCombo = 0;
bool rhyNewHi = false;
uint32_t rhyStartMs = 0, rhyFlashAt = 0;
uint8_t rhyFlash = 0;           // the last judgement, for the text under the target
uint8_t rhyTrack = TUNE_ROUTE1, rhyPrevTrack = 0xFF;
bool rhyMusic = false, rhyHeard = false;
int32_t rhyLastEl = 0;
uint32_t rhyLastMs = 0;

static int rhyLaneX(int l) { return CX + (l - 1) * RHY_LANE_DX; }
static const uint16_t RHY_LANE_COL[RHY_LANES] = { C565(0x4c, 0xb0, 0x5a), C565(0xe0, 0x4a, 0x4a), C565(0xf2, 0xb8, 0x22) };

// A lane for each note from its pitch: the tune's lowest third left, its
// highest third right. If the tune sits on too few pitches for that to spread
// the notes out (a lane with under a sixth of them), go by rank instead, so all
// three lanes are used. Filler beats (no pitch) step round the lanes.
static void rhyAssignLanes(const uint16_t *f, uint8_t fromTune) {
  uint16_t s[RHY_NOTES];
  uint8_t n = fromTune;
  for (uint8_t i = 0; i < n; i++) s[i] = f[i];
  for (uint8_t i = 1; i < n; i++)
    for (uint8_t k = i; k > 0 && s[k - 1] > s[k]; k--) { uint16_t t = s[k]; s[k] = s[k - 1]; s[k - 1] = t; }
  uint8_t cnt[RHY_LANES] = { 0, 0, 0 };
  if (n) {
    const uint16_t t1 = s[n / 3], t2 = s[(2 * n) / 3];
    for (uint8_t i = 0; i < n; i++) {
      rhyLane[i] = f[i] < t1 ? 0 : f[i] < t2 ? 1 : 2;
      cnt[rhyLane[i]]++;
    }
    if (cnt[0] < n / 6 || cnt[1] < n / 6 || cnt[2] < n / 6) {
      for (uint8_t i = 0; i < n; i++) {   // rank: notes below, plus equal ones earlier
        uint8_t r = 0;
        for (uint8_t k = 0; k < n; k++) if (f[k] < f[i] || (f[k] == f[i] && k < i)) r++;
        rhyLane[i] = (uint8_t)(r * RHY_LANES / n);
      }
    }
  }
  static const uint8_t STEP[4] = { 1, 0, 1, 2 };
  for (uint8_t i = n; i < RHY_NOTES; i++) rhyLane[i] = STEP[i % 4];
}

// The tune: any unlocked one but the victory fanfare, which is too short.
static uint8_t rhyPickTrack() {
  uint8_t pool[TUNE_COUNT], n = 0;
  for (uint8_t t = 0; t < TUNE_COUNT; t++)
    if (t != TUNE_WIN && pet.tuneUnlocked(t)) pool[n++] = t;
  return n ? pool[random(n)] : TUNE_ROUTE1;
}

// Where the song is, in ms: the music's clock while it sounds, else wall time.
static int32_t rhyEl() {
  const uint32_t now = millis();
  if (rhyMusic) {
    const int32_t m = audioMusicMs();
    if (m >= 0) {
      rhyHeard = true;
      rhyLastEl = m - RHY_AUDIO_LAG;
      rhyLastMs = now;
      return rhyLastEl;
    }
    if (!rhyHeard && now - rhyStartMs < 500) return -RHY_AUDIO_LAG;   // the audio task is about to start it
    // It never started, or something stopped it: carry on by the clock from here.
    rhyMusic = false;
    rhyStartMs = now - (uint32_t)(rhyHeard ? rhyLastEl + (int32_t)(now - rhyLastMs) : 0);
  }
  return (int32_t)(now - rhyStartMs);
}

static void rhyStopMusic() {
  if (!rhyMusic && !rhyHeard) return;
  rhyMusic = rhyHeard = false;
  audioMusic(MUS_NONE);
  if (rhyPrevTrack != 0xFF) audioPlayTrack(rhyPrevTrack);   // put the jukebox back on
}

void startRhythmGame() {
  if (pet.isEgg() || pet.sleeping || pet.ceremony) return;
  rhyOpen = true;
  rhyOverUntil = 0;
  rhyScore = 0; rhyGain = 0; rhyCombo = 0; rhyNewHi = false; rhyFlashAt = 0;
  rhyTrack = rhyPickTrack();
  {
    uint16_t f[RHY_NOTES];
    rhyAssignLanes(f, audioChart(rhyTrack, rhyAt, RHY_NOTES, RHY_FIRST_MS, f));
  }
  for (int i = 0; i < RHY_NOTES; i++) rhyJudged[i] = 0;
  for (int l = 0; l < RHY_LANES; l++) rhyPadAt[l] = 0;
  rhyPrevTrack = audioCurrentTrack();
  rhyMusic = audioEnabled() && audioVolume() > 0;
  rhyHeard = false;
  if (rhyMusic) audioPlayTrack(rhyTrack);
  rhyStartMs = rhyLastMs = millis();
  rhyLastEl = 0;
}

static void rhyFinish() {
  if (rhyOverUntil) return;
  rhyStopMusic();
  rhyNewHi = rhyScore > pet.rhyHi;
  rhyGain = pet.trainRhythm(rhyScore);
  sfxPlay(rhyNewHi && rhyScore ? SFX_MEDAL : SFX_PLAY);
  rhyOverUntil = deadlineIn(3500);
}

static void rhyJudge(int i, uint8_t j, uint32_t now) {
  rhyJudged[i] = j;
  rhyFlash = j;
  rhyFlashLane = rhyLane[i];
  rhyFlashAt = now;
  if (j >= 2) { rhyScore += j - 1; rhyCombo++; }
  else rhyCombo = 0;
}

// Which lane a tap is in: the screen in three columns, so a pad is easy to hit.
int rhyLaneAt(int16_t x) { return x < CX - RHY_LANE_DX / 2 ? 0 : x > CX + RHY_LANE_DX / 2 ? 2 : 1; }

void rhyTap(int16_t x, int16_t) {
  if (rhyOverUntil) return;
  const uint32_t now = millis();
  const int32_t el = rhyEl();
  const int lane = rhyLaneAt(x);
  rhyPadAt[lane] = now ? now : 1;
  // The nearest note in that lane still waiting, if close enough to be what was meant.
  int best = -1;
  int32_t bestD = RHY_GOOD_MS + 1;
  for (int i = 0; i < RHY_NOTES; i++) {
    if (rhyJudged[i] || rhyLane[i] != lane) continue;
    int32_t d = el - (int32_t)rhyAt[i];
    if (d < 0) d = -d;
    if (d < bestD) { bestD = d; best = i; }
  }
  if (best < 0) return;   // a tap between notes costs nothing
  const bool perfect = bestD <= RHY_PERFECT_MS;
  rhyJudge(best, perfect ? 3 : 2, now);
  // An effect takes the melody voice and holds the song up, so with the music
  // playing the song is the feedback; the effects are for playing in silence.
  if (!rhyMusic) sfxPlay(perfect ? SFX_PLAY : SFX_TAP);
}

void renderRhythm() {
  drawGameScene();
  if (rhyOverUntil) {
    if (!forkResultCard(rhyOverUntil, rhyScore, S_SPD_GAIN_FMT, rhyGain, UI_BAR_WARN, rhyNewHi, pet.rhyHi))
      rhyOpen = false;
    gfx->flush();
    return;
  }
  const uint32_t now = millis();
  const int32_t el = rhyEl();
  for (int i = 0; i < RHY_NOTES; i++)
    if (!rhyJudged[i] && el > (int32_t)rhyAt[i] + RHY_GOOD_MS) { rhyJudge(i, 1, now); }
  if (rhyJudged[RHY_NOTES - 1]) { rhyFinish(); gfx->flush(); return; }

  const uint16_t ink = forkInk();
  // the highway: three lanes on a dark band, the pads at the bottom
  const int hwHalf = RHY_LANE_DX * 3 / 2;
  for (int y = RHY_TOP - RHY_FAR; y < RHY_HIT_Y; y += 2) {
    const float t = (float)(y - (RHY_TOP - RHY_FAR)) / (RHY_HIT_Y - RHY_TOP + RHY_FAR);   // narrower far away
    const int hw = (int)(hwHalf * (0.72f + 0.28f * t));
    gfx->drawFastHLine(CX - hw, y, 2 * hw, C565(0x24, 0x22, 0x30));
    gfx->drawFastHLine(CX - hw, y + 1, 2 * hw, C565(0x24, 0x22, 0x30));
    if ((y / 2) % 2 == 0) for (int k = -1; k <= 1; k += 2) gfx->fillRect(CX + k * hw / 3, y, 1, 1, C565(0x60, 0x5c, 0x74));
  }
  gfx->fillRect(CX - hwHalf, RHY_HIT_Y - 2, 2 * hwHalf, 4, UI_WHITE);   // the strike line
  // the pads: a ring in the lane's colour, lit for a moment when pressed
  for (int l = 0; l < RHY_LANES; l++) {
    const int x = rhyLaneX(l);
    const bool lit = rhyPadAt[l] && now - rhyPadAt[l] < 140;
    gfx->fillCircle(x, RHY_HIT_Y, RHY_PAD_R, lit ? RHY_LANE_COL[l] : C565(0x24, 0x22, 0x30));
    gfx->drawCircle(x, RHY_HIT_Y, RHY_PAD_R, RHY_LANE_COL[l]);
    gfx->drawCircle(x, RHY_HIT_Y, RHY_PAD_R - 1, RHY_LANE_COL[l]);
    gfx->drawCircle(x, RHY_HIT_Y, RHY_PAD_R - 2, RHY_LANE_COL[l]);
    gfx->drawCircle(x, RHY_HIT_Y, RHY_PAD_R - 10, lit ? UI_WHITE : RHY_LANE_COL[l]);
  }
  // the notes, falling: the nearest drawn last so it is on top
  for (int i = RHY_NOTES - 1; i >= 0; i--) {
    if (rhyJudged[i]) continue;
    const int32_t until = (int32_t)rhyAt[i] - el;
    if (until > RHY_APPROACH) continue;
    const int y = RHY_HIT_Y - (int)((int32_t)(RHY_HIT_Y - RHY_TOP) * until / RHY_APPROACH);
    const float t = (float)(y - (RHY_TOP - RHY_FAR)) / (RHY_HIT_Y - RHY_TOP + RHY_FAR);
    const int x = CX + (int)((rhyLaneX(rhyLane[i]) - CX) * (0.72f + 0.28f * (t > 1 ? 1 : t)));
    const int r = RHY_NOTE_R - 6 + (int)(6 * (t > 1 ? 1 : t));
    gfx->fillCircle(x, y, r, RHY_LANE_COL[rhyLane[i]]);
    gfx->drawCircle(x, y, r, UI_WHITE);
    gfx->fillCircle(x - r / 3, y - r / 3, r / 4, UI_WHITE);   // a shine
  }
  // the judgement, over the lane it was in, and the combo
  if (rhyFlashAt && now - rhyFlashAt < 450) {
    StrId s = rhyFlash == 3 ? S_RHY_PERFECT : rhyFlash == 2 ? S_RHY_GOOD : S_RHY_MISS;
    uint16_t c = rhyFlash == 3 ? UI_BAR_OK : rhyFlash == 2 ? UI_BAR_WARN : UI_BAR_BAD;
    uiDrawTextCenter(rhyLaneX(rhyFlashLane), RHY_HIT_Y + RHY_PAD_R + 6, 24, 120, UIT_SMALL, UIT_TINY, T(s), c);
  }
  if (rhyCombo >= 3) {
    char b[12];
    snprintf(b, sizeof(b), "x%u", rhyCombo);
    uiDrawTextCenter(CX + 96, 30, 24, 80, UIT_SMALL, UIT_TINY, b, ink);   // beside the score
  }
  // the creature, beside the highway, hops on every note
  {
    int hop = 0;
    for (int i = 0; i < RHY_NOTES; i++) {
      const int32_t d = el - (int32_t)rhyAt[i];
      if (d >= -120 && d <= 120) { hop = 12 - (int)(d < 0 ? -d : d) * 12 / 120; break; }
    }
    drawGamePet(56, 300 - hop, PMD_IDLE, 2);
  }

  // progress instead of a clock: how many notes are left
  int done = 0;
  for (int i = 0; i < RHY_NOTES; i++) if (rhyJudged[i]) done++;
  forkHud(rhyScore, 0, 0);
  int bw = 200, fw = bw * (RHY_NOTES - done) / RHY_NOTES;
  gfx->fillRoundRect(CX - bw / 2, 66, bw, 10, 4, UI_TRACK);
  if (fw > 2) gfx->fillRoundRect(CX - bw / 2, 66, fw, 10, 4, UI_BAR_OK);
  // the song, with a note glyph drawn rather than relying on the font
  {
    const char *nm = tuneName(rhyTrack);
    const int w = (int)strlen(nm) * 6 + 16, x0 = CX - w / 2;
    gfx->fillCircle(x0 + 3, 92, 3, ink);
    gfx->fillRect(x0 + 5, 82, 2, 10, ink);
    gfx->fillRect(x0 + 5, 82, 6, 2, ink);
    gfx->setTextColor(ink);
    gfx->setTextSize(1);
    gfx->setCursor(x0 + 16, 86);
    gfx->print(nm);
  }
  if (el < (int32_t)rhyAt[0] - 300) forkHint(S_RHY_HINT, RHY_HIT_Y + RHY_PAD_R + 10);
  gfx->flush();
}

// ---------- MEMORY (trains DEFENCE) ----------
// The colour-sequence game this firmware shipped before the type quiz replaced
// it (commit 2d920c9), brought back as a trainer. Four pads flash a sequence and
// you repeat it; one more step each round, so the score IS the longest sequence
// remembered. Its record is the memoHi the checkpoint still carries.
#define SEQ_PADS 4
#define SEQ_MAX 16
#define SEQ_FLASH_MS 420
#define SEQ_GAP_MS 180
#define SEQ_R 62
#define SEQ_RING 116
#define SEQ_INPUT_MS 4000

uint64_t seqOverUntil = 0;
uint8_t seqSeq[SEQ_MAX];
uint8_t seqLen = 0, seqAt = 0, seqShowAt = 0, seqBest = 0, seqGain = 0;
bool seqShowing = false, seqGapOn = false, seqWrong = false, seqNewHi = false;
uint32_t seqStepUntil = 0, seqDeadline = 0;
int8_t seqLit = -1;

void seqPadPos(int i, int *cx, int *cy) {
  const float a = (-90.0f + 90.0f * (float)i) * 0.01745329f;
  if (cx) *cx = CX + (int)(cosf(a) * SEQ_RING);
  if (cy) *cy = CY + (int)(sinf(a) * SEQ_RING);
}
int seqPadAt(int16_t x, int16_t y) {
  for (int i = 0; i < SEQ_PADS; i++) {
    int px, py;
    seqPadPos(i, &px, &py);
    const int dx = x - px, dy = y - py;
    if (dx * dx + dy * dy <= SEQ_R * SEQ_R) return i;
  }
  return -1;
}
static uint16_t seqPadColour(int i) {
  static const uint16_t C[SEQ_PADS] = {
    C565(0xe0, 0x5a, 0x5a), C565(0x4c, 0xa8, 0xe0),
    C565(0x5c, 0xc0, 0x6a), C565(0xe8, 0xc0, 0x4a),
  };
  return C[i % SEQ_PADS];
}

static void seqNextRound() {
  if (seqLen < SEQ_MAX) seqSeq[seqLen++] = (uint8_t)random(SEQ_PADS);
  seqAt = 0;
  seqShowAt = 0;
  seqShowing = true;
  seqGapOn = true;
  seqLit = -1;
  seqStepUntil = millis() + SEQ_GAP_MS * 2;
}

void startMemoryGame() {
  if (pet.isEgg() || pet.sleeping || pet.ceremony) return;
  seqOpen = true;
  seqOverUntil = 0;
  seqLen = 0; seqBest = 0; seqWrong = false; seqNewHi = false; seqGain = 0;
  seqDeadline = 0;
  seqNextRound();
}

static void seqFinish() {
  if (seqOverUntil) return;
  seqNewHi = seqBest > pet.memoHi;
  seqGain = pet.trainMemory(seqBest);
  sfxPlay(seqNewHi && seqBest ? SFX_MEDAL : SFX_LEVEL);
  seqOverUntil = deadlineIn(3500);
}

void seqTap(int16_t x, int16_t y) {
  if (seqOverUntil || seqShowing) return;
  const int pad = seqPadAt(x, y);
  if (pad < 0) return;
  seqLit = pad;
  seqStepUntil = millis() + 160;
  if (seqSeq[seqAt] != (uint8_t)pad) {
    seqWrong = true;
    sfxPlay(SFX_DENY);
    seqFinish();
    return;
  }
  sfxPlay(SFX_TAP);
  seqAt++;
  seqDeadline = millis() + SEQ_INPUT_MS;
  if (seqAt >= seqLen) {
    if (seqLen > seqBest) seqBest = seqLen;
    if (seqLen >= SEQ_MAX) { seqFinish(); return; }
    sfxPlay(SFX_PLAY);
    seqNextRound();
  }
}

void renderMemory() {
  const uint32_t now = millis();
  drawGameScene();
  if (seqOverUntil) {
    if (!forkResultCard(seqOverUntil, seqBest, S_DEF_GAIN_FMT, seqGain, DEF_GAIN_COL, seqNewHi, pet.memoHi))
      seqOpen = false;
    gfx->flush();
    return;
  }
  if (seqShowing) {
    if ((int32_t)(now - seqStepUntil) >= 0) {
      if (seqGapOn) {
        if (seqShowAt >= seqLen) {
          seqShowing = false;
          seqLit = -1;
          seqDeadline = now + SEQ_INPUT_MS;
        } else {
          seqLit = seqSeq[seqShowAt];
          seqGapOn = false;
          seqStepUntil = now + SEQ_FLASH_MS;
        }
      } else {
        seqLit = -1;
        seqShowAt++;
        seqGapOn = true;
        seqStepUntil = now + SEQ_GAP_MS;
      }
    }
  } else {
    if (seqLit >= 0 && (int32_t)(now - seqStepUntil) >= 0) seqLit = -1;
    // Running out of patience ends the session rather than counting as wrong,
    // so putting the device down mid-round still banks what was earned.
    if (seqDeadline && (int32_t)(now - seqDeadline) >= 0) { seqFinish(); gfx->flush(); return; }
  }

  const uint16_t ink = forkInk();
  for (int i = 0; i < SEQ_PADS; i++) {
    int px, py;
    seqPadPos(i, &px, &py);
    const bool lit = (seqLit == i);
    const uint16_t base = seqPadColour(i);
    gfx->fillCircle(px, py, SEQ_R, lit ? UI_WHITE : base);
    if (lit) gfx->fillCircle(px, py, SEQ_R - 10, base);
    gfx->drawCircle(px, py, SEQ_R, ink);
    gfx->drawCircle(px, py, SEQ_R - 1, ink);
  }
  char c[10];
  snprintf(c, sizeof(c), "%u", seqShowing ? seqLen : seqAt);
  gfx->setTextColor(seqWrong ? UI_BAR_BAD : ink);
  gfx->setTextSize(4);
  gfx->setCursor(CX - strlen(c) * 12, CY - 16);
  gfx->print(c);
  forkHint(seqShowing ? S_SEQ_WATCH : S_SEQ_GO, 18);
  char rec[22];
  snprintf(rec, sizeof(rec), T(S_REC_FMT), pet.memoHi);
  gfx->setTextSize(1);
  gfx->setCursor(CX - (int)strlen(rec) * 3, 40);
  gfx->print(rec);
  gfx->flush();
}

// ===========================================================================
// Fork (ryanstiltz): the second batch -- BRACE (DEF), SUMO and STRIKE (ATK),
// CATCH (SPE), BALANCE (DEF). Art is in minigame_art.h, generated by
// tools/gen_minigame_art.py: an original full-screen background per game (day
// and night) and a few sprites in the firmware's own palette.
// ===========================================================================

// Each game's background, cached as a full frame so every frame is a single
// copy rather than ~24k pixel runs. Built when the game opens or the hour
// crosses into night; drawn directly if the cache cannot be allocated.
static uint16_t *gMgBgCache = nullptr;
static int8_t gMgBgFor = -1;   // bg * 2 + night, -1 for none
static void mgBgDraw(const MgBack &b, uint16_t *dst) {
  for (int y = 0; y < MG_BG_W; y++) {
    const uint8_t *row = b.idx + y * MG_BG_W;
    for (int x = 0; x < MG_BG_W; x++) {
      const uint16_t c = b.pal[row[x]];
      // 3x, offset by one so the 468-wide image is centred on 466
      for (int dy = 0; dy < 3; dy++) {
        const int yy = y * 3 + dy - 1;
        if (yy < 0 || yy >= LCD_HEIGHT) continue;
        for (int dx = 0; dx < 3; dx++) {
          const int xx = x * 3 + dx - 1;
          if (xx < 0 || xx >= LCD_WIDTH) continue;
          if (dst) dst[yy * LCD_WIDTH + xx] = c;
        }
      }
      if (!dst) gfx->fillRect(x * 3 - 1, y * 3 - 1, 3, 3, c);
    }
  }
}
void drawForkBg(uint8_t bg) {
  const bool night = sceneHour() < 6 || sceneHour() >= 20;
  const MgBack &b = MG_BACKS[bg][night ? 1 : 0];
  const int8_t key = (int8_t)(bg * 2 + (night ? 1 : 0));
  if (!gMgBgCache) gMgBgCache = (uint16_t *)saveAlloc((size_t)LCD_WIDTH * LCD_HEIGHT * 2);
  uint16_t *fb = gfx->getFramebuffer();
  if (!gMgBgCache || !fb) { mgBgDraw(b, nullptr); return; }
  if (gMgBgFor != key) { mgBgDraw(b, gMgBgCache); gMgBgFor = key; }
  memcpy(fb, gMgBgCache, (size_t)LCD_WIDTH * LCD_HEIGHT * 2);
}

// A second creature on screen (the sumo opponent), drawn like the player's.
static PmdMon gSumoMon;
void drawGameMon(PmdMon &m, int x, int ground, uint8_t act, uint8_t maxS) {
  if (!m.loaded) return;
  if (!m.has(act)) act = PMD_IDLE;
  drawPmdActM(m, act, x, ground, millis(), true, false, maxS);
}

static void forkLives(uint8_t lives, uint8_t of, int y) {
  for (int i = 0; i < of; i++) {
    const int x = CX - (of - 1) * 14 + i * 28;
    if (i < lives) gfx->fillCircle(x, y, 6, UI_BAR_BAD);
    else gfx->drawCircle(x, y, 6, UI_TRACK);
  }
}

// Shared accelerometer start/stop for the games that tilt (TILT, BALANCE).
static void forkAccelBegin() {
  tiltStartMs = millis();
  tiltCalX = tiltCalY = tiltAccX = tiltAccY = 0; tiltCalN = 0; tiltAccAt = 0;
  if (!gStepCounterEnabled) imuSetEnabled(true);
}
static void forkAccelEnd() {
  if (!gStepCounterEnabled) imuSetEnabled(false);
}

// ---------- BRACE (trains DEFENCE) ----------
// Rocks fall, and they come faster and more often as the session goes on. Hold
// a finger down to harden -- the creature turns to stone -- as a rock lands on
// it. Hardening drains a stamina bar; let go and it refills, and running it dry
// means letting go before you can brace again. Every rock falls straight onto
// the creature, faster and closer together as the session goes on, so the
// game is timing: harden just as each one lands and let go in between to keep
// stamina. A rock braced is 1, a brace started just before impact is 2; three
// rocks taken and it is over.
#define BRACE_MS 30000UL
#define BRACE_LIVES 3
#define BRACE_ROCKS 8
#define BRACE_PET_Y 394
#define BRACE_HIT_Y 290
#define BRACE_PERFECT_MS 260

struct BraceRock { float y; int16_t x; bool live; bool aimed; };
uint64_t braceUntil = 0, braceOverUntil = 0;
BraceRock braceRock[BRACE_ROCKS];
uint16_t braceScore = 0;
uint8_t braceGain = 0, braceLives = 0;
bool braceNewHi = false, braced = false, braceTired = false;
float braceStam = 1.0f;
uint32_t braceStartMs = 0, braceLastMs = 0, braceNextAt = 0, braceSince = 0;
uint32_t braceHurtAt = 0, braceSparkAt = 0, braceDustAt = 0;
int16_t braceDustX = 0, braceDustY = 0;

void startBraceGame() {
  if (pet.isEgg() || pet.sleeping || pet.ceremony) return;
  braceOpen = true;
  braceUntil = deadlineIn(BRACE_MS);
  braceOverUntil = 0;
  braceScore = 0; braceGain = 0; braceNewHi = false;
  braceLives = BRACE_LIVES; braced = braceTired = false; braceStam = 1.0f;
  for (int i = 0; i < BRACE_ROCKS; i++) braceRock[i].live = false;
  braceStartMs = braceLastMs = millis();
  braceNextAt = braceStartMs + 1200;
  braceHurtAt = braceSparkAt = braceDustAt = 0;
}

static void braceFinish() {
  if (braceOverUntil) return;
  braceNewHi = braceScore > pet.braceHi;
  braceGain = pet.trainBrace(braceScore);
  sfxPlay(braceNewHi && braceScore ? SFX_MEDAL : SFX_PLAY);
  braceOverUntil = deadlineIn(3500);
}

static void braceDust(int x, int y, uint32_t now) { braceDustX = x; braceDustY = y; braceDustAt = now; }

void renderBrace() {
  drawForkBg(MG_BG_QUARRY);
  if (braceOverUntil) {
    if (!forkResultCard(braceOverUntil, braceScore, S_DEF_GAIN_FMT, braceGain, DEF_GAIN_COL, braceNewHi, pet.braceHi))
      braceOpen = false;
    gfx->flush();
    return;
  }
  if (!deadlinePending(braceUntil) || braceLives == 0) { braceFinish(); gfx->flush(); return; }

  const uint32_t now = millis();
  const uint32_t el = now - braceStartMs;
  float dt = (now - braceLastMs) / 1000.0f;
  braceLastMs = now;
  if (dt > 0.06f) dt = 0.06f;
  // The ramp: rocks fall 210 -> ~570 px/s and arrive every 1.5 s -> 0.42 s.
  const float speed = 210.0f + el * 0.012f;
  const uint32_t gap = el < 30000 ? 1500 - el * 36 / 1000 : 420;

  // bracing and stamina
  const bool want = gGameTouch && gGameTY >= 72;
  if (!want) braceTired = false;
  const bool nowBraced = want && !braceTired && braceStam > 0;
  if (nowBraced && !braced) braceSince = now;
  braced = nowBraced;
  if (braced) {
    braceStam -= dt / 2.2f;
    if (braceStam <= 0) { braceStam = 0; braceTired = true; braced = false; }
  } else {
    braceStam += dt / 1.6f;
    if (braceStam > 1) braceStam = 1;
  }

  if (now >= braceNextAt) {
    braceNextAt = now + gap;
    for (int i = 0; i < BRACE_ROCKS; i++) {
      if (braceRock[i].live) continue;
      BraceRock &r = braceRock[i];
      r.aimed = true;   // fork: every rock lands on the creature
      r.x = CX;
      r.y = 70; r.live = true;
      break;
    }
  }
  for (int i = 0; i < BRACE_ROCKS; i++) {
    BraceRock &r = braceRock[i];
    if (!r.live) continue;
    r.y += speed * dt;
    if (r.aimed && r.y >= BRACE_HIT_Y) {
      r.live = false;
      braceDust(r.x, BRACE_HIT_Y, now);
      if (braced) {
        const bool perfect = now - braceSince <= BRACE_PERFECT_MS;
        braceScore += perfect ? 2 : 1;
        if (perfect) braceSparkAt = now;
        sfxPlay(perfect ? SFX_SUPER : SFX_HIT);
      } else {
        braceLives--;
        braceHurtAt = now;
        sfxPlay(SFX_DENY);
      }
    } else if (!r.aimed && r.y >= 368) {
      r.live = false;
      braceDust(r.x, 368, now);
    }
  }

  for (int i = 0; i < BRACE_ROCKS; i++)
    if (braceRock[i].live) drawMap(SPR_MG_ROCK, 16, braceRock[i].x - 24, (int)braceRock[i].y - 24, 3, false);
  const bool hurt = braceHurtAt && now - braceHurtAt < 700;
  if (!(hurt && ((now / 90) & 1))) {
    gPmdStone = braced;
    drawGamePet(CX, BRACE_PET_Y, hurt ? PMD_HURT : (braced ? PMD_SIT : PMD_IDLE), 3);
    gPmdStone = false;
  }
  if (braceDustAt && now - braceDustAt < 320) {
    const uint32_t a = now - braceDustAt;
    drawMap(SPR_MG_DUST[a < 90 ? 0 : a < 190 ? 1 : 2], 16, braceDustX - 24, braceDustY - 24, 3, false);
  }
  if (braceSparkAt && now - braceSparkAt < 420)
    drawMap(SPR_MG_SPARK[((now - braceSparkAt) / 110) & 1], 16, CX + 50, BRACE_HIT_Y - 30, 3, false);

  forkHud(braceScore, braceUntil, BRACE_MS);
  // stamina, blue -- red while it is spent and the finger has not let go
  const int bw = 160, fw = (int)((bw - 4) * braceStam);
  gfx->fillRoundRect(CX - bw / 2, 84, bw, 10, 4, UI_TRACK);
  if (fw > 2) gfx->fillRoundRect(CX - bw / 2 + 2, 86, fw, 6, 3, braceTired ? UI_BAR_BAD : DEF_GAIN_COL);
  forkLives(braceLives, BRACE_LIVES, 108);
  if (el < 2500) forkHint(S_BRACE_HINT, 124);
  gfx->flush();
}

// ---------- SUMO (trains ATTACK) ----------
// Shove an opponent off the clay ring. The rules are in sumo.h: a tap pushes
// and costs a set amount of stamina (nothing drains between taps); a finger
// held down braces, so the opponent's pushes barely move you, but drains
// stamina while held; a side that runs dry refills on its own while the other
// carries on. How far a push goes comes from ATTACK and how much stamina from
// HP, each against the opponent's, so an equal opponent is a fair fight and a
// stronger one has to be out-played: brace its surges, and drive it out while
// it is spent. The opponent is one of your own creatures (party or box) or a
// wild Fighting type near your level. Best of three; a round still on after
// SUMO_ROUND_MS goes to whoever is ahead. What a round is worth scales with how
// strong the opponent is (sumoWorth, 0.5x..2x).
#define SUMO_RX 170              // contact this far out puts someone off the ring
#define SUMO_Y 336               // where both stand
#define SUMO_INTRO_MS 1300
#define SUMO_GO_MS 700           // PUSH! flashes this long as a round opens
#define SUMO_OUT_MS 1400
enum : uint8_t { SUMO_INTRO, SUMO_FIGHT, SUMO_DONE };

uint64_t sumoOverUntil = 0;
float sumoP = 0, sumoRatio = 1, sumoPts = 0;   // sumoRatio: the opponent's worth
uint8_t sumoWins = 0, sumoLosses = 0, sumoPhase = 0, sumoGain = 0;
bool sumoNewHi = false, sumoWonRound = false, sumoTimeUp = false;
uint16_t sumoPoints = 0, sumoFoeAtk = 1, sumoFoeHp = 1;
uint32_t sumoPhaseAt = 0, sumoLastMs = 0, sumoTapAt = 0, sumoDownAt = 0, sumoFoeHitAt = 0;
char sumoName[16] = "";
SumoSide sumoYou, sumoFoe;
SumoFoeAI sumoAI;

// Every Fighting type in the dex, found once.
static int16_t sumoFighters[160];
static uint8_t sumoFighterN = 0;
static bool sumoFightersFound = false;

static bool sumoTakeOpponent(const PartyMon &m) {
  if (m.empty() || !gSumoMon.load(m.dex, m.shiny)) return false;
  sumoFoeAtk = party.atkOf(m);
  sumoFoeHp = party.vitOf(m);
  sumoRatio = sumoWorth(pet.atkStat(), sumoFoeAtk, pet.vitStat(), sumoFoeHp);
  strncpy(sumoName, m.nick[0] ? m.nick : DEX_TBL[m.dex].name, sizeof(sumoName) - 1);
  sumoName[sizeof(sumoName) - 1] = 0;
  return true;
}

static void sumoPickOpponent() {
  // From your collection half the time, if you have one.
  int n = 0;
  for (int i = 0; i < PARTY_SLOTS; i++) if (!party.slots[i].empty()) n++;
  const bool box = party.box.data() != nullptr;
  if (box) for (int i = 0; i < BOX_SLOTS; i++) if (!party.box[i].empty()) n++;
  if (n && random(2)) {
    int k = random(n);
    for (int i = 0; i < PARTY_SLOTS; i++)
      if (!party.slots[i].empty() && k-- == 0 && sumoTakeOpponent(party.slots[i])) return;
    if (box) for (int i = 0; i < BOX_SLOTS && k >= 0; i++)
      if (!party.box[i].empty() && k-- == 0 && sumoTakeOpponent(party.box[i])) return;
  }
  // Otherwise a wild Fighting type near your level, whose sprite is on the card.
  if (!sumoFightersFound) {
    sumoFightersFound = true;
    for (int d = 1; d <= DEX_COUNT && sumoFighterN < 160; d++)
      if (DEX_TBL[d].type1 == T_FIGHTING || DEX_TBL[d].type2 == T_FIGHTING) sumoFighters[sumoFighterN++] = d;
  }
  for (int tries = 0; tries < 10 && sumoFighterN; tries++) {
    PartyMon m;
    m.dex = sumoFighters[random(sumoFighterN)];
    int lv = (int)pet.level() + (int)random(-3, 4);
    m.level = (uint16_t)(lv < 1 ? 1 : lv > 100 ? 100 : lv);
    m.ivAtk = (uint8_t)random(32);
    m.ivHp = (uint8_t)random(32);
    m.trAtk = (uint8_t)random(41);
    if (sumoTakeOpponent(m)) return;
  }
  // No sprite found at all: an even match against nobody in particular.
  sumoFoeAtk = pet.atkStat();
  sumoFoeHp = pet.vitStat();
  sumoRatio = 1;
  strncpy(sumoName, "???", sizeof(sumoName));
}

static void sumoSetPhase(uint8_t ph, uint32_t now) { sumoPhase = ph; sumoPhaseAt = now; }

static void sumoStartRound(uint32_t now) {
  sumoP = 0;
  sumoTimeUp = false;
  sumoSideInit(sumoYou, pet.atkStat(), sumoFoeAtk, pet.vitStat(), sumoFoeHp);
  sumoSideInit(sumoFoe, sumoFoeAtk, pet.atkStat(), sumoFoeHp, pet.vitStat());
  sumoSetPhase(SUMO_INTRO, now);
}

void startSumoGame() {
  if (pet.isEgg() || pet.sleeping || pet.ceremony) return;
  sumoOpen = true;
  sumoOverUntil = 0;
  sumoWins = sumoLosses = 0; sumoPts = 0; sumoPoints = 0; sumoGain = 0; sumoNewHi = false;
  sumoPickOpponent();
  sumoLastMs = millis();
  sumoTapAt = sumoFoeHitAt = 0;
  sumoStartRound(sumoLastMs);
}

static void sumoFinish() {
  if (sumoOverUntil) return;
  if (sumoWins >= 2) sumoPts += SUMO_BOUT_PTS * sumoRatio;
  sumoPoints = (uint16_t)(sumoPts + 0.5f);
  sumoNewHi = sumoPoints > pet.sumoHi;
  sumoGain = pet.trainSumo(sumoPoints);
  sfxPlay(sumoNewHi && sumoPoints ? SFX_MEDAL : (sumoWins >= 2 ? SFX_VICTORY : SFX_PLAY));
  sumoOverUntil = deadlineIn(3500);
  gSumoMon.unload();
}

// A finger lands: a push (a finger left down then braces, see renderSumo).
void sumoTap(int16_t, int16_t) {
  if (sumoOverUntil) return;
  const uint32_t now = millis();
  sumoDownAt = now;
  if (sumoPhase != SUMO_FIGHT) return;
  sumoYou.bracing = false;   // a new press: the finger was lifted
  if (sumoPush(sumoYou, sumoFoe, sumoP, 1, now)) { sumoTapAt = now; sfxPlay(SFX_TAP); }
}

static void sumoEndRound(bool won, uint32_t now) {
  sumoWonRound = won;
  if (won) { sumoWins++; sumoPts += SUMO_WIN_PTS * sumoRatio; sfxPlay(SFX_HIT); }
  else { sumoLosses++; sumoPts += SUMO_LOSE_PTS; sfxPlay(SFX_FAINT); }
  sumoSetPhase(SUMO_DONE, now);
}

// Panting, for a creature that has it; sitting or standing otherwise.
static uint8_t sumoSpentAct(bool ours) {
  if (ours ? pmd.has(PMD_BREATH) : gSumoMon.has(PMD_BREATH)) return PMD_BREATH;
  if (ours ? pmd.has(PMD_SIT) : gSumoMon.has(PMD_SIT)) return PMD_SIT;
  return PMD_IDLE;
}

// Sweat over a spent creature: two drops that slide down and repeat.
static void sumoSweat(int x, int y, uint32_t now) {
  const uint16_t c = C565(0x7c, 0xc4, 0xf4);
  for (int k = 0; k < 2; k++) {
    const int t = (int)((now / 12 + k * 30) % 60);
    const int dx = x + (k ? 18 : -18), dy = y + t / 2;
    gfx->fillCircle(dx, dy, 4, c);
    gfx->fillTriangle(dx - 4, dy - 1, dx + 4, dy - 1, dx, dy - 9, c);
  }
}

// A braced creature: a small shield over its head.
static void sumoShield(int x, int y) {
  const uint16_t c = C565(0x4c, 0x98, 0xe0);
  gfx->fillRoundRect(x - 11, y - 12, 22, 14, 4, c);
  gfx->fillTriangle(x - 11, y, x + 11, y, x, y + 13, c);
  gfx->fillRoundRect(x - 7, y - 8, 14, 8, 2, UI_WHITE);
  gfx->fillTriangle(x - 7, y - 1, x + 7, y - 1, x, y + 7, UI_WHITE);
  gfx->fillRoundRect(x - 4, y - 5, 8, 5, 1, c);
  gfx->fillTriangle(x - 4, y - 1, x + 4, y - 1, x, y + 3, c);
}

// A stamina meter, `w` wide at full; filling from the left or the right.
static void sumoMeter(int x, int y, int w, int h, const SumoSide &s, uint16_t col, bool fromRight) {
  gfx->fillRoundRect(x, y, w, h, h / 2, UI_TRACK);
  const float f = s.stamMax > 0 ? s.stam / s.stamMax : 0;
  const int fw = (int)((w - 4) * (f < 0 ? 0 : f > 1 ? 1 : f));
  const uint16_t c = s.tired || f < 0.3f ? UI_BAR_WARN : col;
  if (fw > 2) gfx->fillRoundRect(fromRight ? x + w - 2 - fw : x + 2, y + 2, fw, h - 4, (h - 4) / 2, c);
}

void renderSumo() {
  drawForkBg(MG_BG_RING);
  if (sumoOverUntil) {
    if (!forkResultCard(sumoOverUntil, sumoPoints, S_STR_GAIN_FMT, sumoGain, UI_BAR_BAD, sumoNewHi, pet.sumoHi))
      sumoOpen = false;
    gfx->flush();
    return;
  }
  const uint32_t now = millis();
  float dt = (now - sumoLastMs) / 1000.0f;
  sumoLastMs = now;
  if (dt > 0.06f) dt = 0.06f;
  const uint16_t ink = forkInk();
  const uint32_t inPhase = now - sumoPhaseAt;

  switch (sumoPhase) {
    case SUMO_INTRO:
      if (inPhase >= SUMO_INTRO_MS) {
        sumoSetPhase(SUMO_FIGHT, now);
        sumoFoeBegin(sumoAI, now, (uint16_t)random(0, 65536));
        sumoYou.lastActMs = sumoFoe.lastActMs = now;
        sfxPlay(SFX_TAP);
      }
      break;
    case SUMO_FIGHT: {
      // a finger left down past SUMO_HOLD_MS braces
      const bool hold = gGameTouch && gGameTY >= 72 && sumoDownAt && now - sumoDownAt >= SUMO_HOLD_MS;
      sumoSideStep(sumoYou, hold, dt, now);
      const float before = sumoP;
      sumoFoeStep(sumoAI, sumoFoe, sumoYou, sumoP, dt, now, (uint16_t)random(0, 65536));
      if (sumoP < before) sumoFoeHitAt = now;
      if (sumoP >= 1) sumoEndRound(true, now);
      else if (sumoP <= -1) sumoEndRound(false, now);
      else if (inPhase >= SUMO_ROUND_MS) { sumoTimeUp = true; sumoEndRound(sumoP > 0, now); }
      break;
    }
    case SUMO_DONE:
      if (inPhase >= SUMO_OUT_MS) {
        if (sumoWins >= 2 || sumoLosses >= 2) { sumoFinish(); gfx->flush(); return; }
        sumoStartRound(now);
      }
      break;
  }

  // the two of them, either side of the contact point
  const float p = sumoP < -1.15f ? -1.15f : sumoP > 1.15f ? 1.15f : sumoP;
  const int cx = CX + (int)(p * SUMO_RX);
  const bool fight = sumoPhase == SUMO_FIGHT;
  const bool foeOut = fight && (sumoFoe.tired || sumoAI.breather);   // spent, or getting its breath back
  uint8_t ours = PMD_IDLE, theirs = PMD_IDLE;
  if (fight) {
    if (sumoYou.tired) ours = sumoSpentAct(true);
    else if (sumoYou.bracing) ours = PMD_IDLE;
    else ours = (sumoTapAt && now - sumoTapAt < 160 && pmd.has(PMD_ATTACK)) ? PMD_ATTACK : PMD_WALKR;
    if (foeOut) theirs = sumoSpentAct(false);
    else if (sumoFoe.bracing) theirs = PMD_IDLE;
    else theirs = (sumoFoeSurging(sumoAI, now) || (sumoFoeHitAt && now - sumoFoeHitAt < 120)) ? PMD_ATTACK : PMD_WALKL;
  } else if (sumoPhase == SUMO_DONE) {
    ours = sumoWonRound ? PMD_POSE : PMD_HURT; theirs = sumoWonRound ? PMD_HURT : PMD_POSE;
  }
  drawGamePet(cx - 46, SUMO_Y, ours, 3);
  drawGameMon(gSumoMon, cx + 46, SUMO_Y, theirs, 3);
  if (fight) {
    if (sumoYou.tired) sumoSweat(cx - 46, SUMO_Y - 112, now);
    else if (sumoYou.bracing) sumoShield(cx - 46, SUMO_Y - 118);
    if (sumoFoe.tired) sumoSweat(cx + 46, SUMO_Y - 112, now);
    else if (sumoFoe.bracing) sumoShield(cx + 46, SUMO_Y - 118);
  }

  // the tug: who is winning, ours from the left
  const int bw = 240, bx = CX - bw / 2;
  gfx->fillRoundRect(bx, 28, bw, 14, 6, UI_TRACK);
  const int mx = bx + (int)((p + 1.0f) * 0.5f * bw);
  if (mx - bx > 4) gfx->fillRoundRect(bx + 2, 30, mx - bx - 2, 10, 5, UI_BAR_WARN);
  gfx->fillCircle(mx, 35, 9, UI_WHITE);
  gfx->drawCircle(mx, 35, 9, UI_INK);
  for (int i = 0; i < 3; i++) {   // rounds: won red, lost crossed, to come empty
    const int x = CX - 22 + i * 22, y = 58;
    gfx->fillCircle(x, y, 7, UI_WHITE);   // a light rim, so they read on the dusk sky too
    if (i < sumoWins) gfx->fillCircle(x, y, 5, UI_BAR_BAD);
    else if (i < sumoWins + sumoLosses) { gfx->fillCircle(x, y, 5, UI_TRACK); gfx->drawLine(x - 4, y - 4, x + 4, y + 4, UI_INK); }
    else gfx->fillCircle(x, y, 5, UI_TRACK);
  }
  if (fight) {   // seconds left, beside the round dots
    char t[6];
    const uint32_t left = inPhase >= SUMO_ROUND_MS ? 0 : (SUMO_ROUND_MS - inPhase + 999) / 1000;
    snprintf(t, sizeof(t), "%u", (unsigned)left);
    uiDrawTextLeft(CX + 40, 48, 20, 44, UIT_TINY, UIT_MICRO, t, left <= 5 ? UI_BAR_BAD : ink);
  }
  // the stamina meters: yours on the left (green), the opponent's on the right
  // (red), each as long as its stamina against the other's; amber when low or
  // refilling.
  if (sumoPhase != SUMO_DONE) {
    const float big = sumoYou.stamMax > sumoFoe.stamMax ? sumoYou.stamMax : sumoFoe.stamMax;
    const int full = 104;
    const int yw = (int)(full * sumoYou.stamMax / big), fw = (int)(full * sumoFoe.stamMax / big);
    sumoMeter(CX - 8 - yw, 74, yw, 12, sumoYou, UI_BAR_OK, true);
    sumoMeter(CX + 8, 74, fw, 12, sumoFoe, UI_BAR_BAD, false);
  }

  if (sumoPhase == SUMO_INTRO) {
    char b[48];
    snprintf(b, sizeof(b), T(S_SUMO_ROUND_FMT), (unsigned)(sumoWins + sumoLosses + 1));
    gfx->setTextColor(ink);
    gfx->setTextSize(3);
    gfx->setCursor(CX - strlen(b) * 9, 120);
    gfx->print(b);
    snprintf(b, sizeof(b), T(S_SUMO_VS_FMT), sumoName);
    uiDrawTextCenter(CX, 156, 24, 300, UIT_SMALL, UIT_TINY, b, ink);
    if (sumoWins + sumoLosses == 0) {
      forkHint(S_SUMO_HINT, 186);
      // how you measure up: your push and stamina against its
      const unsigned pu = (unsigned)lroundf(100.0f * sumoYou.push / sumoFoe.push);
      const unsigned st = (unsigned)lroundf(100.0f * sumoYou.stamMax / sumoFoe.stamMax);
      snprintf(b, sizeof(b), T(S_SUMO_EDGE_FMT), pu / 100, pu % 100, st / 100, st % 100);
      uiDrawTextCenter(CX, 214, 20, 320, UIT_SMALL, UIT_TINY, b, ink);
    }
  } else if (fight && inPhase < SUMO_GO_MS) {
    const bool on = (inPhase / 150) % 2 == 0;
    gfx->setTextColor(on ? UI_BAR_BAD : ink);
    gfx->setTextSize(4);
    gfx->setCursor(CX - (int)strlen(T(S_SUMO_PUSH)) * 12, 124);
    gfx->print(T(S_SUMO_PUSH));
  } else if (fight && sumoYou.tired) {
    uiDrawTextCenter(CX, 118, 24, 300, UIT_SMALL, UIT_TINY, T(S_SUMO_TIRED), ink);
  } else if (foeOut) {
    const bool on = (inPhase / 150) % 2 == 0;
    uiDrawTextCenter(CX, 116, 28, 300, UIT_MID, UIT_SMALL, T(S_SUMO_FOE_TIRED), on ? UI_BAR_OK : ink);
  } else if (sumoPhase == SUMO_DONE) {
    const char *w = T(sumoTimeUp ? S_SUMO_TIME : S_SUMO_OUT);
    gfx->setTextColor(sumoWonRound ? UI_BAR_OK : UI_BAR_BAD);
    gfx->setTextSize(4);
    gfx->setCursor(CX - (int)strlen(w) * 12, 130);
    gfx->print(w);
  }
  gfx->flush();
}

// ---------- PRECISION STRIKE (trains ATTACK) ----------
// A hand sweeps round a dial; tap while it is in the green zone, and in the
// gold middle for double. Each hit moves the zone, narrows it and speeds the
// hand up. A miss locks the tap out briefly, so mashing does not pay.
#define STRIKE_MS 20000UL
#define STRIKE_CY 209            // the centre of the hall's target board
#define STRIKE_R 118

uint64_t strikeUntil = 0, strikeOverUntil = 0;
float strikeAng = 0, strikePeriod = 2400, strikeZoneA = 0, strikeZoneW = 64;
uint16_t strikeScore = 0;
uint8_t strikeGain = 0, strikeFlash = 0;
bool strikeNewHi = false;
uint32_t strikeStartMs = 0, strikeLastMs = 0, strikeLockUntil = 0, strikeFlashAt = 0, strikeAtkAt = 0;

static float strikeDiff(float a, float b) {
  float d = fmodf(fabsf(a - b), 360.0f);
  return d > 180.0f ? 360.0f - d : d;
}
static void strikeNewZone() {
  float a;
  do { a = (float)random(360); } while (strikeDiff(a, strikeAng) < 90.0f);
  strikeZoneA = a;
}

void startStrikeGame() {
  if (pet.isEgg() || pet.sleeping || pet.ceremony) return;
  strikeOpen = true;
  strikeUntil = deadlineIn(STRIKE_MS);
  strikeOverUntil = 0;
  strikeScore = 0; strikeGain = 0; strikeNewHi = false;
  strikeAng = 0; strikePeriod = 2400; strikeZoneW = 64;
  strikeStartMs = strikeLastMs = millis();
  strikeLockUntil = strikeFlashAt = strikeAtkAt = 0;
  strikeNewZone();
}

static void strikeFinish() {
  if (strikeOverUntil) return;
  strikeNewHi = strikeScore > pet.strikeHi;
  strikeGain = pet.trainStrike(strikeScore);
  sfxPlay(strikeNewHi && strikeScore ? SFX_MEDAL : SFX_PLAY);
  strikeOverUntil = deadlineIn(3500);
}

void strikeTap(int16_t, int16_t) {
  const uint32_t now = millis();
  if (strikeOverUntil || now < strikeLockUntil) return;
  const float d = strikeDiff(strikeAng, strikeZoneA);
  strikeFlashAt = now;
  if (d <= strikeZoneW / 2) {
    const bool gold = d <= strikeZoneW / 6;
    strikeScore += gold ? 2 : 1;
    strikeFlash = gold ? 2 : 1;
    strikeAtkAt = now;
    sfxPlay(gold ? SFX_SUPER : SFX_HIT);
    strikePeriod = strikePeriod * 0.94f < 900 ? 900 : strikePeriod * 0.94f;
    strikeZoneW = strikeZoneW - 3 < 20 ? 20 : strikeZoneW - 3;
    strikeNewZone();
  } else {
    strikeFlash = 0;
    strikeLockUntil = now + 450;
    sfxPlay(SFX_DENY);
  }
}

void renderStrike() {
  drawForkBg(MG_BG_HALL);
  if (strikeOverUntil) {
    if (!forkResultCard(strikeOverUntil, strikeScore, S_STR_GAIN_FMT, strikeGain, UI_BAR_BAD, strikeNewHi, pet.strikeHi))
      strikeOpen = false;
    gfx->flush();
    return;
  }
  if (!deadlinePending(strikeUntil)) { strikeFinish(); gfx->flush(); return; }
  const uint32_t now = millis();
  strikeAng = fmodf(strikeAng + 360.0f * (now - strikeLastMs) / strikePeriod, 360.0f);
  strikeLastMs = now;
  const uint16_t ink = UI_INK;   // the board is light by day and night alike

  for (int t = 0; t < 360; t += 10) {   // ticks
    const float a = t * 0.01745329f;
    const int r0 = STRIKE_R - (t % 30 ? 8 : 14);
    gfx->drawLine(CX + (int)(sinf(a) * r0), STRIKE_CY - (int)(cosf(a) * r0),
                  CX + (int)(sinf(a) * STRIKE_R), STRIKE_CY - (int)(cosf(a) * STRIKE_R), ink);
  }
  const int za = (int)(strikeZoneA - strikeZoneW / 2), zb = (int)(strikeZoneA + strikeZoneW / 2);
  uiArc(CX, STRIKE_CY, STRIKE_R + 8, za, zb, 14, UI_BAR_OK);
  uiArc(CX, STRIKE_CY, STRIKE_R + 8, (int)(strikeZoneA - strikeZoneW / 6), (int)(strikeZoneA + strikeZoneW / 6), 14, C565(0xff, 0xd9, 0x5e));
  // the hand, thick: three strokes
  const float a = strikeAng * 0.01745329f;
  const int hx = CX + (int)(sinf(a) * (STRIKE_R - 6)), hy = STRIKE_CY - (int)(cosf(a) * (STRIKE_R - 6));
  const uint16_t hc = now < strikeLockUntil ? UI_TRACK : UI_BAR_BAD;
  for (int o = -2; o <= 2; o++) {
    gfx->drawLine(CX + o, STRIKE_CY, hx + o, hy, hc);
    gfx->drawLine(CX, STRIKE_CY + o, hx, hy + o, hc);
  }
  gfx->fillCircle(CX, STRIKE_CY, 10, UI_INK);

  if (strikeFlashAt && now - strikeFlashAt < 400) {
    StrId s = strikeFlash == 2 ? S_RHY_PERFECT : strikeFlash == 1 ? S_RHY_GOOD : S_RHY_MISS;
    gfx->setTextColor(strikeFlash == 2 ? C565(0xd6, 0x9a, 0x10) : strikeFlash ? UI_BAR_OK : UI_BAR_BAD);
    gfx->setTextSize(3);
    gfx->setCursor(CX - (int)strlen(T(s)) * 9, STRIKE_CY + 30);
    gfx->print(T(s));
  }
  drawGamePet(CX, 404, (strikeAtkAt && now - strikeAtkAt < 450) ? PMD_ATTACK : PMD_IDLE, 3);
  forkHud(strikeScore, strikeUntil, STRIKE_MS);
  if (now - strikeStartMs < 2500) forkHint(S_STRIKE_HINT, 84);
  gfx->flush();
}

// ---------- CATCH (trains SPEED) ----------
// Berries and candy fall through the orchard; hold a finger where the creature
// should run and catch them. There is no clock: the first thorn pod or rock
// caught ends it. Things fall faster, more often, and more of them are hazards
// the longer it goes. (CATCH_MS is only a backstop.)
#define CATCH_MS 300000UL
#define CATCH_ITEMS 12
#define CATCH_PET_Y 398
#define CATCH_LIVES 1
#define CATCH_HURT_MS 700
enum : uint8_t { CI_BERRY_B, CI_BERRY_G, CI_CANDY, CI_THORN, CI_ROCK };

struct CatchItem { float y; int16_t x; uint8_t kind; bool live; };
uint64_t catchUntil = 0, catchOverUntil = 0;
CatchItem catchItem[CATCH_ITEMS];
uint16_t catchScore = 0;
uint8_t catchGain = 0, catchLives = 0;
bool catchNewHi = false;
float catchPetX = CX;
uint32_t catchStartMs = 0, catchLastMs = 0, catchNextAt = 0, catchHurtAt = 0, catchEatAt = 0;

void startCatchGame() {
  if (pet.isEgg() || pet.sleeping || pet.ceremony) return;
  catchOpen = true;
  catchUntil = deadlineIn(CATCH_MS);
  catchOverUntil = 0;
  catchScore = 0; catchGain = 0; catchNewHi = false;
  catchLives = CATCH_LIVES; catchPetX = CX;
  for (int i = 0; i < CATCH_ITEMS; i++) catchItem[i].live = false;
  catchStartMs = catchLastMs = millis();
  catchNextAt = catchStartMs + 800;
  catchHurtAt = catchEatAt = 0;
}

static void catchFinish() {
  if (catchOverUntil) return;
  catchNewHi = catchScore > pet.catchHi;
  catchGain = pet.trainCatch(catchScore);
  sfxPlay(catchNewHi && catchScore ? SFX_MEDAL : SFX_PLAY);
  catchOverUntil = deadlineIn(3500);
}

void renderCatch() {
  drawForkBg(MG_BG_ORCHARD);
  if (catchOverUntil) {
    if (!forkResultCard(catchOverUntil, catchScore, S_SPD_GAIN_FMT, catchGain, UI_BAR_WARN, catchNewHi, pet.catchHi))
      catchOpen = false;
    gfx->flush();
    return;
  }
  const uint32_t now = millis();
  if (!deadlinePending(catchUntil) || (catchLives == 0 && now - catchHurtAt >= CATCH_HURT_MS)) {
    catchFinish(); gfx->flush(); return;
  }
  const bool over = catchLives == 0;
  const uint32_t el = now - catchStartMs;
  float dt = (now - catchLastMs) / 1000.0f;
  catchLastMs = now;
  if (dt > 0.06f) dt = 0.06f;
  if (over) dt = 0;
  // 180 px/s, +10 every second, to 620; one thing every 0.7 s down to 0.28 s by
  // ~23 s; hazards 25% of what falls, +1% a second, to 55%.
  float speed = 180.0f + el * 0.010f;
  if (speed > 620.0f) speed = 620.0f;
  const uint32_t gap = el < 23000 ? 700 - el * 18 / 1000 : 286;
  const int hazardPct = el < 30000 ? 25 + (int)(el / 1000) : 55;

  if (!over && now >= catchNextAt) {
    catchNextAt = now + gap;
    for (int i = 0; i < CATCH_ITEMS; i++) {
      if (catchItem[i].live) continue;
      CatchItem &it = catchItem[i];
      const int r = random(100);
      it.kind = r < hazardPct ? (random(2) ? CI_THORN : CI_ROCK)
              : r < hazardPct + 12 ? CI_CANDY : (random(2) ? CI_BERRY_B : CI_BERRY_G);
      it.x = CX + (int)random(-170, 171);
      it.y = 96; it.live = true;
      break;
    }
  }
  // run toward the finger
  float target = catchPetX;
  if (!over && gGameTouch && gGameTY >= 72) target = gGameTX < CX - 175 ? CX - 175 : gGameTX > CX + 175 ? CX + 175 : gGameTX;
  const float step = 420.0f * dt;
  if (target > catchPetX + step) catchPetX += step;
  else if (target < catchPetX - step) catchPetX -= step;
  else catchPetX = target;

  for (int i = 0; i < CATCH_ITEMS; i++) {
    CatchItem &it = catchItem[i];
    if (!it.live) continue;
    it.y += speed * dt;
    if (it.y >= CATCH_PET_Y - 90 && it.y <= CATCH_PET_Y - 20 && fabsf(it.x - catchPetX) < 46) {
      it.live = false;
      if (it.kind >= CI_THORN) { catchLives--; catchHurtAt = now; sfxPlay(SFX_FAINT); if (!catchLives) break; }
      else { catchScore += it.kind == CI_CANDY ? 2 : 1; catchEatAt = now; sfxPlay(SFX_EAT); }
    } else if (it.y > 420) {
      it.live = false;
    }
  }

  for (int i = 0; i < CATCH_ITEMS; i++) {
    const CatchItem &it = catchItem[i];
    if (!it.live) continue;
    const char *const *m = it.kind == CI_BERRY_B ? SPR_ICON_BERRY_B : it.kind == CI_BERRY_G ? SPR_ICON_BERRY_G
                         : it.kind == CI_CANDY ? SPR_ICON_CANDY : it.kind == CI_THORN ? SPR_MG_THORN : SPR_MG_ROCK;
    drawMap(m, 16, it.x - 24, (int)it.y - 24, 3, false);
  }
  {
    uint8_t act = over ? PMD_HURT : (catchEatAt && now - catchEatAt < 300) ? PMD_EAT
                : target > catchPetX + 2 ? PMD_WALKR : target < catchPetX - 2 ? PMD_WALKL : PMD_IDLE;
    drawGamePet((int)catchPetX, CATCH_PET_Y, act, 3);
  }
  forkHud(catchScore, 0, 0);
  forkRec(pet.catchHi, 72);
  if (el < 2500) forkHint(S_CATCH_HINT, 100);
  gfx->flush();
}

// ---------- BALANCE (trains DEFENCE) ----------
// The creature rides a log rolling on the river. It tips -- the further off
// centre, the faster it tips -- and the log lurches harder and more often as
// it goes. Tilt the watch toward where it should lean, or hold a finger on that
// side. A point for every second spent steady in the green; three falls and it
// is over.
//
// Fork: forgiving where it was unfair. After a fall the creature is put back
// in the middle and the log held still for a moment (STEADY...) before the
// next lurch, and "level" is re-read from how you hold the watch then. While
// it rides steady near the middle, level slowly follows your wrist too, so a
// drifting arm does not become a constant shove toward one edge. Less tilt is
// needed for a full correction, and near the edge the outward slide is
// damped, so a lean caught in time can be pulled back.
#define BAL_MS 30000UL
#define BAL_LOG_Y 330
#define BAL_LOG_S 4
#define BAL_LIVES 3
#define BAL_STEADY 0.45f
#define BAL_RESET_MS 1700        // after a fall: knocked off, then STEADY in the middle
#define BAL_HURT_MS 650          // ...of which this long knocked off
#define BAL_TILT_GAIN 4.0f       // g of tilt -> lean asked for (full at ~14 degrees)
#define BAL_EDGE 0.6f            // past this, sliding further out is damped

uint64_t balUntil = 0, balOverUntil = 0;
float balB = 0, balV = 0, balRoll = 0;
uint16_t balScore = 0;
uint8_t balGain = 0, balLives = 0;
bool balNewHi = false;
uint32_t balStartMs = 0, balLastMs = 0, balNextLurch = 0, balFallAt = 0, balSteadyMs = 0;
float balZero = 0;   // the tilt reading that counts as level

void startBalanceGame() {
  if (pet.isEgg() || pet.sleeping || pet.ceremony) return;
  balOpen = true;
  balUntil = deadlineIn(BAL_MS);
  balOverUntil = 0;
  balScore = 0; balGain = 0; balNewHi = false;
  balLives = BAL_LIVES; balB = balV = balRoll = 0; balSteadyMs = 0; balFallAt = 0; balZero = 0;
  balStartMs = balLastMs = millis();
  balNextLurch = balStartMs + 1500;
  forkAccelBegin();
}

static void balFinish() {
  if (balOverUntil) return;
  balNewHi = balScore > pet.balHi;
  balGain = pet.trainBalance(balScore);
  sfxPlay(balNewHi && balScore ? SFX_MEDAL : SFX_PLAY);
  balOverUntil = deadlineIn(3500);
  forkAccelEnd();
}

void renderBalance() {
  drawForkBg(MG_BG_RIVER);
  if (balOverUntil) {
    if (!forkResultCard(balOverUntil, balScore, S_DEF_GAIN_FMT, balGain, DEF_GAIN_COL, balNewHi, pet.balHi))
      balOpen = false;
    gfx->flush();
    return;
  }
  if (!deadlinePending(balUntil) || balLives == 0) { balFinish(); gfx->flush(); return; }

  const uint32_t now = millis();
  const uint32_t el = now - balStartMs;
  float dt = (now - balLastMs) / 1000.0f;
  balLastMs = now;
  if (dt > 0.06f) dt = 0.06f;
  const bool recovering = balFallAt && now - balFallAt < BAL_RESET_MS;
  const bool knocked = recovering && now - balFallAt < BAL_HURT_MS;
  const bool tiltLive = tiltAccAt && now - tiltAccAt < 300;

  if (!recovering) {
    float u = 0;   // the lean asked for, -1..1
    if (tiltLive) {
      // riding steady near the middle: let level follow the wrist (~3 s)
      if (fabsf(balB) < 0.3f && fabsf(balV) < 0.4f) balZero += (tiltAccX - balZero) * dt / 3.0f;
      u = (tiltAccX - balZero) * BAL_TILT_GAIN;
      u = u < -1 ? -1 : u > 1 ? 1 : u;
    } else if (gGameTouch && gGameTY >= 72) {
      u = gGameTX < CX ? -1.0f : 1.0f;
    }
    if (now >= balNextLurch) {
      const float k = 0.35f + 0.6f * (el > 30000 ? 1.0f : el / 30000.0f);
      balV += (random(2) ? k : -k);
      const uint32_t g = 2400 - (el > 30000 ? 1400 : el * 1400 / 30000);
      balNextLurch = now + g / 2 + random(g / 2);
    }
    // near the edge and still sliding out: more grip, so it can be caught
    const float damp = (balB * balV > 0 && fabsf(balB) > BAL_EDGE) ? 3.0f : 1.2f;
    const float acc = 1.6f * balB + 3.2f * u - damp * balV;
    balV += acc * dt;
    balB += balV * dt;
    balRoll -= balV * dt * 2.0f;
    if (fabsf(balB) < BAL_STEADY) balSteadyMs += (uint32_t)(dt * 1000);
    balScore = (uint16_t)(balSteadyMs / 1000);
    if (balB > 1 || balB < -1) {
      balLives--;
      balFallAt = now;
      sfxPlay(SFX_DENY);
    }
  } else if (!knocked) {
    // back in the middle, held still: settle your wrist, it becomes level
    balB = balV = 0;
    if (tiltLive) balZero = tiltAccX;
    if (balNextLurch < balFallAt + BAL_RESET_MS + 1200) balNextLurch = balFallAt + BAL_RESET_MS + 1200;
  }

  const int frame = ((int)floorf(balRoll * 4.0f)) & 3;
  drawMap(SPR_MG_LOG[frame], 32, CX - 16 * BAL_LOG_S, BAL_LOG_Y - 16 * BAL_LOG_S, BAL_LOG_S, false);
  // on top of the log, sliding round it as it tips
  const float th = (balB < -1.2f ? -1.2f : balB > 1.2f ? 1.2f : balB) * 0.9f;
  const int px = CX + (int)(sinf(th) * 54), py = BAL_LOG_Y - (int)(cosf(th) * 54) + 4;
  if (!(knocked && ((now / 90) & 1)))
    drawGamePet(px, py, knocked ? PMD_HURT : (balV > 0.4f ? PMD_WALKR : balV < -0.4f ? PMD_WALKL : PMD_IDLE), 3);
  if (recovering && !knocked)
    uiDrawTextCenter(CX, 170, 32, 300, UIT_MID, UIT_SMALL, T(S_BAL_STEADY), forkInk());

  forkHud(balScore, balUntil, BAL_MS);
  // where it stands: the green zone and a marker
  const int bw = 200, bx = CX - bw / 2;
  gfx->fillRoundRect(bx, 86, bw, 14, 6, UI_TRACK);
  const int gw = (int)(bw * BAL_STEADY);
  gfx->fillRoundRect(CX - gw / 2, 88, gw, 10, 5, UI_BAR_OK);
  const float mb = balB < -1 ? -1 : balB > 1 ? 1 : balB;
  const int mx = CX + (int)(mb * (bw / 2 - 6));
  gfx->fillTriangle(mx, 104, mx - 8, 116, mx + 8, 116, forkInk());
  forkLives(balLives, BAL_LIVES, 130);
  if (el < 2500) forkHint(S_BAL_HINT, 144);
  gfx->flush();
}

// ---------- FISHING (trains SPEED) ----------
// Fork: the rules are in fishing.h. Flick the watch to cast, wait, jerk up to
// hook when the bobber goes under, then circle the wrist to reel, easing off
// when the line goes red. Every motion has a finger fallback (hold and let go
// to cast, tap to hook, circle a finger to reel), so it plays without the
// motion sensor and in the emulator. FISHLOG on the console prints what the
// sensor saw, for tuning the thresholds against a real wrist.
#define FISH_DOCK_Y 396          // the dock's top
#define FISH_PET_X 112
#define FISH_TIP_X 200           // the rod tip
#define FISH_TIP_Y 300
#define FISH_NEAR_Y 330          // a weak cast lands here...
#define FISH_FAR_Y 226           // ...a full one out here
#define FISH_FLY_MS 700
#define FISH_RESULT_MS 2200
#define FISH_SPOOK_MS 1000
#define FISH_SETTLE_MS 900       // after a cast lands, motion is the cast's own wobble
enum : uint8_t { FP_READY, FP_CHARGE, FP_FLY, FP_WAIT, FP_BITE, FP_REEL, FP_RESULT, FP_SPOOKED };
enum : uint8_t { FR_LANDED, FR_SNAPPED, FR_ESCAPED, FR_MISSED };

bool fishOpen = false;
bool gFishLog = false;           // console FISHLOG
uint64_t fishOverUntil = 0;
uint8_t fishPhase = FP_READY, fishCast = 0, fishCaught = 0, fishBestCm = 0, fishResult = 0;
uint8_t fishSize = 0, fishGain = 0, fishNibbles = 0;
uint16_t fishTotalCm = 0;
uint32_t fishPhaseAt = 0, fishWaitMs = 0, fishNibbleAt[2] = { 0, 0 }, fishCastAt = 0, fishLogAt = 0;
float fishPower = 0, fishBobX = 0, fishBobY = 0;
float fishPeakG = 0, fishPeakDps = 0, fishG = 1, fishDps = 0, fishReelLP = 0;
float fishTouchA = 0, fishTouchRate = 0;
bool fishTouchHad = false, fishNewHi = false;
FishFight fishFight;

static void fishSetPhase(uint8_t ph, uint32_t now) {
  fishPhase = ph; fishPhaseAt = now;
  fishPeakG = 0; fishPeakDps = 0;
}

void startFishingGame() {
  if (pet.isEgg() || pet.sleeping || pet.ceremony) return;
  fishOpen = true;
  fishOverUntil = 0;
  fishCast = fishCaught = fishBestCm = 0; fishTotalCm = 0; fishGain = 0; fishNewHi = false;
  fishReelLP = 0; fishTouchHad = false;
  fishSetPhase(FP_READY, millis());
  tiltStartMs = millis();
  if (!gStepCounterEnabled) imuSetEnabled(true);
  imuSetGyro(true);
}

static void fishFinish() {
  if (fishOverUntil) return;
  imuSetGyro(false);
  if (!gStepCounterEnabled) imuSetEnabled(false);
  fishNewHi = fishBestCm > pet.fishHi;
  fishGain = pet.trainFishing(fishCaught, fishTotalCm, fishBestCm);
  sfxPlay(fishNewHi ? SFX_MEDAL : SFX_PLAY);
  fishOverUntil = deadlineIn(4000);
}

// The motion, every sample the main loop gets.
void fishFeedAccel(float ax, float ay, float az) {
  fishG = sqrtf(ax * ax + ay * ay + az * az);
  if (fishG > fishPeakG) fishPeakG = fishG;
}
void fishFeedGyro(float gx, float gy, float gz) {
  fishDps = sqrtf(gx * gx + gy * gy + gz * gz);
  if (fishDps > fishPeakDps) fishPeakDps = fishDps;
}

static void fishLaunch(float power, uint32_t now) {
  fishPower = power;
  fishBobX = CX + 30 + random(-30, 50);
  fishBobY = FISH_NEAR_Y - power * (FISH_NEAR_Y - FISH_FAR_Y);
  if (gFishLog) Serial.printf("fish: cast peak %.2f g %.0f dps -> power %.2f\n", fishPeakG, fishPeakDps, power);
  sfxPlay(SFX_TAP);
  fishSetPhase(FP_FLY, now);
}

static void fishStartWait(uint32_t now) {
  fishWaitMs = 2200 + random(3300);
  fishNibbles = (uint8_t)random(3);
  for (uint8_t i = 0; i < fishNibbles; i++) fishNibbleAt[i] = 700 + random(fishWaitMs - 900);
  fishSetPhase(FP_WAIT, now);
}

static void fishEndCast(uint8_t result, uint32_t now) {
  fishResult = result;
  if (result == FR_LANDED) {
    fishCaught++;
    fishTotalCm += fishSize;
    if (fishSize > fishBestCm) fishBestCm = fishSize;
    sfxPlay(SFX_HEART);
  } else {
    sfxPlay(SFX_DENY);
  }
  fishCast++;
  fishSetPhase(FP_RESULT, now);
}

// A jerk: the hook, or a spooked fish if it comes too early.
static bool fishJerked() { return fishPeakG >= FISH_JERK_G || fishPeakDps >= FISH_JERK_DPS; }

static void fishHook(uint32_t now) {
  if (gFishLog) Serial.printf("fish: hook peak %.2f g %.0f dps\n", fishPeakG, fishPeakDps);
  fishSize = fishSizeCm(fishPower, (uint16_t)random(0x10000));
  fishFightBegin(fishFight, fishSize, now);
  fishReelLP = 0; fishTouchHad = false; fishTouchRate = 0;
  sfxPlay(SFX_HIT);
  fishSetPhase(FP_REEL, now);
}

void fishTap(int16_t x, int16_t y) {
  if (fishOverUntil) return;
  const uint32_t now = millis();
  if (fishPhase == FP_READY) fishSetPhase(FP_CHARGE, now);   // hold, then let go
  else if (fishPhase == FP_BITE) fishHook(now);
  else if (fishPhase == FP_WAIT && now - fishPhaseAt > FISH_SETTLE_MS) { sfxPlay(SFX_DENY); fishSetPhase(FP_SPOOKED, now); }
  else if (fishPhase == FP_RESULT && now - fishPhaseAt > 500) fishPhaseAt = now - FISH_RESULT_MS;   // skip on
}

// An original little fish, its colour by size.
static void fishDrawFish(int cx, int cy, uint8_t cm, uint32_t now) {
  const int L = 26 + cm, H = L / 2 - 2;
  const uint16_t body = cm >= 55 ? C565(0xd8, 0x6a, 0x2c) : cm >= 35 ? C565(0x4f, 0x8f, 0xc8) : C565(0x8a, 0xa8, 0xb8);
  const uint16_t belly = C565(0xf2, 0xee, 0xd8), dark = C565(0x2a, 0x2a, 0x36);
  const int wag = ((now / 140) & 1) ? 4 : -4;
  gfx->fillTriangle(cx + L / 2 - 4, cy, cx + L / 2 + L / 3, cy - H / 2 + wag, cx + L / 2 + L / 3, cy + H / 2 + wag, body);
  for (int dy = -H / 2; dy <= H / 2; dy++) {   // the body, an ellipse by rows
    const float t = (float)dy / (H / 2 + 0.5f);
    const int w = (int)(L / 2 * sqrtf(1 - t * t));
    gfx->drawFastHLine(cx - w, cy + dy, 2 * w, dy > H / 6 ? belly : body);
  }
  gfx->fillTriangle(cx - 4, cy - H / 2 + 1, cx + 10, cy - H / 2 + 1, cx + 6, cy - H / 2 - 8, body);   // fin
  gfx->fillCircle(cx - L / 2 + 9, cy - 3, 4, UI_WHITE);
  gfx->fillCircle(cx - L / 2 + 8, cy - 3, 2, dark);
}

static void fishDrawDock() {
  const uint16_t wood = C565(0x9a, 0x6a, 0x3c), dark = C565(0x5e, 0x3e, 0x22);
  for (int x = 40; x <= 220; x += 60) gfx->fillRect(x, FISH_DOCK_Y, 10, 70, dark);   // posts
  gfx->fillRect(0, FISH_DOCK_Y, 236, 14, wood);
  for (int x = 0; x < 236; x += 26) gfx->drawFastVLine(x, FISH_DOCK_Y, 14, dark);
  gfx->drawFastHLine(0, FISH_DOCK_Y + 13, 236, dark);
}

void renderFishing() {
  drawForkBg(MG_BG_RIVER);
  const uint16_t ink = forkInk();
  if (fishOverUntil) {
    if (!deadlinePending(fishOverUntil)) { fishOpen = false; gfx->flush(); return; }
    char b[40];
    snprintf(b, sizeof(b), T(S_FISH_TOTAL_FMT), (unsigned)fishCaught, (unsigned)fishTotalCm);
    uiDrawTextCenter(CX, 120, 30, 340, UIT_MID, UIT_SMALL, b, ink);
    snprintf(b, sizeof(b), T(S_SPD_GAIN_FMT), (unsigned)fishGain);
    uiDrawTextCenter(CX, 170, 36, 340, UIT_BIG, UIT_MID, b, UI_BAR_WARN);
    // the stat is as high as this individual's IV lets it go: say so, so a
    // small (or zero) gain is not read as a poor session
    if (pet.trainAtCap) uiDrawTextCenter(CX, 222, 20, 320, UIT_SMALL, UIT_TINY, T(S_TRAIN_AT_LIMIT), UI_BAR_WARN);
    if (fishNewHi) snprintf(b, sizeof(b), "%s", T(S_NEW_RECORD));
    else snprintf(b, sizeof(b), T(S_FISH_BEST_FMT), (unsigned)pet.fishHi);
    uiDrawTextCenter(CX, 284, 24, 300, UIT_SMALL, UIT_TINY, b, fishNewHi ? UI_BAR_WARN : ink);
    gfx->flush();
    return;
  }
  const uint32_t now = millis();
  const uint32_t in = now - fishPhaseAt;

  // ---- the rules, by phase ----
  switch (fishPhase) {
    case FP_READY:
      // a flick past the threshold, then 220 ms to reach its peak
      if (!fishCastAt && now - tiltStartMs > 600 && (fishPeakG >= FISH_CAST_G || fishPeakDps >= FISH_CAST_DPS)) fishCastAt = now;
      if (fishCastAt && now - fishCastAt >= 220) { fishCastAt = 0; fishLaunch(fishCastPower(fishPeakG, fishPeakDps), now); }
      else if (!fishCastAt) { fishPeakG = 0; fishPeakDps = 0; }   // only the flick's own peak counts
      break;
    case FP_CHARGE:
      if (!gGameTouch) {   // let go: the meter swings 0..1..0 every 1.6 s
        const float ph = (float)(in % 1600) / 800.0f;
        fishLaunch(0.15f + 0.85f * (ph < 1 ? ph : 2 - ph), now);
      }
      break;
    case FP_FLY:
      if (in >= FISH_FLY_MS) { sfxPlay(SFX_EAT); fishStartWait(now); }
      break;
    case FP_WAIT:
      if (in < FISH_SETTLE_MS) { fishPeakG = 0; fishPeakDps = 0; }   // the cast's own wobble
      else if (fishJerked()) {
        if (gFishLog) Serial.printf("fish: too soon, %.2f g %.0f dps\n", fishPeakG, fishPeakDps);
        sfxPlay(SFX_DENY); fishSetPhase(FP_SPOOKED, now);
      } else if (in >= fishWaitMs) { sfxPlay(SFX_SUPER); fishSetPhase(FP_BITE, now); }
      break;
    case FP_SPOOKED:
      if (in >= FISH_SPOOK_MS) fishStartWait(now);
      break;
    case FP_BITE:
      if (fishJerked()) fishHook(now);
      else if (in >= FISH_HOOK_MS) fishEndCast(FR_MISSED, now);
      break;
    case FP_REEL: {
      float dt = in > 0 && fishLogAt ? (now - fishLogAt) / 1000.0f : 0.033f;
      if (dt > 0.08f) dt = 0.08f;
      fishLogAt = now;
      // the wrist: a smoothed turn rate (drop the resting noise)
      const float wr = fishDps > 40 ? fishDps : 0;
      fishReelLP += (wr - fishReelLP) * (dt * 4 > 1 ? 1 : dt * 4);
      // the finger: how fast it circles the centre
      if (gGameTouch && gGameTY >= 72) {
        const float a = atan2f((float)(gGameTY - CY), (float)(gGameTX - CX));
        if (fishTouchHad) {
          float d = a - fishTouchA;
          if (d > 3.14159f) d -= 6.28318f;
          if (d < -3.14159f) d += 6.28318f;
          const float rate = fabsf(d) / (dt > 0.001f ? dt : 0.001f) / 5.0f;   // 0.8 rev/s = 1
          fishTouchRate += (rate - fishTouchRate) * (dt * 6 > 1 ? 1 : dt * 6);
        }
        fishTouchA = a; fishTouchHad = true;
      } else {
        fishTouchHad = false;
        fishTouchRate *= (1 - (dt * 6 > 1 ? 1 : dt * 6));
      }
      const float gyroReel = fishReelLP / FISH_REEL_DPS;
      const float reel = gyroReel > fishTouchRate ? gyroReel : fishTouchRate;
      if (gFishLog && now / 500 != (now - (uint32_t)(dt * 1000)) / 500)
        Serial.printf("fish: reel gyro %.0f dps (%.2f) touch %.2f tension %.2f\n", fishReelLP, gyroReel, fishTouchRate, fishFight.tension);
      const uint8_t r = fishFightStep(fishFight, reel, dt, now, (uint16_t)random(0x10000));
      if (r == FISH_LANDED) fishEndCast(FR_LANDED, now);
      else if (r == FISH_SNAPPED) fishEndCast(FR_SNAPPED, now);
      else if (r == FISH_ESCAPED) fishEndCast(FR_ESCAPED, now);
      break;
    }
    case FP_RESULT:
      if (in >= FISH_RESULT_MS) {
        if (fishCast >= FISH_CASTS) { fishFinish(); gfx->flush(); return; }
        fishCastAt = 0;
        fishSetPhase(FP_READY, now);
      }
      break;
  }
  if (fishPhase != FP_REEL) fishLogAt = 0;

  // ---- the scene ----
  fishDrawDock();
  drawGamePet(FISH_PET_X, FISH_DOCK_Y + 2, fishPhase == FP_REEL ? PMD_ATTACK : PMD_IDLE, 2);
  const uint16_t rodC = C565(0x6b, 0x45, 0x26), lineC = C565(0xf4, 0xf4, 0xf0);
  int tipX = FISH_TIP_X, tipY = FISH_TIP_Y;
  if (fishPhase == FP_REEL) tipY += (fishFight.tension > 0.6f ? 18 : 8);   // the rod bends
  for (int k = -1; k <= 1; k++) gfx->drawLine(FISH_PET_X + 30, FISH_DOCK_Y - 36 + k, tipX, tipY + k, rodC);
  // where the bobber is: flying out, floating, under, or being reeled in
  float bx = fishBobX, by = fishBobY;
  bool under = false;
  if (fishPhase == FP_FLY) {
    const float t = (float)in / FISH_FLY_MS;
    bx = tipX + (fishBobX - tipX) * t;
    by = tipY + (fishBobY - tipY) * t - sinf(t * 3.14159f) * 70;
  } else if (fishPhase == FP_WAIT || fishPhase == FP_SPOOKED) {
    by += sinf(now / 300.0f) * 2;
    for (uint8_t i = 0; i < fishNibbles; i++)
      if (fishPhase == FP_WAIT && in >= fishNibbleAt[i] && in < fishNibbleAt[i] + 260) by += 6;
  } else if (fishPhase == FP_BITE) {
    under = true;
  } else if (fishPhase == FP_REEL) {
    const float p = fishFight.progress < 0 ? 0 : fishFight.progress;
    bx = fishBobX + (tipX + 10 - fishBobX) * p;
    by = fishBobY + (FISH_DOCK_Y - 20 - fishBobY) * p;
    under = true;
    bx += ((now / 90) & 1) ? 2 : -2;   // the fish thrashing
  }
  const bool cast = fishPhase != FP_READY && fishPhase != FP_CHARGE && fishPhase != FP_RESULT;
  if (cast) {
    gfx->drawLine(tipX, tipY, (int)bx, (int)by, lineC);
    if (under) {
      // rings where it went under
      const int rr = 8 + (int)((now / 60) % 14);
      gfx->drawCircle((int)bx, (int)by + 2, rr, UI_WHITE);
      if (fishPhase == FP_REEL) gfx->fillCircle((int)bx, (int)by, 5, C565(0x2a, 0x40, 0x60));
    } else {
      gfx->fillCircle((int)bx, (int)by, 8, UI_WHITE);
      gfx->fillRect((int)bx - 8, (int)by - 8, 17, 8, UI_BAR_BAD);
      gfx->fillCircle((int)bx, (int)by - 1, 8, UI_BAR_BAD);
      gfx->fillRect((int)bx - 8, (int)by, 17, 9, UI_WHITE);
      gfx->drawCircle((int)bx, (int)by, 8, C565(0x2a, 0x2a, 0x36));
    }
  }

  // ---- the HUD: casts left, and what each phase asks ----
  for (uint8_t i = 0; i < FISH_CASTS; i++) {
    const int x = CX - (FISH_CASTS - 1) * 16 + i * 32;
    if (i < fishCast) gfx->fillCircle(x, 34, 9, UI_TRACK);
    else { gfx->fillCircle(x, 34, 9, UI_WHITE); gfx->fillCircle(x, 34, 5, UI_BAR_BAD); }
    gfx->drawCircle(x, 34, 9, ink);
  }
  char b[40];
  switch (fishPhase) {
    case FP_READY:
      uiDrawTextCenter(CX, 66, 30, 320, UIT_MID, UIT_SMALL, T(S_FISH_CAST), ink);
      uiDrawTextCenter(CX, 98, 20, 320, UIT_SMALL, UIT_TINY, T(S_FISH_CAST2), ink);
      break;
    case FP_CHARGE: {
      const float ph = (float)(in % 1600) / 800.0f, m = 0.15f + 0.85f * (ph < 1 ? ph : 2 - ph);
      gfx->fillRoundRect(CX - 100, 72, 200, 18, 8, UI_TRACK);
      gfx->fillRoundRect(CX - 98, 74, (int)(196 * m), 14, 7, m > 0.85f ? UI_BAR_OK : UI_BAR_WARN);
      uiDrawTextCenter(CX, 98, 20, 320, UIT_SMALL, UIT_TINY, T(S_FISH_CAST2), ink);
      break;
    }
    case FP_WAIT: case FP_FLY:
      uiDrawTextCenter(CX, 70, 24, 320, UIT_SMALL, UIT_TINY, T(S_FISH_WAIT), ink);
      break;
    case FP_SPOOKED:
      uiDrawTextCenter(CX, 66, 30, 320, UIT_MID, UIT_SMALL, T(S_FISH_SOON), UI_BAR_BAD);
      break;
    case FP_BITE: {
      const bool on = (in / 120) % 2 == 0;
      uiDrawTextCenter(CX, 60, 40, 320, UIT_BIG, UIT_MID, T(S_FISH_HOOK), on ? UI_BAR_BAD : ink);
      break;
    }
    case FP_REEL: {
      // tension: green, then the red zone past 1.0; and how far it has to come
      const int bw = 220, bx0 = CX - bw / 2;
      gfx->fillRoundRect(bx0, 62, bw, 16, 7, UI_TRACK);
      const int redX = bx0 + (int)(bw / 1.3f);
      gfx->fillRect(redX, 64, bx0 + bw - 2 - redX, 12, C565(0xf0, 0xb0, 0xa8));
      float t = fishFight.tension / 1.3f; t = t < 0 ? 0 : t > 1 ? 1 : t;
      const bool red = fishFight.tension > 1.0f;
      gfx->fillRoundRect(bx0 + 2, 64, (int)((bw - 4) * t), 12, 6, red ? UI_BAR_BAD : UI_BAR_OK);
      float p = fishFight.progress / 1.0f; p = p < 0 ? 0 : p > 1 ? 1 : p;
      gfx->fillRoundRect(bx0 + 30, 84, bw - 60, 8, 4, UI_TRACK);
      gfx->fillRoundRect(bx0 + 30, 84, (int)((bw - 60) * p), 8, 4, UI_CARE_JOY);
      uiDrawTextCenter(CX, 100, 24, 320, UIT_SMALL, UIT_TINY, red ? T(S_FISH_EASE) : T(S_FISH_REEL), red ? UI_BAR_BAD : ink);
      break;
    }
    case FP_RESULT:
      if (fishResult == FR_LANDED) {
        fishDrawFish(CX + 20, 150, fishSize, now);
        snprintf(b, sizeof(b), T(S_FISH_CM_FMT), (unsigned)fishSize);
        uiDrawTextCenter(CX, 64, 32, 300, UIT_MID, UIT_SMALL, b, ink);
      } else {
        const StrId s = fishResult == FR_SNAPPED ? S_FISH_SNAP : S_FISH_AWAY;
        uiDrawTextCenter(CX, 66, 30, 320, UIT_MID, UIT_SMALL, T(s), UI_BAR_BAD);
      }
      break;
  }
  gfx->flush();
}

// Emulator shots: put fishing in a given state (0 ready .. 5 session over).
void fishDbgShow(uint8_t which) {
  const uint32_t now = millis();
  startFishingGame();
  fishPower = 0.8f; fishBobX = CX + 50; fishBobY = FISH_NEAR_Y - 0.8f * (FISH_NEAR_Y - FISH_FAR_Y);
  if (which == 1) fishStartWait(now);
  else if (which == 2) fishSetPhase(FP_BITE, now);
  else if (which == 3) { fishHook(now); fishFight.progress = 0.4f; fishFight.tension = 1.1f; }
  else if (which == 4) { fishCast = 1; fishSize = 46; fishResult = FR_LANDED; fishSetPhase(FP_RESULT, now); }
  else if (which == 5) {
    fishCast = 3; fishCaught = 2; fishTotalCm = 71; fishBestCm = 46;
    fishFinish();
  }
}

// ---------- the fork's games, as one ----------
void forkGameTap(int16_t x, int16_t y) {
  // tilt, brace, catch and balance read the held finger instead of taps
  if (rhyOpen) rhyTap(x, y);
  else if (seqOpen) seqTap(x, y);
  else if (sumoOpen) sumoTap(x, y);
  else if (strikeOpen) strikeTap(x, y);
  else if (fishOpen) fishTap(x, y);
}

// Leaving banks what was earned, as every other game does.
void leaveForkGame() {
  if (tiltOpen) { tiltFinish(); tiltOpen = false; }
  if (rhyOpen) { rhyFinish(); rhyOpen = false; }
  if (seqOpen) { seqFinish(); seqOpen = false; }
  if (braceOpen) { braceFinish(); braceOpen = false; }
  if (sumoOpen) { sumoFinish(); sumoOpen = false; }
  if (strikeOpen) { strikeFinish(); strikeOpen = false; }
  if (catchOpen) { catchFinish(); catchOpen = false; }
  if (balOpen) { balFinish(); balOpen = false; }
  if (fishOpen) { if (fishCast) fishFinish(); else { imuSetGyro(false); if (!gStepCounterEnabled) imuSetEnabled(false); } fishOpen = false; }
}

void renderForkGame() {
  if (tiltOpen) renderTilt();
  else if (rhyOpen) renderRhythm();
  else if (seqOpen) renderMemory();
  else if (braceOpen) renderBrace();
  else if (sumoOpen) renderSumo();
  else if (strikeOpen) renderStrike();
  else if (catchOpen) renderCatch();
  else if (balOpen) renderBalance();
  else if (fishOpen) renderFishing();
}

// ---------- team select ----------
// Which creatures come to this fight. It exists because hard mode caps your
// team to the leader's size, so the difference between a sweep and a wipe is
// bringing the right type -- and the squad used to be simply whoever sat first
// in the party.

// candidate n: 0 = the live pet, 1..PARTY_SLOTS = banked members
bool pickExists(uint8_t n) {
  if (n == 0) return !pet.isEgg();
  return n <= PARTY_SLOTS && !party.slots[n - 1].empty();
}
uint8_t pickChosen() {
  uint8_t c = 0;
  for (uint8_t n = 0; n <= PARTY_SLOTS; n++)
    if (pickExists(n) && (squadMask & (1 << n))) c++;
  return c;
}
uint8_t pickCandidates() {
  uint8_t c = 0;
  for (uint8_t n = 0; n <= PARTY_SLOTS; n++)
    if (pickExists(n)) c++;
  return c;
}
// Trims the selection to the first `cap` candidates. The default used to be
// "everything", which with a live pet plus six banked is seven against a cap of
// six -- so the screen opened already invalid.
// Fork: the weekly challenge's rule decides who may come at all.
static int16_t pickDex(uint8_t n) { return n == 0 ? pet.speciesId : party.slots[n - 1].dex; }
bool pickAllowed(uint8_t n) {
  if (!pickExists(n)) return false;
  if (pickTrainer == PICK_CHAL) return challengeAllowsMon(challengeCurrent(), pickDex(n));
  return true;
}
// How many may come, at most and at least, for the fight being set up.
uint8_t pickCap() {
  if (pickTrainer == PICK_TOWER) return TOWER_TEAM;
  if (pickTrainer == PICK_CHAL) return challengeSquadMax(challengeCurrent());
  if (pickRematch) return TRAINER_TEAM_MAX;
  return squadCap(pickTrainer, pickHard);
}
uint8_t pickMin() { return pickTrainer == PICK_CHAL ? challengeSquadMin(challengeCurrent()) : 1; }
// FIGHT is live: the count is in range and everyone chosen may come.
bool pickReady() {
  const uint8_t c = pickChosen();
  if (c < pickMin() || c > pickCap()) return false;
  for (uint8_t n = 0; n <= PARTY_SLOTS; n++)
    if (pickExists(n) && (squadMask & (1 << n)) && !pickAllowed(n)) return false;
  return true;
}
void pickDefault(uint8_t cap) {
  squadMask = 0;
  uint8_t taken = 0;
  for (uint8_t n = 0; n <= PARTY_SLOTS && taken < cap; n++)
    if (pickAllowed(n)) { squadMask |= (1 << n); taken++; }
}

static void drawPickCell(uint8_t n, int x, int y, uint8_t capLvl, bool exact = false) {
  bool on = (squadMask & (1 << n)) != 0 && pickAllowed(n);
  const bool barred = !pickAllowed(n);   // fork: the weekly rule says no
  int16_t dex; uint16_t lvl; const char *nm; bool shiny;
  if (n == 0) {
    dex = pet.speciesId; lvl = pet.level(); shiny = pet.shiny;
    nm = pet.nick[0] ? pet.nick : DEX_TBL[dex].name;
  } else {
    const PartyMon &m = party.slots[n - 1];
    dex = m.dex; lvl = m.level; shiny = m.shiny;
    nm = m.nick[0] ? m.nick : DEX_TBL[dex].name;
  }
  if (capLvl && (lvl > capLvl || exact)) lvl = capLvl;   // show the level it will FIGHT at
  gfx->fillRoundRect(x, y, PICK_CELL_W, PICK_CELL_H, 10, on ? UI_BG_DAY : UI_TRACK);
  gfx->drawRoundRect(x, y, PICK_CELL_W, PICK_CELL_H, 10, on ? UI_INK : 0x8410);
  const uint8_t *th = thumbs.get(dex);
  if (th) drawThumb(th, x - 12, y - 6, 2, !on);
  uint16_t ink = on ? UI_INK : 0x8410;
  uiDrawTextLeft(x + 52, y + 8, 15, on ? 70 : 90, UIT_MICRO, UIT_MICRO, nm, ink);
  char l[16];
  snprintf(l, sizeof(l), "Lv.%u%s", (unsigned)lvl, shiny ? " *" : "");
  uiDrawTextLeft(x + 52, y + 25, 14, 90, UIT_MICRO, UIT_MICRO, l, ink);
  // its typing is the whole reason you are on this screen
  const DexEntry &d = DEX_TBL[dex];
  uint16_t tcol = on ? d.accent : 0x8410;
  uiDrawTextLeft(x + 52, y + 42, 13, 90, UIT_MICRO, UIT_MICRO, typeName(d.type1), tcol);
  if (d.type2 != T_NONE) {
    uiDrawTextLeft(x + 52, y + 56, 13, 90, UIT_MICRO, UIT_MICRO, typeName(d.type2), tcol);
  }
  if (on) {
    gfx->fillCircle(x + PICK_CELL_W - 16, y + 16, 9, UI_ACCENT);
    uiDrawTextCenter(x + PICK_CELL_W - 16, y + 8, 16, 16, UIT_MICRO, UIT_MICRO, "*", UI_CREAM);
  }
  if (barred) {   // fork: a cross over one the rule turns away
    gfx->drawLine(x + 8, y + 8, x + PICK_CELL_W - 8, y + PICK_CELL_H - 8, UI_BAR_BAD);
    gfx->drawLine(x + PICK_CELL_W - 8, y + 8, x + 8, y + PICK_CELL_H - 8, UI_BAR_BAD);
  }
  // fork: what it holds, at the cell's foot
  const ItemKey h = holderHeld(n);
  if (h != ITEM_NONE && !(pickTrainer == PICK_CHAL && challengeItemsOff(challengeCurrent())))
    drawItemIcon(h, x + PICK_CELL_W - 18, y + PICK_CELL_H - 16, 1);
}

// Fork: FIGHT on the Tower, the weekly challenge or a rematch.
static bool pickStartTeamFight() {
  if (pickTrainer == PICK_TOWER) {
    const TowerTeam *tt = towerNextTeam();
    if (!tt) return false;
    return startTeamFight(BK_TOWER, towerFoeName(towerFloor()), tt->mon, tt->count, tt->iv, tt->smart,
                          tt->heldItem, tt->heldSlot, 0, TOWER_LEVEL, TOWER_TEAM, false);
  }
  if (pickTrainer == PICK_CHAL) {
    const ChalWeek &c = challengeCurrent();
    if (!challengeTeamDrawable(c) || challengeDone()) return false;
    TrainerMon tm[TRAINER_TEAM_MAX];
    const uint8_t n = challengeTeam(c, tm);
    const bool off = challengeItemsOff(c);
    uint8_t slot = 0;
    const ItemKey held = off ? ITEM_NONE : btlRollFoeHeld(tm, n, false, &slot);
    const Trainer &tr = TRAINER_SETS[c.region % GYM_REGIONS].list[c.leader % TRAINER_GYMS];
    return startTeamFight(BK_CHAL, tr.name, tm, n, CHAL_IV, true, held, slot,
                          challengeYourCap(c), 0, challengeSquadMax(c), off);
  }
  // a rematch: the stronger team, never a badge
  TrainerMon tm[TRAINER_TEAM_MAX];
  const uint8_t n = rematchTeam(pickRegion, pickTrainer, tm);
  if (!n) return false;
  uint8_t slot = 0;
  const ItemKey held = btlRollFoeHeld(tm, n, true, &slot);
  gymRegion = pickRegion;
  btlTeamIdx = pickTrainer;
  return startTeamFight(BK_REMATCH, PICK_TRAINERS[pickTrainer].name, tm, n, REMATCH_IV, true, held, slot,
                        0, 0, TRAINER_TEAM_MAX, false);
}

void renderPick() {
  gfx->fillScreen(RGB565_BLACK);
  gfx->fillCircle(CX, CY, 231, UI_BG_DAY);
  uint8_t cap = pickCap();
  uint8_t top = 0;          // the level cap shown on each cell; 0 = uncapped
  bool exact = false;
  char head[40];
  if (pickTrainer == PICK_LAN) {
    snprintf(head, sizeof(head), "%s: %s", T(S_LAN),
             lanWantHost ? T(S_LAN_HOST) : T(S_LAN_JOIN));
  } else if (pickTrainer == PICK_TOWER) {   // fork
    snprintf(head, sizeof(head), T(S_TW_FLOOR_FMT), (unsigned)towerFloor());
    top = TOWER_LEVEL;
    exact = true;
  } else if (pickTrainer == PICK_CHAL) {    // fork
    char rule[32];
    chalRuleText(challengeCurrent(), rule, sizeof(rule));
    snprintf(head, sizeof(head), "%s", rule);
    top = challengeYourCap(challengeCurrent());
  } else if (pickRematch) {                 // fork
    uint8_t cnt = 0;
    top = rematchTopCached(pickRegion % GYM_REGIONS, pickTrainer, &cnt);
    snprintf(head, sizeof(head), "%s  Lv.%u x%u", PICK_TRAINERS[pickTrainer].name, top, cnt);
  } else {
    const Trainer &t = PICK_TRAINERS[pickTrainer];
    for (int k = 0; k < t.count; k++)
      if (t.team[k].level > top) top = t.team[k].level;
    snprintf(head, sizeof(head), "%s  Lv.%u x%u", t.name, top, t.count);
  }
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(2);
  gfx->setCursor(CX - (int)strlen(head) * 6, 44);
  gfx->print(head);
  char sub[28];
  snprintf(sub, sizeof(sub), T(S_PICK_FMT), pickChosen(), cap);
  gfx->setTextSize(1);
  gfx->setTextColor(pickChosen() > cap || pickChosen() < pickMin() ? UI_BAR_BAD : UI_TRACK);
  gfx->setCursor(CX - (int)strlen(sub) * 3, 68);
  gfx->print(sub);

  uint8_t seen = 0, drawn = 0;
  for (uint8_t n = 0; n <= PARTY_SLOTS; n++) {
    if (!pickExists(n)) continue;
    if (seen++ < pickPage * PICK_PER_PAGE) continue;
    if (drawn >= PICK_PER_PAGE) break;
    drawPickCell(n, PICK_X(drawn), PICK_Y(drawn), top, exact);
    drawn++;
  }

  bool ok = pickReady();
  const char *pLbls[2] = { T(S_BACK), T(S_FIGHT) };
  uint8_t pTier = uiUniformTier(UIT_SMALL, UIT_MICRO, pLbls, 2, PICK_BTN_W - 12);
  gfx->fillRoundRect(PICK_BACK_X, PICK_GO_Y, PICK_BTN_W, PICK_BTN_H, 12, UI_TRACK);
  gfx->drawRoundRect(PICK_BACK_X, PICK_GO_Y, PICK_BTN_W, PICK_BTN_H, 12, UI_INK);
  uiDrawTextCenter(PICK_BACK_X + PICK_BTN_W / 2, PICK_GO_Y, PICK_BTN_H, PICK_BTN_W - 12,
                   pTier, pTier, T(S_BACK), UI_INK);
  gfx->fillRoundRect(PICK_GO_X, PICK_GO_Y, PICK_BTN_W, PICK_BTN_H, 12,
                     ok ? UI_ACCENT : UI_TRACK);
  gfx->drawRoundRect(PICK_GO_X, PICK_GO_Y, PICK_BTN_W, PICK_BTN_H, 12, UI_INK);
  uiDrawTextCenter(PICK_GO_X + PICK_BTN_W / 2, PICK_GO_Y, PICK_BTN_H, PICK_BTN_W - 12,
                   pTier, pTier, T(S_FIGHT), ok ? UI_CREAM : 0x8410);
  uiChrome();
  gfx->flush();
}

void pickTap(int16_t x, int16_t y) {
  if (y >= PICK_GO_Y && y <= PICK_GO_Y + PICK_BTN_H &&
      x >= PICK_BACK_X && x <= PICK_BACK_X + PICK_BTN_W) {   // BACK
    sfxPlay(SFX_TAP);
    pickOpen = false;
    if (pickTrainer == PICK_LAN) { lanOpen = true; }
    else if (pickTrainer == PICK_TOWER || pickTrainer == PICK_CHAL) { /* its page is still open */ }
    else { gymOpen = true; }
    return;
  }
  if (y >= PICK_GO_Y && y <= PICK_GO_Y + PICK_BTN_H &&
      x >= PICK_GO_X && x <= PICK_GO_X + PICK_BTN_W) {
    if (!pickReady()) return;   // GO stays inert
    sfxPlay(SFX_TAP);
    pickOpen = false;
    if (pickTrainer == PICK_TOWER || pickTrainer == PICK_CHAL || pickRematch) {   // fork
      if (!pickStartTeamFight()) sfxPlay(SFX_DENY);
      return;
    }
    if (pickTrainer == PICK_LAN) {
      // The squad is chosen BEFORE the radio comes up, so what gets offered to
      // the peer is what the player picked -- lanOffer() builds lan.mine from
      // squadMask, and the fight is then rebuilt from lan.mine rather than from
      // the party (see startLinkBattle).
      lanOffer(lanWantHost);
      lanOpen = true;
      return;
    }
    // The fight has to be the one the picker just showed you. startTrainerBattle()
    // snapshots gymRegion into btlRegion, so handing the picker's own region back
    // to the chooser here is what keeps the cap you were shown, the leader you
    // were shown and the ladder the badge lands on all the same region -- without
    // giving the function a second source of truth to disagree with.
    gymRegion = pickRegion;
    startTrainerBattle(pickTrainer, pickHard);
    return;
  }
  uint8_t seen = 0, drawn = 0;
  for (uint8_t n = 0; n <= PARTY_SLOTS; n++) {
    if (!pickExists(n)) continue;
    if (seen++ < pickPage * PICK_PER_PAGE) continue;
    if (drawn >= PICK_PER_PAGE) break;
    int cx0 = PICK_X(drawn), cy0 = PICK_Y(drawn);
    drawn++;
    if (x < cx0 || x > cx0 + PICK_CELL_W || y < cy0 || y > cy0 + PICK_CELL_H) continue;
    if (!pickAllowed(n)) { sfxPlay(SFX_DENY); return; }   // fork: the weekly rule
    squadMask ^= (1 << n);
    sfxPlay(SFX_TAP);
    return;
  }
}

// ---------- LAN battle ----------
// Pairing on a touch-only screen: one device hosts, the other joins, and the
// protocol does the rest. There is no MAC entry because there is no keyboard
// worth typing one on.
void renderLan() {
  gfx->fillScreen(RGB565_BLACK);
  gfx->fillCircle(CX, CY, 231, UI_BG_DAY);
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(2);
  gfx->setCursor(CX - strlen(T(S_LAN)) * 6, 44);
  gfx->print(T(S_LAN));

  const char *msg = T(S_LAN_PICK);
  switch (lan.state) {
    case LINK_HANDSHAKE:
    case LINK_LISTENING: msg = T(S_LAN_WAIT); break;
    case LINK_SQUADS:    msg = T(S_LAN_WAIT); break;
    case LINK_READY:     msg = T(S_LAN_READY); break;
    case LINK_REFUSED:   msg = T(S_LAN_REFUSED); break;
    case LINK_LOST:      msg = T(S_LAN_GONE); break;
    case LINK_DONE:      msg = lan.youWon ? T(S_BTL_WIN) : T(S_BTL_LOSE); break;
    default: break;
  }
  gfx->setTextColor((lan.state == LINK_REFUSED || lan.state == LINK_LOST)
                      ? UI_BAR_BAD : UI_TRACK);
  gfx->setTextSize(1);
  gfx->setCursor(CX - (int)strlen(msg) * 3, 76);
  gfx->print(msg);

  if (lan.state == LINK_OFF || lan.state == LINK_REFUSED ||
      lan.state == LINK_LOST) {
    const char *lab[2] = { T(S_LAN_HOST), T(S_LAN_JOIN) };
    for (int i = 0; i < 2; i++) {
      int y = 120 + i * 70;
      gfx->fillRoundRect(90, y, 286, 56, 12, UI_BG_DAY);
      gfx->drawRoundRect(90, y, 286, 56, 12, UI_INK);
      gfx->setTextColor(UI_INK);
      gfx->setTextSize(2);
      gfx->setCursor(CX - (int)strlen(lab[i]) * 6, y + 20);
      gfx->print(lab[i]);
    }
  } else if (lan.state == LINK_READY) {
    char l[40];
    if (lan.peerName[0]) {
      gfx->setTextColor(UI_INK);
      gfx->setTextSize(2);
      gfx->setCursor(CX - (int)strlen(lan.peerName) * 6, 130);
      gfx->print(lan.peerName);
    }
    snprintf(l, sizeof(l), T(S_LAN_VS), lan.theirsN);
    gfx->setTextColor(UI_INK);
    gfx->setTextSize(2);
    gfx->setCursor(CX - (int)strlen(l) * 6, 150);
    gfx->print(l);
    gfx->fillRoundRect(120, 220, 226, 56, 12, UI_ACCENT);
    gfx->drawRoundRect(120, 220, 226, 56, 12, UI_INK);
    gfx->setTextColor(UI_CREAM);
    gfx->setCursor(CX - strlen(T(S_FIGHT)) * 6, 240);
    gfx->print(T(S_FIGHT));
  } else if (lan.state == LINK_DONE) {
    // Both squads are still in hand on both devices, so going again costs one
    // packet -- there is nothing to re-exchange.
    if (lan.peerName[0]) {
      gfx->setTextColor(UI_INK);
      gfx->setTextSize(2);
      gfx->setCursor(CX - (int)strlen(lan.peerName) * 6, 140);
      gfx->print(lan.peerName);
    }
    gfx->fillRoundRect(120, 220, 226, 56, 12, UI_BG_DAY);
    gfx->drawRoundRect(120, 220, 226, 56, 12, UI_INK);
    gfx->setTextColor(UI_INK);
    gfx->setTextSize(2);
    gfx->setCursor(CX - strlen(T(S_LAN_REMATCH)) * 6, 240);
    gfx->print(T(S_LAN_REMATCH));
  }
  gfx->setTextColor(UI_INK_SOFT);
  gfx->setTextSize(2);
  gfx->setCursor(CX - strlen(T(S_BACK)) * 6, 392);
  gfx->print(T(S_BACK));
  gfx->flush();
}

// Hands our chosen squad to the link, then announces.
// Leaving deliberately: tell the peer so it reports at once instead of sitting
// out the timeout, then free the radio -- it costs real current.
void lanLeave() {
  if (lan.live()) lan.sendBye();
  linkNowEnd();
  lan.state = LINK_OFF;
}

static void lanOffer(bool host) {
  // The squad is built BEFORE the radio is touched. What we advertise has to be
  // exactly what the player just chose in the picker, and that does not depend
  // on whether the radio comes up -- doing it the other way round meant a
  // failed radio skipped the squad entirely and left nothing to inspect.
  lan.begin(host, pet.trainerName);
  snprintf(lan.peerName, sizeof(lan.peerName), "%s", pet.trainerName);
  btlItemsOff = false;
  buildSquad(0, TRAINER_TEAM_MAX, squadMask);
  for (uint8_t i = 0; i < btlSquadN; i++) {
    LinkMon m;
    linkMonFrom(m, btlSquad[i]);
    lan.addMon(m);
  }
  if (!linkNowBegin(&lan)) {          // no radio: say so rather than hanging
    lan.state = LINK_REFUSED;
    return;
  }
  // BOTH sides announce. Which of them ends up hosting is settled by id inside
  // the hello, so the buttons are only a preference -- two players who both tap
  // HOST still get a working fight instead of two authorities, and two who both
  // tap JOIN still get one instead of mutual silence.
  lan.start();
}

// To the squad picker of a LAN fight as the host or the joiner (the HOST / JOIN buttons, and a
// friend's accepted battle invitation).
void lanGoPick(bool host) {
  lanWantHost = host;
  lanOpen = false;
  pickTrainer = PICK_LAN;
  pickRematch = false;
  pickHard = false;
  pickRegion = gymRegion;   // no ladder in a LAN fight; kept in step anyway
  pickPage = 0;
  pickDefault(squadCap(PICK_LAN, false));
  pickOpen = true;
}

void lanTap(int16_t x, int16_t y) {
  if (lan.state == LINK_OFF || lan.state == LINK_REFUSED ||
      lan.state == LINK_LOST) {
    for (int i = 0; i < 2; i++) {
      int by = 120 + i * 70;
      if (x < 90 || x > 376 || y < by || y > by + 56) continue;
      sfxPlay(SFX_TAP);
      lanGoPick(i == 0);
      return;
    }
  } else if (lan.state == LINK_READY) {
    if (x >= 120 && x <= 346 && y >= 220 && y <= 276) {
      sfxPlay(SFX_TAP);
      lanOpen = false;
      startLinkBattle();
      return;
    }
  } else if (lan.state == LINK_DONE) {
    if (x >= 120 && x <= 346 && y >= 220 && y <= 276) {
      sfxPlay(SFX_TAP);
      lan.sendRematch();      // both sides go back to READY and tap FIGHT
      return;
    }
  }
  if (y > 370) { lanLeave(); lanOpen = false; }   // back
}

// ---------- gym list ----------
void renderGyms() {
  gfx->fillScreen(RGB565_BLACK);
  gfx->fillCircle(CX, CY, 231, UI_BG_DAY);
  // The ladder's own region in the title, since a vertical swipe moves between
  // three of them and "GYMS" alone would not say which you are looking at.
  char title[28];
  snprintf(title, sizeof(title), "%s %s", TRAINER_SETS[gymRegion % GYM_REGIONS].region,
           T(S_GYMS));
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(2);
  gfx->setCursor(CX - (int)strlen(title) * 6, 42);
  gfx->print(title);
  // The badge count used to sit here, directly behind the difficulty pill. The
  // region chooser already shows it per region, which is where you are choosing
  // from, so it was both redundant and in the way.
  // difficulty pill: hard caps YOUR team to the leader's size and level, so it
  // is a different ladder with its own badges rather than a damage multiplier
  if (gymRematch && !rematchUnlockedFor(pet, gymRegion % GYM_REGIONS)) gymRematch = false;
  const char *dif = T(gymRematch ? S_REMATCH : gymHard ? S_HARD : S_EASY);
  int dw = (int)strlen(dif) * 12 + 48;      // wider as well as taller
  if (dw < 120) dw = 120;
  gfx->fillRoundRect(CX - dw / 2, GYMDIF_Y, dw, GYMDIF_H, 12,
                     gymRematch ? UI_ACCENT : gymHard ? UI_BAR_BAD : UI_TRACK);
  gfx->setTextColor(gymHard || gymRematch ? UI_CREAM : UI_INK);
  gfx->setTextSize(2);
  gfx->setCursor(CX - (int)strlen(dif) * 6, GYMDIF_Y + 14);
  gfx->print(dif);

  for (int i = 0; i < GYM_ROWS; i++) {
    uint8_t idx = gymPage * GYM_ROWS + i;
    if (idx >= TRAINER_COUNT) break;
    const Trainer &t = TRAINERS[idx];
    int rx, y, rw, rh;
    gymRowRect(i, &rx, &y, &rw, &rh);
    const uint8_t rg = gymRegion % GYM_REGIONS;
    bool done = gymRematch ? rematchWon(rg, idx) : pet.hasBadge(gymRegion, idx, gymHard);
    bool open_ = gymRematch ? rematchOpenFor(pet, rg, idx) : gymUnlocked(idx, gymHard);
    gfx->fillRoundRect(rx, y, rw, rh, 10, done ? UI_TRACK : UI_BG_DAY);
    gfx->drawRoundRect(rx, y, rw, rh, 10, open_ ? UI_INK : UI_TRACK);
    uiDrawTextLeft(rx + 14, y + 5, 20, rw - 44, UIT_SMALL, UIT_TINY,
                   t.name, open_ ? UI_INK : UI_TRACK);
    uiDrawTextLeft(rx + 14, y + 27, 15, rw - 104, UIT_MICRO, UIT_MICRO,
                   open_ ? t.place : T(S_LOCKED), UI_INK_SOFT);
    // the level of the strongest creature: the honest measure of the wall
    uint8_t top = 0, cnt = t.count;
    for (int k = 0; k < t.count; k++)
      if (t.team[k].level > top) top = t.team[k].level;
    if (gymRematch && open_) top = rematchTopCached(rg, idx, &cnt);   // fork: the stronger team
    char lv[16];
    snprintf(lv, sizeof(lv), "Lv.%u x%u", top, cnt);
    uiDrawTextRight(rx + rw - 14, y + 27, 15, 92, UIT_MICRO, UIT_MICRO,
                    lv, done ? UI_BAR_OK : (open_ ? UI_INK : UI_TRACK));
    if (done) {
      uiDrawTextRight(rx + rw - 14, y + 6, 18, 20, UIT_SMALL, UIT_SMALL, "*", UI_BAR_OK);
    }
  }
  uiChrome();
  gfx->flush();
}

// ---------- fork: the BATTLE stop's chooser (2026-12-19) ----------
// A list of three regions a page, paged by the rim, became ONE region at a time:
// `<  KANTO  >` to move between them (the same arrows as Explore), the next badge
// there is to win drawn large, the region's eight badges in a row, and the whole
// middle is the button that opens the ladder. (LAN BATTLE is on the friends page now, and
// the Battle Tower is the next page of this stop.)
// The rim is now free to run the stop's sections (BATTLE, EXPLORE, WEEKLY).
#define GP_X 105
#define GP_Y 40
#define GP_W 256
#define GP_H 50
#define GP_ARROW_W 80
#define GP_DISC_Y 168
#define GP_BTN_X 133
#define GP_BTN_Y 326
#define GP_BTN_W 200
#define GP_BTN_H UI_TAP_MIN

static bool gymDone(uint8_t rg, uint8_t idx) {
  return gymRematch ? rematchWon(rg, idx) : pet.hasBadge(rg, idx, gymHard);
}
// The first trainer of this ladder not yet beaten; *all when there is none.
static uint8_t gymNextIdx(uint8_t rg, bool *all) {
  for (uint8_t i = 0; i < TRAINER_COUNT; i++)
    if (!gymDone(rg, i)) { if (all) *all = false; return i; }
  if (all) *all = true;
  return (uint8_t)(TRAINER_COUNT - 1);
}
// A badge at 1x, 2x or 3x; a stand-in disc in the leader's type colour where a
// region has no art (the Elite 4 and the Champion never do).
static void drawBadgeAt(int cx, int cy, uint8_t rg, uint8_t i, int scale) {
  const BadgeArt *a = badgeArtFor(rg, i);
  if (!a) {
    const int r = BADGE_PX * scale / 2 - 4;
    gfx->fillCircle(cx, cy, r, typeColor(TRAINER_SETS[rg].list[i].type));
    gfx->drawCircle(cx, cy, r, UI_INK);
    gfx->drawCircle(cx, cy, r - 1, UI_INK);
    return;
  }
  const int x0 = cx - BADGE_PX * scale / 2, y0 = cy - BADGE_PX * scale / 2;
  for (int r = 0; r < BADGE_PX; r++)
    for (int c = 0; c < BADGE_PX; c++) {
      const uint8_t v = a->idx[r * BADGE_PX + c];
      if (v == 0xFF) continue;
      gfx->fillRect(x0 + c * scale, y0 + r * scale, scale, scale, a->pal[v]);
    }
}

static void renderGymPick() {
  const uint8_t rg = (uint8_t)(gymRegion % GYM_REGIONS);
  if (gymRematch && !rematchUnlockedFor(pet, rg)) gymRematch = false;
  const bool open = regionAvailable(rg);
  bool all = false;
  const uint8_t nx = gymNextIdx(rg, &all);
  const Trainer &t = TRAINER_SETS[rg].list[nx];

  gfx->fillScreen(RGB565_BLACK);
  gfx->fillCircle(CX, CY, 231, UI_BG_DAY);

  // the region, with arrows
  gfx->fillRoundRect(GP_X, GP_Y, GP_W, GP_H, 16, UI_WHITE);
  gfx->drawRoundRect(GP_X, GP_Y, GP_W, GP_H, 16, UI_INK);
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(3);
  const int ay = GP_Y + (GP_H - 24) / 2;
  gfx->setCursor(GP_X + 20, ay);
  gfx->print("<");
  gfx->setCursor(GP_X + GP_W - 38, ay);
  gfx->print(">");
  uiDrawTextCenter(CX, GP_Y, GP_H, GP_W - 2 * 52, UIT_MID, UIT_SMALL, TRAINER_SETS[rg].region,
                   open ? UI_INK : UI_TRACK);

  // how far along, and on which difficulty
  char cap[48], bd[20];
  uint8_t won = 0;   // the eight gym badges only: the Elite 4 and Champion set bits too
  for (uint8_t i = 0; i < TRAINER_GYMS; i++) if (gymDone(rg, i)) won++;
  snprintf(bd, sizeof(bd), T(S_BADGES_FMT), won);
  snprintf(cap, sizeof(cap), "%s  %s", bd, T(gymRematch ? S_REMATCH : gymHard ? S_HARD : S_EASY));
  uiDrawTextCenter(CX, GP_Y + GP_H, 16, 300, UIT_SMALL, UIT_MICRO, cap, UI_INK_SOFT);

  // the next badge, big
  drawBadgeAt(CX, GP_DISC_Y, rg, nx, 3);
  uiDrawTextCenter(CX, GP_DISC_Y + 50, 22, 280, UIT_MID, UIT_SMALL, t.name, open ? UI_INK : UI_TRACK);
  if (all) {   // every trainer beaten: a gold star either side of the name
    const int hw = uiTextWidth(UIT_MID, t.name) / 2 + 18;
    uiDrawTextCenter(CX - hw, GP_DISC_Y + 50, 22, 24, UIT_MID, UIT_SMALL, "*", 0xFDE0);
    uiDrawTextCenter(CX + hw, GP_DISC_Y + 50, 22, 24, UIT_MID, UIT_SMALL, "*", 0xFDE0);
  }
  uiDrawTextCenter(CX, GP_DISC_Y + 74, 14, 240, UIT_MICRO, UIT_MICRO, open ? t.place : T(S_NEED_PACK), UI_INK_SOFT);

  // the region's eight badges: won ones in colour, the next ringed
  for (uint8_t i = 0; i < TRAINER_GYMS; i++) {
    const int bx = CX - (TRAINER_GYMS * 38) / 2 + 19 + i * 38, by = 288;
    if (gymDone(rg, i)) drawBadgeAt(bx, by, rg, i, 1);
    else gfx->drawCircle(bx, by, 14, UI_TRACK);
    if (!all && i == nx) gfx->drawCircle(bx, by, 18, UI_ACCENT);
  }

  // the way in
  gfx->fillRoundRect(GP_BTN_X, GP_BTN_Y, GP_BTN_W, GP_BTN_H, 14, open ? UI_ACCENT : UI_TRACK);
  gfx->drawRoundRect(GP_BTN_X, GP_BTN_Y, GP_BTN_W, GP_BTN_H, 14, open ? UI_INK : UI_INK_SOFT);
  uiDrawTextCenter(CX, GP_BTN_Y, GP_BTN_H, GP_BTN_W - 20, UIT_MID, UIT_SMALL, T(S_GYMS), open ? UI_WHITE : UI_INK_SOFT);

  gfx->setTextColor(UI_INK_SOFT);
  gfx->setTextSize(2);
  gfx->setCursor(CX - strlen(T(S_BACK)) * 6, 392);
  gfx->print(T(S_BACK));
  uiChrome();
  gfx->flush();
}

// Where the arrows and the way in are, so a test can tap them without restating the numbers.
int uiGymArrowX(int dir) { return dir < 0 ? GP_X + GP_ARROW_W / 2 : GP_X + GP_W - GP_ARROW_W / 2; }
int uiGymArrowY() { return GP_Y + GP_H / 2; }
int uiGymEnterY() { return GP_DISC_Y; }

static bool gymPickTap(int16_t x, int16_t y) {
  if (y >= GP_Y && y <= GP_Y + GP_H + 14 && x >= GP_X && x <= GP_X + GP_W) {
    if (x <= GP_X + GP_ARROW_W || x >= GP_X + GP_W - GP_ARROW_W) {   // < and >, wrapping
      const int step = x <= GP_X + GP_ARROW_W ? GYM_REGIONS - 1 : 1;
      gymRegion = (uint8_t)((gymRegion + step) % GYM_REGIONS);
      sfxPlay(SFX_TAP);
    }
    return true;
  }
  // the whole middle, from the caption down to the foot buttons, opens the ladder
  if (y > GP_Y + GP_H + 14 && y < 378 && x >= 60 && x <= 2 * CX - 60) {
    if (!regionAvailable((uint8_t)(gymRegion % GYM_REGIONS))) { sfxPlay(SFX_DENY); return true; }
    gymPage = 0;
    gymPick = false;
    sfxPlay(SFX_TAP);
    return true;
  }
  return false;
}

// The region pill under a waiting egg. Tapping it cycles; Pet::setRegion swaps
// the egg to that region's creature, keeping the rarity it was granted and
// remembering each region's answer so flipping back and forth is not a re-roll.
#define EGGREG_X 133
#define EGGREG_Y 374
#define EGGREG_W 200
#define EGGREG_H 34
// The hit area is BIGGER than the pill, like the BOX button and the battle
// grid, and for the same reason: a 34 px target is under UI_TAP_MIN and a
// finger is not a stylus.
//
// The guard band matters more than the padding. Missing this pill fell through
// to pet.eggTap(), and THREE taps hatch the egg -- so fumbling at the region
// selector hatched the very egg you were trying to re-aim. A near miss now
// does nothing at all, which is the correct answer for a control whose
// neighbour is irreversible.
#define EGGREG_PAD 16
#define EGGREG_GUARD 14

static void drawEggRegion() {
  char l[24];
  snprintf(l, sizeof(l), "%s >", pet.regionName());
  gfx->fillRoundRect(EGGREG_X, EGGREG_Y, EGGREG_W, EGGREG_H, 10, UI_WHITE);
  gfx->drawRoundRect(EGGREG_X, EGGREG_Y, EGGREG_W, EGGREG_H, 10, UI_INK);
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(2);
  gfx->setCursor(EGGREG_X + (EGGREG_W - (int)strlen(l) * 12) / 2, EGGREG_Y + 9);
  gfx->print(l);
  gfx->setTextColor(UI_INK_SOFT);
  gfx->setTextSize(1);
  gfx->setCursor(CX - (int)strlen(T(S_EGG_REGION)) * 3, EGGREG_Y + EGGREG_H + 6);
  gfx->print(T(S_EGG_REGION));
}

// True if the tap was on the region pill, so the egg does not also get cracked.
// The egg's region pill: its graphic, and the area that actually accepts a tap.
// Exposed so a test can prove the second is bigger than the first and that a
// near miss does not reach pet.eggTap().
void uiEggPillRect(int *x, int *y, int *w, int *h, bool hitArea) {
  int pad = hitArea ? EGGREG_PAD : 0;
  if (x) *x = EGGREG_X - pad;
  if (y) *y = EGGREG_Y - pad;
  if (w) *w = EGGREG_W + 2 * pad;
  if (h) *h = EGGREG_H + 2 * pad;
}

// 1 = cycled the region, -1 = a near miss that must NOT reach the egg, 0 = not
// ours at all.
static int eggRegionTap(int16_t x, int16_t y) {
  if (!pet.isEgg()) return 0;
  int inset = EGGREG_PAD, guard = EGGREG_PAD + EGGREG_GUARD;
  bool hit = x >= EGGREG_X - inset && x <= EGGREG_X + EGGREG_W + inset &&
             y >= EGGREG_Y - inset && y <= EGGREG_Y + EGGREG_H + inset;
  if (hit) {
    pet.setRegion(nextAvailableRegion(pet.region));
    sfxPlay(SFX_TAP);
    return 1;
  }
  bool near = x >= EGGREG_X - guard && x <= EGGREG_X + EGGREG_W + guard &&
              y >= EGGREG_Y - guard && y <= EGGREG_Y + EGGREG_H + guard;
  if (near) { sfxPlay(SFX_DENY); return -1; }
  return 0;
}

// The region chooser used by the Pokedex and the gym ladder. Each row carries
// its own progress, so the screen answers "where am I up to" as well as "where
// do I want to go".
#define RPICK_X 74
#define RPICK_W 318
#define RPICK_H 62
#define RPICK_Y(i) (108 + (i) * 72)
// The page dots sit BETWEEN the last row and the LAN button, not over it.
// They used to be at y=366, which is inside the LAN button (336..380) and on
// top of its label -- invisible until a region chooser had more than one page,
// so it appeared the moment Sinnoh made GYM_REGIONS 4 and went unnoticed
// because swipe_test drives the paging and never looks at the pixels.
#define RPICK_DOTS_Y 325
#define RPICK_DOT_R 5
// Guards, not decoration: both of these are the collision that shipped, and a
// static_assert is the only check that cannot be forgotten when somebody moves
// a button. The dots must clear the LAN button below and the last row above.
static_assert(RPICK_DOTS_Y + RPICK_DOT_R < LANBTN_Y,
              "the region-chooser page dots overlap the LAN button");
static_assert(RPICK_DOTS_Y - RPICK_DOT_R > RPICK_Y(RPICK_PER_PAGE - 1) + RPICK_H,
              "the region-chooser page dots overlap the last region row");

// How many regions this mode lists. Gyms genuinely only exist for three
// (GYM_REGIONS); the Pokedex and the starter screen list every REAL region,
// which is GAL_REGIONS -- REGION_COUNT minus the ALL pseudo-region.
//
// This used to be GYM_REGIONS for ALL THREE MODES, with the names read out of
// TRAINER_SETS -- a trainer table driving the Pokedex chooser. So the moment
// Sinnoh landed it had no row, while the gallery's vertical swipe cycled it
// happily: built, reachable, and looking absent. That is the exact failure the
// chooser was added to prevent.
uint8_t rpickRegions(uint8_t mode) {
  return (mode == RPICK_FOR_GYMS) ? (uint8_t)GYM_REGIONS : (uint8_t)GAL_REGIONS;
}

uint8_t rpickPageCount(uint8_t mode) {
  uint8_t n = rpickRegions(mode);
  uint8_t p = (uint8_t)((n + RPICK_PER_PAGE - 1) / RPICK_PER_PAGE);
  return p ? p : 1;
}

// The chooser WRAPS rather than closing off the end, unlike the other paged
// screens. It is the root of its own screen, and at first boot there is
// nowhere to go back to at all -- exiting would strand the player before they
// have chosen anything.
// Which chooser is on the panel, or 0xFF for none. THE single answer: the
// swipe handler and swipe_test both ask this rather than each deciding.
uint8_t rpickModeNow() {
  switch (uiCurrentScreen()) {
    case SCR_REGION:  return RPICK_FOR_START;
    case SCR_DEXPICK: return RPICK_FOR_DEX;
    case SCR_GYMPICK: return RPICK_FOR_GYMS;
    default: return 0xFF;
  }
}

static bool rpickSwipe(int dir) {
  uint8_t mode = rpickModeNow();
  // fork: the gym chooser steps with arrows now, so the rim is free for the stop's sections
  if (mode == 0xFF || mode == RPICK_FOR_GYMS) return false;
  uint8_t pages = rpickPageCount(mode);
  int p = (int)rpickPage + (dir > 0 ? -1 : 1);
  if (p < 0) p = pages - 1;
  if (p >= pages) p = 0;
  rpickPage = (uint8_t)p;
  sfxPlay(SFX_TAP);
  return true;
}

static void renderRegionPick(uint8_t mode) {
  bool forGyms = (mode == RPICK_FOR_GYMS);
  uint8_t nreg = rpickRegions(mode);
  uint8_t pages = rpickPageCount(mode);
  if (rpickPage >= pages) rpickPage = 0;
  uint8_t first = (uint8_t)(rpickPage * RPICK_PER_PAGE);
  gfx->fillScreen(RGB565_BLACK);
  gfx->fillCircle(CX, CY, 231, UI_BG_DAY);
  char ttl[40];
  if (mode == RPICK_FOR_START) snprintf(ttl, sizeof(ttl), "%s", T(S_CHOOSE_REGION));
  else if (forGyms) snprintf(ttl, sizeof(ttl), "%s", T(S_BATTLE));   // fork: the Battle stop's first page
  else snprintf(ttl, sizeof(ttl), T(S_POKEDEX_FMT),
                pet.dexCountIn(DEXV_COMPLETE, false, 1, DEX_COUNT), DEX_COUNT);
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(2);
  gfx->setCursor(CX - (int)strlen(ttl) * 6, 48);
  gfx->print(ttl);

  for (uint8_t row = 0; row < RPICK_PER_PAGE; row++) {
    uint8_t i = (uint8_t)(first + row);
    if (i >= nreg) break;
    int y = RPICK_Y(row);
    // The sprite pack is the gate. A region without it is drawn GREYED with a
    // reason rather than dropped from the list: hiding it would say "this
    // region does not exist" when what we mean is "download its pack".
    //
    // AND THAT NOW INCLUDES THE GYMS. This read `forGyms || regionAvailable(i)`,
    // so a ladder was always enterable whether its pack was on the card or not --
    // the rule was enforced for the Pokedex and the egg pool and not for its twin,
    // which is the shape CLAUDE.md keeps warning about. The cost was a gym leader
    // opening with a bare dex NUMBER where a creature should be, which trainers.h
    // calls out as the one thing that must not happen. Alola could already do it;
    // Galar and Paldea would have made it ordinary.
    //
    // It fails in the safe direction: gRegionArt defaults to ALL SET, so a board
    // with no card at all keeps every ladder exactly as before.
    bool open = regionAvailable(i);
    gfx->fillRoundRect(RPICK_X, y, RPICK_W, RPICK_H, 12, open ? UI_WHITE : UI_BG_DAY);
    gfx->drawRoundRect(RPICK_X, y, RPICK_W, RPICK_H, 12, open ? UI_INK : UI_TRACK);
    const char *nm = forGyms ? TRAINER_SETS[i].region : REGIONS[i].name;
    // At first boot there is no subtitle: naming the starter here would give
    // away the next screen, and the counts the other two modes show would all
    // read zero on a new save anyway.
    char sub[28];
    sub[0] = 0;
    if (!open)
      snprintf(sub, sizeof(sub), "%s", T(S_NEED_PACK));
    else if (mode == RPICK_FOR_GYMS)
      snprintf(sub, sizeof(sub), T(S_BADGES_FMT), pet.badgeCountIn(i, gymHard));
    else if (mode == RPICK_FOR_DEX)
      snprintf(sub, sizeof(sub), "%u/%u",
               pet.dexCountIn(DEXV_COMPLETE, false, REGIONS[i].lo, REGIONS[i].hi),
               (unsigned)(REGIONS[i].hi - REGIONS[i].lo + 1));
    int subW = sub[0] ? uiTextWidth(UIT_SMALL, sub) : 0;
    int nmMax = sub[0] ? (RPICK_W - 44 - (subW > 130 ? 130 : subW)) : (RPICK_W - 36);
    uiDrawTextLeft(RPICK_X + 18, y, RPICK_H, nmMax, UIT_MID, UIT_SMALL, nm,
                   open ? UI_INK : UI_TRACK);
    if (sub[0]) {
      uiDrawTextRight(RPICK_X + RPICK_W - 18, y, RPICK_H, 130, UIT_SMALL, UIT_MICRO,
                      sub, UI_INK_SOFT);
    }
  }
  if (mode == RPICK_FOR_START) {          // the random starter from any region
    const char *rl = T(S_STARTER_RANDOM);
    gfx->fillRoundRect(LANBTN_X, LANBTN_Y, LANBTN_W, LANBTN_H, 11, UI_WHITE);
    gfx->drawRoundRect(LANBTN_X, LANBTN_Y, LANBTN_W, LANBTN_H, 11, UI_INK);
    gfx->setTextColor(UI_INK);
    gfx->setTextSize(2);
    gfx->setCursor(CX - (int)strlen(rl) * 6, LANBTN_Y + 14);
    gfx->print(rl);
  }
  if (pages > 1) {                        // dots: which page of regions this is
    int total = pages * 16 - 8;
    for (uint8_t d = 0; d < pages; d++) {
      int cx = CX - total / 2 + d * 16;
      if (d == rpickPage) gfx->fillCircle(cx, RPICK_DOTS_Y, RPICK_DOT_R, UI_INK);
      else gfx->drawCircle(cx, RPICK_DOTS_Y, RPICK_DOT_R, UI_TRACK);
    }
  }
  if (mode != RPICK_FOR_START) {          // first boot has nowhere to go back to
    gfx->setTextColor(UI_INK_SOFT);
    gfx->setTextSize(2);
    gfx->setCursor(CX - strlen(T(S_BACK)) * 6, 392);
    gfx->print(T(S_BACK));
  }
  uiChrome();
  gfx->flush();
}

// Returns the region tapped, or -1. Takes the mode because the row on screen is
// an offset into the current page, not the region index -- and because a region
// whose sprite pack is missing must not be selectable, which is the whole point
// of the gate. The chooser still SHOWS it, greyed, saying why.
// Where a region-chooser row is, so a test can tap one without restating the
// geometry. Same reason uiMenuRowCenterY() and uiTrainRowTop() exist.
int uiRegionRowCenterY(int row) { return RPICK_Y(row) + RPICK_H / 2; }
int uiRegionRowX() { return RPICK_X + RPICK_W / 2; }
int uiRegionRowsPerPage() { return RPICK_PER_PAGE; }

int regionPickTap(int16_t x, int16_t y, uint8_t mode) {
  if (x < RPICK_X || x > RPICK_X + RPICK_W) return -1;
  uint8_t nreg = rpickRegions(mode);
  for (uint8_t row = 0; row < RPICK_PER_PAGE; row++) {
    uint8_t i = (uint8_t)(rpickPage * RPICK_PER_PAGE + row);
    if (i >= nreg) break;
    if (y >= RPICK_Y(row) && y <= RPICK_Y(row) + RPICK_H) {
      // Every mode, gyms included -- the draw path greys the row, so the tap path
      // has to refuse it or the two disagree and a greyed row still works.
      if (!regionAvailable(i)) {
        sfxPlay(SFX_DENY);      // locked: say no out loud rather than do nothing
        return -1;
      }
      return i;
    }
  }
  return -1;
}

// ---------- level-up learn prompt ----------
void renderLearn() {
  gfx->fillScreen(RGB565_BLACK);
  gfx->fillCircle(CX, CY, 231, UI_BG_DAY);
  uint8_t mv = pet.learnOffer();
  char head[40];
  const char *nm = pet.nick[0] ? pet.nick : DEX_TBL[pet.speciesId].name;
  snprintf(head, sizeof(head), T(S_LEARN_Q), nm);
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(1);
  gfx->setCursor(CX - (int)strlen(head) * 3, 48);
  gfx->print(head);
  gfx->setTextColor(DEX_TBL[pet.speciesId].accent);
  const char *move = moveName(mv);
  int moveSize = strlen(move) <= 17 ? 3 : 2;
  gfx->setTextSize(moveSize);
  gfx->setCursor(CX - (int)strlen(move) * moveSize * 3, moveSize == 3 ? 66 : 72);
  gfx->print(move);

  for (int i = 0; i < MOVE_SLOTS; i++) drawMoveRow(LEARN_ROW_Y(i), pet.moves[i], false, pet.speciesId);

  gfx->fillRoundRect(70, LEARN_SKIP_Y, 326, 44, 12, UI_TRACK);
  gfx->drawRoundRect(70, LEARN_SKIP_Y, 326, 44, 12, UI_INK);
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(2);
  gfx->setCursor(CX - strlen(T(S_LEARN_SKIP)) * 6, LEARN_SKIP_Y + 14);
  gfx->print(T(S_LEARN_SKIP));
  gfx->flush();
}

// pagina 2: medallas con etiqueta descriptiva
void renderCardMedals() {
  int got = 0;
  for (int i = 0; i < MED_COUNT; i++)
    if (pet.hasMedal(1 << i)) got++;
  char head[20];
  snprintf(head, sizeof(head), T(S_MEDALS_FMT), got, MED_COUNT);
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(3);
  gfx->setCursor(CX - strlen(head) * 9, 48);
  gfx->print(head);

  for (int i = 0; i < MED_COUNT; i++) {
    int x = 28 + (i % 2) * 206, y = 104 + (i / 2) * 54;
    bool g = pet.hasMedal(1 << i);
    gfx->fillRoundRect(x, y, 196, 44, 10, g ? UI_BAR_OK : UI_TRACK);
    if (g) {  // marca de conseguida
      gfx->fillCircle(x + 22, y + 22, 11, UI_BG_DAY);
      uiDrawTextCenter(x + 22, y + 11, 22, 20, UIT_SMALL, UIT_SMALL, "v", UI_BAR_OK);
    }
    uiDrawTextLeft(x + 42, y, 44, 146, UIT_TINY, UIT_MICRO, medalDesc(i),
                   g ? UI_CREAM : 0x8410);
  }
}

// pagina 3: progreso (nivel, evolucion, descuidos) — saca a la luz mecanicas
// que antes eran invisibles (cuanto falta para subir/evolucionar y por que)
void renderCardProgress() {
  const DexEntry &d = DEX_TBL[pet.speciesId];
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(3);
  gfx->setCursor(CX - strlen(T(S_PROGRESS)) * 9, 44);
  gfx->print(T(S_PROGRESS));

  // nivel grande
  char lv[10];
  snprintf(lv, sizeof(lv), T(S_LVL_FMT), pet.level());
  gfx->setTextSize(5);
  gfx->setCursor(CX - strlen(lv) * 15, 86);
  gfx->print(lv);

  // barra de progreso al siguiente nivel (1 nivel = 60 min de juego; the
  // speed setting decides how many real minutes that is)
  uint8_t into = pet.ageMinutes % MINUTES_PER_LEVEL;
  int bx = 93, bw = 280, by = 158, bh = 22;
  gfx->fillRoundRect(bx, by, bw, bh, 6, UI_TRACK);
  int fw = (bw - 4) * into / MINUTES_PER_LEVEL;
  if (fw > 0) gfx->fillRoundRect(bx + 2, by + 2, fw, bh - 4, 5, UI_BAR_OK);
  char nx[26];
  if (pet.sleeping)   // fork: it does not grow asleep, so a countdown would sit still
    snprintf(nx, sizeof(nx), "%s", T(S_ASLEEP_NO_GROW));
  else
    snprintf(nx, sizeof(nx), T(S_NEXT_LVL_FMT),
             (unsigned)pet.realMinutesToNextLevel(), pet.level() + 1);
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(2);
  gfx->setCursor(CX - strlen(nx) * 6, by + 32);
  gfx->print(nx);

  // estado de evolucion
  gfx->setTextColor(UI_INK_SOFT);
  gfx->setCursor(CX - strlen(T(S_EVO_LABEL)) * 6, 230);
  gfx->print(T(S_EVO_LABEL));
  char evoBuf[28];
  const char *evo;
  uint16_t evoCol = UI_INK;
  if (pet.isFinalForm()) {   // fork: incl. an evolution no pack on the card can show
    evo = T(S_FINAL_FORM);
  } else {
    // The SAME sum canEvolveNow() uses -- including the day owed for retiring
    // the previous creature early. A card that left evoPenalty() out would
    // promise an evolution that then does not happen.
    int needed = d.evolveLevel + pet.careMistakes + pet.evoPenalty();
    if (pet.level() >= needed) {
      if (pet.lowestStat() >= 40) { evo = T(S_EVO_READY); evoCol = UI_BAR_OK; }
      else { evo = T(S_EVO_BLOCKED); evoCol = UI_BAR_BAD; }
    } else {
      snprintf(evoBuf, sizeof(evoBuf), T(S_EVO_IN_FMT), needed - pet.level());
      evo = evoBuf;
    }
  }
  gfx->setTextColor(evoCol);
  gfx->setCursor(CX - strlen(evo) * 6, 256);
  gfx->print(evo);

  // the day inherited from an early retire, said out loud -- otherwise this
  // creature simply evolves late and the player has no way to know why
  if (pet.evoPenalty()) {
    gfx->setTextSize(1);
    gfx->setTextColor(UI_BAR_WARN);
    gfx->setCursor(CX - (int)strlen(T(S_EVO_SLOW)) * 3, 286);
    gfx->print(T(S_EVO_SLOW));
    gfx->setTextSize(2);
  }

  // descuidos (retrasan la evolucion)
  char ms[24];
  snprintf(ms, sizeof(ms), T(S_MISTAKES_FMT), pet.careMistakes);
  gfx->setTextColor(pet.careMistakes > 0 ? UI_BAR_BAD : UI_INK);
  gfx->setCursor(CX - strlen(ms) * 6, 312);
  gfx->print(ms);
}

void renderCard() {
  gfx->fillScreen(RGB565_BLACK);
  gfx->fillCircle(CX, CY, 231, UI_BG_DAY);
  if (cardPage >= CARD_PAGES) cardPage = 0;
  if (cardPage == 0) renderCardProfile();
  else if (cardPage == 1) renderCardStats();
  else if (cardPage == 2) renderCardMoves();
  else renderCardProgress();

  gfx->setTextColor(UI_INK_SOFT);
  gfx->setTextSize(2);
  gfx->setCursor(CX - strlen(T(S_BACK)) * 6, 398);
  gfx->print(T(S_BACK));
  uiChrome();
  gfx->flush();
}

// ---------- menu overlay ----------

// Row labels are built fresh each frame because two of them carry live counts.
static void menuRowLabel(int i, char *out, size_t n) {
  switch (i) {
    case MENU_DEX:   snprintf(out, n, T(S_POKEDEX_FMT),
                              pet.dexCountIn(DEXV_COMPLETE, false, 1, DEX_COUNT), DEX_COUNT); break;
    case MENU_JUKE:     snprintf(out, n, "%s", T(S_JUKEBOX)); break;
    case MENU_CMDR:     snprintf(out, n, "%s", T(S_CMDR)); break;
    case MENU_SETTINGS: snprintf(out, n, "%s", T(S_SETTINGS)); break;
    case MENU_RETIRE:   snprintf(out, n, "%s", T(S_RETIRE)); break;
    default:            snprintf(out, n, "%s", T(S_CLOSE)); break;
  }
}

int uiMenuRowCenterY(int i) { return MENU_ROW_Y(i) + MENU_ROW_H / 2; }

void drawMenu() {
  // dim the game behind the panel so the overlay reads as modal, and so it is
  // obvious that tapping the darkened area is a way out
  for (int y = 0; y < 466; y += 2)
    gfx->drawFastHLine(0, y, 466, gNight ? 0x0000 : 0x2104);

  gfx->fillRoundRect(MENU_X, MENU_Y, MENU_W, MENU_H, 18, UI_WHITE);
  gfx->drawRoundRect(MENU_X, MENU_Y, MENU_W, MENU_H, 18, UI_INK);

  for (int i = 0; i < MENU_ROWS; i++) {
    int y = MENU_ROW_Y(i);
    bool close = (i == MENU_CLOSE);
    bool dead = (i == MENU_RETIRE && !pet.canRetireNow());   // an egg or a companion
    bool retire = (i == MENU_RETIRE && !dead);
    gfx->fillRoundRect(MENU_X + 12, y, MENU_W - 24, MENU_ROW_H, 12,
                       retire ? UI_BAR_BAD : close || dead ? UI_TRACK : UI_BG_DAY);
    gfx->drawRoundRect(MENU_X + 12, y, MENU_W - 24, MENU_ROW_H, 12, UI_INK);
    char lbl[28];
    menuRowLabel(i, lbl, sizeof(lbl));
    gfx->setTextColor(retire ? UI_WHITE : UI_INK);
    gfx->setTextSize(2);
    gfx->setCursor(CX - (int)strlen(lbl) * 6, y + MENU_ROW_H / 2 - 8);
    gfx->print(lbl);
  }
}

// ---------- jukebox ----------

static const uint8_t JUKE_ORDER[] = {
  TUNE_TITLE, TUNE_PALLET, TUNE_ROUTE1, TUNE_CENTER, TUNE_LAVENDER,
  TUNE_WILD, TUNE_TRN, TUNE_GYM, TUNE_WIN,
};
static_assert(sizeof(JUKE_ORDER) == TUNE_COUNT, "every song needs a place in JUKE_ORDER");
static_assert(S_TUNE_ROUTE1 - S_TUNE_GYM + 1 == TUNE_COUNT,
              "S_TUNE_* names must run in TUNE_* order");

const char *tuneName(uint8_t t) { return T((StrId)(S_TUNE_GYM + (t < TUNE_COUNT ? t : 0))); }

static void jukeHint(uint8_t t, char *out, size_t n) {
  const TuneRule &r = tuneRule(t);
  switch (r.kind) {
    case TRULE_BADGES:
      if (r.n == 1) snprintf(out, n, "%s", T(S_TRULE_BADGE));
      else snprintf(out, n, T(S_TRULE_BADGES_FMT), r.n);
      break;
    case TRULE_HATCH:   snprintf(out, n, "%s", T(S_TRULE_HATCH)); break;
    case TRULE_GOODBYE: snprintf(out, n, "%s", T(S_TRULE_GOODBYE)); break;
    case TRULE_STREAK:  snprintf(out, n, T(S_TRULE_STREAK_FMT), r.n); break;
    case TRULE_CAUGHT:  snprintf(out, n, "%s", T(S_TRULE_CAUGHT)); break;
    default:            snprintf(out, n, "?"); break;
  }
}

void jukeRowRect(int i, int *x, int *y, int *w, int *h) {
  int ry = JUKE_ROW_Y(i);
  int half = uiSafeHalfWidthFor(ry, ry + JUKE_ROW_H) - 18;
  if (x) *x = CX - half;
  if (y) *y = ry;
  if (w) *w = half * 2;
  if (h) *h = JUKE_ROW_H;
}

void jukeNavRect(int which, int *x, int *y, int *w, int *h) {
  int half = uiSafeHalfWidthFor(JUKE_NAV_Y, JUKE_NAV_Y + JUKE_NAV_H) - 20;
  if (which < 0) {
    if (x) *x = CX - half;
    if (w) *w = 54;
  } else if (which > 0) {
    if (x) *x = CX + half - 54;
    if (w) *w = 54;
  } else {
    if (x) *x = CX - half + 54 + 8;
    if (w) *w = half * 2 - 2 * (54 + 8);
  }
  if (y) *y = JUKE_NAV_Y;
  if (h) *h = JUKE_NAV_H;
}

void openJukebox() {
  pet.checkTunes(false);
  jukeOpen = true;
  jukePage = 0;
}

bool jukeAudible() {
  return audioCurrentTrack() != 0xFF && audioEnabled() && audioVolume() > 0;
}

void jukeSwipe(int dir) {
  if (dir < 0 && jukePage + 1 < JUKE_PAGES) { jukePage++; sfxPlay(SFX_TAP); }
  else if (dir > 0 && jukePage > 0) { jukePage--; sfxPlay(SFX_TAP); }
  else sfxPlay(SFX_DENY);
}

void jukeTap(int16_t x, int16_t y) {
  for (int which = -1; which <= 1; which++) {
    int nx, ny, nw, nh;
    jukeNavRect(which, &nx, &ny, &nw, &nh);
    if (x >= nx && x <= nx + nw && y >= ny && y <= ny + nh) {
      if (which < 0) { if (jukePage > 0) { jukePage--; sfxPlay(SFX_TAP); } else sfxPlay(SFX_DENY); }
      else if (which > 0) { if (jukePage + 1 < JUKE_PAGES) { jukePage++; sfxPlay(SFX_TAP); } else sfxPlay(SFX_DENY); }
      else { jukeOpen = false; sfxPlay(SFX_TAP); }
      return;
    }
  }
  for (uint8_t i = 0; i < JUKE_PER_PAGE; i++) {
    uint8_t idx = jukePage * JUKE_PER_PAGE + i;
    if (idx >= TUNE_COUNT) break;
    int rx, ry, rw, rh;
    jukeRowRect(i, &rx, &ry, &rw, &rh);
    if (x < rx || x > rx + rw || y < ry || y > ry + rh) continue;
    uint8_t t = JUKE_ORDER[idx];
    if (!pet.tuneUnlocked(t)) { sfxPlay(SFX_DENY); return; }
    if (audioCurrentTrack() == t) {
      audioMusic(MUS_NONE);
      sfxPlay(SFX_TAP);
    } else {
      audioPlayTrack(t);
    }
    return;
  }
}

static void jukeIcon(int cx, int cy, bool playing, uint16_t col) {
  if (playing) gfx->fillRect(cx - 7, cy - 7, 14, 14, col);
  else gfx->fillTriangle(cx - 6, cy - 9, cx - 6, cy + 9, cx + 9, cy, col);
}

void renderJukebox() {
  gfx->fillScreen(RGB565_BLACK);
  gfx->fillCircle(CX, CY, 231, UI_BG_DAY);
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(3);
  gfx->setCursor(CX - (int)strlen(T(S_JUKEBOX)) * 9, 30);
  gfx->print(T(S_JUKEBOX));

  const bool muted = !audioEnabled() || audioVolume() == 0;
  char sub[36];
  if (muted) snprintf(sub, sizeof(sub), "%s", T(S_JUKE_SOUND_OFF));
  else snprintf(sub, sizeof(sub), "%u/%u", (unsigned)(jukePage + 1), (unsigned)JUKE_PAGES);
  gfx->setTextColor(muted ? UI_BAR_BAD : UI_INK_SOFT);
  gfx->setTextSize(2);
  gfx->setCursor(CX - (int)strlen(sub) * 6, 60);
  gfx->print(sub);

  uint8_t on = audioCurrentTrack();
  for (uint8_t i = 0; i < JUKE_PER_PAGE; i++) {
    uint8_t idx = jukePage * JUKE_PER_PAGE + i;
    if (idx >= TUNE_COUNT) break;
    uint8_t t = JUKE_ORDER[idx];
    int rx, ry, rw, rh;
    jukeRowRect(i, &rx, &ry, &rw, &rh);
    bool open_ = pet.tuneUnlocked(t);
    bool playing = (on == t);
    gfx->fillRoundRect(rx, ry, rw, rh, 12,
                       playing ? UI_ACCENT : open_ ? UI_WHITE : UI_TRACK);
    gfx->drawRoundRect(rx, ry, rw, rh, 12, UI_INK);
    if (open_) {
      uint16_t ink = playing ? UI_WHITE : UI_INK;
      jukeIcon(rx + 24, ry + rh / 2, playing, ink);
      const char *nm = tuneName(t);
      uiDrawTextLeft(rx + 46, ry, rh, rw - 60, UIT_SMALL, UIT_TINY, nm, ink);
    } else {
      char hint[48];
      jukeHint(t, hint, sizeof(hint));
      uiDrawTextLeft(rx + 18, ry + 6, 16, rw - 36, UIT_TINY, UIT_MICRO, "???", UI_INK_SOFT);
      uiDrawTextLeft(rx + 18, ry + 26, 15, rw - 36, UIT_MICRO, UIT_MICRO, hint, UI_INK);
    }
  }

  for (int which = -1; which <= 1; which++) {
    int nx, ny, nw, nh;
    jukeNavRect(which, &nx, &ny, &nw, &nh);
    const bool live = (which == 0) || (which < 0 ? jukePage > 0 : jukePage + 1 < JUKE_PAGES);
    gfx->fillRoundRect(nx, ny, nw, nh, 10, live ? UI_WHITE : UI_TRACK);
    gfx->drawRoundRect(nx, ny, nw, nh, 10, UI_INK);
    uint16_t ink = live ? UI_INK : 0x8410;
    if (which == 0) {
      uiDrawTextCenter(nx + nw / 2, ny, nh, nw - 12, UIT_SMALL, UIT_TINY, T(S_CLOSE), ink);
    } else {
      uiDrawTextCenter(nx + nw / 2, ny, nh, nw - 12, UIT_MID, UIT_MID,
                       which < 0 ? "<" : ">", ink);
    }
  }
  uiChrome();
  gfx->flush();
}

// ---------- who you are raising ----------

// Exchange the creature on the main screen with a stored one.
//
// A TRUE exchange: the live pet takes the slot the newcomer vacates, so this
// needs no free slot and nothing can be lost. Both records carry their full
// care state, so swapping away and back returns the creature exactly as it was
// rather than handing back a blanked copy -- which is the whole reason
// PartyMon grew a care block.
//
// An EGG is the one asymmetric case: it has nothing to bank, so the slot simply
// empties. That is what the old frozen BRING BACK did, and it is the only way
// this can cost you anything.
// JOURNALLED, because the exchange spans two checkpoint records and cannot be one
// commit. Party::focusBegin() carries the essay; the shape here is:
//
//   1. write the intent, holding BOTH creatures        (one small record)
//   2. put the outgoing creature in the slot           (the pair record)
//   3. make the incoming creature the live one         (the pet record)
//   4. retract the intent
//
// A cut anywhere in 2..3 is repaired at boot by focusRecover(), which forces the
// end state rather than guessing which half landed. A cut before 2 leaves the
// game exactly as it was and the journal is replayed onto an unchanged state,
// which lands in the same place.
static bool focusMonValid(const PartyMon &m) {
  if (m.empty() || m.dex > DEX_COUNT || !memchr(m.nick, '\0', sizeof(m.nick))) return false;
  for (uint8_t move : m.moves) if (move >= MOVE_COUNT) return false;
  return true;
}

bool focusSwap(uint8_t slot) {
  if (slot >= PARTY_SLOTS || !party.writable()) return false;
  uint8_t pendingSlot; PartyMon pendingOut, pendingIn; bool pendingEgg; uint32_t pendingGen;
  if (party.focusPending(&pendingSlot, &pendingOut, &pendingEgg, &pendingIn, &pendingGen))
    return false;
  if (!party.writable()) return false;
  PartyMon incoming = party.slots[slot];   // by value: the slot is about to change
  if (!focusMonValid(incoming)) return false;
  const bool wasEgg = pet.isEgg();
  const PartyMon outgoing = wasEgg ? PartyMon() : pet.toPartyMon();
  if (!party.focusBegin(slot, outgoing, wasEgg, incoming, pet.petGeneration()))
    return false;
  focusBlocked = true;
  if (!(wasEgg ? party.releaseAt(slot) : party.replaceAt(slot, outgoing))) return false;
  const uint32_t gen = pet.petGeneration();
  pet.switchTo(incoming);
  if (pet.petGeneration() == gen) {
    // Keep the journal authoritative; normal gameplay must not save over this
    // half-finished exchange before recovery completes it.
    return false;
  }
  const bool acknowledged = party.focusEnd();
  focusBlocked = false;
  return acknowledged;
}

// The live pet is one of the six: a save from before that can hold six banked
// creatures, and one has to leave (see Party::fitActiveSlot for the rules).
void partyFitBoot() {
  PartyMon moved, deleted;
  const uint8_t r = party.fitActiveSlot(&moved, &deleted);
  if (r == Party::FIT_NONE) return;
  static const char *const WHAT[] = {"", "slid into a free seat", "sixth seat moved to the box",
                                     "box was full: a common low-level one was released",
                                     "box full and nothing safe to release: left as is", "save failed"};
  Serial.printf("party: %s", WHAT[r < 6 ? r : 5]);
  if (moved.dex) Serial.printf(" | to box: #%d Lv%u", (int)moved.dex, (unsigned)moved.level);
  if (deleted.dex) Serial.printf(" | released: #%d Lv%u", (int)deleted.dex, (unsigned)deleted.level);
  Serial.println();
}

// Finishes a swap that lost power part way through. Called once at boot, AFTER
// pet.begin() -- it needs the pet checkpoint's generation loaded to tell an
// unfinished swap from a stale journal.
void focusRecover() {
  uint8_t slot = 0;
  PartyMon outgoing, incoming;
  bool wasEgg = false;
  uint32_t armedGen = 0;
  if (!party.focusPending(&slot, &outgoing, &wasEgg, &incoming, &armedGen)) {
    focusBlocked = false;
    return;
  }
  focusBlocked = true;
  if (slot >= PARTY_SLOTS || !focusMonValid(incoming) ||
      (!wasEgg && !focusMonValid(outgoing))) {
    static bool reported = false;
    if (!reported) Serial.println("save: invalid focus intent; recovery required, NOT discarding");
    reported = true;
    return;
  }

  // The pet record's generation is the identity PartyMon lacks. switchTo() saves
  // once, so armedGen + 1 means the pet half committed; anything above that means
  // the game saved again afterwards and this journal is merely stale. Replaying
  // either would undo real play.
  if (pet.petGeneration() > armedGen) {
    // A prior pet commit proves the party half landed first. Leave the journal
    // in place if storage is unavailable rather than acknowledging uncertainty.
    if (party.writable() && party.saveHealthy()) party.focusEnd();
    focusBlocked = false;
    return;
  }
  Serial.printf("save: finishing an interrupted focus swap into slot %u\n",
                (unsigned)slot);
  if (!(wasEgg ? party.releaseAt(slot) : party.replaceAt(slot, outgoing))) return;
  const uint32_t gen = pet.petGeneration();
  pet.switchTo(incoming);
  if (pet.petGeneration() == gen) return;
  party.focusEnd();
  focusBlocked = false;
}

// ---------- the bag ----------
// Fork (ryanstiltz): a stop on the swipe row (Party . BAG . Pet), not a menu
// row. Each item is a row with its picture, name and count. Tapping one opens a
// card: the picture, what it is, and what it does in numbers taken from the
// tables (catch odds for a ball, HP for a potion, the training it gives, what a
// care item does to food, joy, hygiene and bond). Only items that can be used
// here -- vitamins and care items -- get a USE button; for the rest the card is
// information and any tap closes it.

// How many pages the field bag needs. One even when empty, so the screen can
// say so instead of drawing nothing and reading as a crash.
static uint8_t bagItemPages() {
  uint8_t n = bag.distinctCount();
  return n ? (uint8_t)((n + BAG_PER_PAGE - 1) / BAG_PER_PAGE) : 1;
}
// Fork: and one more at the end, HELD ITEMS: who holds what, and a tap takes
// it back into the bag.
uint8_t bagPages() { return bagItemPages(); }   // fork: the held items left for the party stop

// The battle bag shows 4 items a page -- the move grid's cells -- and holds up
// to 8 kinds (four balls, three potions, FULL HEAL). btlBagPage existed but
// nothing ever moved it, and the draw stopped after 4, so the 5th kind on was
// carried and could not be used in a fight. The rim pages it now.
uint8_t btlBagPages() {
  uint8_t n = 0;
  for (uint8_t i = 0; i < bag.distinctCount(); i++)
    if (itemUsableInBattle(bag.keyAt(i))) n++;
  return n ? (uint8_t)((n + 3) / 4) : 1;
}

int uiBagRowCenterY(int i) { return BAG_ROW_Y(i) + BAG_ROW_H / 2; }

#define BAG_CARD_X 70
#define BAG_CARD_Y 56
#define BAG_CARD_W 326
#define BAG_CARD_H 354
#define BAG_USE_W 170
#define BAG_USE_H 46
#define BAG_USE_X (CX - BAG_USE_W / 2)
#define BAG_USE_Y 352
int uiBagUseCenterY() { return BAG_USE_Y + BAG_USE_H / 2; }

// A toast over the bag: what the last item did (bagMsg / bagMsgUntil, above).

static void bagSay(const char *fmt, const char *arg) {
  snprintf(bagMsg, sizeof(bagMsg), fmt, arg);
  bagMsgUntil = deadlineIn(2200);
}

// Applies a vitamin to the live pet. Returns false when the stat is already at
// its ceiling, which the caller reports rather than silently consuming it.
static bool bagUseVitamin(ItemKey k) {
  const ItemEntry &e = itemEntry(k);
  if (e.category != IC_TRAIN) return false;
  // The IV-bound ceiling applies here exactly as it does to the punching bag and
  // to a gym reward. An item that could push past trMaxFor() would make the IV
  // roll decorative, which is the one thing it must not be.
  uint8_t *cur;
  uint8_t cap;
  switch ((uint8_t)e.param) {
    case TRAIN_ATK: cur = &pet.trAtk; cap = pet.trMaxAtk(); break;
    case TRAIN_DEF: cur = &pet.trDef; cap = pet.trMaxDef(); break;
    default:        cur = &pet.trSpe; cap = pet.trMaxSpe(); break;
  }
  if (*cur >= cap) return false;
  uint16_t next = (uint16_t)*cur + e.amount;
  *cur = next > cap ? cap : (uint8_t)next;
  pet.saveNow();
  return true;
}

// Word-wraps s to maxW in the given tier, centred, one line per lineH; returns
// how many lines it took (at most maxLines).
static int bagWrap(const char *s, int cx, int y, int maxW, uint8_t tier, int lineH,
                   int maxLines, uint16_t col) {
  int lines = 0;
  const char *p = s;
  while (*p && lines < maxLines) {
    while (*p == ' ') p++;
    if (!*p) break;
    char ln[64];
    int take = 0, lastSpace = -1;
    while (p[take] && take < (int)sizeof(ln) - 1) {
      memcpy(ln, p, take + 1);
      ln[take + 1] = 0;
      if (uiTextWidth(tier, ln) > maxW) break;
      if (p[take] == ' ') lastSpace = take;
      take++;
    }
    if (p[take] && lastSpace > 0) take = lastSpace;   // break at a word
    memcpy(ln, p, take);
    ln[take] = 0;
    uiDrawTextCenter(cx, y + lines * lineH, lineH, maxW, tier, tier, ln, col);
    p += take;
    lines++;
  }
  return lines;
}

// What the item does, in numbers, as up to three short lines.
static int bagInfoLines(ItemKey k, char out[3][56]) {
  const ItemEntry &e = itemEntry(k);
  int n = 0;
  switch (e.category) {
    case IC_BALL:
      if (e.param == ITEM_CATCH_GUARANTEED) {
        snprintf(out[n++], 56, "Catch rate: always");
        snprintf(out[n++], 56, "Even legendaries cannot escape");
      } else {
        snprintf(out[n++], 56, "Catch power x%u.%u", (unsigned)(e.param / 100), (unsigned)(e.param % 100 / 10));
        snprintf(out[n++], 56, "Common: %u%%, %u%% at low HP",
                 wildCaptureChance(R_COMUN, 100, 100, false, e.param),
                 wildCaptureChance(R_COMUN, 20, 100, false, e.param));
        snprintf(out[n++], 56, "Rare: %u%%  Legendary: %u%%",
                 wildCaptureChance(R_RARO, 100, 100, false, e.param),
                 wildCaptureChance(R_LEGENDARIO, 100, 100, false, e.param));
      }
      break;
    case IC_HEAL:
      snprintf(out[n++], 56, "Restores %d HP", e.param);
      snprintf(out[n++], 56, "Use it from the BAG in a battle");
      break;
    case IC_CURE:
      snprintf(out[n++], 56, "Cures any status problem");
      snprintf(out[n++], 56, "Use it from the BAG in a battle");
      break;
    case IC_TRAIN: {
      static const char *const STAT[3] = { "Attack", "Defence", "Speed" };
      const uint8_t w = (uint8_t)e.param % 3;
      const uint8_t cur = w == TRAIN_ATK ? pet.trAtk : w == TRAIN_DEF ? pet.trDef : pet.trSpe;
      const uint8_t cap = w == TRAIN_ATK ? pet.trMaxAtk() : w == TRAIN_DEF ? pet.trMaxDef() : pet.trMaxSpe();
      snprintf(out[n++], 56, "%s training +%u", STAT[w], e.amount);
      if (pet.isEgg()) snprintf(out[n++], 56, "Not until it hatches");
      // The numbers give the IV away, so only a judged creature (a JUDGE LENS
      // was used on it) shows them; otherwise just where it stands.
      else if (pet.judged && cur >= cap) snprintf(out[n++], 56, "Now %u of %u: at its limit", cur, cap);
      else if (pet.judged) snprintf(out[n++], 56, "Now %u of %u (its IV limit)", cur, cap);
      else if (cur >= cap) snprintf(out[n++], 56, "IV at its limit");
      else snprintf(out[n++], 56, "Still below its IV limit");
      break;
    }
    case IC_CARE: {
      const uint8_t care = e.param < CARE_COUNT ? (uint8_t)e.param : 0;
      const CareFx &fx = CARE_FX[care];
      // line 1: what it does now; line 2: what it leaves behind (fork); line 3:
      // whether it is the favourite
      char a[56] = "";
      int al = 0;
      if (fx.food) al += snprintf(a + al, sizeof(a) - al, "%sFood +%d", al ? ", " : "", fx.food);
      if (fx.joy) al += snprintf(a + al, sizeof(a) - al, "%sJoy +%d", al ? ", " : "", fx.joy);
      if (fx.hyg >= 100) al += snprintf(a + al, sizeof(a) - al, "%sHygiene full", al ? ", " : "");
      else if (fx.hyg) al += snprintf(a + al, sizeof(a) - al, "%sHygiene +%d", al ? ", " : "", fx.hyg);
      if (fx.bond) al += snprintf(a + al, sizeof(a) - al, "%sBond +%d", al ? ", " : "", fx.bond);
      if (fx.weight) al += snprintf(a + al, sizeof(a) - al, "%sWeight +%d", al ? ", " : "", fx.weight);
      if (a[0]) snprintf(out[n++], 56, "%s", a);
      static const char *const LASTS[CARE_COUNT] = {
        "Energy +15 too. Lunch for a trip",        // SWEET APPLE
        "Joy drains half as fast for 2 h",         // ORAN
        "Hunger drains half as fast for 2 h",      // LUM
        "Next training session +25%",              // SWEET HEART
        "Stays fresh for 2 h: no mess",            // SOAP
        "Next trip's walk goal 25% shorter",       // SPONGE
      };
      snprintf(out[n++], 56, "%s", LASTS[care]);
      if (pet.isEgg()) snprintf(out[n++], 56, "Not until it hatches");
      else if (pet.careFavKnown && pet.favCare() == care)
        snprintf(out[n++], 56, "Its favourite! Joy +%d, Bond +%d", CARE_FAV_ITEM_JOY, CARE_FAV_ITEM_BOND);
      else if (!pet.careFavKnown) snprintf(out[n++], 56, "Could this be its favourite?");
      else if (fx.berry && pet.berryKnown && pet.lovesBerry(fx.berry))
        snprintf(out[n++], 56, "Its berry: +%d food +%d joy", CARE_FAV_FOOD, CARE_FAV_JOY);
      else if (fx.food) snprintf(out[n++], 56, "Can't eat while asleep");
      break;
    }
    case IC_HOLD:
      snprintf(out[n++], 56, "%s", T(S_HOLD_INFO1));
      snprintf(out[n++], 56, "%s", T(k == IT_COMFORTBELL ? S_HOLD_INFO_BELL : S_HOLD_INFO2));   // fork: the bell works out of battle
      break;
    case IC_JUDGE:
      snprintf(out[n++], 56, "Its BATTLE page will rate each IV");
      snprintf(out[n++], 56, "and its potential. This one only");
      if (pet.isEgg()) snprintf(out[n++], 56, "Not until it hatches");
      else if (pet.judged) snprintf(out[n++], 56, "It has been judged already");
      break;
  }
  return n;
}

// Fork: the card's buttons. USE alone, GIVE alone, or USE | GIVE side by side
// for a berry that is both a care item and a held item.
#define BAG_BTN2_W 130
#define BAG_BTN2_GAP 12
static bool bagUseRect(ItemKey k, int *x, int *w) {
  if (!itemUsableInField(k)) return false;
  if (itemHoldable(k)) { *x = CX - BAG_BTN2_GAP / 2 - BAG_BTN2_W; *w = BAG_BTN2_W; }
  else { *x = BAG_USE_X; *w = BAG_USE_W; }
  return true;
}
static bool bagGiveRect(ItemKey k, int *x, int *w) {
  if (!itemHoldable(k)) return false;
  if (itemUsableInField(k)) { *x = CX + BAG_BTN2_GAP / 2; *w = BAG_BTN2_W; }
  else { *x = BAG_USE_X; *w = BAG_USE_W; }
  return true;
}

// ---------- held items: who holds what (fork) ----------
// Holder n: 0 the live pet, 1..PARTY_SLOTS a party slot -- the same numbering
// as the team picker's candidates and Combatant::holder, so there is one.
#define HOLD_X(i) ((i) % 2 ? CX + 5 : CX - 155)
#define HOLD_Y(i) (78 + ((i) / 2) * 68)
#define HOLD_W 150
#define HOLD_H 62
#define HOLDERS (1 + PARTY_SLOTS)
bool holderExists(uint8_t n) { return pickExists(n); }
ItemKey holderHeld(uint8_t n) {
  if (n == 0) return pet.isEgg() ? ITEM_NONE : pet.held;
  return n <= PARTY_SLOTS ? party.slots[n - 1].held() : ITEM_NONE;
}
static bool holderSetHeld(uint8_t n, ItemKey k) {
  if (n == 0) { pet.held = k; pet.saveNow(); return true; }
  if (n > PARTY_SLOTS || party.slots[n - 1].empty()) return false;
  PartyMon m = party.slots[n - 1];
  m.setHeld(k);
  return party.replaceAt((uint8_t)(n - 1), m);
}
static const char *holderName(uint8_t n) {
  if (n == 0) return pet.nick[0] ? pet.nick : DEX_TBL[pet.speciesId].name;
  const PartyMon &m = party.slots[n - 1];
  return m.nick[0] ? m.nick : DEX_TBL[m.dex].name;
}

// The grid: one cell a holder, its picture, its name and what it holds. With
// `giving` an item it is GIVE's chooser; without, the bag's HELD ITEMS page.
static void drawHolderGrid(ItemKey giving) {
  char head[32];
  if (giving != ITEM_NONE) snprintf(head, sizeof(head), T(S_GIVE_FMT), itemEntry(giving).name);
  else snprintf(head, sizeof(head), "%s", T(S_HELD_ITEMS));
  uiDrawTextCenter(CX, 30, 34, 260, UIT_SMALL, UIT_TINY, head, UI_INK);
  for (uint8_t n = 0; n < HOLDERS; n++) {
    const int x = HOLD_X(n), y = HOLD_Y(n);
    if (!holderExists(n)) {
      gfx->drawRoundRect(x, y, HOLD_W, HOLD_H, 10, UI_TRACK);
      continue;
    }
    const ItemKey h = holderHeld(n);
    const bool mark = giving != ITEM_NONE && h == giving;
    gfx->fillRoundRect(x, y, HOLD_W, HOLD_H, 10, UI_WHITE);
    gfx->drawRoundRect(x, y, HOLD_W, HOLD_H, 10, mark ? UI_ACCENT : UI_INK);
    const int16_t dex = n == 0 ? pet.speciesId : party.slots[n - 1].dex;
    const uint8_t *th = thumbs.get(dex);
    if (th) drawThumb(th, x - 10, y - 4, 2, false);
    uiDrawTextLeft(x + 50, y + 6, 15, HOLD_W - 56, UIT_MICRO, UIT_MICRO, holderName(n), UI_INK);
    if (h != ITEM_NONE) {
      drawItemIcon(h, x + 66, y + 40, 1);
      uiDrawTextLeft(x + 84, y + 33, 14, HOLD_W - 88, UIT_MICRO, UIT_MICRO, itemEntry(h).name, UI_INK_SOFT);
    } else {
      uiDrawTextLeft(x + 50, y + 33, 14, HOLD_W - 56, UIT_MICRO, UIT_MICRO, "-", UI_INK_SOFT);
    }
  }
  if (giving == ITEM_NONE)
    uiDrawTextCenter(CX, 356, 16, 300, UIT_MICRO, UIT_MICRO, T(S_HELD_TAKE_HINT), UI_INK_SOFT);   // under the grid, above the page count
}

static int8_t holderAt(int16_t x, int16_t y) {
  for (uint8_t n = 0; n < HOLDERS; n++) {
    const int cx = HOLD_X(n), cy = HOLD_Y(n);
    if (x >= cx && x <= cx + HOLD_W && y >= cy && y <= cy + HOLD_H) return (int8_t)n;
  }
  return -1;
}

// A tap on the grid. GIVE: hand `giving` over (anything it held goes back to
// the bag), or take it back if it already holds one. HELD ITEMS: take back.
static bool holderGridTap(int16_t x, int16_t y, ItemKey giving) {
  const int8_t at = holderAt(x, y);
  if (at < 0 || !holderExists((uint8_t)at)) return false;
  const uint8_t n = (uint8_t)at;
  const ItemKey had = holderHeld(n);
  if (!party.writable()) {   // fork: say so (it used to refuse in silence, which reads as a dead button)
    sfxPlay(SFX_DENY);
    bagSay("%s", "Party storage is locked: restart");
    Serial.println("held: party store is not writable; item not moved");
    return true;
  }
  if (giving == ITEM_NONE || had == giving) {          // take it back
    if (had == ITEM_NONE) { sfxPlay(SFX_DENY); return true; }
    if (!holderSetHeld(n, ITEM_NONE)) { sfxPlay(SFX_DENY); return true; }
    bag.add(had);
    sfxPlay(SFX_TAP);
    bagSay(T(S_HELD_TOOK_FMT), itemEntry(had).name);
    return true;
  }
  if (!bag.has(giving) || !holderSetHeld(n, giving)) {
    sfxPlay(SFX_DENY);
    bagSay("%s", "Could not give it");
    Serial.printf("held: could not give item %u to holder %u (in bag: %d)\n", (unsigned)giving, (unsigned)n, (int)bag.has(giving));
    return true;
  }
  bag.consume(giving);
  if (had != ITEM_NONE) bag.add(had);
  sfxPlay(SFX_HEART);
  char m[40];
  snprintf(m, sizeof(m), T(S_HELD_NOW_FMT), holderName(n));
  bagSay("%s", m);
  bagGive = ITEM_NONE;
  bagInfo = ITEM_NONE;
  return true;
}

// The HELD ITEMS section of the party stop: who holds what; a tap takes an item back into the bag.
void renderHeld() {
  gfx->fillScreen(RGB565_BLACK);
  gfx->fillCircle(CX, CY, 231, UI_BG_DAY);
  drawHolderGrid(ITEM_NONE);
  uiDrawBackPill(BAG_BACK_Y);
  if (bagMsgUntil && deadlinePending(bagMsgUntil)) {
    gfx->fillRoundRect(66, CY - 26, 334, 52, 12, UI_WHITE);
    gfx->drawRoundRect(66, CY - 26, 334, 52, 12, UI_INK);
    uiDrawTextCenter(CX, CY - 26, 52, 310, UIT_SMALL, UIT_TINY, bagMsg, UI_INK);
  }
  uiChrome();
  gfx->flush();
}
void heldTap(int16_t x, int16_t y) {
  if (y >= BAG_BACK_Y - 2) { uiTileGo(TILE_PET); return; }
  holderGridTap(x, y, ITEM_NONE);
}

static void bagDrawCard(ItemKey k) {
  // dim the list so the card reads as on top
  for (int y = 0; y < 466; y += 2) gfx->drawFastHLine(0, y, 466, 0x2104);
  gfx->fillRoundRect(BAG_CARD_X, BAG_CARD_Y, BAG_CARD_W, BAG_CARD_H, 28, UI_WHITE);
  gfx->drawRoundRect(BAG_CARD_X, BAG_CARD_Y, BAG_CARD_W, BAG_CARD_H, 28, UI_INK);
  const ItemEntry &e = itemEntry(k);
  drawItemIcon(k, CX, 112, 3);
  uiDrawTextCenter(CX, 160, 30, 280, UIT_MID, UIT_SMALL, e.name, UI_INK);
  char cnt[24];
  snprintf(cnt, sizeof(cnt), "x%u in your bag", bag.count(k));
  uiDrawTextCenter(CX, 190, 18, 280, UIT_TINY, UIT_TINY, cnt, UI_INK_SOFT);
  // a ball's grade, as four pips
  if (e.category == IC_BALL) {
    const int grade = e.param == ITEM_CATCH_GUARANTEED ? 4 : e.param >= 200 ? 3 : e.param >= 150 ? 2 : 1;
    for (int i = 0; i < 4; i++) {
      const int x = CX - 33 + i * 22, y = 216;
      if (i < grade) gfx->fillCircle(x, y, 6, UI_BAR_BAD);
      else gfx->drawCircle(x, y, 6, UI_TRACK);
    }
  }
  const int descY = e.category == IC_BALL ? 228 : 214;
  const int used = bagWrap(ITEM_DESC[k], CX, descY, 270, UIT_TINY, 20, 3, UI_INK);
  char lines[3][56];
  const int n = bagInfoLines(k, lines);
  int y = descY + used * 20 + 8;
  for (int i = 0; i < n; i++, y += 20)
    uiDrawTextCenter(CX, y, 20, 280, UIT_TINY, UIT_MICRO, lines[i], C565(0x2a, 0x7a, 0x3a));
  int bx, bw;
  if (bagUseRect(k, &bx, &bw)) {
    const bool can = !pet.isEgg();
    gfx->fillRoundRect(bx, BAG_USE_Y, bw, BAG_USE_H, 14, can ? UI_ACCENT : UI_TRACK);
    gfx->drawRoundRect(bx, BAG_USE_Y, bw, BAG_USE_H, 14, UI_INK);
    uiDrawTextCenter(bx + bw / 2, BAG_USE_Y, BAG_USE_H, bw - 16, UIT_SMALL, UIT_SMALL, "USE", can ? UI_WHITE : UI_INK_SOFT);
  }
  if (bagGiveRect(k, &bx, &bw)) {   // fork: a holdable item can be given
    gfx->fillRoundRect(bx, BAG_USE_Y, bw, BAG_USE_H, 14, UI_ACCENT);
    gfx->drawRoundRect(bx, BAG_USE_Y, bw, BAG_USE_H, 14, UI_INK);
    uiDrawTextCenter(bx + bw / 2, BAG_USE_Y, BAG_USE_H, bw - 16, UIT_SMALL, UIT_SMALL, T(S_GIVE), UI_WHITE);
  }
  if (!itemUsableInField(k) && !itemHoldable(k)) {
    uiDrawTextCenter(CX, BAG_USE_Y + 12, 18, 200, UIT_MICRO, UIT_MICRO, "tap to close", UI_INK_SOFT);
  }
}

void renderBag() {
  gfx->fillScreen(RGB565_BLACK);
  gfx->fillCircle(CX, CY, 231, UI_BG_DAY);
  uiDrawTextCenter(CX, 28, 40, 200, UIT_MID, UIT_SMALL, T(S_BAG), UI_INK);

  uint8_t n = bag.distinctCount();
  uint8_t pages = bagPages();
  if (bagPage >= pages) bagPage = pages - 1;
  // fork: GIVE's chooser, or the HELD ITEMS page, in place of the list
  const bool grid = bagGive != ITEM_NONE;
  if (grid) {
    gfx->fillCircle(CX, CY, 231, UI_BG_DAY);   // over the title
    drawHolderGrid(bagGive);
    n = 0;
  }
  if (!n && !grid) uiDrawTextCenter(CX, CY - 12, 24, 280, UIT_SMALL, UIT_TINY, T(S_BAG_EMPTY), UI_INK_SOFT);
  for (uint8_t i = 0; i < BAG_PER_PAGE && !grid; i++) {
    uint8_t idx = (uint8_t)(bagPage * BAG_PER_PAGE + i);
    if (idx >= n) break;
    ItemKey k = bag.keyAt(idx);
    int y = BAG_ROW_Y(i);
    const bool usable = itemUsableInField(k);
    gfx->fillRoundRect(BAG_ROW_X, y, BAG_ROW_W, BAG_ROW_H, 12, UI_WHITE);
    gfx->drawRoundRect(BAG_ROW_X, y, BAG_ROW_W, BAG_ROW_H, 12, usable ? UI_ACCENT : UI_INK);
    drawItemIcon(k, BAG_ROW_X + 34, y + BAG_ROW_H / 2, 2);
    char cnt[8];
    snprintf(cnt, sizeof(cnt), "x%u", bag.count(k));
    uiDrawTextLeft(BAG_ROW_X + 68, y, BAG_ROW_H, BAG_ROW_W - 136, UIT_SMALL, UIT_TINY, itemEntry(k).name, UI_INK);
    uiDrawTextRight(BAG_ROW_X + BAG_ROW_W - 14, y, BAG_ROW_H, 60, UIT_SMALL, UIT_TINY, cnt, UI_INK);
  }
  // A page NUMBER, not a dot row: the catalogue is append-only.
  if (pages > 1 && bagGive == ITEM_NONE) {
    char pg[12];
    snprintf(pg, sizeof(pg), "%u/%u", bagPage + 1, pages);
    uiDrawTextCenter(CX, BAG_ROW_Y(BAG_PER_PAGE) - 2, 18, 80, UIT_TINY, UIT_TINY, pg, UI_INK_SOFT);
  }
  if (bagInfo == ITEM_NONE || !bag.count(bagInfo)) uiDrawBackPill(BAG_BACK_Y);
  if (bagGive != ITEM_NONE) { /* the chooser is the whole screen */ }
  else if (bagInfo != ITEM_NONE && bag.count(bagInfo)) bagDrawCard(bagInfo);
  else bagInfo = ITEM_NONE;
  if (bagMsgUntil && deadlinePending(bagMsgUntil)) {
    gfx->fillRoundRect(66, CY - 26, 334, 52, 12, UI_WHITE);
    gfx->drawRoundRect(66, CY - 26, 334, 52, 12, UI_INK);
    uiDrawTextCenter(CX, CY - 26, 52, 310, UIT_SMALL, UIT_TINY, bagMsg, UI_INK);
  }
  uiChrome();
  gfx->flush();
}

// USE on the open card.
static void bagUse(ItemKey k) {
  if (!itemUsableInField(k) || !bag.has(k)) { sfxPlay(SFX_DENY); return; }
  if (pet.isEgg()) { sfxPlay(SFX_DENY); bagSay("%s", "Not until it hatches"); return; }
  const ItemEntry &e = itemEntry(k);
  if (e.category == IC_JUDGE) {
    // per creature: the flag travels with it into the box and back (PM_JUDGED)
    if (pet.judged) { sfxPlay(SFX_DENY); bagSay("%s", "It has been judged already"); return; }
    pet.judged = true;
    pet.saveNow();
    bag.consume(k);
    sfxPlay(SFX_HEART);
    bagSay("%s", "Its BATTLE page now shows the judge");
    bagInfo = ITEM_NONE;
    return;
  } else if (e.category == IC_TRAIN) {
    if (!bagUseVitamin(k)) { sfxPlay(SFX_DENY); bagSay("%s", T(S_ITEM_NOUSE)); return; }
  } else {
    const uint8_t r = pet.useCareItem((uint8_t)e.param);
    if (r == Pet::CARE_CANT) {
      sfxPlay(SFX_DENY);
      bagSay("%s", pet.sleeping ? "It's asleep" : "Not right now");
      return;
    }
    if (r == Pet::CARE_NO_NEED) { sfxPlay(SFX_DENY); bagSay("%s", T(S_ITEM_NOUSE)); return; }
  }
  bag.consume(k);
  sfxPlay(e.category == IC_CARE && CARE_FX[e.param % CARE_COUNT].food ? SFX_EAT : SFX_HEART);
  if (e.category == IC_CARE && pet.lastCareFav) bagSay("%s", "Its favourite! It loved that");
  else bagSay(T(S_ITEM_USED), e.name);
  bagInfo = ITEM_NONE;
}

void bagTap(int16_t x, int16_t y) {
  if (bagGive != ITEM_NONE) {   // fork: GIVE's chooser; the back pill cancels
    if (holderGridTap(x, y, bagGive)) return;
    if (y >= BAG_BACK_Y - 2) { bagGive = ITEM_NONE; sfxPlay(SFX_TAP); }
    return;
  }
  if (bagInfo != ITEM_NONE) {
    const ItemKey k = bagInfo;
    const bool inRow = y >= BAG_USE_Y - 4 && y <= BAG_USE_Y + BAG_USE_H + 4;
    int bx, bw;
    if (inRow && bagUseRect(k, &bx, &bw) && x >= bx && x <= bx + bw) {
      bagUse(k);
      return;
    }
    if (inRow && bagGiveRect(k, &bx, &bw) && x >= bx && x <= bx + bw) {
      if (pet.isEgg() && pickCandidates() == 0) { sfxPlay(SFX_DENY); bagSay("%s", "Nobody to hold it yet"); return; }
      bagGive = k;
      bagMsgUntil = 0;
      sfxPlay(SFX_TAP);
      return;
    }
    bagInfo = ITEM_NONE;   // any other tap closes the card
    sfxPlay(SFX_TAP);
    return;
  }
  uint8_t n = bag.distinctCount();
  for (uint8_t i = 0; i < BAG_PER_PAGE; i++) {
    uint8_t idx = (uint8_t)(bagPage * BAG_PER_PAGE + i);
    if (idx >= n) break;
    int ry = BAG_ROW_Y(i);
    if (x < BAG_ROW_X || x > BAG_ROW_X + BAG_ROW_W || y < ry || y > ry + BAG_ROW_H) continue;
    bagInfo = bag.keyAt(idx);
    bagMsgUntil = 0;
    sfxPlay(SFX_TAP);
    return;
  }
  if (y >= BAG_BACK_Y - 2) uiTileGo(TILE_PET);   // fork: the back pill
}

// ---------- wild encounters ----------

// Rolls a whole wild individual and opens the fight.
//
// The species, the level band, the tier and the shiny roll are all decided
// HERE and remembered, because a capture has to hand back the creature that was
// actually fought. Re-rolling any of it at capture time would mean the thing
// you caught was not the thing on screen.
// Fork: Explore always fights with the whole team -- the pet, then the party
// in its order -- not with whatever the gym / link picker last chose.
#define EXPLORE_SQUAD_MASK 0xFFFF
bool startWildBattle(uint8_t region, bool hard) {
  if (pet.isEgg() || pet.ceremony != CER_NONE) return false;
  if (region >= REGION_COUNT || !regionAvailable(region)) return false;
  // The level FIRST, so the species can be one that exists at it: an evolved
  // form below the level it evolves at (a level 2 INFERNAPE) is not offered.
  uint8_t lo = wildLevelMin(pet.level(), hard);
  uint8_t hi = wildLevelMax(pet.level(), hard);
  const uint8_t lvl = (uint8_t)(lo + random(hi - lo + 1));
  // Fork: WILD_SIGHT_PCT of the time it is one of the day's sightings, the
  // ones shown IN THE GRASS (if one can exist at this level); otherwise the
  // usual tier roll.
  int16_t dex = 0;
  if ((uint8_t)random(100) < WILD_SIGHT_PCT) {
    int16_t seen[3];
    wildSightings(region, pet.level(), hard, sightEpoch() / WILD_SIGHT_PERIOD_S, seen);
    dex = wildSightPick(seen, lvl, (uint16_t)random(65536));
  }
  uint8_t tier = wildTierForRoll((uint8_t)random(100));
  if (!dex) dex = wildPickSpecies(region, tier, (uint32_t)random(65536) * 31u + random(31), lvl);
  // A tier can be empty: only some packs installed, or -- for the evolved tier
  // below a region's first evolution level (7 in Kanto) -- nothing evolved can
  // exist yet. Fall back to a common one rather than refusing the encounter,
  // since "nothing happened" reads as a broken button. Rare and legendary
  // rolls are never moved: base forms exist at every level.
  if (!dex) dex = wildPickSpecies(region, R_COMUN, random(65536), lvl);
  if (!dex) return false;

  wildDex = dex;
  wildLvl = lvl;
  for (int i = 0; i < 4; i++) wildIv[i] = (uint8_t)(8 + random(24));
  // Bonus 0: nothing in this build earns one yet, so every wild shiny is the
  // flat 1/4096. The parameter stays because it is where a farewell reward
  // would land, and wild_test already pins the curve it would follow.
  wildShiny = wildShinyForRoll((uint32_t)random(WILD_SHINY_SCALE), 0);
  wildApplyShiny(wildShiny, wildIv[0], wildIv[1], wildIv[2], wildIv[3]);
  wildCaught = false;
  wildDropN = 0;

  btlItemsOff = false;
  buildSquad(0, TRAINER_TEAM_MAX, EXPLORE_SQUAD_MASK);
  if (!btlSquadN) return false;

  // Built through Pet like every other opponent, so it uses the same stat
  // formula and the same learnset-driven moveset the player's creature does.
  Pet foe;
  foe.dbgHatchAs(dex, wildShiny);
  foe.ivAtk = wildIv[0]; foe.ivDef = wildIv[1];
  foe.ivSpe = wildIv[2]; foe.ivHp = wildIv[3];
  foe.ageMinutes = (uint32_t)(wildLvl ? wildLvl - 1 : 0) * MINUTES_PER_LEVEL;
  foe.relearnFromLevel();
  combatantFromPet(btlFoe, foe);
  btlFoe.shiny = wildShiny;

  btlWild = true;
  btlLink = false;
  btlTrainer = -1;
  btlHard = hard;
  btlSmart = false;
  btlFoeAt = 0;
  btlFoeSquadN = 0;
  btlMsgCount = 0;
  btlOver = false;
  btlWon = false;
  btlMenu = 0;
  btlBagPage = 0;
  btlWinUntil = 0;
  btlWinItem = ITEM_NONE;
  btlSwapWho = -1;
  btlFaintUntil[0] = btlFaintUntil[1] = 0;
  btlEnterUntil[0] = btlEnterUntil[1] = 0;
  btlHpShown[0] = btlYou.maxHp;
  btlHpShown[1] = btlFoe.maxHp;
  btlSyncSprite(0, btlYou);
  btlSyncSprite(1, btlFoe);
  audioMusic(MUS_BATTLE);
  audioCry(btlFoe.dex);
  btlLungeUntil[0] = btlLungeUntil[1] = 0;
  btlHitUntil[0] = btlHitUntil[1] = 0;
  battleOpen = true;
  btlSay(T(wildShiny ? S_WILD_MET_SHINY : S_WILD_MET), DEX_TBL[dex].name);
  return true;
}

// The wild creature as a storable record. It goes through the same PartyMon the
// party and box already hold, so a caught creature is a first-class member the
// moment it lands: it can be swapped in, raised, evolved and battled with.
PartyMon wildToPartyMon() {
  PartyMon m;
  m.dex = wildDex;
  m.level = wildLvl;
  m.ivAtk = wildIv[0]; m.ivDef = wildIv[1];
  m.ivSpe = wildIv[2]; m.ivHp = wildIv[3];
  m.shiny = wildShiny ? 1 : 0;
  for (int i = 0; i < MOVE_SLOTS; i++) m.moves[i] = btlFoe.moves[i];
  // A caught creature has real care state from the start rather than being a
  // v0 record, so switching to it does not reset a creature that was never
  // banked in the first place. Its age IS its level: nothing raised it.
  m.stateVersion = PARTYMON_STATE_VERSION;
  m.ageMinutes = (uint32_t)(wildLvl ? wildLvl - 1 : 0) * MINUTES_PER_LEVEL;
  m.realAgeMin = 0;            // its real age is counted from the capture
  m.lastLearnLevel = wildLvl;   // do not replay gates it already passed
  // Caught already at/past the active farewell level: nobody raised it there,
  // so its farewell -- and the blessed egg that comes with it -- is not on offer.
  if (wildLvl >= gFarewellLevel) m.berryKnown |= PM_FAREWELL;
  m.setOrigin(ORIGIN_WILD);     // a capture, and so is everything it evolves into
  return m;
}

// ---------- training submenu (5th icon) ----------

// Bars here show progress toward the IV-capped ceiling, not a raw stat: 100%
// means this individual cannot train the stat any higher, which is the whole
// point of trMaxFor() gating training by IV.
static uint8_t trainPct(uint8_t cur, uint8_t cap) {
  return cap ? (uint8_t)((uint16_t)cur * 100 / cap) : 0;
}

// Which page each game is on, and ONE answer for where its row is: the draw
// path and the tap path both ask.
static const uint8_t TG_PAGE[TG_COUNT] = { 0, 0, 0, 1, 1, 1, 2, 2, 2 };
int trainPageOf(int i) { return TG_PAGE[i]; }
void trainTileRect(int i, int *x, int *y, int *w, int *h) {
  int k = 0;
  for (int j = 0; j < i; j++) if (TG_PAGE[j] == TG_PAGE[i]) k++;
  if (x) *x = TRAIN_X + 18;
  if (y) *y = TRAIN_ROW_Y(k);
  if (w) *w = TRAIN_W - 36;
  if (h) *h = TRAIN_ROW_H;
}
int trainTileAt(int16_t x, int16_t y) {
  for (int i = 0; i < TG_COUNT; i++) {
    if (TG_PAGE[i] != trainPage) continue;
    int bx, by, bw, bh;
    trainTileRect(i, &bx, &by, &bw, &bh);
    if (x >= bx && x < bx + bw && y >= by && y <= by + bh) return i;
  }
  return -1;
}
// dir -1 is the left arrow (previous page), +1 the right one.
void trainNavRect(int dir, int *x, int *y, int *w, int *h) {
  if (x) *x = dir < 0 ? TRAIN_X + 18 : TRAIN_X + TRAIN_W - 18 - TRAIN_NAV_W;
  if (y) *y = TRAIN_NAV_Y;
  if (w) *w = TRAIN_NAV_W;
  if (h) *h = UI_TAP_MIN;
}
int trainNavAt(int16_t x, int16_t y) {
  for (int d = -1; d <= 1; d += 2) {
    int bx, by, bw, bh;
    trainNavRect(d, &bx, &by, &bw, &bh);
    if (x >= bx && x < bx + bw && y >= by && y <= by + bh) return d;
  }
  return 0;
}
// Turning past either end bumps rather than wrapping or closing.
void trainTurn(int dir) {
  const int n = (int)trainPage + dir;
  if (n < 0 || n >= TRAIN_PAGES) { sfxPlay(SFX_DENY); return; }
  trainPage = (uint8_t)n;
  sfxPlay(SFX_TAP);
}

void renderTrain() {
  for (int y = 0; y < 466; y += 2)
    gfx->drawFastHLine(0, y, 466, gNight ? 0x0000 : 0x2104);

  gfx->fillRoundRect(TRAIN_X, TRAIN_Y, TRAIN_W, TRAIN_H, 18, UI_WHITE);
  gfx->drawRoundRect(TRAIN_X, TRAIN_Y, TRAIN_W, TRAIN_H, 18, UI_INK);

  // The page's stat and its progress toward the IV-capped ceiling.
  if (trainPage >= TRAIN_PAGES) trainPage = 0;
  const char *title[TRAIN_PAGES] = { T(S_TR_ATK), T(S_TR_SPE), T(S_TR_DEF) };
  uiDrawTextCenter(CX, TRAIN_Y + 10, 24, TRAIN_W - 60, UIT_SMALL, UIT_TINY, title[trainPage], UI_INK);
  {
    const uint8_t cur[3] = { pet.trAtk, pet.trSpe, pet.trDef };
    const uint8_t cap[3] = { pet.trMaxAtk(), pet.trMaxSpe(), pet.trMaxDef() };
    const uint8_t pct = trainPct(cur[trainPage], cap[trainPage]);
    const int bx = TRAIN_X + 32, bw = TRAIN_W - 64, by = TRAIN_Y + 38;
    gfx->fillRoundRect(bx, by, bw, 10, 4, UI_TRACK);
    const int fw = (bw - 4) * pct / 100;
    if (fw > 0)
      gfx->fillRoundRect(bx + 2, by + 2, fw, 6, 3, pct >= 100 ? UI_BAR_OK : UI_BAR_WARN);
  }

  // The page's games: name on the left, record on the right.
  const StrId name[TG_COUNT] = { S_TG_TILT, S_TG_SUMO, S_TG_STRIKE,
                                 S_TG_FISH, S_TG_RHYTHM, S_TG_CATCH,
                                 S_TG_MEMORY, S_TG_BRACE, S_TG_BALANCE };
  const uint16_t hi[TG_COUNT] = { pet.tiltHi, pet.sumoHi, pet.strikeHi,
                                  pet.fishHi, pet.rhyHi, pet.catchHi,
                                  pet.memoHi, pet.braceHi, pet.balHi };
  for (int i = 0; i < TG_COUNT; i++) {
    if (TG_PAGE[i] != trainPage) continue;
    int x, y, w, h;
    trainTileRect(i, &x, &y, &w, &h);
    gfx->fillRoundRect(x, y, w, h, 14, UI_BG_DAY);
    gfx->drawRoundRect(x, y, w, h, 14, UI_INK);
    gfx->drawRoundRect(x + 1, y + 1, w - 2, h - 2, 13, UI_INK);
    uiDrawTextLeft(x + 18, y, h, w - 120, UIT_MID, UIT_SMALL, T(name[i]), UI_INK);
    char r[16];
    snprintf(r, sizeof(r), T(S_REC_FMT), hi[i]);
    uiDrawTextRight(x + w - 16, y, h, 96, UIT_SMALL, UIT_TINY, r, UI_INK_SOFT);
  }

  // Arrows (greyed at the ends), the page dots, and the passive-growth hint.
  for (int d = -1; d <= 1; d += 2) {
    int x, y, w, h;
    trainNavRect(d, &x, &y, &w, &h);
    const bool can = d < 0 ? trainPage > 0 : trainPage + 1 < TRAIN_PAGES;
    const uint16_t c = can ? UI_INK : UI_TRACK;
    gfx->fillRoundRect(x, y, w, h, 12, UI_BG_DAY);
    gfx->drawRoundRect(x, y, w, h, 12, c);
    const int ax = x + w / 2, ay = y + h / 2;
    if (d < 0) gfx->fillTriangle(ax - 8, ay, ax + 6, ay - 10, ax + 6, ay + 10, c);
    else gfx->fillTriangle(ax + 8, ay, ax - 6, ay - 10, ax - 6, ay + 10, c);
  }
  for (int p = 0; p < TRAIN_PAGES; p++) {
    const int dx = CX + (p * 2 - (TRAIN_PAGES - 1)) * 9;
    if (p == trainPage) gfx->fillCircle(dx, TRAIN_NAV_Y + 10, 4, UI_INK);
    else gfx->drawCircle(dx, TRAIN_NAV_Y + 10, 4, UI_INK_SOFT);
  }
  uiDrawTextCenter(CX, TRAIN_NAV_Y + 22, 16, TRAIN_W - 36 - 2 * TRAIN_NAV_W - 16,
                   UIT_MICRO, UIT_MICRO, T(S_TR_DEF_HINT), UI_INK);
  gfx->flush();   // without this the panel never updates and the screen freezes
}

// ---------- the box ----------
// Storage past the six that fight. A creature is moved by picking a party slot
// and then a box slot, which swaps them -- so one gesture covers deposit,
// withdraw and exchange rather than needing three.

// Should box slot `a` be drawn AFTER slot `b` under the current order?
//
// Empty slots always last, whatever the key: a grid with holes punched through it
// is harder to read than a full one, and the empty cells are only there to be
// swap targets anyway.
static bool boxSortAfter(uint16_t a, uint16_t b) {
  const PartyMon &ma = party.box[a], &mb = party.box[b];
  if (ma.empty() != mb.empty()) return ma.empty();
  if (ma.empty()) return false;                  // both empty: keep slot order
  if (boxSort == BSORT_DEX) {
    if (ma.dex != mb.dex) return ma.dex > mb.dex;
  } else if (boxSort == BSORT_LEVEL) {
    if (ma.level != mb.level) return ma.level < mb.level;   // strongest first
  }
  return false;      // equal keys: leave them in slot order, so this is STABLE
}

// Which REAL box slot a visual position shows.
//
// A VIEW PERMUTATION, NEVER A DATA ONE, and that is not a style preference.
// party.box[] is half of a CRC-checked checkpoint written as one record with the
// party; reordering the array would rewrite the largest blob in the store every
// time somebody glanced at the box, and boxDetail/boxSel/boxSwapFrom all carry
// REAL indices into it, so a sort landing mid-gesture would retarget a pending
// swap onto a different creature. Cache the sorted LOOK until a committed
// mutation or load changes the collection revision, not once per drawn cell.
//
// box_test asserts this is a BIJECTION for every mode, because the one bug class
// that matters here is two visual cells resolving to the same real slot -- which
// is how a creature gets overwritten.
uint16_t boxSlotFor(uint16_t visual) {
  if (visual >= BOX_SLOTS) return 0;
  if (boxSort == BSORT_SLOT || !party.box.data()) return visual;
  static uint16_t order[BOX_SLOTS];
  static uint32_t revision = 0;
  static uint8_t mode = BSORT_COUNT;
  if (mode != boxSort || revision != party.revision()) {
    for (uint16_t i = 0; i < BOX_SLOTS; i++) order[i] = i;
    std::sort(order, order + BOX_SLOTS, [](uint16_t a, uint16_t b) {
      if (boxSortAfter(a, b)) return false;
      if (boxSortAfter(b, a)) return true;
      return a < b;  // deterministic slot order for equal keys, including empties
    });
    mode = boxSort;
    revision = party.revision();
  }
  return order[visual];
}

const char *boxSortName() {
  switch (boxSort) {
    case BSORT_DEX:   return T(S_SORT_DEX);
    case BSORT_LEVEL: return T(S_SORT_LVL);
    default: return T(S_SORT_SLOT);
  }
}

bool boxHubHold(int16_t x, int16_t y) {
  if (uiCurrentScreen() != SCR_BOX || boxDetail || boxJumpOpen ||
      movePickOpen || releaseConfirm || !partyHubAt(x, y)) return false;
  boxJumpOpen = true;
  sfxPlay(SFX_TAP);
  return true;
}

void boxJumpRect(int dir, int *x, int *y, int *w, int *h) {
  if (x) *x = CX - 110;
  if (y) *y = dir < 0 ? 130 : 242;
  if (w) *w = 220;
  if (h) *h = UI_TAP_FINGER;
}

void renderBox() {
  gfx->fillScreen(RGB565_BLACK);
  gfx->fillCircle(CX, CY, 231, UI_BG_DAY);
  char head[32];
  snprintf(head, sizeof(head), T(S_BOX_FMT), party.boxCount(), BOX_SLOTS);
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(2);
  gfx->setCursor(CX - (int)strlen(head) * 6, 40);
  gfx->print(head);
  drawSaveWarning();
  if (boxJumpOpen) {
    char pg[12];
    snprintf(pg, sizeof(pg), "%u/%u", (unsigned)(boxPage + 1),
             (unsigned)(BOX_SLOTS / BOX_PER_PAGE));
    gfx->setCursor(CX - (int)strlen(pg) * 6, 86);
    gfx->print(pg);
    for (int dir = -1; dir <= 1; dir += 2) {
      int x, y, w, h;
      boxJumpRect(dir, &x, &y, &w, &h);
      gfx->fillRoundRect(x, y, w, h, 16, UI_TRACK);
      gfx->setCursor(CX - 18, y + h / 2 - 8);
      gfx->print(dir < 0 ? "-10" : "+10");
    }
    gfx->setCursor(CX - strlen(T(S_BACK)) * 6, 392);
    gfx->print(T(S_BACK));
    gfx->flush();
    return;
  }
  if (boxSwapFrom) {
    const PartyMon &p = party.slots[boxSwapFrom - 1];
    char sub[40];
    snprintf(sub, sizeof(sub), T(S_BOX_SWAP),
             p.empty() ? "-" : (p.nick[0] ? p.nick : DEX_TBL[p.dex].name));
    gfx->setTextColor(UI_INK);
    gfx->setTextSize(1);
    gfx->setCursor(CX - (int)strlen(sub) * 3, PSLOT_PROMPT_Y);
    gfx->print(sub);
  }
  for (uint8_t i = 0; party.box.data() && i < BOX_PER_PAGE; i++) {
    uint16_t visual = (uint16_t)boxPage * BOX_PER_PAGE + i;
    if (visual >= BOX_SLOTS) break;
    drawPartySlot(i, party.box[boxSlotFor(visual)]);
  }
  {
    // The hub carries the page AND the order, and tapping it cycles the order --
    // see boxTap(). It is the easiest place to hit on a round panel, and it used
    // to answer a tap by closing the box, which is what BACK and a swipe already
    // do twice over.
    char pg[12];
    snprintf(pg, sizeof(pg), "%u/%u", (unsigned)(boxPage + 1),
             (unsigned)(BOX_SLOTS / BOX_PER_PAGE));
    drawPartyHub(pg, boxSortName(), boxSwapFrom != 0);
  }
  gfx->setTextColor(UI_INK_SOFT);
  gfx->setTextSize(1);
  gfx->setCursor(CX - 27, 375);
  gfx->print("1s: +/-10");
  gfx->setTextSize(2);
  gfx->setCursor(CX - strlen(T(S_BACK)) * 6, 402);
  gfx->print(T(S_BACK));
  uiChrome();
  gfx->flush();
}

void boxTap(int16_t x, int16_t y) {
  if (!party.box.data()) { boxOpen = false; boxDetail = 0; sfxPlay(SFX_DENY); return; }
  if (boxJumpOpen) {
    for (int dir = -1; dir <= 1; dir += 2) {
      int bx, by, w, h;
      boxJumpRect(dir, &bx, &by, &w, &h);
      if (x < bx || x >= bx + w || y < by || y >= by + h) continue;
      int page = (int)boxPage + dir * 10;
      const int last = BOX_SLOTS / BOX_PER_PAGE - 1;
      boxPage = (uint8_t)(page < 0 ? 0 : page > last ? last : page);
      sfxPlay(SFX_TAP);
      return;
    }
    boxJumpOpen = false;
    return;
  }
  // The sheet is checked first and is modal in the same way the party's is.
  if (boxDetail) {
    if (releaseConfirm) { monSheetConfirmTap(x, y, true); return; }
    if (monSheetBtn(x, y, true)) {          // TO PARTY
      int free = party.firstFree();
      if (free < 0) {
        boxSel = boxDetail;
        boxDetail = 0;
        boxOpen = false;
        sfxPlay(SFX_TAP);
        return;
      }
      if (!party.swapPartyBox((uint8_t)free, boxDetail - 1)) { sfxPlay(SFX_DENY); return; }
      boxDetail = 0;
      boxSel = 0;
      sfxPlay(SFX_MEDAL);
      return;
    }
    if (monSheetBtn(x, y, false)) {         // RELEASE -- ask first, always
      releaseConfirm = true;
      sfxPlay(SFX_TAP);
      return;
    }
    if (y > 380) {                          // only the bottom BACK band (#24)
      boxDetail = 0;
      releaseConfirm = false;
      sfxPlay(SFX_TAP);
    }
    return;
  }
  // The hub cycles the order. Checked BEFORE the slots: the hub sits in the
  // middle of the ring and does not overlap them, but ordering it first keeps the
  // rule "the thing drawn on top answers first" true here as everywhere else.
  if (partyHubAt(x, y)) {
    boxSort = (uint8_t)((boxSort + 1) % BSORT_COUNT);
    // A pending swap is armed against a REAL slot, so re-ordering the view does
    // not invalidate it -- boxSlotFor() is a permutation of the same slots. The
    // open sheet is closed anyway, because it was opened from a visual position
    // the player can no longer see.
    boxDetail = 0;
    releaseConfirm = false;
    sfxPlay(SFX_TAP);
    return;
  }
  for (uint8_t i = 0; i < BOX_PER_PAGE; i++) {
    uint16_t visual = (uint16_t)boxPage * BOX_PER_PAGE + i;
    if (visual >= BOX_SLOTS) break;
    uint16_t idx = boxSlotFor(visual);
    if (partySlotAt(x, y) != (int)i) continue;
    if (boxSwapFrom) {           // a party slot is waiting: complete the trade
      if (party.slots[boxSwapFrom - 1].empty() && party.box[idx].empty()) {
        sfxPlay(SFX_DENY);
        return;
      }
      if (!party.swapPartyBox(boxSwapFrom - 1, idx)) { sfxPlay(SFX_DENY); return; }
      boxSwapFrom = 0;
      boxSel = 0;
      sfxPlay(SFX_MEDAL);
      return;
    }
    // Otherwise open its SHEET. It used to go straight to the party, which is a
    // lot to happen from one tap and left nowhere to put RELEASE; the sheet
    // offers TO PARTY explicitly and shows what you are about to move.
    if (party.box[idx].empty()) { sfxPlay(SFX_DENY); return; }
    boxDetail = idx + 1;
    releaseConfirm = false;
    sfxPlay(SFX_TAP);
    return;
  }
  // Only the bottom BACK band closes: a slightly missed circle used to close
  // the box and lose your page (issue #24). Swipe down also goes back.
  if (y > 380) {
    boxOpen = false;
    boxSwapFrom = 0;
    boxDetail = 0;
    releaseConfirm = false;
  }
}

// ---------- party ----------

void drawPartySlot(int i, const PartyMon &m) {
  int cx, cy;
  partySlotPos(i, &cx, &cy);
  gfx->fillCircle(cx, cy, PSLOT_R, m.empty() ? UI_TRACK : UI_WHITE);
  gfx->drawCircle(cx, cy, PSLOT_R, UI_INK);
  gfx->drawCircle(cx, cy, PSLOT_R - 1, UI_INK);
  if (m.empty()) {
    gfx->setTextColor(0x8410);
    gfx->setTextSize(2);
    gfx->setCursor(cx - (int)strlen(T(S_PARTY_EMPTY)) * 6, cy - 8);
    gfx->print(T(S_PARTY_EMPTY));
    return;
  }
  const uint8_t *th = thumbs.get(m.dex);
  // Fork: centred and scaled to fill the space above the name. It used to go
  // through drawThumb() with a 48 px box in mind, but drawThumb centres in an
  // 80 px gallery cell, so every sprite sat ~16 px right of centre at 1x.
  if (th) drawThumbFit(th, cx, cy + 4, 58, 46);
  const DexEntry &d = DEX_TBL[m.dex];
  const char *nm = m.nick[0] ? m.nick : d.name;
  int nmW = uiDrawTextCenter(cx - (m.shiny ? 4 : 0), cy + 5, 14, m.shiny ? 76 : 86,
                             UIT_MICRO, UIT_MICRO, nm, d.accent);
  if (m.shiny) {
    uiDrawTextLeft(cx - 4 + nmW / 2 + 2, cy + 5, 14, 10, UIT_MICRO, UIT_MICRO, "*", UI_BAR_WARN);
  }
  char lv[12];
  snprintf(lv, sizeof(lv), T(S_LVL_FMT), (unsigned)m.level);
  uiDrawTextCenter(cx, cy + 19, 18, 84, UIT_SMALL, UIT_TINY, lv, UI_INK);
}

// The last seat of the ring is the creature being raised right now.
void drawActiveSlot(int i) {
  int cx, cy;
  partySlotPos(i, &cx, &cy);
  gfx->fillCircle(cx, cy, PSLOT_R, UI_WHITE);
  gfx->drawCircle(cx, cy, PSLOT_R, UI_INK);
  gfx->drawCircle(cx, cy, PSLOT_R - 1, UI_INK);
  gfx->drawCircle(cx, cy, PSLOT_R - 3, UI_ACCENT);
  gfx->drawCircle(cx, cy, PSLOT_R - 4, UI_ACCENT);
  uiDrawTextCenter(cx, cy - 34, 12, 62, UIT_MICRO, UIT_MICRO, T(S_FOCUS_NOW), UI_INK);
  if (pet.isEgg()) {
    uiDrawTextCenter(cx, cy + 6, 22, 80, UIT_SMALL, UIT_TINY, T(S_EGG_HDR), UI_INK);
    return;
  }
  const PartyMon m = pet.toPartyMon();
  const uint8_t *th = thumbs.get(m.dex);
  if (th) drawThumbFit(th, cx, cy + 6, 46, 30);
  const DexEntry &d = DEX_TBL[m.dex];
  const char *nm = m.nick[0] ? m.nick : d.name;
  uiDrawTextCenter(cx, cy + 5, 14, 86, UIT_MICRO, UIT_MICRO, nm, d.accent);
  char lv[12];
  snprintf(lv, sizeof(lv), T(S_LVL_FMT), (unsigned)m.level);
  uiDrawTextCenter(cx, cy + 19, 18, 84, UIT_SMALL, UIT_TINY, lv, UI_INK);
}

// The hub in the middle of the ring. On the party it is the BOX button; in the
// box it is the page. Either way the centre of a round panel is the easiest
// place on it to hit, so the primary action belongs there.
void drawPartyHub(const char *top, const char *bot, bool armed) {
  gfx->fillCircle(CX, PSLOT_CY, PSLOT_HUB_R, armed ? UI_BAR_WARN : UI_BG_DAY);
  gfx->drawCircle(CX, PSLOT_CY, PSLOT_HUB_R, UI_INK);
  gfx->drawCircle(CX, PSLOT_CY, PSLOT_HUB_R - 1, UI_INK);
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(2);
  gfx->setCursor(CX - (int)strlen(top) * 6, PSLOT_CY - 14);
  gfx->print(top);
  gfx->setTextSize(1);
  gfx->setCursor(CX - (int)strlen(bot) * 3, PSLOT_CY + 10);
  gfx->print(bot);
}

void renderParty() {
  gfx->fillScreen(RGB565_BLACK);
  gfx->fillCircle(CX, CY, 231, UI_BG_DAY);

  char head[24];
  snprintf(head, sizeof(head), T(S_PARTY_FMT), party.teamCount());
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(3);
  gfx->setCursor(CX - (int)strlen(head) * 9, 42);
  gfx->print(head);

  // the box lives behind the hub in the middle of the ring; it also shows how
  // full it is, so the player knows there is anything in there without opening
  if (!partyPick) {
    char bl[24];
    snprintf(bl, sizeof(bl), "%u/%u", party.boxCount(), BOX_SLOTS);
    drawPartyHub(bl, T(S_BOX_BTN), boxSwapFrom != 0);
  }

  if (boxSel && party.box.data() && boxSel <= BOX_SLOTS) {
    const PartyMon &b = party.box[boxSel - 1];
    char sw[44];
    snprintf(sw, sizeof(sw), T(S_BOX_SWAP),
             b.nick[0] ? b.nick : DEX_TBL[b.dex].name);
    gfx->setTextColor(UI_INK);
    gfx->setTextSize(1);
    gfx->setCursor(CX - (int)strlen(sw) * 3, PSLOT_PROMPT_Y);
    gfx->print(sw);
  }

  // when a newcomer is waiting, say so instead of the usual hint. The urgency
  // is carried by the red CLOSE button below, not by tinting the sentence:
  // UI_BAR_BAD as small text on cream is 3.2:1.
  if (partyPick) {
    gfx->setTextColor(UI_INK);
    gfx->setTextSize(1);
    gfx->setCursor(CX - (int)strlen(T(S_PARTY_FULL)) * 3, PSLOT_PROMPT_Y);
    gfx->print(T(S_PARTY_FULL));
  }

  for (int i = 0; i < PARTY_STORED; i++) drawPartySlot(i, party.slots[i]);
  drawActiveSlot(PARTY_STORED);

  // exit: an explicit button, always in the same place
  const char *ex = partyPick ? T(S_PARTY_LETGO) : T(S_CLOSE);
  gfx->fillRoundRect(PARTYCLOSE_X, PARTYCLOSE_Y, PARTYCLOSE_W, PARTYCLOSE_H, 12,
                     partyPick ? UI_BAR_BAD : UI_TRACK);
  gfx->drawRoundRect(PARTYCLOSE_X, PARTYCLOSE_Y, PARTYCLOSE_W, PARTYCLOSE_H, 12, UI_INK);
  gfx->setTextColor(partyPick ? UI_WHITE : UI_INK);
  gfx->setTextSize(2);
  gfx->setCursor(CX - (int)strlen(ex) * 6, PARTYCLOSE_Y + 14);
  gfx->print(ex);
  uiChrome();
  gfx->flush();
}

// ---------- teclado para renombrar ----------

static const char KB_KEYS[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ.-";  // 28 + DEL + OK = 30
#define KB_COLS 6
#define KB_X 40
#define KB_Y 150
#define KB_W 64
#define KB_H 52

// The keyboard is shared, so it has to be told what it is naming. It used to
// hardcode pet.rename() on commit, which is why a second caller needed this.
void openKeyboardFor(uint8_t target) {
  kbTarget = target;
  kbOpen = true;
  const char *cur = (target == KB_TRAINER) ? pet.trainerName : pet.nick;
  strncpy(nameBuf, cur, sizeof(nameBuf) - 1);
  nameBuf[sizeof(nameBuf) - 1] = 0;
  nameLen = strlen(nameBuf);
}
void openKeyboard() { openKeyboardFor(KB_PET); }

// fork: the full-character keyboard for the Wi-Fi name and password (Settings >
// UPDATES). Four key pages: abc, ABC, digits and common symbols, and the rest of
// ASCII; a name is 32 characters at most, a password 63. The name first, then the
// password; an empty name with OK backs out. Seven columns of 58 px in the middle
// of the glass, and a narrower bottom row (mode, space, <-, OK) so that OK is not
// out in the round panel's corner.
static const char KB_TXT[4][29] = {
  "abcdefghijklmnopqrstuvwxyz",
  "ABCDEFGHIJKLMNOPQRSTUVWXYZ",
  "0123456789!@#$%^&*()-_=+.,?",
  "[]{}\\|;:'\"<>/`~",
};
#define TK_COLS 7
#define TK_X (CX - TK_COLS * 29)
#define TK_PITCH 58
#define TK_Y 150
#define TK_ROW 52
#define TK_KEY_W 52
#define TK_KEY_H 46
// the bottom row: x offsets and widths of mode, space, <-, OK
static const int16_t TK_BOT_X[4] = {88, 148, 252, 312};
static const int16_t TK_BOT_W[4] = {54, 98, 54, 66};
void openWifiEntry() {
  kbTarget = KB_WIFI_SSID;
  kbOpen = true;
  kbPage = 0;
  nuSsid(textBuf, sizeof(textBuf));   // start from the name already set: a typo in the password is then a short fix
  textLen = (uint8_t)strlen(textBuf);
  wifiTmp[0] = 0;
}
static void tkKey(int x, int y, int w, const char *label, uint16_t fill, int size) {
  gfx->fillRoundRect(x, y, w, TK_KEY_H, 6, fill);
  gfx->drawRoundRect(x, y, w, TK_KEY_H, 6, UI_INK);
  if (!label) return;
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(size);
  gfx->setCursor(x + (w - (int)strlen(label) * 6 * size) / 2, y + (TK_KEY_H - 7 * size) / 2);
  gfx->print(label);
}
static void renderTextEntry() {
  gfx->fillScreen(RGB565_BLACK);
  gfx->fillCircle(CX, CY, 231, UI_BG_DAY);
  const bool ssid = kbTarget == KB_WIFI_SSID;
  const char *title = T(ssid ? S_KB_WIFI_NAME : S_KB_WIFI_PASS);
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(2);
  gfx->setCursor(CX - (int)strlen(title) * 6, 56);
  gfx->print(title);
  gfx->fillRoundRect(83, 84, 300, 40, 8, UI_WHITE);
  gfx->drawRoundRect(83, 84, 300, 40, 8, UI_INK);
  char shown[28];
  const bool cut = textLen > 22;
  snprintf(shown, sizeof(shown), "%s%s_", cut ? ".." : "", textBuf + (cut ? textLen - 20 : 0));
  gfx->setCursor(95, 96);
  gfx->print(shown);
  uiDrawTextCenter(CX, 126, 18, 300, UIT_SMALL, UIT_TINY, ssid ? T(S_KB_EMPTY_CANCEL) : wifiTmp, UI_INK_SOFT);   // the name stage: how to back out; the password stage: for which network
  static const char *const PAGE_LABEL[4] = {"ABC", "123", "#+=", "abc"};   // what the mode key switches TO
  for (int i = 0; i < TK_COLS * 4; i++) {
    const char c = KB_TXT[kbPage][i];       // beyond the page's last character this is NUL: a dead key
    const int x = TK_X + (i % TK_COLS) * TK_PITCH, y = TK_Y + (i / TK_COLS) * TK_ROW;
    char one[2] = {c, 0};
    tkKey(x, y, TK_KEY_W, c ? one : nullptr, c ? UI_WHITE : UI_TRACK, 2);
  }
  const int by = TK_Y + 4 * TK_ROW;
  tkKey(TK_BOT_X[0], by, TK_BOT_W[0], PAGE_LABEL[kbPage], UI_BAR_WARN, 2);
  tkKey(TK_BOT_X[1], by, TK_BOT_W[1], "SPACE", UI_WHITE, 2);
  tkKey(TK_BOT_X[2], by, TK_BOT_W[2], "<-", UI_BAR_WARN, 2);
  tkKey(TK_BOT_X[3], by, TK_BOT_W[3], "OK", UI_BAR_WARN, 2);
  gfx->flush();
}
static void textEntryAdd(char c) {
  const uint8_t cap = kbTarget == KB_WIFI_SSID ? 32 : 63;
  if (c && textLen < cap) { textBuf[textLen++] = c; textBuf[textLen] = 0; }
}
static void textEntryOk() {
  if (kbTarget == KB_WIFI_SSID) {          // OK on the name
    if (!textLen) { kbOpen = false; return; }          // empty: back out
    strncpy(wifiTmp, textBuf, sizeof(wifiTmp) - 1);
    wifiTmp[sizeof(wifiTmp) - 1] = 0;
    kbTarget = KB_WIFI_PASS;
    textBuf[0] = 0;
    textLen = 0;
    kbPage = 0;
    return;
  }
  const bool ok = nuSetCreds(wifiTmp, textBuf);        // OK on the password
  memset(textBuf, 0, sizeof(textBuf));                 // the password does not linger in RAM
  memset(wifiTmp, 0, sizeof(wifiTmp));
  textLen = 0;
  kbOpen = false;
  nuReset();
  sfxPlay(ok ? SFX_TAP : SFX_DENY);
}
static void textEntryTap(int16_t x, int16_t y) {
  const int row = (y - TK_Y) / TK_ROW;
  if (y < TK_Y || row > 4) return;
  if (row == 4) {
    if (y > TK_Y + 4 * TK_ROW + TK_KEY_H) return;
    for (int k = 0; k < 4; k++) {
      if (x < TK_BOT_X[k] || x > TK_BOT_X[k] + TK_BOT_W[k]) continue;
      if (k == 0) kbPage = (kbPage + 1) & 3;
      else if (k == 1) textEntryAdd(' ');
      else if (k == 2) { if (textLen) textBuf[--textLen] = 0; }
      else textEntryOk();
      return;
    }
    return;
  }
  const int col = (x - TK_X) / TK_PITCH;
  if (x < TK_X || col >= TK_COLS || (y - TK_Y) % TK_ROW > TK_KEY_H || (x - TK_X) % TK_PITCH > TK_KEY_W) return;
  textEntryAdd(KB_TXT[kbPage][row * TK_COLS + col]);
}
void renderKeyboard() {
  if (kbTarget >= KB_WIFI_SSID) { renderTextEntry(); return; }   // fork: the Wi-Fi keyboard
  gfx->fillScreen(RGB565_BLACK);
  gfx->fillCircle(CX, CY, 231, UI_BG_DAY);
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(2);
  const char *kbTitle = kbTarget == KB_TRAINER ? T(S_YOUR_NAME) : T(S_NAME);   // fork: naming yourself
  gfx->setCursor(CX - strlen(kbTitle) * 6, 56);
  gfx->print(kbTitle);
  // buffer actual
  gfx->fillRoundRect(83, 84, 300, 40, 8, UI_WHITE);
  gfx->drawRoundRect(83, 84, 300, 40, 8, UI_INK);
  gfx->setTextSize(3);
  gfx->setCursor(95, 94);
  gfx->print(nameLen ? nameBuf : "_");

  for (int i = 0; i < 30; i++) {
    int x = KB_X + (i % KB_COLS) * KB_W, y = KB_Y + (i / KB_COLS) * KB_H;
    bool special = (i >= 28);
    gfx->fillRoundRect(x, y, KB_W - 6, KB_H - 6, 6, special ? UI_BAR_WARN : UI_WHITE);
    gfx->drawRoundRect(x, y, KB_W - 6, KB_H - 6, 6, UI_INK);
    gfx->setTextColor(UI_INK);
    gfx->setTextSize(2);
    if (i < 28) {
      gfx->setCursor(x + KB_W / 2 - 9, y + KB_H / 2 - 10);
      gfx->print(KB_KEYS[i]);
    } else {
      const char *lab = (i == 28) ? "<-" : "OK";
      gfx->setCursor(x + KB_W / 2 - 15, y + KB_H / 2 - 10);
      gfx->print(lab);
    }
  }
  gfx->flush();
}

void keyboardTap(int16_t x, int16_t y) {
  if (kbTarget >= KB_WIFI_SSID) { textEntryTap(x, y); return; }
  int col = (x - KB_X) / KB_W, row = (y - KB_Y) / KB_H;
  if (col < 0 || col >= KB_COLS || row < 0 || row >= 5) return;
  int i = row * KB_COLS + col;
  if (i >= 30) return;
  if (i == 28) {  // borrar
    if (nameLen) nameBuf[--nameLen] = 0;
  } else if (i == 29) {  // OK
    if (kbTarget == KB_TRAINER) pet.renameTrainer(nameBuf);
    else pet.rename(nameBuf);
    kbOpen = false;
  } else if (nameLen < sizeof(nameBuf) - 1) {
    nameBuf[nameLen++] = KB_KEYS[i];
    nameBuf[nameLen] = 0;
  }
}

// ---------- galeria pokedex ----------

#define GAL_X 73
#define GAL_Y 84
#define GAL_CELL 80

// dibuja una miniatura centrada en su celda; sil=true la pinta en tinta
// A thumbnail's opaque pixels, scaled (nearest neighbour, up to 2x) to fit
// maxW x maxH, centred on cx with their bottom on bottomY. For the party ring,
// where a slot is a circle and the name sits under the picture.
void drawThumbFitEx(const uint8_t *b, int cx, int bottomY, int maxW, int maxH, bool sil);
void drawThumbFit(const uint8_t *b, int cx, int bottomY, int maxW, int maxH) {
  drawThumbFitEx(b, cx, bottomY, maxW, maxH, false);
}
void drawThumbFitEx(const uint8_t *b, int cx, int bottomY, int maxW, int maxH, bool sil) {
  const uint8_t w = b[0], h = b[1], n = b[2];
  const uint8_t *pal = b + 3;
  const uint8_t *d = pal + n * 2;
  int x0 = w, y0 = h, x1 = -1, y1 = -1;   // the opaque box
  for (int r = 0; r < h; r++)
    for (int c = 0; c < w; c++)
      if (d[r * w + c] != 0xFF) {
        if (c < x0) x0 = c;
        if (c > x1) x1 = c;
        if (r < y0) y0 = r;
        if (r > y1) y1 = r;
      }
  if (x1 < 0) return;
  const int cw = x1 - x0 + 1, ch = y1 - y0 + 1;
  // scale in 1/256ths: as large as fits, never past 2x
  int q = 512;
  if (cw * q > maxW * 256) q = maxW * 256 / cw;
  if (ch * q > maxH * 256) q = maxH * 256 / ch;
  const int dw = cw * q / 256, dh = ch * q / 256;
  if (dw <= 0 || dh <= 0) return;
  const int ox = cx - dw / 2, oy = bottomY - dh;
  for (int yy = 0; yy < dh; yy++) {
    const uint8_t *row = d + (y0 + yy * 256 / q) * w + x0;
    int xx = 0;
    while (xx < dw) {
      const uint8_t k = row[xx * 256 / q];
      int run = 1;
      while (xx + run < dw && row[(xx + run) * 256 / q] == k) run++;
      if (k != 0xFF) gfx->drawFastHLine(ox + xx, oy + yy, run, sil ? (uint16_t)0x2945 : (uint16_t)(pal[k * 2] | (pal[k * 2 + 1] << 8)));
      xx += run;
    }
  }
}

void drawThumb(const uint8_t *b, int x, int y, int s, bool sil) {
  uint8_t w = b[0], h = b[1], n = b[2];
  const uint8_t *pal = b + 3;
  const uint8_t *d = pal + n * 2;
  int ox = x + (GAL_CELL - w * s) / 2;
  int oy = y + (GAL_CELL - h * s) / 2;
  for (int r = 0; r < h; r++) {
    const uint8_t *row = d + r * w;
    forRuns(w, [&](int c) { return indexedKey(row[c], sil); },
            [&](int c0, int len, int k) {
              uint16_t col = sil ? INK_K : (uint16_t)(pal[k * 2] | (pal[k * 2 + 1] << 8));
              gfx->fillRect(ox + c0 * s, oy + r * s, len * s, s, col);
            });
  }
}

// ---------------------------------------------------------------------------
// The filter, as four small functions. THE draw path and THE tap path both go
// through galleryAt(), which is the whole point: with a filter on, the grid is no
// longer contiguous, so the cell arithmetic that used to be repeated in both
// places would put a tap on a different creature than the one drawn.

// ALL, HATCHED and CAUGHT draw the whole region classic-style (members in colour,
// missing entries as silhouettes) so gaps in the hatched/caught dex are visible.
// SHINY stays compact so shinies don't hide across 65 pages of silhouettes.
bool galleryPass(int16_t dex) {
  if (galleryFilter == GFILT_SHINY) return pet.inDex(DEXV_COMPLETE, true, dex);
  (void)dex;
  return true;
}

uint16_t galleryCount() {
  uint16_t n = 0;
  for (int16_t d = GAL_LO; d <= GAL_HI && d <= DEX_COUNT; d++)
    if (galleryPass(d)) n++;
  return n;
}

// The dex number at a visual grid position, or 0 past the end.
int16_t galleryAt(uint16_t visual) {
  uint16_t n = 0;
  for (int16_t d = GAL_LO; d <= GAL_HI && d <= DEX_COUNT; d++) {
    if (!galleryPass(d)) continue;
    if (n == visual) return d;
    n++;
  }
  return 0;
}

// At least one page even when the filter matches nothing, so the screen can SAY
// so rather than drawing an empty grid that reads as a crash.
uint8_t galleryPages() {
  const uint16_t n = galleryCount();
  const uint8_t p = (uint8_t)((n + GAL_PER_PAGE - 1) / GAL_PER_PAGE);
  return p ? p : 1;
}

static const StrId GAL_VIEW_LABEL[GAL_VIEWS] = {
  S_FILT_ALL, S_FILT_HATCHED, S_FILT_CAUGHT, S_FILT_SHINY
};

const char *galleryFilterName() {
  return T(GAL_VIEW_LABEL[galleryFilter % GAL_VIEWS]);
}

static void galleryViewWidths(int *w) {
  int sum = (GAL_VIEWS - 1) * GAL_VBTN_GAP;
  for (uint8_t k = 0; k < GAL_VIEWS; k++) {
    int tw = uiTextWidth(UIT_MICRO, T(GAL_VIEW_LABEL[k])) + 10;
    w[k] = tw < 56 ? 56 : tw;
    sum += w[k];
  }
  while (sum > 304) {
    int best = -1;
    for (uint8_t k = 0; k < GAL_VIEWS; k++) {
      if (w[k] > 56 && (best < 0 || w[k] > w[best])) best = k;
    }
    if (best < 0) break;
    w[best]--;
    sum--;
  }
}

void galleryViewRect(uint8_t i, int *x, int *w) {
  int widths[GAL_VIEWS];
  galleryViewWidths(widths);
  int total = (GAL_VIEWS - 1) * GAL_VBTN_GAP;
  for (uint8_t k = 0; k < GAL_VIEWS; k++) total += widths[k];
  int at = CX - total / 2;
  for (uint8_t k = 0; k < i; k++) at += widths[k] + GAL_VBTN_GAP;
  *x = at; *w = widths[i % GAL_VIEWS];
}

int8_t galleryViewAt(int16_t x, int16_t y) {
  if (y < GAL_VBTN_Y - 2 || y > GAL_VBTN_Y + GAL_VBTN_H + 1) return -1;
  for (uint8_t i = 0; i < GAL_VIEWS; i++) {
    int bx, bw; galleryViewRect(i, &bx, &bw);
    if (x >= bx - 2 && x < bx + bw + 2) return (int8_t)i;
  }
  return -1;
}

// Cycling the filter can leave the page past the end of a shorter result, and a
// page number beyond the count draws nothing at all. One place fixes it, called
// by everything that changes either the filter or the region.
void galleryClampPage() {
  const uint8_t n = galleryPages();
  if (galleryPage >= n) galleryPage = n - 1;
}

void renderGallery() {
  if (galleryDetail) {  // vista detalle: se redibuja siempre (animada)
    gfx->fillScreen(RGB565_BLACK);
    gfx->fillCircle(CX, CY, 231, UI_BG_DAY);
    const DexEntry &d = DEX_TBL[galleryDetail];
    bool reg = galleryMember(galleryDetail);
    bool sh = reg && pet.inDex(gvWhich(), true, galleryDetail);
    char head[24];
    snprintf(head, sizeof(head), "N.%03d %s%s", galleryDetail,
             sh ? "*" : "", reg ? d.name : "???");
    gfx->setTextColor(reg ? d.accent : UI_INK);
    int glen = strlen(head);
    int gts = (glen <= 13) ? 3 : 2;  // auto-encoge nombres largos (no caben a t3)
    gfx->setTextSize(gts);
    gfx->setCursor(CX - glen * (gts == 3 ? 9 : 6), gts == 3 ? 56 : 60);
    gfx->print(head);
    if (galleryPmd.loaded) {
      // animado y a color si esta registrado; silueta estatica si no (estilo "?")
      drawPmdActM(galleryPmd, PMD_IDLE, CX, 300, reg ? millis() : 0, true, !reg, 6);
    } else {
      const uint8_t *t = thumbs.get(galleryDetail);
      if (t) drawThumb(t, CX - GAL_CELL, 135, 4, !reg);
    }
    gfx->setTextColor(UI_INK);
    gfx->setTextSize(2);
    gfx->setCursor(CX - strlen(T(S_DETAIL_BACK)) * 6, 408);
    gfx->print(T(S_DETAIL_BACK));
    uiChrome();
    gfx->flush();
    return;
  }

  if (!galleryDirty) return;  // la rejilla es estatica
  galleryDirty = false;

  gfx->fillScreen(RGB565_BLACK);
  gfx->fillCircle(CX, CY, 231, UI_BG_DAY);
  // the region's own name and its own tally for the active Pokedex view
  char head[32];
  const RegionInfo &grg = REGIONS[galleryRegion % GAL_REGIONS];
  snprintf(head, sizeof(head), "%s %u/%u", grg.name,
           pet.dexCountIn(gvWhich(), gvShiny(), grg.lo, grg.hi), (unsigned)GAL_SPAN);
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(3);
  gfx->setCursor(CX - strlen(head) * 9, 36);
  gfx->print(head);
  // Four view buttons under the tally: ALL / HATCHED / CAUGHT / SHINY.
  // The chosen one is filled so a view left on is unmistakable.
  for (uint8_t i = 0; i < GAL_VIEWS; i++) {
    int bx, bw; galleryViewRect(i, &bx, &bw);
    const bool on = galleryFilter == i;
    gfx->fillRoundRect(bx, GAL_VBTN_Y, bw, GAL_VBTN_H, 6, on ? UI_INK : UI_WHITE);
    gfx->drawRoundRect(bx, GAL_VBTN_Y, bw, GAL_VBTN_H, 6, UI_INK);
    const char *l = T(GAL_VIEW_LABEL[i]);
    uiDrawTextCenter(bx + bw / 2, GAL_VBTN_Y, GAL_VBTN_H, bw - 6,
                     UIT_MICRO, UIT_MICRO, l, on ? UI_WHITE : UI_INK);
  }

  if (galleryCount() == 0) {
    // SAY SO. An empty grid is indistinguishable from a crash, and the filter
    // that caused it is one tap away.
    gfx->setTextColor(UI_INK_SOFT);
    gfx->setTextSize(2);
    gfx->setCursor(CX - strlen(T(S_FILT_NONE)) * 6, 220);
    gfx->print(T(S_FILT_NONE));
  }
  for (int r = 0; r < 4; r++) {
    for (int c = 0; c < 4; c++) {
      const uint16_t visual = (uint16_t)galleryPage * GAL_PER_PAGE + r * 4 + c;
      const int16_t dex = galleryAt(visual);
      if (!dex) break;                 // past the end of the filtered list
      int x = GAL_X + c * GAL_CELL, y = GAL_Y + r * GAL_CELL;
      const uint8_t *t = thumbs.get(dex);
      if (t) {
        const bool member = galleryMember(dex);
        drawThumb(t, x, y, 2, !member);
        if (member && pet.inDex(gvWhich(), true, dex)) {
          gfx->setTextColor(UI_BAR_WARN);
          gfx->setTextSize(2);
          gfx->setCursor(x + 62, y + 4);
          gfx->print("*");
        }
      } else {
        char num[6];
        snprintf(num, sizeof(num), "%d", dex);
        gfx->setTextColor(UI_INK_SOFT);
        gfx->setTextSize(2);
        gfx->setCursor(x + 24, y + 32);
        gfx->print(num);
      }
    }
  }
  // A page number, not a row of dots. 25 dots do not fit across the bottom of
  // a round panel -- the chord at that height is only ~228 px -- and counting
  // them to find where you are is worse than reading the number.
  char pg[12];
  snprintf(pg, sizeof(pg), "%d/%d", galleryPage + 1, (int)galleryPages());
  gfx->setTextColor(UI_INK_SOFT);
  gfx->setTextSize(2);
  gfx->setCursor(CX - (int)strlen(pg) * 6, 410);
  gfx->print(pg);
  uiChrome();
  gfx->flush();
}

void galleryTap(int16_t x, int16_t y) {
  if (galleryDetail) {  // volver a la rejilla
    galleryDetail = 0;
    galleryPmd.unload();
    galleryDirty = true;
    return;
  }
  // The view buttons, BEFORE the exit band: the title above them still exits.
  const int8_t v = galleryViewAt(x, y);
  if (v >= 0) {
    galleryFilter = (uint8_t)v;
    galleryClampPage();
    galleryDirty = true;
    sfxPlay(SFX_TAP);
    return;
  }
  // Dead space does nothing. The title used to exit on tap, which a thumb aiming
  // for the view buttons below it hit by accident (issue #24). Swipe down goes back.
  if (y < GAL_Y) return;
  int c = (x - GAL_X) / GAL_CELL, r = (y - GAL_Y) / GAL_CELL;
  if (c < 0 || c > 3 || r < 0 || r > 3) return;
  // The SAME function the grid was drawn from, so a tap cannot land on a
  // different creature than the one under the finger.
  const int16_t dex = galleryAt((uint16_t)galleryPage * GAL_PER_PAGE + r * 4 + c);
  if (!dex) return;
  galleryDetail = dex;
  const bool member = galleryMember(dex);
  galleryPmd.load(dex, member && pet.inDex(gvWhich(), true, dex));
  // Only for an entry the player has actually filled in. Playing the cry of a
  // silhouette would hand over the one thing the "???" is withholding.
  if (member) audioCry(dex);
}

void drawBattery() {
  int pc = batPercent();
  if (pc < 0) return;  // sin bateria conectada
  int x = CX - 14, y = 12, w = 24, h = 11;
  bool charging = batCharging();
  uint16_t col = charging ? UI_BAR_OK
                 : (pc >= 40) ? inkColor()
                 : (pc >= 15) ? UI_BAR_WARN
                              : UI_BAR_BAD;
  gfx->drawRoundRect(x, y, w, h, 2, col);
  gfx->fillRect(x + w, y + 3, 3, 5, col);  // borne
  if (charging) {
    // rayo de carga (zigzag) en vez de la barra de nivel
    uint16_t bolt = C565(0xff, 0xd9, 0x4a);
    int bx = x + w / 2;
    gfx->fillTriangle(bx + 3, y + 1, bx - 4, y + 6, bx + 1, y + 6, bolt);
    gfx->fillTriangle(bx - 1, y + 5, bx + 4, y + 5, bx - 3, y + 10, bolt);
  } else {
    int fw = (w - 4) * pc / 100;
    if (fw > 0) gfx->fillRect(x + 2, y + 2, fw, h - 4, col);
  }
}

// Drawn beside the battery when Pet::saveHealthy() goes false (NVS would not
// open, or it has refused three writes in a row) OR when gNvsLow is set (the
// partition itself is close to full).
//
// The low-space case matters just as much: a full partition is erased WHOLE by
// the Arduino core on the NEXT BOOT (see nvsinfo.cpp), so a save can still be
// succeeding right up until a restart wipes every badge and every save on the
// device. `nvsLowOnSpace()` existed only in the serial HEALTH log before this,
// which is exactly how a player found out: by getting wiped, with no earlier
// sign on the one screen they were actually looking at.
//
// Deliberately not a dialog. The condition persists, so a modal would be
// dismissed once and then forgotten, and it is not actionable in the moment --
// what the player needs is to know before they put in another week, so they can
// EXPORT. The firmware could not say this at all before: the only symptom was a
// line on a serial port no player has attached.
void drawSaveWarning() {
  if (pet.saveHealthy() && party.saveHealthy() && !gNvsLow && !focusBlocked) return;
  const int x = CX - 40, y = 11, w = 13, h = 13;
  gfx->fillTriangle(x + w / 2, y, x, y + h, x + w, y + h, UI_BAR_BAD);
  gfx->fillRect(x + w / 2, y + 5, 2, 4, RGB565_BLACK);   // the "!"
  gfx->fillRect(x + w / 2, y + 10, 2, 2, RGB565_BLACK);
}

void drawHeader(const char *name, uint16_t nameColor, const char *msg) {
  drawBattery();
  drawSaveWarning();
  gfx->setTextColor(nameColor);
  gfx->setTextSize(3);
  gfx->setCursor(CX - strlen(name) * 9, HEADER_NAME_Y);
  gfx->print(name);
  gfx->setTextColor(inkColor());
  gfx->setTextSize(2);
  gfx->setCursor(CX - strlen(msg) * 6, 90);
  gfx->print(msg);
  if (gStatusItem != ITEM_NONE) drawItemIcon(gStatusItem, CX - (int)strlen(msg) * 6 - 20, 97, 1);
}

// animacion de la ceremonia (10s): despedida = reverencia con corazones y se
// aleja caminando; escapada = se asusta y sale corriendo. Sustituye al idle.
void drawCeremony() {
  if (!pmd.loaded) { drawPet(); return; }  // respaldo si no hay sprite PMD
  uint32_t now = millis();
  float t = pet.ceremonyT();               // 0..1 a lo largo de los 10s
  bool panic = (pet.ceremony == CER_RUNAWAY);
  int x = CX, y = PET_GROUND;
  uint8_t act = PMD_IDLE;

  if (panic) {
    // final triste: penumbra azulada + lluvia
    for (int i = 0; i < 46; i++) {
      int rx = (i * 47 + now / 3) % 466;
      int ry = (i * 91 + now / 2) % 470;
      gfx->drawLine(rx, ry, rx - 3, ry + 12, C565(0x6a, 0x84, 0xb0));
    }
    bool fade = false;
    if (t < 0.30f) {                       // cabizbajo, temblando
      act = pmd.has(PMD_HURT) ? PMD_HURT : PMD_IDLE;
      x = CX + (int)(4 * sinf(now * 0.04f));
    } else {                               // se aleja despacio y se desvanece
      act = pmd.has(PMD_WALKL) ? PMD_WALKL : PMD_IDLE;
      x = CX - (int)(((t - 0.30f) / 0.70f) * (CX + 120));
      fade = (t > 0.6f) && ((now / 160) % 2 == 0);  // parpadea hacia la silueta
    }
    drawPmdAct(act, x, y, now, true, fade, 5);  // fade=silueta: se difumina al irse
    // lagrima cayendo del bicho
    if (t < 0.55f) {
      int ty = y - 150 + (int)((now / 6) % 40);
      gfx->fillRect(x + 6, ty, 3, 6, C565(0x9a, 0xc4, 0xe8));
    }
    return;
  }

  // despedida epica: halo dorado pulsante + chispas y corazones que ascienden
  int gcy = PET_GROUND - 96;
  for (int k = 0; k < 4; k++) {
    int r = 60 + k * 34 + (int)(10 * sinf(now * 0.02f));
    gfx->drawCircle(CX, gcy, r, C565(0xff, 0xdf, 0x8a));
  }
  for (int i = 0; i < 16; i++) {
    int px = (i * 71 + 28) % 466;
    int py = 410 - (int)((now / 8 + i * 70) % 360);   // suben y reaparecen abajo
    if (py < 30) continue;
    if (i % 4 == 0) drawMap(SPR_HEART, 32, px - 8, py - 8, 1, false);  // corazoncito
    else gfx->fillRect(px, py, 4, 4, (i % 2) ? C565(0xff, 0xe7, 0x9f) : C565(0xff, 0x9a, 0xc0));
  }

  if (t < 0.45f) {                         // reverencia / pose de despedida
    act = pmd.has(PMD_POSE) ? PMD_POSE : (pmd.has(PMD_NOD) ? PMD_NOD : PMD_IDLE);
  } else {                                 // se aleja por la derecha
    act = pmd.has(PMD_WALKR) ? PMD_WALKR : PMD_IDLE;
    x = CX + (int)(((t - 0.45f) / 0.55f) * (CX + 140));
  }
  drawPmdAct(act, x, y, now, true, false, 5);
  if (pet.showHeart())                     // corazon grande siguiendo al bicho
    drawMap(SPR_HEART, 32, x + 50, y - 190, 2, false);
}

// dialogo de decision (2 botones apilados): evolucionar/mantener o despedirse/quedaros
// The two confirm buttons' hit areas, so a test can hold them to UI_TAP_MIN and
// prove they do not overlap without restating the numbers.
void uiConfirmRects(int *b1Top, int *b1Bot, int *b2Top, int *b2Bot) {
  *b1Top = CONFIRM_B1_Y;
  *b1Bot = CONFIRM_B1_Y + CONFIRM_BTN_H;
  *b2Top = CONFIRM_B2_Y;
  *b2Bot = CONFIRM_B2_Y + CONFIRM_BTN_H;
}

// Draws the panel and its two buttons. sub1/sub2 are optional lines between the
// question and the buttons -- what the choice COSTS, which for anything
// irreversible has to be on screen before the tap, not after it.
void drawConfirmPanel(const char *q, const char *sub1, const char *sub2,
                      uint16_t subCol, const char *o1, uint16_t c1, uint16_t t1,
                      const char *o2, uint16_t c2, uint16_t t2) {
  gfx->fillRoundRect(CONFIRM_X, CONFIRM_Y, CONFIRM_W, CONFIRM_H, 16, UI_WHITE);
  gfx->drawRoundRect(CONFIRM_X, CONFIRM_Y, CONFIRM_W, CONFIRM_H, 16, UI_INK);
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(2);
  gfx->setCursor(CX - (int)strlen(q) * 6, 176);
  gfx->print(q);
  if (sub1 || sub2) {
    gfx->setTextSize(1);
    gfx->setTextColor(subCol);
    if (sub1) {
      gfx->setCursor(CX - (int)strlen(sub1) * 3, sub2 ? 188 : 194);
      gfx->print(sub1);
    }
    if (sub2) {
      gfx->setCursor(CX - (int)strlen(sub2) * 3, 197);
      gfx->print(sub2);
    }
    gfx->setTextSize(2);
    gfx->setTextColor(UI_INK);
  }
  gfx->fillRoundRect(CONFIRM_BTN_X, CONFIRM_B1_Y, CONFIRM_BTN_W, CONFIRM_BTN_H, 12, c1);
  gfx->setTextColor(t1);
  gfx->setCursor(CX - (int)strlen(o1) * 6, CONFIRM_B1_Y + 18);
  gfx->print(o1);
  gfx->fillRoundRect(CONFIRM_BTN_X, CONFIRM_B2_Y, CONFIRM_BTN_W, CONFIRM_BTN_H, 12, c2);
  gfx->setTextColor(t2);
  gfx->setCursor(CX - (int)strlen(o2) * 6, CONFIRM_B2_Y + 18);
  gfx->print(o2);
}

void drawChoiceDialog() {
  const char *q, *o1, *o2;
  const char *sub1 = nullptr, *sub2 = nullptr;
  uint16_t c1, c2, t1, t2;
  if (choiceKind == 1) {  // evolucion
    q = T(S_EVO_Q); o1 = T(S_EVO_TAP); o2 = T(S_EVO_KEEP);
    c1 = UI_BAR_BAD; t1 = UI_WHITE; c2 = UI_TRACK; t2 = UI_INK;
  } else if (choiceKind == 3) {   // retirada a peticion
    q = T(S_RETIRE_Q); o1 = T(S_FAR_GO); o2 = T(S_FAR_STAY);
    c1 = UI_BAR_WARN; t1 = UI_INK; c2 = UI_ACCENT; t2 = UI_WHITE;
    // The price, spelled out, and only when there is one: retiring a creature
    // that has already earned its farewell costs nothing and must not claim to.
    // An EARLY one now costs TWO things and says both -- the creature is not
    // banked at all, which is the half a player would not otherwise discover
    // until the party screen came up empty.
    if (!pet.retireIsFree()) { sub1 = T(S_RETIRE_COST); sub2 = T(S_RETIRE_GONE); }
  } else {                // despedida
    q = T(S_FAR_Q); o1 = T(S_FAR_GO); o2 = T(S_FAR_STAY);
    c1 = UI_BAR_WARN; t1 = UI_INK; c2 = UI_ACCENT; t2 = UI_WHITE;
  }
  drawConfirmPanel(q, sub1, sub2, UI_BAR_BAD, o1, c1, t1, o2, c2, t2);
}

// boton-CTA rojo y grande para evolucionar (pulsa para llamar la atencion)
void drawEvolveButton() {
  uint32_t now = millis();
  int p = (int)(5 * sinf(now * 0.006f));  // late: -5..5
  int x = EVO_BTN_X - p, y = EVO_BTN_Y - p, w = EVO_BTN_W + 2 * p, h = EVO_BTN_H + 2 * p;
  gfx->fillRoundRect(x, y, w, h, 18, UI_BAR_BAD);
  gfx->drawRoundRect(x, y, w, h, 18, UI_WHITE);
  gfx->drawRoundRect(x + 2, y + 2, w - 4, h - 4, 16, UI_WHITE);
  gfx->setTextColor(UI_WHITE);
  gfx->setTextSize(3);
  const char *t = T(S_EVO_TAP);
  gfx->setCursor(CX - (int)strlen(t) * 9, y + h / 2 - 11);
  gfx->print(t);
}

// boton-CTA dorado de despedida: "<nombre> quiere decirte algo..."
void drawFarewellButton() {
  uint32_t now = millis();
  int p = (int)(4 * sinf(now * 0.005f));
  int x = FAR_BTN_X - p, y = FAR_BTN_Y - p, w = FAR_BTN_W + 2 * p, h = FAR_BTN_H + 2 * p;
  gfx->fillRoundRect(x, y, w, h, 16, UI_BAR_WARN);
  gfx->drawRoundRect(x, y, w, h, 16, UI_INK);
  char buf[52];
  const char *nm = pet.nick[0] ? pet.nick : DEX_TBL[pet.speciesId].name;
  snprintf(buf, sizeof(buf), T(S_FAREWELL_BTN), nm);
  gfx->setTextColor(UI_INK);
  gfx->setTextSize(2);
  gfx->setCursor(CX - (int)strlen(buf) * 6, y + h / 2 - 8);
  gfx->print(buf);
}

// boton-CTA sombrio de escapada por abandono: "<nombre> se siente abandonado..."
// (final triste: azul-gris oscuro, latido lento y apagado)
void drawRunawayButton() {
  uint32_t now = millis();
  int p = (int)(3 * sinf(now * 0.003f));
  int x = FAR_BTN_X - p, y = FAR_BTN_Y - p, w = FAR_BTN_W + 2 * p, h = FAR_BTN_H + 2 * p;
  gfx->fillRoundRect(x, y, w, h, 16, C565(0x3a, 0x44, 0x5a));
  gfx->drawRoundRect(x, y, w, h, 16, C565(0x70, 0x80, 0x98));
  char buf[52];
  const char *nm = pet.nick[0] ? pet.nick : DEX_TBL[pet.speciesId].name;
  snprintf(buf, sizeof(buf), T(S_RUNAWAY_BTN), nm);
  gfx->setTextColor(C565(0xc8, 0xd2, 0xe0));
  gfx->setTextSize(2);
  gfx->setCursor(CX - (int)strlen(buf) * 6, y + h / 2 - 8);
  gfx->print(buf);
}

// animacion epica de evolucion: halo radial + rayos giratorios + parpadeo del
// sprite acelerando + chispas que salen disparadas + fogonazo final
void drawEvolveFX(uint32_t now) {
  float t = pet.evolveT();          // 0..1
  int cx = CX, cy = PET_GROUND - 96;

  // halo radial que crece y pulsa
  int halo = 36 + (int)(t * 150) + (int)(8 * sinf(now * 0.02f));
  for (int k = 0; k < 4; k++) {
    int r = halo - k * 7;
    if (r > 0) gfx->drawCircle(cx, cy, r, UI_WHITE);
  }
  // rayos giratorios desde el centro del bicho
  float base = now * 0.004f;
  for (int i = 0; i < 12; i++) {
    float a = base + i * (float)(PI / 6);
    int len = 90 + (int)(70 * (0.5f + 0.5f * sinf(now * 0.012f + i)));
    gfx->drawLine(cx, cy, cx + (int)(cosf(a) * len), cy + (int)(sinf(a) * len), UI_WHITE);
  }
  // parpadeo entre la forma ANTERIOR y la NUEVA (siluetas), acelerando; al
  // final (t>0.9) se queda fija en la nueva para el fogonazo de revelado
  int period = 60 + (int)(220 * (1.0f - t));
  bool showOld = t < 0.9f && evoPmd.loaded && ((now / period) % 2) == 0;
  if (showOld) drawPmdActM(evoPmd, PMD_IDLE, cx, PET_GROUND, 0, true, true, 5);
  else drawPmdAct(PMD_IDLE, cx, PET_GROUND, 0, true, true, 5);
  // chispas que salen disparadas
  for (int i = 0; i < 10; i++) {
    float a = i * (float)(PI / 5) + t * 4.0f;
    int d = (int)((now / 14 + i * 33) % 200);
    int sx = cx + (int)(cosf(a) * d), sy = cy + (int)(sinf(a) * d);
    gfx->fillRect(sx - 2, sy - 2, 5, 5, (i & 1) ? C565(0xff, 0xe0, 0x70) : UI_WHITE);
  }
  // fogonazo final antes de revelar la forma nueva
  if (t > 0.9f) gfx->fillCircle(cx, cy, (int)(300 * (t - 0.9f) / 0.1f), UI_WHITE);
}

void drawPet() {
  if (pmd.loaded) {
    drawPetPMD();
    return;
  }
  if (mon.loaded) {
    drawPetSD();
    return;
  }
  int fi = flashIdxForDex(pet.speciesId);
  if (fi < 0) {
    // sin SD y sin sprite de flash: aviso claro de que faltan sprites
    gfx->setTextColor(inkColor());
    gfx->setTextSize(6);
    gfx->setCursor(CX - 18, PET_CY - 80);
    gfx->print("?");
    gfx->setTextSize(2);
    const char *l1 = T(S_NO_SPRITES);
    gfx->setCursor(CX - (int)strlen(l1) * 6, PET_CY - 4);
    gfx->print(l1);
    const char *l2 = T(S_LOAD_SPRITES);
    gfx->setCursor(CX - (int)strlen(l2) * 6, PET_CY + 20);
    gfx->print(l2);
    return;
  }
  const Species &sp = SPECIES[fi];
  int s = sp.scale;
  int x = CX - 16 * s;
  int y = PET_CY - 16 * s;

  // animacion de evolucion: alterna la silueta de la forma anterior y la nueva
  if (pet.evolving()) {
    bool flash = (millis() / 300) % 2;
    int16_t showDex = (flash && pet.prevSpeciesId >= 0) ? pet.prevSpeciesId : pet.speciesId;
    int sfi = flashIdxForDex(showDex);
    if (sfi >= 0) {
      const Species &show = SPECIES[sfi];
      drawMap(show.sprite, SPRITE_H, CX - 16 * show.scale, PET_CY - 16 * show.scale, show.scale, flash);
    }
    return;
  }

  PetMood m = pet.mood();
  if (m == MOOD_HAPPY && (millis() / 500) % 2) y -= 6;  // saltito

  drawMap(sp.sprite, SPRITE_H, x, y, s, false);

  // expresiones superpuestas usando las anclas de la especie
  bool blink = (millis() % 3500 < 300);
  if (m == MOOD_SLEEPING || blink) {
    overlayEye(sp, x, y, s, sp.eyeColL);
    overlayEye(sp, x, y, s, sp.eyeColR);
  }
  if (m == MOOD_EATING) overlayMouth(sp, x, y, s, true);
  else if (m == MOOD_SAD) overlayMouth(sp, x, y, s, false);

  if (pet.showHeart()) drawMap(SPR_HEART, 32, x + 20 * s, y - 2 * s, 2, false);
}

// ---------- escena de bano ----------

// Fork: the bubbles alone, for a wash from the bag (the item has already done
// its work, so nothing is pending when they clear).
void startBathFx() {
  if (pet.isEgg() || pet.sleeping || pet.ceremony || bathUntil) return;
  startBath();
  bathPending = false;
}

void startBath() {
  if (pet.isEgg() || pet.sleeping || pet.ceremony || bathUntil) return;
  bathUntil = deadlineIn(3000);
  bathPending = true;
  int cx = (int)beh.x;
  for (auto &b : bubbles) {
    b.x = cx - 70 + random(140);
    b.y = PET_GROUND - random(150);
    b.r = 8 + random(16);
    b.ph = random(64);
  }
}

void drawBath() {
  uint32_t now = millis();
  if (!deadlinePending(bathUntil)) {
    bathUntil = 0;
    if (bathPending) {
      bathPending = false;
      pet.clean();
      // pose de alegria al quedar limpio
      if (pmd.has(PMD_POSE)) {
        beh.mode = 2;
        beh.act = PMD_POSE;
        beh.t0 = now;
        beh.until = deadlineIn(pmdActTotalMs(pmd.acts[PMD_POSE]) * 2);
      }
    }
    return;
  }
  uint32_t left = deadlineLeft(bathUntil);
  if (left > 800) {
    // espuma: pompas meciendose y subiendo poco a poco
    float t = now / 220.0f;
    for (auto &b : bubbles) {
      int bx = b.x + (int)(sinf(t + b.ph) * 6);
      int by = b.y - (int)((3000 - left) / 90);
      gfx->fillCircle(bx, by, b.r, UI_WHITE);
      gfx->drawCircle(bx, by, b.r, 0x7E3D);
      gfx->fillCircle(bx - b.r / 3, by - b.r / 3, b.r / 4, UI_BG_DAY);
    }
  } else {
    // las pompas revientan: destellos
    for (int i = 0; i < 8; i++) {
      auto &b = bubbles[i];
      int sx = b.x + (i % 3) * 6 - 6, sy = b.y - 18;
      uint16_t col = (i % 2) ? UI_BAR_WARN : UI_WHITE;
      gfx->fillRect(sx - 6, sy - 1, 13, 3, col);
      gfx->fillRect(sx - 1, sy - 6, 3, 13, col);
    }
  }
}

// ---------- mascota PMD: comportamiento ----------

uint32_t pmdActTotalMs(const PmdAct &a) {
  uint32_t t = 0;
  for (uint8_t i = 0; i < a.frames; i++) t += a.ms[i];
  return t ? t : 100;
}

uint8_t pmdFrameAt(const PmdAct &a, uint32_t t, bool loop) {
  uint32_t total = pmdActTotalMs(a);
  if (!loop && t >= total) return a.frames - 1;
  t %= total;
  uint8_t i = 0;
  while (t >= a.ms[i]) {
    t -= a.ms[i];
    i = (i + 1) % a.frames;
  }
  return i;
}

// dibuja una accion anclada por la base (centro-x, suelo) y devuelve su escala
// dibuja una accion de un PmdMon concreto (m); drawPmdAct usa el global pmd
void drawPmdActZ(PmdMon &m, uint8_t actId, int cx, int groundY, uint32_t t, bool loop, bool sil,
                 uint8_t maxS, uint16_t zoom100, uint16_t maxPx) {
  const PmdAct &a = m.acts[actId];
  if (!a.frames) return;
  uint8_t sBase = m.acts[PMD_IDLE].h ? 170 / m.acts[PMD_IDLE].h : 5;
  if (sBase < 2) sBase = 2;
  if (sBase > maxS) sBase = maxS;
  uint16_t zPct = 0;
  {   // fork (2026-12-29): the size follows the species' real height, not its frame (pmdscale.h)
    const PmdAct &ia = m.acts[PMD_IDLE];
    PmdBody pb; pb.frameH = ia.h; pb.top = ia.top; pb.base = ia.base; pb.left = ia.left; pb.right = ia.right;
    if (zoom100 == 100) zPct = pmdZoomFor(m.dex, pb, maxS);   // (the standby clock and the scenery's wildlife pass their own zoom and keep it)
  }
  uint8_t s = sBase;
  uint32_t sc;
  if (zPct) {   // percent, not whole. Every action keeps the idle body's zoom (no size pop when it attacks); only a frame taller than the glass shrinks it
    uint32_t z = zPct;
    if (a.h * z > 25000) z = 25000 / a.h;
    if (z < pmdMinZoom(maxS)) z = pmdMinZoom(maxS);
    sc = z * zoom100 / 100;
  } else {
    while (s > 2 && a.h * s > 250) s--;  // acciones con frame grande (ataque)
    sc = (uint32_t)s * zoom100;
  }
  if (zoom100 > 100 && a.h * sc > (uint32_t)maxPx * 100) sc = (uint32_t)maxPx * 100 / a.h;
  uint8_t fi = pmdFrameAt(a, t, loop);
  const uint8_t *fr = a.data + (uint32_t)fi * a.w * a.h;
  int x0 = cx - (int)(a.w * sc / 200), y0 = groundY - (int)((a.base ? a.base : a.h) * sc / 100);
  for (int r = 0; r < a.h; r++) {
    const uint8_t *row = fr + r * a.w;
    int ya = y0 + (int)(r * sc / 100), yb = y0 + (int)((r + 1) * sc / 100);
    forRuns(a.w, [&](int c) { return indexedKey(row[c], sil); },
            [&](int c0, int len, int k) {
              int xa = x0 + (int)(c0 * sc / 100), xb = x0 + (int)((c0 + len) * sc / 100);
              uint16_t col = sil ? INK_K : m.pal[k];
              if (gPmdStone) col = stone565(col);
              gfx->fillRect(xa, ya, xb - xa, yb - ya, col);
            });
  }
}
void drawPmdActM(PmdMon &m, uint8_t actId, int cx, int groundY, uint32_t t, bool loop, bool sil, uint8_t maxS) {
  drawPmdActZ(m, actId, cx, groundY, t, loop, sil, maxS, 100, 0);
}
void drawPmdAct(uint8_t actId, int cx, int groundY, uint32_t t, bool loop, bool sil, uint8_t maxS) {
  drawPmdActM(pmd, actId, cx, groundY, t, loop, sil, maxS);
}

// elige el siguiente capricho del bicho cuando esta contento
void behNext() {
  uint32_t now = millis();
  beh.t0 = now;
  int r = random(100);
  if (r < 35 && (pmd.has(PMD_WALKL) || pmd.has(PMD_WALKR))) {
    beh.mode = 1;  // paseo
    beh.targetX = 150 + random(176);
    beh.until = deadlineIn(15000);
  } else if (r < 60) {
    // gesto aleatorio entre los disponibles
    // (Hop fuera: salta demasiado alto; Sit fuera: mira hacia atras)
    static const uint8_t flair[] = { PMD_POSE, PMD_NOD, PMD_BREATH };
    uint8_t pick[3], n = 0;
    for (uint8_t f : flair)
      if (pmd.has(f)) pick[n++] = f;
    if (n) {
      beh.mode = 2;
      beh.act = pick[random(n)];
      beh.until = deadlineIn(pmdActTotalMs(pmd.acts[beh.act]));
      return;
    }
    beh.mode = 0;
    beh.until = deadlineIn(2000 + random(3000));
  } else {
    beh.mode = 0;  // mirar al frente
    beh.until = deadlineIn(2000 + random(3000));
  }
}

void drawPetPMD() {
  uint32_t now = millis();

  if (pet.evolving()) {
    drawEvolveFX(now);
    return;
  }
  if (evoPmd.loaded) evoPmd.unload();  // termino la evolucion: libera la forma anterior

  PetMood m = pet.mood();
  uint8_t act;
  bool loop = true;
  if (m == MOOD_SLEEPING && pmd.has(PMD_SLEEP)) {
    act = PMD_SLEEP;
    beh.mode = 0;
  } else if (m == MOOD_EATING && pmd.has(PMD_EAT)) {
    act = PMD_EAT;
    beh.t0 = 0;
  } else if (m == MOOD_SAD && pmd.has(PMD_HURT)) {
    act = PMD_HURT;
  } else if (pet.musicOn) {
    // dancing to the jukebox: hops in place on the beat
    act = pmd.has(PMD_HOP) ? PMD_HOP : pmd.has(PMD_NOD) ? PMD_NOD : PMD_IDLE;
    int bob = (int)(fabsf(sinf(now * 3.14159f / JUKE_BEAT_MS)) * 10);
    drawPmdAct(act, (int)beh.x, PET_GROUND - bob, now, true, false, 5);
    drawMusicNotes(now);
    if (pet.showHeart()) drawMap(SPR_HEART, 32, (int)beh.x + 50, PET_GROUND - 190, 2, false);
    return;
  } else {
    // contento: el planificador decide (idle / paseo / gesto)
    if (!deadlinePending(beh.until)) behNext();
    if (beh.mode == 1) {
      float d = beh.targetX - beh.x;
      if (fabsf(d) < 4) {
        behNext();
        act = PMD_IDLE;
      } else {
        beh.x += (d > 0 ? 3.0f : -3.0f);
        act = (d > 0) ? PMD_WALKR : PMD_WALKL;
      }
    } else {
      act = (beh.mode == 2) ? beh.act : PMD_IDLE;
      loop = false;
    }
    if (!pmd.has(act)) act = PMD_IDLE;
  }

  drawPmdAct(act, (int)beh.x, PET_GROUND, now - beh.t0, loop || act == PMD_IDLE, false, 5);

  if (pet.showHeart()) drawMap(SPR_HEART, 32, (int)beh.x + 50, PET_GROUND - 190, 2, false);
}

static void drawQuaver(int x, int y, uint16_t col) {
  gfx->fillCircle(x, y, 5, col);
  gfx->fillRect(x + 3, y - 18, 3, 18, col);
  gfx->fillTriangle(x + 6, y - 18, x + 6, y - 9, x + 13, y - 11, col);
}
void drawMusicNotes(uint32_t now) {
  for (int k = 0; k < 3; k++) {
    float p = ((now + k * 600) % 1800) / 1800.0f;
    if (p > 0.9f) continue;
    int side = (k & 1) ? -1 : 1;
    int x = (int)beh.x + side * (46 + (int)(p * 24)) + (int)(sinf(p * 9.0f) * 5);
    int y = PET_GROUND - 115 - (int)(p * 75);
    drawQuaver(x, y, inkColor());
  }
}

// sprite animado desde la SD: zoom entero por pixel, frames a su ritmo
void drawPetSD() {
  int s = mon.scale;
  int w = mon.w * s, h = mon.h * s;
  int x = CX - w / 2;
  int y = PET_CY - h / 2;

  bool sil = false;
  if (pet.evolving()) {
    sil = (millis() / 300) % 2;
  } else if (pet.mood() == MOOD_HAPPY && (millis() / 500) % 2) {
    y -= 6;  // saltito
  }

  uint16_t fm = mon.frameMs ? mon.frameMs : 100;
  uint16_t fi = pet.sleeping ? 0 : (millis() / fm) % mon.frames;
  const uint8_t *fr = mon.data + (uint32_t)fi * mon.w * mon.h;
  for (int r = 0; r < mon.h; r++) {
    const uint8_t *row = fr + r * mon.w;
    forRuns(mon.w, [&](int c) { return indexedKey(row[c], sil); },
            [&](int c0, int len, int k) { gfx->fillRect(x + c0 * s, y + r * s, len * s, s, sil ? INK_K : mon.pal[k]); });
  }

  // emotes en vez de expresiones (los sprites importados no tienen anclas)
  if (pet.showHeart()) drawMap(SPR_HEART, 32, x + w - 30, y - 50, 2, false);
}

// ojo cerrado: borra el ojo 3x4 y dibuja el parpado
void overlayEye(const Species &sp, int x, int y, int s, int col) {
  gfx->fillRect(x + col * s, y + sp.eyeRow * s, 3 * s, 4 * s, sp.bodyColor);
  gfx->fillRect(x + col * s, y + (sp.eyeRow + 2) * s, 3 * s, s, INK_K);
}

// borra la sonrisa base y pinta boca abierta (comer) o ceno (triste)
void overlayMouth(const Species &sp, int x, int y, int s, bool open) {
  int mc = sp.mouthCol, mr = sp.mouthRow;
  gfx->fillRect(x + (mc - 3) * s, y + mr * s, 7 * s, 2 * s, sp.bodyColor);
  if (open) {
    gfx->fillRect(x + (mc - 2) * s, y + mr * s, 5 * s, 2 * s, INK_K);
  } else {
    gfx->fillRect(x + (mc - 2) * s, y + mr * s, 5 * s, s, INK_K);
    gfx->fillRect(x + (mc - 3) * s, y + (mr + 1) * s, s, s, INK_K);
    gfx->fillRect(x + (mc + 3) * s, y + (mr + 1) * s, s, s, INK_K);
  }
}

void drawPoops() {
  for (int i = 0; i < pet.poops; i++) {
    drawMap(SPR_POOP, 32, 36 + i * 46, 244, 2, false);
  }
}

// The four care stats, on the panel's RIM.
//
// They were 2x2 bars across y 318..361 -- four 100 px tracks laid over the
// widest part of the circle, which is the one place a round panel has room to
// spare, while the home row below them had to make do with 60 px icons. An arc
// lives where no rectangular layout can put anything at all.
//
// Colour still means SEVERITY, exactly as the bars did; the label says which
// stat it is. The gap at 12 o'clock is for the name, and the arcs stop short of
// +-102 degrees so the ends stay clear of the poop row on the left.
#define CARE_R 216        // the track's radius
#define CARE_W 12         // and its thickness
#define CARE_LBL_R 190    // labels hug the track rather than floating mid-field
static const int16_t CARE_ARC[4][2] = {
  { -108, -82 }, { -78, -52 }, { 52, 78 }, { 82, 108 },
};
// One hue each. Four arcs in the same colour are four arcs you have to read the
// labels of; and the severity colours they used to share were 1.64:1 against
// their own groove, so the filled part barely differed from the empty part.
static const uint16_t CARE_COL[4] = {
  UI_CARE_FOOD, UI_CARE_JOY, UI_CARE_ENE, UI_CARE_HYG,
};
#define CARE_LOW 25       // below this the LABEL carries the warning

int uiCareArcTop(int i) {
  if (i < 0 || i >= 4) return -1;
  int top = 466;
  for (int a = CARE_ARC[i][0]; a <= CARE_ARC[i][1]; a++) {
    float rad = ((float)a - 90.0f) * 0.01745329f;
    int y = CY + (int)(sinf(rad) * CARE_R) - CARE_W / 2;
    if (y < top) top = y;
  }
  return top;
}

int uiHeaderNameBottom() { return HEADER_NAME_Y + HEADER_NAME_H; }

static void drawCareArc(int i, const char *label, uint8_t val) {
  int a0 = CARE_ARC[i][0], a1 = CARE_ARC[i][1];
  uiArc(CX, CY, CARE_R, a0, a1, CARE_W, UI_TRACK);
  if (val) {
    int span = (a1 - a0) * (int)val / 100;
    int fa0 = (i < 2) ? a0 : (a1 - span);
    int fa1 = (i < 2) ? (a0 + span) : a1;
    uiArc(CX, CY, CARE_R, fa0, fa1, CARE_W, CARE_COL[i]);
  }
  float mid = ((float)(a0 + a1) / 2.0f - 90.0f) * 0.01745329f;
  int ly = CY + (int)(sinf(mid) * CARE_LBL_R);
  const int innerR = CARE_R - CARE_W / 2;
  int dy0 = abs((ly - 9) - CY), dy1 = abs((ly + 9) - CY);
  int maxDy = dy0 > dy1 ? dy0 : dy1;
  int dxIn = (maxDy < innerR) ? (int)sqrtf((float)(innerR * innerR - maxDy * maxDy)) : 0;
  const int gap = 12;
  uint16_t col = val < CARE_LOW ? UI_BAR_BAD : inkColor();
  if (i < 2) {
    uiDrawTextLeft(CX - dxIn + gap, ly - 9, 18, dxIn - gap - 8, UIT_SMALL, UIT_TINY, label, col);
  } else {
    uiDrawTextRight(CX + dxIn - gap, ly - 9, 18, dxIn - gap - 8, UIT_SMALL, UIT_TINY, label, col);
  }
}

void drawBars() {
  drawCareArc(0, T(S_BAR_FOOD), pet.fullness);
  drawCareArc(1, T(S_BAR_JOY), pet.joy);
  drawCareArc(2, T(S_BAR_ENE), pet.energy);
  drawCareArc(3, T(S_BAR_HYG), pet.hygiene);
}

// Fork: what care items have running, a row of small badges under the step
// pill: an Oran Berry (joy holds), a Lum Berry (hunger holds), a Soap (fresh),
// a Sweet Heart (the next training +25%), and a shield while the care streak
// is guarded. The Adventure page shows the lunch and the Sponge.
// Fork: the care items' lasting effects, as a row of badges under the status
// line. Each timed one has a ring that empties as its time runs out; tapping
// the row opens a card that says, in words, what each one does and for how
// long (they were only pictures before, and a shield alone said little).
#define BUFF_Y (STATUS_ROW_Y + STATUS_ROW_H / 2)   // beside the step pill (statusRowLayout)
#define BUFF_MAX 5
#define BUFF_PILL_H STATUS_ROW_H
#define BUFF_HIT_PAD 8     // the tap area reaches this far past the pill (>= 44 px tall)
static uint8_t careBuffList(CareBuff *out, bool withGuard = false) {
  uint8_t n = 0;
  if (pet.buffOran) out[n++] = { IT_ORANBERRY, false, S_BUFF_ORAN, pet.buffOran };
  if (pet.buffLum) out[n++] = { IT_LUMBERRY, false, S_BUFF_LUM, pet.buffLum };
  if (pet.buffSoap) out[n++] = { IT_SOAP, false, S_BUFF_SOAP, pet.buffSoap };
  if (pet.careFlags & CF_SWEET) out[n++] = { IT_SWEETHEART, false, S_BUFF_SWEET, 0 };
  // the streak guard is the player's, drawn by the streak (drawStreakBadge);
  // the card lists it last
  if (withGuard && (pet.careFlags & CF_GUARD)) out[n++] = { ITEM_NONE, true, S_BUFF_GUARD, 0 };
  return n;
}
static void drawBuffBadge(const CareBuff &b, int x, int y, uint16_t ink) {
  gfx->fillCircle(x, y, 13, UI_WHITE);
  gfx->drawCircle(x, y, 13, ink);
  if (b.shield) drawGuardShield(x, y - 8, UI_WHITE);
  else drawItemIcon(b.icon, x, y, 1);
}
uint64_t buffInfoUntil = 0;   // the card is open until then
uint8_t careBuffCount() { CareBuff row[BUFF_MAX]; return careBuffList(row); }
void drawCareBuffs() {
  CareBuff row[BUFF_MAX];
  const uint8_t n = careBuffList(row);
  if (!n) return;
  const uint16_t ink = inkColor();
  // the pill they sit in, like the step pill beside it: it reads as one button
  int px, pw;
  statusRowLayout(nullptr, &px, &pw);
  const int ph = BUFF_PILL_H;
  gfx->fillRoundRect(px, BUFF_Y - ph / 2, pw, ph, ph / 2, gNight ? C565(0x1c, 0x26, 0x44) : UI_WHITE);
  gfx->drawRoundRect(px, BUFF_Y - ph / 2, pw, ph, ph / 2, ink);
  int x = px + BUFF_PILL_PAD;
  for (uint8_t i = 0; i < n; i++, x += BUFF_GAP) {
    drawBuffBadge(row[i], x, BUFF_Y, ink);
    if (row[i].minLeft) {   // the time left, as a ring that runs down clockwise from the top
      const int deg = (int)row[i].minLeft * 360 / CARE_BUFF_MIN;
      for (int a = 0; a < deg; a += 4) {
        const float r = (a - 90) * 0.0174533f;   // inside the 32 px pill
        gfx->fillRect(x + (int)lroundf(14.5f * cosf(r)) - 1, BUFF_Y + (int)lroundf(14.5f * sinf(r)) - 1, 2, 2, UI_ACCENT);
      }
    }
  }
}
// True if (x, y) is on the badge row: 44 px tall, a half gap past each end.
bool careBuffsHit(int x, int y) {
  CareBuff row[BUFF_MAX];
  const uint8_t n = careBuffList(row);
  if (!n) return false;
  // the whole pill, and a margin round it
  int px, pw;
  statusRowLayout(nullptr, &px, &pw);
  const int vh = BUFF_PILL_H / 2 + BUFF_HIT_PAD;
  return y >= BUFF_Y - vh && y <= BUFF_Y + vh && x >= px - BUFF_HIT_PAD && x <= px + pw + BUFF_HIT_PAD;
}
// The card: one line per effect, its badge, what it does, and the time left.
void drawCareBuffInfo() {
  if (!deadlinePending(buffInfoUntil)) { buffInfoUntil = 0; return; }
  CareBuff row[BUFF_MAX];
  const uint8_t n = careBuffList(row, true);
  if (!n) { buffInfoUntil = 0; return; }
  const int rowH = 40, w = 340, h = 50 + n * rowH + 8;
  const int x0 = CX - w / 2, y0 = CY - h / 2;   // centred: it covers whatever is under it
  gfx->fillRoundRect(x0, y0, w, h, 14, UI_WHITE);
  gfx->drawRoundRect(x0, y0, w, h, 14, UI_INK);
  uiDrawTextCenter(CX, y0 + 8, 24, w - 30, UIT_SMALL, UIT_TINY, T(S_BUFF_TITLE), UI_INK);
  for (uint8_t i = 0; i < n; i++) {
    const int ry = y0 + 44 + i * rowH;
    drawBuffBadge(row[i], x0 + 30, ry + rowH / 2 - 2, UI_INK);
    char left[16];
    if (row[i].minLeft) snprintf(left, sizeof(left), T(S_BUFF_LEFT_FMT), (unsigned)row[i].minLeft);
    else snprintf(left, sizeof(left), "%s", T(S_BUFF_UNTIL_USED));
    uiDrawTextLeft(x0 + 54, ry + 2, 18, w - 70, UIT_TINY, UIT_MICRO, T(row[i].what), UI_INK);
    uiDrawTextLeft(x0 + 54, ry + 20, 14, w - 70, UIT_MICRO, UIT_MICRO, left, UI_INK_SOFT);
  }
}

void drawButtons() {
  // Soft pastel tile per icon (indexed by BTN_*), a darker ring of the same hue
  // and a drop shadow, so the row reads as raised buttons (from crenberries428/TamaPoke, MIT).
  const uint16_t tint[BTN_COUNT]   = { C565(255, 230, 224), C565(255, 244, 204),
                                       C565(220, 238, 255), C565(226, 232, 248) };
  const uint16_t accent[BTN_COUNT] = { C565(232, 110, 96), C565(232, 180, 60),
                                       C565(90, 160, 220), C565(110, 128, 190) };
  for (int i = 0; i < BTN_COUNT; i++) {
    bool off = uiButtonDisabled(i);   // durmiendo solo funciona LUZ
    int bx = buttons[i].cx - BTN_HALF, by = buttons[i].cy - BTN_HALF;
    int bs = 2 * BTN_HALF;
    if (!pet.sleeping) {
      gfx->fillRoundRect(bx + 1, by + 4, bs, bs, 16, gNight ? C565(8, 10, 20) : C565(150, 144, 128));
      gfx->fillRoundRect(bx, by, bs, bs, 16, tint[i]);
      gfx->fillRoundRect(bx + 4, by + 3, bs - 8, bs / 2 - 4, 12, UI_WHITE);   // gloss
      gfx->drawRoundRect(bx + 1, by + 1, bs - 2, bs - 2, 15, accent[i]);
    }
    gfx->drawRoundRect(bx, by, bs, bs, 16, inkColor());
    if (!off) drawMap(buttons[i].icon, 16, buttons[i].cx - 24, buttons[i].cy - 24, 3, false);
    // fork: a dot when the bag has care items for this button (hold it for them)
    if ((i == BTN_FOOD || i == BTN_BATH) && !pet.isEgg() && careBagHas(i == BTN_FOOD ? 1 : 2)) {
      gfx->fillCircle(bx + bs - 5, by + 5, 7, inkColor());
      gfx->fillCircle(bx + bs - 5, by + 5, 5, UI_ACCENT);
    }
  }
}

// The food, held in front of the creature and eaten in EAT_BITES bites. Each
// bite takes a round chunk out of the icon, the food jolts and a few crumbs
// fly; the last bite takes what is left. Progress comes from the pet's own
// eat timer, so the animation can never outlive or undershoot the eating mood.
// (From crenberries428/TamaPoke, MIT.)
#define EAT_BITES 4
void drawEatFood() {
  if (!pet.eating()) return;
  // Fork: the same pictures the feed menu shows (the bag's item icons, in the
  // menu's order), so what is picked is what gets eaten. 3 is the free candy,
  // drawn from its own 16 px sprite; 4 the bag's SWEET HEART.
  static const ItemKey FOODS[5] = { IT_SWEETAPPLE, IT_ORANBERRY, IT_LUMBERRY, IT_SWEETAPPLE, IT_SWEETHEART };
  const bool candy = eatItem == 3;
  const ItemIcon &ic = ITEM_ICONS[FOODS[eatItem < 5 ? eatItem : 0]];
  if (!candy && !ic.px) return;
  uint32_t el = EAT_ANIM_MS - pet.eatLeftMs();
  // bite k lands at BITE_AT[k] ms and the food jolts for 160 ms after it
  static const uint16_t BITE_AT[EAT_BITES] = { 350, 900, 1450, 2000 };
  // chunk taken by each bite: centre and radius, in pixels of the 32 px frame
  static const int8_t BITE_X[EAT_BITES] = { 26, 6, 24, 16 };
  static const int8_t BITE_Y[EAT_BITES] = { 10, 14, 24, 16 };
  static const uint8_t BITE_R[EAT_BITES] = { 10, 10, 12, 20 };
  uint8_t bites = 0;
  int jolt = 0;
  for (uint8_t k = 0; k < EAT_BITES; k++) {
    if (el >= BITE_AT[k]) {
      bites = k + 1;
      uint32_t since = el - BITE_AT[k];
      if (since < 160) jolt = (since < 80) ? 3 : 1;
    }
  }
  if (bites >= EAT_BITES) return;   // the last bite finished it
  int cx = pmd.loaded ? (int)beh.x : CX;
  // a 32 px frame at 2x: the same 64 px square the old 16 px food filled at 4x
  const int S = 2, x0 = cx - ITEM_ICON_FRAME / 2 * S, y0 = PET_GROUND - 88 + jolt;
  uint16_t crumb = ic.ncol ? ic.pal[ic.ncol / 2] : UI_WHITE;
  if (candy) {   // 16 px at 4x: each cell is a 2x2 block of the 32 px frame
    crumb = spriteColor(SPR_ICON_CANDY[8][8]);
    for (int y = 0; y < 16; y++)
      for (int x = 0; x < 16; x++) {
        const char ch = SPR_ICON_CANDY[y][x];
        if (ch == '.') continue;
        const int fx = x * 2 + 1, fy = y * 2 + 1;
        bool gone = false;
        for (uint8_t k = 0; k < bites && !gone; k++) {
          const int dx = fx - BITE_X[k], dy = fy - BITE_Y[k];
          gone = dx * dx + dy * dy <= BITE_R[k] * BITE_R[k];
        }
        if (!gone) gfx->fillRect(x0 + x * 2 * S, y0 + y * 2 * S, 2 * S, 2 * S, spriteColor(ch));
      }
  } else
  for (int y = 0; y < ic.h; y++)
    for (int x = 0; x < ic.w; x++) {
      const uint32_t at = (uint32_t)y * ic.w + x;
      const uint8_t c = (ic.px[at >> 1] >> ((at & 1) ? 0 : 4)) & 0x0F;
      if (!c || c > ic.ncol) continue;
      const int fx = ic.x + x, fy = ic.y + y;
      bool gone = false;
      for (uint8_t k = 0; k < bites && !gone; k++) {
        const int dx = fx - BITE_X[k], dy = fy - BITE_Y[k];
        gone = dx * dx + dy * dy <= BITE_R[k] * BITE_R[k];
      }
      if (!gone) gfx->fillRect(x0 + fx * S, y0 + fy * S, S, S, ic.pal[c - 1]);
      if (fx == 16 && fy == 16) crumb = ic.pal[c - 1];   // the colour at its heart
    }
  // crumbs: a short spray from the bite that just landed
  for (uint8_t k = 0; k < bites; k++) {
    uint32_t since = el - BITE_AT[k];
    if (since >= 380) continue;
    int bx = x0 + BITE_X[k] * S, by = y0 + BITE_Y[k] * S;
    for (int i = 0; i < 3; i++) {
      int dx = (i - 1) * (6 + (int)(since / 14)) + (BITE_X[k] > 16 ? 6 : -6);
      int dy = -4 + (int)(since * since / 3600) - i * 3;
      gfx->fillRect(bx + dx, by + dy, 3, 3, crumb);
    }
  }
}

const char *eggMsg() {
  switch (pet.eggCracks()) {
    case 0: return T(S_EGG_TOUCH);
    case 1: return T(S_EGG_MOVES);
    default: return T(S_EGG_ALMOST);
  }
}

const char *statusMsg() {
  gStatusItem = ITEM_NONE;
  if (pet.evolving()) return T(S_EVOLVING);
  if (bathUntil) return "Splish splash!";  // onomatopeya universal
  if (pet.sleeping) return "Zzz...";
  if (pet.eating()) return T(S_EATING);
  if (pet.tuneToast()) {
    static char tuneBuf[40];
    snprintf(tuneBuf, sizeof(tuneBuf), T(S_NEW_TUNE_FMT), tuneName(pet.tuneToastId));
    return tuneBuf;
  }
  if (gStepCounterEnabled && pet.stepToast()) {
    static char stepBuf[40];
    if (pet.stepToastItem != ITEM_NONE && deadlineLeft(pet.stepToastUntil) <= 3000) {
      snprintf(stepBuf, sizeof(stepBuf), T(S_FOUND_ITEM), itemEntry(pet.stepToastItem).name);
      gStatusItem = pet.stepToastItem;
    } else
      snprintf(stepBuf, sizeof(stepBuf), T(S_STEP_GOAL_FMT), pet.stepToastSteps);
    return stepBuf;
  }
  if (pet.advOnTrip()) {
    uint32_t an = advNow();
    if (pet.advReady(an)) return T(S_ADV_BACK);
    static char advBuf[40];
    uint32_t l = pet.advLeft(an);
    snprintf(advBuf, sizeof(advBuf), T(S_ADV_AWAY_FMT), (unsigned)(l / 60), (unsigned)(l % 60));
    return advBuf;
  }
  if (pet.showHeart()) return T(S_LIKES);
  if (pet.fullness < 25) return T(S_HUNGRY);
  if (pet.hygiene < 25) return T(S_NEEDS_BATH);
  if (pet.energy < 25) return T(S_EXHAUSTED);
  if (pet.joy < 25) return T(S_SAD);
  if (pet.weight > 60) return T(S_CHUBBY);
  if (pet.shiny && pet.realAgeMin < 15) return T(S_IS_SHINY);   // its first 15 real minutes
  return T(S_HAPPY);
}

// dibuja un mapa de n x n pixeles escalado; silhouette=true lo pinta en tinta
// An 8bpp indexed avatar, same shape as the badge art: 0xFF is transparent.
void drawAvatar(uint8_t which, int x, int y, int s) {
  const AvatarArt &a = AVATARS[which % AVATAR_COUNT];
  for (int r = 0; r < AVATAR_PX; r++) {
    const uint8_t *row = a.idx + r * AVATAR_PX;
    forRuns(AVATAR_PX, [&](int c) { return indexedKey(row[c], false); },
            [&](int c0, int len, int k) { gfx->fillRect(x + c0 * s, y + r * s, len * s, s, a.pal[k]); });
  }
}

void drawMap(const char *const *map, int n, int x, int y, int s, bool silhouette) {
  for (int r = 0; r < n; r++) {
    const char *row = map[r];
    forRuns(n, [&](int c) { return charKey(row[c], silhouette); },
            [&](int c0, int len, int k) { gfx->fillRect(x + c0 * s, y + r * s, len * s, s, silhouette ? INK_K : spriteColor((char)k)); });
  }
}
