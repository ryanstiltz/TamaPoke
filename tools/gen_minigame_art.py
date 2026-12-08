#!/usr/bin/env python3
"""Pixel art for the fork's next five training games (Brace, Sumo, Precision
strike, Catch, Balance): sprites, backgrounds and preview mockups.

    python3 tools/gen_minigame_art.py [OUT_DIR]      # needs Pillow

Sprites are character maps in the firmware's own 26-colour sprite palette
(spriteColor() in species.h), the same format as SPR_ICON_*, so they can be
pasted into the firmware unchanged and drawn with drawMap(). Backgrounds are
original 156x156 scenes meant to be drawn at 3x, the same pixel size as the
icons. Nothing here is traced or copied from another game.

OUT_DIR (default ../renders/minigame-art, outside the repo) receives a sprite
sheet, each background (day and night), a mockup of each game's screen with a
real creature sprite from tools/sdcard/mons, and an index.html.
"""
import math
import os
import random
import struct
import sys

from PIL import Image, ImageDraw, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
MONS = os.path.join(HERE, 'sdcard', 'mons')
OUT = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else os.path.join(HERE, '..', '..', 'renders', 'minigame-art'))

# spriteColor() in species.h, as RGB
PAL = {
    'k': (0x1b, 0x1b, 0x25), 'w': (0xff, 0xff, 0xff), 'y': (0xf8, 0xd9, 0x90), 'Y': (0xe0, 0xb8, 0x60),
    'o': (0xf5, 0x86, 0x3d), 'O': (0xd6, 0x5f, 0x28), 'r': (0xe8, 0x50, 0x3a), 'R': (0xb5, 0x32, 0x24),
    'f': (0xff, 0xd9, 0x5e), 't': (0x8f, 0xd6, 0xb4), 'T': (0x5f, 0xae, 0x8c), 'g': (0x58, 0xb8, 0x68),
    'G': (0x3c, 0x8a, 0x4c), 'd': (0x3f, 0x7e, 0x62), 'p': (0xf0, 0x8a, 0xa4), 'P': (0xc7, 0x5f, 0x80),
    'b': (0x7c, 0xc4, 0xea), 'B': (0x4f, 0x93, 0xc4), 'N': (0x3a, 0x6f, 0xa0), 'M': (0x2a, 0x52, 0x78),
    'c': (0xb0, 0x7a, 0x45), 'C': (0x7e, 0x55, 0x30), 'l': (0x9a, 0xa9, 0xe0), 'L': (0x6f, 0x7c, 0xb8),
    's': (0xaa, 0xb0, 0xbc), 'S': (0x78, 0x7e, 0x8c),
}

# ---------------------------------------------------------------- sprites

def grid(rows, n=16):
    """Validate a hand-drawn map: n rows of n palette characters or '.'."""
    assert len(rows) == n, f'{len(rows)} rows, want {n}'
    for r in rows:
        assert len(r) == n, f'row {r!r} is {len(r)} wide, want {n}'
        assert all(ch == '.' or ch in PAL for ch in r), r
    return rows

def outline(g):
    """Ink every empty cell that touches a filled one (4-neighbourhood)."""
    n = len(g)
    out = [list(r) for r in g]
    for y in range(n):
        for x in range(n):
            if g[y][x] != '.':
                continue
            for dx, dy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                xx, yy = x + dx, y + dy
                if 0 <= xx < n and 0 <= yy < n and g[yy][xx] not in '.k':
                    out[y][x] = 'k'
                    break
    return [''.join(r) for r in out]

ROCK = grid([
    "................",
    "................",
    "................",
    ".....kkkkk......",
    "...kkssssskk....",
    "..kswwsssssSk...",
    "..kswsssssssSk..",
    ".ksssssssssSSk..",
    ".kssssSsssssSk..",
    ".ksssSSssssSSSk.",
    ".kSssssssssSSSk.",
    ".kSSsssssSSSSSk.",
    "..kSSSSSSSSSSk..",
    "...kkSSSSSSkk...",
    ".....kkkkkk.....",
    "................",
])

# A spiky seed pod: the hazard in Catch.
THORN = grid([
    "................",
    ".......k........",
    "...k..kGk..k....",
    "...kk.kGk.kk....",
    "....kkgggkk.....",
    ".kk.kgggggGk.kk.",
    "..kkggwgggGGkk..",
    "...kgwggggGGk...",
    "kkkgggggggGGGkkk",
    "...kggggggGGk...",
    "..kkGgggggGGkk..",
    ".kk.kGGGGGGk.kk.",
    "....kkGGGGkk....",
    "...kk.kGk.kk....",
    "...k..kGk..k....",
    ".......k........",
])

