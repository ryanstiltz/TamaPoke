// Host versions of the three hardware modules. The sprite loader is the real
// TPK2/TPTH parser, just reading from a directory instead of the SD card.
#include "Arduino.h"
#include "sdmon.h"
#include "rtcbat.h"
#include "audio.h"
#include "linknow.h"
#include "meetnow.h"
#include "netupdate.h"
#include "../../adpcm.h"
#include <cstdio>
#include <string>

// Baked in by build.sh from the repo location; --sprites <dir> overrides it.
#ifndef SPRITE_DIR
#define SPRITE_DIR "../sdcard/mons"
#endif
static std::string g_spriteDir = SPRITE_DIR;
void emuSetSpriteDir(const char *d) { g_spriteDir = d; }

bool sdReady = true;
bool sdDirty = false;
// The firmware rescans region art when a pack lands over PUT. There is no card
// here and no PUT path, so the flag never sets and the scan is a no-op -- but both
// symbols are referenced from loop(), so they have to exist to link.
bool sdArtDirty = false;
void sdScanRegionArt(bool) {}
// Nothing sets it here, as there is no PUT; transfer_test sets it by hand.
bool sdThumbsDirty = false;
bool sdRoomArtDirty = false;   // fork: no PUT here either
// No PUT path here either; transfer_test sets sdTransferAt to stand in for one.
uint32_t sdTransferAt = 0;
uint16_t sdTransferFiles = 0;
SdThumbs thumbs;

static uint8_t *slurp(const std::string &path, uint32_t *size) {
  FILE *f = fopen(path.c_str(), "rb");
  if (!f) return nullptr;
  fseek(f, 0, SEEK_END);
  long n = ftell(f);
  fseek(f, 0, SEEK_SET);
  if (n <= 0) { fclose(f); return nullptr; }
  uint8_t *b = (uint8_t *)malloc(n);
  if (!b || fread(b, 1, n, f) != (size_t)n) { free(b); fclose(f); return nullptr; }
  fclose(f);
  *size = (uint32_t)n;
  return b;
}

// Two bugs lived in the first four lines of this, and both were INVISIBLE:
//
// 1. The path went into `char p[64]`. g_spriteDir is an ABSOLUTE path baked in at
//    compile time, so on a normal checkout the result is ~69 characters --
//    snprintf truncated it, fopen failed, and every sprite silently did not load.
//    The only symptom was creatures drawn as bare dex numbers, which looks
//    exactly like "no sprites installed". It is a std::string now, the same as
//    SdThumbs::load() below, so there is no length to get wrong.
//
// 2. `dexNum > 999` -- a literal that did not grow with the dex. DEX_COUNT is
//    1025, so the last 26 species could never load however long the buffer was.
//    CLAUDE.md § "uint8_t with a dex of 386" is a list of exactly this, and this
//    is the same mistake wearing a different width.
//
// sprite_test catches both, and could not run at all until unpack_bundle.py
// existed -- so a test written to catch a sprite-truncation bug was skipped on
// every machine while a sprite-truncation bug sat two lines away from it.
bool PmdMon::load(int16_t dexNum, bool shiny) {
  if (dexNum < 1 || dexNum > DEX_COUNT) return false;
  unload();
  char name[24];
  snprintf(name, sizeof(name), "/p%s%03u.bin", shiny ? "s" : "", (unsigned)dexNum);
  uint32_t size = 0;
  blob = slurp(g_spriteDir + name, &size);
  if (!blob && shiny) {
    // No shiny variant packed: fall back to the normal one, as the firmware does.
    snprintf(name, sizeof(name), "/p%03u.bin", (unsigned)dexNum);
    blob = slurp(g_spriteDir + name, &size);
  }
  if (!blob) return false;
  if (size < 7 || memcmp(blob, "TPK2", 4) != 0) { unload(); return false; }

  uint8_t nActs = blob[4];
  memcpy(&palCount, blob + 5, 2);
  if (palCount > 256 || (uint32_t)7 + palCount * 2 > size) { unload(); return false; }
  memcpy(pal, blob + 7, palCount * 2);

  const uint8_t *q = blob + 7 + palCount * 2, *end = blob + size;
  for (uint8_t i = 0; i < nActs && q + 4 <= end; i++) {
    uint8_t id = q[0], w = q[1], h = q[2], nf = q[3];
    q += 4;
    if (id >= PMD_NACTS || nf > 24) { unload(); return false; }
    uint32_t bytes = (uint32_t)nf * 2 + (uint32_t)w * h * nf;
    if (w == 0 || h == 0 || nf == 0 || q + bytes > end) { unload(); return false; }
    PmdAct &a = acts[id];
    a.w = w; a.h = h; a.frames = nf;
    for (uint8_t k = 0; k < nf; k++) { a.ms[k] = q[0] | (q[1] << 8); q += 2; }
    a.data = q;
    q += (uint32_t)w * h * nf;
    pmdMeasure(a);
  }
  dex = dexNum;
  loaded = true;
  return true;
}

