// How big the pet is drawn (fork, 2026-12-29): a size that follows the species' real height, not the
// way its sprite happens to be framed. Before this, drawn size had no relation to real size (the
// correlation across the dex was 0.07) and MEWTWO came out smaller than PIKACHU.
#include "Arduino.h"
#include "Arduino_GFX_Library.h"
#include "Preferences.h"
#include "pet.h"
#include "party.h"
#include "sdmon.h"
#include "pmdscale.h"
#include <cstdio>
#include <cmath>
#include <vector>
#include <sys/stat.h>
uint32_t g_seed=7; FakeSerial Serial; FakeESP ESP; FakeWire Wire;
volatile int g_touchX=0,g_touchY=0; volatile bool g_touchDown=false;
uint32_t millis(){return 0;}
void FakeESP::restart(){exit(0);}
int FakeSerial::available(){return 0;} String FakeSerial::readStringUntil(char){return String("");}
void emuSetSpriteDir(const char *);
static int bad=0;
static void ck(bool ok,const char*w){printf("%s  %s\n",ok?"PASS":"FAIL",w); if(!ok)bad++;}

// drawn body height of a measured idle body at the zoom the rule picks (the old rule when it gives none)
static int drawnH(int16_t dex, const PmdBody &b, uint8_t maxS = 5) {
  const uint16_t pct = pmdZoomFor(dex, b, maxS);
  if (pct) return (b.base - b.top) * pct / 100;
  uint8_t s = b.frameH ? 170 / b.frameH : 5; if (s < 2) s = 2; if (s > maxS) s = maxS;
  return (b.base - b.top) * s;
}
static PmdBody body(uint8_t frameH, uint8_t top, uint8_t base, uint8_t w) { PmdBody b; b.frameH = frameH; b.top = top; b.base = base; b.left = 0; b.right = w - 1; return b; }