DUST = [grid(f) for f in (
    ["................",
     "................",
     "................",
     "................",
     "................",
     "......yyy.......",
     "....yyYYYyy.....",
     "...yYYccYYYy....",
     "...yYccccYYy....",
     "....yYYYYYy.....",
     "......yyy.......",
     "................",
     "................",
     "................",
     "................",
     "................"],
    ["................",
     "................",
     "....yy....yy....",
     "...yYYy..yYYy...",
     "...yYYy..yYYy...",
     "....yy....yy....",
     "..yy........yy..",
     ".yYYy......yYYy.",
     ".yYYy......yYYy.",
     "..yy........yy..",
     "....yy....yy....",
     "...yYYy..yYYy...",
     "...yYYy..yYYy...",
     "....yy....yy....",
     "................",
     "................"],
    ["................",
     "..y..........y..",
     "................",
     ".....y....y.....",
     "................",
     "y..............y",
     "................",
     "................",
     "................",
     "................",
     "y..............y",
     "................",
     ".....y....y.....",
     "................",
     "..y..........y..",
     "................"],
)]

SPARK = [grid(f) for f in (
    ["................",
     ".......w........",
     ".......w........",
     ".......f........",
     "......fwf.......",
     ".....fwwwf......",
     "..wffwwwwwffw...",
     ".....fwwwf......",
     "......fwf.......",
     ".......f........",
     ".......w........",
     ".......w........",
     "................",
     "................",
     "................",
     "................"],
    ["................",
     "................",
     "...w.......w....",
     "....f.....f.....",
     ".....f...f......",
     "......fwf.......",
     "......wfw.......",
     "......fwf.......",
     ".....f...f......",
     "....f.....f.....",
     "...w.......w....",
     "................",
     "................",
     "................",
     "................",
     "................"],
)]

def log_end(frame, frames=4):
    """A log seen end-on, 32x32: bark, growth rings, and a crack that turns
    with the frame so it reads as rolling."""
    n, cx, cy = 32, 15.5, 15.5
    g = [['.'] * n for _ in range(n)]
    a = frame * (2 * math.pi / frames)
    for y in range(n):
        for x in range(n):
            r = math.hypot(x - cx, y - cy)
            if r > 13.2:
                continue
            ch = 'C' if r > 11.4 else 'c' if r > 10.2 else 'y'
            if ch == 'y' and (3.6 < r < 4.6 or 7.2 < r < 8.2):
                ch = 'Y'
            if r < 1.6:
                ch = 'c'
            # bark texture: notches in the outer ring
            g[y][x] = ch
    # the crack, from near the centre out toward the bark
    for t in range(20, 100):
        rr = t / 10.0
        x = int(round(cx + math.cos(a) * rr))
        y = int(round(cy + math.sin(a) * rr))
        if g[y][x] in 'yY':
            g[y][x] = 'C'
    # a highlight on the upper-left of the bark
    for y in range(n):
        for x in range(n):
            r = math.hypot(x - cx, y - cy)
            if g[y][x] == 'C' and r > 11.6 and x < cx - 4 and y < cy - 4:
                g[y][x] = 'c'
    return outline([''.join(r) for r in g])

LOG = [log_end(f) for f in range(4)]

# Adventure: the treasure chest at the end of the trip route.
CHEST = grid([
    "................",
    "................",
    "....kkkkkkkk....",
    "...kccccccccck..",
    "..kcCCCCCCCCCck.",
    "..kccccccccccck.",
    "..kkkkkkffkkkkk.",
    "..kcCcccfYcccck.",
    "..kcCcccffcCcck.",
    "..kcCccckkcCcck.",
    "..kcCcccccccCck.",
    "..kcCCCCCCCCCck.",
    "..kkkkkkkkkkkkk.",
    "................",
    "................",
    "................",
])

# Adventure "may find" icons: a spray potion and a vitamin bottle whose
# label colour says the stat (red Attack, blue Defence, yellow Speed).
POTION = grid([
    "................",
    "......kkkk......",
    "......kSSk......",
    ".....kkkkkk.....",
    ".....kssssk.....",
    "....kllllllk....",
    "...kllwllllLk...",
    "...klwlllllLk...",
    "...kllllllLLk...",
    "...kPPPPPPPPk...",
    "...kPwwPPPPPk...",
    "...kPPPPPPPPk...",
    "...kllllllLLk...",
    "....kLLLLLLk....",
    ".....kkkkkk.....",
    "................",
])

def vitamin(lab, dark):
    rows = [
        "................",
        ".....kkkkkk.....",
        ".....kSSSSk.....",
        ".....kkkkkk.....",
        "....kwwwwwwk....",
        "...kwwwwwwwsk...",
        "...k111111112k..",
        "...k1ww111112k..",
        "...k111111112k..",
        "...k111111112k..",
        "...k122222222k..",
        "...kwwwwwwwssk..",
        "...kwwwwwwwssk..",
        "....kssssssk....",
        ".....kkkkkk.....",
        "................",
    ]
    return grid([r.replace('1', lab).replace('2', dark) for r in rows])

VIT_ATK, VIT_DEF, VIT_SPE = vitamin('r', 'R'), vitamin('B', 'N'), vitamin('f', 'Y')

SPRITES = [
    ('ROCK', [ROCK], 'Brace / Catch: a falling rock'),
    ('THORN', [THORN], 'Catch: the spiky hazard'),
    ('DUST', DUST, 'Brace: impact burst, 3 frames'),
    ('SPARK', SPARK, 'Brace: perfect-timing sparkle, 2 frames'),
    ('LOG', LOG, 'Balance: rolling log, 4 frames (32x32)'),
    ('CHEST', [CHEST], 'Adventure: the chest at the end of the route'),
    ('POTION', [POTION], 'Adventure: potion icon'),
    ('VIT', [VIT_ATK, VIT_DEF, VIT_SPE], 'Adventure: vitamin icons, Attack / Defence / Speed'),
]

