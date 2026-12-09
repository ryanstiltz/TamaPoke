#pragma once
#include <Arduino.h>
#include "room_art.h"

// The trainer's room (fork): a top-down room to furnish, with furniture won by
// playing. This fork's own design, inspired by the GBA-era bedroom and secret
// base; the art and the catalogue are in room_art.h (tools/gen_room_art.py).
//
// GAME LOGIC ONLY: no gfx, no SD, no touch -- this links into the headless
// tests next to pet.cpp. The screen is the sketch's (renderRoom).
//
// The room is ROOM_W x ROOM_H tiles. Row 0 is the wall (posters, windows,
// clocks); rows 1.. are the floor. Every piece has a layer:
//   FL_MAT    on the floor, under everything; mats do not overlap each other
//   FL_FURN   furniture; nothing else stands on its tiles, except ...
//   FL_SMALL  1x1 things (cushions, dolls, trophies): on a free floor tile, or
//             on a SURFACE (a desk), one to a tile
//   FL_WALL   on the wall row only
//   FL_PAPER / FL_GROUND  the wallpaper and the floor: applied, not placed
//
// A "kind" names what is placed: a catalogue index (FURN_*), or FURN_DOLL |
// dex for a doll of a species. You own a doll of every species in your dex;
// everything else is counted (duplicates stack) and the room places at most
// what you own.

class Pet;

#define ROOM_W 9
#define ROOM_H 8
#define ROOM_MAX 20             // pieces in the room at once (the wallpaper and floor aside)
#define FURN_DOLL 0x8000        // kind = FURN_DOLL | dex
#define FURN_NONE 0xFFFF

struct RoomItem { uint16_t kind; uint8_t x, y; };
struct Room {
  uint16_t wall = 0, floor = 0;   // catalogue entries (FC_WALL / FC_FLOOR)
  uint8_t n = 0;
  RoomItem item[ROOM_MAX];
};

// ---- what a kind is
bool furnValid(uint16_t kind);            // a catalogue entry, or a doll of a real species
inline bool furnIsDoll(uint16_t kind) { return (kind & FURN_DOLL) && kind != FURN_NONE; }
inline int16_t furnDollDex(uint16_t kind) { return (int16_t)(kind & 0x7FFF); }
uint8_t furnCat(uint16_t kind);
uint8_t furnLayer(uint16_t kind);
uint8_t furnW(uint16_t kind);
uint8_t furnH(uint16_t kind);
bool furnSurface(uint16_t kind);
// "RED CHAIR"; a doll is "<SPECIES> DOLL". Names are proper nouns, English in
// every language, like the bag's item names.
const char *furnName(uint16_t kind, char *buf, size_t n);

// ---- state
bool roomBindPet(const Pet *p);   // whose dex, badges, streak... (unbound: none)
void roomBegin();                 // setup(): read NVS (re-read: the tests' reload)
void roomClearAll();              // tests, and the game reset
const Room &room();

uint8_t furnOwned(uint16_t kind);   // a doll: 1 if the species is in the dex
uint8_t furnPlaced(uint16_t kind);
inline uint8_t furnFree(uint16_t kind) {
  const uint8_t o = furnOwned(kind), p = furnPlaced(kind);
  return o > p ? o - p : 0;
}
void furnGive(uint16_t entry, uint8_t n = 1);   // saved

// ---- editing (each saves on success)
enum RoomFit : uint8_t {
  RF_OK = 0,
  RF_OUT,         // off the room, or the wrong row (a poster on the floor)
  RF_OVERLAP,     // something is in the way
  RF_FULL,        // ROOM_MAX pieces already
  RF_NONE_LEFT,   // you have none of it left to place
  RF_INVALID,
};
uint8_t roomCanPlace(uint16_t kind, int x, int y);
uint8_t roomPlace(uint16_t kind, int x, int y);
// The piece the player means at a tile: a small thing over the desk under it,
// the desk over the mat. -1 if none.
int roomItemAt(int x, int y);
// Moves piece i; anything standing on it (a desk's dolls) goes with it.
uint8_t roomMove(int i, int x, int y);
bool roomStore(int i);              // back to the box, with anything standing on it
bool roomSetWall(uint16_t entry);   // an owned FC_WALL entry
bool roomSetFloor(uint16_t entry);  // an owned FC_FLOOR entry
// The nearest legal top-left for `kind` to a tapped tile (a poster tapped on
// the floor goes up to the wall above it). False if none in that column.
bool roomSnap(uint16_t kind, int tx, int ty, int *x, int *y);

// ---- rewards
// Furniture is won by playing: the starter kit, gym badges, champions, the care
// streak, the Battle Tower, the weekly challenge, rematches, medals, the dex
// and Adventure trips (ROOM_REWARD in room.cpp). Each is paid once, and an
// old save is paid for everything it has already done. Returns how many
// pieces were newly given; `last` (if given) is the last of them.
uint8_t roomCheckRewards(uint16_t *last = nullptr);
uint8_t roomRewardCount();          // the table's size, for the tests
bool roomRewardPaid(uint8_t i);
uint16_t roomRewardEntry(uint8_t i);