void PmdMon::unload() {
  if (blob) { free(blob); blob = nullptr; }
  for (auto &a : acts) { a.w = a.h = a.frames = a.base = a.top = a.left = a.right = 0; a.data = nullptr; }
  loaded = false;
}

bool SdThumbs::load() {
  uint32_t size = 0;
  // The firmware's twin reads into a fresh buffer too, so a failed reload keeps the old one.
  uint8_t *next = slurp(g_spriteDir + "/thumbs.bin", &size);
  if (!next) { Serial.println("emu: no thumbs.bin"); return false; }
  if (size < 6 || memcmp(next, "TPTH", 4) != 0) { free(next); return false; }
  free(data);
  data = next;
  memcpy(&count, data + 4, 2);
  loaded = true;
  Serial.printf("emu: thumbnails loaded: %u\n", count);
  return true;
}

const uint8_t *SdThumbs::get(int16_t dex) const {
  if (!loaded || dex < 1 || dex > count) return nullptr;
  uint32_t off;
  memcpy(&off, data + 6 + 4 * (dex - 1), 4);
  return data + off;
}

bool SdMon::load(int16_t, bool) { return false; }   // legacy TPK1 path unused
void SdMon::unload() { if (data) { free(data); data = nullptr; } loaded = false; }
bool sdBegin(bool) {
  Serial.printf("emu: sprites from %s\n", g_spriteDir.c_str());
  return true;
}
bool sdSerialCommand(const String &) { return false; }

// --- RTC / battery / PMU ---
static uint32_t g_epoch = 0;
bool rtcBegin() { return true; }
uint32_t rtcEpoch() { return g_epoch + millis() / 1000; }
void rtcSetEpoch(uint32_t e) { g_epoch = e - millis() / 1000; }
bool batBegin() { return true; }
void pmuEnablePanel() {}
int batPercent() { return 87; }
bool batCharging() { return false; }
// The emulator is plugged in unless a test pulls the cable (the standby clock).
bool g_emuUsb = true;
bool usbPresent() { return g_emuUsb; }
bool usbPresentNow() { return g_emuUsb; }
void cpuLightSleep(uint32_t) {}
bool batShouldShutdown() { return false; }
void batPowerOff() {}
void batSetPollMs(uint32_t) {}
void pwrSetup() {}
void pwrPoll() {}
bool pwrShortPressed() { return false; }
// There is no PMU here, so neither of these can ever fire. What the firmware
// does when they do is a hardware path -- see the flush in loop() -- and faking
// it from a stub would only prove the stub. powerloss_test drives the same
// flush through Pet directly instead.
bool pwrLongPressed() { return false; }
bool batLowWarning() { return false; }
uint32_t pmuReadErrors() { return 0; }

// --- IMU (stubbed; steps_test drives StepDetector directly) ---
#include "../../imu.h"
bool imuBegin() { return false; }
bool imuPresent() { return false; }
void imuSetEnabled(bool) {}
bool imuReadAccel(float &, float &, float &) { return false; }
bool imuSetGyro(bool) { return false; }
bool imuReadGyro(float &, float &, float &) { return false; }

