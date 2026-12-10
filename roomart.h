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
// The file: "TPRA", u16 version (1), u16 0, u32 art bytes, u32 CRC-32 of the
// art, then the art. It must be the art THIS firmware was built with
// (FURN_ART_BYTES, FURN_ART_CRC in room_art.h): a picture is found by its
// offset, so another build's file would draw the wrong pixels.

#define ROOM_ART_PATH "/room/furniture.bin"
#define ROOM_ART_DIR "/room"
#define ROOM_ART_HDR 16
#define ROOM_ART_VERSION 1

enum RoomArtState : uint8_t { RA_MISSING = 0, RA_OLD, RA_BAD, RA_READY };

// What a file's bytes are, against the art this firmware wants. RA_OLD: a
// well-formed file for some other build; RA_BAD: not one at all, or damaged.
inline RoomArtState roomArtCheck(const uint8_t *b, size_t n, uint32_t wantBytes, uint32_t wantCrc) {
  if (!b || n < ROOM_ART_HDR || memcmp(b, "TPRA", 4) != 0) return RA_BAD;
  uint16_t ver;
  uint32_t bytes, crc;
  memcpy(&ver, b + 4, 2);
  memcpy(&bytes, b + 8, 4);
  memcpy(&crc, b + 12, 4);
  if (ver != ROOM_ART_VERSION || (size_t)ROOM_ART_HDR + bytes != n) return RA_BAD;
  if (crc32Update(0, b + ROOM_ART_HDR, bytes) != crc) return RA_BAD;   // damaged on the way
  if (bytes != wantBytes || crc != wantCrc) return RA_OLD;
  return RA_READY;
}

// The art in PSRAM (the file's, past its header), or null: nothing to draw.
extern const uint8_t *gFurnArt;
extern uint8_t gRoomArtState;   // RoomArtState
inline bool roomArtReady() { return gFurnArt != nullptr; }

// Take a whole file read into a malloc'd buffer: kept if it is good (the old
// one freed), freed if not (the old one kept: a bad copy never takes away a
// good one). room.cpp.
RoomArtState roomArtAdopt(uint8_t *blob, size_t n);
// Let go of the art: no card, or (tests) to see the room without it.
void roomArtForget(uint8_t state = RA_MISSING);
// (Re)read the card's file: sdmon.cpp on the board, host_impl.cpp in the emulator.
bool roomArtLoad();
