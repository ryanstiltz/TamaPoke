#!/usr/bin/env python3
"""The room's furniture: its pixel art, colours and catalogue -> room_art.h.

    python3 tools/gen_room_art.py [PREVIEW_DIR]      # needs Pillow

This fork's own art, drawn in a 3/4 view in the spirit of the GBA-era bedroom
and secret base: nothing here is traced or copied from a game. Every piece is
a SHAPE drawn once by a function below, in palette indices, plus a COLOUR:
indices 1..5 are the colour's ramp (outline, shade, base, light, shine), so
one drawing gives as many pieces as it has colours. Indices 6..15 are the
shape's own fixed colours. Wallpaper, wall trim and floors are tiles drawn
the same way and repeated.

The room is drawn at 1 art pixel = 2 screen pixels, the same size as the
creature's sprite, on a 233 x 233 canvas: 24 px tiles, the wall on top, the
floor below (room.h has the geometry).

THE CATALOGUE IS APPEND-ONLY once a build that saves rooms has shipped: a
save names pieces by their index in CATALOGUE. Add new ones at the END. The
same holds for SHAPES and COLOURS.

PREVIEW_DIR (default ../renders/room-art) receives a catalogue sheet drawn
from the very data written to room_art.h.
"""
import math
import struct
import zlib
import os
import sys

from PIL import Image, ImageDraw

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
OUT_H = os.path.join(ROOT, 'room_art.h')
# The pictures themselves go on the SD card (fork), not in the firmware: the card's
# copy and the web installer's. room_art.h keeps the tables and what the art must be.
OUT_BIN = os.path.join(ROOT, 'tools', 'sdcard', 'room', 'furniture.bin')
OUT_WEB = os.path.join(ROOT, 'web', 'room-art.bin')
ART_MAGIC, ART_VERSION = b'TPRA', 1
PREVIEW = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, '..', 'renders', 'room-art'))

T = 24                          # a tile, in art pixels
O, S, B, L, H = 1, 2, 3, 4, 5   # the colour's ramp

# ---------------------------------------------------------------- colours
def mix(a, b, t):
    return tuple(int(round(a[i] + (b[i] - a[i]) * t)) for i in range(3))

def ramp(base):
    """outline, shade, base, light, shine: the hue kept, like the GBA's"""
    return [mix(base, (40, 24, 48), 0.62), mix(base, (60, 40, 70), 0.26), base,
            mix(base, (255, 250, 235), 0.35), mix(base, (255, 255, 255), 0.66)]

# APPEND-ONLY
COLOURS = [
    ('OAK',    (196, 140, 92)),
    ('PINE',   (226, 186, 132)),
    ('WALNUT', (140, 92, 64)),
    ('RED',    (214, 84, 80)),
    ('BLUE',   (100, 140, 214)),
    ('GREEN',  (104, 178, 104)),
    ('YELLOW', (236, 200, 92)),
    ('PINK',   (238, 140, 170)),
    ('PURPLE', (150, 112, 196)),
    ('ORANGE', (236, 146, 80)),
    ('TEAL',   (72, 176, 170)),
    ('WHITE',  (236, 234, 228)),
    ('BLACK',  (88, 88, 104)),
    ('CREAM',  (238, 222, 190)),
    ('MINT',   (176, 222, 190)),
    ('SKY',    (170, 206, 238)),
    ('ROSE',   (238, 196, 200)),
    ('LILAC',  (204, 190, 232)),
    ('STONE',  (176, 172, 166)),
    ('SAND',   (232, 210, 160)),
    ('GOLD',   (240, 196, 72)),
    ('SILVER', (190, 196, 210)),
    ('PEACH',  (246, 188, 150)),
    ('NAVY',   (64, 80, 146)),
    ('COPPER', (198, 120, 74)),
    ('STEEL',  (142, 158, 178)),
    ('SAGE',   (162, 186, 142)),
    ('MAROON', (156, 62, 76)),
    # added later (append-only): the themed sets' own
    ('MOSS',   (82, 136, 72)),
    ('HONEY',  (226, 182, 104)),
    ('TERRA',  (192, 112, 78)),
    ('PEARL',  (226, 230, 238)),
    ('BASALT', (78, 72, 86)),
    ('EMBER',  (226, 96, 44)),
    ('IRON',   (110, 112, 126)),
]
CI = {c[0]: i for i, c in enumerate(COLOURS)}

# ---------------------------------------------------------------- drawing
class Art:
    """A shape's picture in palette indices: 0 clear, 1..5 the ramp, 6.. fixed."""
    def __init__(self, w, h):
        self.w, self.h = w, h
        self.im = Image.new('L', (w, h), 0)
        self.d = ImageDraw.Draw(self.im)
        self.fixed = []
    def c(self, rgb):            # a fixed colour's index
        if rgb not in self.fixed:
            self.fixed.append(rgb)
            assert len(self.fixed) <= 10, 'ten fixed colours a shape'
        return 6 + self.fixed.index(rgb)
    def col(self, v):
        return v if isinstance(v, int) else self.c(v)
    def rect(self, x, y, w, h, v):
        if w > 0 and h > 0:
            self.d.rectangle((x, y, x + w - 1, y + h - 1), fill=self.col(v))
    def px(self, x, y, v):
        if 0 <= x < self.w and 0 <= y < self.h:
            self.d.point((x, y), fill=self.col(v))
    def ellipse(self, box, v, outline=None):
        self.d.ellipse(box, fill=None if v is None else self.col(v), outline=None if outline is None else self.col(outline))
    def poly(self, pts, v, outline=None):
        self.d.polygon(pts, fill=None if v is None else self.col(v), outline=None if outline is None else self.col(outline))
    def line(self, pts, v):
        self.d.line(pts, fill=self.col(v))
    def rrect(self, box, r, v, outline=None):
        self.d.rounded_rectangle(box, r, fill=None if v is None else self.col(v), outline=None if outline is None else self.col(outline))
    def box(self, x, y, w, h, fill=B, edge=O):     # a filled box with an outline
        self.rect(x, y, w, h, edge)
        self.rect(x + 1, y + 1, w - 2, h - 2, fill)

# ---------------------------------------------------------------- shapes
CATS = ['DESK', 'CHAIR', 'PLANT', 'ORNAMENT', 'MAT', 'CUSHION', 'DOLL', 'WALLART', 'WINDOW', 'WALLPAPER', 'TRIM', 'FLOOR']
LAYERS = ['MAT', 'FURN', 'SMALL', 'WALL', 'PAPER', 'TRIM', 'GROUND']
FLAG_SHADOW, FLAG_SKY, FLAG_BADGES, FLAG_HIDDEN, FLAG_PACK = 1, 2, 4, 8, 16

SHAPES = []
SK = {}    # a shape's index, by key
SEAT_SIT, SEAT_SLEEP = 1, 2
def shape(key, name, cat, w, h, layer, up=0, lift=0, flags=0, size=None, seat=None):
    """Registers the drawing function that follows. Its box is w tiles wide and
    h tiles + `up` px tall; the footprint's bottom is the box's bottom. `lift`:
    for a surface, how far above the footprint's bottom things stand on it.
    `seat`: (kind, y, x[, x2]) where a creature sits or sleeps on it -- its feet,
    in the box's own pixels; a second x is a second place (a sofa)."""
    def reg(fn):
        aw, ah = size if size else (w * T, h * T + up)
        a = Art(aw, ah)
        fn(a)
        SK[key] = len(SHAPES)
        SHAPES.append(dict(key=key, name=name, cat=cat, w=w, h=h, layer=layer, lift=lift,
                           flags=flags, art=a, seat=seat))
        return fn
    return reg

SKY_DAY = [(150, 206, 236), (186, 224, 246)]
SKY_NIGHT = [(40, 52, 96), (60, 74, 126)]
def sky(a):   # windows: two fixed colours the firmware swaps for night ones
    i0, i1 = a.c(SKY_DAY[0]), a.c(SKY_DAY[1])
    assert (i0, i1) == (6, 7), 'the sky is the first two fixed colours'
    return i0, i1

def star(cx, cy, r1, r2):
    return [(cx + (r1 if i % 2 == 0 else r2) * math.sin(i * math.pi / 5),
             cy - (r1 if i % 2 == 0 else r2) * math.cos(i * math.pi / 5)) for i in range(10)]

# ---- desks and tables (surfaces)
@shape('DESK', 'DESK', 'DESK', 2, 1, 'FURN', up=8, lift=19, flags=FLAG_SHADOW)
def _(a):
    yb = a.h - 1; w = a.w - 2; x = 1; t = yb - 24
    a.box(x, t, w, 10, L); a.rect(x + 1, t + 1, w - 2, 1, H)
    a.box(x, t + 9, w, 6, B)
    for lx in (x, x + w - 4):
        a.box(lx, t + 14, 4, yb - t - 13, S)
    a.box(x + w - 20, t + 14, 16, 8, B); a.rect(x + w - 14, t + 17, 4, 1, O)
    a.rect(x + 4, t + 14, w - 25, 1, S)

@shape('SMALL TABLE', 'SMALL TABLE', 'DESK', 1, 1, 'FURN', up=4, lift=15, flags=FLAG_SHADOW)
def _(a):
    yb = a.h - 1; t = yb - 20
    a.box(1, t, 22, 9, L); a.rect(2, t + 1, 20, 1, H)
    a.box(1, t + 8, 22, 4, B)
    for lx in (2, 18):
        a.box(lx, t + 11, 4, yb - t - 10, S)

@shape('ROUND TABLE', 'ROUND TABLE', 'DESK', 1, 1, 'FURN', up=4, lift=15, flags=FLAG_SHADOW)
def _(a):
    yb = a.h - 1; t = yb - 21
    a.ellipse((1, t + 3, 22, t + 11), O); a.rect(2, t + 6, 20, 3, B)
    a.ellipse((1, t, 22, t + 8), O); a.ellipse((2, t + 1, 21, t + 7), L)
    a.ellipse((4, t + 2, 11, t + 4), H)
    a.box(10, t + 11, 4, yb - t - 13, S)
    a.box(5, yb - 2, 14, 3, S)

@shape('LOW TABLE', 'LOW TABLE', 'DESK', 2, 1, 'FURN', lift=11, flags=FLAG_SHADOW)
def _(a):
    yb = a.h - 1; t = yb - 16
    a.rect(0, t + 6, 48, 10, (238, 222, 190)); a.rect(0, t + 6, 48, 1, (214, 186, 150))   # the quilt
    for i in range(0, 48, 6): a.rect(i, t + 14, 3, 2, (214, 186, 150))
    a.box(3, t, 42, 8, L); a.rect(4, t + 1, 40, 1, H)
    a.box(3, t + 7, 42, 3, B)

# ---- chairs
@shape('ARMCHAIR', 'ARMCHAIR', 'CHAIR', 1, 1, 'FURN', up=4, flags=FLAG_SHADOW, seat=(SEAT_SIT, 18, 12))
def _(a):
    yb = a.h - 1; x = 1
    a.box(x + 3, yb - 26, 16, 14); a.rect(x + 4, yb - 25, 14, 2, L)
    a.box(x, yb - 16, 22, 14)
    a.rect(x + 4, yb - 15, 14, 5, L); a.rect(x + 4, yb - 11, 14, 1, S)
    a.box(x, yb - 18, 5, 14, L); a.box(x + 17, yb - 18, 5, 14, B)
    a.rect(x + 1, yb - 3, 3, 4, O); a.rect(x + 18, yb - 3, 3, 4, O)

@shape('CHAIR', 'CHAIR', 'CHAIR', 1, 1, 'FURN', up=6, flags=FLAG_SHADOW, seat=(SEAT_SIT, 20, 12))
def _(a):
    yb = a.h - 1
    a.box(6, yb - 29, 12, 4, L)
    for lx in (6, 15): a.box(lx, yb - 26, 3, 12, B)
    a.rect(8, yb - 22, 8, 2, S)
    a.box(4, yb - 15, 16, 6, L); a.rect(5, yb - 14, 14, 1, H)
    a.box(4, yb - 10, 16, 3, B)
    for lx in (4, 17): a.box(lx, yb - 8, 3, 9, S)

@shape('STOOL', 'STOOL', 'CHAIR', 1, 1, 'FURN', flags=FLAG_SHADOW, seat=(SEAT_SIT, 10, 12))
def _(a):
    yb = a.h - 1
    a.ellipse((5, yb - 14, 18, yb - 9), O); a.rect(6, yb - 12, 12, 2, B)
    a.ellipse((5, yb - 17, 18, yb - 12), O); a.ellipse((6, yb - 16, 17, yb - 13), L)
    for lx in (6, 15): a.box(lx, yb - 9, 3, 10, S)
    a.rect(8, yb - 5, 8, 1, O)

@shape('SOFA', 'SOFA', 'CHAIR', 2, 1, 'FURN', up=6, flags=FLAG_SHADOW, seat=(SEAT_SIT, 20, 14, 34))
def _(a):
    yb = a.h - 1
    a.box(4, yb - 28, 40, 15); a.rect(5, yb - 27, 38, 2, L); a.rect(24, yb - 26, 1, 12, S)
    a.box(1, yb - 16, 46, 14)
    a.rect(6, yb - 15, 17, 5, L); a.rect(25, yb - 15, 17, 5, L); a.rect(6, yb - 11, 36, 1, S); a.rect(24, yb - 15, 1, 5, S)
    a.box(0, yb - 19, 6, 16, L); a.box(42, yb - 19, 6, 16, B)
    a.rect(2, yb - 3, 3, 4, O); a.rect(43, yb - 3, 3, 4, O)

@shape('BEANBAG', 'BEANBAG', 'CHAIR', 1, 1, 'FURN', flags=FLAG_SHADOW, seat=(SEAT_SIT, 16, 12))
def _(a):
    yb = a.h - 1
    a.ellipse((1, yb - 18, 22, yb), O); a.ellipse((2, yb - 17, 21, yb - 1), B)
    a.ellipse((5, yb - 10, 20, yb - 2), S); a.ellipse((6, yb - 11, 19, yb - 5), B)
    a.ellipse((4, yb - 16, 13, yb - 10), L); a.ellipse((6, yb - 15, 9, yb - 13), H)

# ---- plants: the pot is the colour, the leaves are their own
LEAF = ramp((96, 176, 92))
def leaves(a, blobs):
    lo, ls, lb, ll = (a.c(LEAF[i]) for i in (0, 1, 2, 3))
    for bx, by, br in blobs:
        a.ellipse((bx - br - 1, by - br - 1, bx + br + 1, by + br + 1), lo)
    for bx, by, br in blobs:
        a.ellipse((bx - br, by - br, bx + br, by + br), lb)
        a.ellipse((bx - br + 1, by - br + 1, bx, by), ll)
    for bx, by, br in blobs[:3]:
        a.px(bx + 2, by + 1, ls); a.px(bx - 2, by + 2, ls)
def pot(a, yb, x=6, w=12, h=10):
    a.box(x, yb - h, w, h); a.rect(x + 1, yb - h + 1, 2, h - 2, L)
    a.box(x - 1, yb - h - 1, w + 2, 3, L)

@shape('POTTED PLANT', 'POTTED PLANT', 'PLANT', 1, 1, 'FURN', up=4, flags=FLAG_SHADOW)
def _(a):
    yb = a.h - 2
    leaves(a, [(12, yb - 17, 6), (7, yb - 13, 5), (17, yb - 13, 5), (12, yb - 22, 4)])
    pot(a, yb + 1)

@shape('TALL PLANT', 'TALL PLANT', 'PLANT', 1, 1, 'FURN', up=28, flags=FLAG_SHADOW)
def _(a):
    yb = a.h - 2
    a.rect(11, yb - 24, 2, 14, (110, 80, 50))
    leaves(a, [(12, yb - 40, 9), (6, yb - 32, 7), (18, yb - 31, 7), (12, yb - 26, 7), (9, yb - 46, 5), (16, yb - 45, 5)])
    pot(a, yb + 1, 5, 14, 11)

@shape('FLOWERS', 'FLOWERS', 'PLANT', 1, 1, 'FURN', flags=FLAG_SHADOW)
def _(a):
    yb = a.h - 2
    st = a.c(LEAF[1])
    heads = ((7, yb - 18), (12, yb - 21), (17, yb - 17))
    for x0, y0 in heads:
        a.line([(x0, y0 + 3), (12, yb - 9)], st)
    for x0, y0 in heads:
        a.rect(x0 - 2, y0 - 1, 5, 3, B); a.rect(x0 - 1, y0 - 2, 3, 5, B)
        a.px(x0, y0, (250, 230, 120)); a.px(x0 - 1, y0 - 1, L)
    leaves(a, [(9, yb - 11, 3), (15, yb - 11, 3)])
    pot(a, yb + 1, 7, 10, 8)

@shape('CACTUS', 'CACTUS', 'PLANT', 1, 1, 'FURN', up=2, flags=FLAG_SHADOW)
def _(a):
    yb = a.h - 2
    g = [a.c(LEAF[i]) for i in range(4)]
    a.rrect((8, yb - 25, 15, yb - 8), 3, g[2], g[0]); a.rect(10, yb - 23, 1, 13, g[3])
    a.rrect((3, yb - 19, 8, yb - 12), 2, g[2], g[0]); a.rrect((16, yb - 22, 21, yb - 14), 2, g[2], g[0])
    for p in ((11, yb - 26), (12, yb - 26), (12, yb - 27)): a.px(p[0], p[1], (240, 120, 160))
    for y in range(yb - 22, yb - 9, 4): a.px(13, y, g[1])
    pot(a, yb + 1, 6, 12, 8)

@shape('BONSAI', 'BONSAI', 'PLANT', 1, 1, 'SMALL')
def _(a):
    yb = a.h - 3
    a.line([(12, yb - 4), (10, yb - 9), (14, yb - 13)], (110, 80, 50))
    leaves(a, [(8, yb - 13, 4), (15, yb - 15, 4), (12, yb - 18, 3)])
    a.box(5, yb - 5, 14, 5); a.rect(6, yb - 4, 12, 1, L)

# ---- ornaments
@shape('TV', 'TV', 'ORNAMENT', 1, 1, 'SMALL')
def _(a):
    yb = a.h - 2; x = 3
    a.line([(x + 6, yb - 15), (x + 3, yb - 20)], O); a.line([(x + 11, yb - 15), (x + 14, yb - 20)], O)
    a.box(x, yb - 15, 18, 15); a.rect(x + 1, yb - 14, 16, 1, L)
    a.rect(x + 3, yb - 12, 10, 8, (70, 150, 200)); a.rect(x + 3, yb - 12, 10, 3, (110, 190, 230)); a.px(x + 4, yb - 11, (230, 250, 255))
    a.rect(x + 14, yb - 11, 2, 2, (230, 90, 80)); a.rect(x + 14, yb - 7, 2, 1, L)

@shape('COMPUTER', 'COMPUTER', 'ORNAMENT', 1, 1, 'SMALL')
def _(a):
    yb = a.h - 2; g = (140, 220, 170)
    a.box(3, yb - 18, 18, 13, L); a.rect(5, yb - 16, 14, 9, (60, 90, 120))
    a.rect(6, yb - 15, 6, 1, g); a.rect(6, yb - 13, 9, 1, g); a.rect(6, yb - 11, 4, 1, g)
    a.box(10, yb - 6, 4, 3, S)
    a.box(4, yb - 3, 16, 4, L); a.rect(6, yb - 2, 12, 1, S)

@shape('DESK LAMP', 'DESK LAMP', 'ORNAMENT', 1, 1, 'SMALL')
def _(a):
    yb = a.h - 2
    a.poly([(8, yb - 20), (16, yb - 20), (19, yb - 13), (5, yb - 13)], B, O); a.rect(8, yb - 19, 2, 5, H)
    a.rect(5, yb - 12, 14, 1, (255, 236, 160))
    a.rect(11, yb - 12, 2, 10, (110, 110, 120))
    a.box(7, yb - 3, 10, 4, S)

@shape('FLOOR LAMP', 'FLOOR LAMP', 'ORNAMENT', 1, 1, 'FURN', up=24, flags=FLAG_SHADOW)
def _(a):
    yb = a.h - 2
    a.poly([(7, 2), (17, 2), (21, 14), (3, 14)], B, O); a.rect(8, 4, 3, 9, H); a.rect(4, 13, 16, 1, S)
    a.rect(11, 15, 2, yb - 18, (120, 120, 132)); a.rect(11, 15, 1, yb - 18, (170, 170, 180))
    a.ellipse((5, yb - 4, 18, yb + 1), O); a.ellipse((6, yb - 3, 17, yb), S)

@shape('BOOKSHELF', 'BOOKSHELF', 'ORNAMENT', 2, 1, 'FURN', up=22, flags=FLAG_SHADOW)
def _(a):
    yb = a.h - 2; x = 1; w = 46; h = 44; y = yb - h
    a.box(x, y, w, h); a.rect(x + 1, y + 1, w - 2, 4, L)
    books = [(220, 90, 80), (90, 140, 210), (240, 200, 90)]
    for sy in (y + 7, y + 20):
        a.rect(x + 3, sy, w - 6, 11, S)
        bx = x + 4; k = sy
        while bx < x + w - 6:
            bw = 3 + (k % 2); bc = books[k % len(books)]; bh = 9 - (k % 3 == 0)
            a.rect(bx, sy + 11 - bh, bw, bh, bc); a.rect(bx, sy + 11 - bh, 1, bh, mix(bc, (255, 255, 255), 0.35))
            bx += bw + 1; k += 3
        a.rect(x + 3, sy + 11, w - 6, 2, L)
    a.rect(x + 3, y + 33, w - 6, 7, S); a.rect(x + 5, y + 35, 8, 4, L); a.rect(x + w - 14, y + 35, 8, 4, L)

@shape('DRESSER', 'DRESSER', 'ORNAMENT', 1, 1, 'FURN', up=12, lift=31, flags=FLAG_SHADOW)
def _(a):
    yb = a.h - 2; y = yb - 33
    a.box(1, y, 22, 6, L); a.rect(2, y + 1, 20, 1, H)
    a.box(1, y + 5, 22, 28)
    for dy in (8, 17, 26):
        a.rect(3, y + dy - 1, 18, 1, S); a.rect(10, y + dy + 2, 4, 2, (240, 210, 120))
    a.rect(2, yb, 3, 2, O); a.rect(19, yb, 3, 2, O)

@shape('TOY BOX', 'TOY BOX', 'ORNAMENT', 1, 1, 'FURN', flags=FLAG_SHADOW)
def _(a):
    yb = a.h - 2
    a.ellipse((4, yb - 22, 11, yb - 15), (240, 200, 90), (160, 120, 40)); a.ellipse((12, yb - 21, 19, yb - 14), (110, 170, 230), (60, 100, 150))
    a.box(1, yb - 16, 22, 6, L); a.rect(2, yb - 15, 20, 1, H)
    a.box(2, yb - 11, 20, 12); a.rect(8, yb - 8, 8, 4, L); a.rect(9, yb - 7, 6, 2, H)

@shape('GLOBE', 'GLOBE', 'ORNAMENT', 1, 1, 'SMALL')
def _(a):
    yb = a.h - 2
    a.ellipse((5, yb - 21, 18, yb - 8), (40, 70, 110)); a.ellipse((6, yb - 20, 17, yb - 9), (90, 150, 210))
    a.poly([(8, yb - 17), (12, yb - 18), (11, yb - 13), (8, yb - 14)], (110, 180, 110)); a.rect(13, yb - 13, 3, 2, (110, 180, 110))
    a.px(8, yb - 19, (200, 230, 250))
    a.d.arc((3, yb - 23, 20, yb - 6), 300, 120, fill=a.c((120, 120, 130)))
    a.rect(11, yb - 7, 2, 4, S); a.box(6, yb - 3, 12, 4, B)

@shape('TROPHY', 'TROPHY', 'ORNAMENT', 1, 1, 'SMALL')
def _(a):
    yb = a.h - 2
    a.box(5, yb - 21, 14, 8, B); a.rect(6, yb - 20, 3, 6, H); a.rect(6, yb - 20, 12, 1, L)
    a.rect(3, yb - 20, 2, 5, O); a.rect(19, yb - 20, 2, 5, O); a.px(4, yb - 19, L); a.px(19, yb - 19, S)
    a.poly([(7, yb - 14), (16, yb - 14), (13, yb - 10), (10, yb - 10)], B, O)
    a.rect(11, yb - 10, 2, 4, S)
    a.box(6, yb - 6, 12, 6, (120, 80, 50), (70, 44, 30)); a.rect(8, yb - 4, 8, 2, (240, 210, 120))

@shape('BALLOON', 'BALLOON', 'ORNAMENT', 1, 1, 'FURN', up=14)
def _(a):
    yb = a.h - 2
    a.ellipse((5, 1, 18, 17), O); a.ellipse((6, 2, 17, 16), B); a.ellipse((8, 4, 12, 9), L); a.px(9, 5, H)
    a.poly([(11, 17), (13, 17), (12, 19)], O)
    a.line([(12, 19), (10, 25), (13, 31), (12, yb - 3)], (120, 110, 120))
    a.box(8, yb - 3, 8, 4, (150, 150, 160), (90, 90, 100))

@shape('FISH TANK', 'FISH TANK', 'ORNAMENT', 1, 1, 'SMALL')
def _(a):
    yb = a.h - 2
    a.box(1, yb - 20, 22, 18, (150, 210, 236), O); a.rect(2, yb - 19, 20, 3, (190, 230, 246))
    a.rect(2, yb - 6, 20, 3, (230, 210, 150))
    a.rect(6, yb - 13, 5, 3, B); a.px(5, yb - 12, B); a.px(10, yb - 12, (40, 40, 50)); a.rect(14, yb - 10, 4, 2, L)
    a.line([(18, yb - 6), (18, yb - 12)], (90, 170, 100)); a.line([(4, yb - 6), (4, yb - 10)], (90, 170, 100))
    a.box(1, yb - 3, 22, 4, S)

@shape('BED', 'BED', 'ORNAMENT', 1, 2, 'FURN', up=10, flags=FLAG_SHADOW, seat=(SEAT_SLEEP, 34, 12))
def _(a):
    yb = a.h - 2; top = 2
    wd, wo, wl = (150, 100, 66), (80, 50, 34), (186, 134, 92)
    a.box(1, top, 22, 14, wd, wo); a.rect(2, top + 1, 20, 2, wl)
    a.box(2, top + 10, 20, yb - top - 10, (250, 248, 240), O)
    a.rrect((5, top + 12, 18, top + 18), 2, (255, 255, 255), O)
    a.box(2, top + 22, 20, yb - top - 24, B); a.rect(3, top + 23, 18, 2, L)
    for y in range(top + 28, yb - 4, 5): a.rect(3, y, 18, 1, S)
    a.box(1, yb - 3, 22, 5, wd, wo)

@shape('TENT', 'TENT', 'ORNAMENT', 2, 2, 'FURN', up=6, flags=FLAG_SHADOW, seat=(SEAT_SLEEP, 51, 24))
def _(a):
    yb = a.h - 2
    a.poly([(24, 2), (46, yb), (2, yb)], B, O)
    a.poly([(24, 2), (46, yb), (30, yb)], S)
    a.line([(24, 2), (46, yb)], O); a.line([(24, 3), (4, yb - 1)], L)
    a.poly([(24, 16), (32, yb), (16, yb)], (60, 40, 50))
    a.line([(24, 16), (16, yb)], O); a.line([(24, 16), (32, yb)], O)
    a.rect(2, yb, 45, 1, O)

# ---- mats (2x2 unless said)
def rug_base(a, inset=2):
    a.rrect((inset, inset + 2, a.w - inset - 1, a.h - inset - 2), 3, B, O)
    for k in range(inset + 2, a.w - inset - 2, 3): a.px(k, a.h - inset - 1, S)
GOLD_TRIM = (240, 200, 110)
@shape('PLAIN RUG', 'RUG', 'MAT', 2, 2, 'MAT')
def _(a):
    rug_base(a); a.rrect((5, 7, a.w - 6, a.h - 7), 2, None, L)
@shape('DIAMOND RUG', 'DIAMOND RUG', 'MAT', 2, 2, 'MAT')
def _(a):
    rug_base(a); g = GOLD_TRIM
    a.rrect((5, 7, a.w - 6, a.h - 7), 2, None, g)
    for i in range(9, a.w - 8, 6): a.px(i, 9, g); a.px(i, a.h - 10, g)
    cx, cy = a.w // 2, a.h // 2
    a.poly([(cx, cy - 10), (cx + 15, cy), (cx, cy + 10), (cx - 15, cy)], L, g)
    a.poly([(cx, cy - 4), (cx + 6, cy), (cx, cy + 4), (cx - 6, cy)], g)
@shape('STRIPE RUG', 'STRIPED RUG', 'MAT', 2, 2, 'MAT')
def _(a):
    rug_base(a)
    for y in range(8, a.h - 8, 6): a.rect(4, y, a.w - 8, 3, L)
@shape('ROUND RUG', 'ROUND RUG', 'MAT', 2, 2, 'MAT')
def _(a):
    a.ellipse((2, 4, a.w - 3, a.h - 3), O); a.ellipse((3, 5, a.w - 4, a.h - 4), B)
    a.ellipse((8, 10, a.w - 9, a.h - 9), None, outline=L); a.ellipse((15, 17, a.w - 16, a.h - 16), L)
@shape('STAR RUG', 'STAR RUG', 'MAT', 2, 2, 'MAT')
def _(a):
    rug_base(a)
    a.poly(star(a.w / 2, a.h / 2, 15, 6), (250, 226, 120), (200, 160, 60))