// --- NVS headroom (nvsinfo.cpp on the board) ---
// The emulator's NVS is a std::map in Preferences.h: there is no partition to
// exhaust, so this reports a healthy, fixed figure rather than pretending to
// model page accounting it does not have.
bool nvsEntryStats(uint32_t *used, uint32_t *available, uint32_t *total) {
  if (used) *used = 0;
  if (available) *available = 630;   // ~5 pages of a stock 20 KB nvs
  if (total) *total = 630;
  return true;
}
bool nvsLowOnSpace() { return false; }
void nvsReport(const char *) {}

// --- audio (silent) ---
#ifndef TAMA_REAL_AUDIO
void audioBegin() {}
void sfxPlay(uint8_t) {}
// The per-species chirp. Counted rather than discarded, so the tests can prove a
// cry was ASKED FOR at the right moments -- the emulator structurally cannot judge
// how one SOUNDS (CLAUDE.md is explicit about that), but whether the game requests
// one is ordinary logic and belongs under test.
int g_emuCryCount = 0;
int16_t g_emuCryDex = 0;
void audioCry(int16_t dex) { g_emuCryDex = dex; g_emuCryCount++; }
#endif
// no radio here; the protocol itself is exercised by tests/link_test.cpp
struct Link;
// No radio here at all, which is why lossy_test drives Link directly instead
// of going through this.
bool linkNowBegin(Link *) { return false; }
void linkNowEnd() {}
bool linkNowUp() { return false; }
void linkNowPoll() {}
static LinkNowStats gNoStats;
const LinkNowStats &linkNowStats() { return gNoStats; }

// ---- fork: friends nearby (meetnow.cpp is firmware only: no radio here). A pretend
// neighbour stands in for the other board: MISTY, with her own friend list and room, who
// hears what the player's Meet sends and answers through the same protocol. g_meetNb picks
// what she does with a request: 1 says yes (the default), 2 says no, 3 leaves it pending
// (the test answers), 0: nobody is there. A test can reach her as hostMeetNb().
int g_meetNb = 1;
static MeetStore gNbStore;
static Meet gNb;
static Room gNbRoom;
static bool gNbReady = false;
static Meet *gHostMeet = nullptr;
static bool gHostMeetUp = false;
static MeetNowStats gMeetNoStats;
static const uint8_t NB_MAC[6] = { 0xB0, 0x0B, 0x00, 0x00, 0x00, 0x01 };
static const uint8_t PLAYER_MAC[6] = { 0xA0, 0x0A, 0x00, 0x00, 0x00, 0x01 };
struct HostPkt { bool toNb; uint8_t len; uint8_t buf[MEET_MAX_PAYLOAD + 12]; };
static HostPkt gHostQ[24];
static int gHostQn = 0;
static void hostQueue(bool toNb, const uint8_t *buf, uint8_t len) {
  if (gHostQn >= 24 || len > sizeof(gHostQ[0].buf)) return;
  gHostQ[gHostQn].toNb = toNb; gHostQ[gHostQn].len = len;
  memcpy(gHostQ[gHostQn].buf, buf, len);
  gHostQn++;
}
static void hostSendFromPlayer(void *, const uint8_t *mac, const uint8_t *buf, uint8_t len) {
  if (g_meetNb && (!mac || !memcmp(mac, NB_MAC, 6))) hostQueue(true, buf, len);
}
static void hostSendFromNb(void *, const uint8_t *, const uint8_t *buf, uint8_t len) { hostQueue(false, buf, len); }
Meet &hostMeetNb() { return gNb; }
MeetStore &hostMeetNbStore() { return gNbStore; }
static void hostNbMake() {
  if (gNbReady) return;
  gNbReady = true;
  gNbStore.persist = false;
  gNb.st = &gNbStore;
  MeetProfile p;
  memset(&p, 0, sizeof(p));
  snprintf(p.name, sizeof(p.name), "MISTY");
  p.avatar = 2; p.dex = 121; p.level = 44; p.guest[0] = 7; p.guest[1] = 133;
  gNb.setProfile(p);
  memset(&gNbRoom, 0, sizeof(gNbRoom));
  gNbRoom.wall = FURN_CREAM_STRIPE_WALL; gNbRoom.trim = FURN_OAK_PANEL_TRIM; gNbRoom.floor = FURN_PINE_PLANK_FLOOR;
  gNbRoom.item[0] = { FURN_OAK_CHAIR, 3, 3 };
  gNbRoom.item[1] = { FURN_OAK_CHAIR, 5, 3 };
  gNbRoom.n = 2;
  gNb.roomSrc = &gNbRoom;
  gNb.send = hostSendFromNb;
}
bool meetNowBegin(Meet *m) {
  if (gHostMeetUp) return true;
  hostNbMake();
  gHostMeet = m; gHostMeetUp = true; gHostQn = 0;
  m->send = hostSendFromPlayer; m->ctx = nullptr;
  gNb.begin();
  return true;
}
void meetNowEnd() { if (gHostMeetUp) { gNb.end(); gHostMeetUp = false; gHostMeet = nullptr; } }
bool meetNowUp() { return gHostMeetUp; }
void meetNowPoll(uint32_t now) {
  if (!gHostMeetUp || !gHostMeet) return;
  if (g_meetNb) {
    gNb.tick(now);
    if (gNb.askPending && g_meetNb != 3) gNb.answer(g_meetNb == 1, now);
  }
  for (int guard = 0; gHostQn && guard < 64; guard++) {   // deliver what was sent, in order
    HostPkt pk = gHostQ[0];
    memmove(&gHostQ[0], &gHostQ[1], sizeof(HostPkt) * (--gHostQn));
    if (pk.toNb) { if (g_meetNb) gNb.onPacket(PLAYER_MAC, pk.buf, pk.len, now); }
    else gHostMeet->onPacket(NB_MAC, pk.buf, pk.len, now);
  }
}
const MeetNowStats &meetNowStats() { return gMeetNoStats; }

