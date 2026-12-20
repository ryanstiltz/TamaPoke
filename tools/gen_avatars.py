#!/usr/bin/env python3
"""Player avatars: pret/pokered and pret/pokecrystal overworld sprites -> avatars.h

    python3 tools/gen_avatars.py

Downloads 16x16 overworld sprites from the pokered and pokecrystal disassemblies, takes the
first (front-facing) frame of each sheet and packs them 8bpp with a four-entry
RGB565 palette; index 0xFF is transparent.

The sheets are 2bpp greyscale, six frames stacked vertically. Shade 3 is the
white background and becomes transparent; 0 is the outline, 1 the large fill,
2 the highlight. Each avatar gets an accent colour on shade 1 -- the same thing
Pokemon Yellow did when it colourised these sprites for the GBC -- because eight
identical grey silhouettes are unreadable at a glance in the picker.

SOURCE AND LICENCE -- read CREDITS.md before publishing anything built from
this. These are Nintendo / Game Freak / Creatures artwork, taken from a
disassembly. They are NOT licensed for redistribution the way the PMD sprites
(CC BY-NC) or the badges (CC BY 3.0) are. They are here because the project
owner asked for the real sprites, and CREDITS.md records that honestly rather
than leaving it undocumented.
"""
import os
import struct
import sys
import subprocess
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, '..', 'avatars.h')
SIZE = 16

# (file, label shown in the UI, accent for shade 1)
# The first eight are the original picks and MUST keep their order: the saved
# `avatar` byte is an index into this table, so it is append-only.
# Labels are unaccented ASCII: the bitmap font has nothing else.
PICKS = [
    ('red',           'RED',      0xEA87),   # the classic player
    ('blue',          'BLUE',     0x4C98),   # the rival
    ('girl',          'GIRL',     0xF454),
    ('cooltrainer_m', 'ACE M',    0x5DCD),
    ('cooltrainer_f', 'ACE F',    0xC2F0),
    ('hiker',         'HIKER',    0xB3C8),
    # NOT swimmer: it is drawn low in its cell (the character is in water),
    # which reads as a misaligned sprite once it is out of context.
    ('sailor',        'SAILOR',   0x7E3D),
    ('youngster',     'YOUNGSTER',0xFECB),
]


def rgb565(r, g, b):
    return ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)


# 2026-12-20: every other human sprite from Red/Blue (pokered) and from Crystal
# (pokecrystal) joins the list, so any of them can be chosen from the picker.
# Both games draw them in greyscale and let the game colour them, so each gets
# an accent on shade 1: a hand-picked one for the named characters (a gym
# leader wears their type's colour), a rotating one for the rest.
GEN1_MORE = ['agatha', 'balding_guy', 'beauty', 'bike_shop_clerk', 'biker', 'brunette_girl',
             'bruno', 'captain', 'channeler', 'clerk', 'cook', 'daisy', 'fisher', 'fishing_guru',
             'gambler', 'gameboy_kid', 'gentleman', 'giovanni', 'gramps', 'granny', 'guard',
             'gym_guide', 'koga', 'lance', 'little_boy', 'little_girl', 'lorelei',
             'middle_aged_man', 'middle_aged_woman', 'mom', 'mr_fuji', 'nurse', 'oak', 'rocker',
             'rocket', 'safari_zone_worker', 'scientist', 'silph_president', 'silph_worker_f',
             'silph_worker_m', 'super_nerd', 'waiter', 'warden']
# NOT the swimmers: drawn low in their cell, like the Red/Blue one above.
GEN2 = ['beauty', 'biker', 'bill', 'black_belt', 'blaine', 'blue', 'brock', 'bruno', 'bug_catcher',
        'bugsy', 'cal', 'captain', 'chris', 'chuck', 'clair', 'cooltrainer_f', 'cooltrainer_m',
        'daisy', 'elm', 'erika', 'falkner', 'fisher', 'gentleman', 'gramps', 'granny', 'janine',
        'jasmine', 'karen', 'kimono_girl', 'koga', 'kris', 'kurt', 'lance', 'lass', 'misty', 'mom',
        'morty', 'nurse', 'oak', 'officer', 'pharmacist', 'pokefan_f', 'pokefan_m', 'pryce',
        'rival', 'rocker', 'rocket', 'rocket_girl', 'sabrina', 'sage', 'sailor', 'scientist',
        'super_nerd', 'surge', 'teacher', 'twin', 'whitney', 'will', 'youngster']
