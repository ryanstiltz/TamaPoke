#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "crc32.h"

// The room's furniture pictures (fork) live on the SD card, not in the
// firmware: /room/furniture.bin, 120-odd KB the program space is better spent
// on. tools/gen_room_art.py writes it beside room_art.h (and a copy for the web
// installer); tools/send_sd.py or the installer puts it on the card. Without a
// good copy the room is not there: its screen says what to do, and nothing
// else draws furniture. Rewards are still won and kept; they wait for the art.
//
// The file: "TPRA", u16 version (1), u16 pack, u32 art bytes, u32 CRC-32 of the
// art, then the art. It must be the art THIS firmware was built with
// (FURN_ART_BYTES, FURN_ART_CRC in room_art.h): a picture is found by its
// offset, so another build's file would draw the wrong pixels.
//
// DECOR PACKS (fork): the art is split by theme, one such file each. Pack 0 is
// CORE (/room/furniture.bin, the file above, always wanted); the others are
// themes (/room/decor-<name>.bin) a person may leave off the card, and then
// get none of that theme's furniture: not offered, not found, not drawn. What
// they own stays in the save; the pieces come back when the file does. Which
// piece is in which pack is FURN_ENTRY_DECOR, and what each file must be is
// FURN_DECOR, both in room_art.h.

#define ROOM_ART_PATH "/room/furniture.bin"
#define ROOM_ART_DIR "/room"
#define ROOM_ART_HDR 16
#define ROOM_ART_VERSION 1

enum RoomArtState : uint8_t { RA_MISSING = 0, RA_OLD, RA_BAD, RA_READY };

// What a file's bytes are, against the art this firmware wants. RA_OLD: a
// well-formed file for some other build; RA_BAD: not one at all, or damaged.
inline RoomArtState roomArtCheck(const uint8_t *b, size_t n, uint32_t wantBytes, uint32_t wantCrc, uint16_t wantPack = 0) {
  if (!b || n < ROOM_ART_HDR || memcmp(b, "TPRA", 4) != 0) return RA_BAD;
  uint16_t ver, pk;
  uint32_t bytes, crc;
  memcpy(&ver, b + 4, 2);
  memcpy(&pk, b + 6, 2);
  memcpy(&bytes, b + 8, 4);
  memcpy(&crc, b + 12, 4);
  if (ver != ROOM_ART_VERSION || pk != wantPack || (size_t)ROOM_ART_HDR + bytes != n) return RA_BAD;   // a theme's file in Core's place is not Core's
  if (crc32Update(0, b + ROOM_ART_HDR, bytes) != crc) return RA_BAD;   // damaged on the way
  if (bytes != wantBytes || crc != wantCrc) return RA_OLD;
  return RA_READY;
}

// The art in PSRAM (the file's, past its header), or null: nothing to draw.
// gFurnArt is Core's; gDecorArt[pack] is each pack's (gDecorArt[0] == gFurnArt).
#define ROOM_DECOR_MAX 8
extern const uint8_t *gFurnArt;
extern const uint8_t *gDecorArt[ROOM_DECOR_MAX];
extern uint8_t gRoomArtState;   // Core's RoomArtState
extern uint8_t gDecorState[ROOM_DECOR_MAX];   // each pack's
// Which packs are on the card (a bit each; Core's is its art being ready).
// Everything is "there" until a card has been read, so a host test that never
// reads one sees the whole catalogue; the board and the emulator read it at boot.
extern uint8_t gDecorHave;
inline bool roomArtReady() { return gFurnArt != nullptr; }
inline bool roomDecorReady(uint8_t pack) { return pack < ROOM_DECOR_MAX && gDecorArt[pack] != nullptr; }
// A pack, as the room sees it: Core always, a theme only with its file.
inline bool decorOn(uint8_t pack) { return pack == 0 || (pack < ROOM_DECOR_MAX && ((gDecorHave >> pack) & 1)); }

