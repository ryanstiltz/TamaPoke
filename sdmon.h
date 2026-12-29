#pragma once
#include <Arduino.h>

// Sprite animado TPK1 (formato heredado, camino de respaldo). El proyecto usa
// PMD/TPK2 (PmdMon) para todo; esta ruta queda inactiva si no hay NNN.bin en la SD.
// Los datos indexados viven en PSRAM; la paleta es RGB565.
struct SdMon {
  bool loaded = false;
  uint16_t w = 0, h = 0, frames = 0, frameMs = 100;
  uint8_t scale = 2;       // factor de zoom entero al dibujar
  uint16_t palCount = 0;
  uint16_t pal[256];
  uint8_t *data = nullptr;  // frames * w * h indices (0xFF = transparente)

  bool load(int16_t dexNum, bool shiny = false);
  void unload();
};

// acciones de los sprites PMD (formato TPK2)
enum : uint8_t {
  PMD_IDLE = 0, PMD_WALKL, PMD_WALKR, PMD_SLEEP, PMD_EAT, PMD_HURT,
  PMD_ATTACK, PMD_POSE, PMD_HOP, PMD_NOD, PMD_BREATH, PMD_SIT,
  PMD_NACTS
};

struct PmdAct {
  uint8_t w = 0, h = 0, frames = 0;
  uint8_t base = 0;  // fila+1 del pixel mas bajo (anclar por los pies, no el lienzo)
  uint8_t top = 0, left = 0, right = 0;   // fork: the body's first row and its columns, over every frame (pmdscale.h)
  uint16_t ms[24];
  const uint8_t *data = nullptr;  // frames * w * h en el blob
};

// Where the creature is in its frames (fork): the lowest row it ever reaches (base: it is anchored by
// the feet), its highest row and its leftmost and rightmost columns, over every frame. Shared by the
// board's loader and the emulator's, so the size it is drawn at is the same in both (pmdscale.h).
inline void pmdMeasure(PmdAct &a) {
  uint8_t base = 1, top = a.h, left = a.w, right = 0;
  for (uint8_t f = 0; f < a.frames; f++) {
    const uint8_t *fr = a.data + (uint32_t)f * a.w * a.h;
    for (int r = a.h - 1; r >= 0; r--) {
      bool any = false;
      for (int c = 0; c < a.w && !any; c++) if (fr[r * a.w + c] != 0xFF) any = true;
      if (any) { if (r + 1 > base) base = (uint8_t)(r + 1); break; }
    }
    for (int r = 0; r < a.h; r++) {
      int c0 = -1, c1 = -1;
      for (int c = 0; c < a.w; c++) if (fr[r * a.w + c] != 0xFF) { if (c0 < 0) c0 = c; c1 = c; }
      if (c0 < 0) continue;
      if (r < top) top = (uint8_t)r;
      if (c0 < left) left = (uint8_t)c0;
      if (c1 > right) right = (uint8_t)c1;
    }
  }
  a.base = base;
  a.top = top < base ? top : 0;
  a.left = left;
  a.right = right >= left ? right : (uint8_t)(a.w ? a.w - 1 : 0);
}


// sprite PMD multi-accion cargado de la SD a PSRAM
struct PmdMon {
  bool loaded = false;
  // WHICH species is actually in here. It exists so a test can prove the file
  // that got opened matches the dex that was asked for: dexNum was a uint8_t,
  // so every species past 255 wrapped -- 258 MARSHTOMP loaded p002.bin and a
  // Hoenn creature appeared on screen as IVYSAUR.
  int16_t dex = 0;
  uint16_t palCount = 0;
  uint16_t pal[256];
  uint8_t *blob = nullptr;
  PmdAct acts[PMD_NACTS];

  bool load(int16_t dexNum, bool shiny = false);
  void unload();
  bool has(uint8_t a) const { return loaded && a < PMD_NACTS && acts[a].frames > 0; }
};

// miniaturas de la galeria (thumbs.bin entero en PSRAM)
struct SdThumbs {
  bool loaded = false;
  uint8_t *data = nullptr;
  uint16_t count = 0;
  bool load();  // replaces what is loaded only if the new file reads back whole
  const uint8_t *get(int16_t dex) const;  // blob: w,h,palCount,pal[],idx[]
};
extern SdThumbs thumbs;

// Mounts the SD (SDMMC 1-bit), true if a card is usable. A card that will not mount
// is formatted ONLY when asked: the console's SD MOUNT FORMAT, which the web
// installer sends after the player confirms. It used to format any such card.
bool sdBegin(bool formatIfUnreadable = false);
bool sdLoadCry(int16_t dexNum, uint8_t **outBuf, uint32_t *outLen);
// Narrows gRegionArt to the packs actually present. `verbose` logs one line per
// region, which is what the boot report wants; the runtime rescan passes false so
// its output cannot interleave with the PUT transfer protocol the host is parsing.
void sdScanRegionArt(bool verbose = true);
bool sdSerialCommand(const String &line);  // Handles USB PUT/SUM/LS/PACK/SD commands.
extern bool sdReady;
extern bool sdDirty;  // true tras recibir archivos: recargar sprite
// thumbs.bin is read once at boot, so a new copy over PUT waits on this for loop().
extern bool sdThumbsDirty;
extern bool sdRoomArtDirty;   // fork: the room's art arrived; roomArtLoad() when the transfer is over
// A region's pack can arrive AFTER the card was mounted -- the web installer
// streams it over PUT into the running firmware -- and gRegionArt was computed
// once in sdBegin(). Without this the region stayed locked reading NEEDS PACK
// until the board was rebooted, which looked exactly like the download failing.
// The main loop rescans when this is set; the transfer itself is never delayed.
extern bool sdArtDirty;
// millis() when the last PUT finished, 0 once its pack commits. While recent, the
// sketch's transferMode() stands the game aside so the board spends its time on the card.
extern uint32_t sdTransferAt;
extern uint16_t sdTransferFiles;   // files received in the current transfer
#define SD_TRANSFER_IDLE_MS 3000
#define PACK_CRIES_INDEX 99
#define PACK_DECOR_BASE 100   // fork: a decor pack d (1..) is pack 100 + d; Core's art is not a pack the installer lists
