// Rhythm (fork): the notes are charted from the jukebox tunes themselves
// (rhythm_chart.h). What matters is that every tune gives a full chart from its
// own notes, that each tap lands on a real note onset the player will sound,
// that nothing lands before the first ring can close, and that notes are never
// closer together than the schedule allows.
#include <cstdio>
#include "rhythm_chart.h"

static int bad = 0;
static void ck(bool ok, const char *w) { printf("%s  %s\n", ok ? "PASS" : "FAIL", w); if (!ok) bad++; }

// Is there a sounding note starting at `when` on this channel, looping as the player does?
static bool onsetAt(const MusicNote *ch, uint16_t n, uint16_t loop, uint32_t when) {
  if (!n) return false;
  uint32_t t = 0;
  uint16_t i = 0;
  for (int guard = 0; guard < 20000 && t <= when; guard++) {
    if (i >= n) i = loop;
    if (t == when && ch[i].freq) return true;
    t += ch[i].ms;
    i++;
  }
  return false;
}

int main() {
  const uint8_t N = 28;
  bool allFull = true, allOnsets = true, allLate = true, allSpaced = true, allRising = true;
  for (uint8_t k = 0; k < MUSIC_TRACKS; k++) {
    const MusicTrack &t = MUSIC_TBL[k];
    uint32_t at[N];
    const uint8_t got = rhythmChart(t, at, N, 1800);
    if (got != N) { allFull = false; printf("  %s: only %u notes from the tune\n", t.name, got); }
    for (uint8_t i = 0; i < N; i++) {
      if (at[i] < 1800) allLate = false;
      if (i < got && !onsetAt(t.ch1, t.n1, t.loop1, at[i]) && !onsetAt(t.ch2, t.n2, t.loop2, at[i])) {
        allOnsets = false; printf("  %s: note %u at %u ms is not a note in the song\n", t.name, i, at[i]);
      }
      if (i) {
        if (at[i] <= at[i - 1]) allRising = false;
        const uint16_t gap = i < RHY_GAPS.easy ? RHY_GAPS.gapEasy
                           : i < RHY_GAPS.easy + RHY_GAPS.mid ? RHY_GAPS.gapMid : RHY_GAPS.gapHard;
        if (at[i] - at[i - 1] < gap) { allSpaced = false; printf("  %s: notes %u-%u only %u ms apart\n", t.name, i - 1, i, at[i] - at[i - 1]); }
      }
    }
    printf("  %-18s %u notes, ends %u ms in\n", t.name, got, at[N - 1]);
  }
  ck(allFull, "every tune charts all 28 notes from its own notes");
  ck(allOnsets, "every charted note is a note the player sounds at that moment");
  ck(allLate, "no note lands before 1.8 s, so the first ring can close");
  ck(allSpaced, "notes keep the steady-then-busier spacing");
  ck(allRising, "notes are in order");

  // fork: each note comes with its pitch (for its lane): the tune's own pitch
  // for every note taken from it, and the same times as without
  {
    bool pitched = true, same = true;
    for (uint8_t k = 0; k < MUSIC_TRACKS; k++) {
      uint32_t a[N], b[N]; uint16_t f[N];
      const uint8_t got = rhythmChart(MUSIC_TBL[k], a, N, 1800);
      rhythmChart(MUSIC_TBL[k], b, N, 1800, RHY_GAPS, f);
      for (uint8_t i = 0; i < N; i++) {
        if (a[i] != b[i]) same = false;
        if (i < got && !f[i]) pitched = false;
      }
    }
    ck(pitched, "every charted note carries its pitch");
    ck(same, "asking for pitches does not move a note");
  }

  // a broken (empty) table still gives a playable chart of steady beats
  {
    static const MusicNote rest[1] = { { 0, 0, 0, 0, 0, 500 } };
    const MusicTrack empty = { rest, 1, rest, 1, 0, 0, "rest" };
    uint32_t at[N];
    const uint8_t got = rhythmChart(empty, at, N, 1800);
    bool steady = got == 0 && at[0] >= 1200;
    for (uint8_t i = 1; i < N; i++) if (at[i] != at[i - 1] + 600) steady = false;
    ck(steady, "a tune with no notes falls back to steady beats");
  }
  printf("%s\n", bad ? "FAILURES" : "all good");
  return bad;
}
