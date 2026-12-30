#pragma once
// The part of the over-the-air updater that touches no hardware: reading the
// update manifest and comparing versions. Header-only, so the host tests can
// include it without a radio, a flash or a build-list change.
//
// The manifest is a small text file (update.txt) published beside the firmware,
// with a detached ECDSA P-256 / SHA-256 signature (update.txt.sig) over its exact
// bytes. Text rather than JSON so the board needs no parser library and a
// malformed file cannot be half-understood:
//
//   TPUPDATE 1
//   fw 5.3.0
//   fw_bytes 2455536
//   fw_sha256 <64 hex digits>
//   fw_url TamaPoke-5.3.0.bin        (a path is taken relative to the manifest)
//   layout 1
//   pack decor-burrow.bin 31054 <64 hex digits>      (any number, up to NU_PACKS_MAX: furniture art
//                                                      for the SD card, beside the manifest)
//
// Unknown lines are ignored, so a later release can add packs without breaking
// a board that only knows the firmware lines. Nothing here is trusted until the
// signature has been checked: netupdate.cpp verifies first and parses second.
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdlib.h>

#define NU_URL_MAX 200
// The partition layout an update was built for. A build can change code but not
// the table the bootloader already read, so a manifest for another layout must be
// refused and sent to the USB installer.
#define NU_LAYOUT 1
// One slot is 0x300000 bytes; nothing smaller than this is a TamaPoke build.
#define NU_FW_MAX 0x300000UL
#define NU_FW_MIN 200000UL

// A file for the SD card that a release ships beside the firmware (the room's furniture packs).
#define NU_PACKS_MAX 8
#define NU_PACK_NAME 32
#define NU_PACK_MAX_BYTES (1024UL * 1024UL)
struct NuPack {
  char file[NU_PACK_NAME];   // "decor-burrow.bin": no path, nothing but a-z 0-9 . -
  uint32_t bytes;
  uint8_t sha[32];
};

struct NuManifest {
  char fw[16];            // "5.3.0"
  uint32_t fwBytes;
  uint8_t fwSha[32];
  char fwUrl[NU_URL_MAX]; // as written; nuJoinUrl() makes it absolute
  uint16_t layout;
  uint8_t nPacks;
  NuPack packs[NU_PACKS_MAX];
};

inline int nuHexVal(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

// n bytes from 2n hex digits; false on anything else (odd length, stray character)
inline bool nuHexDecode(const char *s, size_t n, uint8_t *out) {
  if (strlen(s) != n * 2) return false;
  for (size_t i = 0; i < n; i++) {
    const int hi = nuHexVal(s[2 * i]), lo = nuHexVal(s[2 * i + 1]);
    if (hi < 0 || lo < 0) return false;
    out[i] = (uint8_t)(hi << 4 | lo);
  }
  return true;
}

// "5.10.0" > "5.9.9": numeric, field by field, up to four fields; a missing field is 0.
inline int nuVersionCmp(const char *a, const char *b) {
  for (int i = 0; i < 4; i++) {
    char *ea, *eb;
    const unsigned long x = strtoul(a, &ea, 10), y = strtoul(b, &eb, 10);
    if (x != y) return x < y ? -1 : 1;
    a = (*ea == '.') ? ea + 1 : ea;
    b = (*eb == '.') ? eb + 1 : eb;
  }
  return 0;
}

inline bool nuVersionOk(const char *v) {
  size_t n = strlen(v);
  if (n == 0 || n >= sizeof(((NuManifest *)0)->fw)) return false;
  bool digit = false;
  for (size_t i = 0; i < n; i++) {
    if (v[i] >= '0' && v[i] <= '9') digit = true;
    else if (v[i] != '.' || !digit) return false;   // "." must follow a digit: no ".5", no "5..1"
    else digit = false;
  }
  return digit;                                      // and must not end on a dot
}

// A pack's file name: lower-case letters, digits, '.' and '-' only, ending .bin, and never a path.
inline bool nuPackNameOk(const char *s) {
  const size_t n = strlen(s);
  if (n < 5 || n >= NU_PACK_NAME || strcmp(s + n - 4, ".bin") != 0 || s[0] == '.') return false;
  for (size_t i = 0; i < n; i++) {
    const char c = s[i];
    if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '-')) return false;
  }
  return !strstr(s, "..");
}

