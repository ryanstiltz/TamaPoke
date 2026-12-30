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
// The room fills the round screen. It is drawn on a ROOM_ART x ROOM_ART canvas
// at 2x (one art pixel = two screen pixels, the creature's own size), in
// FURN_TILE px tiles: ROOM_W x ROOM_H of them from (ROOM_X0, ROOM_FLOOR_Y -
// FURN_TILE). Row 0 is the wall (windows, posters, clocks), rows 1.. the
// floor. Only the tiles wholly inside the glass take furniture (roomUsable):
// the rest of the floor and wall still shows, out to the rim.
//
// Every piece has a layer:
//   FL_MAT    on the floor, under everything; mats do not overlap each other
//   FL_FURN   furniture; nothing else stands on its tiles, except ...
//   FL_SMALL  1x1 things (cushions, dolls, TVs): on a free floor tile, or on a
//             SURFACE (a desk, a table), one to a tile
//   FL_WALL   on the wall row; or (fork) a short one, not a window, hung on
//             the trim below it (y = ROOM_TRIM_ROW), so a column can have two;
//             a door, standing on the floor's line there
//   FL_PAPER / FL_TRIM / FL_GROUND  the wallpaper, the trim along the wall's
//             foot and the floor: applied, not placed
//
// A "kind" names what is placed: a catalogue index (FURN_*), or FURN_DOLL |
// dex for a doll of a species. You own a doll of every species in the line of
// a creature you raised from an egg to its farewell (Pet::dexDoll);
// everything else is counted (duplicates stack) and the room places at most
// what you own.

class Pet;
struct PartyMon;

#define ROOM_W 9
#define ROOM_H 6
#define ROOM_ART 233            // the canvas, in art pixels (drawn at 2x)
#define ROOM_X0 8               // column 0's left edge
#define ROOM_FLOOR_Y 70         // where the wall meets the floor (row 1's top)
// fork (2026-12-28): was 24. Pieces in the room at once (wallpaper, trim and floor aside).
// Bounded by the edit masks (uint64_t, one bit a piece) and by the wire: a visit sends the
// profile (MEET_PROFILE_WIRE) and the room (7 + 4 a piece) in one MEET_MAX_PAYLOAD packet.
// An older build refuses a room of more than 24, so a visit to or from one needs a room
// that old build can hold.
#define ROOM_MAX 36
#define FURN_DOLL 0x8000        // kind = FURN_DOLL | dex
#define FURN_NONE 0xFFFF

struct RoomItem { uint16_t kind; uint8_t x, y; };
struct Room {
  uint16_t wall = 0, trim = 0, floor = 0;   // catalogue entries
  uint8_t n = 0;
  RoomItem item[ROOM_MAX];
};

// A tile's top-left on the art canvas (row 0's is the wall's).
inline int roomTileX(int x) { return ROOM_X0 + x * FURN_TILE; }
inline int roomTileY(int y) { return ROOM_FLOOR_Y + (y - 1) * FURN_TILE; }
// Wholly inside the round glass (and clear of the controls along the bottom).
bool roomUsable(int x, int y);
// fork: the trim's spots, under the wall row's: a wall piece's y there
#define ROOM_TRIM_ROW 64
inline bool roomSpotUsable(int x, int y) { return roomUsable(x, y == ROOM_TRIM_ROW ? 0 : y); }

