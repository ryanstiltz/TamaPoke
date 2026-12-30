// Over-the-air firmware updates. See netupdate.h for what is trusted and why.
// Firmware only: the desktop emulator has no radio and stubs these (host_impl.cpp).
#include "netupdate.h"
#include "netupdate_core.h"
#include "update_key.h"
#include "linknow.h"
#include <WiFi.h>
#include <NetworkClient.h>
#include <NetworkClientSecure.h>
#include <HTTPClient.h>
#include <Update.h>
#include <Preferences.h>
#include <esp_ota_ops.h>
#include <mbedtls/sha256.h>
#include <mbedtls/pk.h>

// Where releases are published. A GitHub release's "latest" alias always points at
// the newest tagged release, so this never needs to change. NETURL overrides it
// (a mirror, or a folder on a computer on the same network, for testing).
#define NU_DEFAULT_BASE "https://github.com/ryanstiltz/TamaPoke/releases/latest/download/"
#define NU_MIN_BATTERY 30
#define NU_JOIN_MS 20000
#define NU_STALL_MS 20000
#define CLOCK_EPOCH_FLOOR_NU 1767225600UL   // 1 Jan 2026, the same floor as pet.h CLOCK_EPOCH_FLOOR (a server cannot hand over an earlier time)

static NuStatus gSt = {NU_IDLE, NUE_NONE, 0, 0, "", 0, 0};
static char gRunning[16] = "0";
static int (*gBatt)() = nullptr;
static bool (*gChg)() = nullptr;
static volatile bool gCancel = false;
static volatile bool gBusy = false;
enum NuOp : uint8_t { OP_CHECK = 1, OP_INSTALL, OP_PACKS, OP_TIME };

// fork (2026-12-29): the server's clock, from the Date header of whatever was asked last (see nuTimeTake)
static volatile uint32_t gTimeUtc = 0, gTimeAtMs = 0;
static volatile bool gTimeFresh = false;
uint32_t nuTimeTake() {
  if (!gTimeFresh) return 0;
  gTimeFresh = false;
  const uint32_t age = (millis() - gTimeAtMs) / 1000UL;
  return age > 600 ? 0 : gTimeUtc + age;
}

// fork (2026-12-29): furniture packs (see netupdate.h)
static bool (*gPackWanted)(const char *) = nullptr;
static bool (*gPackFits)(const char *, const uint8_t *, size_t) = nullptr;
struct PackDone { char file[NU_PACK_NAME]; uint8_t *blob; size_t n; };
static PackDone gPackQ[NU_PACKS_MAX];
static volatile uint8_t gPackQn = 0;
static portMUX_TYPE gPackMux = portMUX_INITIALIZER_UNLOCKED;
void nuPackHooks(bool (*wanted)(const char *), bool (*fits)(const char *, const uint8_t *, size_t)) { gPackWanted = wanted; gPackFits = fits; }
bool nuPackTake(char *file, size_t cap, uint8_t **blob, size_t *n) {
  bool got = false;
  portENTER_CRITICAL(&gPackMux);
  if (gPackQn) {
    PackDone &p = gPackQ[0];
    strncpy(file, p.file, cap - 1); file[cap - 1] = 0;
    *blob = p.blob; *n = p.n;
    for (uint8_t i = 1; i < gPackQn; i++) gPackQ[i - 1] = gPackQ[i];
    gPackQn--;
    got = true;
  }
  portEXIT_CRITICAL(&gPackMux);
  return got;
}
static uint8_t packsWanted(const NuManifest *m) {
  uint8_t k = 0;
  for (uint8_t i = 0; i < m->nPacks; i++) if (gPackWanted && gPackWanted(m->packs[i].file)) k++;
  return k;
}

void nuInit(const char *fwVersion, int (*batteryPct)(), bool (*charging)()) {
  strncpy(gRunning, fwVersion, sizeof(gRunning) - 1);
  gRunning[sizeof(gRunning) - 1] = 0;
  gBatt = batteryPct;
  gChg = charging;
}