SHORT = {'bike_shop_clerk': 'BIKE CLERK', 'silph_president': 'PRESIDENT', 'silph_worker_f': 'SILPH F',
         'silph_worker_m': 'SILPH M', 'safari_zone_worker': 'SAFARI', 'middle_aged_man': 'MAN',
         'middle_aged_woman': 'WOMAN', 'gameboy_kid': 'GAMER', 'fishing_guru': 'FISH GURU',
         'little_boy': 'LITTLE BOY', 'little_girl': 'LITTLE GIRL', 'brunette_girl': 'BRUNETTE',
         'balding_guy': 'BALDING', 'gym_guide': 'GYM GUIDE', 'super_nerd': 'NERD',
         'rocket_girl': 'ROCKET F', 'pokefan_f': 'FAN F', 'pokefan_m': 'FAN M',
         'kimono_girl': 'KIMONO', 'cooltrainer_m': 'ACE M', 'cooltrainer_f': 'ACE F',
         'bug_catcher': 'BUG KID', 'black_belt': 'BLACK BELT', 'rival': 'SILVER'}
NAMED = {   # by file name: the character's own colour
    'agatha': (130, 80, 170), 'bruno': (190, 90, 60), 'giovanni': (170, 50, 50), 'lance': (210, 60, 40),
    'lorelei': (110, 190, 230), 'oak': (150, 190, 150), 'mr_fuji': (120, 170, 120), 'nurse': (240, 130, 160),
    'scientist': (120, 160, 210), 'rocket': (70, 70, 90), 'rocket_girl': (70, 70, 90),
    'falkner': (140, 190, 240), 'bugsy': (130, 200, 90), 'whitney': (240, 140, 170), 'morty': (150, 100, 200),
    'chuck': (200, 120, 70), 'jasmine': (160, 170, 190), 'pryce': (150, 210, 230), 'clair': (70, 110, 220),
    'will': (150, 90, 190), 'koga': (130, 90, 170), 'karen': (90, 70, 120), 'brock': (190, 150, 90),
    'misty': (80, 170, 230), 'surge': (240, 200, 60), 'erika': (110, 190, 110), 'janine': (150, 90, 170),
    'sabrina': (200, 100, 200), 'blaine': (230, 110, 50), 'elm': (190, 170, 120), 'kurt': (190, 140, 90),
    'kris': (230, 110, 120), 'chris': (200, 60, 60), 'rival': (200, 70, 70), 'officer': (70, 110, 190),
    'pharmacist': (150, 200, 170), 'sage': (200, 160, 200), 'daisy': (240, 170, 120), 'silph_president': (80, 80, 120),
}
ROTATE = [(230, 110, 110), (110, 170, 230), (120, 200, 130), (240, 190, 90), (190, 130, 220),
          (240, 150, 100), (100, 200, 200), (210, 120, 170), (160, 190, 90), (130, 140, 230)]
SOURCES = {   # repo key -> (url template, symbol prefix)
    'red': ('https://raw.githubusercontent.com/pret/pokered/master/gfx/sprites/%s.png', 'AV_'),
    'crystal': ('https://raw.githubusercontent.com/pret/pokecrystal/master/gfx/sprites/%s.png', 'AV_G2_'),
}


def _label(fn, taken):
    base = SHORT.get(fn, fn.replace('_', ' ').upper())[:12]
    lab, n = base, 2
    while lab in taken:
        lab = '%s %d' % (base[:10], n); n += 1
    taken.add(lab)
    return lab


def _full_picks():
    picks = [('red', fn, lab, acc) for fn, lab, acc in PICKS]
    taken = set(lab for _, _, lab, _ in picks)
    skip = set(fn for fn, _, _ in PICKS)
    k = 0
    for src, names in (('red', GEN1_MORE), ('crystal', GEN2)):
        for fn in names:
            if src == 'red' and fn in skip:
                continue
            rgb = NAMED.get(fn) or ROTATE[k % len(ROTATE)]
            k += 0 if fn in NAMED else 1
            picks.append((src, fn, _label(fn, taken), rgb565(*rgb)))
    return picks


OUTLINE = 0x18C4     # same ink as the rest of the UI
HIGHLIGHT = 0xEF7D   # a soft off-white, so it reads on the cream card