// ---- what a kind is
bool furnValid(uint16_t kind);            // a catalogue entry, or a doll of a real species
inline bool furnIsDoll(uint16_t kind) { return (kind & FURN_DOLL) && kind != FURN_NONE; }
inline int16_t furnDollDex(uint16_t kind) { return (int16_t)(kind & 0x7FFF); }
uint8_t furnCat(uint16_t kind);
uint8_t furnLayer(uint16_t kind);
uint8_t furnW(uint16_t kind);
uint8_t furnH(uint16_t kind);
uint8_t furnLift(uint16_t kind);          // a surface's height in art px; 0: not a surface
bool furnHidden(uint16_t kind);           // fork: out of the picker (FURN_HIDE); a room that has one keeps it
bool furnListed(uint16_t kind);           // fork: the picker offers it (not hidden; a pack piece only with its picture; a theme only with its file)
uint8_t furnDecor(uint16_t kind);         // fork: the decor pack it belongs to (roomart.h; 0 = Core, and every doll)
bool roomPackWanted(const char *file);   // fork: OTA hook: that pack is not ready on the card (an older build's, damaged, or not there: a set to offer)
bool roomPackFits(const char *file, const uint8_t *blob, size_t n);   // fork: OTA hook: that is exactly the art this build draws for the pack
bool roomPacksStale();                    // fork: a furniture pack on the card is a good file of an older build (not drawn: update it)
bool furnDecorOn(uint16_t kind);          // fork: that pack's file is on the card (Core and dolls: always)
bool furnTrimOk(uint16_t kind);           // fork: a wall piece that hangs on the trim (short enough, not a window)
int furnTrimDy(uint16_t kind);            // fork: how far down its box goes to hang there
bool furnWallRows(uint16_t kind, int *top, int *bottom);   // fork: a wall piece's picture's rows in its box
bool roomOnTrim(int i);                   // fork: room piece i hangs on the trim
inline bool furnSurface(uint16_t kind) { return furnLift(kind) > 0; }
inline bool furnApplied(uint16_t kind) {  // the wallpaper, trim or floor
  const uint8_t l = furnLayer(kind);
  return l == FL_PAPER || l == FL_TRIM || l == FL_GROUND;
}
// "RED ARMCHAIR"; a doll is "<SPECIES> DOLL". Names are proper nouns, English
// in every language, like the bag's item names.
const char *furnName(uint16_t kind, char *buf, size_t n);

// ---- state
bool roomBindPet(const Pet *p);   // whose dex, badges, streak... (unbound: none)
void roomBegin();                 // setup(): read NVS (re-read: the tests' reload)
// setup(), BEFORE roomBegin(): a save from before dolls were earned by farewells
// (pet.dollsKnown false) is credited once -- the line of every party and box
// creature that said its farewell and came from an egg (a wild catch never
// earns dolls), the live creature likewise, and every
// doll already standing in the room, so loading it does not drop them.
class Party;
void dollsMigrate(Pet &pet, const Party &party);
void roomClearAll();              // tests, and the game reset
const Room &room();
// fork: a friend's room, drawn read-only in place of the player's (see meet.h). nullptr ends it.
void roomVisitSet(const Room *r);
bool roomVisiting();
const Room &roomOwn();           // the player's own room, even while a friend's is shown
// A room as it travels (7 + 4n bytes), and back, VALIDATED: false if it cannot be a room.
size_t roomToBytes(const Room &r, uint8_t *out);
bool roomFromBytes(const uint8_t *b, size_t len, Room *out);
#define ROOM_WIRE_MAX (7 + 4 * ROOM_MAX)
uint32_t roomRevision();          // changes whenever the room does (the screen's cache)

uint8_t furnOwned(uint16_t kind);   // a doll: 1 if a farewell earned it
uint8_t furnPlaced(uint16_t kind);
inline uint8_t furnFree(uint16_t kind) {
  const uint8_t o = furnOwned(kind), p = furnPlaced(kind);
  return o > p ? o - p : 0;
}
void furnGive(uint16_t entry, uint8_t n = 1);   // saved