const NuStatus &nuStatus() { return gSt; }
bool nuBusy() { return gBusy; }

// ---------------------------------------------------------------- the Wi-Fi name and password
bool nuHaveCreds() {
  Preferences p;
  p.begin("tpnet", true);
  const bool ok = p.getString("ssid", "").length() > 0;
  p.end();
  return ok;
}

void nuSsid(char *out, size_t cap) {
  Preferences p;
  p.begin("tpnet", true);
  String s = p.getString("ssid", "");
  p.end();
  strncpy(out, s.c_str(), cap - 1);
  out[cap - 1] = 0;
}

bool nuSetCreds(const char *ssid, const char *pass) {
  if (!ssid || !*ssid || strlen(ssid) > 32 || strlen(pass) > 63) return false;
  Preferences p;
  if (!p.begin("tpnet", false)) return false;
  const bool ok = p.putString("ssid", ssid) > 0 && (p.putString("pass", pass) > 0 || !*pass);
  p.end();
  return ok;
}

void nuClearCreds() {
  Preferences p;
  p.begin("tpnet", false);
  p.remove("ssid");
  p.remove("pass");
  p.end();
}

// ---------------------------------------------------------------- the networks in range
struct ScanEntry { char ssid[33]; int8_t rssi; bool secure; };
static ScanEntry gScan[NU_SCAN_MAX];
static int gScanN = NU_SCAN_NONE;
static uint32_t gScanAt = 0;

void nuScanStart() {
  gScanN = NU_SCAN_NONE;
  if (gBusy || linkNowUp()) return;
  WiFi.persistent(false);
  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  if (WiFi.scanNetworks(true, false) == WIFI_SCAN_FAILED) { WiFi.mode(WIFI_OFF); return; }
  gScanAt = millis();
  gScanN = NU_SCAN_RUNNING;
}

int nuScanCount() {
  if (gScanN != NU_SCAN_RUNNING) return gScanN;
  const int n = WiFi.scanComplete();
  if (n == WIFI_SCAN_RUNNING && millis() - gScanAt < 15000) return NU_SCAN_RUNNING;
  int kept = 0;
  for (int i = 0; i < n && n > 0; i++) {
    const String name = WiFi.SSID(i);
    if (!name.length() || name.length() > 32) continue;           // hidden, or not a name we can store
    int at = -1;
    for (int k = 0; k < kept; k++) if (!strcmp(gScan[k].ssid, name.c_str())) { at = k; break; }
    if (at < 0 && kept < NU_SCAN_MAX) at = kept++;
    else if (at < 0) continue;
    else if (WiFi.RSSI(i) <= gScan[at].rssi) continue;            // keep the strongest of several access points
    strcpy(gScan[at].ssid, name.c_str());
    gScan[at].rssi = (int8_t)WiFi.RSSI(i);
    gScan[at].secure = WiFi.encryptionType(i) != WIFI_AUTH_OPEN;
  }
  for (int a = 1; a < kept; a++) {                                // strongest first
    const ScanEntry e = gScan[a];
    int b = a - 1;
    while (b >= 0 && gScan[b].rssi < e.rssi) { gScan[b + 1] = gScan[b]; b--; }
    gScan[b + 1] = e;
  }
  WiFi.scanDelete();
  WiFi.mode(WIFI_OFF);                                            // off before the list is even shown
  gScanN = n >= 0 ? kept : NU_SCAN_NONE;
  return gScanN;
}

void nuScanGet(int i, char *ssid, size_t cap, int *rssi, bool *secure) {
  if (i < 0 || i >= gScanN) { if (cap) ssid[0] = 0; return; }
  strncpy(ssid, gScan[i].ssid, cap - 1);
  ssid[cap - 1] = 0;
  if (rssi) *rssi = gScan[i].rssi;
  if (secure) *secure = gScan[i].secure;
}