// ---- fork: over-the-air updates (netupdate.cpp is firmware only: no radio here).
// The stand-in keeps the state a screen or a test sets and answers CHECK / INSTALL
// at once: TP_NET_NEWER=5.9.0 makes a newer build "exist"; otherwise it is up to date.
static NuStatus gNu = {NU_IDLE, NUE_NONE, 0, 0, "", 0, 0};
static bool gNuBusy = false;
static char gNuSsid[33] = "";
static char gNuRunning[16] = "0";
static int gNuPct = 100;
void nuInit(const char *v, int (*)(), bool (*)()) { strncpy(gNuRunning, v, 15); if (const char *e = getenv("TP_NET_SSID")) strncpy(gNuSsid, e, 32); }
const NuStatus &nuStatus() { return gNu; }
int nuLastHttp() { return 0; }
bool nuBusy() { return gNuBusy; }
bool nuHaveCreds() { return gNuSsid[0]; }
void nuSsid(char *out, size_t cap) { strncpy(out, gNuSsid, cap - 1); out[cap - 1] = 0; }
bool nuSetCreds(const char *ssid, const char *) { if (!ssid || !*ssid || strlen(ssid) > 32) return false; strcpy(gNuSsid, ssid); return true; }
void nuClearCreds() { gNuSsid[0] = 0; }
void nuReset() { if (!gNuBusy) { gNu.error = NUE_NONE; gNu.state = NU_IDLE; } }
void nuCancel() { gNuBusy = false; gNu.state = NU_IDLE; }
bool nuMinBattery() { return gNuPct >= 30; }
void nuBootHealthy(uint32_t) {}
void nuPackHooks(bool (*)(const char *), bool (*)(const char *, const uint8_t *, size_t)) {}
bool nuPackTake(char *, size_t, uint8_t **, size_t *) { return false; }
void nuPacksGet() { if (gNu.state == NU_PACKS_AVAILABLE) { gNu.packs = 0; gNu.done = gNu.total = 1; gNu.state = NU_PACKS_DONE; } }
// the server's clock: what the next sync "reads" (TP_NET_TIME=<utc epoch>, or a test sets it); handed over once
static uint32_t gNuTime = 0;
void nuHostTime(uint32_t utc) { gNuTime = utc; }
void nuTimeSync() {
  if (!gNuSsid[0]) { gNu.error = NUE_NO_CREDS; gNu.state = NU_ERROR; return; }
  if (!gNuTime) { if (const char *e = getenv("TP_NET_TIME")) gNuTime = (uint32_t)strtoul(e, nullptr, 10); }
  if (!gNuTime) { gNu.error = NUE_SERVER; gNu.state = NU_ERROR; return; }
  gNu.state = NU_TIME_DONE;
}
uint32_t nuTimeTake() { const uint32_t t = gNuTime; gNuTime = 0; return t; }
bool nuConsole(const String &) { return false; }
// the networks "in range" for the emulator and the tests: strongest first
static const struct { const char *n; int8_t r; bool s; } kNuNets[] = {
  {"HomeNet", -40, true}, {"Neighbor 2G", -62, true}, {"CoffeeShop Guest", -70, false},
  {"Linksys-7F3A", -74, true}, {"TP-Link_5D12", -80, true}, {"AndroidAP", -85, true}};