def draw_map(img, rows, x, y, s, tint=None):
    d = ImageDraw.Draw(img)
    for r, row in enumerate(rows):
        for c, ch in enumerate(row):
            if ch == '.':
                continue
            col = PAL[ch]
            if tint:
                col = tuple(int(a * 0.35 + b * 0.65) for a, b in zip(col, tint))
            d.rectangle([x + c * s, y + r * s, x + c * s + s - 1, y + r * s + s - 1], fill=col)

# ---------------------------------------------------------------- backgrounds

BAYER = [[0, 8, 2, 10], [12, 4, 14, 6], [3, 11, 1, 9], [15, 7, 13, 5]]
W = H = 156

def dith(px, x, y, a, b, t):
    """Ordered dither between colours a and b at fraction t (0..1)."""
    px[x, y] = b if t * 16 > BAYER[y & 3][x & 3] + 0.5 else a

def vgrad(img, y0, y1, cols, x0=0, x1=W):
    px = img.load()
    segs = len(cols) - 1
    for y in range(y0, y1):
        f = (y - y0) / max(1, y1 - y0 - 1) * segs
        i = min(int(f), segs - 1)
        t = f - i
        for x in range(x0, x1):
            dith(px, x, y, cols[i], cols[i + 1], t)

def ridge(img, base, amp, col, seed, step=6, fill_to=H, rough=0.5):
    """A jagged horizon filled downward."""
    rnd = random.Random(seed)
    d = ImageDraw.Draw(img)
    pts, y = [], base
    for x in range(-step, W + step * 2, step):
        y = base + rnd.uniform(-amp, amp) * rough + (y - base) * (1 - rough)
        pts.append((x, y))
    d.polygon(pts + [(W + step * 2, fill_to), (-step, fill_to)], fill=col)

def blob(d, cx, cy, r, col):
    d.ellipse([cx - r, cy - r, cx + r, cy + r], fill=col)