void nuScanEnd() {
  if (gScanN == NU_SCAN_RUNNING) { WiFi.scanDelete(); WiFi.mode(WIFI_OFF); }
  gScanN = NU_SCAN_NONE;
}

static String baseUrl() {
  Preferences p;
  p.begin("tpnet", true);
  String b = p.getString("base", NU_DEFAULT_BASE);
  p.end();
  if (!b.length()) b = NU_DEFAULT_BASE;
  if (!b.endsWith("/")) b += "/";
  return b;
}

// ---------------------------------------------------------------- state helpers
static void setState(NuState s) { __sync_synchronize(); gSt.state = s; }
static void fail(NuError e) { gSt.error = e; setState(NU_ERROR); }

bool nuMinBattery() {
  if (gChg && gChg()) return true;
  const int pct = gBatt ? gBatt() : -1;
  return pct < 0 || pct >= NU_MIN_BATTERY;
}

// ---------------------------------------------------------------- the radio
static void netDown() {
  WiFi.disconnect(true, false);
  WiFi.mode(WIFI_OFF);        // the radio costs real current: off the moment we are done
}

// NUE_NONE once joined; `cancelled` is set when the player backed out instead.
static NuError netUp(bool *cancelled) {
  *cancelled = false;
  char ssid[33];
  nuSsid(ssid, sizeof(ssid));
  if (!ssid[0]) return NUE_NO_CREDS;
  if (linkNowUp()) return NUE_BUSY;
  Preferences p;
  p.begin("tpnet", true);
  String pass = p.getString("pass", "");
  p.end();
  WiFi.persistent(false);     // the core must not keep its own copy of the password in flash
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);       // a download over a sleeping radio crawls
  WiFi.begin(ssid, pass.c_str());
  const uint32_t t0 = millis();
  while (millis() - t0 < NU_JOIN_MS) {
    if (gCancel) { *cancelled = true; return NUE_NONE; }
    const wl_status_t s = WiFi.status();
    if (s == WL_CONNECTED) return NUE_NONE;
    if (s == WL_CONNECT_FAILED) return NUE_BAD_PASS;
    if (s == WL_NO_SSID_AVAIL && millis() - t0 > 8000) return NUE_NO_SSID;
    delay(100);
  }
  return WiFi.status() == WL_NO_SSID_AVAIL ? NUE_NO_SSID : NUE_NO_NET;
}

// ---------------------------------------------------------------- fetching
struct MemSink : public Stream {
  uint8_t *b; size_t cap, n; bool over;
  MemSink(uint8_t *buf, size_t c) : b(buf), cap(c), n(0), over(false) {}
  size_t write(uint8_t c) override { if (n < cap) b[n++] = c; else over = true; return 1; }
  size_t write(const uint8_t *d, size_t l) override {
    for (size_t i = 0; i < l; i++) write(d[i]);
    return l;
  }
  int available() override { return 0; }
  int read() override { return -1; }
  int peek() override { return -1; }
};

// One GET, over TLS or plain HTTP by the URL's scheme. The caller reads through `http`.
static int gLastHttp = 0;
int nuLastHttp() { return gLastHttp; }