static int gNuScanN = NU_SCAN_NONE;
static int gNuScanShow = 6;   // how many of the list a scan finds (a test or screen may change it)
void nuScanStart() { gNuScanN = NU_SCAN_RUNNING; }
int nuScanCount() {
  if (gNuScanN == NU_SCAN_RUNNING && gNuScanShow != NU_SCAN_RUNNING) gNuScanN = gNuScanShow;
  return gNuScanN;
}
void nuScanGet(int i, char *ssid, size_t cap, int *rssi, bool *secure) {
  if (i < 0 || i >= (int)(sizeof(kNuNets) / sizeof(kNuNets[0]))) { if (cap) ssid[0] = 0; return; }
  strncpy(ssid, kNuNets[i].n, cap - 1); ssid[cap - 1] = 0;
  if (rssi) *rssi = kNuNets[i].r;
  if (secure) *secure = kNuNets[i].s;
}
void nuScanEnd() { gNuScanN = NU_SCAN_NONE; }
void nuHostScan(int shown) { gNuScanShow = shown; }
void nuCheck() {
  if (!gNuSsid[0]) { gNu.error = NUE_NO_CREDS; gNu.state = NU_ERROR; return; }
  const char *newer = getenv("TP_NET_NEWER");
  if (newer && *newer) { strncpy(gNu.version, newer, 15); gNu.bytes = 2455536; gNu.state = NU_AVAILABLE; }
  else if (const char *pk = getenv("TP_NET_PACKS")) { gNu.packs = (uint8_t)atoi(pk); gNu.state = gNu.packs ? NU_PACKS_AVAILABLE : NU_UP_TO_DATE; }   // furniture packs out of date
  else gNu.state = NU_UP_TO_DATE;
}
void nuInstall() {
  if (gNu.state == NU_AVAILABLE) { gNu.done = gNu.total = gNu.bytes; gNu.state = NU_DONE; }
}
// for the screens and tests: put the page in any state
void nuHostSet(NuState st, NuError err, uint32_t done, uint32_t total, const char *ver, uint32_t bytes, bool busy) {
  gNu.packs = st == NU_PACKS_AVAILABLE ? 3 : 0;
  gNu.state = st; gNu.error = err; gNu.done = done; gNu.total = total; gNu.bytes = bytes; gNuBusy = busy;
  strncpy(gNu.version, ver ? ver : "", 15);
}
void nuHostBattery(int pct) { gNuPct = pct; }
// audio is silent here, but the sketch calls these, so they have to exist
#ifndef TAMA_REAL_AUDIO
static uint8_t g_emuVol = 7, g_emuMusic = 0;
static bool g_emuSnd = true;
void audioMusic(uint8_t id) { g_emuMusic = id; }
#include "../../music.h"
#include "../../rhythm_chart.h"
uint8_t audioChart(uint8_t track, uint32_t *at, uint8_t count, uint32_t firstMs, uint16_t *freq) {
  return rhythmChart(MUSIC_TBL[track < MUSIC_TRACKS ? track : 0], at, count, firstMs, RHY_GAPS, freq);
}
static uint32_t g_emuMusicAt = 0;
void audioPlayTrack(uint8_t track) { g_emuMusic = (track < MUSIC_TRACKS) ? 16 + track : 0; g_emuMusicAt = millis(); }
int32_t audioMusicMs() { return g_emuMusic >= 16 ? (int32_t)(millis() - g_emuMusicAt) : -1; }
uint8_t audioTrackCount() { return MUSIC_TRACKS; }
uint8_t audioCurrentTrack() {
  return (g_emuMusic >= 16 && g_emuMusic < 16 + MUSIC_TRACKS) ? (uint8_t)(g_emuMusic - 16) : 0xFF;
}
const char *audioTrackName(uint8_t track) {
  return (track < MUSIC_TRACKS) ? MUSIC_TBL[track].name : "";
}
void audioSetVolume(uint8_t v) { g_emuVol = v > 10 ? 10 : v; }
uint8_t audioVolume() { return g_emuVol; }
void audioSetEnabled(bool on) { g_emuSnd = on; }
bool audioEnabled() { return g_emuSnd; }
#endif

