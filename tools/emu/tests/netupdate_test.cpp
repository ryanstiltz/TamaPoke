// Over-the-air updates (fork): the manifest the board will believe, the version
// rule, and Settings > UPDATES driven by real taps through the real sketch.
//
// The radio, the signature check and the flash write are firmware-only
// (netupdate.cpp) and are proved on a board; what is proved here is everything
// that decides WHAT may be installed (the manifest parser and the version order:
// a bad or older file must be refused) and the screen a player uses to ask for it
// (the Wi-Fi keyboard reaches every ASCII character, the password is kept
// out of the screen's other states, every control is a 44 px target).
#include "Arduino.h"
#include "Arduino_GFX_Library.h"
#include "Preferences.h"
#include "pet.h"
#include "i18n.h"
#include "netupdate.h"
#include "netupdate_core.h"
#include "datemath.h"
#include <cstdio>
#include <cstdlib>
#include <string>
uint32_t g_seed = 5; FakeSerial Serial; FakeESP ESP; FakeWire Wire;
volatile int g_touchX = 0, g_touchY = 0; volatile bool g_touchDown = false;
void FakeESP::restart() { exit(0); }
int FakeSerial::available() { return 0; }
String FakeSerial::readStringUntil(char) { return String(""); }

void setup(); void loop(); void render();
void onTap(int16_t x, int16_t y);
void nuHostSet(NuState, NuError, uint32_t, uint32_t, const char *, uint32_t, bool);
void nuHostBattery(int pct);
extern Pet pet;
extern bool clockOpen, kbOpen;
extern uint8_t clockPage, kbTarget, kbPage, textLen;
extern char textBuf[64];
extern Arduino_Canvas *gfx;
void uiRowHeights(int *out, int max, int *n);
void nuHostScan(int shown);
extern bool updPick; extern uint8_t updPickPage; extern char wifiTmp[33];

void nuHostTime(uint32_t utc); void dateNetTick(); void openClock(); void clockDateTap(int16_t x, int16_t y);
int uiDateRowCenterY(int i); int uiDateStepX(int i, int dir); uint32_t rtcEpoch(); void rtcSetEpoch(uint32_t e);
extern int clockYear, clockMon, clockDay; extern bool gDateSynced, gTzSet; extern int16_t gTzMin;
static int bad = 0;
static void ck(bool ok, const char *w) { printf("%s  %s\n", ok ? "PASS" : "FAIL", w); if (!ok) bad++; }

static const char *SHA = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
static std::string manifest(const char *extra = "", const char *fw = "5.3.0", const char *bytes = "2455536") {
  std::string m = "TPUPDATE 1\nfw ";
  m += fw; m += "\nfw_bytes "; m += bytes;
  m += "\nfw_sha256 "; m += SHA;
  m += "\nfw_url TamaPoke-5.3.0.bin\nlayout 1\n"; m += extra;
  return m;
}
static bool parses(const std::string &m, NuManifest *out = nullptr) {
  NuManifest tmp;
  return nuParseManifest(m.data(), m.size(), out ? out : &tmp);
}

// ---- the keyboard's geometry, as the sketch draws it (TamaPoke.ino TK_*)
static const int TK_X = 233 - 7 * 29, TK_PITCH = 58, TK_Y = 150, TK_ROW = 52;
static const int TK_BOT_X[4] = {88, 148, 252, 312}, TK_BOT_W[4] = {54, 98, 54, 66};
static void tapKey(int index) { onTap(TK_X + (index % 7) * TK_PITCH + 26, TK_Y + (index / 7) * TK_ROW + 23); }
static void tapBottom(int k) { onTap(TK_BOT_X[k] + TK_BOT_W[k] / 2, TK_Y + 4 * TK_ROW + 23); }
static void tapMode() { tapBottom(0); }
static void tapSpace() { tapBottom(1); }
static void tapDel() { tapBottom(2); }
static void tapOk() { tapBottom(3); }
static const char *PAGES[4] = {
  "abcdefghijklmnopqrstuvwxyz", "ABCDEFGHIJKLMNOPQRSTUVWXYZ",
  "0123456789!@#$%^&*()-_=+.,?", "[]{}\\|;:'\"<>/`~"};