// ---- editing (each saves on success)
enum RoomFit : uint8_t {
  RF_OK = 0,
  RF_OUT,         // off the room, outside the glass, or the wrong row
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
// ---- stacking (fork, 2026-12-28): what can stand on what, for the editor and the picker
// A small piece (cushion, doll, lamp, TV...) stands on a free floor tile or on a
// SURFACE (a desk, a table), one to a tile. These say where a surface still has room.
inline bool furnStackable(uint16_t kind) { return furnLayer(kind) == FL_SMALL; }
int roomSurfaceAt(int x, int y);          // the surface piece (desk, table) covering a tile, -1 if none
bool roomSpotFree(int x, int y);          // a surface covers it and nothing stands on it
uint8_t roomFreeSpots(int i);             // how many of piece i's tiles are free (0 if it is no surface)
// Moves piece i; anything standing on it (a desk's dolls) goes with it.
uint8_t roomMove(int i, int x, int y);
bool roomStore(int i);              // back to the box, with anything standing on it
bool roomApply(uint16_t entry);     // an owned wallpaper, trim or floor
// The nearest top-left for `kind` to a tapped tile that is on the room (a
// poster tapped on the floor goes up to the wall above it).
bool roomSnap(uint16_t kind, int tx, int ty, int *x, int *y);

// ---- rewards
// Furniture is won by playing: the starter room, gym badges, champions, the
// care streak, the Battle Tower, the weekly challenge, rematches, medals, the
// dex, eggs hatched and Adventure trips (ROOM_REWARD in room.cpp). Each is
// paid once, and an old save is paid for everything it has already done. The
// first payment also furnishes an empty room with the starter pieces. Returns
// how many pieces were newly given; `last` (if given) is the last of them.
uint8_t roomCheckRewards(uint16_t *last = nullptr);
// What earns a piece: the first unpaid reward row that pays it, where the
// player stands on it now (have) and what it takes (need). For the picker's
// collection: a piece you do not have yet says how to get it. False if no row
// is left to pay it (you have it, or a doll).
enum RoomRewardSrc : uint8_t { RW_START, RW_BADGES, RW_CHAMP, RW_STREAK, RW_TOWER, RW_WEEKLY,
                               RW_REMATCH, RW_MEDALS, RW_DEX, RW_TRIPS, RW_HATCHED,
                               RW_FOUND };   // fork: a themed set's piece, only found on trips (region = the site)
struct RoomHow { uint8_t src, region; bool hard; uint16_t need, have; };
bool roomHow(uint16_t entry, RoomHow *how);
uint8_t roomRewardCount();          // the table's size, for the tests
bool roomRewardPaid(uint8_t i);
uint16_t roomRewardEntry(uint8_t i);
uint8_t roomRewardSrc(uint8_t i);    // fork: RoomRewardSrc (the Mart sells no trophies)

// ---- found on an Adventure (fork)
// A long trip now and then brings back a piece (adventure.h: advFurnPct). Each
// destination has its own pieces, the kind of thing found there (the coast's
// wicker and waves, the forest's plants and mushrooms, the volcano's torches
// and crystals, the mountain's maps and stone, the snowfield's navy and
// white): one you do not have yet if there is one left, else another of
// them. The same pieces are still won the usual way; one found early is
// simply yours sooner, and the reward pays a second.
uint8_t roomTripPool(uint8_t site, const uint16_t **out);   // a destination's pieces
// The themed sets (fork): each found at one place; a place may have several,
// brought one at a time (roomTripTheme: the one under way).
uint8_t roomThemeCount();
uint8_t roomThemeSite(uint8_t t);
uint8_t roomThemePieces(uint8_t t, const uint16_t **out);
uint8_t roomThemeOwned(uint8_t t);
void roomSetTripDay(uint32_t day);                              // fork: the clock's day number; a place with several sets brings one a day
uint8_t roomTripThemeIdx(uint8_t site);                       // 0xFF: the place has none
uint8_t roomTripTheme(uint8_t site, const uint16_t **out);  // the set under way there (0 pieces: none)
uint8_t roomTripThemeOwned(uint8_t site);                     // how many of it you have
#define ROOM_THEME_SIGN 3   // the set's piece that stands for it (palm, door, brazier, arch window, snowman)
uint16_t roomTripPiece(uint8_t site, uint32_t roll);          // FURN_NONE for a bad site

// ---- the party in the room
// Besides the creature you look after, up to ROOM_GUESTS of the party spend the
// day in the room. A pinned one is always there; any place left is filled each
// day by a different draw from the rest of the party (the same all day, with no
// save: it is worked out from the day and the party). Pins name a creature by
// its print (partyPrint), so moving it in the party, or out to the box and
// back, keeps it pinned; a pin whose creature has left the party just waits.
#define ROOM_GUESTS 2
uint32_t partyPrint(const PartyMon &m);   // never 0 for a real creature
bool roomPinned(uint32_t print);
// Pins or unpins. False (nothing changed) when pinning a third.
bool roomTogglePin(uint32_t print);
// Today's guests: party slot indices into out[], pinned ones first; returns
// how many (0..ROOM_GUESTS).
uint8_t roomGuests(const PartyMon *slots, uint8_t n, uint32_t day, uint8_t out[ROOM_GUESTS]);
