#pragma once
#include <stdint.h>

// The room's drawing types (fork), in a header so the sketch's generated
// prototypes can see them. See renderRoom in TamaPoke.ino.

// Where art pixels go: a buffer of w x h screen pixels, `s` of them an art
// pixel, art (0, 0) at screen (ox, oy), nothing outside the clip.
struct RoomDst {
  uint16_t *p; int w, h, s, ox, oy;
  int cx0, cy0, cx1, cy1;
};

// A doll's thumbnail, trimmed to what is drawn.
struct DollArt { const uint8_t *pal, *idx; int w, x0, y0, x1, y1; };

// A creature living in the room: the one you look after, or a party member
// spending the day there. See "who lives here" in TamaPoke.ino.
struct RoomActor {
  int8_t who;            // -1: the creature you look after; 0..: a party slot
  int8_t pm;             // its sprite: roomPmd[pm]; -1: the main one (pmd)
  uint32_t print;        // a party member's partyPrint; 0 for yours
  int16_t dex;
  uint8_t shiny;
  float x, y;            // its feet, on the art canvas
  float gx, gy;          // where it is gliding to (onto a seat, or off one)
  int8_t tx, ty;         // the floor tile it stands on, or steps back down to
  int8_t path[16][2];    // the tiles still to walk
  uint8_t plen, pi;
  int8_t seat, seatN;    // the piece it is going to or is on, and which place
  uint8_t mode, act;
  bool left;             // facing
  uint32_t t0, until;    // its animation's start, and when this mode is up
};
// A path's goal: does tile (x, y) do?
typedef bool (*RoomGoal)(int x, int y, int arg);