// Take a whole file read into a malloc'd buffer: kept if it is good (the old
// one freed), freed if not (the old one kept: a bad copy never takes away a
// good one). room.cpp.
RoomArtState roomArtAdopt(uint8_t *blob, size_t n);                       // Core's
RoomArtState roomDecorAdopt(uint8_t pack, uint8_t *blob, size_t n);       // any pack's, the same rules
// Let go of the art: no card, or (tests) to see the room without it. All of it.
void roomArtForget(uint8_t state = RA_MISSING);
// One pack's, because its file is gone (it was removed from the card).
void roomDecorForget(uint8_t pack, uint8_t state = RA_MISSING);
// (Re)read the card's files, Core's and every theme's: sdmon.cpp on the board,
// host_impl.cpp in the emulator. True when Core's is good.
bool roomArtLoad();
// Write one pack's file (a download that room.cpp's roomPackFits() accepted) to the card's room folder, then
// have the loop re-read it: sdmon.cpp on the board, host_impl.cpp in the emulator.
bool roomPackFileWrite(const char *file, const uint8_t *blob, size_t n);

// ---- pack pictures (fork): /room/packart.bin, optional ----
// Pictures from furniture packs the player owns, built on their own computer
// by tools/gen_room_pack.py and copied to the card: never part of this repo or
// the web installer (the packs' licences). With the file, a piece it has a
// picture for draws that picture instead of ours (and a FURN_PACK piece is
// offered at all); without it, or with a bad one, everything is ours. A
// catalogue entry keeps its meaning forever (append-only), so the file does
// not have to match the build: entries it does not know are skipped.
//
// The file: "TPRS", u16 version (1), u16 count, u32 payload bytes, u32 CRC-32
// of the payload. The payload: count records of ROOM_PACK_REC bytes
//   u16 entry, u8 w, u8 h, i8 dx, i8 dy (where the picture sits in the piece's
//   box), u8 lift (255: the shape's), u8 seatY (255: the shape's), u16 sky
//   (palette indices that darken at night), u16 0, u16 pal[16] (RGB565, 0 is
//   clear), u32 offset of the pixels from the payload's start
// then the pixels: 4 bits each, high nibble first, rows padded to even widths.
#define ROOM_PACK_PATH "/room/packart.bin"
#define ROOM_PACK_HDR 16
#define ROOM_PACK_VERSION 1
#define ROOM_PACK_REC 48

struct RoomSkin {
  uint8_t w, h;
  int8_t dx, dy;
  uint8_t lift, seatY;
  uint16_t sky;
  uint16_t pal[16];
  const uint8_t *px;
};

// The records a file holds, or -1 if it is not one (or is damaged). Nothing is
// kept: room.cpp's roomPackAdopt() does that.
inline int roomPackCheck(const uint8_t *b, size_t n) {
  if (!b || n < ROOM_PACK_HDR || memcmp(b, "TPRS", 4) != 0) return -1;
  uint16_t ver, count;
  uint32_t bytes, crc;
  memcpy(&ver, b + 4, 2);
  memcpy(&count, b + 6, 2);
  memcpy(&bytes, b + 8, 4);
  memcpy(&crc, b + 12, 4);
  if (ver != ROOM_PACK_VERSION || (size_t)ROOM_PACK_HDR + bytes != n) return -1;
  if ((size_t)count * ROOM_PACK_REC > bytes) return -1;
  if (crc32Update(0, b + ROOM_PACK_HDR, bytes) != crc) return -1;
  return count;
}
// Take a whole file read into a malloc'd buffer: the pieces with a picture,
// kept (the old file freed); 0 and freed if it is no good (the old one kept).
uint16_t roomPackAdopt(uint8_t *blob, size_t n);
void roomPackForget();
uint16_t roomPackCount();                 // pieces with a pack picture now
const RoomSkin *roomSkin(uint16_t kind);   // a piece's pack picture, or null: ours
// (Re)read the card's file (sdmon.cpp on the board, host_impl.cpp in the emulator).
bool roomPackLoad();

// A piece's picture as drawn (TamaPoke.ino's furnPic()): the pack's, or ours.
// w x h, sitting at (ox, oy) in the piece's box (a pack picture may be another
// size than the box, and pokes out of it). Here, not in the .ino: the Arduino
// build declares the .ino's functions before anything the .ino defines.
struct FurnShape;
struct FurnPic { const FurnShape *sh; const RoomSkin *sk; int w, h, ox, oy; };