def read_png_2bpp(data, path):
    """pokered's sprites are 2-bit greyscale; the shared decoder in
    gen_backs.py only handles 8-bit channels, so this one is separate."""
    pos, idat, w, h, bd, ct = 8, b'', 0, 0, 0, 0
    while pos < len(data):
        ln = struct.unpack('>I', data[pos:pos + 4])[0]
        typ = data[pos + 4:pos + 8]
        chunk = data[pos + 8:pos + 8 + ln]
        if typ == b'IHDR':
            w, h, bd, ct = struct.unpack('>IIBB', chunk[:10])
        elif typ == b'IDAT':
            idat += chunk
        pos += 12 + ln
    if bd != 2 or ct != 0:
        raise SystemExit('%s: expected 2-bit greyscale, got bd=%d ct=%d'
                         % (path, bd, ct))
    raw = zlib.decompress(idat)
    bpr = (w * bd + 7) // 8
    rows, prev, i = [], bytearray(bpr), 0
    for _ in range(h):
        f = raw[i]; i += 1
        line = bytearray(raw[i:i + bpr]); i += bpr
        for x in range(len(line)):
            a = line[x - 1] if x >= 1 else 0
            b = prev[x]
            c = prev[x - 1] if x >= 1 else 0
            if f == 1:   line[x] = (line[x] + a) & 255
            elif f == 2: line[x] = (line[x] + b) & 255
            elif f == 3: line[x] = (line[x] + (a + b) // 2) & 255
            elif f == 4:
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                pr = a if (pa <= pb and pa <= pc) else (b if pb <= pc else c)
                line[x] = (line[x] + pr) & 255
        rows.append(bytes(line)); prev = line
    px = []
    for line in rows:
        px.append([(line[x // 4] >> ((3 - (x % 4)) * 2)) & 3 for x in range(w)])
    return w, h, px


def main():
    out = ['// GENERATED by tools/gen_avatars.py from pret/pokered - do not edit',
           '#pragma once',
           '#include <stdint.h>',
           '',
           '// Player avatars: Gen 1 overworld sprites, 16x16, 8bpp indexed with',
           '// a four-entry RGB565 palette. Index 0xFF is transparent.',
           '//',
           '// See CREDITS.md: this is Nintendo / Game Freak artwork from a',
           '// disassembly, not licensed material like the PMD sprites are.',
           '']
    names = []
    for src, fn, label, accent in _full_picks():
        url = SOURCES[src][0] % fn
        sys.stderr.write('fetching %s\n' % url)
        # curl rather than urllib: the stock python.org build on macOS ships
        # without a usable CA bundle and fails to verify github.com.
        r = subprocess.run(['curl', '-fsSL', url], capture_output=True)
        if r.returncode != 0:
            raise SystemExit('fetch failed (%s): %s'
                             % (url, r.stderr.decode().strip()))
        data = r.stdout
        w, h, px = read_png_2bpp(data, fn)
        if w != SIZE or h % SIZE:
            raise SystemExit('%s: expected a %dpx-wide sheet, got %dx%d'
                             % (fn, SIZE, w, h))
        pal = [OUTLINE, accent, HIGHLIGHT]
        idx = []
        for y in range(SIZE):                 # frame 0 only: front-facing
            for x in range(SIZE):
                v = px[y][x]
                idx.append(0xFF if v == 3 else v)   # 3 = white = transparent
        sym = SOURCES[src][1] + fn.upper()
        names.append((sym, label))
        out.append('static const uint16_t %s_PAL[3] = { %s };'
                   % (sym, ', '.join('0x%04X' % c for c in pal)))
        out.append('static const uint8_t %s_IDX[%d] = {' % (sym, SIZE * SIZE))
        for r in range(SIZE):
            row = idx[r * SIZE:(r + 1) * SIZE]
            out.append('  ' + ' '.join('0x%02X,' % v for v in row))
        out.append('};')
        out.append('')

    out.append('struct AvatarArt {')
    out.append('  const uint8_t *idx;')
    out.append('  const uint16_t *pal;')
    out.append('  const char *name;')
    out.append('};')
    out.append('#define AVATAR_PX %d' % SIZE)
    out.append('#define AVATAR_COUNT %d' % len(names))
    out.append('static const AvatarArt AVATARS[AVATAR_COUNT] = {')
    for (sym, label), (src, fn, _, _) in zip(names, _full_picks()):
        out.append('  { %s_IDX, %s_PAL, "%s" },   // %s' % (sym, sym, label, fn))
    out.append('};')
    out.append('')
    open(OUT, 'w').write('\n'.join(out))
    sys.stderr.write('wrote %s (%d avatars)\n' % (OUT, len(names)))


if __name__ == '__main__':
    main()