int main() {
  ck(DEX_HEIGHT_DM[150] == 20 && DEX_HEIGHT_DM[25] == 4 && DEX_HEIGHT_DM[890] == 200 && DEX_HEIGHT_DM[1025] == 3,
     "the heights are PokeAPI's, in decimetres (Mewtwo 2.0 m, Pikachu 0.4 m, Eternatus 20 m)");
  bool all = true;
  for (int d = 1; d <= DEX_COUNT; d++) if (DEX_HEIGHT_DM[d] == 0) all = false;
  ck(all, "every species has a height");

  // the reported case, with the frames that caused it: Mewtwo boxed in a big frame with padding,
  // Pikachu in a small tight one. Same artwork height in the frame, two very different creatures.
  {
    const PmdBody mewtwo = body(80, 20, 66, 30), pikachu = body(32, 4, 28, 24);   // bodies 46 and 24 px
    const int oldMewtwo = 46 * 2, oldPikachu = 24 * 5;                              // 170/80 = 2, 170/32 = 5: 92 px and 120 px
    ck(oldMewtwo < oldPikachu, "(the rule it replaces drew Mewtwo at 92 px and Pikachu at 120 px)");
    ck(drawnH(150, mewtwo) > drawnH(25, pikachu), "now Mewtwo is drawn taller than Pikachu");
  }
  // bigger real height, bigger on the glass, whatever the framing (same body, every context)
  {
    const PmdBody b = body(48, 4, 40, 30);
    int prev = 0; bool mono = true;
    for (uint8_t dm : {2, 4, 10, 17, 30, 60, 145}) {
      // an invented species: borrow dex slots by their heights
      int16_t pick = 0;
      for (int d = 1; d <= DEX_COUNT && !pick; d++) if (DEX_HEIGHT_DM[d] == dm) pick = d;
      if (!pick) continue;
      const int h = drawnH(pick, b);
      if (h + 3 < prev) mono = false;   // (a pixel or two of rounding)
      prev = h;
    }
    ck(mono, "the same body at taller and taller real heights never gets smaller");
  }
  // the extremes stay on the glass
  {
    const PmdBody giant = body(128, 8, 120, 120);
    ck(drawnH(321, giant) <= 250 && drawnH(890, giant) <= 250, "a giant in a huge frame stays on the glass");
    const PmdBody tiny = body(24, 6, 18, 12);
    ck(drawnH(50, tiny) >= 76, "a 0.2 m creature is still drawn at a good size (76 px or more)");
  }
  // contexts: only the big ones use it; the small ones keep the old rule
  {
    const PmdBody b = body(48, 4, 40, 30);
    ck(pmdZoomFor(150, b, 1) == 0, "the decorative wildlife (maxS 1, a fixed zoom) keeps its own size");
    ck(pmdZoomFor(150, b, 2) > 0 && pmdZoomFor(150, b, 2) < pmdZoomFor(150, b, 3) && pmdZoomFor(150, b, 3) < pmdZoomFor(150, b, 5),
       "the room, the games and home each draw it a step bigger than the last");
    ck(pmdZoomFor(150, b, 6) > pmdZoomFor(150, b, 5), "and the gallery bigger than home");
    ck(pmdZoomFor(150, b, 5) > 0, "the home screen uses it");
    ck(pmdZoomFor(0, b, 5) == 0 && pmdZoomFor(DEX_COUNT + 1, b, 5) == 0, "an unknown species falls back");
    PmdBody none = b; none.base = none.top;
    ck(pmdZoomFor(150, none, 5) == 0, "so does a sprite with nothing measured");
    ck(pmdZoomFor(150, b, 3) <= pmdZoomFor(150, b, 5), "a smaller context never draws it larger");
    ck(pmdZoomFor(150, b, 5) >= 200 && pmdZoomFor(150, b, 2) >= 100, "and never below the least a context allows");
  }
  // the real card, if there is one: across the whole dex, drawn height follows real height
  {
    emuSetSpriteDir(SPRITE_DIR);
    std::vector<double> xs, ys, oldy;
    int battleOver = 0, battleTiny = 0;
    PmdMon m;
    int n = 0;
    for (int d = 1; d <= DEX_COUNT; d += 3) {
      if (!m.load(d, false)) continue;
      const PmdAct &a = m.acts[PMD_IDLE];
      PmdBody pb; pb.frameH = a.h; pb.top = a.top; pb.base = a.base; pb.left = a.left; pb.right = a.right;
      {   // battle: every creature in its slot (the foe's is about 104 px tall and 160 wide; the glass's rim is above it)
        const uint16_t z = pmdZoomFor(d, pb, 4);
        const double bh = (pb.base - pb.top) * z / 100.0, bw = (pb.right - pb.left + 1) * z / 100.0;
        if (z && (bh > 106.5 || bw > 160.5)) { battleOver++; if (battleOver <= 3) printf("  dex %d is %.0f x %.0f in battle\n", d, bw, bh); }
        if (z && bh < 60 && bh > 0) battleTiny++;
      }
      xs.push_back(log((double)DEX_HEIGHT_DM[d]));
      ys.push_back(drawnH(d, pb));
      uint8_t s = a.h ? 170 / a.h : 5; if (s < 2) s = 2; if (s > 5) s = 5;
      oldy.push_back((a.base - a.top) * s);
      n++;
    }
    if (n < 50) printf("(no sprite card here: %d species read; the card check is skipped)\n", n);
    else {
      auto corr = [](const std::vector<double> &p, const std::vector<double> &q) {
        double mp = 0, mq = 0; for (size_t i = 0; i < p.size(); i++) { mp += p[i]; mq += q[i]; }
        mp /= p.size(); mq /= q.size();
        double sxy = 0, sxx = 0, syy = 0;
        for (size_t i = 0; i < p.size(); i++) { sxy += (p[i] - mp) * (q[i] - mq); sxx += (p[i] - mp) * (p[i] - mp); syy += (q[i] - mq) * (q[i] - mq); }
        return sxy / sqrt(sxx * syy);
      };
      const double cOld = corr(xs, oldy), cNew = corr(xs, ys);
      printf("(%d species: drawn height vs real height, correlation old %.2f, new %.2f)\n", n, cOld, cNew);
      ck(cNew > 0.9 && cNew > cOld + 0.6, "across the dex, bigger creatures are drawn bigger (it was not so)");
      ck(battleOver == 0, "in battle, no creature is drawn past its slot (104 px tall, 160 wide)");
      ck(battleTiny == 0, "and none is drawn smaller than 60 px");
      PmdMon a, b;
      if (a.load(150, false) && b.load(25, false)) {
        auto h = [](PmdMon &x, int d) { const PmdAct &i = x.acts[PMD_IDLE]; PmdBody pb; pb.frameH = i.h; pb.top = i.top; pb.base = i.base; pb.left = i.left; pb.right = i.right; return drawnH(d, pb); };
        ck(h(a, 150) > h(b, 25) + 20, "with the real sprites, Mewtwo stands clearly taller than Pikachu");
      }
    }
  }
  printf(bad ? "FAILURES: %d\n" : "ALL OK\n", bad);
  return bad ? 1 : 0;
}