// GitHub answers a release download with two redirects (one on github.com, then the file store on
// another host with a long signed address). They are followed here, one request at a time, rather
// than inside the library: every hop is logged to the console, a hop to another host gets a clean
// connection, and a failure says which hop it was and what came back.
struct Fetch {
  NetworkClientSecure tls;
  NetworkClient plain;
  HTTPClient http;
  int begin(const String &first) {
    String url = first;
    for (int hop = 0; hop < 6; hop++) {
      http.end();
      tls.stop();
      if (url.startsWith("https://")) { tls.setInsecure(); http.begin(tls, url); }   // signed content: see netupdate.h
      else http.begin(plain, url);
      http.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);
      http.setReuse(false);
      static const char *keys[] = { "Location", "Date" };
      http.collectHeaders(keys, 2);
      http.setTimeout(NU_STALL_MS);
      http.setUserAgent("TamaPoke-updater");
      const int code = http.GET();
      gLastHttp = code;
      if (code > 0) {   // the server's time, from this hop (the last one counts)
        const uint32_t t = nuParseHttpDate(http.header("Date").c_str());
        if (t >= CLOCK_EPOCH_FLOOR_NU) { gTimeUtc = t; gTimeAtMs = millis(); gTimeFresh = true; }
      }
      Serial.printf("net: GET %.60s%s -> %d%s%s (heap %u)\n", url.c_str(), url.length() > 60 ? "..." : "", code,
                    code < 0 ? " " : "", code < 0 ? HTTPClient::errorToString(code).c_str() : "", (unsigned)ESP.getFreeHeap());
      if (code != 301 && code != 302 && code != 303 && code != 307 && code != 308) return code;
      String loc = http.header("Location");
      if (!loc.length()) return code;
      if (loc.startsWith("/")) {   // a path on the same host
        const int h = url.indexOf("://");
        const int e = h < 0 ? -1 : url.indexOf('/', h + 3);
        loc = (e < 0 ? url : url.substring(0, e)) + loc;
      }
      url = loc;
    }
    gLastHttp = -100;   // too many redirects
    return -100;
  }
};

static bool fetchSmall(const String &url, uint8_t *buf, size_t cap, size_t *len) {
  Fetch f;
  if (f.begin(url) != 200) return false;
  MemSink sink(buf, cap);
  const int n = f.http.writeToStream(&sink);
  f.http.end();
  Serial.printf("net: read %d bytes%s\n", n, sink.over ? " (too big)" : "");
  if (n <= 0 || sink.over) { gLastHttp = n <= 0 ? -101 : -102; return false; }
  *len = sink.n;
  return true;
}

// DER ECDSA over SHA-256, against the key compiled into this build.
static bool verifySig(const uint8_t *msg, size_t n, const uint8_t *sig, size_t sn) {
  uint8_t h[32];
  mbedtls_sha256(msg, n, h, 0);
  mbedtls_pk_context pk;
  mbedtls_pk_init(&pk);
  int r = mbedtls_pk_parse_public_key(&pk, (const uint8_t *)NU_PUBKEY_PEM, sizeof(NU_PUBKEY_PEM));
  if (r == 0) r = mbedtls_pk_verify(&pk, MBEDTLS_MD_SHA256, h, sizeof(h), sig, sn);
  mbedtls_pk_free(&pk);
  return r == 0;
}

static uint8_t gManifestBuf[4096];
static uint8_t gSigBuf[160];

// Fetches update.txt and its signature and returns it only if the signature holds.
static NuError loadManifest(const String &base, NuManifest *m) {
  size_t ml = 0, sl = 0;
  if (!fetchSmall(base + "update.txt", gManifestBuf, sizeof(gManifestBuf), &ml) ||
      !fetchSmall(base + "update.txt.sig", gSigBuf, sizeof(gSigBuf), &sl))
    return NUE_SERVER;
  if (!verifySig(gManifestBuf, ml, gSigBuf, sl)) return NUE_BAD_SIG;
  if (!nuParseManifest((const char *)gManifestBuf, ml, m)) return NUE_BAD_FORMAT;
  return NUE_NONE;
}

// ---------------------------------------------------------------- the two jobs
static void doCheck(NuManifest *m) {
  setState(NU_CHECKING);
  const NuError e = loadManifest(baseUrl(), m);
  if (e) { fail(e); return; }
  if (nuVersionCmp(m->fw, gRunning) <= 0) {   // the firmware is current: are the furniture packs?
    gSt.packs = packsWanted(m);
    setState(gSt.packs ? NU_PACKS_AVAILABLE : NU_UP_TO_DATE);
    return;
  }
  if (m->layout != NU_LAYOUT) { fail(NUE_LAYOUT); return; }
  strncpy(gSt.version, m->fw, sizeof(gSt.version) - 1);
  gSt.bytes = m->fwBytes;
  setState(NU_AVAILABLE);
}