// Why the last run ended. The tests link this file but not main_sdl.cpp, so the
// state lives here and the GUI sets it after reading a simulated crash.
static int g_resetReason = ESP_RST_POWERON;
esp_reset_reason_t emuResetReason() { return g_resetReason; }
void emuSetResetReason(int r) { g_resetReason = r; }

bool sdLoadCry(int16_t dexNum, uint8_t **outBuf, uint32_t *outLen) {
  if (!sdReady || !outBuf || !outLen || dexNum < 1 || dexNum > DEX_COUNT) return false;
  char name[28];
  snprintf(name, sizeof(name), "/../cries/c%03u.adp", (unsigned)dexNum);
  uint32_t size = 0;
  uint8_t *buf = slurp(g_spriteDir + name, &size);
  if (!buf) return false;
  if (!adpcmValidHeader(buf, size)) {
    free(buf);
    return false;
  }
  *outBuf = buf;
  *outLen = size;
  return true;
}

// fork: the room's art, from the card's folder beside mons/ (tools/sdcard/room).
// TP_NOROOMART=1 runs without it, as a board whose card lacks the file.
#include "roomart.h"
// TP_NODECOR=2,3 leaves those themes (by pack number) off the card, as a person who
// never installed them: the same room, minus their furniture.
#include "room_art.h"
bool roomArtLoad() {
  const char *off = getenv("TP_NOROOMART");
  if (off && *off == '1') { roomArtForget(RA_MISSING); return false; }
  const char *skip = getenv("TP_NODECOR");
  bool core = false;
  for (uint8_t d = 0; d < FURN_DECORS; d++) {
    bool left = false;
    for (const char *c = skip; c && *c; c++) if ((uint8_t)(*c - '0') == d && d > 0) left = true;
    uint32_t size = 0;
    uint8_t *b = left ? nullptr : slurp(g_spriteDir + "/../room/" + FURN_DECOR[d].file, &size);
    if (!b) {
      if (d == 0) { if (!roomArtReady()) gRoomArtState = RA_MISSING; Serial.println("emu: no room art"); }
      else roomDecorForget(d, RA_MISSING);
      continue;
    }
    const RoomArtState st = roomDecorAdopt(d, b, size);
    if (st != RA_READY) Serial.printf("emu: room art %s %s\n", FURN_DECOR[d].name, st == RA_OLD ? "for another build" : "damaged");
    if (d == 0) core = st == RA_READY;
  }
  roomPackLoad();
  return core;
}

bool roomPackFileWrite(const char *file, const uint8_t *blob, size_t n) {
  FILE *f = fopen((g_spriteDir + "/../room/" + file).c_str(), "wb");
  if (!f) return false;
  const bool ok = fwrite(blob, 1, n, f) == n;
  fclose(f);
  return ok;
}

// fork: the pack pictures: only from TP_ROOMPACK (a file outside the repo; the
// packs' art is never in it)
bool roomPackLoad() {
  const char *path = getenv("TP_ROOMPACK");
  if (!path || !*path) { if (roomPackCount()) roomPackForget(); return false; }
  uint32_t size = 0;
  uint8_t *b = slurp(path, &size);
  if (!b) { Serial.println("emu: no room pack"); return false; }
  const uint16_t k = roomPackAdopt(b, size);
  Serial.printf("emu: room pack %u pieces\n", (unsigned)k);
  return k > 0;
}
