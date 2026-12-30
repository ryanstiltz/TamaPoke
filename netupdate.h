#pragma once
#include <Arduino.h>
#include <stdint.h>

// Over-the-air firmware updates, on request only.
//
// Nothing here runs by itself: the radio is switched on when the player taps
// CHECK FOR UPDATES (Settings > UPDATES) and off again as soon as the answer is
// in, so it costs no battery the rest of the time. The work happens on its own
// task; the screen reads nuStatus() each frame and never waits for the network.
//
// What is trusted, and what is not. The download may come over plain TLS without
// certificate checks (the board's clock is not reliable enough to judge dates),
// so the connection proves nothing. Everything is therefore signed: update.txt
// carries an ECDSA P-256 signature that only the release key can make, it states
// the firmware's SHA-256, and the firmware is written to the idle app slot and
// activated only if its hash matches. A wrong signature, a wrong hash, a layout
// the running table cannot hold, or a low battery stops it with the old firmware
// untouched. The save lives in other partitions and is never written.
//
// Wi-Fi name and password live in their own NVS namespace ("tpnet"), outside the
// save: they are not in EXPORT, so a backup never carries a password.

enum NuState : uint8_t {
  NU_IDLE = 0,
  NU_CONNECTING,    // joining the network
  NU_CHECKING,      // fetching and verifying update.txt
  NU_UP_TO_DATE,    // the newest version is the one running
  NU_AVAILABLE,     // a newer signed build exists (version in nuStatus().version)
  NU_DOWNLOADING,   // writing the new build to the idle slot
  NU_VERIFYING,     // hash check and activation
  NU_DONE,          // installed; restart to run it
  NU_ERROR,         // see nuStatus().error
  NU_PACKS_AVAILABLE,   // fork: the firmware is current but furniture packs on the card are out of date (nuStatus().packs)
  NU_PACKS_DONE,        // fork: the packs were downloaded and checked; the loop writes them to the card
  NU_TIME_DONE,         // fork: the server's clock was read (nuTimeTake())
};

enum NuError : uint8_t {
  NUE_NONE = 0,
  NUE_NO_CREDS,     // no Wi-Fi set up
  NUE_NO_SSID,      // the network was not found
  NUE_BAD_PASS,     // the router refused the password
  NUE_NO_NET,       // joined nothing in time
  NUE_SERVER,       // could not fetch from the update server
  NUE_BAD_SIG,      // signature missing or wrong: refused
  NUE_BAD_FORMAT,   // update.txt unreadable
  NUE_BAD_HASH,     // the download is not the file the manifest names
  NUE_WRITE,        // the idle slot could not be written
  NUE_BATTERY,      // too little charge to risk it
  NUE_LAYOUT,       // needs a USB install
  NUE_BUSY,         // the radio is in use (link play)
  NUE_TIMEOUT,      // the connection stalled
};

struct NuStatus {
  volatile NuState state;
  volatile NuError error;
  volatile uint32_t done, total;   // bytes, while downloading
  char version[16];                // the newer version, once known
  uint32_t bytes;                  // its size
  uint8_t packs;                   // fork: how many furniture packs want updating
};

// `fwVersion` is the running build's (FW_VERSION). battery: percent, or -1 if unknown.
void nuInit(const char *fwVersion, int (*batteryPct)(), bool (*charging)());
const NuStatus &nuStatus();
int nuLastHttp();                  // the last request's HTTP status (or a negative HTTPClient error), 0 before any; shown beside "cannot reach the server"
bool nuBusy();                     // a check or install is in flight

bool nuHaveCreds();
void nuSsid(char *out, size_t cap);
bool nuSetCreds(const char *ssid, const char *pass);
void nuClearCreds();

// The networks in range, so the player picks one instead of typing its name. The
// radio is on only while the scan runs (a few seconds) and off again before the
// list is shown. Strongest first, one entry per name, hidden networks left out.
#define NU_SCAN_MAX 16
#define NU_SCAN_RUNNING (-1)
#define NU_SCAN_NONE (-2)          // not started, failed, or the radio was busy
void nuScanStart();
int nuScanCount();                 // the count once finished; NU_SCAN_RUNNING / NU_SCAN_NONE otherwise
void nuScanGet(int i, char *ssid, size_t cap, int *rssi, bool *secure);
void nuScanEnd();                  // forget the list and make sure the radio is off

void nuCheck();                    // connect, fetch update.txt, verify, compare
void nuInstall();                  // connect, fetch, verify, download, write, activate
void nuCancel();                   // stop whatever is running and turn the radio off
void nuReset();                    // forget a finished result (back to IDLE)
bool nuMinBattery();               // enough charge to install

// fork (2026-12-29): the room's furniture packs, over the air.
// A release lists them in its signed manifest ("pack <file> <bytes> <sha256>"). The board only asks for a
// pack it already has on the card in an older build (`wanted`), checks the hash the signature vouches for,
// and then asks the room whether the file is the art THIS build wants (`fits`): a pack that would not be
// drawn is never written. The download is kept in memory; the main loop takes it with nuPackTake() and
// writes the card, so the network task never touches the SD.
void nuPackHooks(bool (*wanted)(const char *file), bool (*fits)(const char *file, const uint8_t *blob, size_t n));
// fork (2026-12-29): the clock. Every answer from the update server carries its time in the Date header; the
// radio reads it on any request. nuTimeSync() is a request made only for that (connect, one small GET, off
// again); nuTimeTake() hands over the UTC time it saw, once (0 if there is none, or it is more than ten
// minutes old), counted forward from when it was received.
void nuTimeSync();
uint32_t nuTimeTake();
void nuPacksGet();                 // connect, fetch the manifest, download and check every wanted pack
bool nuPackTake(char *file, size_t cap, uint8_t **blob, size_t *n);   // a checked pack waiting to be written; the caller frees blob

// Call from loop(): marks a freshly installed build as good once it has run for a
// few seconds. If it never gets there (a crash, a hang) the bootloader returns to
// the previous build at the next reset. Harmless on a build that was flashed over USB.
void nuBootHealthy(uint32_t nowMs);

// USB console: NETSET, NETSETX, NETURL, NETCLEAR, NETCHECK, NETINSTALL, NETSTATUS.
bool nuConsole(const String &line);