// A request made for its Date header alone: the manifest is fetched and thrown away.
static void doTime() {
  setState(NU_CHECKING);
  gTimeFresh = false;
  size_t n = 0;
  fetchSmall(baseUrl() + "update.txt", gManifestBuf, sizeof(gManifestBuf), &n);
  if (gTimeFresh) setState(NU_TIME_DONE); else fail(NUE_SERVER);
}

static void doInstall(NuManifest *m) {
  if (!nuMinBattery()) { fail(NUE_BATTERY); return; }
  setState(NU_CHECKING);
  const String base = baseUrl();
  NuError e = loadManifest(base, m);
  if (e) { fail(e); return; }
  if (nuVersionCmp(m->fw, gRunning) <= 0) { setState(NU_UP_TO_DATE); return; }
  if (m->layout != NU_LAYOUT) { fail(NUE_LAYOUT); return; }
  strncpy(gSt.version, m->fw, sizeof(gSt.version) - 1);
  gSt.bytes = m->fwBytes;

  char url[NU_URL_MAX + 160];
  if (!nuJoinUrl(base.c_str(), m->fwUrl, url, sizeof(url))) { fail(NUE_BAD_FORMAT); return; }

  gSt.done = 0;
  gSt.total = m->fwBytes;
  setState(NU_DOWNLOADING);
  Fetch f;
  if (f.begin(String(url)) != 200) { fail(NUE_SERVER); return; }
  const int len = f.http.getSize();
  if (len > 0 && (uint32_t)len != m->fwBytes) { fail(NUE_BAD_HASH); return; }   // not the file that was signed
  if (!Update.begin(m->fwBytes, U_FLASH)) { fail(NUE_WRITE); return; }

  mbedtls_sha256_context sha;
  mbedtls_sha256_init(&sha);
  mbedtls_sha256_starts(&sha, 0);
  Stream *s = f.http.getStreamPtr();
  static uint8_t buf[4096];
  uint32_t got = 0, lastData = millis();
  while (got < m->fwBytes) {
    if (gCancel) { Update.abort(); mbedtls_sha256_free(&sha); return; }
    const size_t avail = s->available();
    if (!avail) {
      if (!f.http.connected() || millis() - lastData > NU_STALL_MS) {
        Update.abort(); mbedtls_sha256_free(&sha);
        fail(NUE_TIMEOUT);
        return;
      }
      delay(2);
      continue;
    }
    size_t want = m->fwBytes - got;
    if (want > sizeof(buf)) want = sizeof(buf);
    if (want > avail) want = avail;
    const size_t n = s->readBytes(buf, want);
    if (!n) continue;
    lastData = millis();
    mbedtls_sha256_update(&sha, buf, n);
    if (Update.write(buf, n) != n) {
      Update.abort(); mbedtls_sha256_free(&sha);
      fail(NUE_WRITE);
      return;
    }
    got += n;
    gSt.done = got;
    taskYIELD();            // the idle task and the radio's own work get their turn on this core
  }
  f.http.end();

  setState(NU_VERIFYING);
  uint8_t digest[32];
  mbedtls_sha256_finish(&sha, digest);
  mbedtls_sha256_free(&sha);
  if (memcmp(digest, m->fwSha, 32) != 0) { Update.abort(); fail(NUE_BAD_HASH); return; }
  if (!Update.end(true)) { fail(NUE_WRITE); return; }   // only now is the new slot made the boot slot
  Serial.printf("net: installed v%s, restart to run it\n", m->fw);
  setState(NU_DONE);
}