@shape('BALL RUG', 'BALL RUG', 'MAT', 2, 2, 'MAT')
def _(a):
    wh = (250, 248, 244)
    a.ellipse((3, 4, a.w - 4, a.h - 3), O); a.ellipse((4, 5, a.w - 5, a.h - 4), wh)
    a.d.chord((4, 5, a.w - 5, a.h - 4), 180, 360, fill=B)
    a.rect(4, a.h // 2, a.w - 8, 2, O)
    a.ellipse((18, 19, 29, 30), O); a.ellipse((20, 21, 27, 28), wh)
@shape('BIG RUG', 'BIG RUG', 'MAT', 3, 2, 'MAT')
def _(a):
    rug_base(a); g = GOLD_TRIM
    a.rrect((5, 7, a.w - 6, a.h - 7), 2, None, g)
    for i in range(9, a.w - 8, 6): a.px(i, 9, g); a.px(i, a.h - 10, g)
    for cx in (18, 36, 54):
        cy = a.h // 2
        a.poly([(cx, cy - 8), (cx + 8, cy), (cx, cy + 8), (cx - 8, cy)], L, g)

# ---- cushions (small)
@shape('CUSHION', 'CUSHION', 'CUSHION', 1, 1, 'SMALL', seat=(SEAT_SIT, 18, 12))
def _(a):
    yb = a.h - 4; x = 3
    a.rrect((x, yb - 11, x + 17, yb), 4, B, O)
    a.rrect((x + 2, yb - 10, x + 15, yb - 6), 2, L)
    a.rect(x + 3, yb - 3, 12, 1, S); a.px(x + 8, yb - 6, O); a.px(x + 9, yb - 6, O)
@shape('HEART CUSHION', 'HEART CUSHION', 'CUSHION', 1, 1, 'SMALL', seat=(SEAT_SIT, 18, 12))
def _(a):
    yb = a.h - 3
    a.ellipse((3, yb - 17, 12, yb - 8), O); a.ellipse((11, yb - 17, 20, yb - 8), O)
    a.poly([(3, yb - 12), (20, yb - 12), (11, yb)], O)
    a.ellipse((4, yb - 16, 11, yb - 9), B); a.ellipse((12, yb - 16, 19, yb - 9), B)
    a.poly([(5, yb - 11), (18, yb - 11), (11, yb - 2)], B)
    a.ellipse((5, yb - 15, 9, yb - 12), L); a.px(6, yb - 14, H)
@shape('STAR CUSHION', 'STAR CUSHION', 'CUSHION', 1, 1, 'SMALL', seat=(SEAT_SIT, 18, 12))
def _(a):
    yb = a.h - 3; cx, cy = 11.5, yb - 9
    a.poly(star(cx, cy, 10, 4.5), B, O)
    a.poly([(cx, cy - 7), (cx + 2, cy - 2), (cx - 3, cy - 2)], L)
@shape('BALL CUSHION', 'BALL CUSHION', 'CUSHION', 1, 1, 'SMALL', seat=(SEAT_SIT, 18, 12))
def _(a):
    yb = a.h - 3; wh = (250, 248, 244)
    a.ellipse((3, yb - 17, 20, yb), O); a.ellipse((4, yb - 16, 19, yb - 1), wh)
    a.d.chord((4, yb - 16, 19, yb - 1), 180, 360, fill=B)
    a.rect(4, yb - 9, 16, 1, O); a.ellipse((9, yb - 11, 14, yb - 6), O); a.ellipse((10, yb - 10, 13, yb - 7), wh)
    a.px(7, yb - 14, H); a.px(8, yb - 14, L)
@shape('PILLOW', 'PILLOW', 'CUSHION', 1, 1, 'SMALL', seat=(SEAT_SIT, 18, 12))
def _(a):
    yb = a.h - 3
    a.poly([(2, yb - 13), (21, yb - 13), (19, yb), (4, yb)], O)
    a.rect(4, yb - 12, 16, 11, B); a.rect(4, yb - 12, 16, 3, L)
    for k in range(5, 20, 4): a.px(k, yb - 5, S); a.px(k + 2, yb - 3, S)

# ---- the doll stand (not in the catalogue: every doll stands on one)
@shape('DOLL STAND', 'DOLL STAND', 'DOLL', 1, 1, 'SMALL', flags=FLAG_HIDDEN)
def _(a):
    yb = a.h - 2
    a.ellipse((3, yb - 6, 20, yb), O); a.ellipse((4, yb - 5, 19, yb - 1), B); a.ellipse((6, yb - 5, 16, yb - 3), L)

# ---- the wall: a wall piece's box is hung with its bottom on the trim
WALL_H = 46
PAPER_W = (250, 246, 236)
@shape('POSTER', 'POSTER', 'WALLART', 1, 1, 'WALL', size=(24, WALL_H))
def _(a):
    x, y = 3, 18
    a.box(x, y, 18, 24, PAPER_W); a.rect(x + 2, y + 2, 14, 20, B)
    a.ellipse((x + 4, y + 6, x + 13, y + 15), (250, 250, 250), O)
    a.d.chord((x + 4, y + 6, x + 13, y + 15), 180, 360, fill=a.c((230, 80, 70)), outline=O)
    a.rect(x + 4, y + 10, 10, 1, O); a.rect(x + 8, y + 10, 2, 1, (250, 250, 250))
    a.px(x + 8, y + 1, (120, 120, 130))
@shape('STAR POSTER', 'STAR POSTER', 'WALLART', 1, 1, 'WALL', size=(24, WALL_H))
def _(a):
    x, y = 3, 18
    a.box(x, y, 18, 24, PAPER_W); a.rect(x + 2, y + 2, 14, 20, B)
    a.poly(star(x + 9, y + 11, 6, 2.6), (250, 226, 120))
    for sx, sy in ((x + 4, y + 4), (x + 14, y + 18), (x + 13, y + 5)): a.px(sx, sy, H)
@shape('PAINTING', 'PAINTING', 'WALLART', 2, 1, 'WALL', size=(48, WALL_H))
def _(a):
    x, y = 6, 16
    a.box(x, y, 36, 26, B); a.rect(x + 1, y + 1, 34, 1, L)
    a.rect(x + 3, y + 3, 30, 20, (176, 216, 240))
    a.poly([(x + 3, y + 18), (x + 12, y + 9), (x + 19, y + 15), (x + 25, y + 7), (x + 33, y + 16), (x + 33, y + 23), (x + 3, y + 23)], (120, 180, 120))
    a.poly([(x + 25, y + 7), (x + 28, y + 10), (x + 22, y + 11)], (250, 250, 250))
    a.ellipse((x + 6, y + 5, x + 10, y + 9), (250, 220, 120))
    a.rect(x + 3, y + 20, 30, 3, (96, 160, 96))
@shape('CLOCK', 'CLOCK', 'WALLART', 1, 1, 'WALL', size=(24, WALL_H))
def _(a):
    x, y = 3, 14
    a.ellipse((x, y, x + 17, y + 17), O); a.ellipse((x + 1, y + 1, x + 16, y + 16), B)
    a.ellipse((x + 3, y + 3, x + 14, y + 14), (250, 248, 240))
    for k in range(12):
        ang = k * math.pi / 6
        a.px(round(x + 8.5 + 4.6 * math.sin(ang)), round(y + 8.5 - 4.6 * math.cos(ang)), (150, 140, 140))
    a.line([(x + 8, y + 8), (x + 8, y + 5)], O); a.line([(x + 8, y + 8), (x + 11, y + 9)], O)
    a.rect(x + 8, y + 18, 1, 6, S); a.ellipse((x + 6, y + 23, x + 10, y + 27), B, O)
@shape('PENNANT', 'PENNANT', 'WALLART', 1, 1, 'WALL', size=(24, WALL_H))
def _(a):
    a.rect(2, 18, 20, 2, (120, 80, 50))
    a.poly([(3, 20), (21, 20), (12, 40)], B, O)
    a.poly([(5, 21), (19, 21), (12, 30)], L)
    a.rect(10, 24, 4, 3, PAPER_W)
@shape('CALENDAR', 'CALENDAR', 'WALLART', 1, 1, 'WALL', size=(24, WALL_H))
def _(a):
    x, y = 4, 15
    a.box(x, y, 16, 22, (250, 248, 242)); a.rect(x + 1, y + 1, 14, 5, B)
    for r in range(4):
        for c in range(4):
            a.px(x + 3 + c * 3, y + 9 + r * 3, (150, 150, 160))
    a.rect(x + 9, y + 12, 2, 2, (230, 80, 80))
    a.px(x + 7, y - 1, (120, 120, 130)); a.px(x + 8, y - 1, (120, 120, 130))
@shape('WALL SHELF', 'WALL SHELF', 'WALLART', 2, 1, 'WALL', size=(48, WALL_H))
def _(a):
    y = 32
    a.box(3, y, 42, 5, L); a.rect(4, y + 1, 40, 1, H)
    a.rect(8, y + 5, 3, 4, S); a.rect(37, y + 5, 3, 4, S)
    a.box(7, y - 10, 7, 10, (110, 170, 230)); a.rect(8, y - 9, 2, 8, (160, 210, 250))
    a.ellipse((18, y - 9, 26, y), (240, 200, 90), O)
    a.box(31, y - 13, 4, 13, (220, 90, 80)); a.box(35, y - 12, 4, 12, (110, 180, 120))
@shape('MAP', 'MAP', 'WALLART', 2, 1, 'WALL', size=(48, WALL_H))
def _(a):
    x, y = 5, 16
    land = (190, 214, 140)
    a.box(x, y, 38, 25, B); a.rect(x + 2, y + 2, 34, 21, (150, 200, 230))
    a.poly([(x + 5, y + 6), (x + 15, y + 4), (x + 18, y + 10), (x + 12, y + 18), (x + 5, y + 15)], land)
    a.poly([(x + 21, y + 8), (x + 31, y + 6), (x + 33, y + 17), (x + 24, y + 20)], land)
    a.line([(x + 9, y + 9), (x + 13, y + 14), (x + 26, y + 12), (x + 29, y + 16)], (200, 160, 100))
    for p in ((x + 9, y + 9), (x + 13, y + 14), (x + 26, y + 12), (x + 29, y + 16)): a.px(p[0], p[1], (220, 70, 70))
BADGE_SLOT = (6, 22, 4, 5)   # the first slot's x, y, then the step across and down
@shape('BADGE CASE', 'BADGE CASE', 'WALLART', 1, 1, 'WALL', size=(24, WALL_H), flags=FLAG_BADGES)
def _(a):
    x, y = 2, 17
    a.box(x, y, 20, 15); a.rect(x + 1, y + 1, 18, 1, L)
    a.rect(x + 2, y + 3, 16, 10, (60, 40, 70))
    bx, by, dx, dy = BADGE_SLOT
    for i in range(8):
        a.rect(bx + (i % 4) * dx, by + (i // 4) * dy, 3, 3, (90, 70, 100))

# windows: the sky is the first two fixed colours (swapped at night)
FRAME, FRAME_E = (250, 250, 244), (150, 150, 150)
def curtains(a, x0, x1, y, h):
    for side in (x0 - 3, x1 - 3):
        a.box(side, y - 2, 6, h + 2, B); a.rect(side + 1, y - 1, 1, h, L); a.rect(side + 4, y - 1, 1, h, S)
    a.rect(x0 - 4, y - 4, x1 - x0 + 8, 2, (150, 110, 80))
@shape('WINDOW', 'WINDOW', 'WINDOW', 1, 1, 'WALL', size=(24, WALL_H), flags=FLAG_SKY)
def _(a):
    s0, s1 = sky(a); x, y = 1, 15
    a.box(x, y, 22, 26, FRAME, FRAME_E); a.rect(x + 3, y + 3, 16, 20, s0); a.rect(x + 3, y + 3, 16, 7, s1)
    a.rect(x + 10, y + 3, 2, 20, FRAME); a.rect(x + 3, y + 12, 16, 2, FRAME)
    for i in range(4): a.px(x + 5 + i, y + 8 - i, (240, 250, 255))
    a.rect(x - 1, y + 25, 24, 3, FRAME_E); a.rect(x, y + 25, 22, 2, FRAME)
    curtains(a, x, x + 22, y, 27)
@shape('ROUND WINDOW', 'ROUND WINDOW', 'WINDOW', 1, 1, 'WALL', size=(24, WALL_H), flags=FLAG_SKY)
def _(a):
    s0, s1 = sky(a)
    a.ellipse((2, 15, 21, 34), O); a.ellipse((3, 16, 20, 33), B); a.ellipse((6, 19, 17, 30), s0)
    a.d.chord((6, 19, 17, 30), 180, 360, fill=s1)
    a.rect(11, 19, 1, 12, B); a.rect(6, 24, 12, 1, B); a.px(8, 21, (240, 250, 255))
@shape('DOUBLE WINDOW', 'DOUBLE WINDOW', 'WINDOW', 2, 1, 'WALL', size=(48, WALL_H), flags=FLAG_SKY)
def _(a):
    s0, s1 = sky(a); x, y = 6, 15
    a.box(x, y, 36, 26, FRAME, FRAME_E); a.rect(x + 3, y + 3, 30, 20, s0); a.rect(x + 3, y + 3, 30, 7, s1)
    for xx in (x + 12, x + 22): a.rect(xx, y + 3, 2, 20, FRAME)
    a.rect(x + 3, y + 12, 30, 2, FRAME)
    for i in range(4): a.px(x + 5 + i, y + 8 - i, (240, 250, 255))
    a.rect(x - 1, y + 25, 38, 3, FRAME_E); a.rect(x, y + 25, 36, 2, FRAME)
    curtains(a, x, x + 36, y, 27)
@shape('SHUTTER WINDOW', 'SHUTTER WINDOW', 'WINDOW', 1, 1, 'WALL', size=(24, WALL_H), flags=FLAG_SKY)
def _(a):
    s0, s1 = sky(a); x, y = 5, 16
    a.box(x, y, 14, 22, FRAME, FRAME_E); a.rect(x + 2, y + 2, 10, 18, s0); a.rect(x + 2, y + 2, 10, 6, s1)
    a.rect(x + 6, y + 2, 2, 18, FRAME)
    for sx in (x - 5, x + 13):
        a.box(sx, y, 6, 22)
        for k in range(y + 3, y + 20, 3): a.rect(sx + 1, k, 4, 1, S)
    a.rect(x - 1, y + 21, 16, 2, FRAME_E)

# ---- wallpaper: a 24 x 24 tile repeated over the wall (above the trim)
def paper(key, name):
    return shape(key, name, 'WALLPAPER', 1, 1, 'PAPER', size=(24, 24))
@paper('PLAIN WALL', 'PLAIN WALLPAPER')
def _(a):
    a.rect(0, 0, 24, 24, B); a.px(5, 6, L); a.px(17, 18, L)
@paper('STRIPE WALL', 'STRIPED WALLPAPER')
def _(a):
    a.rect(0, 0, 24, 24, B)
    for x in (5, 17): a.rect(x, 0, 2, 24, L)
    a.px(11, 7, S); a.px(23, 19, S)
@paper('DOT WALL', 'DOTTED WALLPAPER')
def _(a):
    a.rect(0, 0, 24, 24, B)
    for x, y in ((4, 4), (16, 4), (10, 16), (22, 16)): a.rect(x, y, 2, 2, L)
@paper('FLORAL WALL', 'FLORAL WALLPAPER')
def _(a):
    a.rect(0, 0, 24, 24, B)
    for x, y in ((6, 6), (18, 18)):
        for dx, dy in ((0, -2), (2, 0), (0, 2), (-2, 0)): a.px(x + dx, y + dy, L)
        a.px(x, y, (240, 200, 110))
    a.px(13, 4, S); a.px(3, 17, S)
@paper('PLAID WALL', 'PLAID WALLPAPER')
def _(a):
    a.rect(0, 0, 24, 24, B)
    a.rect(0, 10, 24, 4, L); a.rect(10, 0, 4, 24, L); a.rect(10, 10, 4, 4, H)
    a.rect(0, 2, 24, 1, S); a.rect(2, 0, 1, 24, S)
@paper('BRICK WALL', 'BRICK WALL')
def _(a):
    a.rect(0, 0, 24, 24, B)
    for r in range(4):
        y = r * 6
        a.rect(0, y + 5, 24, 1, S)
        off = 0 if r % 2 == 0 else 12
        a.rect(off, y, 1, 5, S); a.rect((off + 12) % 24, y, 1, 5, S)
        a.rect(off + 2, y + 1, 4, 1, L)
@paper('WOOD WALL', 'WOOD WALL')
def _(a):
    a.rect(0, 0, 24, 24, B)
    for x in (0, 8, 16): a.rect(x, 0, 1, 24, S); a.rect(x + 1, 0, 1, 24, L)
    a.px(4, 6, S); a.px(12, 15, S); a.px(20, 9, S)
@paper('CAVE WALL', 'CAVE WALL')
def _(a):
    a.rect(0, 0, 24, 24, B)
    a.poly([(2, 3), (9, 1), (12, 7), (6, 10)], L); a.poly([(14, 12), (21, 11), (23, 18), (16, 20)], L)
    a.line([(2, 3), (6, 10), (12, 7)], S); a.line([(14, 12), (16, 20), (23, 18)], S)
    a.px(4, 17, S); a.px(19, 4, S)
@paper('TREE WALL', 'TREE WALL')
def _(a):
    a.rect(0, 0, 24, 24, B)
    for x in (3, 11, 18): a.line([(x, 0), (x + 1, 8), (x, 16), (x + 1, 24)], S)
    a.rect(7, 4, 2, 5, L); a.rect(15, 14, 2, 5, L); a.ellipse((20, 6, 23, 9), S)
@paper('BUSH WALL', 'BUSH WALL')
def _(a):
    a.rect(0, 0, 24, 24, B)
    for x, y in ((4, 5), (14, 3), (9, 14), (20, 15), (1, 20)):
        a.ellipse((x - 3, y - 3, x + 3, y + 3), L); a.px(x + 1, y + 1, S)

# ---- trim: a 24 x 23 tile along the wall's foot
TRIM_H = 23
def trim(key, name):
    return shape(key, name, 'TRIM', 1, 1, 'TRIM', size=(24, TRIM_H))
@trim('PANEL TRIM', 'PANEL TRIM')
def _(a):
    a.rect(0, 0, 24, 1, O); a.rect(0, 1, 24, 2, L); a.rect(0, 3, 24, 16, B)
    a.rect(4, 5, 18, 11, S); a.rect(5, 6, 16, 9, B); a.rect(5, 6, 16, 1, L)
    a.rect(0, 19, 24, 4, O); a.rect(0, 19, 24, 1, S)
@trim('PLAIN TRIM', 'PLAIN TRIM')
def _(a):
    a.rect(0, 0, 24, 1, O); a.rect(0, 1, 24, 18, B); a.rect(0, 1, 24, 2, L)
    a.rect(0, 19, 24, 4, O); a.rect(0, 19, 24, 1, S)
@trim('BEAD TRIM', 'BEADBOARD TRIM')
def _(a):
    a.rect(0, 0, 24, 1, O); a.rect(0, 1, 24, 2, L); a.rect(0, 3, 24, 16, B)
    for x in range(2, 24, 4): a.rect(x, 4, 1, 15, S); a.rect(x + 1, 4, 1, 15, L)
    a.rect(0, 19, 24, 4, O); a.rect(0, 19, 24, 1, S)
@trim('TILE TRIM', 'TILE TRIM')
def _(a):
    a.rect(0, 0, 24, 1, O); a.rect(0, 1, 24, 18, B)
    for x in (0, 8, 16): a.rect(x, 1, 1, 18, S)
    a.rect(0, 10, 24, 1, S)
    for x in (2, 10, 18): a.rect(x, 3, 3, 1, H); a.rect(x, 12, 3, 1, H)
    a.rect(0, 19, 24, 4, O); a.rect(0, 19, 24, 1, S)

# ---- floors: a 48 x 48 tile, repeated
def ground(key, name):
    return shape(key, name, 'FLOOR', 2, 2, 'GROUND', size=(48, 48))
@ground('PLANK FLOOR', 'PLANK FLOOR')
def _(a):
    a.rect(0, 0, 48, 48, B)
    for i, y in enumerate(range(0, 48, 8)):
        a.rect(0, y, 48, 1, L); a.rect(0, y + 7, 48, 1, S)
        a.rect((i * 29 + 11) % 48, y + 1, 1, 6, S)
@ground('WIDE PLANK FLOOR', 'WIDE PLANK FLOOR')
def _(a):
    a.rect(0, 0, 48, 48, B)
    for i, y in enumerate(range(0, 48, 12)):
        a.rect(0, y, 48, 1, L); a.rect(0, y + 11, 48, 1, S)
        a.rect((i * 31 + 7) % 48, y + 1, 1, 10, S)
        a.rect((i * 17 + 20) % 44, y + 5, 4, 1, S)
@ground('CHECKER FLOOR', 'CHECKER FLOOR')
def _(a):
    for r in range(4):
        for c in range(4):
            a.rect(c * 12, r * 12, 12, 12, B if (r + c) % 2 == 0 else L)
            a.rect(c * 12, r * 12, 12, 1, H if (r + c) % 2 else L)
@ground('CARPET FLOOR', 'CARPET')
def _(a):
    a.rect(0, 0, 48, 48, B)
    for k in range(18):
        x, y = (k * 29 + 7) % 48, (k * 17 + 3) % 48
        a.px(x, y, L if k % 2 else S)
@ground('TATAMI FLOOR', 'TATAMI')
def _(a):
    a.rect(0, 0, 48, 48, B)
    for y in range(0, 48, 2): a.rect(0, y, 48, 1, L)
    a.rect(0, 0, 48, 2, S); a.rect(23, 0, 2, 24, S); a.rect(0, 24, 48, 2, S); a.rect(11, 24, 2, 24, S); a.rect(35, 24, 2, 24, S)
@ground('GRASS FLOOR', 'GRASS')
def _(a):
    a.rect(0, 0, 48, 48, B)
    for k in range(14):
        x, y = (k * 23 + 5) % 46, (k * 31 + 9) % 46 + 1
        a.px(x, y, S); a.px(x + 2, y - 1, S); a.px(x + 1, y, L)
@ground('SAND FLOOR', 'SAND')
def _(a):
    a.rect(0, 0, 48, 48, B)
    for k in range(24):
        a.px((k * 19 + 3) % 48, (k * 23 + 11) % 48, S if k % 3 else L)
@ground('STONE FLOOR', 'STONE FLOOR')
def _(a):
    a.rect(0, 0, 48, 48, B)
    for (x, y, w, h) in ((0, 0, 20, 14), (20, 0, 28, 14), (0, 14, 12, 18), (12, 14, 22, 18), (34, 14, 14, 18), (0, 32, 26, 16), (26, 32, 22, 16)):
        a.rect(x, y, w, 1, S); a.rect(x, y, 1, h, S); a.rect(x + 1, y + 1, w - 2, 1, L)

# ---- added later (shapes are append-only too): metal posters, wall paints, floors
# A metal poster: a tin sheet with a rolled edge, a rivet in each corner and a
# sheen across it, the motif in its own fixed colours.
RIVET, RIVET_D = (226, 228, 234), (96, 96, 110)
def tin(a, x, y, w, h):
    a.rect(x, y, w, h, O); a.rect(x + 1, y + 1, w - 2, h - 2, B)
    a.rect(x + 1, y + 1, w - 2, 1, H); a.rect(x + 1, y + 2, 1, h - 3, L)
    a.rect(x + 1, y + h - 2, w - 2, 1, S); a.rect(x + w - 2, y + 2, 1, h - 3, S)
    for k in range(4):   # the sheen: two thin diagonal glints
        a.px(x + w - 6 + k, y + 6 - k, L); a.px(x + w - 9 + k, y + 8 - k, L)
    for rx, ry in ((x + 2, y + 2), (x + w - 3, y + 2), (x + 2, y + h - 3), (x + w - 3, y + h - 3)):
        a.px(rx, ry, RIVET); a.px(rx + 1, ry + 1, RIVET_D)
def metal_poster(key, name, w=1):
    return shape(key, name, 'WALLART', w, 1, 'WALL', size=(24 * w, WALL_H))
@metal_poster('BOLT METAL POSTER', 'BOLT METAL POSTER')
def _(a):
    x, y = 3, 17; tin(a, x, y, 18, 25)
    a.poly([(x + 11, y + 4), (x + 5, y + 13), (x + 9, y + 13), (x + 7, y + 21), (x + 13, y + 10), (x + 9, y + 10)], (250, 214, 72), O)
@metal_poster('FLAME METAL POSTER', 'FLAME METAL POSTER')
def _(a):
    x, y = 3, 17; tin(a, x, y, 18, 25)
    a.poly([(x + 9, y + 4), (x + 14, y + 12), (x + 14, y + 17), (x + 9, y + 21), (x + 4, y + 17), (x + 4, y + 12), (x + 7, y + 9), (x + 8, y + 13)], (236, 96, 60), O)
    a.poly([(x + 9, y + 10), (x + 12, y + 15), (x + 11, y + 19), (x + 7, y + 19), (x + 6, y + 15)], (250, 170, 70))
    a.poly([(x + 9, y + 14), (x + 10, y + 17), (x + 8, y + 18)], (252, 230, 120))
@metal_poster('WAVE METAL POSTER', 'WAVE METAL POSTER')
def _(a):
    x, y = 3, 17; tin(a, x, y, 18, 25)
    sea, foam = (90, 170, 226), (236, 246, 252)
    a.rect(x + 3, y + 12, 12, 9, sea)
    for k in range(12):
        wy = y + 11 + round(1.5 * math.sin(k * 0.9))
        a.px(x + 3 + k, wy, foam); a.px(x + 3 + k, y + 16 + round(1.2 * math.sin(k * 0.9 + 2)), foam)
    a.ellipse((x + 10, y + 4, x + 14, y + 8), (250, 220, 110))
@metal_poster('LEAF METAL POSTER', 'LEAF METAL POSTER')
def _(a):
    x, y = 3, 17; tin(a, x, y, 18, 25)
    a.poly([(x + 9, y + 3), (x + 14, y + 9), (x + 13, y + 16), (x + 9, y + 20), (x + 5, y + 16), (x + 4, y + 9)], (96, 176, 92), O)
    a.line([(x + 9, y + 6), (x + 9, y + 22)], (60, 110, 60))
    for k in (9, 13): a.line([(x + 9, y + k + 2), (x + 12, y + k)], (60, 110, 60)); a.line([(x + 9, y + k + 2), (x + 6, y + k)], (60, 110, 60))
@metal_poster('ROUND METAL SIGN', 'ROUND METAL SIGN')
def _(a):
    cx, cy = 11.5, 29
    a.ellipse((cx - 10, cy - 10, cx + 10, cy + 10), O); a.ellipse((cx - 9, cy - 9, cx + 9, cy + 9), B)
    a.d.arc((cx - 9, cy - 9, cx + 9, cy + 9), 200, 290, fill=H); a.d.arc((cx - 9, cy - 9, cx + 9, cy + 9), 20, 110, fill=S)
    a.ellipse((cx - 6, cy - 6, cx + 6, cy + 6), None, L)
    a.poly(star(cx, cy, 4.6, 2), (250, 246, 236))
    for rx, ry in ((cx, cy - 8), (cx, cy + 8), (cx - 8, cy), (cx + 8, cy)):
        a.px(round(rx), round(ry), RIVET)
    a.px(11, 18, (120, 120, 130)); a.px(12, 18, (120, 120, 130))
@metal_poster('WIDE METAL POSTER', 'WIDE METAL POSTER', w=2)
def _(a):
    x, y = 5, 18; tin(a, x, y, 38, 22)
    wh, bk = (246, 244, 238), (50, 50, 60)
    for c in range(8):   # a checkered band
        a.rect(x + 3 + c * 4, y + 4, 4, 3, wh if c % 2 == 0 else bk); a.rect(x + 3 + c * 4, y + 7, 4, 3, bk if c % 2 == 0 else wh)
    for k in range(3):   # chevrons, racing right
        cx = x + 8 + k * 9
        a.poly([(cx, y + 12), (cx + 4, y + 12), (cx + 8, y + 15), (cx + 4, y + 18), (cx, y + 18), (cx + 4, y + 15)], wh)

# wall paints
@paper('PAINT WALL', 'PAINTED WALL')
def _(a):
    a.rect(0, 0, 24, 24, B)
    for k in range(9):   # a roller's faint streaks
        x, y = (k * 7 + 3) % 24, (k * 11 + 5) % 24
        a.rect(x, y, 1, 3, L if k % 2 else S)
@paper('HARLEQUIN WALL', 'HARLEQUIN WALL')
def _(a):
    a.rect(0, 0, 24, 24, B)
    for cx, cy in ((6, 6), (18, 18)):
        a.poly([(cx, cy - 6), (cx + 6, cy), (cx, cy + 6), (cx - 6, cy)], L)
    for cx, cy in ((18, 6), (6, 18)):
        a.poly([(cx, cy - 6), (cx + 6, cy), (cx, cy + 6), (cx - 6, cy)], B, S)
@paper('CHEVRON WALL', 'CHEVRON WALL')
def _(a):
    a.rect(0, 0, 24, 24, B)
    for y0 in (2, 14):
        for t in range(3):
            for x in range(24):
                a.px(x, y0 + t + abs((x % 12) - 6) // 2 - 1, L if t < 2 else S)
@paper('WAVE WALL', 'WAVE WALL')
def _(a):
    a.rect(0, 0, 24, 24, B)
    for y0 in (5, 17):
        for x in range(24):
            yy = y0 + round(2 * math.sin(x * math.pi / 6))
            a.px(x, yy, L); a.px(x, yy + 1, H if x % 6 < 3 else L)
@paper('STAR WALL', 'STARRY WALL')
def _(a):
    a.rect(0, 0, 24, 24, B)
    for x, y in ((5, 5), (17, 15)):
        a.px(x, y, H); a.px(x - 1, y, L); a.px(x + 1, y, L); a.px(x, y - 1, L); a.px(x, y + 1, L)
    for x, y in ((14, 3), (3, 15), (21, 9), (10, 20)): a.px(x, y, L)
@paper('SPONGE WALL', 'SPONGE PAINT WALL')
def _(a):
    a.rect(0, 0, 24, 24, B)
    import random
    rnd = random.Random(7)   # fixed: the same dabs every run
    for k in range(14):      # dabs of a lighter and a darker coat, wrapping round the tile
        cx, cy, v = rnd.randrange(24), rnd.randrange(24), L if k % 3 else S
        for dx, dy in ((0, 0), (1, 0), (0, 1), (-1, 0), (1, 1)):
            if rnd.random() < 0.8: a.px((cx + dx) % 24, (cy + dy) % 24, v)
@paper('CLOUD WALL', 'CLOUD MURAL')
def _(a):
    a.rect(0, 0, 24, 24, B)
    cl, cs = (250, 250, 250), (220, 232, 244)
    a.ellipse((2, 4, 10, 9), cl); a.ellipse((6, 2, 13, 8), cl); a.rect(3, 8, 9, 1, cs)
    a.ellipse((13, 15, 20, 19), cl); a.ellipse((16, 13, 22, 18), cl); a.rect(14, 19, 7, 1, cs)

# floors
@ground('CHEVRON FLOOR', 'CHEVRON FLOOR')
def _(a):
    for x in range(48):
        band, u = x // 8, x % 8
        off = u if band % 2 == 0 else 7 - u
        for y in range(48):
            k = (y + off) % 6
            plank = ((y + off) // 6 + band * 3) % 5
            a.px(x, y, S if k == 0 or u == 0 else (L if k == 1 else (L if plank == 0 else B)))
@ground('PARQUET FLOOR', 'PARQUET')
def _(a):
    for r in range(4):
        for c in range(4):
            x0, y0 = c * 12, r * 12
            a.rect(x0, y0, 12, 12, B)
            for k in range(3):
                if (r + c) % 2 == 0:
                    a.rect(x0, y0 + k * 4, 12, 1, L); a.rect(x0, y0 + k * 4 + 3, 12, 1, S)
                else:
                    a.rect(x0 + k * 4, y0, 1, 12, L); a.rect(x0 + k * 4 + 3, y0, 1, 12, S)
@ground('OCTAGON FLOOR', 'OCTAGON TILE')
def _(a):
    a.rect(0, 0, 48, 48, S)
    for r in range(4):
        for c in range(4):
            x0, y0 = c * 12, r * 12
            a.poly([(x0 + 3, y0), (x0 + 8, y0), (x0 + 11, y0 + 3), (x0 + 11, y0 + 8), (x0 + 8, y0 + 11), (x0 + 3, y0 + 11), (x0, y0 + 8), (x0, y0 + 3)], B, L)
            a.rect(x0 + 3, y0 + 2, 4, 1, H)
@ground('MARBLE FLOOR', 'MARBLE FLOOR')
def _(a):
    a.rect(0, 0, 48, 48, B)
    for x0, y0 in ((0, 0), (24, 0), (0, 24), (24, 24)):
        a.rect(x0, y0, 24, 1, L); a.rect(x0, y0, 1, 24, L)
    for (sx, sy, dx) in ((2, 3, 1), (26, 30, -1), (30, 2, 1), (5, 28, 1)):
        x = sx
        for k in range(18):
            a.px(x, sy + k, S)
            if k % 3 == 0: x += dx
            if k % 5 == 2: a.px(x + 1, sy + k, H)
@ground('METAL FLOOR', 'DIAMOND PLATE')
def _(a):
    a.rect(0, 0, 48, 48, B)
    for r in range(6):
        for c in range(6):
            x, y = c * 8 + 2, r * 8 + 3
            if (r + c) % 2 == 0:
                a.line([(x, y + 3), (x + 3, y)], H); a.line([(x + 1, y + 3), (x + 4, y)], S)
            else:
                a.line([(x, y), (x + 3, y + 3)], H); a.line([(x + 1, y), (x + 4, y + 3)], S)
    a.rect(0, 0, 48, 1, L); a.rect(0, 0, 1, 48, L)

# ---- added later: cozy village-life pieces and high-fantasy ones (this
# fork's own designs, only the genres' feel borrowed)
WOOD_D, WOOD_L = (150, 100, 66), (196, 150, 100)
CREAM_F = (246, 236, 214)
GOLD_F, GOLD_D = (240, 200, 90), (170, 120, 40)
IRON, IRON_L = (70, 70, 82), (120, 120, 134)
FLAME, FLAME_L, FLAME_C = (240, 110, 50), (250, 180, 70), (255, 240, 170)
GLOW, GLOW_L = (110, 220, 230), (210, 255, 250)

def mush_cap(a, x0, x1, top, h, spots):
    """a mushroom's cap as a dome: round on top, its rim a curve that dips
    toward you, shaded below, lit top-left; spots (cap-relative 0..1) shrink
    toward the edge"""
    wh = (250, 248, 240)
    cx, rx = (x0 + x1) / 2, (x1 - x0) / 2
    a.ellipse((x0, top, x1, top + 2 * h), O); a.ellipse((x0 + 1, top + 1, x1 - 1, top + 2 * h - 1), B)
    for x in range(x0, x1 + 1):
        t = (x - cx) / rx
        if abs(t) > 1: continue
        ry = top + h + round(h * 0.35 * math.sqrt(max(0.0, 1 - t * t)))
        for y in range(ry + 1, top + 2 * h + 1): a.px(x, y, 0)
        a.px(x, ry, O)
        if abs(t) < 0.92: a.px(x, ry - 1, S)
        if abs(t) < 0.75: a.px(x, ry - 2, S) if abs(t) > 0.5 else None
    a.ellipse((x0 + 3, top + 2, cx - 1, top + round(h * 0.8)), L); a.px(x0 + 5, top + 3, H); a.px(x0 + 6, top + 3, H)
    for u, v, r in spots:
        sx, sy = x0 + u * (x1 - x0), top + v * h
        a.ellipse((sx - r, sy - r * 0.8, sx + r, sy + r * 0.8), wh)

# chairs
@shape('ROCKING CHAIR', 'ROCKING CHAIR', 'CHAIR', 1, 1, 'FURN', up=6, flags=FLAG_SHADOW, seat=(SEAT_SIT, 19, 12))
def _(a):
    yb = a.h - 1
    for lx in (5, 16): a.box(lx, yb - 28, 3, 18, B)
    for y in (yb - 26, yb - 22, yb - 18): a.rect(7, y, 10, 2, L); a.rect(7, y + 2, 10, 1, S)
    a.box(3, yb - 13, 18, 5, L); a.rect(4, yb - 12, 16, 1, H)
    for lx in (4, 17): a.box(lx, yb - 9, 3, 6, S)
    a.d.arc((0, yb - 12, 23, yb + 1), 25, 155, fill=O); a.d.arc((0, yb - 13, 23, yb), 25, 155, fill=S)
@shape('WICKER CHAIR', 'WICKER CHAIR', 'CHAIR', 1, 1, 'FURN', up=8, flags=FLAG_SHADOW, seat=(SEAT_SIT, 21, 12))
def _(a):
    yb = a.h - 1
    a.ellipse((1, yb - 31, 22, yb - 10), O); a.ellipse((2, yb - 30, 21, yb - 11), B)
    for y in range(yb - 28, yb - 12, 3):
        for x in range(4, 20, 3): a.px(x + (y // 3) % 2, y, L); a.px(x + 1 + (y // 3) % 2, y + 1, S)
    a.rrect((4, yb - 15, 19, yb - 9), 2, CREAM_F, O); a.rect(5, yb - 14, 14, 1, (255, 250, 238))
    a.poly([(8, yb - 9), (15, yb - 9), (18, yb), (5, yb)], S, O); a.rect(8, yb - 5, 8, 1, L)
@shape('LOG STOOL', 'LOG STOOL', 'CHAIR', 1, 1, 'FURN', flags=FLAG_SHADOW, seat=(SEAT_SIT, 12, 12))
def _(a):
    yb = a.h - 1; ring, ring_d = (230, 196, 146), (196, 154, 104)
    a.box(5, yb - 12, 14, 12)
    for x in (7, 11, 15): a.rect(x, yb - 9, 1, 8, S)
    a.px(9, yb - 5, L); a.px(13, yb - 3, L)
    a.ellipse((4, yb - 16, 19, yb - 9), O); a.ellipse((5, yb - 15, 18, yb - 10), ring)
    a.ellipse((8, yb - 14, 15, yb - 11), None, ring_d); a.px(11, yb - 13, ring_d)
@shape('MUSHROOM STOOL', 'MUSHROOM STOOL', 'CHAIR', 1, 1, 'FURN', up=2, flags=FLAG_SHADOW, seat=(SEAT_SIT, 8, 12))
def _(a):
    yb = a.h - 1
    mush_cap(a, 1, 22, yb - 25, 11, [(0.3, 0.45, 1.6), (0.62, 0.3, 1.8), (0.8, 0.75, 1.2), (0.5, 0.85, 1.2), (0.15, 0.8, 0.8)])
    a.box(8, yb - 9, 8, 10, CREAM_F, (150, 130, 110)); a.rect(9, yb - 8, 2, 8, (255, 252, 244))
    a.rect(9, yb - 8, 6, 1, (200, 184, 160))   # the cap's shadow on the stem
@shape('THRONE', 'THRONE', 'CHAIR', 1, 1, 'FURN', up=18, flags=FLAG_SHADOW, seat=(SEAT_SIT, 32, 12))
def _(a):
    yb = a.h - 1
    a.poly([(4, 6), (8, 1), (12, 5), (16, 1), (20, 6)], GOLD_F, GOLD_D)
    a.box(4, 6, 16, yb - 18, B); a.rect(6, 8, 12, yb - 22, L); a.rect(6, 8, 12, 1, H)
    a.rect(5, 7, 1, yb - 20, GOLD_F); a.rect(18, 7, 1, yb - 20, GOLD_F)
    a.ellipse((10, 10, 14, 14), (220, 60, 90), GOLD_D); a.px(11, 11, (255, 180, 200))
    a.box(2, yb - 16, 20, 6, L); a.rect(3, yb - 15, 18, 1, H)
    a.box(0, yb - 20, 4, 14, GOLD_F, GOLD_D); a.box(20, yb - 20, 4, 14, GOLD_F, GOLD_D)
    a.box(2, yb - 10, 20, 8, S); a.rect(3, yb - 7, 18, 1, GOLD_F)
    a.rect(2, yb - 2, 4, 3, GOLD_D); a.rect(18, yb - 2, 4, 3, GOLD_D)
@shape('BENCH', 'GARDEN BENCH', 'CHAIR', 2, 1, 'FURN', up=4, flags=FLAG_SHADOW, seat=(SEAT_SIT, 19, 14, 34))
def _(a):
    yb = a.h - 1
    for lx in (4, 41): a.box(lx, yb - 26, 3, 16, S)
    for y in (yb - 25, yb - 20): a.box(3, y, 42, 4, L); a.rect(4, y + 1, 40, 1, H)
    a.box(1, yb - 13, 46, 5, L); a.rect(2, yb - 12, 44, 1, H)
    for lx in (4, 41): a.box(lx, yb - 9, 3, 10, S)
    a.d.arc((1, yb - 16, 9, yb - 8), 180, 270, fill=O); a.d.arc((39, yb - 16, 47, yb - 8), 270, 360, fill=O)

# pillows and pads
@shape('FLOOR PAD', 'FLOOR PAD', 'CUSHION', 1, 1, 'SMALL', seat=(SEAT_SIT, 18, 12))
def _(a):
    yb = a.h - 4
    a.rrect((2, yb - 10, 21, yb), 2, B, O); a.rect(4, yb - 9, 16, 2, L)
    for x, y in ((7, yb - 6), (16, yb - 6), (11, yb - 4)): a.px(x, y, S); a.px(x + 1, y, O)
    for x, y in ((1, yb - 10), (22, yb - 10), (1, yb), (22, yb)): a.px(x, y, GOLD_F)
    a.rect(3, yb - 1, 18, 1, S)
@shape('POUF', 'POUF', 'CUSHION', 1, 1, 'SMALL', seat=(SEAT_SIT, 18, 12))
def _(a):
    yb = a.h - 3
    a.ellipse((3, yb - 15, 20, yb), O); a.ellipse((4, yb - 14, 19, yb - 1), B)
    for x in (7, 11, 15): a.line([(x, yb - 10), (x + (x - 11) // 3, yb - 2)], S)
    a.ellipse((4, yb - 16, 19, yb - 9), O); a.ellipse((5, yb - 15, 18, yb - 10), L)
    a.px(11, yb - 13, S); a.px(12, yb - 13, S); a.px(7, yb - 14, H)
@shape('LEAF PAD', 'LEAF PAD', 'CUSHION', 1, 1, 'SMALL', seat=(SEAT_SIT, 18, 12))
def _(a):
    yb = a.h - 3
    a.poly([(1, yb - 5), (6, yb - 11), (14, yb - 12), (22, yb - 8), (18, yb - 2), (9, yb), (3, yb - 2)], B, O)
    a.line([(3, yb - 5), (20, yb - 7)], S)
    for x in (7, 11, 15): a.line([(x, yb - 6), (x + 2, yb - 10)], S); a.line([(x, yb - 6), (x + 2, yb - 2)], S)
    a.poly([(6, yb - 9), (12, yb - 11), (10, yb - 8)], L); a.rect(21, yb - 8, 2, 1, O)
@shape('MOON PILLOW', 'MOON PILLOW', 'CUSHION', 1, 1, 'SMALL', seat=(SEAT_SIT, 18, 12))
def _(a):
    yb = a.h - 3
    a.ellipse((2, yb - 18, 21, yb + 1), O); a.ellipse((3, yb - 17, 20, yb), B)
    a.ellipse((8, yb - 21, 25, yb - 4), O); a.ellipse((9, yb - 20, 26, yb - 5), 0)
    a.ellipse((4, yb - 13, 8, yb - 7), L); a.px(5, yb - 11, H)
    a.poly(star(17, yb - 2, 3, 1.3), (250, 226, 120))
@shape('MUSHROOM CUSHION', 'MUSHROOM CUSHION', 'CUSHION', 1, 1, 'SMALL', seat=(SEAT_SIT, 18, 12))
def _(a):
    yb = a.h - 3
    mush_cap(a, 2, 21, yb - 19, 8, [(0.3, 0.5, 1.4), (0.64, 0.3, 1.5), (0.8, 0.8, 1.0), (0.48, 0.9, 1.0)])
    a.box(6, yb - 7, 12, 8, CREAM_F, (150, 130, 110)); a.rect(7, yb - 6, 10, 1, (226, 212, 186))
@shape('RUNE PAD', 'RUNE PAD', 'CUSHION', 1, 1, 'SMALL', seat=(SEAT_SIT, 18, 12))
def _(a):
    yb = a.h - 4
    a.ellipse((1, yb - 10, 22, yb + 1), O); a.ellipse((2, yb - 9, 21, yb), B)
    a.ellipse((5, yb - 7, 18, yb - 1), None, GLOW)
    for k in range(6):
        ang = k * math.pi / 3
        a.px(round(11.5 + 6 * math.cos(ang)), round(yb - 4 + 3 * math.sin(ang)), GLOW_L)
    a.px(11, yb - 4, GLOW_L); a.px(12, yb - 4, GLOW)
    a.rect(4, yb - 9, 8, 1, L)

# wall decorations
@shape('BANNER', 'BANNER', 'WALLART', 1, 1, 'WALL', size=(24, WALL_H))
def _(a):
    a.rect(3, 13, 18, 2, WOOD_D); a.px(2, 13, GOLD_F); a.px(21, 13, GOLD_F)
    a.poly([(5, 15), (18, 15), (18, 37), (11, 42), (5, 37)], B, O)
    a.rect(6, 16, 1, 21, GOLD_F); a.rect(17, 16, 1, 21, GOLD_F); a.rect(7, 16, 10, 2, L)
    a.poly([(11, 21), (15, 25), (11, 33), (7, 25)], GOLD_F, GOLD_D)
    a.px(11, 25, (255, 240, 170))
@shape('SHIELD', 'SHIELD AND SWORDS', 'WALLART', 1, 1, 'WALL', size=(24, WALL_H))
def _(a):
    st, sd = (214, 218, 228), (120, 124, 140)
    for (x0, y0, x1, y1) in ((2, 13, 20, 39), (21, 13, 3, 39)):
        a.line([(x0, y0), (x1, y1)], st); a.line([(x0 + (1 if x1 > x0 else -1), y0), (x1 + (1 if x1 > x0 else -1), y1)], sd)
    for x in (2, 21): a.rect(x - 1, 37, 3, 3, GOLD_D)
    a.ellipse((4, 18, 19, 35), O); a.ellipse((5, 19, 18, 34), B)
    a.d.arc((5, 19, 18, 34), 180, 270, fill=L); a.ellipse((6, 20, 17, 33), None, S)
    a.ellipse((9, 24, 14, 29), GOLD_F, GOLD_D); a.px(10, 25, (255, 240, 170))
@shape('WALL TORCH', 'WALL TORCH', 'WALLART', 1, 1, 'WALL', size=(24, WALL_H))
def _(a):
    a.rect(8, 33, 8, 3, IRON); a.rect(10, 36, 4, 4, IRON); a.rect(9, 33, 6, 1, IRON_L)
    a.box(9, 22, 6, 12); a.rect(10, 23, 1, 10, L)
    a.rect(8, 21, 8, 2, IRON)
    a.poly([(12, 8), (16, 15), (15, 21), (9, 21), (8, 15)], FLAME)
    a.poly([(12, 12), (14, 17), (13, 21), (11, 21), (10, 17)], FLAME_L)
    a.rect(11, 18, 2, 3, FLAME_C)
@shape('WREATH', 'WREATH', 'WALLART', 1, 1, 'WALL', size=(24, WALL_H))
def _(a):
    lo, ls, lb, ll = (a.c(LEAF[i]) for i in (0, 1, 2, 3))
    a.ellipse((3, 14, 20, 33), lo); a.ellipse((4, 15, 19, 32), lb)
    for k in range(10):
        ang = k * math.pi / 5
        a.px(round(11.5 + 6 * math.cos(ang)), round(23.5 + 6 * math.sin(ang)), ll)
        a.px(round(11.5 + 5 * math.cos(ang + 0.3)), round(23.5 + 5 * math.sin(ang + 0.3)), ls)
    a.ellipse((8, 20, 15, 27), lo); a.ellipse((9, 21, 14, 26), 0)
    for x, y in ((6, 18), (17, 20), (5, 27), (15, 15)): a.rect(x, y, 2, 2, (220, 60, 70))
    a.poly([(8, 31), (11, 33), (8, 36)], B, O); a.poly([(15, 31), (12, 33), (15, 36)], B, O)
    a.rect(10, 32, 3, 3, L); a.line([(10, 35), (8, 40)], S); a.line([(13, 35), (15, 40)], S)
@shape('MIRROR', 'MIRROR', 'WALLART', 1, 1, 'WALL', size=(24, WALL_H))
def _(a):
    a.ellipse((4, 12, 19, 39), O); a.ellipse((5, 13, 18, 38), B)
    a.ellipse((7, 15, 16, 36), (196, 222, 238)); a.d.chord((7, 15, 16, 36), 200, 290, fill=a.c((226, 242, 250)))
    a.line([(9, 21), (12, 18)], (250, 252, 255)); a.line([(9, 25), (13, 21)], (250, 252, 255))
    a.rect(10, 10, 4, 3, L); a.px(11, 9, H); a.d.arc((5, 13, 18, 38), 150, 230, fill=L)
@shape('BUNTING', 'BUNTING', 'WALLART', 2, 1, 'WALL', size=(48, WALL_H))
def _(a):
    wh = (250, 248, 240)
    pts = [(x, round(15 + 4 * math.sin(math.pi * x / 47))) for x in range(48)]
    a.line(pts, (120, 100, 90))
    for k, x in enumerate(range(4, 44, 8)):
        y = pts[x + 3][1]
        a.poly([(x, y), (x + 7, y), (x + 3, y + 9)], (B, wh, L)[k % 3], O)
    a.px(0, 15, (120, 100, 90)); a.px(47, 15, (120, 100, 90))
@shape('SPELL SCROLL', 'SPELL SCROLL', 'WALLART', 1, 1, 'WALL', size=(24, WALL_H))
def _(a):
    pa, pd, ru = (238, 222, 180), (200, 176, 130), (130, 90, 200)
    a.rect(6, 16, 12, 22, pa); a.rect(6, 16, 1, 22, pd); a.rect(17, 16, 1, 22, pd)
    a.box(4, 14, 16, 3); a.box(4, 37, 16, 3); a.px(3, 15, GOLD_F); a.px(20, 15, GOLD_F)
    a.line([(9, 13), (12, 10), (15, 13)], (120, 100, 90))
    a.ellipse((8, 21, 15, 28), None, ru); a.poly(star(11.5, 24.5, 2.6, 1.1), ru)
    for y in (31, 33): a.rect(8, y, 8, 1, pd)
@shape('HANGING PLANT', 'HANGING PLANT', 'PLANT', 1, 1, 'WALL', size=(24, WALL_H))
def _(a):
    cord = (200, 176, 130)
    a.px(12, 10, IRON); a.line([(12, 11), (6, 26)], cord); a.line([(12, 11), (18, 26)], cord); a.line([(12, 11), (12, 26)], cord)
    a.box(6, 26, 12, 8); a.rect(7, 27, 2, 6, L); a.box(5, 25, 14, 3, L)
    leaves(a, [(8, 25, 3), (16, 24, 3), (12, 22, 3), (5, 30, 2), (19, 31, 2)])
    lb = a.c(LEAF[2]); ll = a.c(LEAF[3])
    for x, l in ((5, 40), (19, 42), (9, 38)):
        a.line([(x, 30), (x, l)], lb)
        for y in range(32, l, 3): a.px(x + 1, y, ll); a.px(x - 1, y + 1, lb)

# plants
@shape('MONSTERA', 'MONSTERA', 'PLANT', 1, 1, 'FURN', up=16, flags=FLAG_SHADOW)
def _(a):
    yb = a.h - 2; lo, ls, lb, ll = (a.c(LEAF[i]) for i in (0, 1, 2, 3))
    big = ((12, yb - 33, 7, 5), (6, yb - 22, 5, 4), (18, yb - 25, 5, 4))
    for cx, cy, rx, ry in big: a.line([(12, yb - 10), (cx, cy + ry)], ls)
    for cx, cy, rx, ry in big:   # each leaf whole, its own outline, back to front
        a.ellipse((cx - rx - 1, cy - ry - 1, cx + rx + 1, cy + ry + 1), lo)
        a.ellipse((cx - rx, cy - ry, cx + rx, cy + ry), lb)
        a.ellipse((cx - rx + 1, cy - ry + 1, cx, cy), ll)
        a.line([(cx, cy - ry + 1), (cx, cy + ry - 1)], ls)
        for k in (-1, 1):   # the split leaf's slits, in from either edge
            for dy in (-ry // 2, ry // 2 + 1):
                a.line([(cx + k * (rx + 1), cy + dy), (cx + k * (rx - 2), cy + dy - 1)], 0)
    pot(a, yb + 1, 6, 12, 10)
@shape('FERN', 'FERN', 'PLANT', 1, 1, 'FURN', up=6, flags=FLAG_SHADOW)
def _(a):
    yb = a.h - 2; lo, lb, ll = (a.c(LEAF[i]) for i in (0, 2, 3))
    base = (12, yb - 10)
    for ang in (-75, -50, -25, 0, 25, 50, 75):
        r = math.radians(ang - 90); L_ = 15 - abs(ang) // 15
        tip = (round(base[0] + L_ * math.cos(r) * 1.1), round(base[1] + L_ * math.sin(r) * (1 if abs(ang) < 60 else 0.6)))
        a.line([base, tip], lb)
        for t in (0.35, 0.55, 0.75, 0.9):
            px_, py_ = base[0] + (tip[0] - base[0]) * t, base[1] + (tip[1] - base[1]) * t
            a.px(round(px_ - 1), round(py_), ll); a.px(round(px_ + 1), round(py_), lo if t > 0.8 else lb)
    pot(a, yb + 1, 6, 12, 9)
@shape('SUNFLOWERS', 'SUNFLOWERS', 'PLANT', 1, 1, 'FURN', up=18, flags=FLAG_SHADOW)
def _(a):
    yb = a.h - 2; st = a.c(LEAF[1]); pe, pd, ce = (250, 206, 60), (214, 160, 40), (120, 76, 40)
    heads = ((7, yb - 31), (16, yb - 37), (13, yb - 24))
    for hx, hy in heads: a.line([(hx, hy), (12, yb - 9)], st)
    leaves(a, [(8, yb - 15, 3), (16, yb - 18, 3)])
    for hx, hy in heads:
        a.ellipse((hx - 4, hy - 4, hx + 4, hy + 4), pd); a.ellipse((hx - 3, hy - 4, hx + 3, hy + 3), pe)
        a.ellipse((hx - 2, hy - 2, hx + 1, hy + 1), ce)
    pot(a, yb + 1, 6, 12, 9)
@shape('TULIPS', 'TULIPS', 'PLANT', 1, 1, 'FURN', up=4, flags=FLAG_SHADOW)
def _(a):
    yb = a.h - 2; st = a.c(LEAF[1]); tc, tl = (200, 110, 70), (230, 150, 100)
    heads = ((7, yb - 21), (12, yb - 25), (17, yb - 20))
    for hx, hy in heads: a.line([(hx, hy + 2), (12, yb - 9)], st)
    leaves(a, [(8, yb - 12, 3), (16, yb - 12, 3)])
    for hx, hy in heads:
        a.poly([(hx - 3, hy - 3), (hx - 1, hy - 1), (hx, hy - 4), (hx + 1, hy - 1), (hx + 3, hy - 3), (hx + 3, hy + 1), (hx - 3, hy + 1)], B, O)
        a.px(hx - 1, hy, L)
    a.box(7, yb - 8, 10, 9, tc, (130, 70, 44)); a.box(6, yb - 9, 12, 3, tl, (130, 70, 44))
@shape('SUCCULENTS', 'SUCCULENTS', 'PLANT', 1, 1, 'SMALL')
def _(a):
    yb = a.h - 3; g, gl, tip = (120, 176, 140), (170, 214, 180), (236, 140, 160)
    for cx, cy in ((8, yb - 8), (15, yb - 9), (12, yb - 11)):
        for dx, dy in ((0, -3), (-3, 0), (3, 0), (-2, -2), (2, -2), (0, 0)):
            a.rect(cx + dx - 1, cy + dy - 1, 2, 2, g)
        a.px(cx, cy - 1, gl); a.px(cx, cy - 4, tip); a.px(cx - 3, cy - 1, tip)
    a.box(4, yb - 6, 16, 7); a.rect(5, yb - 5, 14, 1, L)
@shape('BAMBOO', 'BAMBOO', 'PLANT', 1, 1, 'FURN', up=26, flags=FLAG_SHADOW)
def _(a):
    yb = a.h - 2; bb, bl, bd = (140, 190, 90), (190, 226, 130), (90, 130, 60)
    for x, top in ((8, 4), (12, 1), (16, 7)):
        a.rect(x - 1, top, 3, yb - 8 - top, bb); a.rect(x - 1, top, 1, yb - 8 - top, bl)
        for y in range(top + 6, yb - 9, 8): a.rect(x - 1, y, 3, 1, bd)
    for x, y, d in ((10, 10, -1), (14, 6, 1), (18, 16, 1), (6, 20, -1), (14, 24, 1)):
        a.line([(x, y), (x + 4 * d, y - 2)], bb); a.line([(x, y + 1), (x + 4 * d, y)], bd)
    pot(a, yb + 1, 5, 14, 9)
@shape('ORANGE TREE', 'ORANGE TREE', 'PLANT', 1, 1, 'FURN', up=14, flags=FLAG_SHADOW)
def _(a):
    yb = a.h - 2; fr, frl = (246, 150, 50), (255, 200, 110)
    a.rect(11, yb - 20, 2, 12, (120, 84, 54))
    leaves(a, [(12, yb - 26, 8), (6, yb - 23, 5), (18, yb - 23, 5), (12, yb - 32, 5)])
    for x, y in ((8, yb - 27), (15, yb - 30), (17, yb - 22), (10, yb - 21), (13, yb - 25)):
        a.rect(x, y, 2, 2, fr); a.px(x, y, frl)
    pot(a, yb + 1, 6, 12, 9)
@shape('GLOW MUSHROOMS', 'GLOW MUSHROOMS', 'PLANT', 1, 1, 'FURN', flags=FLAG_SHADOW)
def _(a):
    yb = a.h - 2; moss, moss_l = (90, 140, 80), (130, 180, 100)
    a.ellipse((2, yb - 5, 21, yb + 1), moss); a.rect(4, yb - 4, 6, 1, moss_l)
    for cx, top, r in ((8, yb - 16, 5), (16, yb - 12, 4), (12, yb - 8, 3)):
        a.rect(cx - 1, top + r, 2, yb - 2 - top - r, CREAM_F)
        a.d.chord((cx - r - 1, top - 1, cx + r + 1, top + 2 * r + 1), 180, 360, fill=O)
        a.d.chord((cx - r, top, cx + r, top + 2 * r), 180, 360, fill=B)
        a.px(cx - 2, top + 2, GLOW_L); a.px(cx + 1, top + 1, GLOW); a.px(cx - r + 1, top + r - 1, L)
    for x, y in ((4, yb - 12), (20, yb - 18), (14, yb - 20)): a.px(x, y, GLOW)
@shape('CRYSTAL FLOWER', 'CRYSTAL FLOWER', 'PLANT', 1, 1, 'FURN', up=6, flags=FLAG_SHADOW)
def _(a):
    yb = a.h - 2; stone, stone_l, stone_d = (130, 126, 140), (170, 166, 180), (80, 76, 92)
    st = a.c(LEAF[1])
    a.line([(12, yb - 10), (12, yb - 20)], st); a.line([(12, yb - 13), (8, yb - 17)], st)
    leaves(a, [(9, yb - 13, 2), (15, yb - 14, 2)])
    for cx, cy, h in ((12, yb - 22, 9), (7, yb - 18, 6), (17, yb - 19, 7)):
        a.poly([(cx, cy - h), (cx + 3, cy - h + 3), (cx + 2, cy + 2), (cx - 2, cy + 2), (cx - 3, cy - h + 3)], B, O)
        a.line([(cx, cy - h + 1), (cx, cy + 1)], L); a.px(cx - 1, cy - h + 3, H)
    for x, y in ((4, yb - 26), (20, yb - 28), (12, yb - 34)): a.px(x, y, H)
    a.box(6, yb - 8, 12, 9, stone, stone_d); a.rect(7, yb - 7, 2, 7, stone_l); a.box(5, yb - 9, 14, 3, stone_l, stone_d)

# fantasy pieces
@shape('CAULDRON', 'CAULDRON', 'ORNAMENT', 1, 1, 'FURN', up=4, flags=FLAG_SHADOW)
def _(a):
    yb = a.h - 2
    a.rect(6, yb - 2, 12, 2, (120, 84, 54)); a.poly([(9, yb - 2), (12, yb - 7), (15, yb - 2)], FLAME); a.px(12, yb - 4, FLAME_C)
    a.ellipse((2, yb - 21, 21, yb - 3), IRON); a.ellipse((4, yb - 19, 12, yb - 9), IRON_L)
    a.ellipse((2, yb - 23, 21, yb - 17), (40, 40, 50)); a.ellipse((4, yb - 22, 19, yb - 18), B)
    a.ellipse((6, yb - 22, 10, yb - 19), L); a.px(14, yb - 21, H)
    for x, y in ((8, yb - 26), (14, yb - 25), (11, yb - 28)): a.ellipse((x - 1, y - 1, x + 1, y + 1), None, L)
    a.rect(3, yb - 5, 2, 4, IRON); a.rect(19, yb - 5, 2, 4, IRON)
@shape('CRYSTAL BALL', 'CRYSTAL BALL', 'ORNAMENT', 1, 1, 'SMALL')
def _(a):
    yb = a.h - 2
    a.poly([(6, yb), (18, yb), (16, yb - 5), (8, yb - 5)], GOLD_F, GOLD_D)
    a.ellipse((5, yb - 20, 18, yb - 5), O); a.ellipse((6, yb - 19, 17, yb - 6), B)
    a.d.arc((8, yb - 17, 15, yb - 9), 180, 360, fill=L); a.px(12, yb - 13, H)
    a.rect(8, yb - 17, 2, 2, H); a.px(14, yb - 9, L)
@shape('POTION SHELF', 'POTION SHELF', 'ORNAMENT', 1, 1, 'FURN', up=14, flags=FLAG_SHADOW)
def _(a):
    yb = a.h - 2; y = yb - 34
    bottles = [(220, 70, 80), (90, 140, 230), (110, 200, 110), (170, 110, 220)]
    a.box(1, y, 22, 34); a.rect(2, y + 1, 20, 2, L)
    for k, sy in enumerate((y + 4, y + 17)):
        a.rect(3, sy, 18, 11, S); a.rect(3, sy + 11, 18, 2, L)
        for j, bx in enumerate((4, 9, 15)):
            c = bottles[(j + k * 2) % 4]
            if j == 1: a.ellipse((bx, sy + 4, bx + 5, sy + 10), c); a.rect(bx + 2, sy + 2, 2, 2, CREAM_F)
            else: a.rect(bx, sy + 4, 4, 7, c); a.rect(bx + 1, sy + 2, 2, 2, CREAM_F); a.px(bx, sy + 5, (250, 250, 250))
    a.rect(3, y + 30, 18, 3, S)
@shape('TREASURE CHEST', 'TREASURE CHEST', 'ORNAMENT', 1, 1, 'FURN', flags=FLAG_SHADOW)
def _(a):
    yb = a.h - 2
    a.d.chord((1, yb - 22, 22, yb - 8), 180, 360, fill=a.c((70, 44, 30)))
    a.d.chord((2, yb - 21, 21, yb - 9), 180, 360, fill=B)
    a.rect(3, yb - 18, 17, 1, L)
    a.box(1, yb - 15, 22, 15); a.rect(2, yb - 14, 20, 1, L)
    for x in (4, 17): a.rect(x, yb - 21, 2, 21, GOLD_F)
    a.rect(1, yb - 15, 22, 1, GOLD_D)
    a.box(10, yb - 16, 4, 5, GOLD_F, GOLD_D); a.px(11, yb - 13, (70, 44, 30))
@shape('CANDELABRA', 'CANDELABRA', 'ORNAMENT', 1, 1, 'SMALL')
def _(a):
    yb = a.h - 2
    a.box(8, yb - 3, 8, 3); a.rect(11, yb - 12, 2, 10, B)
    a.d.arc((5, yb - 18, 19, yb - 8), 0, 180, fill=O); a.d.arc((5, yb - 17, 19, yb - 9), 0, 180, fill=B)
    for x in (5, 11, 17):
        top = yb - 20 if x == 11 else yb - 17
        a.rect(x, top, 2, 5, CREAM_F); a.rect(x - 1, top + 5, 4, 1, B)
        a.px(x, top - 2, FLAME_L); a.px(x + 1, top - 1, FLAME); a.px(x, top - 1, FLAME_C)

# ---- added later: the Pokemon world's own things (this fork's drawings)
BALL_W, BALL_WS = (250, 248, 244), (214, 212, 216)
def ball(a, x0, y0, x1, y1, top=B, marks=None, band=True):
    """a ball: the top half `top`, the bottom white, a band and a button; marks(a, cx, cy, rx, ry) decorate the top"""
    a.ellipse((x0, y0, x1, y1), O); a.ellipse((x0 + 1, y0 + 1, x1 - 1, y1 - 1), BALL_W)
    a.d.chord((x0 + 1, y0 + 1, x1 - 1, y1 - 1), 180, 360, fill=a.col(top))
    a.d.chord((x0 + 2, y0 + (y1 - y0) // 2 + 1, x1 - 2, y1 - 2), 20, 160, fill=a.col(BALL_WS))
    cx, cy, rx, ry = (x0 + x1) / 2, (y0 + y1) / 2, (x1 - x0) / 2, (y1 - y0) / 2
    if marks: marks(a, cx, cy, rx, ry)
    if band: a.rect(x0 + 1, round(cy), x1 - x0 - 1, max(1, round(ry / 7)), O)
    br = max(2, round(rx / 3.2))
    a.ellipse((cx - br, cy - br, cx + br, cy + br), O); a.ellipse((cx - br + 1, cy - br + 1, cx + br - 1, cy + br - 1), BALL_W)
    a.px(round(x0 + rx * 0.5), round(y0 + ry * 0.45), H); a.px(round(x0 + rx * 0.5) + 1, round(y0 + ry * 0.45), L)
GB_RED = (226, 64, 64)
def great_marks(a, cx, cy, rx, ry):
    for s in (-1, 1):
        a.poly([(cx + s * rx * 0.25, cy - ry * 0.95), (cx + s * rx * 0.8, cy - ry * 0.55), (cx + s * rx * 0.62, cy - ry * 0.3), (cx + s * rx * 0.2, cy - ry * 0.75)], GB_RED)
UB_Y = (246, 204, 64)
def ultra_marks(a, cx, cy, rx, ry):
    for s in (-1, 1):
        a.rect(round(cx + s * rx * 0.42 - (rx * 0.18 if s > 0 else 0)), round(cy - ry * 0.9), max(2, round(rx * 0.2)), round(ry * 0.9), UB_Y)
    a.rect(round(cx - rx * 0.4), round(cy - ry * 0.5), round(rx * 0.8), max(1, round(ry * 0.14)), UB_Y)
MB_PINK = (240, 120, 186)
def master_marks(a, cx, cy, rx, ry):
    for s in (-1, 1):
        a.ellipse((cx + s * rx * 0.62 - rx * 0.2, cy - ry * 0.62, cx + s * rx * 0.62 + rx * 0.2, cy - ry * 0.25), MB_PINK)
    w = rx * 0.3; y0, y1 = cy - ry * 0.85, cy - ry * 0.35
    a.line([(cx - w, y1), (cx - w, y0), (cx, y1 - (y1 - y0) * 0.4), (cx + w, y0), (cx + w, y1)], BALL_W)

for nm, mk in (('GREAT', great_marks), ('ULTRA', ultra_marks), ('MASTER', master_marks)):
    def cush(a, mk=mk):
        yb = a.h - 3; ball(a, 3, yb - 17, 20, yb, marks=mk)
    shape(nm + ' BALL CUSHION', nm + ' BALL CUSHION', 'CUSHION', 1, 1, 'SMALL', seat=(SEAT_SIT, 18, 12))(cush)
    def rug(a, mk=mk):
        ball(a, 3, 4, a.w - 4, a.h - 3, marks=mk)
    shape(nm + ' BALL RUG', nm + ' BALL RUG', 'MAT', 2, 2, 'MAT')(rug)

@shape('BALL TABLE', 'BALL TABLE', 'DESK', 1, 1, 'FURN', up=4, lift=15, flags=FLAG_SHADOW)
def _(a):
    yb = a.h - 1; t = yb - 21
    a.ellipse((1, t + 3, 22, t + 11), O); a.rect(2, t + 6, 20, 3, BALL_WS)
    a.ellipse((1, t, 22, t + 8), O); a.ellipse((2, t + 1, 21, t + 7), BALL_W)
    a.d.chord((2, t + 1, 21, t + 7), 180, 360, fill=B); a.rect(2, t + 4, 20, 1, O)
    a.ellipse((9, t + 2, 14, t + 6), O); a.ellipse((10, t + 3, 13, t + 5), BALL_W)
    a.box(10, t + 11, 4, yb - t - 13, (110, 110, 120), O); a.box(5, yb - 2, 14, 3, B)
@shape('BALL LAMP', 'BALL LAMP', 'ORNAMENT', 1, 1, 'FURN', up=24, flags=FLAG_SHADOW)
def _(a):
    yb = a.h - 2
    ball(a, 3, 1, 20, 18)
    a.px(11, 19, (255, 236, 160)); a.px(12, 19, (255, 236, 160))
    a.rect(11, 19, 2, yb - 22, (120, 120, 132)); a.rect(11, 19, 1, yb - 22, (170, 170, 180))
    a.ellipse((5, yb - 4, 18, yb + 1), O); a.ellipse((6, yb - 3, 17, yb), S)
@shape('BALL CLOCK', 'BALL CLOCK', 'WALLART', 1, 1, 'WALL', size=(24, WALL_H))
def _(a):
    ball(a, 2, 14, 21, 33)
    a.line([(11, 23), (11, 18)], O); a.line([(12, 24), (16, 26)], O)
    for x, y in ((11, 16), (19, 23), (4, 23)): a.px(x, y, (60, 60, 70))
    a.rect(11, 34, 2, 6, S); a.ellipse((9, 39, 14, 43), B, O)
@shape('HEALING MACHINE', 'HEALING MACHINE', 'ORNAMENT', 2, 1, 'FURN', up=8, flags=FLAG_SHADOW)
def _(a):
    yb = a.h - 2; wh, whs, scr, scl = (244, 244, 248), (200, 202, 214), (80, 190, 180), (170, 240, 230)
    a.box(2, yb - 18, 44, 19, wh); a.rect(3, yb - 17, 42, 2, (255, 255, 255))
    a.rect(3, yb - 10, 42, 3, B); a.rect(3, yb - 7, 42, 1, S)
    a.rect(3, yb - 4, 42, 4, whs)
    a.box(4, yb - 24, 26, 7, whs); a.rect(5, yb - 23, 24, 5, (170, 172, 186))
    for k in range(6):
        x = 6 + (k % 3) * 8; y = yb - 24 + (k // 3) * 3
        a.ellipse((x, y, x + 4, y + 3), O); a.d.chord((x + 1, y + 1, x + 3, y + 2), 180, 360, fill=a.col(B)); a.px(x + 2, y + 2, wh)
    a.box(32, yb - 30, 12, 13, whs); a.rect(34, yb - 28, 8, 7, scr); a.rect(35, yb - 27, 4, 1, scl); a.rect(35, yb - 25, 6, 1, scl)
    a.rect(36, yb - 17, 4, 2, whs)
    a.ellipse((18, yb - 15, 24, yb - 12), B, O)
@shape('STORAGE PC', 'STORAGE PC', 'ORNAMENT', 1, 1, 'FURN', up=14, flags=FLAG_SHADOW)
def _(a):
    yb = a.h - 2; y = yb - 36; scr, txt = (50, 80, 120), (140, 220, 170)
    a.box(2, y, 20, 37); a.rect(3, y + 1, 18, 2, L)
    a.box(4, y + 4, 16, 12, (80, 84, 96)); a.rect(5, y + 5, 14, 10, scr)
    for k, w in enumerate((8, 11, 6)): a.rect(6, y + 7 + k * 3, w, 1, txt)
    a.rect(4, y + 19, 16, 2, S); a.rect(5, y + 23, 14, 2, S)
    a.rect(15, y + 28, 4, 2, (90, 210, 120)); a.rect(5, y + 28, 7, 2, O)
    a.rect(3, yb - 1, 3, 2, O); a.rect(18, yb - 1, 3, 2, O)
@shape('GAME CONSOLE', 'GAME CONSOLE', 'ORNAMENT', 1, 1, 'SMALL')
def _(a):
    yb = a.h - 2; bp, bl = (120, 100, 180), (190, 170, 230)
    a.box(3, yb - 9, 18, 8); a.rect(4, yb - 8, 16, 2, L); a.rect(6, yb - 5, 12, 1, S)
    a.rect(5, yb - 10, 4, 1, bp); a.rect(15, yb - 10, 3, 1, (90, 90, 100))
    a.line([(6, yb - 1), (4, yb + 1)], (60, 60, 70))
    a.rrect((0, yb - 3, 8, yb + 1), 1, L, O); a.px(2, yb - 1, O); a.px(6, yb - 2, bp); a.px(5, yb - 1, bl)
@shape('EGG INCUBATOR', 'EGG INCUBATOR', 'ORNAMENT', 1, 1, 'SMALL')
def _(a):
    yb = a.h - 2; gl, gh, eg, sp = (190, 224, 240), (236, 248, 255), (248, 242, 224), (120, 190, 110)
    a.ellipse((4, yb - 22, 19, yb - 4), O); a.ellipse((5, yb - 21, 18, yb - 5), gl)
    a.ellipse((8, yb - 17, 15, yb - 6), (170, 160, 140)); a.ellipse((9, yb - 16, 14, yb - 7), eg)
    a.rect(10, yb - 13, 2, 2, sp); a.px(13, yb - 10, sp); a.px(10, yb - 9, sp)
    a.line([(7, yb - 18), (9, yb - 20)], gh); a.px(7, yb - 16, gh)
    a.box(3, yb - 6, 18, 6); a.rect(4, yb - 5, 16, 1, L); a.rect(15, yb - 3, 3, 1, (90, 210, 120))
@shape('POKEDEX', 'POKEDEX', 'ORNAMENT', 1, 1, 'SMALL')
def _(a):
    yb = a.h - 2; lens, lensl, scr = (70, 150, 230), (180, 220, 255), (150, 210, 160)
    a.box(1, yb - 14, 11, 14); a.rect(2, yb - 13, 9, 1, L)
    a.ellipse((3, yb - 12, 8, yb - 7), (240, 240, 244)); a.ellipse((4, yb - 11, 7, yb - 8), lens); a.px(5, yb - 10, lensl)
    for x, c in ((9, (230, 60, 60)), (10, (240, 200, 60))): a.px(x, yb - 12, c)
    a.rect(3, yb - 5, 7, 3, (60, 60, 70)); a.px(4, yb - 4, scr)
    a.box(12, yb - 12, 11, 12); a.rect(14, yb - 10, 7, 5, scr); a.rect(14, yb - 3, 3, 1, (60, 60, 70)); a.rect(18, yb - 3, 3, 1, (60, 60, 70))
    a.rect(11, yb - 13, 2, 13, S)
TERRA, TERRA_D, TERRA_L = (200, 110, 70), (130, 70, 44), (230, 150, 100)
@shape('BERRY PLANT', 'BERRY PLANT', 'PLANT', 1, 1, 'FURN', up=6, flags=FLAG_SHADOW)
def _(a):
    yb = a.h - 2
    leaves(a, [(12, yb - 19, 7), (6, yb - 15, 5), (18, yb - 15, 5), (12, yb - 25, 4)])
    for x, y in ((7, yb - 18), (15, yb - 21), (17, yb - 14), (10, yb - 13), (12, yb - 26), (5, yb - 13)):
        a.rect(x, y, 3, 3, B); a.px(x, y, L); a.px(x + 2, y + 2, S)
    a.box(6, yb - 8, 12, 9, TERRA, TERRA_D); a.box(5, yb - 9, 14, 3, TERRA_L, TERRA_D)
@shape('APRICORN TREE', 'APRICORN TREE', 'PLANT', 1, 1, 'FURN', up=18, flags=FLAG_SHADOW)
def _(a):
    yb = a.h - 2
    a.rect(10, yb - 22, 4, 14, (120, 84, 54)); a.rect(10, yb - 22, 1, 14, (150, 110, 74))
    leaves(a, [(12, yb - 30, 9), (5, yb - 25, 5), (19, yb - 25, 5), (12, yb - 37, 5)])
    for x, y in ((6, yb - 28), (15, yb - 33), (17, yb - 24), (9, yb - 22)):
        a.ellipse((x, y, x + 4, y + 4), O); a.ellipse((x + 1, y + 1, x + 3, y + 3), B); a.px(x + 1, y + 1, H)
    a.box(6, yb - 8, 12, 9, TERRA, TERRA_D); a.box(5, yb - 9, 14, 3, TERRA_L, TERRA_D)
@shape('REGION MAP', 'REGION MAP', 'WALLART', 2, 1, 'WALL', size=(48, WALL_H))
def _(a):
    x, y = 4, 15; sea, land, land_l, route, town = (110, 170, 226), (130, 190, 110), (170, 214, 130), (236, 220, 160), (230, 70, 70)
    a.box(x, y, 40, 27); a.rect(x + 2, y + 2, 36, 23, sea)
    a.poly([(x + 3, y + 5), (x + 20, y + 3), (x + 36, y + 6), (x + 37, y + 22), (x + 22, y + 24), (x + 4, y + 21)], land)
    a.poly([(x + 8, y + 7), (x + 16, y + 6), (x + 14, y + 12)], land_l)
    towns = [(x + 8, y + 18), (x + 8, y + 9), (x + 18, y + 9), (x + 29, y + 9), (x + 29, y + 18), (x + 19, y + 18)]
    a.line(towns + [towns[0]], route); a.line([towns[2], towns[5]], route)
    for tx, ty in towns: a.rect(tx - 1, ty - 1, 3, 3, town); a.px(tx, ty, (255, 255, 255))
    a.rect(x + 1, y + 1, 38, 1, L)
@shape('GYM STATUE', 'GYM STATUE', 'ORNAMENT', 1, 1, 'FURN', up=22, flags=FLAG_SHADOW)
def _(a):
    yb = a.h - 2; st, sl, sd, pl = (170, 168, 176), (206, 204, 212), (110, 108, 120), (240, 200, 90)
    a.box(3, yb - 6, 18, 7, st, sd); a.rect(4, yb - 5, 16, 1, sl)
    a.box(6, yb - 26, 12, 21, st, sd); a.rect(7, yb - 25, 2, 19, sl)
    a.rect(8, yb - 16, 8, 4, pl); a.rect(9, yb - 15, 6, 1, (180, 140, 50))
    a.box(4, yb - 28, 16, 3, sl, sd)
    ball(a, 4, yb - 45, 19, yb - 29)
@shape('BICYCLE', 'BICYCLE', 'ORNAMENT', 2, 1, 'FURN', up=2, flags=FLAG_SHADOW)
def _(a):
    yb = a.h - 2; tyre, rim, seat = (50, 50, 60), (190, 196, 210), (60, 50, 50)
    for cx in (11, 37):
        a.ellipse((cx - 9, yb - 18, cx + 9, yb), tyre); a.ellipse((cx - 7, yb - 16, cx + 7, yb - 2), rim); a.ellipse((cx - 6, yb - 15, cx + 6, yb - 3), 0)
        a.px(cx, yb - 9, tyre); a.line([(cx - 6, yb - 9), (cx + 6, yb - 9)], rim); a.line([(cx, yb - 15), (cx, yb - 3)], rim)
    for p, q in (((11, yb - 9), (22, yb - 9)), ((22, yb - 9), (17, yb - 22)), ((17, yb - 22), (33, yb - 22)), ((33, yb - 22), (22, yb - 9)), ((11, yb - 9), (17, yb - 22)), ((33, yb - 22), (37, yb - 9))):
        a.line([p, q], B); a.line([(p[0], p[1] - 1), (q[0], q[1] - 1)], L)
    a.line([(33, yb - 22), (31, yb - 27)], B); a.rect(28, yb - 28, 7, 2, (80, 80, 90))
    a.rect(14, yb - 25, 7, 2, seat); a.line([(17, yb - 22), (17, yb - 24)], (80, 80, 90))
    a.ellipse((20, yb - 12, 24, yb - 7), None, (80, 80, 90))
@shape('MART SHELF', 'MART SHELF', 'ORNAMENT', 1, 1, 'FURN', up=14, flags=FLAG_SHADOW)
def _(a):
    yb = a.h - 2; y = yb - 34; pot_, pot_l, cap = (140, 90, 200), (190, 150, 240), (240, 240, 244)
    a.box(1, y, 22, 34); a.rect(2, y + 1, 20, 3, L)
    for k, sy in enumerate((y + 5, y + 18)):
        a.rect(3, sy, 18, 11, (236, 236, 240)); a.rect(3, sy + 11, 18, 2, L)
        for j in range(3):
            bx = 4 + j * 6
            if k == 0:
                a.rect(bx, sy + 4, 4, 7, pot_); a.rect(bx, sy + 4, 1, 7, pot_l); a.rect(bx + 1, sy + 2, 2, 2, cap)
            else:
                ball(a, bx - 1, sy + 4, bx + 5, sy + 10, top=GB_RED, band=False)
    a.rect(3, y + 31, 18, 2, S)
# ================================================================ themed sets (fork)
# Three looks for the room, found on Adventure trips (room.cpp roomTripPool):
# a hill BURROW (round doors, a hearth, a pantry: the forest), an ELVEN valley
# (pale arches, silver leaves, lanterns: the mountain) and an ASHEN fortress
# (basalt, lava, iron: the volcano). Each has its own wallpaper, trim and floor,
# so the room can look nothing like the starter one. This fork's own art.

def lancet(x0, x1, ytop, ybot, n=10):
    """A pointed (gothic) arch as a polygon: apex at ytop, straight sides down to ybot."""
    w = x1 - x0; r = w * 0.9
    spring = ytop + math.sqrt(r * r - (r - w / 2) ** 2)
    cx = x0 + r
    pts = []
    for i in range(n + 1):
        y = spring - (spring - ytop) * i / n
        dy = spring - y
        pts.append((cx - math.sqrt(max(0.0, r * r - dy * dy)), y))
    right = [(x0 + x1 - x, y) for x, y in reversed(pts)]
    return [(x0, ybot)] + pts + right + [(x1, ybot)]

# ---------------------------------------------------------------- the BURROW
BW_D, BW_M, BW_L = (110, 72, 46), (150, 102, 66), (190, 140, 96)   # its timber
@paper('BURROW WALL', 'BURROW WALL')
def _(a):
    a.rect(0, 0, 24, 24, B)
    for k in range(9):   # a lime plaster's mottle
        x, y = (k * 7 + 3) % 22 + 1, (k * 11 + 5) % 22 + 1
        a.px(x, y, L if k % 3 else S)
    a.px(x, y, S)
    a.rect(0, 0, 3, 24, BW_M); a.rect(0, 0, 1, 24, BW_D); a.rect(2, 0, 1, 24, BW_D); a.rect(1, 0, 1, 24, BW_L)
    for y in (6, 17): a.px(1, y, BW_D)
@trim('ARCH TRIM', 'ARCH PANEL TRIM')
def _(a):
    a.rect(0, 0, 24, 1, O); a.rect(0, 1, 24, 2, L); a.rect(0, 3, 24, 16, B)
    a.ellipse((4, 5, 19, 16), S); a.rect(4, 10, 16, 7, S)
    a.ellipse((5, 6, 18, 15), B); a.rect(5, 10, 14, 6, B)
    a.d.arc((5, 6, 18, 15), 190, 300, fill=L); a.px(11, 11, L)
    a.rect(0, 19, 24, 4, O); a.rect(0, 19, 24, 1, S)
@ground('FLAGSTONE FLOOR', 'FLAGSTONE FLOOR')
def _(a):
    a.rect(0, 0, 48, 48, S)
    stones = [(1, 1, 18, 13), (20, 1, 27, 11), (1, 15, 11, 15), (13, 13, 16, 17), (30, 13, 17, 14),
              (1, 31, 21, 16), (23, 31, 12, 16), (30, 28, 17, 2), (36, 29, 11, 18)]
    for (x, y, w, h) in stones:
        if h < 4: continue
        a.rrect((x, y, x + w - 1, y + h - 1), 3, B)
        a.rect(x + 2, y + 1, w - 4, 1, L)
        a.px(x + w // 2, y + h // 2, S)

@shape('ROUND DOOR', 'ROUND DOOR', 'WALLART', 2, 1, 'WALL', size=(48, WALL_H))
def _(a):
    a.ellipse((2, 1, 45, 45), BW_D); a.ellipse((3, 2, 44, 44), BW_L); a.ellipse((5, 4, 42, 42), BW_M)
    a.ellipse((7, 6, 40, 39), O); a.ellipse((8, 7, 39, 38), B)
    cx, cy, r = 23.5, 22.5, 15.5
    for x in (14, 20, 27, 33):
        dy = math.sqrt(max(0.0, r * r - (x - cx) ** 2))
        a.line([(x, cy - dy + 1), (x, cy + dy - 1)], S)
    a.d.arc((9, 8, 38, 37), 200, 255, fill=L); a.d.arc((10, 9, 37, 36), 205, 245, fill=H)
    a.ellipse((21, 20, 26, 25), GOLD_D); a.ellipse((22, 21, 25, 24), GOLD_F); a.px(22, 21, (255, 240, 170))
    a.rect(3, 42, 42, 4, (150, 146, 140)); a.rect(3, 42, 42, 1, (190, 186, 178))   # the step
@shape('HEARTH', 'HEARTH', 'ORNAMENT', 2, 1, 'FURN', up=22, flags=FLAG_SHADOW)
def _(a):
    yb = a.h - 2; dark = (40, 26, 30)
    a.box(3, yb - 38, 42, 39)
    for (x, y, w) in ((5, yb - 35, 10), (17, yb - 35, 12), (31, yb - 35, 12), (5, yb - 28, 7), (36, yb - 28, 7),
                      (5, yb - 20, 6), (37, yb - 20, 6), (5, yb - 11, 7), (36, yb - 11, 7)):
        a.rect(x, y, w, 5, L); a.rect(x, y + 5, w, 1, S); a.px(x, y, H)
    a.ellipse((12, yb - 27, 35, yb - 8), O); a.rect(12, yb - 17, 24, 17, O)
    a.ellipse((13, yb - 26, 34, yb - 9), dark); a.rect(13, yb - 17, 22, 17, dark)
    a.rect(15, yb - 3, 18, 3, BW_D); a.rect(17, yb - 5, 14, 2, BW_M)   # logs
    a.poly([(24, yb - 20), (29, yb - 11), (28, yb - 5), (20, yb - 5), (19, yb - 11)], FLAME)
    a.poly([(24, yb - 15), (27, yb - 9), (26, yb - 5), (22, yb - 5), (21, yb - 9)], FLAME_L)
    a.rect(23, yb - 8, 2, 3, FLAME_C)
    a.box(0, yb - 42, 48, 5, BW_L, BW_D); a.rect(1, yb - 41, 46, 1, (226, 182, 130))
    for x in (6, 39):   # candles on the mantel
        a.rect(x, yb - 48, 3, 6, CREAM_F); a.px(x + 1, yb - 50, FLAME_L); a.px(x + 1, yb - 49, FLAME)
    a.ellipse((19, yb - 49, 28, yb - 43), (70, 70, 80)); a.rect(22, yb - 50, 3, 1, (70, 70, 80))   # the kettle
@shape('PANTRY SHELF', 'PANTRY SHELF', 'ORNAMENT', 1, 1, 'FURN', up=14, flags=FLAG_SHADOW)
def _(a):
    yb = a.h - 2; y = yb - 35
    a.box(1, y, 22, 36); a.rect(2, y + 1, 20, 2, L); a.rect(3, y + 3, 18, 31, S)
    for sy in (y + 12, y + 23): a.rect(2, sy, 20, 2, L)
    glass, jams = (214, 236, 236), [(200, 60, 70), (236, 150, 50), (130, 70, 150)]
    for k, jc in enumerate(jams):   # jam jars
        x = 4 + k * 6
        a.rect(x, y + 6, 4, 6, glass); a.rect(x, y + 8, 4, 4, jc); a.rect(x, y + 5, 4, 1, BW_D)
    a.ellipse((3, y + 16, 12, y + 22), (200, 150, 50)); a.ellipse((3, y + 15, 12, y + 20), (246, 206, 92))   # cheese
    a.poly([(8, y + 17), (12, y + 16), (12, y + 19)], S)
    a.ellipse((13, y + 17, 21, y + 22), (176, 110, 60)); a.rect(15, y + 18, 1, 2, (226, 170, 110)); a.rect(18, y + 18, 1, 2, (226, 170, 110))   # bread
    for x in (4, 9, 14):   # apples
        a.ellipse((x, y + 27, x + 4, y + 31), (200, 60, 70)); a.px(x + 1, y + 28, (250, 150, 150)); a.px(x + 2, y + 26, BW_D)
    a.rect(3, yb - 1, 3, 2, O); a.rect(18, yb - 1, 3, 2, O)
@shape('PATCHWORK CHAIR', 'PATCHWORK CHAIR', 'CHAIR', 1, 1, 'FURN', up=6, flags=FLAG_SHADOW, seat=(SEAT_SIT, 18, 12))
def _(a):
    yb = a.h - 1; p1, p2, p3 = (206, 110, 90), (120, 164, 100), (236, 206, 130)
    a.rrect((3, yb - 29, 20, yb - 12), 5, B, O)
    for (x, y, c) in ((5, yb - 26, p1), (12, yb - 26, p3), (5, yb - 19, p2), (12, yb - 19, L)):
        a.rect(x, y, 6, 6, c)
    a.rect(4, yb - 22, 16, 1, S); a.rect(11, yb - 27, 1, 13, S)
    a.box(1, yb - 16, 22, 14); a.rect(4, yb - 15, 7, 5, p2); a.rect(12, yb - 15, 7, 5, p1); a.rect(4, yb - 11, 15, 1, S)
    a.rrect((0, yb - 19, 5, yb - 4), 2, L, O); a.rrect((18, yb - 19, 23, yb - 4), 2, B, O)
    a.rect(2, yb - 3, 3, 4, BW_D); a.rect(19, yb - 3, 3, 4, BW_D)
@shape('TEAPOT', 'TEAPOT', 'ORNAMENT', 1, 1, 'SMALL')
def _(a):
    yb = a.h - 3; wh = (250, 248, 240)
    a.ellipse((3, yb - 13, 16, yb), O); a.ellipse((4, yb - 12, 15, yb - 1), B)
    a.ellipse((6, yb - 10, 10, yb - 6), L); a.px(7, yb - 9, H)
    a.line([(15, yb - 7), (19, yb - 11), (20, yb - 11)], O); a.line([(15, yb - 6), (19, yb - 10)], B)
    a.d.arc((0, yb - 10, 6, yb - 3), 90, 270, fill=O)
    a.rect(7, yb - 15, 6, 2, O); a.rect(9, yb - 17, 2, 2, O)
    for (x, y) in ((6, yb - 4), (11, yb - 6)): a.px(x, y, wh)
    a.rect(17, yb - 4, 6, 4, O); a.rect(18, yb - 4, 4, 3, wh); a.rect(18, yb - 4, 4, 1, (176, 110, 60))   # a cup of tea
@shape('GARDEN WINDOW', 'GARDEN WINDOW', 'WINDOW', 1, 1, 'WALL', size=(24, WALL_H), flags=FLAG_SKY)
def _(a):
    s0, s1 = sky(a)
    a.ellipse((2, 10, 21, 29), BW_D); a.ellipse((3, 11, 20, 28), B); a.ellipse((6, 14, 17, 25), s0)
    a.d.chord((6, 14, 17, 25), 180, 360, fill=s1)
    a.rect(11, 14, 1, 12, B); a.rect(6, 19, 12, 1, B); a.px(8, 16, (240, 250, 255))
    a.box(2, 30, 20, 7, BW_M, BW_D)
    for x, c in ((4, (230, 80, 90)), (8, (246, 206, 92)), (12, (230, 120, 170)), (16, (246, 206, 92)), (19, (230, 80, 90))):
        a.rect(x - 1, 28, 2, 2, (90, 160, 80)); a.px(x, 26, c); a.px(x - 1, 27, c); a.px(x + 1, 27, c)
@shape('PATCHWORK RUG', 'PATCHWORK RUG', 'MAT', 2, 2, 'MAT')
def _(a):
    p = [B, (206, 110, 90), (120, 164, 100), (236, 206, 130), L, (150, 120, 180)]
    a.rrect((2, 4, a.w - 3, a.h - 3), 4, O)
    for r in range(4):
        for c in range(4):
            x, y = 4 + c * 10, 6 + r * 9
            a.rect(x, y, 10, 9, p[(r * 3 + c * 2) % len(p)])
            a.px(x + 1, y + 1, H)
    for k in range(4, a.w - 4, 3): a.px(k, 5, S); a.px(k, a.h - 5, S)
@shape('BARREL', 'BARREL', 'ORNAMENT', 1, 1, 'FURN', up=4, flags=FLAG_SHADOW)
def _(a):
    yb = a.h - 2
    a.ellipse((3, yb - 6, 20, yb + 1), O); a.rect(3, yb - 22, 18, 19, O)
    a.rect(4, yb - 22, 16, 19, B); a.ellipse((4, yb - 5, 19, yb), B)
    for x in (7, 11, 15): a.line([(x, yb - 21), (x, yb - 2)], S)
    a.rect(5, yb - 21, 2, 18, L)
    for y in (yb - 18, yb - 8): a.rect(3, y, 18, 2, IRON); a.rect(3, y, 18, 1, IRON_L)
    a.ellipse((3, yb - 26, 20, yb - 19), O); a.ellipse((4, yb - 25, 19, yb - 20), S)
    for x, y in ((6, yb - 26), (10, yb - 27), (14, yb - 26), (8, yb - 24), (12, yb - 24)):   # apples on top
        a.ellipse((x, y, x + 3, y + 3), (200, 60, 70)); a.px(x + 1, y + 1, (250, 150, 150))
@shape('MUSHROOM BASKET', 'MUSHROOM BASKET', 'ORNAMENT', 1, 1, 'SMALL')
def _(a):
    yb = a.h - 3; cap, capl, stem = (150, 96, 62), (196, 140, 96), (240, 228, 206)
    for x, y in ((5, yb - 13), (10, yb - 15), (14, yb - 12)):
        a.rect(x + 2, y + 3, 2, 4, stem)
        a.ellipse((x, y, x + 6, y + 4), cap); a.d.chord((x, y, x + 6, y + 4), 180, 270, fill=a.c(capl))
    a.d.arc((3, yb - 20, 20, yb - 4), 180, 360, fill=O)
    a.poly([(2, yb - 9), (21, yb - 9), (18, yb), (5, yb)], B, O)
    for y in (yb - 7, yb - 4): a.line([(4, y), (19, y)], S)
    for x in (7, 11, 15): a.line([(x, yb - 8), (x, yb - 1)], L)
@shape('HANGING PANS', 'HANGING PANS', 'WALLART', 1, 1, 'WALL', size=(24, WALL_H))
def _(a):
    a.rect(1, 12, 22, 2, BW_D); a.px(0, 12, BW_D); a.px(23, 12, BW_D)
    for x in (5, 12, 19): a.line([(x, 14), (x, 17)], IRON)
    a.ellipse((1, 22, 10, 31), O); a.ellipse((2, 23, 9, 30), B); a.ellipse((3, 24, 7, 28), L); a.rect(5, 17, 1, 6, O)
    a.rect(11, 17, 2, 14, O); a.ellipse((9, 29, 15, 34), O); a.ellipse((10, 30, 14, 33), S)   # a ladle
    a.ellipse((14, 24, 23, 33), O); a.ellipse((15, 25, 22, 32), B); a.d.arc((15, 25, 22, 32), 190, 260, fill=H); a.rect(18, 17, 1, 8, O)

# ---------------------------------------------------------------- the ELVEN valley
EV_LEAF, EV_LEAF_L, EV_LEAF_D = (150, 196, 150), (206, 232, 196), (96, 140, 104)
EV_GLOW, EV_GLOW_L = (250, 236, 180), (255, 252, 230)
EV_SILVER, EV_SILVER_D = (214, 220, 232), (140, 148, 168)
@paper('ARCH WALL', 'ARCH WALL')
def _(a):
    a.rect(0, 0, 24, 24, B)
    a.poly(lancet(3, 21, 2, 24), S); a.poly(lancet(4, 20, 3, 24), L)
    a.poly(lancet(6, 18, 6, 24), B)
    a.line([(12, 9), (12, 23)], S)
    for y in (4, 12, 20):   # a vine up the pier between the arches
        a.px(0, y, EV_LEAF_D); a.px(1, y - 1, EV_LEAF); a.px(23, y + 4, EV_LEAF); a.px(22, y + 3, EV_LEAF_D)
@trim('LEAF TRIM', 'LEAF TRIM')
def _(a):
    a.rect(0, 0, 24, 1, O); a.rect(0, 1, 24, 18, B); a.rect(0, 1, 24, 1, H)
    for x in range(24):
        y = 10 + round(3 * math.sin(x * math.pi / 12))
        a.px(x, y, S)
    for k, x in enumerate((3, 9, 15, 21)):
        y = 10 + round(3 * math.sin(x * math.pi / 12)); up = -1 if k % 2 == 0 else 1
        a.ellipse((x - 2, y + up * 4 - 1, x + 1, y + up * 4 + 1), L); a.px(x - 1, y + up * 2, S)
    a.rect(0, 17, 24, 1, L)
    a.rect(0, 19, 24, 4, O); a.rect(0, 19, 24, 1, S)
@ground('MOONSTONE FLOOR', 'MOONSTONE FLOOR')
def _(a):
    a.rect(0, 0, 48, 48, B)
    for (box, s0, s1) in (((-24, -24, 24, 24), 0, 90), ((24, -24, 72, 24), 90, 180),
                          ((-24, 24, 24, 72), 270, 360), ((24, 24, 72, 72), 180, 270)):
        a.d.arc(box, s0, s1, fill=S)
    for (box, s0, s1) in (((-18, -18, 18, 18), 0, 90), ((30, -18, 66, 18), 90, 180),
                          ((-18, 30, 18, 66), 270, 360), ((30, 30, 66, 66), 180, 270)):
        a.d.arc(box, s0, s1, fill=L)
    for (x, y) in ((24, 24), (0, 0), (0, 47), (47, 0), (47, 47)):
        a.poly([(x, y - 3), (x + 3, y), (x, y + 3), (x - 3, y)], EV_SILVER, EV_SILVER_D)
    for k in range(10): a.px((k * 17 + 5) % 48, (k * 29 + 11) % 48, H)
@shape('ARCH WINDOW', 'ARCH WINDOW', 'WINDOW', 1, 1, 'WALL', size=(24, WALL_H), flags=FLAG_SKY)
def _(a):
    s0, s1 = sky(a)
    a.poly(lancet(3, 20, 4, 40), O); a.poly(lancet(4, 19, 5, 39), B)
    a.poly(lancet(6, 17, 8, 37), s0)
    a.rect(6, 20, 12, 17, s0); a.rect(6, 26, 12, 11, s1)
    a.rect(11, 12, 2, 25, B); a.rect(6, 22, 12, 1, B)
    a.ellipse((9, 12, 14, 17), None, L)   # a round of tracery
    a.px(8, 26, (240, 250, 255)); a.px(9, 25, (240, 250, 255))
    a.rect(2, 39, 20, 3, S); a.rect(2, 39, 20, 1, L)
    for x, y in ((3, 30), (2, 34), (20, 28), (21, 33)): a.px(x, y, EV_LEAF); a.px(x, y + 1, EV_LEAF_D)
@shape('LEAF LANTERN', 'LEAF LANTERN', 'ORNAMENT', 1, 1, 'FURN', up=24, flags=FLAG_SHADOW)
def _(a):
    yb = a.h - 2
    a.rect(11, 8, 2, yb - 10, B); a.rect(11, 8, 1, yb - 10, L)
    a.d.arc((11, 2, 21, 12), 180, 360, fill=a.col(B)); a.line([(21, 7), (21, 10)], B)
    a.poly([(21, 10), (25, 16), (21, 24), (17, 16)], O)
    a.poly([(21, 11), (24, 16), (21, 23), (18, 16)], EV_GLOW); a.line([(21, 12), (21, 22)], EV_GLOW_L)
    for x, d in ((9, -1), (14, 1)):   # leaves at the foot
        a.poly([(12, yb - 3), (12 + d * 6, yb - 7), (12 + d * 7, yb - 4)], EV_LEAF, EV_LEAF_D)
    a.ellipse((6, yb - 3, 17, yb + 1), O); a.ellipse((7, yb - 2, 16, yb), S)
@shape('HARP', 'HARP', 'ORNAMENT', 1, 1, 'FURN', up=16, flags=FLAG_SHADOW)
def _(a):
    yb = a.h - 2; st = (250, 246, 230)
    a.box(3, 6, 4, yb - 7)                                    # the pillar
    a.line([(5, 6), (10, 3), (16, 5), (21, 3)], O); a.line([(5, 7), (10, 4), (16, 6), (21, 4)], L)   # the neck
    a.poly([(19, 4), (22, 4), (10, yb - 2), (6, yb - 2)], B, O)   # the soundbox
    for k in range(6):
        x = 8 + k * 2
        ytop = 5 + (1 if k % 2 else 0)
        ybot = yb - 3 - (k * (yb - 8)) // 12
        a.line([(x, ytop + 1), (x, ybot)], st)
    a.box(2, yb - 2, 10, 3, S)
    a.px(4, 8, H); a.px(20, 3, GOLD_F)
@shape('MOON TREE', 'MOON TREE', 'PLANT', 1, 1, 'FURN', up=22, flags=FLAG_SHADOW)
def _(a):
    yb = a.h - 2; bark, bark_d = (232, 232, 238), (170, 172, 186)
    a.poly([(10, yb - 8), (14, yb - 8), (13, yb - 24), (11, yb - 24)], bark, bark_d)
    a.line([(12, yb - 20), (6, yb - 28)], bark); a.line([(12, yb - 22), (18, yb - 30)], bark)
    for (cx, cy, r) in ((12, yb - 34, 8), (5, yb - 28, 5), (19, yb - 29, 5), (12, yb - 42, 4)):
        a.ellipse((cx - r, cy - r, cx + r, cy + r), EV_LEAF_D); a.ellipse((cx - r + 1, cy - r + 1, cx + r - 1, cy + r - 2), EV_LEAF)
        a.px(cx - r // 2, cy - r // 2, EV_LEAF_L); a.px(cx + 1, cy - 1, EV_SILVER)
    for (x, y) in ((8, yb - 37), (16, yb - 33), (11, yb - 29)): a.px(x, y, EV_GLOW_L)
    a.box(6, yb - 8, 12, 9); a.box(5, yb - 9, 14, 3, L); a.rect(7, yb - 5, 10, 1, S)
@shape('HIGHBACK CHAIR', 'HIGHBACK CHAIR', 'CHAIR', 1, 1, 'FURN', up=16, flags=FLAG_SHADOW, seat=(SEAT_SIT, 22, 12))
def _(a):
    yb = a.h - 1
    a.poly(lancet(5, 18, 1, yb - 14), O); a.poly(lancet(6, 17, 2, yb - 14), B)
    a.poly(lancet(8, 15, 6, yb - 17), S)
    a.poly([(11, 10), (13, 14), (11, 19), (9, 14)], EV_LEAF); a.line([(11, 11), (11, 18)], EV_LEAF_D)
    a.box(3, yb - 15, 18, 5, L); a.rect(4, yb - 14, 16, 1, H)
    a.box(3, yb - 11, 18, 3, B)
    for lx in (4, 17): a.box(lx, yb - 9, 3, 10, S)
    a.d.arc((4, yb - 8, 19, yb + 2), 200, 340, fill=O)
@shape('FOUNTAIN', 'FOUNTAIN', 'ORNAMENT', 1, 1, 'FURN', up=8, flags=FLAG_SHADOW)
def _(a):
    yb = a.h - 2; w0, w1, w2 = (110, 170, 220), (160, 210, 240), (230, 246, 255)
    a.box(9, yb - 10, 6, 11); a.rect(10, yb - 9, 1, 9, L)
    a.ellipse((1, yb - 19, 22, yb - 9), O); a.ellipse((2, yb - 18, 21, yb - 10), B)
    a.ellipse((4, yb - 17, 19, yb - 12), w0); a.ellipse((6, yb - 16, 13, yb - 14), w1)
    a.rect(11, yb - 27, 2, 10, S); a.ellipse((8, yb - 29, 15, yb - 26), B, O)
    for (x, y) in ((6, yb - 24), (17, yb - 24), (4, yb - 20), (19, yb - 20), (9, yb - 31), (14, yb - 31)):
        a.px(x, y, w2)
    a.d.arc((5, yb - 30, 18, yb - 14), 200, 340, fill=a.c(w1))
    a.box(5, yb - 2, 14, 3, S)
@shape('LEAF BANNER', 'LEAF BANNER', 'WALLART', 1, 1, 'WALL', size=(24, WALL_H))
def _(a):
    a.rect(4, 8, 16, 2, EV_SILVER_D); a.px(3, 8, EV_SILVER); a.px(20, 8, EV_SILVER)
    a.poly([(6, 10), (17, 10), (17, 36), (11, 43), (6, 36)], B, O)
    a.rect(7, 11, 1, 25, EV_SILVER); a.rect(16, 11, 1, 25, EV_SILVER); a.rect(8, 11, 8, 1, L)
    a.poly([(11, 17), (15, 23), (11, 32), (7, 23)], EV_SILVER, EV_SILVER_D); a.line([(11, 19), (11, 30)], EV_SILVER_D)
    a.poly(star(11, 14, 2.5, 1), EV_GLOW_L)
@shape('LEAF RUG', 'LEAF RUG', 'MAT', 2, 2, 'MAT')
def _(a):
    a.ellipse((2, 5, a.w - 3, a.h - 4), O); a.ellipse((3, 6, a.w - 4, a.h - 5), B)
    a.ellipse((6, 9, a.w - 7, a.h - 8), None, EV_SILVER)
    cx, cy = a.w // 2, a.h // 2
    for k in range(6):
        ang = k * math.pi / 3
        x, y = cx + 11 * math.cos(ang), cy + 9 * math.sin(ang)
        a.poly([(cx + 4 * math.cos(ang), cy + 3 * math.sin(ang)), (x + 3 * math.sin(ang), y - 2 * math.cos(ang)),
                (cx + 15 * math.cos(ang), cy + 12 * math.sin(ang)), (x - 3 * math.sin(ang), y + 2 * math.cos(ang))], L)
    a.ellipse((cx - 3, cy - 3, cx + 3, cy + 3), EV_SILVER, EV_SILVER_D)
@shape('BOOK STAND', 'BOOK STAND', 'ORNAMENT', 1, 1, 'FURN', up=12, flags=FLAG_SHADOW)
def _(a):
    yb = a.h - 2; pg, pl = (248, 244, 228), (170, 160, 140)
    a.box(10, yb - 22, 4, 21); a.rect(11, yb - 21, 1, 19, L)
    a.ellipse((5, yb - 3, 18, yb + 1), O); a.ellipse((6, yb - 2, 17, yb), B)
    a.poly([(2, yb - 26), (21, yb - 26), (19, yb - 20), (4, yb - 20)], B, O)
    a.poly([(3, yb - 31), (11, yb - 29), (11, yb - 23), (4, yb - 25)], pg, pl)
    a.poly([(20, yb - 31), (12, yb - 29), (12, yb - 23), (19, yb - 25)], pg, pl)
    for k in range(3): a.line([(5, yb - 29 + k * 2), (9, yb - 28 + k * 2)], pl); a.line([(14, yb - 28 + k * 2), (18, yb - 29 + k * 2)], pl)
    a.line([(12, yb - 23), (13, yb - 18)], (200, 60, 70))   # the ribbon

# ---------------------------------------------------------------- the ASHEN fortress
LAVA_D, LAVA, LAVA_L, LAVA_C = (150, 40, 30), (232, 92, 40), (250, 160, 60), (255, 230, 140)
@paper('BLOCK WALL', 'BLOCK WALL')
def _(a):
    a.rect(0, 0, 24, 24, S)
    blocks = [(0, 0, 10, 7), (11, 0, 13, 7), (0, 8, 6, 8), (7, 8, 11, 8), (19, 8, 5, 8), (0, 17, 13, 7), (14, 17, 10, 7)]
    for (x, y, w, h) in blocks:
        a.poly([(x + 1, y), (x + w - 1, y), (x + w - 1, y + h - 1), (x, y + h - 1), (x, y + 1)], B)
        a.rect(x + 1, y, w - 2, 1, L)
    a.line([(15, 7), (13, 10), (14, 13), (12, 16)], LAVA_D); a.line([(15, 8), (13, 11), (14, 14)], LAVA)
    a.px(14, 11, LAVA_L)
    a.px(4, 20, LAVA_D); a.px(21, 3, H)
@trim('SPIKE TRIM', 'SPIKE TRIM')
def _(a):
    for x in (0, 8, 16):
        a.poly([(x + 1, 8), (x + 4, 0), (x + 7, 8)], O); a.poly([(x + 2, 8), (x + 4, 2), (x + 6, 8)], L)
        a.px(x + 4, 2, H)
    a.rect(0, 8, 24, 1, O); a.rect(0, 9, 24, 10, B); a.rect(0, 9, 24, 1, L)
    for x in (2, 10, 18): a.rect(x, 12, 2, 2, L); a.px(x + 1, 13, O)
    a.rect(0, 16, 24, 1, S)
    a.rect(0, 19, 24, 4, O); a.rect(0, 19, 24, 1, LAVA_D)
@ground('LAVA FLOOR', 'LAVA FLOOR')
def _(a):
    a.rect(0, 0, 48, 48, O)
    slabs = [(1, 1, 22, 15), (24, 1, 23, 12), (1, 17, 14, 14), (16, 14, 18, 17), (35, 14, 12, 17), (1, 32, 19, 15), (21, 32, 26, 15)]
    for (x, y, w, h) in slabs:
        a.rect(x, y, w, h, S); a.rect(x + 1, y + 1, w - 2, 1, B); a.px(x + w // 3, y + h // 2, B)
    a.line([(15, 16), (16, 22), (15, 31)], LAVA); a.line([(23, 1), (24, 7), (23, 14)], LAVA)
    a.line([(20, 31), (28, 32), (34, 31)], LAVA); a.line([(35, 14), (40, 13), (47, 14)], LAVA_D)
    for (x, y) in ((16, 22), (24, 7), (28, 32)): a.px(x, y, LAVA_C)
    a.ellipse((38, 37, 43, 41), LAVA_D); a.ellipse((39, 38, 42, 40), LAVA_L)   # a vent
@shape('BRAZIER', 'BRAZIER', 'ORNAMENT', 1, 1, 'FURN', up=16, flags=FLAG_SHADOW)
def _(a):
    yb = a.h - 2
    for (x0, x1) in ((6, 3), (17, 20), (12, 12)):
        a.line([(x0, yb - 16), (x1, yb)], O); a.line([(x0 + 1, yb - 16), (x1 + 1, yb)], B)
    a.rect(6, yb - 9, 12, 2, S)
    a.poly([(2, yb - 23), (21, yb - 23), (18, yb - 15), (5, yb - 15)], B, O); a.rect(4, yb - 22, 16, 1, L)
    for x in (5, 9, 13, 17): a.px(x, yb - 19, H)
    a.poly([(12, yb - 39), (18, yb - 28), (17, yb - 23), (6, yb - 23), (5, yb - 29)], FLAME)
    a.poly([(12, yb - 33), (16, yb - 27), (15, yb - 23), (8, yb - 23), (8, yb - 27)], FLAME_L)
    a.rect(11, yb - 27, 3, 4, FLAME_C); a.px(7, yb - 35, FLAME_L); a.px(17, yb - 37, FLAME)
@shape('ANVIL', 'ANVIL', 'ORNAMENT', 1, 1, 'FURN', up=2, flags=FLAG_SHADOW)
def _(a):
    yb = a.h - 2; wd, wl = (110, 72, 46), (150, 102, 66)
    a.ellipse((4, yb - 4, 19, yb + 1), wd); a.rect(4, yb - 12, 16, 10, wd); a.rect(5, yb - 12, 14, 9, wl)
    a.ellipse((4, yb - 14, 19, yb - 9), wd); a.ellipse((5, yb - 13, 18, yb - 10), (196, 150, 100))
    a.poly([(1, yb - 22), (19, yb - 22), (22, yb - 19), (16, yb - 18), (14, yb - 15), (8, yb - 15), (6, yb - 18), (3, yb - 19)], B, O)
    a.rect(3, yb - 21, 15, 1, L); a.px(4, yb - 21, H)
    a.rect(9, yb - 24, 6, 2, LAVA); a.rect(10, yb - 24, 3, 1, LAVA_C)   # a glowing ingot
    a.line([(20, yb - 2), (22, yb - 12)], wd); a.rect(20, yb - 15, 4, 3, O)   # the hammer
@shape('SPIKED THRONE', 'SPIKED THRONE', 'CHAIR', 1, 1, 'FURN', up=18, flags=FLAG_SHADOW, seat=(SEAT_SIT, 32, 12))
def _(a):
    yb = a.h - 1; seat = (120, 30, 40)
    a.poly([(3, 12), (4, 2), (7, 9), (9, 0), (12, 8), (15, 0), (17, 9), (20, 2), (21, 12)], O)
    a.poly([(4, 12), (5, 5), (7, 11), (9, 3), (12, 10), (15, 3), (17, 11), (19, 5), (20, 12)], B)
    a.box(3, 11, 18, yb - 22, B); a.rect(5, 13, 14, yb - 26, S)
    a.poly([(12, 15), (15, 19), (12, 23), (9, 19)], LAVA, LAVA_D); a.px(12, 18, LAVA_C)
    a.box(2, yb - 16, 20, 6, seat, O); a.rect(3, yb - 15, 18, 1, (170, 60, 70))
    a.poly([(0, yb - 22), (4, yb - 17), (4, yb - 6), (0, yb - 6)], B, O); a.poly([(24, yb - 22), (20, yb - 17), (20, yb - 6), (23, yb - 6)], B, O)
    a.box(2, yb - 10, 20, 8, S)
    a.rect(2, yb - 2, 4, 3, O); a.rect(18, yb - 2, 4, 3, O)
@shape('LAVA POOL', 'LAVA POOL', 'MAT', 2, 2, 'MAT')
def _(a):
    rock, rock_l = (60, 52, 60), (96, 86, 96)
    a.poly([(4, 14), (14, 5), (30, 4), (43, 10), (45, 26), (40, 40), (24, 45), (8, 41), (2, 28)], rock)
    a.poly([(7, 15), (15, 8), (29, 7), (40, 12), (42, 26), (37, 37), (24, 42), (10, 38), (5, 28)], B)
    a.poly([(12, 18), (20, 12), (30, 13), (36, 20), (34, 31), (24, 36), (14, 32)], L)
    a.ellipse((19, 19, 29, 27), H)
    a.line([(9, 24), (16, 27), (18, 34)], S); a.line([(31, 9), (33, 16)], S); a.line([(38, 28), (32, 34)], S)
    for (x, y) in ((6, 12), (16, 6), (42, 12), (44, 27), (25, 44)): a.px(x, y, rock_l)
@shape('OBSIDIAN SPIRE', 'OBSIDIAN SPIRE', 'ORNAMENT', 1, 1, 'FURN', up=20, flags=FLAG_SHADOW)
def _(a):
    yb = a.h - 2
    for (pts, f) in (([(4, yb), (6, yb - 18), (9, yb - 26), (11, yb)], S), ([(14, yb), (15, yb - 22), (18, yb - 30), (21, yb)], S),
                     ([(7, yb), (10, yb - 30), (12, yb - 42), (15, yb - 30), (17, yb)], B)):
        a.poly(pts, f, O)
    a.line([(12, yb - 40), (11, yb - 20)], L); a.line([(12, yb - 38), (12, yb - 30)], H)
    a.line([(18, yb - 28), (17, yb - 16)], L); a.line([(8, yb - 24), (7, yb - 14)], L)
    a.rect(2, yb - 1, 20, 2, LAVA_D); a.rect(6, yb - 1, 12, 1, LAVA); a.px(12, yb - 1, LAVA_C)
@shape('WAR BANNER', 'WAR BANNER', 'WALLART', 1, 1, 'WALL', size=(24, WALL_H))
def _(a):
    a.rect(3, 9, 18, 2, IRON); a.px(2, 9, IRON_L); a.px(21, 9, IRON_L)
    a.poly([(5, 11), (18, 11), (18, 36), (16, 40), (14, 35), (12, 42), (10, 36), (8, 41), (5, 35)], B, O)
    a.rect(6, 12, 12, 1, L)
    a.poly([(11, 17), (15, 22), (14, 30), (11, 27), (8, 30), (7, 22)], LAVA, LAVA_D)   # a flame sigil
    a.poly([(11, 21), (13, 24), (11, 26), (9, 24)], LAVA_C)
@shape('CHAINS', 'CHAINS', 'WALLART', 1, 1, 'WALL', size=(24, WALL_H))
def _(a):
    for x0, n in ((6, 6), (17, 4)):
        a.rect(x0 - 2, 6, 5, 3, O); a.rect(x0 - 1, 7, 3, 1, L)
        for k in range(n):
            y = 10 + k * 5
            if k % 2 == 0: a.ellipse((x0 - 2, y, x0 + 2, y + 5), None, B); a.px(x0 - 1, y + 1, H)
            else: a.rect(x0, y, 1, 5, B); a.px(x0, y + 1, H)
    a.ellipse((13, 31, 21, 39), None, B); a.ellipse((14, 32, 20, 38), None, S)   # a ring
@shape('WATCHTOWER', 'WATCHTOWER', 'ORNAMENT', 1, 1, 'FURN', up=26, flags=FLAG_SHADOW)
def _(a):
    yb = a.h - 2
    a.box(2, yb - 5, 20, 6, S)
    a.poly([(4, yb - 5), (20, yb - 5), (16, yb - 34), (8, yb - 34)], B, O)
    a.line([(9, yb - 32), (6, yb - 6)], L)
    for x in (3, 17): a.poly([(x, yb - 5), (x + 4, yb - 5), (x + 2, yb - 16)], S, O)   # buttresses
    a.poly([(6, yb - 34), (18, yb - 34), (20, yb - 41), (16, yb - 37), (12, yb - 47), (8, yb - 37), (4, yb - 41)], B, O)
    a.rect(11, yb - 38, 2, 3, LAVA_C); a.px(10, yb - 37, LAVA); a.px(13, yb - 37, LAVA)
    for y in (yb - 26, yb - 17): a.rect(11, y, 2, 3, LAVA_D); a.px(11, y, LAVA)
@shape('CAGE LANTERN', 'CAGE LANTERN', 'WALLART', 1, 1, 'WALL', size=(24, WALL_H))
def _(a):
    a.rect(8, 10, 8, 2, O); a.line([(12, 12), (12, 15)], B)
    a.ellipse((6, 15, 17, 21), None, O); a.rect(6, 18, 12, 15, LAVA_D)
    a.ellipse((8, 20, 15, 31), LAVA); a.ellipse((10, 23, 13, 29), LAVA_L); a.px(11, 25, LAVA_C)
    for x in (6, 9, 14, 17): a.line([(x, 18), (x, 33)], B)
    a.rect(5, 17, 14, 2, B); a.rect(5, 33, 14, 2, B); a.rect(5, 17, 14, 1, L)
    a.rect(11, 35, 2, 3, O)

# ---------------------------------------------------------------- outdoor sets (fork)
# The room taken outside: the wallpaper is the sky (FLAG_SKY: it goes to night
# with the windows), the trim is the horizon, the floor is the ground.
SNOW_W, SNOW_S, SNOW_D = (248, 250, 255), (206, 218, 236), (160, 176, 204)
PINE_D, PINE_M, PINE_L = (36, 84, 70), (54, 116, 88), (84, 150, 108)
def sky_paper(key, name):
    return shape(key, name, 'WALLPAPER', 1, 1, 'PAPER', size=(24, 24), flags=FLAG_SKY)
def sky_trim(key, name):
    return shape(key, name, 'TRIM', 1, 1, 'TRIM', size=(24, TRIM_H), flags=FLAG_SKY)

# ---- the SEASIDE (coast)
SEA_D, SEA_M, SEA_L = (40, 120, 160), (64, 160, 190), (150, 216, 226)
SAND_M, SAND_L = (236, 214, 164), (248, 234, 196)
@sky_paper('SEA SKY', 'SUNNY SKY')
def _(a):
    s0, s1 = sky(a)
    a.rect(0, 0, 24, 24, s0)
    a.ellipse((3, 5, 12, 10), s1); a.ellipse((7, 3, 15, 9), s1); a.rect(3, 8, 13, 2, s1)   # a cloud
    a.px(9, 4, (255, 255, 255)); a.px(10, 4, (255, 255, 255))
    a.rect(16, 17, 6, 1, s1)   # a wisp
@sky_trim('SEA TRIM', 'SEA HORIZON TRIM')
def _(a):
    s0, s1 = sky(a)
    a.rect(0, 0, 24, 3, s1)
    a.rect(0, 3, 24, 9, SEA_M); a.rect(0, 3, 24, 1, SEA_D)
    for (x, y) in ((2, 5), (13, 6), (7, 8), (19, 9), (4, 10)): a.rect(x, y, 3, 1, SEA_L)
    a.rect(0, 12, 24, 4, SEA_L)
    for x in range(0, 24, 6): a.ellipse((x - 1, 11, x + 4, 14), (255, 255, 255))   # the surf
    a.rect(0, 16, 24, 7, SAND_M); a.rect(0, 16, 24, 1, B); a.px(5, 19, SAND_L); a.px(16, 21, SAND_L)
@ground('BEACH FLOOR', 'BEACH FLOOR')
def _(a):
    a.rect(0, 0, 48, 48, B)
    for k in range(26): a.px((k * 19 + 7) % 48, (k * 31 + 3) % 48, S if k % 3 else L)
    a.d.chord((6, 8, 13, 15), 180, 360, fill=a.col((246, 196, 200))); a.line([(8, 11), (9, 9)], (220, 150, 160)); a.line([(11, 11), (10, 9)], (220, 150, 160))
    a.poly(star(34, 30, 4, 1.8), (236, 130, 80), (200, 90, 60))
    for (x, y) in ((22, 4), (25, 12), (21, 20), (24, 28)): a.ellipse((x, y, x + 2, y + 4), S)   # footprints
    a.ellipse((40, 8, 43, 10), (250, 248, 240)); a.ellipse((10, 38, 13, 40), (250, 248, 240))
@shape('PALM TREE', 'PALM TREE', 'PLANT', 1, 1, 'FURN', up=26, flags=FLAG_SHADOW)
def _(a):
    yb = a.h - 2; fr, fl, fd = (90, 170, 90), (150, 210, 120), (50, 120, 70)
    for k in range(9):   # a leaning ringed trunk
        y = yb - 4 - k * 4; x = 10 + round(2.6 * math.sin(k / 9 * 2.4))
        a.rect(x, y, 5, 4, B); a.rect(x, y, 5, 1, S); a.px(x + 1, y + 1, L)
    tx, ty = 13, yb - 38
    for (ex, ey) in ((-12, 5), (-9, -4), (0, -8), (9, -4), (12, 6), (5, 9), (-5, 9)):
        a.poly([(tx, ty), (tx + ex * 0.6 + 1, ty + ey * 0.6 - 2), (tx + ex, ty + ey), (tx + ex * 0.6 - 1, ty + ey * 0.6 + 1)], fr, fd)
        a.line([(tx, ty), (tx + ex * 0.8, ty + ey * 0.8)], fl)
    for (x, y) in ((11, ty + 1), (14, ty + 2)): a.ellipse((x, y, x + 3, y + 3), (120, 80, 50))
    a.ellipse((5, yb - 2, 19, yb + 1), SAND_M)
@shape('BEACH UMBRELLA', 'BEACH UMBRELLA', 'ORNAMENT', 1, 1, 'FURN', up=24, flags=FLAG_SHADOW)
def _(a):
    yb = a.h - 2; wh = (250, 248, 240)
    a.line([(12, 10), (11, yb)], (200, 200, 206)); a.line([(13, 10), (12, yb)], (140, 140, 150))
    a.d.chord((0, 2, 24, 22), 180, 360, fill=a.col(B))
    for k in range(4):   # white panels between the colour
        x0 = k * 6
        a.poly([(12, 2), (x0 + 3, 12), (x0 + 6, 12)], wh) if k % 2 else None
    a.d.arc((0, 2, 24, 22), 180, 360, fill=a.col(O)); a.rect(0, 12, 24, 1, O)
    for x in range(1, 24, 3): a.px(x, 13, S)
    a.rect(11, 0, 2, 3, O)
    a.ellipse((6, yb - 1, 18, yb + 1), SAND_M)
@shape('DECK CHAIR', 'DECK CHAIR', 'CHAIR', 1, 1, 'FURN', up=6, flags=FLAG_SHADOW, seat=(SEAT_SIT, 16, 12))
def _(a):
    yb = a.h - 1; wd, wo = (196, 150, 100), (120, 84, 54); wh = (250, 248, 240)
    a.line([(4, yb - 26), (18, yb)], wo); a.line([(5, yb - 26), (19, yb)], wd)
    a.line([(19, yb - 12), (4, yb)], wo); a.line([(20, yb - 12), (5, yb)], wd)
    a.poly([(5, yb - 25), (10, yb - 25), (19, yb - 11), (16, yb - 8)], B, O)
    for k in range(3): a.line([(7 + k * 3, yb - 24 + k * 5), (11 + k * 3, yb - 24 + k * 5)], wh)
    a.rect(14, yb - 12, 8, 2, wd); a.rect(14, yb - 12, 8, 1, (226, 190, 140))
@shape('SANDCASTLE', 'SANDCASTLE', 'ORNAMENT', 1, 1, 'SMALL')
def _(a):
    yb = a.h - 3
    a.box(3, yb - 9, 18, 10); a.rect(4, yb - 8, 16, 1, L)
    for x in (3, 15): a.box(x, yb - 15, 6, 7); a.rect(x, yb - 17, 2, 2, B); a.rect(x + 4, yb - 17, 2, 2, B)
    a.box(9, yb - 20, 6, 12); a.rect(10, yb - 19, 1, 10, L); a.ellipse((10, yb - 6, 13, yb), O)
    a.line([(12, yb - 20), (12, yb - 25)], (110, 90, 70)); a.poly([(12, yb - 25), (17, yb - 23), (12, yb - 22)], (230, 70, 70))
    a.px(5, yb - 4, (246, 196, 200)); a.px(18, yb - 3, (250, 248, 240))
@shape('SURFBOARD', 'SURFBOARD', 'ORNAMENT', 1, 1, 'FURN', up=20, flags=FLAG_SHADOW)
def _(a):
    yb = a.h - 2; wh = (250, 248, 240)
    a.ellipse((6, 1, 18, yb + 2), O); a.ellipse((7, 2, 17, yb + 1), B)
    a.rect(11, 3, 2, yb - 3, wh); a.ellipse((8, 4, 11, 14), L)
    a.poly([(8, yb - 18), (16, yb - 22), (16, yb - 18), (8, yb - 14)], (250, 220, 90))
    a.ellipse((3, yb - 1, 21, yb + 1), SAND_M)
@shape('KITE', 'KITE', 'WALLART', 1, 1, 'WALL', size=(24, WALL_H))
def _(a):
    wh = (250, 248, 240)
    a.poly([(12, 4), (20, 12), (12, 24), (4, 12)], B, O)
    a.poly([(12, 4), (20, 12), (12, 12)], L); a.poly([(12, 12), (12, 24), (4, 12)], S)
    a.line([(12, 4), (12, 24)], O); a.line([(4, 12), (20, 12)], O)
    pts = [(12, 24), (10, 28), (13, 32), (10, 36), (12, 40), (9, 45)]
    a.line(pts, (120, 110, 100))
    for (x, y), c in zip(pts[1:5], ((230, 70, 70), (250, 220, 90), (230, 70, 70), (250, 220, 90))):
        a.poly([(x - 2, y - 1), (x + 2, y + 1), (x - 2, y + 1)], c)
    a.px(15, 8, wh)
@shape('GULLS', 'GULLS', 'WALLART', 1, 1, 'WALL', size=(24, WALL_H))
def _(a):
    wh, gr, dk = (250, 250, 250), (180, 184, 194), (70, 70, 80)
    for (x, y, s) in ((4, 14, 1.0), (15, 8, 1.3), (14, 26, 0.8)):
        w = round(5 * s)
        a.poly([(x, y + 2), (x + w, y - 1), (x + w + 1, y + 1), (x + w + 2, y - 1), (x + 2 * w + 2, y + 2), (x + w + 1, y + 3)], wh, gr)
        a.line([(x, y + 2), (x + w, y - 1)], dk); a.line([(x + w + 2, y - 1), (x + 2 * w + 2, y + 2)], dk)
        a.px(x + w + 1, y + 3, (240, 170, 60))
@shape('BEACH TOWEL', 'BEACH TOWEL', 'MAT', 2, 2, 'MAT')
def _(a):
    wh = (250, 248, 240)
    a.rect(6, 4, a.w - 12, a.h - 8, O); a.rect(7, 5, a.w - 14, a.h - 10, B)
    for y in range(9, a.h - 8, 8): a.rect(7, y, a.w - 14, 3, wh)
    for x in range(8, a.w - 8, 2): a.px(x, 3, L); a.px(x, a.h - 4, L)   # the fringe
    a.ellipse((a.w - 18, a.h - 16, a.w - 11, a.h - 9), (250, 220, 90))   # a little sun
@shape('TIDE POOL', 'TIDE POOL', 'MAT', 2, 2, 'MAT')
def _(a):
    a.ellipse((2, 6, a.w - 3, a.h - 3), O); a.ellipse((3, 7, a.w - 4, a.h - 4), B)
    for (x, y) in ((3, 16), (12, 7), (34, 8), (42, 22), (30, 40), (8, 34)): a.ellipse((x, y, x + 6, y + 5), L, O)
    a.ellipse((9, 13, a.w - 10, a.h - 10), SEA_D); a.ellipse((10, 14, a.w - 11, a.h - 11), SEA_M)
    a.ellipse((14, 17, 26, 22), SEA_L)
    a.poly(star(30, 30, 4, 1.8), (236, 130, 80), (200, 90, 60))
    for (x, y) in ((18, 28), (24, 33)): a.px(x, y, (250, 248, 240))
    a.line([(16, 34), (17, 30), (19, 34)], (90, 170, 90))
@shape('SHELL SEAT', 'SHELL SEAT', 'CUSHION', 1, 1, 'SMALL', seat=(SEAT_SIT, 18, 12))
def _(a):
    yb = a.h - 3
    a.d.pieslice((1, yb - 20, 22, yb + 1), 180, 360, fill=a.col(O))
    a.d.pieslice((2, yb - 19, 21, yb), 180, 360, fill=a.col(B))
    for k in range(5):
        ang = math.pi + (k + 1) * math.pi / 6
        a.line([(11.5, yb - 9), (11.5 + 9 * math.cos(ang), yb - 9 + 9 * math.sin(ang))], S)
    a.d.arc((5, yb - 16, 18, yb - 3), 200, 260, fill=a.col(H))
    a.box(2, yb - 9, 19, 9); a.rect(3, yb - 8, 17, 2, L)
@shape('LIGHTHOUSE', 'LIGHTHOUSE', 'ORNAMENT', 1, 1, 'FURN', up=26, flags=FLAG_SHADOW)
def _(a):
    yb = a.h - 2; wh = (250, 248, 240)
    a.box(3, yb - 4, 18, 5, (150, 146, 140), (90, 88, 86))
    a.poly([(6, yb - 4), (18, yb - 4), (15, yb - 32), (9, yb - 32)], wh, O)
    for y in (yb - 10, yb - 22):
        w0 = 6 + (yb - 4 - y) * 3 // 28; w1 = 18 - (yb - 4 - y) * 3 // 28
        a.poly([(w0, y), (w1, y), (w1 - 1, y - 6), (w0 + 1, y - 6)], B)
    a.rect(9, yb - 38, 6, 6, (255, 236, 150)); a.rect(9, yb - 38, 6, 6, None) if False else None
    a.rect(8, yb - 32, 8, 2, O); a.rect(8, yb - 39, 8, 1, O); a.rect(8, yb - 38, 1, 6, O); a.rect(15, yb - 38, 1, 6, O)
    a.poly([(8, yb - 39), (16, yb - 39), (12, yb - 44)], B, O)
    a.rect(10, yb - 36, 3, 2, (255, 255, 230))
@shape('SAND PAIL', 'SAND PAIL', 'ORNAMENT', 1, 1, 'SMALL')
def _(a):
    yb = a.h - 3
    a.poly([(4, yb - 12), (16, yb - 12), (14, yb), (6, yb)], B, O); a.rect(5, yb - 11, 10, 1, L); a.rect(7, yb - 10, 2, 9, L)
    a.d.arc((4, yb - 18, 16, yb - 8), 180, 360, fill=a.col(O))
    a.ellipse((5, yb - 13, 15, yb - 11), SAND_M)
    a.line([(17, yb), (21, yb - 12)], (120, 110, 100)); a.poly([(15, yb - 1), (19, yb - 1), (18, yb + 1), (16, yb + 1)], (250, 220, 90))

# ---- the SNOWY CAMP (snowfield)
@sky_paper('SNOW SKY', 'SNOWFALL SKY')
def _(a):
    s0, s1 = sky(a)
    a.rect(0, 0, 24, 24, s0)
    for (x, y) in ((3, 2), (15, 5), (8, 11), (20, 14), (2, 19), (13, 21), (22, 1), (10, 17)):
        a.px(x, y, SNOW_W)
    for (x, y) in ((17, 9), (5, 7)):   # flakes, a little bigger
        a.px(x, y, SNOW_W); a.px(x - 1, y, s1); a.px(x + 1, y, s1); a.px(x, y - 1, s1); a.px(x, y + 1, s1)
@sky_trim('PINE TRIM', 'PINE RIDGE TRIM')
def _(a):
    s0, s1 = sky(a)
    a.rect(0, 0, 24, 23, s0)
    a.ellipse((-8, 8, 14, 22), s1); a.ellipse((10, 6, 34, 22), s1)   # far hills
    for (cx, h) in ((4, 15), (13, 19), (20, 13)):
        top = 20 - h
        a.poly([(cx, top), (cx + 5, 20), (cx - 5, 20)], PINE_D)
        a.poly([(cx, top + 1), (cx + 3, top + 7), (cx - 3, top + 7)], PINE_M)
        a.poly([(cx, top), (cx + 2, top + 3), (cx - 2, top + 3)], SNOW_W)
        a.line([(cx - 4, top + 11), (cx - 1, top + 10)], SNOW_W)
    a.rect(0, 19, 24, 4, SNOW_W); a.rect(0, 22, 24, 1, SNOW_S)
@ground('SNOW FLOOR', 'SNOW FLOOR')
def _(a):
    a.rect(0, 0, 48, 48, SNOW_W)
    for (x0, y0, x1, y1) in ((2, 30, 26, 38), (24, 6, 46, 13)): a.ellipse((x0, y0, x1, y1), SNOW_S)
    for (x0, y0, x1, y1) in ((4, 31, 22, 35), (26, 7, 42, 10)): a.ellipse((x0, y0, x1, y1), SNOW_W)
    for k in range(10): a.px((k * 23 + 5) % 48, (k * 17 + 9) % 48, SNOW_D)
    for (x, y) in ((8, 6), (12, 10), (9, 15), (13, 19)):   # a little creature's tracks
        a.px(x, y, SNOW_D); a.px(x + 1, y, SNOW_D); a.px(x, y - 2, SNOW_S); a.px(x + 2, y - 1, SNOW_S)
    for k in range(6): a.px((k * 13 + 30) % 48, (k * 29 + 20) % 48, (190, 220, 250))   # glints
@shape('SNOWMAN', 'SNOWMAN', 'ORNAMENT', 1, 1, 'FURN', up=14, flags=FLAG_SHADOW)
def _(a):
    yb = a.h - 2; hat = (50, 50, 60)
    for (x0, y0, x1, y1) in ((3, yb - 16, 20, yb + 1), (5, yb - 27, 18, yb - 13), (7, yb - 36, 16, yb - 25)):
        a.ellipse((x0, y0, x1, y1), SNOW_D); a.ellipse((x0 + 1, y0 + 1, x1 - 1, y1 - 1), SNOW_W)
        a.d.arc((x0 + 1, y0 + 1, x1 - 1, y1 - 1), 20, 160, fill=a.col(SNOW_S))
    a.rect(6, yb - 26, 12, 3, B); a.rect(13, yb - 24, 3, 6, B); a.rect(6, yb - 26, 12, 1, L)   # the scarf
    a.px(10, yb - 32, hat); a.px(13, yb - 32, hat)
    a.poly([(11, yb - 30), (16, yb - 29), (11, yb - 28)], (240, 140, 60))
    for y in (yb - 20, yb - 16, yb - 10): a.px(11, y, hat)
    a.rect(6, yb - 37, 12, 2, hat); a.rect(8, yb - 44, 8, 7, hat); a.rect(8, yb - 39, 8, 1, B)
    a.line([(4, yb - 19), (0, yb - 24)], (120, 84, 54)); a.line([(19, yb - 19), (23, yb - 23)], (120, 84, 54))
@shape('SNOWY PINE', 'SNOWY PINE', 'PLANT', 1, 1, 'FURN', up=26, flags=FLAG_SHADOW)
def _(a):
    yb = a.h - 2
    a.rect(10, yb - 6, 4, 6, (120, 84, 54))
    for (top, half, bot) in ((2, 5, 16), (10, 8, 26), (19, 11, 38)):
        y0, y1 = top, yb - 44 + bot
        a.poly([(12, y0), (12 + half, y1), (12 - half, y1)], O)
        a.poly([(12, y0 + 1), (12 + half - 1, y1 - 1), (12 - half + 1, y1 - 1)], B)
        a.poly([(12, y0 + 2), (12 - half + 3, y1 - 2), (12 - 1, y1 - 2)], L)
        a.line([(12 - half + 1, y1 - 1), (12 - half // 2, y1 - 3), (12, y1 - 2), (12 + half // 2, y1 - 4), (12 + half - 1, y1 - 1)], SNOW_W)
    a.poly([(12, 1), (14, 5), (10, 5)], SNOW_W)
    a.ellipse((4, yb - 2, 20, yb + 1), SNOW_S)
@shape('CAMPFIRE', 'CAMPFIRE', 'ORNAMENT', 1, 1, 'FURN', up=6, flags=FLAG_SHADOW)
def _(a):
    yb = a.h - 2; wd, wo = (150, 100, 66), (90, 60, 40)
    a.ellipse((2, yb - 6, 21, yb + 1), (90, 70, 60))
    a.line([(5, yb - 2), (19, yb - 6)], wo); a.line([(5, yb - 3), (19, yb - 7)], wd)
    a.line([(4, yb - 6), (18, yb - 2)], wo); a.line([(4, yb - 7), (18, yb - 3)], wd)
    a.poly([(12, yb - 22), (17, yb - 11), (16, yb - 5), (7, yb - 5), (6, yb - 12)], FLAME)
    a.poly([(12, yb - 16), (15, yb - 9), (14, yb - 5), (9, yb - 5), (9, yb - 10)], FLAME_L)
    a.rect(11, yb - 8, 2, 3, FLAME_C); a.px(16, yb - 20, FLAME_L); a.px(8, yb - 24, FLAME)
    for k, x in enumerate((1, 5, 10, 15, 20)):
        y = yb - 1 - (1 if k % 2 else 0)
        a.ellipse((x, y - 2, x + 4, y + 2), B, O); a.px(x + 1, y - 1, L)
@shape('LOG BENCH', 'LOG BENCH', 'CHAIR', 2, 1, 'FURN', up=4, flags=FLAG_SHADOW, seat=(SEAT_SIT, 13, 14, 34))
def _(a):
    yb = a.h - 1
    for x in (5, 37): a.box(x, yb - 9, 7, 10); a.ellipse((x, yb - 11, x + 6, yb - 8), L, O); a.px(x + 3, yb - 10, S)
    a.box(1, yb - 15, 46, 7); a.rect(2, yb - 14, 44, 1, L)
    for x in range(6, 44, 7): a.rect(x, yb - 12, 3, 1, S)
    a.ellipse((0, yb - 16, 5, yb - 8), L, O); a.ellipse((1, yb - 14, 3, yb - 10), None, S)
    a.line([(3, yb - 16), (16, yb - 17), (30, yb - 16), (44, yb - 17)], SNOW_W); a.rect(6, yb - 16, 30, 1, SNOW_W)
@shape('IGLOO', 'IGLOO', 'ORNAMENT', 2, 2, 'FURN', up=6, flags=FLAG_SHADOW, seat=(SEAT_SLEEP, 51, 24))
def _(a):
    yb = a.h - 2
    a.d.chord((1, 14, 46, yb + 30), 180, 360, fill=a.col(O))
    a.d.chord((2, 15, 45, yb + 29), 180, 360, fill=a.col(SNOW_W))
    cy = (15 + yb + 29) // 2
    for k, y in enumerate(range(22, yb, 7)):
        a.line([(2, y), (45, y)], SNOW_S)
        for x in range(4 + (k % 2) * 5, 44, 10): a.line([(x, y), (x, min(y + 7, yb))], SNOW_S)
    a.d.arc((6, 18, 30, 40), 200, 250, fill=a.col(L))
    a.d.chord((15, yb - 22, 33, yb + 14), 180, 360, fill=a.col(SNOW_S))
    a.d.chord((17, yb - 18, 31, yb + 14), 180, 360, fill=a.col((60, 70, 96)))
    a.rect(1, yb, 46, 1, SNOW_D)
@shape('SLED', 'SLED', 'ORNAMENT', 1, 1, 'FURN', up=2, flags=FLAG_SHADOW)
def _(a):
    yb = a.h - 2; rn = (150, 154, 166)
    a.line([(2, yb), (19, yb)], rn); a.line([(19, yb), (22, yb - 3), (21, yb - 6)], rn)
    for x in (5, 15): a.rect(x, yb - 4, 2, 4, rn)
    a.box(2, yb - 8, 19, 5); a.rect(3, yb - 7, 17, 1, L)
    for x in (8, 13): a.rect(x, yb - 7, 1, 3, S)
    a.line([(2, yb - 8), (0, yb - 12)], O)
    a.line([(1, yb - 12), (6, yb - 14), (10, yb - 12)], (220, 70, 70))   # its rope
@shape('AURORA', 'NORTHERN LIGHTS', 'WALLART', 2, 1, 'WALL', size=(48, WALL_H))
def _(a):
    g0, g1, v0, v1 = (110, 230, 170), (190, 255, 220), (150, 120, 220), (210, 190, 255)
    for x in range(48):   # a curtain of light: streaks, every other column, violet over green
        y = 22 + round(6 * math.sin(x * math.pi / 20) + 2 * math.sin(x * math.pi / 7))
        h = 12 + round(5 * math.sin(x * math.pi / 13 + 1))
        if x % 2 == 0:
            a.rect(x, y - h, 1, h // 3, v0)
            a.rect(x, y - h + h // 3, 1, h - h // 3, g0)
        else:
            a.rect(x, y - h // 2, 1, h // 2, g0 if x % 3 else v1)
        a.px(x, y, g1)
@shape('ICE POND', 'ICE POND', 'MAT', 2, 2, 'MAT')
def _(a):
    a.ellipse((2, 6, a.w - 3, a.h - 3), SNOW_D); a.ellipse((3, 7, a.w - 4, a.h - 4), B)
    a.ellipse((6, 10, a.w - 7, a.h - 7), L)
    a.line([(14, 18), (20, 22), (19, 28)], S); a.line([(20, 22), (27, 21)], S); a.line([(30, 30), (34, 34)], S)
    for (x, y) in ((12, 14), (30, 15), (26, 33)): a.rect(x, y, 3, 1, H); a.px(x + 1, y - 1, H)
    for (x, y) in ((4, 12), (40, 10), (42, 30), (6, 34), (24, 42)): a.ellipse((x - 2, y - 2, x + 3, y + 2), SNOW_W)
@shape('WOODPILE', 'WOODPILE', 'ORNAMENT', 1, 1, 'FURN', up=4, flags=FLAG_SHADOW)
def _(a):
    yb = a.h - 2
    for (x, y) in ((2, yb - 6), (9, yb - 6), (16, yb - 6), (5, yb - 12), (12, yb - 12), (9, yb - 18)):
        a.ellipse((x, y, x + 6, y + 6), O); a.ellipse((x + 1, y + 1, x + 5, y + 5), L); a.px(x + 3, y + 3, S)
    a.d.chord((7, yb - 22, 18, yb - 14), 180, 360, fill=a.col(SNOW_W)); a.line([(4, yb - 13), (19, yb - 13)], SNOW_W)
    a.line([(20, yb), (22, yb - 10)], (110, 72, 46)); a.poly([(20, yb - 12), (24, yb - 11), (23, yb - 8)], (160, 164, 176))   # an axe
@shape('COCOA', 'HOT COCOA', 'ORNAMENT', 1, 1, 'SMALL')
def _(a):
    yb = a.h - 3; choc = (120, 74, 50)
    a.box(6, yb - 11, 11, 12); a.rect(7, yb - 10, 2, 10, L)
    a.ellipse((15, yb - 9, 21, yb - 3), None, O); a.ellipse((16, yb - 8, 20, yb - 4), None, B)
    a.rect(7, yb - 11, 9, 2, choc)
    for x in (8, 12): a.rect(x, yb - 13, 3, 2, (250, 248, 240))
    for (x, y) in ((9, yb - 16), (10, yb - 18), (13, yb - 17), (14, yb - 19)): a.px(x, y, SNOW_S)
@shape('SKIS', 'SKIS', 'ORNAMENT', 1, 1, 'FURN', up=20, flags=FLAG_SHADOW)
def _(a):
    yb = a.h - 2; pole = (120, 120, 134)
    for (x, d) in ((7, -1), (13, 1)):
        a.poly([(x, yb), (x + 3, yb), (x + 3 + d, 4), (x + 1 + d, 1), (x + d, 4)], B, O)
        a.line([(x + 1, yb - 2), (x + 1 + d, 6)], L)
        a.rect(x, yb - 16, 4, 3, (60, 60, 70))
    for x0 in (3, 20):
        a.line([(x0, yb), (x0 + (2 if x0 < 10 else -2), 8)], pole); a.ellipse((x0 - 2, yb - 4, x0 + 2, yb - 2), None, pole)
    a.ellipse((2, yb - 2, 22, yb + 1), SNOW_S); a.rect(4, yb - 1, 16, 1, SNOW_W)

# ---------------------------------------------------------------- catalogue
# (shape, colour). The first time a room is set up it gets the STARTER pieces,
# placed (room.cpp's default room); everything else is won (ROOM_REWARD).
CATALOGUE = []
def add(sk, colour):
    e = (SK[sk], CI[colour])
    assert e not in CATALOGUE, ('the same piece twice', sk, colour)
    assert not SHAPES[e[0]]['flags'] & FLAG_HIDDEN
    CATALOGUE.append(e)
    return len(CATALOGUE) - 1

STARTER = [('DESK', 'OAK'), ('CHAIR', 'OAK'), ('POTTED PLANT', 'RED'), ('CUSHION', 'PINK'),
           ('PLAIN RUG', 'BLUE'), ('WINDOW', 'PINK'), ('STRIPE WALL', 'CREAM'), ('PANEL TRIM', 'OAK'),
           ('PLANK FLOOR', 'PINE')]
for sk, c in STARTER: add(sk, c)
REGION_COLOURS = ['RED', 'YELLOW', 'GREEN', 'BLUE', 'BLACK', 'PINK', 'PURPLE', 'ORANGE', 'TEAL']
for c in REGION_COLOURS:   # gym ladders: a cushion (first badge), an armchair (4), a sofa (8), a tent (champion)
    add('STAR CUSHION', c); add('ARMCHAIR', c); add('SOFA', c); add('TENT', c)
add('TROPHY', 'GOLD'); add('TROPHY', 'SILVER')
for c in REGION_COLOURS: add('PENNANT', c)   # rematches
GROUPS = {
    'streak': [('FLOWERS', 'PINK'), ('HEART CUSHION', 'PINK'), ('FLORAL WALL', 'ROSE'), ('FLOOR LAMP', 'YELLOW'),
               ('TALL PLANT', 'WHITE'), ('ROUND WINDOW', 'YELLOW'), ('CLOCK', 'OAK'), ('BED', 'PINK')],
    'tower': [('BALL CUSHION', 'RED'), ('POSTER', 'RED'), ('STRIPE RUG', 'BLACK'), ('TV', 'BLACK'), ('STOOL', 'BLUE'),
              ('BOOKSHELF', 'OAK'), ('STAR RUG', 'PURPLE'), ('COMPUTER', 'WHITE'), ('BRICK WALL', 'RED'), ('CHECKER FLOOR', 'BLACK'),
              ('BADGE CASE', 'WALNUT')],
    'weekly': [('ROUND RUG', 'GREEN'), ('BALLOON', 'RED'), ('BALLOON', 'BLUE'), ('BALLOON', 'YELLOW'), ('DOT WALL', 'MINT'),
               ('CALENDAR', 'RED'), ('BALL RUG', 'RED')],
    'medals': [('STAR POSTER', 'BLUE'), ('PAINTING', 'GOLD'), ('DOUBLE WINDOW', 'BLUE'), ('PLAID WALL', 'SKY'), ('DRESSER', 'WHITE')],
    'dex': [('CACTUS', 'ORANGE'), ('GLOBE', 'OAK'), ('GRASS FLOOR', 'GREEN'), ('TALL PLANT', 'GREEN'), ('BUSH WALL', 'GREEN'),
            ('FISH TANK', 'BLUE'), ('MAP', 'OAK'), ('TREE WALL', 'WALNUT'), ('SAND FLOOR', 'SAND'), ('CAVE WALL', 'STONE'),
            ('STONE FLOOR', 'STONE'), ('BIG RUG', 'RED')],
    'trips': [('SHUTTER WINDOW', 'GREEN'), ('POTTED PLANT', 'BLUE'), ('DESK LAMP', 'GREEN'), ('BEANBAG', 'ORANGE'),
              ('WALL SHELF', 'OAK'), ('TATAMI FLOOR', 'MINT'), ('LOW TABLE', 'WALNUT'), ('BONSAI', 'STONE')],
    'care': [('SMALL TABLE', 'WHITE'), ('ROUND TABLE', 'OAK'), ('PILLOW', 'BLUE'), ('TOY BOX', 'RED'), ('DIAMOND RUG', 'RED'),
             ('WOOD WALL', 'PINE'), ('BEAD TRIM', 'WHITE'), ('WIDE PLANK FLOOR', 'WALNUT'), ('CARPET FLOOR', 'ROSE'),
             ('PLAIN WALL', 'LILAC'), ('TILE TRIM', 'SKY'), ('PLAIN TRIM', 'WALNUT')],
    # added later (append-only, like everything above)
    'metal': [('BOLT METAL POSTER', 'STEEL'), ('FLAME METAL POSTER', 'BLACK'), ('WAVE METAL POSTER', 'NAVY'),
              ('LEAF METAL POSTER', 'SAGE'), ('ROUND METAL SIGN', 'COPPER'), ('WIDE METAL POSTER', 'RED'),
              ('FLAME METAL POSTER', 'MAROON'), ('WAVE METAL POSTER', 'TEAL'), ('ROUND METAL SIGN', 'SILVER'),
              ('WIDE METAL POSTER', 'NAVY')],
    'paint': [('PAINT WALL', 'PEACH'), ('PAINT WALL', 'SAGE'), ('HARLEQUIN WALL', 'LILAC'), ('PAINT WALL', 'NAVY'),
              ('CHEVRON WALL', 'SKY'), ('WAVE WALL', 'TEAL'), ('STAR WALL', 'NAVY'), ('SPONGE WALL', 'PEACH'),
              ('CLOUD WALL', 'SKY'), ('PAINT WALL', 'MINT')],
    'floors': [('CHEVRON FLOOR', 'OAK'), ('PARQUET FLOOR', 'WALNUT'), ('OCTAGON FLOOR', 'WHITE'), ('MARBLE FLOOR', 'WHITE'),
               ('METAL FLOOR', 'STEEL'), ('CHECKER FLOOR', 'RED'), ('CARPET FLOOR', 'NAVY'), ('MARBLE FLOOR', 'BLACK'),
               ('PLANK FLOOR', 'WALNUT'), ('TATAMI FLOOR', 'SAND')],
    'cozy': [('ROCKING CHAIR', 'OAK'), ('FLOOR PAD', 'SAGE'), ('FERN', 'STONE'), ('WREATH', 'RED'), ('POUF', 'PEACH'),
             ('LOG STOOL', 'WALNUT'), ('TULIPS', 'RED'), ('LEAF PAD', 'GREEN'), ('MONSTERA', 'WHITE'), ('WICKER CHAIR', 'SAND'),
             ('SUCCULENTS', 'PINK'), ('MOON PILLOW', 'NAVY'), ('BUNTING', 'PINK'), ('SUNFLOWERS', 'SAND'), ('BENCH', 'GREEN'),
             ('HANGING PLANT', 'CREAM'), ('MIRROR', 'GOLD'), ('TULIPS', 'YELLOW'), ('BAMBOO', 'SAGE'), ('ORANGE TREE', 'OAK'),
             ('LEAF PAD', 'ORANGE'), ('POUF', 'MINT'), ('FLOOR PAD', 'NAVY'), ('ROCKING CHAIR', 'WHITE'), ('WICKER CHAIR', 'WHITE')],
    'fantasy': [('MUSHROOM STOOL', 'RED'), ('BANNER', 'RED'), ('MUSHROOM CUSHION', 'RED'), ('WALL TORCH', 'WALNUT'),
                ('THRONE', 'MAROON'), ('GLOW MUSHROOMS', 'TEAL'), ('CRYSTAL BALL', 'LILAC'), ('RUNE PAD', 'PURPLE'),
                ('SPELL SCROLL', 'WALNUT'), ('TREASURE CHEST', 'OAK'), ('SHIELD', 'BLUE'), ('CAULDRON', 'GREEN'),
                ('CRYSTAL FLOWER', 'PURPLE'), ('POTION SHELF', 'WALNUT'), ('CANDELABRA', 'GOLD'), ('BANNER', 'BLUE'),
                ('MUSHROOM CUSHION', 'BLUE'), ('CRYSTAL FLOWER', 'TEAL')],
    'poke': [('POKEDEX', 'RED'), ('GREAT BALL CUSHION', 'BLUE'), ('HEALING MACHINE', 'RED'), ('STORAGE PC', 'WHITE'),
             ('BALL TABLE', 'RED'), ('BERRY PLANT', 'BLUE'), ('GAME CONSOLE', 'STONE'), ('EGG INCUBATOR', 'CREAM'),
             ('BERRY PLANT', 'PINK'), ('GREAT BALL RUG', 'BLUE'), ('MART SHELF', 'BLUE'), ('BALL CLOCK', 'RED'),
             ('BERRY PLANT', 'RED'), ('APRICORN TREE', 'RED'), ('BICYCLE', 'RED'), ('BALL LAMP', 'RED'),
             ('APRICORN TREE', 'YELLOW'), ('ULTRA BALL CUSHION', 'BLACK'), ('BERRY PLANT', 'YELLOW'), ('ULTRA BALL RUG', 'BLACK'),
             ('REGION MAP', 'OAK'), ('APRICORN TREE', 'BLUE'), ('GYM STATUE', 'STONE'), ('MASTER BALL CUSHION', 'PURPLE'),
             ('MASTER BALL RUG', 'PURPLE'), ('BICYCLE', 'BLUE'), ('GYM STATUE', 'GOLD')],
    # the themed sets (fork): found on Adventure trips, not won (room.cpp roomTripPool)
    'burrow': [('BURROW WALL', 'HONEY'), ('ARCH TRIM', 'WALNUT'), ('FLAGSTONE FLOOR', 'TERRA'), ('ROUND DOOR', 'MOSS'),
               ('HEARTH', 'STONE'), ('PANTRY SHELF', 'OAK'), ('PATCHWORK CHAIR', 'HONEY'), ('TEAPOT', 'ROSE'),
               ('GARDEN WINDOW', 'MOSS'), ('PATCHWORK RUG', 'HONEY'), ('BARREL', 'OAK'), ('MUSHROOM BASKET', 'WALNUT'),
               ('HANGING PANS', 'COPPER')],
    'elven': [('ARCH WALL', 'PEARL'), ('LEAF TRIM', 'SILVER'), ('MOONSTONE FLOOR', 'PEARL'), ('ARCH WINDOW', 'SILVER'),
              ('LEAF LANTERN', 'SILVER'), ('HARP', 'GOLD'), ('MOON TREE', 'PEARL'), ('HIGHBACK CHAIR', 'SAGE'),
              ('FOUNTAIN', 'PEARL'), ('LEAF BANNER', 'SAGE'), ('LEAF RUG', 'SAGE'), ('BOOK STAND', 'WALNUT')],
    'ashen': [('BLOCK WALL', 'BASALT'), ('SPIKE TRIM', 'IRON'), ('LAVA FLOOR', 'BASALT'), ('BRAZIER', 'IRON'),
              ('ANVIL', 'IRON'), ('SPIKED THRONE', 'BASALT'), ('LAVA POOL', 'EMBER'), ('OBSIDIAN SPIRE', 'BASALT'),
              ('WAR BANNER', 'BASALT'), ('CHAINS', 'IRON'), ('WATCHTOWER', 'BASALT'), ('CAGE LANTERN', 'IRON')],
    # the outdoor sets (fork): the sky for a wall, the horizon for a trim, the ground for a floor
    'seaside': [('SEA SKY', 'SKY'), ('SEA TRIM', 'TEAL'), ('BEACH FLOOR', 'SAND'), ('PALM TREE', 'OAK'),
                ('BEACH UMBRELLA', 'RED'), ('DECK CHAIR', 'BLUE'), ('SANDCASTLE', 'SAND'), ('SURFBOARD', 'ORANGE'),
                ('KITE', 'PINK'), ('GULLS', 'WHITE'), ('BEACH TOWEL', 'TEAL'), ('TIDE POOL', 'STONE'),
                ('SHELL SEAT', 'PEACH'), ('LIGHTHOUSE', 'RED'), ('SAND PAIL', 'BLUE')],
    'snowcamp': [('SNOW SKY', 'SILVER'), ('PINE TRIM', 'MOSS'), ('SNOW FLOOR', 'WHITE'), ('SNOWMAN', 'RED'),
                 ('SNOWY PINE', 'MOSS'), ('CAMPFIRE', 'STONE'), ('LOG BENCH', 'WALNUT'), ('IGLOO', 'SKY'),
                 ('SLED', 'OAK'), ('AURORA', 'WHITE'), ('ICE POND', 'SKY'), ('WOODPILE', 'OAK'),
                 ('COCOA', 'RED'), ('SKIS', 'BLUE')],
}
GROUP_IDX = {}
for g, items in GROUPS.items():
    GROUP_IDX[g] = [add(sk, c) for sk, c in items]

# ---- pack pieces (fork): a second version of a piece, drawn by the SD card's
# /room/packart.bin (tools/gen_room_pack.py builds it from furniture packs you
# own; their pictures never go in this repo). Each is a copy of the original's
# shape, so without the card's file it draws as the original (its picture is
# the original's, at the same offset: the art does not grow), and the picker
# only offers it when the file has its picture. Owned whenever its original is
# (FURN_TWIN), never won on its own. (shape key, twin key, twin name, every
# colour of the original or only its first)
TWINS = [
    ('DESK', 'WRITING DESK', 'WRITING DESK', False),
    ('PLAIN RUG', 'COZY RUG', 'COZY RUG', False),
    ('PANEL TRIM', 'WAINSCOT', 'WAINSCOT', False),
    ('PLANK FLOOR', 'COZY PLANKS', 'COZY PLANKS', False),
    ('ARMCHAIR', 'COZY ARMCHAIR', 'COZY ARMCHAIR', True),
    ('SOFA', 'COZY SOFA', 'COZY SOFA', True),
    ('FLORAL WALL', 'ROSE PAPER', 'ROSE PAPER', False),
    ('STRIPE RUG', 'BRAIDED RUG', 'BRAIDED RUG', False),
    ('CHECKER FLOOR', 'COZY CHECKER', 'COZY CHECKER', False),
    ('DOUBLE WINDOW', 'COZY WINDOW', 'COZY WINDOW', False),
    ('STONE FLOOR', 'COZY STONE', 'COZY STONE', False),
    ('DIAMOND RUG', 'PATTERNED RUG', 'PATTERNED RUG', False),
    ('CHEVRON FLOOR', 'HERRINGBONE', 'HERRINGBONE', False),
]
TWIN = []   # (twin entry, original entry): owned when the original is
for ok, tk, tname, every in TWINS:
    orig = SHAPES[SK[ok]]
    SK[tk] = len(SHAPES)
    SHAPES.append(dict(orig, key=tk, name=tname, flags=orig['flags'] | FLAG_PACK))
    origs = [i for i, (si, ci) in enumerate(CATALOGUE) if si == SK[ok]]
    if every:
        for i in origs: TWIN.append((add(tk, COLOURS[CATALOGUE[i][1]][0]), i))
    else:
        t = add(tk, COLOURS[CATALOGUE[origs[0]][1]][0])
        TWIN += [(t, i) for i in origs]
# Taken out of the picker (fork): a room that has one still shows it.
HIDE = [add_e for add_e in (CATALOGUE.index((SK[k], CI[c])) for k, c in
        (('ORANGE TREE', 'OAK'), ('MUSHROOM CUSHION', 'BLUE'), ('PALM TREE', 'OAK')))]

# ---------------------------------------------------------------- later themed sets (fork)
# These come AFTER the twins above, in the shapes and in the catalogue: a save names a piece by
# its catalogue index, and the twins' places were fixed by a build that shipped. A new themed
# set goes here, at the end, never into GROUPS.
# ---------------------------------------------------------------- the WIZARD DEN (fork)
# A cosy wizard's den (2026-12-28): midnight walls, candlelight, a cauldron and a
# crystal ball. This fork's own art, nothing traced or copied from a game, film or book.
WZ_STAR, WZ_STAR_D = (250, 226, 130), (200, 160, 70)
WZ_GLOW, WZ_GLOW_L = (255, 214, 120), (255, 244, 200)
WZ_BREW, WZ_BREW_L = (120, 220, 120), (200, 255, 190)
WZ_VIOLET, WZ_VIOLET_L = (150, 100, 210), (214, 180, 250)
@paper('STARRY WALL', 'STARRY WALL')
def _(a):
    a.rect(0, 0, 24, 24, B)
    for (x, y) in ((3, 4), (15, 2), (9, 13), (20, 17), (5, 21)): a.px(x, y, WZ_STAR)
    for (x, y) in ((14, 9), (2, 14), (19, 6)): a.px(x, y, L)
    a.poly(star(17, 12, 3, 1), WZ_STAR, WZ_STAR_D)   # one big star
    a.d.arc((2, 15, 8, 21), 100, 300, fill=a.c(WZ_STAR)); a.d.arc((3, 15, 9, 21), 120, 280, fill=a.c(WZ_STAR_D))   # a crescent
@trim('RUNE TRIM', 'RUNE TRIM')
def _(a):
    a.rect(0, 0, 24, 1, O); a.rect(0, 1, 24, 18, B); a.rect(0, 1, 24, 2, L)
    for k, x in enumerate((2, 9, 16)):   # little glowing runes
        a.line([(x + 1, 6), (x + 1, 14)], WZ_STAR)
        if k == 0: a.line([(x + 1, 8), (x + 4, 6)], WZ_STAR); a.line([(x + 1, 11), (x + 4, 9)], WZ_STAR)
        elif k == 1: a.line([(x, 7), (x + 3, 13)], WZ_STAR); a.line([(x + 3, 7), (x, 13)], WZ_STAR)
        else: a.line([(x + 1, 6), (x + 4, 10)], WZ_STAR); a.line([(x + 4, 10), (x + 1, 14)], WZ_STAR)
    a.rect(0, 19, 24, 4, O); a.rect(0, 19, 24, 1, S)
@ground('SPELL FLOOR', 'SPELL FLOOR')
def _(a):
    a.rect(0, 0, 48, 48, B)
    for i, y in enumerate(range(0, 48, 8)):
        a.rect(0, y, 48, 1, L); a.rect(0, y + 7, 48, 1, S)
        a.rect((i * 29 + 11) % 48, y + 1, 1, 6, S)
    a.ellipse((6, 6, 41, 41), None, WZ_VIOLET); a.ellipse((11, 11, 36, 36), None, WZ_VIOLET_L)
    a.poly(star(24, 24, 11, 4), None, WZ_VIOLET)
    for (x, y) in ((24, 6), (24, 41), (6, 24), (41, 24)): a.px(x, y, WZ_STAR)
@shape('STAR WINDOW', 'STAR WINDOW', 'WINDOW', 1, 1, 'WALL', size=(24, WALL_H), flags=FLAG_SKY)
def _(a):
    s0, s1 = sky(a)
    a.ellipse((2, 4, 21, 36), O); a.ellipse((3, 5, 20, 35), B)
    a.ellipse((5, 8, 18, 32), s0); a.rect(5, 22, 14, 10, s0); a.rect(5, 27, 14, 5, s1)
    a.rect(11, 8, 2, 24, B); a.rect(5, 19, 14, 2, B)
    a.px(8, 13, (250, 250, 235)); a.px(15, 24, (250, 250, 235)); a.px(9, 25, (250, 250, 235))
    a.rect(1, 36, 22, 3, S); a.rect(1, 36, 22, 1, L)
@shape('WITCH CAULDRON', 'WITCH CAULDRON', 'ORNAMENT', 1, 1, 'FURN', up=8, flags=FLAG_SHADOW)
def _(a):
    yb = a.h - 2
    a.line([(5, yb - 1), (3, yb + 1)], O); a.line([(18, yb - 1), (20, yb + 1)], O)
    a.ellipse((2, yb - 15, 21, yb), O); a.ellipse((3, yb - 14, 20, yb - 1), B)
    a.ellipse((5, yb - 11, 10, yb - 5), L)
    a.ellipse((2, yb - 18, 21, yb - 11), O); a.ellipse((4, yb - 17, 19, yb - 12), WZ_BREW); a.ellipse((7, yb - 16, 13, yb - 14), WZ_BREW_L)
    for (x, y) in ((8, yb - 22), (14, yb - 24), (11, yb - 28)): a.ellipse((x - 2, y - 2, x + 1, y + 1), None, WZ_BREW_L)
    a.rect(6, yb - 1, 12, 1, WZ_GLOW)
@shape('ALCHEMY SHELF', 'ALCHEMY SHELF', 'ORNAMENT', 1, 1, 'FURN', up=14, flags=FLAG_SHADOW)
def _(a):
    yb = a.h - 2; y = yb - 35
    a.box(1, y, 22, 36); a.rect(2, y + 1, 20, 2, L); a.rect(3, y + 3, 18, 31, S)
    for sy in (y + 12, y + 23): a.rect(2, sy, 20, 2, L)
    glass = (214, 236, 236)
    pots = [((210, 70, 90), 3), ((90, 170, 230), 5), ((150, 100, 210), 3), ((120, 220, 120), 5), ((250, 200, 90), 3), ((230, 130, 200), 4)]
    for row, y0 in enumerate((y + 3, y + 14)):
        x = 4
        for (c, h) in (pots[:3] if row == 0 else pots[3:]):
            top = y0 + 8 - h
            a.rect(x + 1, top - 1, 3, 1, O); a.rect(x, top, 5, h, glass); a.rect(x, y0 + 5, 5, 3, c)
            x += 6
    a.rect(4, y + 25, 5, 8, (250, 244, 220)); a.rect(5, y + 27, 3, 1, S); a.rect(5, y + 29, 3, 1, S)   # a scroll
    a.ellipse((12, y + 26, 20, y + 33), (230, 226, 210)); a.rect(14, y + 29, 1, 1, O); a.rect(17, y + 29, 1, 1, O)   # a skull
    a.rect(3, yb - 1, 3, 2, O); a.rect(18, yb - 1, 3, 2, O)
@shape('WINGBACK CHAIR', 'WINGBACK CHAIR', 'CHAIR', 1, 1, 'FURN', up=6, flags=FLAG_SHADOW, seat=(SEAT_SIT, 18, 12))
def _(a):
    yb = a.h - 1
    a.rrect((2, yb - 29, 21, yb - 12), 6, B, O)
    a.rrect((6, yb - 24, 17, yb - 13), 4, L)
    for (x, y) in ((9, yb - 21), (14, yb - 18)): a.px(x, y, WZ_STAR)
    a.box(1, yb - 16, 22, 14); a.rect(3, yb - 15, 18, 3, L); a.rect(3, yb - 10, 18, 1, S)
    a.rrect((0, yb - 19, 5, yb - 4), 2, L, O); a.rrect((18, yb - 19, 23, yb - 4), 2, B, O)
    a.rect(2, yb - 3, 3, 4, O); a.rect(19, yb - 3, 3, 4, O)
@shape('SPELLBOOK STAND', 'SPELLBOOK STAND', 'ORNAMENT', 1, 1, 'FURN', up=12, flags=FLAG_SHADOW)
def _(a):
    yb = a.h - 2; pg = (250, 244, 224)
    a.box(10, yb - 18, 4, 17); a.rect(11, yb - 17, 1, 15, L)
    a.ellipse((5, yb - 3, 18, yb + 1), O); a.ellipse((6, yb - 2, 17, yb), B)
    a.poly([(2, yb - 25), (11, yb - 22), (11, yb - 17), (2, yb - 20)], O); a.poly([(3, yb - 24), (11, yb - 21), (11, yb - 18), (3, yb - 21)], pg)
    a.poly([(21, yb - 25), (12, yb - 22), (12, yb - 17), (21, yb - 20)], O); a.poly([(20, yb - 24), (12, yb - 21), (12, yb - 18), (20, yb - 21)], pg)
    for (x, y) in ((5, yb - 22), (7, yb - 21), (15, yb - 21), (17, yb - 22)): a.px(x, y, WZ_VIOLET)
    for (x, y) in ((9, yb - 29), (13, yb - 31), (11, yb - 26)): a.px(x, y, WZ_GLOW_L)   # sparks above the page
    a.px(11, yb - 28, WZ_GLOW)
@shape('SCRYING ORB', 'SCRYING ORB', 'ORNAMENT', 1, 1, 'SMALL')
def _(a):
    yb = a.h - 3
    a.poly([(6, yb), (17, yb), (15, yb - 4), (8, yb - 4)], O); a.poly([(7, yb - 1), (16, yb - 1), (14, yb - 3), (9, yb - 3)], B)
    a.ellipse((4, yb - 17, 19, yb - 3), O); a.ellipse((5, yb - 16, 18, yb - 4), WZ_VIOLET)
    a.ellipse((7, yb - 13, 13, yb - 8), WZ_VIOLET_L); a.px(8, yb - 14, (255, 255, 255)); a.px(15, yb - 8, WZ_STAR)
    a.px(11, yb - 10, WZ_STAR)
@shape('CANDLES', 'CANDLES', 'ORNAMENT', 1, 1, 'SMALL')
def _(a):
    yb = a.h - 3; wax = (250, 244, 224)
    for (x, h) in ((4, 9), (10, 14), (16, 6)):
        a.rect(x, yb - h, 4, h + 1, O); a.rect(x + 1, yb - h + 1, 2, h, wax)
        a.rect(x + 1, yb - h - 3, 2, 3, WZ_GLOW); a.px(x + 1, yb - h - 4, WZ_GLOW_L); a.px(x + 2, yb - h - 2, WZ_GLOW_L)
        a.rect(x - 1, yb - 1, 6, 2, wax); a.rect(x - 1, yb + 1, 6, 1, O)
@shape('TELESCOPE', 'TELESCOPE', 'ORNAMENT', 1, 1, 'FURN', up=24, flags=FLAG_SHADOW)
def _(a):
    yb = a.h - 2
    for (x0, x1) in ((6, 3), (17, 20), (12, 12)):
        a.line([(x0, yb - 20), (x1, yb)], O); a.line([(x0 + 1, yb - 20), (x1 + 1, yb)], B)
    a.poly([(3, yb - 21), (20, yb - 35), (23, yb - 31), (6, yb - 17)], O)
    a.poly([(5, yb - 21), (19, yb - 33), (21, yb - 31), (7, yb - 19)], B); a.line([(6, yb - 21), (19, yb - 32)], L)
    a.line([(11, yb - 27), (13, yb - 24)], WZ_STAR_D)
    a.ellipse((18, yb - 36, 24, yb - 29), O); a.ellipse((19, yb - 35, 23, yb - 31), WZ_VIOLET_L)
    a.ellipse((9, yb - 22, 14, yb - 17), O); a.ellipse((10, yb - 21, 13, yb - 18), S)
@shape('ASTRAL RUG', 'ASTRAL RUG', 'MAT', 2, 2, 'MAT')
def _(a):
    a.ellipse((2, 5, a.w - 3, a.h - 4), O); a.ellipse((3, 6, a.w - 4, a.h - 5), B)
    a.ellipse((6, 9, a.w - 7, a.h - 8), None, WZ_STAR_D)
    cx, cy = a.w // 2, a.h // 2
    a.poly(star(cx, cy, 15, 6), WZ_STAR, WZ_STAR_D)
    for (x, y) in ((8, 13), (40, 14), (9, 36), (38, 35)): a.px(x, y, WZ_GLOW_L)
@shape('ALCHEMY TABLE', 'ALCHEMY TABLE', 'DESK', 2, 1, 'FURN', up=8, lift=19, flags=FLAG_SHADOW)
def _(a):
    yb = a.h - 1; w = a.w - 2; x = 1; t = yb - 24
    a.box(x, t, w, 10, L); a.rect(x + 1, t + 1, w - 2, 1, H)
    a.box(x, t + 9, w, 6, B)
    for lx in (x, x + w - 4): a.box(lx, t + 14, 4, yb - t - 13, S)
    a.rect(x + 6, t + 10, 3, 3, WZ_VIOLET); a.rect(x + 12, t + 10, 3, 3, WZ_BREW); a.rect(x + 18, t + 10, 3, 3, WZ_STAR)   # bottles in the apron
    a.rect(x + 4, t + 14, w - 8, 1, S)
@shape('STAR MOBILE', 'STAR MOBILE', 'WALLART', 1, 1, 'WALL', size=(24, WALL_H))
def _(a):
    a.rect(1, 6, 22, 2, S); a.px(0, 6, S); a.px(23, 6, S)
    for (x, y, r, c) in ((5, 22, 4, WZ_STAR), (12, 28, 5, WZ_STAR), (19, 20, 3, WZ_VIOLET_L)):
        a.line([(x, 8), (x, y - r)], O); a.poly(star(x, y, r, r // 2 + 1), c, WZ_STAR_D)
    a.px(12, 36, WZ_GLOW_L)
@shape('BOOK STACK', 'BOOK STACK', 'ORNAMENT', 1, 1, 'SMALL')
def _(a):
    yb = a.h - 3
    for (y, w, x, c) in ((yb - 4, 18, 3, B), (yb - 8, 15, 5, L), (yb - 12, 13, 4, S)):
        a.box(x, y, w, 5, c); a.rect(x + 1, y + 2, w - 2, 1, WZ_STAR_D)
    a.px(9, yb - 14, WZ_GLOW_L); a.px(8, yb - 16, WZ_STAR)

# ---------------------------------------------------------------- the NEON ALLEY (fork)
# A rainy neon back-street in a far-future city (2026-12-29): wet asphalt, paper lanterns,
# a noodle counter, glowing signs. This fork's own art, nothing traced or copied from a
# film, game or comic; the glyphs on the signs are made-up strokes, not real writing.
NX_PINK, NX_PINK_L = (255, 70, 170), (255, 170, 220)
NX_CYAN, NX_CYAN_L = (50, 230, 255), (190, 250, 255)
NX_VIO = (140, 90, 255)
NX_AMBER, NX_AMBER_L = (255, 170, 50), (255, 224, 140)
NX_DARK, NX_DARK2 = (22, 20, 40), (40, 36, 70)
NX_RAIN = (110, 130, 200)

def glyph(a, x, y, k, c):
    """a made-up sign glyph in a 6 x 9 box: a few bold strokes"""
    if k == 0:
        a.line([(x, y + 2), (x + 5, y + 2)], c); a.line([(x + 2, y), (x + 2, y + 8)], c); a.line([(x + 5, y + 2), (x + 3, y + 8)], c)
    elif k == 1:
        a.line([(x, y), (x + 5, y)], c); a.line([(x + 5, y), (x + 3, y + 4)], c); a.line([(x, y + 4), (x + 5, y + 8)], c)
    elif k == 2:
        a.line([(x + 1, y), (x + 1, y + 8)], c); a.line([(x + 1, y + 4), (x + 5, y + 1)], c); a.line([(x + 1, y + 5), (x + 5, y + 8)], c)
    elif k == 3:
        a.line([(x, y + 1), (x + 5, y + 1)], c); a.line([(x, y + 7), (x + 5, y + 7)], c); a.line([(x + 2, y + 1), (x + 2, y + 7)], c); a.line([(x + 5, y + 1), (x + 5, y + 7)], c)
    else:
        a.line([(x + 3, y), (x + 3, y + 8)], c); a.line([(x, y + 3), (x + 5, y + 3)], c); a.line([(x + 1, y + 8), (x + 5, y + 6)], c)

@paper('CITY WALL', 'CITY WALL')
def _(a):
    a.rect(0, 0, 24, 24, B)
    for y in (0, 12): a.rect(0, y + 11, 24, 1, S)
    for x in (0, 12): a.rect(x, 0, 1, 24, S)
    for (x, y, c) in ((3, 3, NX_CYAN), (16, 16, NX_AMBER)): a.rect(x, y, 2, 2, c)
    a.px(15, 5, NX_PINK)
@trim('GRID TRIM', 'GRID TRIM')
def _(a):
    a.rect(0, 0, 24, 1, O); a.rect(0, 1, 24, 18, B); a.rect(0, 1, 24, 2, L)
    for x in (0, 8, 16): a.rect(x, 3, 1, 16, S)
    a.rect(0, 14, 24, 1, S)
    a.rect(0, 16, 24, 1, NX_PINK); a.rect(0, 15, 24, 1, NX_PINK_L)
    a.rect(0, 19, 24, 4, O); a.rect(0, 19, 24, 1, S)
@ground('WET STREET', 'WET STREET')
def _(a):
    a.rect(0, 0, 48, 48, B)
    for (x, y) in ((5, 7), (33, 9), (12, 38), (40, 40)): a.rect(x, y, 3, 1, S)
    a.ellipse((20, 20, 42, 33), S); a.ellipse((22, 22, 40, 31), NX_DARK2)       # a puddle with neon in it
    a.rect(25, 25, 5, 1, NX_PINK); a.rect(31, 27, 4, 1, NX_CYAN)
    a.rect(0, 0, 48, 1, S); a.rect(0, 47, 48, 1, S); a.rect(0, 24, 48, 1, S) if False else None
@shape('SKYLINE WINDOW', 'SKYLINE WINDOW', 'WINDOW', 1, 1, 'WALL', size=(24, WALL_H))
def _(a):
    a.rect(1, 6, 22, 33, O); a.rect(2, 7, 20, 31, B)
    a.rect(3, 8, 18, 28, NX_DARK)
    for (x, w, h) in ((3, 4, 18), (8, 5, 24), (14, 4, 14), (18, 3, 20)):   # towers
        a.rect(x, 36 - h, w, h, NX_DARK2)
        for k in range(h // 5):
            a.px(x + 1, 36 - h + 2 + k * 5, NX_CYAN if (x + k) % 2 else NX_AMBER); a.px(x + w - 2, 36 - h + 4 + k * 5, NX_PINK)
    a.rect(3, 8, 18, 1, NX_VIO)
    for (x, y) in ((6, 12), (13, 16), (17, 10), (10, 20)): a.line([(x, y), (x - 1, y + 3)], NX_RAIN)
    a.rect(11, 8, 2, 28, B); a.rect(3, 21, 18, 2, B)
    a.rect(0, 38, 24, 4, S); a.rect(0, 38, 24, 1, L)
@shape('NEON SIGN', 'NEON SIGN', 'WALLART', 1, 1, 'WALL', size=(24, WALL_H))
def _(a):
    a.rect(2, 8, 20, 22, O); a.rect(3, 9, 18, 20, NX_DARK)
    a.rect(2, 8, 20, 1, NX_PINK); a.rect(2, 29, 20, 1, NX_PINK); a.rect(2, 8, 1, 22, NX_PINK); a.rect(21, 8, 1, 22, NX_PINK)
    glyph(a, 5, 11, 0, NX_CYAN_L); glyph(a, 13, 11, 3, NX_CYAN_L)
    glyph(a, 5, 21, 2, NX_PINK_L); glyph(a, 13, 21, 4, NX_PINK_L)
    a.line([(12, 4), (12, 8)], O); a.line([(5, 4), (5, 8)], O); a.line([(18, 4), (18, 8)], O)
@shape('PAPER LANTERN', 'PAPER LANTERN', 'ORNAMENT', 1, 1, 'FURN', up=24, flags=FLAG_SHADOW)
def _(a):
    yb = a.h - 2
    a.rect(11, 6, 2, yb - 9, O); a.rect(11, 6, 1, yb - 9, S)
    a.rect(5, 4, 14, 2, O); a.rect(8, 2, 8, 2, O)
    a.ellipse((3, 7, 20, 29), O); a.ellipse((4, 8, 19, 28), B)
    a.ellipse((6, 10, 17, 26), L); a.rect(11, 9, 1, 18, S); a.rect(5, 18, 14, 1, S)
    a.rect(8, 29, 8, 2, O); a.line([(12, 31), (12, 33)], NX_AMBER)
    a.px(9, 14, NX_AMBER_L); a.px(14, 22, NX_AMBER_L)
    a.ellipse((5, yb - 3, 18, yb + 1), O); a.ellipse((6, yb - 2, 17, yb), S)
@shape('VENDING MACHINE', 'VENDING MACHINE', 'ORNAMENT', 1, 1, 'FURN', up=16, flags=FLAG_SHADOW)
def _(a):
    yb = a.h - 2; y = yb - 37
    a.box(2, y, 20, 38); a.rect(3, y + 1, 18, 2, L)
    a.rect(4, y + 5, 12, 22, NX_DARK); a.rect(4, y + 5, 12, 1, NX_CYAN)
    for r in range(3):
        for c in range(3):
            col = (NX_PINK, NX_CYAN, NX_AMBER, NX_VIO)[(r + c * 2) % 4]
            a.rect(5 + c * 4, y + 8 + r * 6, 3, 4, col); a.rect(5 + c * 4, y + 8 + r * 6, 3, 1, NX_CYAN_L)
    a.rect(17, y + 6, 3, 8, S); a.rect(18, y + 8, 1, 2, NX_PINK); a.rect(18, y + 11, 1, 2, NX_CYAN)
    a.rect(17, y + 17, 3, 8, S); a.rect(18, y + 19, 1, 3, NX_AMBER)
    a.rect(4, y + 30, 16, 5, O); a.rect(5, y + 31, 14, 3, NX_DARK2)
    a.rect(3, yb - 1, 3, 2, O); a.rect(18, yb - 1, 3, 2, O)
@shape('NOODLE STOOL', 'NOODLE STOOL', 'CHAIR', 1, 1, 'FURN', up=6, flags=FLAG_SHADOW, seat=(SEAT_SIT, 17, 12))
def _(a):
    yb = a.h - 1
    a.ellipse((3, yb - 17, 20, yb - 9), O); a.ellipse((4, yb - 16, 19, yb - 10), B); a.ellipse((6, yb - 15, 13, yb - 12), L)
    a.rect(11, yb - 10, 2, 8, O); a.rect(11, yb - 10, 1, 8, S)
    a.line([(11, yb - 3), (5, yb)], O); a.line([(12, yb - 3), (18, yb)], O)
    a.rect(6, yb - 6, 12, 1, S)
@shape('NOODLE COUNTER', 'NOODLE COUNTER', 'DESK', 2, 1, 'FURN', up=8, lift=19, flags=FLAG_SHADOW)
def _(a):
    yb = a.h - 1; w = a.w - 2; x = 1; t = yb - 24
    a.box(x, t, w, 10, L); a.rect(x + 1, t + 1, w - 2, 1, H)
    a.box(x, t + 9, w, 6, B)
    for lx in (x, x + w - 4): a.box(lx, t + 14, 4, yb - t - 13, S)
    a.rect(x + 5, t + 11, w - 10, 2, NX_PINK); a.rect(x + 5, t + 10, w - 10, 1, NX_PINK_L)    # a neon strip under the lip
    a.rect(x + 4, t + 14, w - 8, 1, S)
@shape('NOODLE BOWL', 'NOODLE BOWL', 'ORNAMENT', 1, 1, 'SMALL')
def _(a):
    yb = a.h - 3; wh = (250, 246, 236)
    a.poly([(3, yb - 9), (20, yb - 9), (17, yb), (6, yb)], O); a.poly([(4, yb - 8), (19, yb - 8), (16, yb - 1), (7, yb - 1)], B)
    a.rect(5, yb - 6, 14, 1, NX_PINK)
    a.ellipse((4, yb - 12, 19, yb - 7), O); a.ellipse((5, yb - 11, 18, yb - 8), (240, 190, 90))
    a.line([(7, yb - 10), (16, yb - 9)], (250, 226, 150)); a.px(10, yb - 10, (120, 200, 90)); a.px(14, yb - 10, (210, 70, 70))
    a.line([(15, yb - 17), (19, yb - 10)], wh); a.line([(17, yb - 17), (21, yb - 10)], wh)   # chopsticks
    for (x, y) in ((8, yb - 15), (11, yb - 18)): a.px(x, y, NX_CYAN_L)
@shape('HOLO PROJECTOR', 'HOLO PROJECTOR', 'ORNAMENT', 1, 1, 'SMALL')
def _(a):
    yb = a.h - 3
    a.ellipse((5, yb - 3, 18, yb), O); a.ellipse((6, yb - 2, 17, yb - 1), B); a.rect(8, yb - 3, 8, 1, NX_CYAN)
    a.poly([(8, yb - 4), (15, yb - 4), (19, yb - 18), (4, yb - 18)], None, NX_CYAN)
    a.ellipse((8, yb - 17, 15, yb - 11), NX_CYAN); a.poly([(8, yb - 15), (9, yb - 19), (11, yb - 16)], NX_CYAN)
    a.poly([(15, yb - 15), (14, yb - 19), (12, yb - 16)], NX_CYAN)   # a cat's ears
    a.rect(9, yb - 15, 1, 1, NX_CYAN_L); a.rect(13, yb - 15, 1, 1, NX_CYAN_L)
    for y in range(yb - 17, yb - 4, 3): a.px(6, y, NX_CYAN_L); a.px(17, y, NX_CYAN_L)
@shape('SERVER RACK', 'SERVER RACK', 'ORNAMENT', 1, 1, 'FURN', up=14, flags=FLAG_SHADOW)
def _(a):
    yb = a.h - 2; y = yb - 33
    a.box(3, y, 18, 34); a.rect(4, y + 1, 16, 1, L)
    for k in range(5):
        yy = y + 4 + k * 6
        a.rect(5, yy, 14, 4, NX_DARK); a.rect(5, yy, 14, 1, NX_DARK2)
        for j in range(3): a.px(6 + j * 2, yy + 2, (NX_CYAN, NX_PINK, NX_AMBER, NX_CYAN, NX_VIO)[(k + j) % 5])
        a.rect(14, yy + 2, 4, 1, S)
    a.rect(4, yb - 1, 3, 2, O); a.rect(17, yb - 1, 3, 2, O)
@shape('NEON RUG', 'NEON RUG', 'MAT', 2, 2, 'MAT')
def _(a):
    a.rrect((3, 6, a.w - 4, a.h - 5), 4, B, O)
    a.rrect((6, 9, a.w - 7, a.h - 8), 2, None, NX_PINK)
    a.rrect((9, 12, a.w - 10, a.h - 11), 1, None, NX_CYAN)
    cx, cy = a.w // 2, a.h // 2
    a.poly([(cx, cy - 7), (cx + 9, cy), (cx, cy + 7), (cx - 9, cy)], S, NX_VIO)
    a.rect(cx - 1, cy - 1, 3, 3, NX_AMBER_L)
@shape('AD SCREEN', 'AD SCREEN', 'WALLART', 1, 1, 'WALL', size=(24, WALL_H))
def _(a):
    a.rect(1, 9, 22, 26, O); a.rect(2, 10, 20, 24, S)
    a.rect(3, 11, 18, 22, NX_DARK)
    a.rect(3, 11, 18, 5, NX_PINK); a.rect(3, 16, 18, 1, NX_PINK_L)
    for k in range(3): a.rect(5, 19 + k * 4, 6 + (k * 5) % 7, 2, NX_CYAN)
    a.ellipse((14, 19, 20, 29), NX_VIO); a.px(16, 22, NX_CYAN_L)
    a.rect(10, 35, 4, 3, S)
@shape('SCOUT DRONE', 'SCOUT DRONE', 'ORNAMENT', 1, 1, 'SMALL')
def _(a):
    yb = a.h - 3
    a.rect(3, yb - 9, 5, 1, O); a.rect(16, yb - 9, 5, 1, O); a.rect(5, yb - 10, 1, 1, O); a.rect(18, yb - 10, 1, 1, O)
    a.line([(6, yb - 8), (9, yb - 6)], O); a.line([(18, yb - 8), (15, yb - 6)], O)
    a.ellipse((7, yb - 8, 17, yb - 1), O); a.ellipse((8, yb - 7, 16, yb - 2), B); a.rect(9, yb - 6, 6, 1, L)
    a.ellipse((10, yb - 5, 14, yb - 2), NX_CYAN); a.px(11, yb - 4, NX_CYAN_L)
    a.px(9, yb, NX_PINK); a.px(15, yb, NX_PINK)

LATE_GROUPS = {
    # the wizard's den (fork, 2026-12-28)
    'wizard': [('STARRY WALL', 'NAVY'), ('RUNE TRIM', 'WALNUT'), ('SPELL FLOOR', 'WALNUT'), ('STAR WINDOW', 'WALNUT'),
               ('WITCH CAULDRON', 'IRON'), ('ALCHEMY SHELF', 'WALNUT'), ('WINGBACK CHAIR', 'PURPLE'), ('SPELLBOOK STAND', 'WALNUT'),
               ('SCRYING ORB', 'WALNUT'), ('CANDLES', 'CREAM'), ('TELESCOPE', 'COPPER'), ('ASTRAL RUG', 'NAVY'),
               ('ALCHEMY TABLE', 'WALNUT'), ('STAR MOBILE', 'GOLD'), ('BOOK STACK', 'MAROON')],
    # the neon alley (fork, 2026-12-29)
    'neon': [('CITY WALL', 'BASALT'), ('GRID TRIM', 'IRON'), ('WET STREET', 'BASALT'), ('SKYLINE WINDOW', 'IRON'),
             ('NEON SIGN', 'IRON'), ('PAPER LANTERN', 'RED'), ('VENDING MACHINE', 'STEEL'), ('NOODLE STOOL', 'RED'),
             ('NOODLE COUNTER', 'STEEL'), ('NOODLE BOWL', 'WHITE'), ('HOLO PROJECTOR', 'IRON'), ('SERVER RACK', 'IRON'),
             ('NEON RUG', 'BASALT'), ('AD SCREEN', 'IRON'), ('SCOUT DRONE', 'STEEL')],
}
for g_, items_ in LATE_GROUPS.items():
    GROUP_IDX[g_] = [add(sk, c) for sk, c in items_]

# ---------------------------------------------------------------- composed backdrops (fork, 2026-12-29)
# The themed sets' wallpaper and floor were one small tile repeated on a grid, and it showed:
# a polka-dot room. The renderer tiles any size (room.cpp / tileShape wraps at the picture's own
# width and height), so these are drawn as WHOLE walls and floors, the full width of the room
# (233 px) and the wall's (47) or the floor's (163) height: a design with a middle and a
# rhythm, not a pattern. They are drawn in canvas coordinates and rolled by ROOM_X0, because the
# tile's column 0 sits at canvas x = ROOM_X0. This fork's own art; the layout ideas (courses of
# boards and blocks, a framed centre, a recessed colonnade) are the ordinary ones of the genre.
import random
from PIL import ImageChops

CANVAS_W, WALL_ROWS, FLOOR_ROWS, ROOM_X0_ART = 233, 47, 163, 8
BAYER = [[0, 8, 2, 10], [12, 4, 14, 6], [3, 11, 1, 9], [15, 7, 13, 5]]

class RGBArt:
    """a canvas in true colour with Art's drawing calls; reduce() turns it into an Art: ten fixed
    colours (the shape's limit) plus the entry colour's own ramp, which costs nothing"""
    def __init__(self, w, h):
        self.w, self.h = w, h
        self.im = Image.new('RGB', (w, h), (255, 0, 255))
        self.d = ImageDraw.Draw(self.im)
    def col(self, v): return tuple(v)
    def rect(self, x, y, w, h, v):
        if w > 0 and h > 0: self.d.rectangle((x, y, x + w - 1, y + h - 1), fill=tuple(v))
    def px(self, x, y, v):
        if 0 <= x < self.w and 0 <= y < self.h: self.d.point((x, y), fill=tuple(v))
    def ellipse(self, box, v, outline=None):
        self.d.ellipse(box, fill=None if v is None else tuple(v), outline=None if outline is None else tuple(outline))
    def poly(self, pts, v, outline=None):
        self.d.polygon(pts, fill=None if v is None else tuple(v), outline=None if outline is None else tuple(outline))
    def line(self, pts, v): self.d.line(pts, fill=tuple(v))

def reduce_palette(im, ramp_cols, limit=10, near=26):
    """(palette of fixed colours, ramp slots used) from an RGB image: colours close to one of the
    ramp's five are the ramp's; the rest are merged, least-seen and closest first, down to `limit`"""
    from collections import Counter
    cnt = Counter(im.getdata())
    def d2(p, q): return sum((p[i] - q[i]) ** 2 for i in range(3))
    free = {}
    for c in list(cnt):
        k = min(range(5), key=lambda i: d2(c, ramp_cols[i]))
        if d2(c, ramp_cols[k]) <= near * near: free[c] = k
    groups = {c: [c, n] for c, n in cnt.items() if c not in free}   # colour -> [centroid, count]
    cents = [[tuple(float(v) for v in c), n, [c]] for c, (_, n) in groups.items()]
    while len(cents) > limit:
        best = None
        for i in range(len(cents)):
            for j in range(i + 1, len(cents)):
                (ci, ni, _), (cj, nj, _) = cents[i], cents[j]
                cost = ni * nj / (ni + nj) * d2(ci, cj)
                if best is None or cost < best[0]: best = (cost, i, j)
        _, i, j = best
        (ci, ni, mi), (cj, nj, mj) = cents[i], cents[j]
        n = ni + nj
        cents[i] = [tuple((ci[k] * ni + cj[k] * nj) / n for k in range(3)), n, mi + mj]
        del cents[j]
    return cents, free

def redraw(key, size, fn):
    """replace a shape's picture with a composed one (the piece, its colour and its number stay)"""
    sh = SHAPES[SK[key]]
    c = RGBArt(*size)
    fn(c)
    c.im = ImageChops.offset(c.im, -ROOM_X0_ART, 0)
    ci = next(ci for (si, ci) in CATALOGUE if si == SK[key])
    ramp_cols = ramp(COLOURS[ci][1])
    cents, free = reduce_palette(c.im, ramp_cols)
    a = Art(*size)
    where = {}
    for slot, (cen, n, members) in enumerate(cents):
        rgb = tuple(int(round(v)) for v in cen)
        idx = a.c(rgb)
        for m in members: where[m] = idx
    for m, k in free.items(): where[m] = 1 + k
    px = c.im.load(); out = a.im.load()
    for y in range(size[1]):
        for x in range(size[0]): out[x, y] = where[px[x, y]]
    sh['art'] = a

def gradient(a, y0, y1, cols, x0=0, x1=None):
    """a vertical blend through cols, ordered-dithered (so it stays pixel art)"""
    x1 = a.w if x1 is None else x1
    n = len(cols) - 1
    for y in range(y0, y1):
        t = (y - y0) / max(1, y1 - y0 - 1) * n
        i = min(int(t), n - 1); f = t - i
        for x in range(x0, x1):
            a.px(x, y, cols[i + 1] if BAYER[y % 4][x % 4] / 16.0 < f else cols[i])

def shade(c, k):
    return tuple(max(0, min(255, int(v * k))) for v in c)

def courses(a, y0, y1, hmin, hmax, wmin, wmax, tones, seam, hi, rnd, stagger=True, grain=None, x0=0, x1=None):
    """rows (courses) of boards or blocks of uneven length: each a tone of its own, a seam below and
    at its end, a light edge on top. Returns the rects drawn."""
    x1 = a.w if x1 is None else x1
    rects = []
    y = y0
    while y < y1:
        h = min(rnd.randint(hmin, hmax), y1 - y)
        x = x0 - (rnd.randint(0, wmax) if stagger else 0)
        while x < x1:
            w = rnd.randint(wmin, wmax)
            c = rnd.choice(tones)
            xa, xb = max(x, x0), min(x + w, x1)
            if xb > xa:
                a.rect(xa, y, xb - xa, h, c)
                a.rect(xa, y, xb - xa, 1, hi)
                if h > 3: a.rect(xa, y + h - 1, xb - xa, 1, seam)
                if x >= x0: a.rect(x, y, 1, h, seam)
                if grain:
                    for _ in range(max(1, (xb - xa) // 14)):
                        gx = rnd.randint(xa + 1, max(xa + 1, xb - 5)); gy = rnd.randint(y + 2, max(y + 2, y + h - 3))
                        a.rect(gx, gy, rnd.randint(2, 4), 1, grain)
                rects.append((xa, y, xb - xa, h))
            x += w
        y += h
    return rects

def cells(w, h, sp, seed, jit=0.75):
    """a cracked-paving map: ids[y][x] of the nearest of a jittered grid of seeds"""
    r = random.Random(seed)
    seeds = {}
    for j in range(-1, h // sp + 2):
        for i in range(-1, w // sp + 2):
            seeds[(i, j)] = (i * sp + sp * (0.5 + (r.random() - 0.5) * jit), j * sp + sp * (0.5 + (r.random() - 0.5) * jit))
    ids = [[None] * w for _ in range(h)]
    for y in range(h):
        for x in range(w):
            gi, gj = x // sp, y // sp
            best, bd = None, 1e9
            for dj in (-1, 0, 1):
                for di in (-1, 0, 1):
                    k = (gi + di, gj + dj)
                    sx, sy = seeds[k]
                    d = (sx - x) ** 2 + (sy - y) ** 2
                    if d < bd: best, bd = k, d
            ids[y][x] = best
    return ids

def paving(a, y0, ids, tones, grout, hi, rnd, lo=None):
    """fill a cells() map: a tone a cell, grout between, a light edge on the top and left of each"""
    tone = {}
    h, w = len(ids), len(ids[0])
    for y in range(h):
        for x in range(w):
            k = ids[y][x]
            if k not in tone: tone[k] = rnd.choice(tones)
            e = x + 1 < w and ids[y][x + 1] != k
            s = y + 1 < h and ids[y + 1][x] != k
            if e or s: c = grout
            elif (x > 0 and ids[y][x - 1] != k) or (y > 0 and ids[y - 1][x] != k): c = hi
            else: c = tone[k]
            a.px(x, y0 + y, c)

def sparkle(a, n, y0, y1, cols, rnd, x0=0, x1=None):
    x1 = a.w if x1 is None else x1
    for _ in range(n):
        a.px(rnd.randint(x0, x1 - 1), rnd.randint(y0, y1 - 1), rnd.choice(cols))

def ring(a, cx, cy, rx, ry, col, width=1):
    a.d.ellipse((cx - rx, cy - ry, cx + rx, cy + ry), outline=a.col(col), width=width)

def ring_pts(cx, cy, rx, ry, n, off=0.0):
    return [(cx + rx * math.cos(off + 2 * math.pi * k / n), cy + ry * math.sin(off + 2 * math.pi * k / n)) for k in range(n)]

# ---- the wizard's den
def wz_wall(a):
    r = random.Random(11)
    gradient(a, 0, 47, [(18, 20, 50), (32, 32, 76), (48, 44, 98)])
    gold, pale, dim = (250, 226, 130), (214, 208, 255), (126, 128, 200)
    for _ in range(40):
        x, y = r.randint(0, 232), r.randint(2, 40)
        a.px(x, y, r.choice((gold, pale, dim, dim)))
    for (x, y) in ((24, 16), (95, 8), (204, 34), (150, 30)):    # a few bigger ones
        a.px(x, y, gold); a.px(x - 1, y, dim); a.px(x + 1, y, dim); a.px(x, y - 1, dim); a.px(x, y + 1, dim)
    for pts in (((30, 30), (44, 22), (58, 27), (70, 14), (84, 20)), ((150, 12), (164, 20), (172, 10), (188, 18), (198, 11))):   # two constellations
        for p, q in zip(pts, pts[1:]): a.line([p, q], dim)
        for p in pts:
            a.px(p[0], p[1], gold); a.px(p[0] + 1, p[1], pale)
    cx, cy = 118, 22   # the moon, over the middle of the room
    for y in range(cy - 10, cy + 11):
        for x in range(cx - 10, cx + 11):
            if (x - cx) ** 2 + (y - cy) ** 2 <= 100 and (x - cx - 5) ** 2 + (y - cy + 2) ** 2 > 74:
                a.px(x, y, (255, 240, 176) if (x + y) % 5 else (232, 214, 150))
    a.rect(0, 43, 233, 4, (70, 46, 42)); a.rect(0, 43, 233, 1, (118, 82, 62)); a.rect(0, 46, 233, 1, (40, 26, 28))   # a dado rail

def wz_floor(a):
    """old oak boards: wide, worn, no design"""
    r = random.Random(23)
    tones = [(150, 112, 70), (140, 104, 64), (158, 120, 76), (132, 98, 60), (146, 108, 68)]
    seam, hi, grain, dark = (56, 38, 28), (176, 140, 92), (112, 80, 50), (96, 68, 44)
    rects = courses(a, 0, 163, 13, 13, 70, 130, tones, seam, hi, r, grain=grain)
    for (x, y, w, h) in rects:
        for _ in range(w // 9 if w > 12 else 0):                 # long grain lines
            gx = r.randint(x + 2, max(x + 2, x + w - 8)); gy = r.randint(y + 2, y + h - 3)
            a.rect(gx, gy, r.randint(5, 16), 1, grain if r.random() < 0.7 else (166, 128, 82))
        if r.random() < 0.35:                                    # a knot
            kx, ky = r.randint(x + 8, max(x + 9, x + w - 12)), y + r.randint(4, max(4, h - 5))
            a.ellipse((kx - 3, ky - 2, kx + 3, ky + 2), dark); a.ellipse((kx - 1, ky - 1, kx + 1, ky + 1), seam)
            a.line([(kx - 6, ky), (kx - 3, ky)], grain); a.line([(kx + 3, ky), (kx + 6, ky)], grain)
        for nx_ in (x + 3, x + w - 4):                           # nail heads at the ends
            if nx_ > 3 and r.random() < 0.8: a.px(nx_, y + 3, seam); a.px(nx_, y + h - 4, seam)
    for _ in range(14):                                          # old stains and scuffs
        sx, sy = r.randint(0, 220), r.randint(0, 155)
        a.ellipse((sx, sy, sx + r.randint(8, 22), sy + r.randint(3, 6)), (122, 90, 56))
    for _ in range(9):                                           # hairline cracks along the grain
        cx, cy = r.randint(5, 215), r.randint(0, 158)
        a.line([(cx, cy), (cx + r.randint(8, 22), cy + r.randint(-1, 1))], seam)
    for y in range(40, 130):                                     # the middle of the room is worn paler
        for x in range(60, 180):
            if r.random() < max(0.0, 0.07 - abs(y - 85) / 900.0 - abs(x - 120) / 900.0): a.px(x, y, (170, 132, 86))

# ---- the neon alley
def nx_wall(a):
    """riveted dark teal plating, conduits and wall screens"""
    r = random.Random(31)
    plate, plate2, seam, grime = (30, 46, 46), (36, 54, 54), (12, 20, 22), (22, 34, 36)
    teal, teal_d, pink, amber = (60, 230, 170), (24, 110, 92), (255, 60, 150), (255, 150, 50)
    gradient(a, 0, 47, [(24, 38, 40), plate, plate2])
    for x in (-10, 52, 118, 176): a.rect(x, 0, 1, 47, seam); a.rect(x + 1, 0, 1, 47, (46, 70, 70))   # panel joints
    a.rect(0, 22, 233, 1, seam); a.rect(0, 23, 233, 1, (46, 70, 70))
    for x in (-10, 52, 118, 176):
        for y in (3, 19, 26, 40): a.px(x + 4, y, (74, 100, 100)); a.px(x - 3, y, (74, 100, 100))
    for _ in range(120): a.px(r.randint(0, 232), r.randint(0, 42), grime if r.random() < 0.7 else (70, 42, 34))   # grime and rust
    for _ in range(9):
        x, y = r.randint(0, 232), r.choice((0, 23)); n = r.randint(6, 18)
        for k in range(n): a.px(x, y + k, grime)
    def screen(x, y, w, h, c, lines):
        a.rect(x - 1, y - 1, w + 2, h + 2, seam); a.rect(x, y, w, h, (10, 22, 24))
        for k in range(lines):
            lw = r.randint(w // 3, w - 4); a.rect(x + 2, y + 2 + k * 3, lw, 1, c if k % 3 else shade(c, 0.55))
        a.rect(x, y, w, 1, shade(c, 0.6)); a.rect(x + w - 4, y + h - 4, 2, 2, pink if c == teal else teal)
    screen(14, 8, 30, 20, teal, 5); screen(78, 12, 24, 16, (80, 190, 255), 4)
    screen(138, 6, 34, 22, teal, 6); screen(196, 12, 26, 15, pink, 4)
    pipe, pipe_l = (58, 82, 82), (110, 140, 140)
    a.rect(0, 31, 233, 3, pipe); a.rect(0, 31, 233, 1, pipe_l); a.rect(0, 33, 233, 1, seam)       # a conduit
    for x in (24, 68, 124, 188): a.rect(x, 30, 3, 5, seam); a.px(x + 1, 30, pipe_l)
    a.rect(0, 34, 233, 1, teal_d)
    for x in (56, 160): a.rect(x, 0, 4, 31, pipe); a.rect(x, 0, 1, 31, pipe_l); a.rect(x + 3, 0, 1, 31, seam)   # drops
    for x in (104, 210): a.rect(x, 36, 14, 5, seam); [a.rect(x + 1 + k * 3, 37, 2, 3, (22, 34, 36)) for k in range(4)]   # vents
    a.rect(84, 36, 14, 4, (60, 20, 40)); a.rect(85, 37, 12, 2, pink)                               # a pink strip sign
    a.rect(38, 37, 3, 3, amber)
    a.rect(0, 43, 233, 4, (16, 26, 28)); a.rect(0, 43, 233, 1, (52, 78, 78))

def nx_floor(a):
    """dark deck plates with glowing circuit traces"""
    r = random.Random(37)
    tones = [(28, 40, 42), (32, 46, 48), (25, 36, 38), (30, 43, 44)]
    seam, hi = (10, 18, 20), (52, 76, 76)
    courses(a, 0, 163, 40, 41, 58, 58, tones, seam, hi, r, stagger=False)
    for y in range(0, 163, 41):                                  # bolts at every plate corner
        for x in range(2, 233, 58):
            for (dx, dy) in ((0, 3), (3, 3), (0, 36), (3, 36)): a.px(x + dx, y + dy, (70, 96, 96))
    teal, teal_d, glow = (60, 230, 170), (22, 120, 96), (190, 255, 230)
    dirs = [(1, 0), (1, 1), (0, 1), (-1, 1), (-1, 0), (-1, -1), (0, -1), (1, -1)]
    nodes = []
    for _ in range(9):                                           # traces: a few, not a web: straight runs, 45-degree turns, ending in pads
        x, y, d = r.randint(4, 228), r.randint(4, 158), r.choice((0, 2, 4, 6))
        for _ in range(r.randint(3, 5)):
            n = r.randint(10, 26); dx, dy = dirs[d]
            for k in range(n):
                if 1 <= x < 232 and 1 <= y < 161:
                    a.px(x, y + 1, teal_d); a.px(x, y, teal if (x + y) % 11 else teal_d)   # a few dim breaks
                x += dx; y += dy
            d = (d + r.choice((-1, 1))) % 8
        nodes.append((x, y))
    for (x, y) in nodes:
        a.rect(x - 1, y - 1, 3, 3, teal); a.px(x, y, glow)
    cx, cy = 116, 82                                             # a hatch in the middle
    a.rect(cx - 30, cy - 17, 60, 34, seam); a.rect(cx - 28, cy - 15, 56, 30, (36, 52, 54))
    a.rect(cx - 28, cy - 15, 56, 1, hi); a.rect(cx - 26, cy - 12, 52, 24, (30, 44, 46))
    a.rect(cx - 8, cy - 3, 16, 6, seam); a.rect(cx - 7, cy - 2, 14, 4, (56, 80, 80))
    a.rect(cx - 22, cy + 9, 44, 1, (255, 60, 150))
    for (vx, vy) in ((24, 132), (190, 24)):                      # deck vents
        a.rect(vx, vy, 30, 14, seam)
        for k in range(6): a.rect(vx + 2 + k * 5, vy + 2, 3, 10, (20, 32, 34)); a.px(vx + 3 + k * 5, vy + 3, (46, 70, 70))

# ---- the elven valley
def ev_wall(a):
    pearl, shade_, dim, silv = (228, 232, 240), (200, 208, 226), (172, 182, 208), (150, 158, 186)
    leaf, leaf_d, glow = (150, 196, 150), (96, 140, 104), (255, 244, 190)
    gradient(a, 0, 47, [(212, 218, 232), pearl])
    for k in range(5):
        px0 = 4 + k * 56                                   # a pier every 56 px, an arch between
        a.rect(px0, 0, 8, 43, shade_); a.rect(px0, 0, 1, 43, dim); a.rect(px0 + 7, 0, 1, 43, dim); a.rect(px0 + 2, 0, 1, 43, (246, 248, 252))
        a.rect(px0 - 1, 40, 10, 3, dim); a.rect(px0 - 1, 40, 10, 1, (246, 248, 252))
        a.rect(px0 - 1, 0, 10, 3, dim)
        x0, x1 = px0 + 9, px0 + 55
        if x1 - x0 > 8:
            a.poly(lancet(x0, x1, 4, 43), dim); a.poly(lancet(x0 + 1, x1 - 1, 5, 43), (190, 198, 220))
            a.poly(lancet(x0 + 3, x1 - 3, 8, 43), (206, 214, 232))
        for y in range(4, 40, 9):                           # a vine climbing each pier
            a.px(px0 - 1 + (y // 9) % 2 * 9, y, leaf_d); a.px(px0 + (y // 9) % 2 * 7, y + 1, leaf); a.px(px0 + 3, y + 3, leaf_d)
    for (x, y) in ((40, 20), (97, 12), (150, 24), (205, 16)): a.px(x, y, glow); a.px(x + 1, y, (250, 226, 150))
    a.rect(0, 43, 233, 4, silv); a.rect(0, 43, 233, 1, (246, 248, 252)); a.rect(0, 46, 233, 1, dim)

def ev_floor(a):
    r = random.Random(43)
    pearl = [(226, 230, 240), (218, 224, 236), (232, 236, 244), (222, 226, 238)]
    seam, hi = (166, 174, 200), (246, 248, 252)
    courses(a, 0, 163, 27, 27, 54, 54, pearl, seam, hi, r, stagger=False, x0=0)
    cx, cy = 116, 80
    silv, silv_d, glow = (190, 196, 214), (136, 146, 176), (250, 236, 180)
    ring(a, cx, cy, 86, 54, silv_d, 2); ring(a, cx, cy, 82, 51, silv, 1)
    ring(a, cx, cy, 66, 41, silv_d, 1); ring(a, cx, cy, 44, 27, silv, 1)
    for (px, py) in ring_pts(cx, cy, 74, 46, 16, 0.2):       # little leaves between the rings
        a.poly([(px, py - 3), (px + 3, py), (px, py + 3), (px - 3, py)], (150, 196, 150), (96, 140, 104))
    spokes = ring_pts(cx, cy, 44, 27, 8, math.pi / 8)
    for k in range(8): a.line([(round(spokes[k][0]), round(spokes[k][1])), (round(spokes[(k + 3) % 8][0]), round(spokes[(k + 3) % 8][1]))], silv_d)
    a.poly([(cx, cy - 9), (cx + 14, cy), (cx, cy + 9), (cx - 14, cy)], silv, silv_d)
    a.px(cx, cy, glow)

# ---- the ashen fortress
def as_wall(a):
    r = random.Random(53)
    tones = [(62, 56, 72), (70, 64, 82), (56, 50, 64), (66, 58, 70)]
    mortar, hi = (26, 22, 32), (96, 88, 108)
    courses(a, 0, 43, 10, 12, 22, 44, tones, mortar, hi, r, grain=(48, 42, 58))
    glow, glow_d = (240, 110, 50), (150, 50, 30)
    for _ in range(9):                                       # lava seeping through the mortar
        x, y = r.randint(2, 228), r.choice((10, 21, 32)) + r.randint(-1, 1)
        for k in range(r.randint(5, 13)): a.px(x + k, y, glow if k % 3 else (250, 180, 70)); a.px(x + k, y + 1, glow_d)
    a.rect(0, 43, 233, 4, (30, 26, 38)); a.rect(0, 43, 233, 1, (98, 90, 112))
    for _ in range(40):                                      # soot dimming the top
        a.px(r.randint(0, 232), r.randint(0, 12), (22, 18, 28))

def as_floor(a):
    r = random.Random(59)
    ids = cells(233, 163, 34, 61, 0.9)
    tones = [(50, 46, 62), (58, 52, 70), (44, 40, 56), (54, 48, 64)]
    paving(a, 0, ids, tones, (18, 14, 24), (84, 76, 98), r)
    glow, glow_d, hot = (240, 110, 50), (150, 50, 30), (255, 214, 120)
    x, y = 6, 30                                              # one deep crack of lava across the room
    path = []
    while x < 228:
        path.append((x, y)); x += r.randint(5, 10); y = max(8, min(150, y + r.randint(-7, 11)))
    for p, q in zip(path, path[1:]):
        a.line([(p[0], p[1] + 1), (q[0], q[1] + 1)], glow_d); a.line([p, q], glow)
        a.line([(p[0], p[1] - 1), (q[0], q[1] - 1)], hot if r.random() < 0.3 else glow)
    for p in path[2::3]:                                      # and a branch off it
        bx, by = p
        for _ in range(5):
            nx_, ny_ = bx + r.randint(2, 5), by + r.randint(2, 6); a.line([(bx, by), (nx_, ny_)], glow); bx, by = nx_, ny_
    sparkle(a, 18, 0, 163, [(250, 150, 60), (255, 214, 120)], r)

# ---- the burrow
def bw_wall(a):
    r = random.Random(67)
    plaster, plaster_d, plaster_l = (226, 188, 128), (206, 164, 108), (240, 208, 150)
    a.rect(0, 0, 233, 47, plaster)
    for _ in range(150):                                      # trowel marks
        x, y = r.randint(0, 229), r.randint(0, 44)
        a.rect(x, y, r.randint(2, 5), 1, plaster_d if r.random() < 0.5 else plaster_l)
    tim, tim_d, tim_l = (110, 72, 46), (72, 46, 32), (150, 102, 66)
    for x in (30, 118, 202):                                  # posts, uneven, with a curved brace
        a.rect(x, 0, 7, 43, tim); a.rect(x, 0, 1, 43, tim_l); a.rect(x + 6, 0, 1, 43, tim_d)
        for k in range(10): a.rect(x + 7 + k, 12 + k // 2 - 0, 1, 3, tim) ; a.rect(x - 1 - k, 12 + k // 2, 1, 3, tim)
    a.rect(0, 0, 233, 5, tim); a.rect(0, 0, 233, 1, tim_l); a.rect(0, 4, 233, 1, tim_d)   # a beam
    a.rect(0, 43, 233, 4, tim_d); a.rect(0, 43, 233, 1, tim_l)
    for (x, y) in ((70, 6), (160, 6)):                          # herbs hung from the beam
        a.line([(x, y), (x, y + 8)], tim_d); a.ellipse((x - 3, y + 8, x + 3, y + 16), (90, 140, 70)); a.px(x, y + 12, (60, 100, 50))

def bw_floor(a):
    r = random.Random(71)
    ids = cells(233, 163, 23, 73, 0.9)
    tones = [(196, 112, 78), (176, 98, 70), (206, 126, 88), (166, 92, 66), (188, 130, 94), (150, 84, 62)]
    paving(a, 0, ids, tones, (78, 44, 38), (228, 164, 122), r)
    sparkle(a, 70, 0, 163, [(146, 80, 58), (216, 142, 102)], r)
    for _ in range(26):                                       # moss creeping in along the grout
        x, y = r.randint(2, 230), r.randint(2, 160)
        if a.im.getpixel((x, y)) == (78, 44, 38):
            a.px(x, y, (96, 140, 70)); a.px(x + 1, y, (72, 112, 56)); a.px(x, y - 1, (120, 168, 84))

# ---- the seaside
def sea_wall(a):
    r = random.Random(79)
    gradient(a, 0, 38, [(110, 190, 240), (160, 214, 246), (206, 236, 250)])
    white, white_s = (252, 252, 255), (206, 224, 244)
    for (cx, cy, w) in ((40, 20, 22), (120, 10, 28), (196, 24, 20), (84, 30, 14)):   # clouds: flat-bottomed puffs
        for k, dx in enumerate(range(-w // 2, w // 2, 5)):
            rr = 4 + (k * 7) % 3
            a.ellipse((cx + dx - rr, cy - rr, cx + dx + rr, cy + 1), white)
        a.rect(cx - w // 2, cy, w, 2, white_s)
    sea0, sea1 = (70, 150, 214), (110, 180, 228)
    gradient(a, 38, 47, [sea0, sea1])
    a.rect(0, 38, 233, 1, (214, 238, 252))
    a.poly([(150, 38), (170, 38), (164, 33), (156, 33)], (96, 140, 150))   # a far island
    a.poly([(60, 36), (60, 28), (68, 36)], white); a.rect(59, 36, 10, 1, (160, 100, 70))   # a sail
    sparkle(a, 36, 39, 47, [(220, 242, 255), (180, 220, 246)], r)

def sea_floor(a):
    r = random.Random(83)
    sand, sand_d, sand_l, wet = (238, 216, 164), (224, 198, 142), (248, 232, 186), (210, 184, 132)
    a.rect(0, 0, 233, 163, sand)
    for y in range(0, 15):                                    # wet sand where the sea reaches, a foam line
        for x in range(233):
            edge = 12 + round(2 * math.sin(x / 11.0) + 1.5 * math.sin(x / 4.3))
            if y < edge: a.px(x, y, wet)
            elif y == edge: a.px(x, y, (252, 252, 255))
    for k in range(9):                                        # long dune ripples, none the same
        y0 = 24 + k * 16 + r.randint(-3, 3); ph = r.random() * 6; amp = r.uniform(1.0, 2.4); fr = r.uniform(18, 34)
        x0, x1 = r.randint(0, 40), r.randint(150, 233)
        for x in range(x0, x1):
            y = y0 + round(amp * math.sin(x / fr * 6.283 + ph))
            a.px(x, y, sand_d); a.px(x, y + 1, sand_l)
    sparkle(a, 70, 16, 163, [sand_d, (206, 182, 132), sand_l], r)
    for (x, y) in ((40, 60), (176, 52), (150, 128), (66, 134), (205, 98), (96, 96)):   # shells and starfish, scattered
        if (x + y) % 2: a.ellipse((x - 3, y - 2, x + 3, y + 2), (252, 240, 232), (214, 160, 150)); a.px(x, y, (214, 160, 150))
        else: a.poly(star(x, y, 4, 2), (236, 110, 80), (170, 70, 50))
    for k in range(7):                                        # footprints wandering across
        x, y = 30 + k * 26, 120 - k * 8 + (3 if k % 2 else 0)
        a.ellipse((x - 2, y - 3, x + 2, y + 2), sand_d); a.px(x, y - 1, wet)

# ---- the snow camp
def sn_wall(a):
    r = random.Random(89)
    gradient(a, 0, 47, [(150, 190, 236), (192, 220, 246), (226, 238, 250)])
    for x in range(233):                                       # a green and violet aurora, a ribbon across
        yy = 12 + round(6 * math.sin(x / 26.0) + 3 * math.sin(x / 9.0))
        for k in range(8):
            c = (110, 226, 170) if k < 4 else ((150, 170, 240) if k < 7 else (190, 150, 240))
            if (x + k) % 3 or k < 3: a.px(x, yy + k, c)
    ridge, ridge_d = (206, 220, 240), (170, 190, 222)
    for x in range(233):                                       # far mountains
        h = 18 + round(10 * math.sin(x / 31.0) + 6 * math.sin(x / 13.0 + 1))
        a.rect(x, 47 - h, 1, h, ridge)
        if (x // 3) % 2: a.rect(x, 47 - h + 5, 1, 3, ridge_d)
        a.px(x, 47 - h, (250, 252, 255))
    sparkle(a, 26, 0, 24, [(250, 252, 255), (214, 226, 250)], r)
    a.rect(0, 43, 233, 4, (232, 240, 250)); a.rect(0, 43, 233, 1, (250, 252, 255))

def sn_floor(a):
    r = random.Random(97)
    snow, snow_d, snow_l, blue = (240, 246, 252), (218, 230, 246), (252, 254, 255), (196, 214, 238)
    a.rect(0, 0, 233, 163, snow)
    for k in range(11):                                        # wind-carved drifts: short, uneven, a shadow under a bright crest
        y0 = 10 + k * 14 + r.randint(-5, 5); amp = r.uniform(2, 6); fr = r.uniform(18, 52); ph = r.random() * 6
        xa = r.randint(0, 120); xb = min(233, xa + r.randint(60, 130))
        for x in range(xa, xb):
            fade = min(1.0, (x - xa) / 14.0, (xb - x) / 14.0)
            y = y0 + round(fade * amp * math.sin(x / fr * 6.283 + ph) + (1 - fade) * 0)
            a.px(x, y, snow_l); a.px(x, y + 1, snow_d)
            if fade > 0.4: a.px(x, y + 2, snow_d if x % 2 else blue)
    for (cx, cy, rx, ry) in ((54, 70, 24, 8), (176, 40, 20, 6), (150, 126, 26, 8)):   # patches of ice
        a.ellipse((cx - rx, cy - ry, cx + rx, cy + ry), (176, 214, 240)); a.ellipse((cx - rx + 2, cy - ry + 1, cx + rx - 2, cy + ry - 1), (204, 230, 248))
        a.line([(cx - rx // 2, cy + 1), (cx - 2, cy - ry + 3)], (250, 254, 255)); a.line([(cx + 2, cy + ry - 3), (cx + rx // 2, cy)], (250, 254, 255))
    for k in range(9):                                         # a trail of boot prints
        x, y = 20 + k * 22, 108 + round(8 * math.sin(k / 1.5))
        a.ellipse((x - 3, y - 2, x + 3, y + 3), blue); a.ellipse((x + 6, y + 4, x + 12, y + 9), blue)
    for (x, y) in ((100, 22), (208, 92), (28, 138)):          # half-buried rocks
        a.ellipse((x - 6, y - 4, x + 6, y + 4), (110, 114, 134)); a.ellipse((x - 5, y - 4, x + 5, y), (150, 156, 176)); a.rect(x - 7, y + 2, 14, 2, snow_d)
    sparkle(a, 60, 0, 163, [snow_l, (200, 224, 248), (255, 255, 255)], r)

redraw('STARRY WALL', (233, 47), wz_wall); redraw('SPELL FLOOR', (233, 163), wz_floor)
redraw('CITY WALL', (233, 47), nx_wall); redraw('WET STREET', (233, 163), nx_floor)
redraw('ARCH WALL', (233, 47), ev_wall); redraw('MOONSTONE FLOOR', (233, 163), ev_floor)
redraw('BLOCK WALL', (233, 47), as_wall); redraw('LAVA FLOOR', (233, 163), as_floor)
redraw('BURROW WALL', (233, 47), bw_wall); redraw('FLAGSTONE FLOOR', (233, 163), bw_floor)
redraw('SEA SKY', (233, 47), sea_wall); redraw('BEACH FLOOR', (233, 163), sea_floor)
redraw('SNOW SKY', (233, 47), sn_wall); redraw('SNOW FLOOR', (233, 163), sn_floor)

# ---------------------------------------------------------------- emit
def rgb565(c):
    r, g, b = c
    return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)

def ident(s):
    return ''.join(ch if ch.isalnum() else '_' for ch in s.upper())

def pack(a):
    """4 bits a pixel, two to a byte, high nibble first, row by row (odd widths padded)"""
    out = bytearray()
    px = a.im.load()
    for y in range(a.h):
        row = [px[x, y] for x in range(a.w)]
        if len(row) % 2: row.append(0)
        for i in range(0, len(row), 2):
            out.append((row[i] << 4) | row[i + 1])
    return out

def entry_name(si, ci):
    return '%s %s' % (COLOURS[ci][0], SHAPES[si]['name'])

# ---------------------------------------------------------------- decor packs (fork)
# The art is split by THEME, one file on the card each, so a person can leave a
# theme off the card and get none of its furniture. Core is always there: the
# starter room and everything the milestones pay. Append-only: a pack's number
# is its place here, kept forever (room.cpp, the web installer's paks.json).
DECOR = [('CORE', 'furniture.bin'), ('SEASIDE', 'decor-seaside.bin'), ('BURROW', 'decor-burrow.bin'),
         ('ASHEN', 'decor-ashen.bin'), ('ELVEN', 'decor-elven.bin'), ('SNOWCAMP', 'decor-snowcamp.bin'),
         ('WIZARD', 'decor-wizard.bin'), ('NEON', 'decor-neon.bin')]
DECOR_GROUP = {1: 'seaside', 2: 'burrow', 3: 'ashen', 4: 'elven', 5: 'snowcamp', 6: 'wizard', 7: 'neon'}

def decor_split():
    """(each entry's pack, each shape's pack). A piece belongs to the pack of the
    theme it is in, or to Core. A shape's picture sits in the pack its pieces
    are in; one shared with another pack (or with Core) sits in Core, so a pack
    never needs another pack's picture, only Core's."""
    entry = [0] * len(CATALOGUE)
    for d, g in DECOR_GROUP.items():
        for e in GROUP_IDX[g]:
            assert entry[e] == 0, ('a piece in two themes', entry_name(*CATALOGUE[e]))
            entry[e] = d
    for t, o in TWIN:
        entry[t] = entry[o]
    used = {}
    for e, (si, ci) in enumerate(CATALOGUE):
        used.setdefault(si, set()).add(entry[e])
    shape = []
    for si in range(len(SHAPES)):
        u = used.get(si, {0})
        shape.append(next(iter(u)) if len(u) == 1 else 0)
    # a twin draws its original's picture, wherever that sits
    for ok, tk, _, _ in TWINS:
        shape[SK[tk]] = shape[SK[ok]]
    for e, (si, ci) in enumerate(CATALOGUE):
        assert shape[si] in (0, entry[e]), ('a pack needs another pack\'s picture', entry_name(si, ci))
    return entry, shape

# ---------------------------------------------------------------- the web installer's theme packs (fork)
# One TPAK per theme (web/decor-<name>.pak, a single file: room/<file>), so the
# installer offers it, and removes it, like a region. paks.json's "decor" lists
# them; the board knows a pack as 100 + its number (sdmon.h PACK_DECOR_BASE).
WEB_DECOR = {}

def web_pak(d, name, fname, blob, pieces):
    entry = ('room/' + fname).encode()
    pak = b'TPAK' + struct.pack('<H', 1) + bytes([len(entry)]) + entry + struct.pack('<I', len(blob)) + blob
    path = os.path.join(os.path.dirname(OUT_WEB), 'decor-%s.pak' % name.lower())
    open(path, 'wb').write(pak)
    WEB_DECOR[name.lower()] = {'index': 100 + d, 'file': os.path.basename(path), 'bytes': len(pak),
                               'crc32': '%08x' % (zlib.crc32(pak) & 0xFFFFFFFF), 'files': 1, 'pieces': pieces}

def write_decor_index():
    import json
    path = os.path.join(os.path.dirname(OUT_WEB), 'paks.json')
    cat = json.load(open(path)) if os.path.exists(path) else {'schema': 1, 'regions': {}}
    cat['decor'] = WEB_DECOR
    open(path, 'w').write(json.dumps(cat, indent=2) + '\n')

def main():
    entry_decor, shape_decor = decor_split()
    arts = [bytearray() for _ in DECOR]
    offs = []
    at = {}   # a twin shares its original's picture
    for si, sh in enumerate(SHAPES):
        k = (shape_decor[si], id(sh['art']))
        if k in at:
            offs.append(at[k]); continue
        at[k] = len(arts[shape_decor[si]])
        offs.append(at[k])
        arts[shape_decor[si]] += pack(sh['art'])
    art = arts[0]   # Core, as FURN_ART_* have always meant
    L = []
    L += ['// GENERATED by tools/gen_room_art.py -- edit that, not this.',
          '// The room\'s furniture: this fork\'s own pixel art (nothing traced or',
          '// copied), its colours and the catalogue. See the script.',
          '#pragma once', '#include <stdint.h>', '',
          'enum FurnCat : uint8_t {', '  ' + ', '.join('FC_' + c for c in CATS) + ', FC_COUNT', '};',
          'enum FurnLayer : uint8_t {', '  ' + ', '.join('FL_' + c for c in LAYERS) + ', FL_COUNT', '};',
          '#define FURN_SHADOW %d   // a contact shadow on the floor' % FLAG_SHADOW,
          '#define FURN_SKY %d      // fixed colours 6 and 7 are the sky: night swaps them' % FLAG_SKY,
          '#define FURN_BADGES %d   // the badge case: its slots show the badges won' % FLAG_BADGES,
          '#define FURN_HIDDEN %d   // drawn, never in the catalogue' % FLAG_HIDDEN,
          '#define FURN_PACK %d     // a pack piece: offered only with the card\'s picture for it' % FLAG_PACK,
          '#define FURN_TILE %d' % T, '#define FURN_WALL_H %d' % WALL_H, '#define FURN_TRIM_H %d' % TRIM_H,
          '#define FURN_BADGE_X %d' % BADGE_SLOT[0], '#define FURN_BADGE_Y %d' % BADGE_SLOT[1],
          '#define FURN_BADGE_DX %d' % BADGE_SLOT[2], '#define FURN_BADGE_DY %d' % BADGE_SLOT[3],
          '#define FURN_SKY_NIGHT0 0x%04X' % rgb565(SKY_NIGHT[0]), '#define FURN_SKY_NIGHT1 0x%04X' % rgb565(SKY_NIGHT[1]), '',
          '// a colour\'s ramp: outline, shade, base, light, shine (palette indices 1..5)',
          'struct FurnColour { const char *name; uint16_t ramp[5]; };',
          'inline const FurnColour FURN_COLOUR[] = {']
    for n, base in COLOURS:
        L.append('  { "%s", { %s } },' % (n, ', '.join('0x%04X' % rgb565(c) for c in ramp(base))))
    L += ['};', '#define FURN_COLOURS %d' % len(COLOURS), '',
          '// aw x ah art pixels at FURN_ART[art]; w x h tiles of footprint, whose bottom is',
          '// the box\'s bottom. lift: a surface\'s height (things on it stand that far up).',
          '// fixed: palette indices 6..15.',
          '// seat: FURN_SEAT_SIT / _SLEEP, a creature\'s feet at (sx, sy) in the box (sx2: a',
          '// second place, 0 if none). Not saved: shapes may gain seats freely.',
          'struct FurnShape { const char *name; uint8_t cat, w, h, layer, lift, flags, aw, ah; uint32_t art; uint16_t fixed[10];',
          '                   uint8_t seat, sx, sy, sx2, decor; };   // decor: the pack its picture is in (FURN_DECOR)',
          '#define FURN_SEAT_SIT %d' % SEAT_SIT, '#define FURN_SEAT_SLEEP %d' % SEAT_SLEEP,
          'inline const FurnShape FURN_SHAPE[] = {']
    for si, (sh, off) in enumerate(zip(SHAPES, offs)):
        a = sh['art']
        fx = [rgb565(c) for c in a.fixed] + [0] * (10 - len(a.fixed))
        st = sh['seat'] or (0, 0, 0)
        L.append('  { "%s", FC_%s, %d, %d, FL_%s, %d, %d, %d, %d, %d, { %s }, %d, %d, %d, %d, %d },' % (
            sh['name'], sh['cat'], sh['w'], sh['h'], sh['layer'], sh['lift'], sh['flags'], a.w, a.h, off,
            ', '.join('0x%04X' % v for v in fx), st[0], st[2], st[1], st[3] if len(st) > 3 else 0, shape_decor[si]))
    L += ['};', '#define FURN_SHAPES %d' % len(SHAPES)]
    # fork: a wall piece's picture, its first and last rows in its box (the
    # room hangs the short ones on the trim, and keeps two in a column apart);
    # 255 255 for the rest
    span = []
    for sh in SHAPES:
        bb = sh['art'].im.getbbox() if sh['layer'] == 'WALL' else None
        span.append('{ %d, %d }' % ((bb[1], bb[3] - 1) if bb else (255, 255)))
    L += ['struct FurnSpan { uint8_t top, bottom; };',
          'inline const FurnSpan FURN_WALL_SPAN[FURN_SHAPES] = {']
    L += ['  ' + ', '.join(span[i:i + 8]) + ',' for i in range(0, len(span), 8)]
    L += ['};', 'enum : uint8_t {']
    for sh in SHAPES:
        L.append('  FS_%s = %d,' % (ident(sh['key']), SK[sh['key']]))
    L += ['};', '', 'struct FurnEntry { uint8_t shape, colour; };', 'inline const FurnEntry FURN_ENTRY[] = {']
    for si, ci in CATALOGUE:
        L.append('  { %d, %d },   // %s' % (si, ci, entry_name(si, ci)))
    L += ['};', '#define FURN_COUNT %d' % len(CATALOGUE), 'enum : uint16_t {']
    seen = set()
    for i, (si, ci) in enumerate(CATALOGUE):
        n = ident(COLOURS[ci][0] + ' ' + SHAPES[si]['key'])
        assert n not in seen
        seen.add(n)
        L.append('  FURN_%s = %d,' % (n, i))
    L += ['};', '']
    for g, idx in GROUP_IDX.items():
        L.append('inline const uint16_t FURN_GROUP_%s[] = { %s };' % (g.upper(), ', '.join(str(i) for i in idx)))
    L += ['', '// a pack piece and its original (one row each original): owned when that is',
          'struct FurnTwin { uint16_t twin, orig; };', 'inline const FurnTwin FURN_TWIN[] = {']
    L += ['  { %d, %d },   // %s <- %s' % (t, o, entry_name(*CATALOGUE[t]), entry_name(*CATALOGUE[o])) for t, o in TWIN]
    L += ['};', '#define FURN_TWINS %d' % len(TWIN), '',
          '// out of the picker (a room that has one still shows it)',
          'inline const uint16_t FURN_HIDE[] = { %s };' % ', '.join(str(i) for i in HIDE),
          '#define FURN_HIDES %d' % len(HIDE)]
    crcs = [zlib.crc32(bytes(a)) & 0xFFFFFFFF for a in arts]
    crc = crcs[0]
    L += ['', '// The decor packs: one picture file each on the card (/room/<file>), the pack a',
          '// piece belongs to is FURN_ENTRY_DECOR. Pack 0 is Core, always wanted; the rest are',
          '// themes a person may leave off the card (roomart.h). Append-only.',
          'struct FurnDecor { const char *name; const char *file; uint32_t bytes, crc; };',
          'inline const FurnDecor FURN_DECOR[] = {']
    L += ['  { "%s", "%s", %dUL, 0x%08XUL },' % (n, f, len(a), c) for (n, f), a, c in zip(DECOR, arts, crcs)]
    L += ['};', '#define FURN_DECORS %d' % len(DECOR),
          'inline const uint8_t FURN_ENTRY_DECOR[FURN_COUNT] = {']
    L += ['  ' + ', '.join(str(d) for d in entry_decor[i:i + 32]) + ',' for i in range(0, len(entry_decor), 32)]
    L += ['};']
    L += ['', '// The art: 4 bits a pixel, two to a byte, high nibble first, row by row (rows',
          '// padded to even), FURN_ART_BYTES of it. NOT in the firmware: it is the SD card\'s',
          '// /room/furniture.bin (a 16-byte header, then the art), read into PSRAM at boot',
          '// (roomart.h). The card\'s copy must be this one, byte for byte: FURN_ART_CRC.',
          '#define FURN_ART_BYTES %dUL' % len(art), '#define FURN_ART_CRC 0x%08XUL' % crc]
    open(OUT_H, 'w').write('\n'.join(L) + '\n')
    for d, ((name, fname), a, c) in enumerate(zip(DECOR, arts, crcs)):
        blob = ART_MAGIC + struct.pack('<HHII', ART_VERSION, d, len(a), c) + bytes(a)
        outs = (OUT_BIN, OUT_WEB) if d == 0 else (os.path.join(os.path.dirname(OUT_BIN), fname),)   # the web gets a theme as a .pak (web_pak)
        for path in outs:
            os.makedirs(os.path.dirname(path), exist_ok=True)
            open(path, 'wb').write(blob)
        print('%-9s %-20s %7d bytes (crc %08x), %d pieces' % (name, fname, len(blob), c, entry_decor.count(d)))
        if d:
            web_pak(d, name, fname, blob, entry_decor.count(d))
    write_decor_index()
    print('room_art.h: %d shapes, %d colours, %d catalogue entries, %d bytes of art'
          % (len(SHAPES), len(COLOURS), len(CATALOGUE), len(art)))
    preview()

# ---------------------------------------------------------------- preview
def palette(sh, ci):
    fixed = list(sh['art'].fixed)
    return [None] + ramp(COLOURS[ci][1]) + fixed + [None] * (10 - len(fixed))

def paint(img, sh, ci, x, y, s=1):
    pal = palette(sh, ci)
    a = sh['art']; px = a.im.load(); out = img.load()
    for yy in range(a.h):
        for xx in range(a.w):
            v = px[xx, yy]
            if not v: continue
            for dy in range(s):
                for dx in range(s):
                    X, Y = x + xx * s + dx, y + yy * s + dy
                    if 0 <= X < img.width and 0 <= Y < img.height:
                        out[X, Y] = pal[v]

def preview():
    os.makedirs(PREVIEW, exist_ok=True)
    CELL, cols = 120, 8
    rows = (len(CATALOGUE) + cols - 1) // cols
    im = Image.new('RGB', (cols * CELL, rows * CELL), (244, 238, 228))
    d = ImageDraw.Draw(im)
    for n, (si, ci) in enumerate(CATALOGUE):
        sh = SHAPES[si]; a = sh['art']
        cx, cy = (n % cols) * CELL, (n // cols) * CELL
        if sh['layer'] in ('PAPER', 'TRIM', 'GROUND'):
            for yy in range(0, 96 - a.h * 2 + 1, a.h * 2):
                for xx in range(0, 96 - a.w * 2 + 1, a.w * 2):
                    paint(im, sh, ci, cx + 12 + xx, cy + 4 + yy, 2)
        else:
            s = 2 if max(a.w, a.h) <= 48 else 1
            paint(im, sh, ci, cx + (CELL - a.w * s) // 2, cy + 4 + (96 - a.h * s), s)
        d.text((cx + 4, cy + CELL - 14), ('%d %s' % (n, entry_name(si, ci)))[:24], fill=(40, 30, 50))
    p = os.path.join(PREVIEW, 'catalogue.png')
    im.save(p)
    print('preview:', p)

if __name__ == '__main__':
    main()