def bg_quarry():
    img = Image.new('RGB', (W, H))
    vgrad(img, 0, 128, [(126, 190, 232), (190, 224, 236), (232, 240, 226)])
    # cliff walls in strata, a gap in the middle so rocks read against the sky
    rnd = random.Random(7)
    d = ImageDraw.Draw(img)
    strata = [(206, 170, 120), (186, 148, 102), (166, 128, 88), (196, 160, 112), (150, 114, 78)]
    for side in (0, 1):
        pts = []
        for i in range(12):
            y = 10 + i * 10
            w = 40 + rnd.randint(-6, 6) + (i * 2)
            pts.append((w if side == 0 else W - w, y))
        poly = [(0 if side == 0 else W, 0)] + pts + [(0 if side == 0 else W, 128)]
        d.polygon(poly, fill=strata[0])
    px = img.load()
    for y in range(0, 128):
        band = strata[(y // 9 + (1 if (y // 3) % 5 == 0 else 0)) % len(strata)]
        for x in range(W):
            if px[x, y] == strata[0]:
                px[x, y] = band
    for _ in range(70):   # cracks
        x, y = rnd.randrange(W), rnd.randrange(8, 120)
        if px[x, y] in strata:
            for k in range(rnd.randint(2, 5)):
                if y + k < 128 and px[x, y + k] in strata:
                    px[x, y + k] = (120, 90, 62)
    # back wall of the pit, low and pale
    ridge(img, 74, 4, (222, 196, 150), 3, step=5, fill_to=128)
    ridge(img, 98, 3, (206, 176, 128), 4, step=4, fill_to=128)
    vgrad(img, 122, H, [(214, 182, 132), (196, 162, 112)])
    for _ in range(60):   # pebbles
        x, y = rnd.randrange(W), rnd.randrange(124, H)
        px[x, y] = (150, 120, 84)
        if x + 1 < W:
            px[x + 1, y] = (232, 206, 160)
    for cx, cy, r in ((14, 130, 12), (142, 132, 13), (30, 138, 7)):   # boulders at the edges
        blob(d, cx, cy, r, (140, 134, 128))
        blob(d, cx - r // 3, cy - r // 3, r // 2, (176, 170, 162))
    return img

def bg_ring():
    img = Image.new('RGB', (W, H))
    vgrad(img, 0, 78, [(58, 48, 108), (150, 72, 118), (226, 110, 92), (248, 186, 104)])
    d = ImageDraw.Draw(img)
    blob(d, 104, 74, 16, (252, 220, 128))          # the sun, low
    blob(d, 104, 74, 12, (255, 238, 170))
    ridge(img, 66, 6, (128, 72, 104), 11, step=7)
    ridge(img, 76, 4, (94, 56, 90), 12, step=5)
    vgrad(img, 82, H, [(140, 96, 72), (118, 80, 60)])
    # posts and lanterns behind the ring
    for x in (16, 138):
        d.rectangle([x - 2, 50, x + 2, 104], fill=(82, 50, 36))
        d.rectangle([x - 6, 48, x + 6, 50], fill=(82, 50, 36))
        d.rounded_rectangle([x - 6, 56, x + 6, 70], 3, fill=(238, 88, 64))
        d.rectangle([x - 6, 61, x + 6, 63], fill=(255, 200, 120))
        d.rectangle([x - 1, 70, x + 1, 73], fill=(250, 210, 110))
    # the raised clay ring: side wall, top, and a straw rope border
    cx, cy, rx, ry = 78, 104, 68, 27
    d.ellipse([cx - rx, cy - ry + 7, cx + rx, cy + ry + 7], fill=(132, 88, 60))
    d.ellipse([cx - rx, cy - ry, cx + rx, cy + ry], fill=(226, 190, 136))
    px = img.load()
    for y in range(cy - ry, cy + ry + 1):
        for x in range(cx - rx, cx + rx + 1):
            if ((x - cx) / rx) ** 2 + ((y - cy) / ry) ** 2 < 0.9 and BAYER[y & 3][x & 3] < 3:
                px[x, y] = (212, 174, 120)
    for t in range(360):
        a = math.radians(t)
        for k, col in ((0, (240, 220, 150)), (1, (200, 170, 96))):
            x = int(round(cx + math.cos(a) * (rx - 4 - k)))
            y = int(round(cy + math.sin(a) * (ry - 3 - k * 0.5)))
            c = col if (t // 12) % 2 == 0 else (186, 150, 84)
            px[x, y] = c
    for sx in (-12, 12):   # the two start lines
        d.rectangle([cx + sx - 1, cy - 4, cx + sx, cy + 4], fill=(250, 246, 236))
    return img

def bg_hall():
    img = Image.new('RGB', (W, H))
    px = img.load()
    for y in range(0, 112):
        for x in range(W):
            plank = (x // 9) % 2
            col = (176, 124, 76) if plank else (160, 110, 66)
            if x % 9 == 0:
                col = (112, 74, 44)
            if (x * 7 + y * 3) % 41 == 0:   # grain
                col = (140, 96, 58)
            px[x, y] = col
    d = ImageDraw.Draw(img)
    d.rectangle([0, 16, W, 21], fill=(104, 66, 40))
    d.rectangle([0, 104, W, 111], fill=(104, 66, 40))
    # a woven round target board behind the dial
    for r, col in ((54, (120, 82, 52)), (52, (232, 214, 170)), (40, (214, 192, 142)),
                   (28, (232, 214, 170)), (16, (214, 192, 142)), (6, (196, 92, 70))):
        blob(d, 78, 70, r, col)
    for y in range(18, 124):   # weave texture on the board
        for x in range(26, 132):
            if math.hypot(x - 78, y - 70) < 52 and (x + y) % 6 == 0:
                c = px[x, y]
                px[x, y] = tuple(max(0, v - 14) for v in c)
    # banners, no lettering
    for x, col, dark in ((14, (204, 70, 62), (150, 44, 40)), (130, (62, 108, 172), (40, 72, 124))):
        d.rectangle([x - 1, 22, x + 13, 24], fill=(90, 58, 36))
        d.rectangle([x, 24, x + 12, 76], fill=col)
        d.rectangle([x, 24, x + 1, 76], fill=dark)
        d.polygon([(x, 76), (x + 12, 76), (x + 6, 84)], fill=col)
        blob(d, x + 6, 44, 3, (248, 232, 190))
    vgrad(img, 112, H, [(204, 154, 98), (176, 126, 78)])
    for y in range(112, H):   # floorboards
        if (y - 112) % 9 == 0:
            for x in range(W):
                px[x, y] = (140, 98, 58)
    return img

def bg_orchard():
    img = Image.new('RGB', (W, H))
    vgrad(img, 0, 100, [(110, 186, 238), (170, 216, 244), (214, 240, 246)])
    d = ImageDraw.Draw(img)
    for cx, cy, s in ((40, 22, 1.0), (118, 34, 0.8), (84, 12, 0.6)):   # clouds
        for dx, dy, r in ((0, 0, 8), (9, 2, 6), (-9, 2, 6), (4, -4, 6)):
            blob(d, cx + dx * s, cy + dy * s + 2, r * s, (196, 222, 240))
        for dx, dy, r in ((0, 0, 8), (9, 2, 6), (-9, 2, 6), (4, -4, 6)):
            blob(d, cx + dx * s, cy + dy * s, r * s, (255, 255, 255))
    ridge(img, 90, 5, (96, 168, 100), 21, step=5, rough=0.7)
    vgrad(img, 118, H, [(112, 190, 96), (88, 164, 80)])
    px = img.load()
    rnd = random.Random(5)
    for _ in range(90):   # grass tufts
        x, y = rnd.randrange(W), rnd.randrange(120, H)
        px[x, y] = (70, 140, 66)
        if y > 0:
            px[x, y - 1] = (70, 140, 66)
    for tx, scale in ((18, 1.0), (140, 1.05)):   # trees at the edges, the middle stays clear
        d.rectangle([tx - 4 * scale, 82, tx + 4 * scale, 124], fill=(122, 82, 52))
        d.rectangle([tx - 4 * scale, 82, tx - 2 * scale, 124], fill=(150, 104, 66))
        for dx, dy, r in ((0, 58, 26), (-16, 70, 18), (16, 70, 18), (0, 76, 20)):
            blob(d, tx + dx * scale, dy, r * scale, (60, 140, 72))
        for dx, dy, r in ((-6, 52, 14), (10, 64, 10)):
            blob(d, tx + dx * scale, dy, r * scale, (96, 180, 92))
        for _ in range(14):   # berries
            a = rnd.uniform(0, 2 * math.pi)
            rr = rnd.uniform(4, 22) * scale
            bx, by = int(tx + math.cos(a) * rr), int(64 + math.sin(a) * rr * 0.8)
            if 0 <= bx < W - 1:
                col = (232, 80, 58) if rnd.random() < 0.6 else (80, 140, 210)
                d.rectangle([bx, by, bx + 1, by + 1], fill=col)
    return img

def bg_river():
    img = Image.new('RGB', (W, H))
    vgrad(img, 0, 56, [(128, 198, 240), (206, 236, 244)])
    ridge(img, 46, 6, (60, 128, 86), 31, step=5, rough=0.8)
    ridge(img, 58, 3, (82, 156, 96), 32, step=4)
    vgrad(img, 70, H, [(96, 176, 222), (60, 138, 200), (40, 104, 170)])
    d = ImageDraw.Draw(img)
    d.rectangle([0, 66, W, 70], fill=(134, 190, 110))   # far bank's edge
    px = img.load()
    rnd = random.Random(9)
    for _ in range(80):   # foam streaks, longer nearer the viewer
        y = rnd.randrange(72, H)
        x = rnd.randrange(W)
        ln = 2 + (y - 70) // 10
        for k in range(ln):
            if x + k < W:
                px[x + k, y] = (226, 242, 250) if k % 3 else (180, 220, 240)
    for cx, cy, r in ((10, 120, 10), (148, 110, 8), (130, 146, 9)):   # rocks with foam
        blob(d, cx, cy + 3, r + 2, (220, 240, 250))
        blob(d, cx, cy, r, (110, 112, 120))
        blob(d, cx - r // 3, cy - r // 3, r // 2, (150, 152, 160))
    return img

BACKGROUNDS = [
    ('quarry', bg_quarry, 'Brace: a rocky quarry'),
    ('ring', bg_ring, 'Sumo: a clay ring at sunset'),
    ('hall', bg_hall, 'Precision strike: a training hall'),
    ('orchard', bg_orchard, 'Catch: a berry orchard'),
    ('river', bg_river, 'Balance: a river'),
]

GLOW = {(238, 88, 64), (255, 200, 120), (250, 210, 110)}

def nightify(img, seed=1):
    out = img.copy()
    px = out.load()
    src = img.load()
    rnd = random.Random(seed)
    for y in range(H):
        for x in range(W):
            r, g, b = src[x, y]
            if (r, g, b) in GLOW:   # lanterns stay lit at night
                continue
            px[x, y] = (int(r * 0.32 + 8), int(g * 0.36 + 10), int(b * 0.55 + 30))
    for _ in range(40):   # stars, only where the day image was bright sky
        x, y = rnd.randrange(W), rnd.randrange(60)
        r, g, b = src[x, y]
        if b > 200 and g > 170:
            px[x, y] = (236, 236, 255)
    return out

# ---------------------------------------------------------------- mockups

def read_pmd(dex, act=0, frame=0):
    """One frame of a creature's PMD animation (TPK2), as an RGBA image."""
    path = os.path.join(MONS, f'p{dex:03d}.bin')
    buf = open(path, 'rb').read()
    assert buf[:4] == b'TPK2'
    nacts = buf[4]
    (pc,) = struct.unpack_from('<H', buf, 5)
    pal = struct.unpack_from(f'<{pc}H', buf, 7)
    p = 7 + pc * 2
    for _ in range(nacts):
        aid, w, h, nf = buf[p], buf[p + 1], buf[p + 2], buf[p + 3]
        p += 4 + nf * 2
        if aid == act:
            data = buf[p + frame * w * h: p + (frame + 1) * w * h]
            img = Image.new('RGBA', (w, h))
            for i, v in enumerate(data):
                if v != 0xFF:   # 0xFF is transparent
                    c = pal[v]
                    img.putpixel((i % w, i // w), (((c >> 11) & 31) * 255 // 31,
                                                    ((c >> 5) & 63) * 255 // 63, (c & 31) * 255 // 31, 255))
            return img
        p += w * h * nf
    return read_pmd(dex, 0, 0)

def paste_mon(screen, mon, cx, ground, s=3, tint=None, flip=False):
    m = mon.resize((mon.width * s, mon.height * s), Image.NEAREST)
    if flip:
        m = m.transpose(Image.FLIP_LEFT_RIGHT)
    if tint:
        px = m.load()
        for y in range(m.height):
            for x in range(m.width):
                r, g, b, a = px[x, y]
                if a:
                    lum = (r + g + b) // 3
                    px[x, y] = (int(lum * 0.45 + tint[0] * 0.55), int(lum * 0.45 + tint[1] * 0.55),
                                int(lum * 0.45 + tint[2] * 0.55), 255)
    bbox = m.getbbox() or (0, 0, m.width, m.height)
    screen.paste(m, (cx - m.width // 2, ground - bbox[3]), m)

FONT = '/System/Library/Fonts/Supplemental/Arial Bold.ttf'
def font(sz):
    try:
        return ImageFont.truetype(FONT, sz)
    except OSError:
        return ImageFont.load_default()

def hud(screen, score, frac=0.7, extra=None):
    d = ImageDraw.Draw(screen)
    f = font(36)
    t = str(score)
    w = d.textlength(t, font=f)
    d.text((233 - w / 2 + 2, 22 + 2), t, font=f, fill=(0, 0, 0, 90))
    d.text((233 - w / 2, 22), t, font=f, fill=(0x1b, 0x1b, 0x25))
    d.rounded_rectangle([133, 66, 333, 76], 4, fill=(0xd8, 0xd0, 0xb8))
    d.rounded_rectangle([135, 68, 135 + int(196 * frac), 74], 3, fill=(0x58, 0xb8, 0x68))

def screen_from(bg):
    big = bg.resize((W * 3, H * 3), Image.NEAREST)
    return big.crop((1, 1, 467, 467)).convert('RGBA')

def circle_mask(img):
    m = Image.new('L', img.size, 0)
    ImageDraw.Draw(m).ellipse([2, 2, 463, 463], fill=255)
    out = Image.new('RGBA', img.size, (0, 0, 0, 255))
    out.paste(img, (0, 0), m)
    return out.convert('RGB')

def mock_brace(bgs, pika):
    s = screen_from(bgs['quarry'])
    hud(s, 9, 0.55)
    d = ImageDraw.Draw(s)
    # stamina meter: blue, drains while braced
    d.rounded_rectangle([153, 86, 313, 96], 4, fill=(0xd8, 0xd0, 0xb8))
    d.rounded_rectangle([155, 88, 155 + 90, 94], 3, fill=(0x4c, 0xa8, 0xe0))
    draw_map(s, ROCK, 233 - 24, 150, 3)
    draw_map(s, ROCK, 140 - 24, 96, 3)
    paste_mon(s, pika, 233, 394, tint=(150, 152, 164))   # hardened: stone grey
    draw_map(s, DUST[1], 233 - 36, 290, 3)
    draw_map(s, SPARK[0], 300 - 24, 296, 3)
    return circle_mask(s)

def mock_sumo(bgs, pika, rival):
    s = screen_from(bgs['ring'])
    d = ImageDraw.Draw(s)
    # tug meter: where the struggle stands, ours on the left
    d.rounded_rectangle([113, 30, 353, 44], 6, fill=(0xd8, 0xd0, 0xb8))
    d.rounded_rectangle([115, 32, 260, 42], 5, fill=(0xe8, 0xa2, 0x3c))
    d.ellipse([254, 26, 272, 48], fill=(0xff, 0xff, 0xff), outline=(0x1b, 0x1b, 0x25), width=2)
    for i in range(3):   # rounds won
        col = (0xe8, 0x50, 0x3a) if i < 1 else None
        d.ellipse([205 + i * 22, 56, 217 + i * 22, 68], fill=col, outline=(0x1b, 0x1b, 0x25), width=2)
    paste_mon(s, pika, 186, 330)
    paste_mon(s, rival, 296, 330, flip=True)
    draw_map(s, DUST[0], 241 - 24, 270, 3)
    return circle_mask(s)

def mock_strike(bgs, pika):
    s = screen_from(bgs['hall'])
    hud(s, 6, 0.8)
    d = ImageDraw.Draw(s)
    cx, cy, r = 233, 212, 118
    for t in range(0, 360, 10):   # tick marks
        a = math.radians(t - 90)
        r0 = r - (14 if t % 30 == 0 else 8)
        d.line([cx + math.cos(a) * r0, cy + math.sin(a) * r0, cx + math.cos(a) * r, cy + math.sin(a) * r],
               fill=(0x1b, 0x1b, 0x25), width=3)
    d.arc([cx - r - 6, cy - r - 6, cx + r + 6, cy + r + 6], 20, 52, fill=(0x58, 0xb8, 0x68), width=14)
    d.arc([cx - r - 6, cy - r - 6, cx + r + 6, cy + r + 6], 30, 42, fill=(0xff, 0xd9, 0x5e), width=14)
    a = math.radians(18)
    d.line([cx, cy, cx + math.cos(a) * (r - 4), cy + math.sin(a) * (r - 4)], fill=(0xe8, 0x50, 0x3a), width=7)
    d.ellipse([cx - 10, cy - 10, cx + 10, cy + 10], fill=(0x1b, 0x1b, 0x25))
    paste_mon(s, pika, 233, 402)
    return circle_mask(s)

def mock_catch(bgs, pika):
    s = screen_from(bgs['orchard'])
    hud(s, 14, 0.6)
    d = ImageDraw.Draw(s)
    for i in range(3):
        if i < 2:
            d.ellipse([199 + i * 28, 84, 211 + i * 28, 96], fill=(0xe8, 0x50, 0x3a))
        else:
            d.ellipse([199 + i * 28, 84, 211 + i * 28, 96], outline=(0xd8, 0xd0, 0xb8), width=2)
    for name, x, y in (('BERRY_B', 150, 140), ('CANDY', 270, 196), ('BERRY_G', 330, 120)):
        draw_map(s, ICONS[name], x - 24, y - 24, 3)
    draw_map(s, THORN, 210 - 24, 250, 3)
    draw_map(s, ROCK, 320 - 24, 290, 3)
    paste_mon(s, pika, 196, 398)
    return circle_mask(s)

def mock_balance(bgs, pika):
    s = screen_from(bgs['river'])
    hud(s, 11, 0.4)
    d = ImageDraw.Draw(s)
    # balance meter: a safe zone and where the creature is
    d.rounded_rectangle([133, 86, 333, 100], 6, fill=(0xd8, 0xd0, 0xb8))
    d.rounded_rectangle([193, 88, 273, 98], 5, fill=(0x58, 0xb8, 0x68))
    d.polygon([(250, 104), (242, 116), (258, 116)], fill=(0x1b, 0x1b, 0x25))
    lx, ly, ls = 233, 330, 4
    draw_map(s, LOG[1], lx - 16 * ls, ly - 16 * ls, ls)
    paste_mon(s, pika, 246, ly - 13 * ls + 4)
    return circle_mask(s)

ICONS = {}
def load_icons():
    """SPR_ICON_* maps straight out of species.h, for the mockups."""
    src = open(os.path.join(HERE, '..', 'species.h')).read()
    import re
    for m in re.finditer(r'SPR_ICON_(\w+)\[16\] = \{[^\n]*\n(.*?)\};', src, re.S):
        ICONS[m.group(1)] = re.findall(r'"([^"]{16})"', m.group(2))

# ---------------------------------------------------------------- output

def rgb565(c):
    r, g, b = c[:3]
    return ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)

def write_header(bgs):
    """minigame_art.h: the sprites as SPR_MG_* maps and each background, day
    and night, as 8bpp indices into its own RGB565 palette."""
    out = ['// GENERATED by tools/gen_minigame_art.py -- edit that, not this.',
           '// Sprites use spriteColor() characters (species.h); draw with drawMap().',
           '// Backgrounds are MG_BG_W x MG_BG_W, drawn at 3x.', '#pragma once', '#include <stdint.h>', '']
    def emit_map(name, rows):
        out.append(f'static const char *const {name}[{len(rows)}] = {{')
        out.extend(f'  "{r}",' for r in rows)
        out.append('};')
    for name, frames, desc in SPRITES:
        out.append(f'// {desc}')
        if len(frames) == 1:
            emit_map(f'SPR_MG_{name}', frames[0])
        else:
            for i, f in enumerate(frames):
                emit_map(f'SPR_MG_{name}_{i}', f)
            out.append(f'#define SPR_MG_{name}_FRAMES {len(frames)}')
            out.append(f'static const char *const *const SPR_MG_{name}[{len(frames)}] = {{ ' +
                       ', '.join(f'SPR_MG_{name}_{i}' for i in range(len(frames))) + ' };')
        out.append('')
    out.append(f'#define MG_BG_W {W}')
    out.append('enum : uint8_t { ' + ', '.join(f'MG_BG_{n.upper()}' for n, _, _ in BACKGROUNDS) + ', MG_BG_COUNT };')
    out.append('struct MgBack { const uint16_t *pal; const uint8_t *idx; };')
    total = 0
    for n, _, _ in BACKGROUNDS:
        for k, img in enumerate((bgs[n], nightify(bgs[n]))):
            cols = []
            index = {}
            data = []
            for c in img.getdata():
                if c not in index:
                    index[c] = len(cols)
                    cols.append(c)
                data.append(index[c])
            assert len(cols) <= 256
            tag = f'MG_BG_{n.upper()}_{k}'
            out.append(f'static const uint16_t {tag}_PAL[{len(cols)}] = {{ ' + ', '.join(f'0x{rgb565(c):04X}' for c in cols) + ' };')
            out.append(f'static const uint8_t {tag}_IDX[{len(data)}] = {{')
            for i in range(0, len(data), 40):
                out.append('  ' + ','.join(str(v) for v in data[i:i + 40]) + ',')
            out.append('};')
            total += len(data) + 2 * len(cols)
    out.append('// [background][0 day, 1 night]')
    out.append('static const MgBack MG_BACKS[MG_BG_COUNT][2] = {')
    for n, _, _ in BACKGROUNDS:
        t = f'MG_BG_{n.upper()}'
        out.append(f'  {{ {{ {t}_0_PAL, {t}_0_IDX }}, {{ {t}_1_PAL, {t}_1_IDX }} }},')
    out.append('};')
    path = os.path.join(HERE, '..', 'minigame_art.h')
    open(path, 'w').write('\n'.join(out) + '\n')
    print(f'wrote minigame_art.h ({total // 1024} KB of background data)')

def main():
    os.makedirs(OUT, exist_ok=True)
    load_icons()
    # sprite sheet at 6x, with existing icons alongside for scale and style
    cells = []
    for name, frames, desc in SPRITES:
        for i, f in enumerate(frames):
            cells.append((f'{name}' + (f' {i + 1}' if len(frames) > 1 else ''), f))
    for name in ('PLAY', 'BERRY_B', 'CANDY'):
        cells.append((f'{name} (existing)', ICONS[name]))
    S, cw = 6, 32 * 6 + 24
    cols = 6
    rows = (len(cells) + cols - 1) // cols
    sheet = Image.new('RGB', (cols * cw, rows * (cw + 22)), (40, 40, 46))
    d = ImageDraw.Draw(sheet)
    for i, (label, f) in enumerate(cells):
        x, y = (i % cols) * cw + 12, (i // cols) * (cw + 22) + 8
        n = len(f)
        sc = S * 2 if n == 16 else S
        d.rectangle([x - 2, y - 2, x + 32 * S + 1, y + 32 * S + 1], fill=(222, 238, 230))
        draw_map(sheet, f, x, y, sc)
        d.text((x, y + 32 * S + 4), label, fill=(230, 230, 230), font=font(14))
    sheet.save(os.path.join(OUT, 'sprites.png'))

    bgs = {}
    for name, fn, _ in BACKGROUNDS:
        bgs[name] = fn()
        bgs[name].save(os.path.join(OUT, f'bg_{name}_native.png'))
        circle_mask(screen_from(bgs[name])).save(os.path.join(OUT, f'bg_{name}.png'))
        circle_mask(screen_from(nightify(bgs[name]))).save(os.path.join(OUT, f'bg_{name}_night.png'))

    write_header(bgs)
    pika = read_pmd(25)
    rival = read_pmd(66)   # a sumo opponent for the mockup; in game it would be any wild creature
    mocks = {
        'brace': mock_brace(bgs, pika),
        'sumo': mock_sumo(bgs, pika, rival),
        'strike': mock_strike(bgs, pika),
        'catch': mock_catch(bgs, pika),
        'balance': mock_balance(bgs, pika),
    }
    for k, v in mocks.items():
        v.save(os.path.join(OUT, f'mock_{k}.png'))

    colours = {name: len(set(bgs[name].getdata())) for name in bgs}
    G = [('brace', 'quarry', 'Brace (Defence)', 'Hold to harden as rocks land: stone-grey while braced, a blue stamina meter that drains while you hold, dust on impact, and a sparkle for a perfectly timed brace.'),
         ('sumo', 'ring', 'Sumo (Attack)', 'Shove a wild creature off the clay ring. The tug meter shows who is winning; best of three rounds.'),
         ('strike', 'hall', 'Precision strike (Attack)', 'Tap when the hand is in the green zone, and on the gold centre for full points. The zone shrinks and the hand speeds up.'),
         ('catch', 'orchard', 'Catch (Speed)', 'Catch berries and candy, dodge thorn pods and rocks. Three lives.'),
         ('balance', 'river', 'Balance (Defence)', 'Keep the creature on top of a rolling log by tilting, or by holding a side. Stay in the green zone.')]
    html = ['<!doctype html><meta charset="utf-8"><title>Minigame art drafts</title><style>'
            'body{font:14px system-ui;background:#1e1e1e;color:#ddd;margin:16px;max-width:1400px}'
            'h2{color:#fc6;margin:28px 0 6px}.row{display:flex;gap:16px;flex-wrap:wrap;align-items:flex-start}'
            'figure{margin:0;text-align:center}img.r{width:300px;border-radius:50%;background:#000}'
            'img.px{image-rendering:pixelated}figcaption{color:#aaa;margin-top:4px;max-width:300px}p{color:#aaa;max-width:950px}</style>',
            '<h1>Draft pixel art for the next five games</h1>',
            '<p>Mockups are composed by tools/gen_minigame_art.py, not taken from the emulator: '
            'the games are not written yet. The creature is the real Pikachu sprite from the SD pack, and the sumo opponent is Machop. '
            'Sprites use the firmware\'s 26-colour palette at 3x, the same pixel size as the existing icons. '
            'Backgrounds are 156x156 drawn at 3x.</p>']
    for k, bg, title, desc in G:
        html.append(f'<h2>{title}</h2><p>{desc}</p><div class="row">'
                    f'<figure><img class="r" src="mock_{k}.png"><figcaption>mockup</figcaption></figure>'
                    f'<figure><img class="r" src="bg_{bg}.png"><figcaption>background, day ({colours[bg]} colours)</figcaption></figure>'
                    f'<figure><img class="r" src="bg_{bg}_night.png"><figcaption>night</figcaption></figure></div>')
    html.append('<h2>Sprite sheet</h2><p>New sprites, with three existing icons at the end for comparison.</p>'
                '<img class="px" src="sprites.png" style="max-width:100%">')
    open(os.path.join(OUT, 'index.html'), 'w').write('\n'.join(html))
    print('wrote', OUT)
    print('background colours:', colours)

if __name__ == '__main__':
    main()