// Every pack this board wants and the release has: downloaded whole, its hash checked against the signed
// manifest, then the room's own check that this is the art this build draws. Nothing is queued until all of
// them pass, so a half-updated set is never written.
static void doPacks(NuManifest *m) {
  setState(NU_CHECKING);
  const NuError e = loadManifest(baseUrl(), m);
  if (e) { fail(e); return; }
  const String base = baseUrl();
  uint32_t total = 0;
  for (uint8_t i = 0; i < m->nPacks; i++) if (gPackWanted && gPackWanted(m->packs[i].file)) total += m->packs[i].bytes;
  if (!total) { setState(NU_UP_TO_DATE); return; }
  gSt.done = 0; gSt.total = total;
  setState(NU_DOWNLOADING);
  PackDone got[NU_PACKS_MAX];
  uint8_t ng = 0;
  NuError err = NUE_NONE;
  for (uint8_t i = 0; i < m->nPacks && !err; i++) {
    const NuPack &pk = m->packs[i];
    if (!gPackWanted || !gPackWanted(pk.file)) continue;
    char url[NU_URL_MAX + 160];
    if (!nuJoinUrl(base.c_str(), pk.file, url, sizeof(url))) { err = NUE_BAD_FORMAT; break; }
    uint8_t *buf = (uint8_t *)ps_malloc(pk.bytes);
    if (!buf) buf = (uint8_t *)malloc(pk.bytes);
    if (!buf) { err = NUE_WRITE; break; }
    Fetch f;
    if (f.begin(String(url)) != 200) { free(buf); err = NUE_SERVER; break; }
    MemSink sink(buf, pk.bytes);
    const int n = f.http.writeToStream(&sink);
    f.http.end();
    if (gCancel) { free(buf); err = NUE_TIMEOUT; break; }
    if (n <= 0 || sink.over || sink.n != pk.bytes) { free(buf); err = n <= 0 ? NUE_SERVER : NUE_BAD_HASH; break; }
    uint8_t digest[32];
    mbedtls_sha256(buf, pk.bytes, digest, 0);
    if (memcmp(digest, pk.sha, 32) != 0 || !gPackFits || !gPackFits(pk.file, buf, pk.bytes)) { free(buf); err = NUE_BAD_HASH; break; }
    strncpy(got[ng].file, pk.file, NU_PACK_NAME - 1); got[ng].file[NU_PACK_NAME - 1] = 0;
    got[ng].blob = buf; got[ng].n = pk.bytes;
    ng++;
    gSt.done += pk.bytes;
  }
  if (err || gCancel) {
    for (uint8_t i = 0; i < ng; i++) free(got[i].blob);
    if (err) fail(err);
    return;
  }
  portENTER_CRITICAL(&gPackMux);
  for (uint8_t i = 0; i < ng && gPackQn < NU_PACKS_MAX; i++) gPackQ[gPackQn++] = got[i];
  portEXIT_CRITICAL(&gPackMux);
  gSt.packs = 0;
  Serial.printf("net: %u furniture pack(s) downloaded and checked\n", (unsigned)ng);
  setState(NU_PACKS_DONE);
}

static void nuTask(void *arg) {
  const NuOp op = (NuOp)(uintptr_t)arg;
  NuManifest *m = (NuManifest *)malloc(sizeof(NuManifest));
  gSt.error = NUE_NONE;
  setState(NU_CONNECTING);
  bool cancelled = false;
  NuError e = m ? netUp(&cancelled) : NUE_WRITE;
  if (cancelled) { netDown(); setState(NU_IDLE); }
  else if (e) { netDown(); fail(e); }
  else {
    if (op == OP_CHECK) doCheck(m); else if (op == OP_PACKS) doPacks(m); else if (op == OP_TIME) doTime(); else doInstall(m);
    netDown();
    if (gCancel && gSt.state != NU_DONE) setState(NU_IDLE);
  }
  free(m);
  gBusy = false;
  vTaskDelete(nullptr);
}

static void start(NuOp op) {
  if (gBusy) return;
  gBusy = true;
  gCancel = false;
  gSt.error = NUE_NONE;
  gSt.done = gSt.total = 0;
  setState(NU_CONNECTING);
  if (xTaskCreatePinnedToCore(nuTask, "netupdate", 16384, (void *)(uintptr_t)op, 1, nullptr, 0) != pdPASS) {
    gBusy = false;
    fail(NUE_WRITE);
  }
}