// Reads the manifest text. False unless every line this build needs is present
// and sane. `text` need not be NUL-terminated.
inline bool nuParseManifest(const char *text, size_t len, NuManifest *m) {
  memset(m, 0, sizeof(*m));
  bool head = false, gotFw = false, gotBytes = false, gotSha = false, gotUrl = false, gotLayout = false;
  size_t at = 0;
  bool first = true;
  while (at < len) {
    char line[NU_URL_MAX + 40];
    size_t n = 0;
    while (at < len && text[at] != '\n') {
      if (n + 1 < sizeof(line)) line[n++] = text[at];
      else return false;                             // a line this long is not ours
      at++;
    }
    at++;                                            // the newline
    while (n && (line[n - 1] == '\r' || line[n - 1] == ' ')) n--;
    line[n] = 0;
    if (!n) continue;
    for (size_t i = 0; i < n; i++)
      if ((unsigned char)line[i] < 0x20 || (unsigned char)line[i] > 0x7E) return false;
    if (first) {
      first = false;
      if (strcmp(line, "TPUPDATE 1") != 0) return false;
      head = true;
      continue;
    }
    char *sp = strchr(line, ' ');
    if (!sp) continue;
    *sp++ = 0;
    const char *key = line, *val = sp;
    if (!strcmp(key, "fw")) {
      if (!nuVersionOk(val)) return false;
      strcpy(m->fw, val);
      gotFw = true;
    } else if (!strcmp(key, "fw_bytes")) {
      char *end;
      const unsigned long b = strtoul(val, &end, 10);
      if (*end || b < NU_FW_MIN || b > NU_FW_MAX) return false;
      m->fwBytes = (uint32_t)b;
      gotBytes = true;
    } else if (!strcmp(key, "fw_sha256")) {
      if (!nuHexDecode(val, 32, m->fwSha)) return false;
      gotSha = true;
    } else if (!strcmp(key, "fw_url")) {
      if (!*val || strlen(val) >= NU_URL_MAX) return false;
      strcpy(m->fwUrl, val);
      gotUrl = true;
    } else if (!strcmp(key, "layout")) {
      char *end;
      const unsigned long l = strtoul(val, &end, 10);
      if (*end || l > 0xFFFF) return false;
      m->layout = (uint16_t)l;
      gotLayout = true;
    } else if (!strcmp(key, "pack")) {
      // "pack <file> <bytes> <sha256>". One that does not read right is skipped, never a reason to refuse
      // the firmware beside it: the packs are an extra.
      char *a = (char *)val, *b = a ? strchr(a, ' ') : nullptr;
      char *c = b ? strchr(b + 1, ' ') : nullptr;
      if (b && c && m->nPacks < NU_PACKS_MAX) {
        *b = 0; *c = 0;
        char *end;
        const unsigned long sz = strtoul(b + 1, &end, 10);
        NuPack &pk = m->packs[m->nPacks];
        if (nuPackNameOk(a) && !*end && b + 1 != end && sz > 0 && sz <= NU_PACK_MAX_BYTES && nuHexDecode(c + 1, 32, pk.sha)) {
          strcpy(pk.file, a);
          pk.bytes = (uint32_t)sz;
          m->nPacks++;
        }
      }
    }
  }
  return head && gotFw && gotBytes && gotSha && gotUrl && gotLayout;
}

// An absolute URL is kept; anything else is a file beside `base` (which ends in '/').
// False if the result would not fit.
inline bool nuJoinUrl(const char *base, const char *url, char *out, size_t cap) {
  const bool absolute = !strncmp(url, "https://", 8) || !strncmp(url, "http://", 7);
  const char *root = absolute ? "" : base;
  if (strlen(root) + strlen(url) + 1 > cap) return false;
  strcpy(out, root);
  strcat(out, url);
  return true;
}

// fork (2026-12-29): the server's clock. Every answer carries a "Date: Tue, 29 Dec 2026 20:08:21 GMT"
// header; the board reads it to set its own clock (Settings > DATE > SYNC). Returns seconds since 1970 (UTC),
// or 0 if it is not a date in that form -- a wrong answer here must never become a time, so anything that
// does not read exactly right (the day name is not checked, the rest is) is refused.
#include "datemath.h"
inline uint32_t nuParseHttpDate(const char *s) {
  if (!s) return 0;
  while (*s == ' ') s++;
  if (strlen(s) < 25) return 0;
  const char *p = strchr(s, ',');
  if (!p || p - s != 3) return 0;
  p++;
  while (*p == ' ') p++;
  char *e;
  const unsigned long day = strtoul(p, &e, 10);
  if (e == p || *e != ' ') return 0;
  p = e + 1;
  static const char *const MON = "JanFebMarAprMayJunJulAugSepOctNovDec";
  int mon = 0;
  for (int i = 0; i < 12; i++) if (!strncmp(p, MON + i * 3, 3)) { mon = i + 1; break; }
  if (!mon || p[3] != ' ') return 0;
  p += 4;
  const unsigned long year = strtoul(p, &e, 10);
  if (e - p != 4 || *e != ' ') return 0;
  p = e + 1;
  const unsigned long hh = strtoul(p, &e, 10);
  if (e - p != 2 || *e != ':') return 0;
  p = e + 1;
  const unsigned long mm = strtoul(p, &e, 10);
  if (e - p != 2 || *e != ':') return 0;
  p = e + 1;
  const unsigned long ss = strtoul(p, &e, 10);
  if (e - p != 2 || strncmp(e, " GMT", 4)) return 0;
  if (year < 2025 || year > 2105 || day < 1 || day > dmMonthDays((int32_t)year, (uint32_t)mon) || hh > 23 || mm > 59 || ss > 60) return 0;
  return dmEpoch((int32_t)year, (uint32_t)mon, (uint32_t)day, hh * 3600UL + mm * 60UL + (ss > 59 ? 59 : ss));
}