// types one character: finds its page, goes there with the mode key, taps it
static void typeChar(char c) {
  if (c == ' ') { tapSpace(); return; }
  for (int tries = 0; tries < 5; tries++) {
    const char *p = strchr(PAGES[kbPage], c);
    if (p && c) { tapKey((int)(p - PAGES[kbPage])); return; }
    tapMode();
  }
}
static void typeText(const char *s) { for (; *s; s++) typeChar(*s); }

// the Settings > UPDATES geometry (TamaPoke.ino UPD_*)
static const int Y_WIFI = 92, Y_CHECK = 146, Y_ACT = 312;
static void tapRow(int y) { onTap(233, y + 22); }
// the network list: four rows from the Wi-Fi row's place, and a bar under them (< TYPE A NAME >)
static void tapNet(int i) { tapRow(Y_WIFI + i * 54); }
static void tapPickPrev() { onTap(233 - 150, 308 + 22); }
static void tapPickNext() { onTap(233 + 150, 308 + 22); }
static void tapPickType() { onTap(233, 308 + 22); }
// the Wi-Fi row, then "type a name": the old keyboard, for a hidden network
static void openNameKeyboard() { tapRow(Y_WIFI); tapPickType(); }

int main() {
  // ---------------------------------------------------------------- the manifest
  NuManifest m;
  ck(parses(manifest(), &m) && !strcmp(m.fw, "5.3.0") && m.fwBytes == 2455536 && m.layout == 1 &&
         !strcmp(m.fwUrl, "TamaPoke-5.3.0.bin") && m.fwSha[0] == 0x01 && m.fwSha[31] == 0xef,
     "a well-formed manifest reads back whole");
  ck(parses(manifest("future_key some value\npack 101 x.pak 8701 381514ea\n")), "lines a later release adds are ignored");
  {   // furniture packs: "pack <file> <bytes> <sha256>"
    const std::string p1 = std::string("pack decor-burrow.bin 31054 ") + SHA + "\n";
    NuManifest pm;
    ck(parses(manifest(p1.c_str()), &pm) && pm.nPacks == 1 && !strcmp(pm.packs[0].file, "decor-burrow.bin") &&
           pm.packs[0].bytes == 31054 && pm.packs[0].sha[0] == 0x01 && pm.packs[0].sha[31] == 0xef,
       "a pack line reads back whole");
    const std::string two = p1 + "pack furniture.bin 83056 " + SHA + "\n";
    ck(parses(manifest(two.c_str()), &pm) && pm.nPacks == 2 && !strcmp(pm.packs[1].file, "furniture.bin"), "any number of them");
    const char *bad[] = {"pack ../evil.bin 100 ", "pack /etc/passwd.bin 100 ", "pack Decor.bin 100 ", "pack a b.bin 100 ", "pack decor.exe 100 ",
                         "pack .hidden.bin 100 ", "pack x..y.bin 100 ", "pack decor-x.bin 0 ", "pack decor-x.bin 99999999 ", "pack decor-x.bin 12x ",
                         "pack decor-x.bin "};
    bool skipped = true;
    for (const char *b : bad) {
      const std::string line = std::string(b) + SHA + "\n";
      skipped = skipped && parses(manifest(line.c_str()), &pm) && pm.nPacks == 0;   // the firmware beside it is still read
    }
    ck(skipped, "a pack line that does not read right (a path, another type, a bad size or hash) is skipped, never trusted, and never blocks the firmware");
    ck(parses(manifest("pack decor-x.bin 100 0123\n"), &pm) && pm.nPacks == 0, "a short hash is skipped");
    std::string many;
    for (int i = 0; i < 12; i++) many += std::string("pack decor-p") + std::to_string(i) + ".bin 100 " + SHA + "\n";
    ck(parses(manifest(many.c_str()), &pm) && pm.nPacks == NU_PACKS_MAX, "no more than NU_PACKS_MAX are kept");
  }
  {
    std::string crlf = manifest();
    std::string out;
    for (char c : crlf) { if (c == '\n') out += "\r\n"; else out += c; }
    ck(parses(out), "CRLF line ends read the same");
  }
  ck(!parses("TPUPDATE 2\nfw 5.3.0\n"), "another format number is refused, not guessed at");
  ck(!parses(manifest().substr(11)), "a file that does not begin with the header is refused");
  {
    // each required line, taken out in turn
    const char *keys[] = {"fw ", "fw_bytes ", "fw_sha256 ", "fw_url ", "layout "};
    bool all = true;
    for (const char *k : keys) {
      std::string src = manifest(), out;
      size_t at = 0;
      while (at < src.size()) {
        size_t nl = src.find('\n', at);
        if (nl == std::string::npos) nl = src.size();
        std::string line = src.substr(at, nl - at);
        if (line.rfind(k, 0) != 0) out += line + "\n";
        at = nl + 1;
      }
      if (parses(out)) { printf("      accepted without %s\n", k); all = false; }
    }
    ck(all, "any missing required line refuses the whole manifest");
  }
  ck(!parses(manifest("", "5.3.0", "100000")) && !parses(manifest("", "5.3.0", "9999999")),
     "a size outside one app slot is refused");
  ck(!parses(manifest("", "5.3.0", "12abc")), "a size that is not a number is refused");
  {
    std::string badHex = manifest();
    badHex.replace(badHex.find(SHA), 1, "g");
    ck(!parses(badHex), "a hash with a non-hex digit is refused");
    std::string shortHex = manifest();
    shortHex.replace(shortHex.find(SHA), 64, "abcd");
    ck(!parses(shortHex), "a hash of the wrong length is refused");
  }
  ck(!parses(manifest("", "5.3.x")) && !parses(manifest("", "5..3")) && !parses(manifest("", ".5")) &&
         !parses(manifest("", "5.3.")) && !parses(manifest("", "")),
     "versions that are not digits and single dots are refused");
  {
    std::string withByte = manifest();
    withByte += "note caf\xC3\xA9\n";
    ck(!parses(withByte), "a byte outside printable ASCII anywhere refuses it");
    std::string longLine = manifest() + "x " + std::string(400, 'a') + "\n";
    ck(!parses(longLine), "a line far longer than any of ours is refused");
  }

  // ---------------------------------------------------------------- the version order
  ck(nuVersionCmp("5.10.0", "5.9.9") > 0, "5.10.0 is newer than 5.9.9 (numbers, not text)");
  ck(nuVersionCmp("5.2.0", "5.2") == 0 && nuVersionCmp("5.2.0", "5.2.0.0") == 0, "a missing field is zero");
  ck(nuVersionCmp("5.2.0", "5.2.1") < 0 && nuVersionCmp("6.0.0", "5.99.99") > 0, "and the order holds across fields");
  ck(nuVersionCmp("5.3.0", "5.3.0") == 0, "the same version is not an update");

  // ---------------------------------------------------------------- the address
  {
    char u[300];
    ck(nuJoinUrl("https://h/x/", "TamaPoke-5.3.0.bin", u, sizeof(u)) && !strcmp(u, "https://h/x/TamaPoke-5.3.0.bin"),
       "a bare file name is taken beside the manifest");
    ck(nuJoinUrl("https://h/x/", "https://cdn/y.bin", u, sizeof(u)) && !strcmp(u, "https://cdn/y.bin"),
       "a full address is kept");
    ck(!nuJoinUrl("https://h/x/", "TamaPoke.bin", u, 10), "an address that will not fit is refused, not cut");
  }
  {
    uint8_t out[4];
    ck(nuHexDecode("00ff10Ab", 4, out) && out[0] == 0 && out[1] == 0xff && out[2] == 0x10 && out[3] == 0xab, "hex decodes, either case");
    ck(!nuHexDecode("00ff10A", 4, out) && !nuHexDecode("00ff10Az", 4, out), "odd length and stray characters are refused");
  }

  // ---------------------------------------------------------------- the screen
  setup();
  if (pet.awaitingStarter()) pet.chooseStarter(4);
  if (pet.isEgg()) pet.dbgHatchAs(4, false);

  clockOpen = true; clockPage = 5;
  render();
  ck(!nuHaveCreds() && nuStatus().state == NU_IDLE, "the page opens with no Wi-Fi set and nothing running");
  {
    int h[16], n = 0;
    uiRowHeights(h, 16, &n);
    bool ok = n > 0;
    for (int i = 0; i < n; i++) if (h[i] < 44) ok = false;
    ck(ok, "the existing rows stay at 44 px or more");
  }

  // CHECK with no Wi-Fi sends the player to type one
  tapRow(Y_CHECK);
  ck(updPick && !kbOpen, "CHECK with no Wi-Fi set opens the list of networks");
  tapPickType();
  ck(!updPick && kbOpen && kbTarget == 2 && textLen == 0, "TYPE A NAME opens the name keyboard (empty), for a hidden network");
  tapOk();
  ck(!kbOpen && !nuHaveCreds(), "an empty name with OK backs out and saves nothing");

  // the name and password, typed on the real keys
  openNameKeyboard();
  ck(kbOpen && kbTarget == 2, "the Wi-Fi row, then TYPE A NAME, reaches the same keyboard");
  typeText("My Home-5G");
  ck(!strcmp(textBuf, "My Home-5G") && textLen == 10, "upper, lower, space, symbols and digits all reach the name");
  tapDel(); tapDel();
  ck(!strcmp(textBuf, "My Home-"), "<- removes the last character");
  typeText("2G");
  tapOk();
  ck(kbOpen && kbTarget == 3 && textLen == 0, "OK on the name moves on to the password (empty)");
  const char *pw = "p@ss w0rd!#$%^&*()_+=-[]{}\\|;:'\"<>,./?`~";
  typeText(pw);
  ck(!strcmp(textBuf, pw), "every symbol the keyboard offers types, including backslash and quotes");
  tapOk();
  char ssid[33];
  nuSsid(ssid, sizeof(ssid));
  ck(!kbOpen && nuHaveCreds() && !strcmp(ssid, "My Home-2G"), "OK on the password saves the pair and closes");
  ck(textBuf[0] == 0 && textLen == 0, "the password does not stay in the text buffer");

  // limits: 32 for a name, 63 for a password
  openNameKeyboard();
  for (int i = 0; i < 40; i++) tapKey(0);
  ck(textLen == 32, "a name stops at 32 characters");
  tapOk();
  for (int i = 0; i < 70; i++) tapKey(1);
  ck(textLen == 63, "a password stops at 63 characters");
  tapOk();
  ck(!kbOpen && nuHaveCreds(), "and both save");

  // a dead key does nothing
  openNameKeyboard();
  tapOk();   // (the name set before is offered again) -> password stage
  ck(kbTarget == 3, "the name was offered back for editing (the one set before)");
  tapKey(26);   // blank on the letter page
  ck(textLen == 0, "a blank key adds nothing");
  tapOk();
  ck(!kbOpen, "an open network (empty password) is allowed");

  // ---------------------------------------------------------------- the networks in range
  nuClearCreds();
  nuHostScan(NU_SCAN_RUNNING);
  tapRow(Y_WIFI);
  render();
  ck(updPick && nuScanCount() == NU_SCAN_RUNNING, "the Wi-Fi row starts a scan");
  tapNet(0);
  ck(updPick && !kbOpen, "while it runs a tap on the list does nothing");
  nuHostScan(0);
  render();
  ck(nuScanCount() == 0, "a scan that finds nothing says so, and TYPE A NAME is still there");
  tapPickType();
  ck(kbOpen && kbTarget == 2, "(and reaches the keyboard)");
  tapOk();
  nuHostScan(6);
  tapRow(Y_WIFI);
  render();
  ck(nuScanCount() == 6 && updPickPage == 0, "six networks are found");
  tapPickPrev();
  ck(updPickPage == 0, "< does nothing on the first page");
  tapPickNext();
  ck(updPickPage == 1, "> shows the next four");
  tapNet(2);
  ck(updPick && !kbOpen, "a row past the end of the last page is not there to tap");
  tapPickNext();
  ck(updPickPage == 1, "and > stops on the last page");
  tapPickPrev();
  ck(updPickPage == 0, "< goes back");
  tapNet(0);
  ck(!updPick && kbOpen && kbTarget == 3 && !strcmp(wifiTmp, "HomeNet") && textLen == 0,
     "a network with a password goes straight to the password (its name already chosen)");
  typeText("secret 1");
  tapOk();
  nuSsid(ssid, sizeof(ssid));
  ck(!kbOpen && !strcmp(ssid, "HomeNet"), "and the name saved is the one tapped, with nothing typed");
  tapRow(Y_WIFI);
  tapNet(2);
  nuSsid(ssid, sizeof(ssid));
  ck(!updPick && !kbOpen && !strcmp(ssid, "CoffeeShop Guest"), "an open network is saved at once: no password asked");
  tapRow(Y_WIFI);
  tapPickNext();
  tapNet(1);
  ck(kbOpen && kbTarget == 3 && !strcmp(wifiTmp, "AndroidAP"), "the second page's rows are the fifth and sixth networks");
  tapOk();

  // ---------------------------------------------------------------- the states
  setenv("TP_NET_NEWER", "", 1);
  tapRow(Y_CHECK);
  ck(nuStatus().state == NU_UP_TO_DATE, "CHECK with nothing newer says so");
  setenv("TP_NET_NEWER", "5.9.0", 1);
  tapRow(Y_CHECK);
  ck(nuStatus().state == NU_AVAILABLE && !strcmp(nuStatus().version, "5.9.0"), "CHECK with a newer build says which");
  render();
  tapRow(Y_ACT);
  ck(nuStatus().state == NU_DONE, "INSTALL installs it");
  render();
  {
    // every state renders and flushes
    struct { NuState s; NuError e; bool busy; } all[] = {
      {NU_IDLE, NUE_NONE, false}, {NU_CONNECTING, NUE_NONE, true}, {NU_CHECKING, NUE_NONE, true},
      {NU_UP_TO_DATE, NUE_NONE, false}, {NU_AVAILABLE, NUE_NONE, false}, {NU_DOWNLOADING, NUE_NONE, true},
      {NU_VERIFYING, NUE_NONE, true}, {NU_DONE, NUE_NONE, false}, {NU_PACKS_AVAILABLE, NUE_NONE, false}, {NU_PACKS_DONE, NUE_NONE, false},
      {NU_ERROR, NUE_NO_CREDS, false}, {NU_ERROR, NUE_NO_SSID, false}, {NU_ERROR, NUE_BAD_PASS, false},
      {NU_ERROR, NUE_NO_NET, false}, {NU_ERROR, NUE_SERVER, false}, {NU_ERROR, NUE_BAD_SIG, false},
      {NU_ERROR, NUE_BAD_FORMAT, false}, {NU_ERROR, NUE_BAD_HASH, false}, {NU_ERROR, NUE_WRITE, false},
      {NU_ERROR, NUE_BATTERY, false}, {NU_ERROR, NUE_LAYOUT, false}, {NU_ERROR, NUE_BUSY, false},
      {NU_ERROR, NUE_TIMEOUT, false}};
    for (auto &a : all) {
      for (int l = 0; l < LANG_COUNT; l++) {
        setLang((Lang)l);
        nuHostSet(a.s, a.e, 1000, 2455536, "5.9.0", 2455536, a.busy);
        render();
      }
    }
    setLang(LANG_EN);
    ck(true, "every state renders in all seven languages");
  }

  // ---------------------------------------------------------------- furniture packs over the air (fork)
  nuHostSet(NU_PACKS_AVAILABLE, NUE_NONE, 0, 0, "", 0, false);
  render();
  tapRow(Y_ACT);
  ck(nuStatus().state == NU_PACKS_DONE, "UPDATE FURNITURE, with packs out of date, fetches them");

  // ---------------------------------------------------------------- the buttons depend on the state
  nuHostSet(NU_DOWNLOADING, NUE_NONE, 500000, 2455536, "5.9.0", 2455536, true);
  tapRow(Y_CHECK);
  ck(nuStatus().state == NU_IDLE, "CANCEL while it runs stops it");
  nuHostSet(NU_AVAILABLE, NUE_NONE, 0, 0, "5.9.0", 2455536, false);
  openNameKeyboard();
  ck(kbOpen, "the Wi-Fi can be changed while an update waits");
  tapOk(); tapOk();
  ck(!kbOpen, "(and saved again)");
  nuHostSet(NU_IDLE, NUE_NONE, 0, 0, "", 0, false);
  render();
  tapRow(Y_ACT);
  ck(!nuHaveCreds(), "FORGET WI-FI clears the name");


  // ---------------------------------------------------------------- the date, and the internet clock
  {
    // the server's Date header
    ck(nuParseHttpDate("Tue, 29 Dec 2026 20:08:21 GMT") == 1798574901UL, "a Date header is read to the second (29 Dec 2026 20:08:21 UTC)");
    ck(nuParseHttpDate("Sun, 01 Feb 2026 00:00:00 GMT") == 1769904000UL && nuParseHttpDate("Thu, 31 Dec 2026 23:59:59 GMT") == 1798761599UL, "the ends of months and of the year");
    ck(nuParseHttpDate("Mon, 29 Feb 2027 10:00:00 GMT") == 0 && nuParseHttpDate("Sat, 29 Feb 2028 10:00:00 GMT") != 0, "29 February exists only in a leap year");
    ck(!nuParseHttpDate("") && !nuParseHttpDate(nullptr) && !nuParseHttpDate("Tue, 29 Dec 2026 20:08:21 PST") && !nuParseHttpDate("29 Dec 2026 20:08:21 GMT") &&
       !nuParseHttpDate("Tue, 29 Dex 2026 20:08:21 GMT") && !nuParseHttpDate("Tue, 29 Dec 2026 25:08:21 GMT") && !nuParseHttpDate("Tue, 32 Dec 2026 20:08:21 GMT") &&
       !nuParseHttpDate("Tue, 29 Dec 1999 20:08:21 GMT") && !nuParseHttpDate("Tue, 29 Dec 26 20:08:21 GMT"), "anything that does not read exactly right is not a time");
    // the calendar
    bool cal = true;
    for (int32_t day = 20000; day < 24000; day += 7) { int32_t y; uint32_t m, d; dmCivilFromDays(day, &y, &m, &d); if (dmDaysFromCivil(y, m, d) != day || d > dmMonthDays(y, m)) cal = false; }
    ck(cal && dmDaysFromCivil(1970, 1, 1) == 0 && dmEpoch(2026, 1, 1, 0) == CLOCK_EPOCH_FLOOR, "days and dates convert both ways, and 1 January 2026 is the clock's floor");
    ck(dmEpoch(2027, 2, 31, 0) == dmEpoch(2027, 2, 28, 0), "a day past the end of a month is clamped");

    // Settings > DATE, by taps
    rtcSetEpoch(1768240502UL);             // Mon 12 Jan 2026 17:55:02 UTC: what a blank board shows
    pet.setClock(1768240502UL);
    nuHostSet(NU_IDLE, NUE_NONE, 0, 0, "", 0, false);
    clockOpen = false; openClock(); clockPage = 6; render();
    ck(clockYear == 2026 && clockMon == 1 && clockDay == 12, "the page opens on the date the board has");
    {
      bool ok = true;
      for (int i = 0; i < 6; i++) { const int y0 = uiDateRowCenterY(i) - 22; if (y0 < 54 || y0 + 44 > 372) ok = false; if (i && uiDateRowCenterY(i) - uiDateRowCenterY(i - 1) < 46) ok = false; }
      ck(ok, "its six rows are 44 px targets, clear of the title and of the footer");
    }
    clockDateTap(uiDateStepX(0, 1), uiDateRowCenterY(0)); clockDateTap(uiDateStepX(0, 1), uiDateRowCenterY(0));
    ck(clockDay == 14, "DAY + steps the day");
    for (int i = 0; i < 20; i++) clockDateTap(uiDateStepX(0, 1), uiDateRowCenterY(0));
    ck(clockDay == 3, "the day wraps at the end of the month");
    clockDateTap(uiDateStepX(1, 1), uiDateRowCenterY(1));
    ck(clockMon == 2, "MONTH + steps the month");
    clockDay = 31; clockMon = 1; clockDateTap(uiDateStepX(1, 1), uiDateRowCenterY(1));
    ck(clockMon == 2 && clockDay == 28, "and the day is pulled back into the new month (31 Jan -> 28 Feb)");
    clockDateTap(uiDateStepX(2, -1), uiDateRowCenterY(2));
    ck(clockYear == 2026, "YEAR - stops at 2026 (the clock's earliest year)");
    clockDateTap(uiDateStepX(2, 1), uiDateRowCenterY(2));
    ck(clockYear == 2027, "YEAR + steps the year");
    clockYear = 2026; clockMon = 12; clockDay = 29;
    const uint32_t before = pet.lastSeenEpoch;
    clockDateTap(233, uiDateRowCenterY(3));    // SET DATE
    ck(!clockOpen && pet.lastSeenEpoch / 86400 == dmEpoch(2026, 12, 29, 0) / 86400, "SET DATE puts the clock on that day");
    ck(pet.lastSeenEpoch % 86400 >= before % 86400 && pet.lastSeenEpoch % 86400 < before % 86400 + 5 && rtcEpoch() / 86400 == pet.lastSeenEpoch / 86400,
       "the hour and the minute stay, and the clock chip is set too");

    // the internet clock
    rtcSetEpoch(dmEpoch(2026, 1, 12, 9 * 3600 + 55 * 60)); pet.setClock(rtcEpoch());   // a board showing 09:55 on the wrong day
    clockOpen = false; openClock(); clockPage = 6; render();
    clockDateTap(233, uiDateRowCenterY(5));
    ck(clockPage == 5 && updPick, "SYNC with no Wi-Fi set sends the player to pick one");
    updPick = false; nuScanEnd(); clockPage = 6;
    nuSetCreds("HomeNet", "pw");
    gTzSet = false; gTzMin = 0;
    nuHostTime(0);
    clockDateTap(233, uiDateRowCenterY(5));
    ck(nuStatus().state == NU_ERROR, "a server that gave no time is an error, and nothing moves");
    nuReset();
    const uint32_t utc = nuParseHttpDate("Tue, 29 Dec 2026 17:56:30 GMT");   // 09:56:30 on the Pacific coast
    nuHostTime(utc);
    clockDateTap(233, uiDateRowCenterY(5));
    ck(nuStatus().state == NU_TIME_DONE, "SYNC asks the radio for the time");
    dateNetTick();
    ck(gTzSet && gTzMin == -480, "the first sync guesses the zone from the hour the board showed (UTC-08:00)");
    ck(rtcEpoch() == dmEpoch(2026, 12, 29, 9 * 3600 + 56 * 60 + 30) && pet.lastSeenEpoch == rtcEpoch(), "and sets the clock to the server's time in that zone");
    ck(gDateSynced && clockYear == 2026 && clockMon == 12 && clockDay == 29 && nuStatus().state == NU_IDLE, "the page shows it, and the radio's answer is spent");
    // a zone step re-applies the same server time
    clockDateTap(uiDateStepX(4, 1), uiDateRowCenterY(4));
    ck(gTzMin == -450 && rtcEpoch() == dmEpoch(2026, 12, 29, 10 * 3600 + 26 * 60 + 30), "a step of the zone (daylight saving: +1 h by two steps) moves the clock with it");
    clockDateTap(uiDateStepX(4, 1), uiDateRowCenterY(4));
    ck(gTzMin == -420 && rtcEpoch() == dmEpoch(2026, 12, 29, 10 * 3600 + 56 * 60 + 30), "...two half-hour steps make the hour");
    for (int i = 0; i < 60; i++) clockDateTap(uiDateStepX(4, 1), uiDateRowCenterY(4));
    ck(gTzMin == 840, "the zone stops at UTC+14:00");
    for (int i = 0; i < 80; i++) clockDateTap(uiDateStepX(4, -1), uiDateRowCenterY(4));
    ck(gTzMin == -720, "and at UTC-12:00");
    // a time seen in passing (an update check)
    gTzMin = -480; gTzSet = true; rtcSetEpoch(dmEpoch(2026, 12, 29, 9 * 3600 + 30 * 60)); pet.setClock(rtcEpoch());
    nuHostSet(NU_UP_TO_DATE, NUE_NONE, 0, 0, "", 0, false);
    nuHostTime(utc); dateNetTick();
    ck(rtcEpoch() == dmEpoch(2026, 12, 29, 9 * 3600 + 56 * 60 + 30), "a clock 26 minutes slow is corrected by an update check");
    nuHostSet(NU_UP_TO_DATE, NUE_NONE, 0, 0, "", 0, false);
    rtcSetEpoch(dmEpoch(2026, 12, 29, 9 * 3600 + 56 * 60 + 30 + 20)); pet.setClock(rtcEpoch());
    const uint32_t keep = rtcEpoch();
    nuHostTime(utc); dateNetTick();
    ck(rtcEpoch() == keep, "but not one that is only seconds out (no churn)");
    gTzSet = false;
    rtcSetEpoch(dmEpoch(2026, 1, 12, 9 * 3600)); pet.setClock(rtcEpoch());
    const uint32_t wrong = rtcEpoch();
    nuHostTime(utc); dateNetTick();
    ck(rtcEpoch() == wrong && !gTzSet, "with no zone chosen, an update check alone never moves the clock");
  }

  printf("%s\n", bad ? "FAILED" : "netupdate_test: all passed");
  return bad ? 1 : 0;
}