void nuCheck() { start(OP_CHECK); }
void nuInstall() { start(OP_INSTALL); }
void nuPacksGet() { start(OP_PACKS); }
void nuTimeSync() { start(OP_TIME); }
void nuCancel() {
  if (!gBusy) return;
  gCancel = true;             // the task notices within a moment, aborts the write and drops the radio
}
void nuReset() {
  if (gBusy) return;
  gSt.error = NUE_NONE;
  setState(NU_IDLE);
}

// ---------------------------------------------------------------- rollback
// Core 3.x marks a new build good the moment it starts unless the sketch asks to
// decide later. We ask: the build proves itself by running a few seconds with the
// screen up. A build that crashes before then is dropped by the bootloader at the
// next reset and the previous one runs again.
extern "C" bool verifyRollbackLater() { return true; }

void nuBootHealthy(uint32_t nowMs) {
  static bool done = false;
  if (done || nowMs < 8000) return;
  done = true;
  if (esp_ota_mark_app_valid_cancel_rollback() == ESP_OK) Serial.println("net: new build confirmed");
}

// ---------------------------------------------------------------- the USB console
static String hexText(const String &h) {
  String out;
  if (h.length() % 2) return out;
  for (size_t i = 0; i + 1 < h.length(); i += 2) {
    const int a = nuHexVal(h[i]), b = nuHexVal(h[i + 1]);
    if (a < 0 || b < 0) return String();
    out += (char)(a << 4 | b);
  }
  return out;
}

bool nuConsole(const String &line) {
  if (!line.startsWith("NET")) return false;
  if (line.startsWith("NETSETX ")) {         // hex of the name, hex of the password (either may be long or odd)
    const int sp = line.indexOf(' ', 8);
    const String ssid = hexText(line.substring(8, sp < 0 ? line.length() : sp));
    const String pass = sp < 0 ? String() : hexText(line.substring(sp + 1));
    Serial.println(nuSetCreds(ssid.c_str(), pass.c_str()) ? "DONE" : "ERR");
  } else if (line.startsWith("NETSET ")) {   // NETSET name password   (the name must not hold a space: use NETSETX)
    const int sp = line.indexOf(' ', 7);
    const String ssid = line.substring(7, sp < 0 ? line.length() : sp);
    const String pass = sp < 0 ? String() : line.substring(sp + 1);
    Serial.println(nuSetCreds(ssid.c_str(), pass.c_str()) ? "DONE" : "ERR");
  } else if (line.startsWith("NETURL")) {
    Preferences p;
    p.begin("tpnet", false);
    String u = line.length() > 7 ? line.substring(7) : String();
    u.trim();
    if (u.length()) p.putString("base", u); else p.remove("base");
    p.end();
    Serial.printf("net: base %s\nDONE\n", baseUrl().c_str());
  } else if (line == "NETCLEAR") {
    nuClearCreds();
    Serial.println("DONE");
  } else if (line == "NETCHECK") {
    nuReset(); nuCheck();
    Serial.println("DONE");
  } else if (line == "NETINSTALL") {
    nuReset(); nuInstall();
    Serial.println("DONE");
  } else if (line == "NETCANCEL") {
    nuCancel();
    Serial.println("DONE");
  } else if (line == "NETSTATUS") {
    char ssid[33];
    nuSsid(ssid, sizeof(ssid));
    Serial.printf("net: state=%u err=%u done=%u total=%u ver=%s have_creds=%d busy=%d running=%s\n",
                  (unsigned)gSt.state, (unsigned)gSt.error, (unsigned)gSt.done, (unsigned)gSt.total,
                  gSt.version, ssid[0] ? 1 : 0, gBusy ? 1 : 0, gRunning);
    Serial.println("DONE");
  } else {
    return false;
  }
  return true;
}
