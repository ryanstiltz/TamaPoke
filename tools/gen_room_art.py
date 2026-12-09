#!/usr/bin/env python3
"""The room's furniture: its pixel art, colours and catalogue -> room_art.h.

    python3 tools/gen_room_art.py [PREVIEW_DIR]     # Pillow only for the preview

This fork's own art, in the spirit of the GBA-era bedroom and secret-base
decorations: nothing here is traced or copied from a game. Every piece is a
SHAPE (drawn below as a character map, in 16 px tiles) plus a COLOUR, so one
shape gives many catalogue entries. Mats, wallpaper and floors are patterns
drawn in code (drawFurn in the sketch), so they have no map here.

THE CATALOGUE IS APPEND-ONLY. A save stores how many of each entry you own
and where each placed one stands, by its index in CATALOGUE, so an entry may
never move or go away: add new ones at the END. The same holds for SHAPES and
COLOURS (a shape's or colour's index is baked into the entries).

PREVIEW_DIR (default ../renders/room-art, outside the repo) receives a sheet
of every catalogue entry, for review.
"""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
OUT_H = os.path.join(ROOT, 'room_art.h')
PREVIEW = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, '..', 'renders', 'room-art'))

# ---------------------------------------------------------------- palette
# Index 0 is transparent. b / s / l (base, shade, light) come from the entry's
# COLOUR; everything else is fixed.
FIXED = {
    '.': None,
    'k': (0x2b, 0x22, 0x2c),   # outline
    'b': 'base', 's': 'shade', 'l': 'light',
    'w': (0xff, 0xff, 0xff),
    'g': (0xb4, 0xb8, 0xc4),   # metal
    'G': (0x6c, 0x70, 0x80),
    'e': (0xc0, 0x86, 0x4c),   # wood
    'E': (0x86, 0x56, 0x2c),
    'n': (0x5c, 0xb8, 0x58),   # leaf
    'N': (0x2e, 0x7c, 0x3c),
    'y': (0xf4, 0xc8, 0x3c),   # gold
    'r': (0xe0, 0x48, 0x3c),
    'c': (0x8c, 0xdc, 0xf0),   # screen / glass
    'C': (0x4a, 0x96, 0xc0),
}
KEYS = list(FIXED.keys())
assert len(KEYS) <= 16, 'four bits a pixel'
IDX = {k: i for i, k in enumerate(KEYS)}

# The colours: (name, base, shade, light). Append-only.
COLOURS = [
    ('RED',    (0xe4, 0x50, 0x48), (0xa8, 0x2c, 0x2c), (0xff, 0x9c, 0x8c)),
    ('BLUE',   (0x48, 0x84, 0xe0), (0x2c, 0x50, 0xa0), (0x9c, 0xc8, 0xff)),
    ('GREEN',  (0x54, 0xb8, 0x5c), (0x2c, 0x7c, 0x3c), (0xa8, 0xe8, 0xa0)),
    ('YELLOW', (0xf0, 0xcc, 0x40), (0xb8, 0x8c, 0x1c), (0xff, 0xf0, 0x9c)),
    ('PINK',   (0xf0, 0x8c, 0xb8), (0xb8, 0x50, 0x84), (0xff, 0xc8, 0xe0)),
    ('PURPLE', (0x9c, 0x68, 0xd8), (0x60, 0x3c, 0x98), (0xcc, 0xac, 0xf4)),
    ('ORANGE', (0xf4, 0x94, 0x3c), (0xb4, 0x5c, 0x1c), (0xff, 0xcc, 0x8c)),
    ('BROWN',  (0xb4, 0x7c, 0x48), (0x7c, 0x4c, 0x28), (0xdc, 0xb0, 0x7c)),
    ('WHITE',  (0xec, 0xec, 0xf0), (0xb0, 0xb0, 0xbc), (0xff, 0xff, 0xff)),
    ('BLACK',  (0x4c, 0x4c, 0x5c), (0x28, 0x28, 0x34), (0x80, 0x80, 0x94)),
    ('TEAL',   (0x3c, 0xbc, 0xb0), (0x1c, 0x7c, 0x78), (0x98, 0xe8, 0xdc)),
    ('GOLD',   (0xf4, 0xc8, 0x3c), (0xb0, 0x84, 0x14), (0xff, 0xf0, 0xa0)),
    ('SILVER', (0xc0, 0xc4, 0xd0), (0x84, 0x88, 0x98), (0xf0, 0xf2, 0xf8)),
]
CI = {c[0]: i for i, c in enumerate(COLOURS)}

# ---------------------------------------------------------------- shapes
# Categories and where a piece goes (mirrored by FurnCat / FurnLayer in room.h).
CATS = ['DESK', 'CHAIR', 'PLANT', 'ORNAMENT', 'MAT', 'POSTER', 'DOLL', 'CUSHION', 'WALL', 'FLOOR']
LAYERS = ['MAT', 'FURN', 'SMALL', 'WALL', 'PAPER', 'GROUND']   # PAPER / GROUND: the wallpaper / floor

# Each shape: name, category, tiles wide, tiles high, layer, flags, map (or a
# pattern number for the code-drawn ones). Flag 'surface': small things can
# stand on it (a desk). Maps are 16 px a tile; '.' is see-through.
SHAPES = []
def shape(name, cat, w, h, layer, art, surface=False):
    if isinstance(art, str):
        rows = [r for r in art.strip('\n').split('\n')]
        rows = [r.strip() for r in rows]
        assert len(rows) == 16 * h, (name, len(rows))
        for r in rows:
            assert len(r) == 16 * w, (name, len(r), r)
            for ch in r:
                assert ch in IDX, (name, ch)
    SHAPES.append(dict(name=name, cat=cat, w=w, h=h, layer=layer, art=art, surface=surface))
    return len(SHAPES) - 1

S = {}
S['SMALL DESK'] = shape('DESK', 'DESK', 1, 1, 'FURN', '''
................
................
.kkkkkkkkkkkkkk.
.kllllllllllllk.
.kbbbbbbbbbbbbk.
.kbbbbbbbbbbbbk.
.kbbbbbbbbbbbbk.
.kssssssssssssk.
.kkkkkkkkkkkkkk.
.kskk......kksk.
.ksk........ksk.
.ksk........ksk.
.ksk........ksk.
.ksk........ksk.
.kkk........kkk.
................
''', surface=True)

S['LONG DESK'] = shape('LONG DESK', 'DESK', 2, 1, 'FURN', '''
................................
................................
.kkkkkkkkkkkkkkkkkkkkkkkkkkkkkk.
.kllllllllllllllllllllllllllllk.
.kbbbbbbbbbbbbbbbbbbbbbbbbbbbbk.
.kbbbbbbbbbbbbbbbbbbbbbbbbbbbbk.
.kbbbbbbbbbbbbbbbbbbbbbbbbbbbbk.
.kssssssssssssssssssssssssssssk.
.kkkkkkkkkkkkkkkkkkkkkkkkkkkkkk.
.kskkkbbbbbbbbbbbbbbbbbbbbkkksk.
.ksk.kbbbbbbbbbbbbbbbbbbbbk.ksk.
.ksk.kssssssssssssssssssssk.ksk.
.ksk.kkkkkkkkkkkkkkkkkkkkkk.ksk.
.ksk........................ksk.
.kkk........................kkk.
................................
''', surface=True)

S['BIG DESK'] = shape('BIG DESK', 'DESK', 2, 2, 'FURN', '''
................................
................................
.kkkkkkkkkkkkkkkkkkkkkkkkkkkkkk.
.kllllllllllllllllllllllllllllk.
.klbbbbbbbbbbbbbbbbbbbbbbbbbblk.
.klbbbbbbbbbbbbbbbbbbbbbbbbbblk.
.klbbbbbbbbbbbbbbbbbbbbbbbbbblk.
.klbbbbbbbbbbbbbbbbbbbbbbbbbblk.
.klbbbbbbbbbbbbbbbbbbbbbbbbbblk.
.klbbbbbbbbbbbbbbbbbbbbbbbbbblk.
.klbbbbbbbbbbbbbbbbbbbbbbbbbblk.
.klbbbbbbbbbbbbbbbbbbbbbbbbbblk.
.klbbbbbbbbbbbbbbbbbbbbbbbbbblk.
.klbbbbbbbbbbbbbbbbbbbbbbbbbblk.
.klbbbbbbbbbbbbbbbbbbbbbbbbbblk.
.kllllllllllllllllllllllllllllk.
.kssssssssssssssssssssssssssssk.
.kkkkkkkkkkkkkkkkkkkkkkkkkkkkkk.
.ksbbbbbbbbbbbbbbbbbbbbbbbbbbsk.
.ksbkkkkkkkkkbbbbbbkkkkkkkkkbsk.
.ksbkllllllkkbbbbbbkkllllllkbsk.
.ksbkbbbbbbkkbbbbbbkkbbbbbbkbsk.
.ksbkbbbyybkkbbbbbbkkbyybbbkbsk.
.ksbkbbbbbbkkbbbbbbkkbbbbbbkbsk.
.ksbkssssssbkbbbbbbkbssssssbbsk.
.ksbkkkkkkkkkbbbbbbkkkkkkkkkbsk.
.ksssssssssssssssssssssssssssssk
.kkkkkkkkkkkkkkkkkkkkkkkkkkkkkk.
.ksk........................ksk.
.ksk........................ksk.
.kkk........................kkk.
................................
'''.replace('.ksssssssssssssssssssssssssssssk\n', '.kssssssssssssssssssssssssssssk.\n'), surface=True)

S['CHAIR'] = shape('CHAIR', 'CHAIR', 1, 1, 'FURN', '''
................
....kkkkkkkk....
....kllllllk....
....kbbbbbbk....
....kbbbbbbk....
....kbbbbbbk....
....kssssssk....
...kkkkkkkkkk...
...kllllllllk...
...kbbbbbbbbk...
...kssssssssk...
...kkkkkkkkkk...
...ks......sk...
...ks......sk...
...kk......kk...
................
''')

S['ARMCHAIR'] = shape('ARMCHAIR', 'CHAIR', 1, 1, 'FURN', '''
................
...kkkkkkkkkk...
..kllllllllllk..
..kbbbbbbbbbbk..
.kkbbbbbbbbbbkk.
.klkllllllllklk.
.kbkbbbbbbbbkbk.
.kbkbbbbbbbbkbk.
.kbkssssssssksk.
.kbkkkkkkkkkkbk.
.ksbbbbbbbbbbsk.
.kssssssssssssk.
.kkkkkkkkkkkkkk.
..kE........Ek..
..kk........kk..
................
''')

S['STOOL'] = shape('STOOL', 'CHAIR', 1, 1, 'FURN', '''
................
................
................
................
....kkkkkkkk....
...kllllllllk...
...kbbbbbbbbk...
...kbbbbbbbbk...
...kssssssssk...
....kkkkkkkk....
.....kEeeEk.....
.....kEkkEk.....
.....kE..Ek.....
.....kE..Ek.....
.....kk..kk.....
................
''')

S['POTTED PLANT'] = shape('POTTED PLANT', 'PLANT', 1, 1, 'FURN', '''
......kkkk......
....kknnnnkk....
...knnNnnnnnk...
..knnnnNnnNnnk..
..knNnnnnnnnnk..
.knnnnNnnNnnnnk.
.knNnnnnnnnnNnk.
..knnNnnnnNnnk..
...kkkNNNNkkk...
....kllllllk....
....kbbbbbbk....
....kbbbbbbk....
.....kbbbbk.....
.....kssssk.....
.....kkkkkk.....
................
''')

S['FLOWERS'] = shape('FLOWERS', 'PLANT', 1, 1, 'FURN', '''
................
...kk.....kk....
..kblk...kblk...
..kbbk...kbbk...
...kk..kk.kk....
...n..kblk..n...
...n..kbbk..n...
...nn..kk..nn...
....nn.nn.nn....
....kkkkkkkk....
....keeeeeek....
....kEeeeeEk....
.....kEeeEk.....
.....kEEEEk.....
.....kkkkkk.....
................
''')

S['BIG PLANT'] = shape('BIG PLANT', 'PLANT', 1, 2, 'FURN', '''
.......kk.......
......knnk......
.....knNnnk.....
....knnnnNnk....
...knNnnnnnnk...
...knnnnNnnnk...
..knnNnnnnnNnk..
..knnnnnNnnnnk..
.knNnnnnnnnNnnk.
.knnnnNnnnnnnnk.
..knnnnnnNnnnk..
.knnNnnnnnnnNnk.
.knnnnnNnnnnnnk.
..kNnnnnnnnnNk..
...kkNnnnnNkk...
.....kkNNkk.....
.......kE.......
.......kE.......
.......kE.......
.......kE.......
.......kE.......
....kkkkkkkk....
...kllllllllk...
...kbbbbbbbbk...
...kbbbbbbbbk...
....kbbbbbbk....
....kbbbbbbk....
....kbbbbbbk....
....kssssssk....
.....kssssk.....
.....kkkkkk.....
................
''')

S['CACTUS'] = shape('CACTUS', 'PLANT', 1, 1, 'FURN', '''
.......kk.......
......knnk......
..kk..knNk......
.knnk.knnk.kk...
.knNk.knNkknnk..
.knnkkknnkknNk..
..knnnnnNnnnk...
...kkknnnkkk....
......knNk......
......knnk......
....kkkkkkkk....
....kllllllk....
....kbbbbbbk....
.....kbbbbk.....
.....kssssk.....
.....kkkkkk.....
''')

S['TV'] = shape('TV', 'ORNAMENT', 1, 1, 'SMALL', '''
................
...k......k.....
....k....k......
.....k..k.......
..kkkkkkkkkkkk..
..kllllllllllk..
..kbkkkkkkkkbk..
..kbkcccccCkbk..
..kbkcwcccCkbk..
..kbkccccCCkbk..
..kbkcccCCCkbk..
..kbkkkkkkkkbk..
..kbbbbbbbbrbk..
..kssssssssssk..
..kkkkkkkkkkkk..
................
''')

S['BALLOON'] = shape('BALLOON', 'ORNAMENT', 1, 1, 'FURN', '''
.....kkkkkk.....
....kbbbbbbk....
...kblwbbbbbk...
...kblbbbbbbk...
...kbbbbbbbbk...
...kbbbbbbbsk...
....kbbbbbsk....
.....kbbbsk.....
......kssk......
.......kk.......
.......k........
........k.......
.......k........
......kGk.......
.....kGGGk......
.....kkkkk......
''')

S['BRICK'] = shape('BRICK', 'ORNAMENT', 1, 1, 'SMALL', '''
................
................
................
.kkkkkkkkkkkkkk.
.klllllllllllsk.
.klbbbbbbbbbbsk.
.klbbkkkbbbbbsk.
.klbbbbbbbkkbsk.
.klbbbbbbbbbbsk.
.klbkkbbbbbbbsk.
.klbbbbbbkkkbsk.
.klbbbbbbbbbbsk.
.kssssssssssssk.
.kkkkkkkkkkkkkk.
................
................
''')

S['TENT'] = shape('TENT', 'ORNAMENT', 2, 2, 'FURN', '''
................................
................................
................................
................................
................................
................................
................................
................................
................................
...............kk...............
..............kllk..............
.............kllbbk.............
............kllbbbbk............
...........kllbbbbbbk...........
..........kllbbbbbbbbk..........
.........kllbbbbbbbbbbk.........
........kllbbbbbbbbbbbbk........
.......kllbbbbbbbbbbbbbbk.......
......kllbbbbbbbkkbbbbbbbk......
.....kllbbbbbbbkkkkbbbbbbbk.....
....kllbbbbbbbkkkkkkbbbbbbsk....
...kllbbbbbbbkkkkkkkkbbbbbssk...
..kllbbbbbbbkkkkkkkkkkbbbbsssk..
.kllbbbbbbbkkkkkkkkkkkkbbbssssk.
.kllbbbbbbbkkkkkkkkkkkkbbbssssk.
.kllbbbbbbbkkkkkkkkkkkkbbbssssk.
.kllbbbbbbbkkkkkkkkkkkkbbbssssk.
.kllbbbbbbbkkkkkkkkkkkkbbbssssk.
.kllbbbbbbbkkkkkkkkkkkkbbbssssk.
.kllbbbbbbbkkkkkkkkkkkkbbbssssk.
.kkkkkkkkkkkkkkkkkkkkkkkkkkkkkk.
................................
''')

S['FENCE'] = shape('FENCE', 'ORNAMENT', 1, 1, 'FURN', '''
................
................
................
..kk...kk...kk..
.klbk.klbk.klbk.
.kbbk.kbbk.kbbk.
kkkkkkkkkkkkkkkk
klllllllllllllll
ksssssssssssssss
kkkkkkkkkkkkkkkk
.kbbk.kbbk.kbbk.
.kbbk.kbbk.kbbk.
.ksbk.ksbk.ksbk.
.kkkk.kkkk.kkkk.
................
................
''')

S['TROPHY'] = shape('TROPHY', 'ORNAMENT', 1, 1, 'SMALL', '''
................
....kkkkkkkk....
..kkkllllllkkk..
.kbkkbbbbbbkkbk.
.kbk.kbbbbsk.bk.
..kbkkbbbbskkbk.
...kkkbbbbskkk..
......kbbsk.....
.......kbk......
.......kbk......
......kbbsk.....
....kkkkkkkk....
....kEeeeeEk....
....kEEEEEEk....
....kkkkkkkk....
................
''')

S['LAMP'] = shape('LAMP', 'ORNAMENT', 1, 1, 'SMALL', '''
.....kkkkkk.....
....kllllllk....
....kbbbbbbk....
...kbbbbbbbbk...
...kbbbbbbbbk...
..kssssssssssk..
..kkkkkkkkkkkk..
.......kgk......
.......kgk......
.......kgk......
.......kgk......
.......kGk......
......kgggk.....
....kkgGGGgkk...
....kkkkkkkkk...
................
''')

S['BOOKSHELF'] = shape('BOOKSHELF', 'ORNAMENT', 2, 1, 'FURN', '''
.kkkkkkkkkkkkkkkkkkkkkkkkkkkkkk.
.kllllllllllllllllllllllllllllk.
.kbkkkkkkkkkkkkkkkkkkkkkkkkkkbk.
.kbkrrkCCkynkrrkcckkyykNNkrkkbk.
.kbkrrkCCkynkrrkcckkyykNNkrkkbk.
.kbkrrkCCkynkrrkcckkyykNNkrkkbk.
.kbkkkkkkkkkkkkkkkkkkkkkkkkkkbk.
.kbbbbbbbbbbbbbbbbbbbbbbbbbbbbk.
.kbkkkkkkkkkkkkkkkkkkkkkkkkkkbk.
.kbkCCkyykrkNNkCCkrrkyykcckCkbk.
.kbkCCkyykrkNNkCCkrrkyykcckCkbk.
.kbkCCkyykrkNNkCCkrrkyykcckCkbk.
.kbkkkkkkkkkkkkkkkkkkkkkkkkkkbk.
.kssssssssssssssssssssssssssssk.
.kkkkkkkkkkkkkkkkkkkkkkkkkkkkkk.
................................
''')

# cushions: small, can sit on a desk
S['ROUND CUSHION'] = shape('CUSHION', 'CUSHION', 1, 1, 'SMALL', '''
................
................
................
................
.....kkkkkk.....
...kkllllllkk...
..klllbbbbbbbk..
..klbbbbbbbbbk..
.klbbbbkkbbbbsk.
.kbbbbkbbkbbbsk.
.kbbbbbkkbbbssk.
..kbbbbbbbbssk..
..ksssssssssk...
...kkkkkkkkk....
................
................
''')

S['HEART CUSHION'] = shape('HEART CUSHION', 'CUSHION', 1, 1, 'SMALL', '''
................
................
................
..kkkk....kkkk..
.kllbbk..kbbbbk.
klwlbbbkkbbbbbsk
klbbbbbbbbbbbbsk
kbbbbbbbbbbbbbsk
.kbbbbbbbbbbbsk.
..kbbbbbbbbbsk..
...kbbbbbbbsk...
....kbbbbbsk....
.....kbbbsk.....
......kbsk......
.......kk.......
................
''')

S['STAR CUSHION'] = shape('STAR CUSHION', 'CUSHION', 1, 1, 'SMALL', '''
................
.......kk.......
......klbk......
......klbk......
.....klbbbk.....
kkkkkklbbbkkkkkk
klllllbbbbbbbbsk
.kllbbbbbbbbbsk.
..klbbbbbbbbsk..
...kbbbbbbbbk...
...klbbbbbbsk...
..klbbbkkbbbsk..
..klbbk..kbbsk..
.klbk......kbsk.
.kkk........kkk.
................
''')

S['BALL CUSHION'] = shape('BALL CUSHION', 'CUSHION', 1, 1, 'SMALL', '''
................
................
.....kkkkkk.....
...kkllbbbbkk...
..klwlbbbbbbsk..
..klbbbbbbbbsk..
.klbbbbbbbbbbsk.
.kbbbbbkkbbbbsk.
.kkkkkkwwkkkkkk.
.kwwwwkkkkwwwgk.
.kwwwwwwwwwwwgk.
..kwwwwwwwwwgk..
..kgwwwwwwwggk..
...kkggggggkk...
.....kkkkkk.....
................
''')

# wall pieces: posters, a window, a clock
S['BALL POSTER'] = shape('BALL POSTER', 'POSTER', 1, 1, 'WALL', '''
................
.kkkkkkkkkkkkkk.
.klllllllllllsk.
.kl....kk....sk.
.kl..kkbbkk..sk.
.kl.kbbbbbbk.sk.
.kl.kbbbbbbk.sk.
.kl.kkkwwkkk.sk.
.kl.kwwkkwwk.sk.
.kl.kwwwwwwk.sk.
.kl..kkwwkk..sk.
.kl....kk....sk.
.kl..........sk.
.kssssssssssssk.
.kkkkkkkkkkkkkk.
................
''')

S['STAR POSTER'] = shape('STAR POSTER', 'POSTER', 1, 1, 'WALL', '''
................
.kkkkkkkkkkkkkk.
.klllllllllllsk.
.klbbbbbbbbbbsk.
.klbbbbbybbbbsk.
.klbbbbyybbbbsk.
.klbyyyyyyyybsk.
.klbbyyyyyybbsk.
.klbbbyyyybbbsk.
.klbbyybbyybbsk.
.klbybbbbbbybsk.
.klbbbbbbbbbbsk.
.klbbbbbbbbbbsk.
.kssssssssssssk.
.kkkkkkkkkkkkkk.
................
''')

S['LEAF POSTER'] = shape('LEAF POSTER', 'POSTER', 1, 1, 'WALL', '''
................
.kkkkkkkkkkkkkk.
.klllllllllllsk.
.klbbbbbbbbbbsk.
.klbbbbbbknnbsk.
.klbbbbbknnnbsk.
.klbbbbknnNnbsk.
.klbbbknnNnnbsk.
.klbbknnNnnkbsk.
.klbbknNnnkbbsk.
.klbbkNnkkbbbsk.
.klbkNkbbbbbbsk.
.klbbbbbbbbbbsk.
.kssssssssssssk.
.kkkkkkkkkkkkkk.
................
''')

S['FLAME POSTER'] = shape('FLAME POSTER', 'POSTER', 1, 1, 'WALL', '''
................
.kkkkkkkkkkkkkk.
.klllllllllllsk.
.klbbbbbrbbbbsk.
.klbbbbrrbbbbsk.
.klbbbrrrbrbbsk.
.klbbrrrrrrbbsk.
.klbrrryrrrrbsk.
.klbrryyyrrrbsk.
.klbrryyyyrrbsk.
.klbbrryyrrbbsk.
.klbbbrrrrbbbsk.
.klbbbbbbbbbbsk.
.kssssssssssssk.
.kkkkkkkkkkkkkk.
................
''')

S['DROP POSTER'] = shape('DROP POSTER', 'POSTER', 1, 1, 'WALL', '''
................
.kkkkkkkkkkkkkk.
.klllllllllllsk.
.klbbbbbbbbbbsk.
.klbbbbbcbbbbsk.
.klbbbbcccbbbsk.
.klbbbcccccbbsk.
.klbbccwcccCbsk.
.klbbcwccccCbsk.
.klbbccccccCbsk.
.klbbbccccCbbsk.
.klbbbbCCCbbbsk.
.klbbbbbbbbbbsk.
.kssssssssssssk.
.kkkkkkkkkkkkkk.
................
''')

S['BOLT POSTER'] = shape('BOLT POSTER', 'POSTER', 1, 1, 'WALL', '''
................
.kkkkkkkkkkkkkk.
.klllllllllllsk.
.klbbbbbbbbbbsk.
.klbbbbbbyybbsk.
.klbbbbbyybbbsk.
.klbbbbyybbbbsk.
.klbbbyyyyyybsk.
.klbbbbbbyybbsk.
.klbbbbbyybbbsk.
.klbbbbyybbbbsk.
.klbbbyybbbbbsk.
.klbbbbbbbbbbsk.
.kssssssssssssk.
.kkkkkkkkkkkkkk.
................
''')

S['WINDOW'] = shape('WINDOW', 'POSTER', 1, 1, 'WALL', '''
................
.kkkkkkkkkkkkkk.
.kbbbbbbbbbbbbk.
.kbkkkkkkkkkkbk.
.kbkcwcckcccCbk.
.kbkwcckkccCCbk.
.kbkccckkcCCCbk.
.kbkkkkkkkkkkbk.
.kbkcccckccCCbk.
.kbkccckkcCCCbk.
.kbkccCkkCCCCbk.
.kbkkkkkkkkkkbk.
.kbbbbbbbbbbbbk.
.kssssssssssssk.
.kkkkkkkkkkkkkk.
................
''')

S['CLOCK'] = shape('CLOCK', 'POSTER', 1, 1, 'WALL', '''
................
.....kkkkkk.....
...kkbbbbbbkk...
..kbbwwwwwwbbk..
..kbwwwwkwwwbk..
.kbwwwwwkwwwwbk.
.kbwwwwwkwwwwbk.
.kbwwwwwkkkkwbk.
.kbwwwwwwwwwwbk.
.kbwwwwwwwwwwbk.
..kbwwwwwwwwbk..
..ksbwwwwwwbsk..
...kksssssskk...
.....kkkkkk.....
................
................
''')

# code-drawn: mats (2x2, the floor's own layer), wallpaper, floors
MAT_PATTERNS = ['PLAIN', 'STRIPE', 'CHECK', 'DOT', 'SPIRAL', 'STAR']
for i, p in enumerate(MAT_PATTERNS):
    S[p + ' MAT'] = shape(p + ' MAT', 'MAT', 2, 2, 'MAT', i)
WALL_PATTERNS = ['PLAIN', 'STRIPE', 'BRICK', 'DOT', 'CHECK']
for i, p in enumerate(WALL_PATTERNS):
    S[p + ' WALL'] = shape(p + ' WALL', 'WALL', 1, 1, 'PAPER', i)
FLOOR_PATTERNS = ['WOOD', 'TILE', 'CARPET', 'STONE', 'GRASS', 'SAND']
for i, p in enumerate(FLOOR_PATTERNS):
    S[p + ' FLOOR'] = shape(p + ' FLOOR', 'FLOOR', 1, 1, 'GROUND', i)

# ---------------------------------------------------------------- catalogue
# (shape, colour). APPEND-ONLY. Names come out as "RED CHAIR", or the shape's
# own name where the colour would read oddly (the C++ side decides that per
# shape: see furnName in room.cpp).
CATALOGUE = []
def add(shape_key, colour):
    e = (S[shape_key], CI[colour])
    assert e not in CATALOGUE, ('the same piece twice', shape_key, colour)
    CATALOGUE.append(e)

# the starter kit, and the free wall / floor
for sk, c in [('SMALL DESK', 'BROWN'), ('CHAIR', 'BROWN'), ('POTTED PLANT', 'RED'),
              ('ROUND CUSHION', 'RED'), ('PLAIN MAT', 'BLUE'), ('PLAIN WALL', 'WHITE'),
              ('WOOD FLOOR', 'BROWN')]:
    add(sk, c)
# gym ladders: per region colour, a cushion (first badge), an armchair (four),
# a long desk (eight) and a tent (the champion)
REGION_COLOURS = ['RED', 'YELLOW', 'GREEN', 'BLUE', 'BLACK', 'PINK', 'PURPLE', 'ORANGE', 'TEAL']
for c in REGION_COLOURS:
    add('STAR CUSHION', c)
    add('ARMCHAIR', c)
    add('LONG DESK', c)
    add('TENT', c)
# trophies: a champion on HARD (gold), the weekly challenge (silver)
add('TROPHY', 'GOLD')
add('TROPHY', 'SILVER')
# the care streak
for sk, c in [('FLOWERS', 'PINK'), ('HEART CUSHION', 'PINK'), ('LAMP', 'YELLOW'),
              ('BIG PLANT', 'WHITE'), ('STAR MAT', 'YELLOW'), ('CLOCK', 'WHITE'),
              ('STRIPE WALL', 'YELLOW')]:
    add(sk, c)
# the Battle Tower
for sk, c in [('BALL CUSHION', 'RED'), ('BALL POSTER', 'RED'), ('CHECK MAT', 'BLACK'),
              ('TV', 'BLACK'), ('STOOL', 'BLUE'), ('BOOKSHELF', 'BROWN'), ('SPIRAL MAT', 'PURPLE'),
              ('BIG DESK', 'BLACK'), ('BRICK WALL', 'RED'), ('TILE FLOOR', 'BLACK')]:
    add(sk, c)
# the weekly challenge
for sk, c in [('STRIPE MAT', 'GREEN'), ('BALLOON', 'RED'), ('BALLOON', 'BLUE'),
              ('BALLOON', 'YELLOW'), ('DOT MAT', 'PINK'), ('DOT WALL', 'PINK')]:
    add(sk, c)
# rematches: a brick in each region's colour
for c in REGION_COLOURS:
    add('BRICK', c)
# medals
for sk, c in [('STAR POSTER', 'BLUE'), ('FENCE', 'WHITE'), ('WINDOW', 'WHITE'),
              ('CHECK WALL', 'BLUE'), ('STOOL', 'RED')]:
    add(sk, c)
# the dex
for sk, c in [('CACTUS', 'ORANGE'), ('LEAF POSTER', 'GREEN'), ('GRASS FLOOR', 'GREEN'),
              ('BIG PLANT', 'GREEN'), ('STONE FLOOR', 'SILVER'), ('FLAME POSTER', 'ORANGE'),
              ('DROP POSTER', 'BLUE'), ('BOLT POSTER', 'YELLOW'), ('SAND FLOOR', 'YELLOW'),
              ('CARPET FLOOR', 'RED')]:
    add(sk, c)
# adventure trips
for sk, c in [('FENCE', 'BROWN'), ('POTTED PLANT', 'BLUE'), ('LAMP', 'GREEN'),
              ('CHAIR', 'GREEN'), ('SMALL DESK', 'WHITE')]:
    add(sk, c)

# ---------------------------------------------------------------- emit
def rgb565(c):
    r, g, b = c
    return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)

def ident(s):
    return ''.join(ch if ch.isalnum() else '_' for ch in s.upper())

def main():
    art = bytearray()
    shape_rows = []
    for sh in SHAPES:
        if isinstance(sh['art'], str):
            off = len(art)
            rows = [r.strip() for r in sh['art'].strip('\n').split('\n')]
            for r in rows:
                for i in range(0, len(r), 2):
                    art.append((IDX[r[i]] << 4) | IDX[r[i + 1]])
            shape_rows.append((sh, off, 0xFF))
        else:
            shape_rows.append((sh, 0, sh['art']))
    L = []
    L.append('// GENERATED by tools/gen_room_art.py -- edit that, not this.')
    L.append('// The room\'s furniture: this fork\'s own pixel art (nothing traced or')
    L.append('// copied), its colours and the catalogue. APPEND-ONLY: a save names')
    L.append('// catalogue entries by index (see the script).')
    L.append('#pragma once')
    L.append('#include <stdint.h>')
    L.append('')
    L.append('enum FurnCat : uint8_t {')
    L.append('  ' + ', '.join('FC_' + c for c in CATS) + ', FC_COUNT')
    L.append('};')
    L.append('enum FurnLayer : uint8_t {')
    L.append('  ' + ', '.join('FL_' + c for c in LAYERS) + ', FL_COUNT')
    L.append('};')
    L.append('')
    L.append('// fixed colours of the art (index 0 transparent; 2..4 = the entry\'s colour)')
    L.append('static const uint16_t FURN_INK[16] = {')
    vals = []
    for k in KEYS:
        v = FIXED[k]
        vals.append('0x%04X' % (rgb565(v) if isinstance(v, tuple) else 0))
    while len(vals) < 16: vals.append('0x0000')
    L.append('  ' + ', '.join(vals))
    L.append('};')
    L.append('#define FURN_INK_BASE %d' % IDX['b'])
    L.append('#define FURN_INK_SHADE %d' % IDX['s'])
    L.append('#define FURN_INK_LIGHT %d' % IDX['l'])
    L.append('')
    L.append('struct FurnColour { const char *name; uint16_t base, shade, light; };')
    L.append('static const FurnColour FURN_COLOUR[] = {')
    for n, b, s, l in COLOURS:
        L.append('  { "%s", 0x%04X, 0x%04X, 0x%04X },' % (n, rgb565(b), rgb565(s), rgb565(l)))
    L.append('};')
    L.append('#define FURN_COLOURS %d' % len(COLOURS))
    L.append('')
    L.append('// pattern: 0xFF = drawn from FURN_ART at `art`; else the code-drawn pattern')
    L.append('struct FurnShape { const char *name; uint8_t cat, w, h, layer; bool surface; uint8_t pattern; uint16_t art; };')
    L.append('static const FurnShape FURN_SHAPE[] = {')
    for sh, off, pat in shape_rows:
        L.append('  { "%s", FC_%s, %d, %d, FL_%s, %s, %d, %d },' % (
            sh['name'], sh['cat'], sh['w'], sh['h'], sh['layer'], 'true' if sh['surface'] else 'false', pat, off))
    L.append('};')
    L.append('#define FURN_SHAPES %d' % len(SHAPES))
    L.append('enum : uint8_t {')
    for key, i in S.items():
        L.append('  FS_%s = %d,' % (ident(key), i))
    L.append('};')
    L.append('')
    L.append('struct FurnEntry { uint8_t shape, colour; };')
    L.append('static const FurnEntry FURN_ENTRY[] = {')
    names = []
    for si, ci in CATALOGUE:
        L.append('  { %d, %d },   // %s %s' % (si, ci, COLOURS[ci][0], SHAPES[si]['name']))
        names.append(ident(COLOURS[ci][0] + ' ' + [k for k, v in S.items() if v == si][0]))
    L.append('};')
    L.append('#define FURN_COUNT %d' % len(CATALOGUE))
    L.append('enum : uint16_t {')
    seen = {}
    for i, n in enumerate(names):
        if n in seen:
            seen[n] += 1
            n = '%s_%d' % (n, seen[n])
        else:
            seen[n] = 1
        L.append('  FURN_%s = %d,' % (n, i))
    L.append('};')
    L.append('')
    L.append('// 4 bits a pixel, two to a byte, high nibble first, row by row')
    L.append('static const uint8_t FURN_ART[%d] = {' % len(art))
    for i in range(0, len(art), 24):
        L.append('  ' + ', '.join('0x%02X' % b for b in art[i:i + 24]) + ',')
    L.append('};')
    open(OUT_H, 'w').write('\n'.join(L) + '\n')
    print('room_art.h: %d shapes, %d colours, %d catalogue entries, %d bytes of art'
          % (len(SHAPES), len(COLOURS), len(CATALOGUE), len(art)))
    preview()

def preview():
    try:
        from PIL import Image, ImageDraw
    except ImportError:
        print('(no Pillow: preview skipped)')
        return
    os.makedirs(PREVIEW, exist_ok=True)
    SC, CELL = 3, 112
    cols = 8
    rows = (len(CATALOGUE) + cols - 1) // cols
    im = Image.new('RGB', (cols * CELL, rows * CELL), (0xf4, 0xee, 0xe4))
    dr = ImageDraw.Draw(im)
    for n, (si, ci) in enumerate(CATALOGUE):
        sh = SHAPES[si]
        _, b, s, l = COLOURS[ci]
        ox, oy = (n % cols) * CELL + 8, (n // cols) * CELL + 4
        if isinstance(sh['art'], str):
            rows_ = [r.strip() for r in sh['art'].strip('\n').split('\n')]
            sc = SC if sh['w'] == 1 and sh['h'] == 1 else (SC if sh['h'] == 1 else 2) if sh['w'] == 2 else 2
            sc = 3 if max(sh['w'], sh['h']) == 1 else 2 if max(sh['w'], sh['h']) == 2 else 1
            for y, r in enumerate(rows_):
                for x, ch in enumerate(r):
                    v = FIXED[ch]
                    if v is None: continue
                    col = {'base': b, 'shade': s, 'light': l}.get(v, v) if isinstance(v, str) else v
                    dr.rectangle((ox + x * sc, oy + y * sc, ox + x * sc + sc - 1, oy + y * sc + sc - 1), fill=col)
        else:
            dr.rectangle((ox, oy, ox + 64, oy + 64), fill=b, outline=s, width=3)
            dr.text((ox + 6, oy + 26), sh['name'].split()[0], fill=l if ci != CI['WHITE'] else s)
        dr.text((ox - 4, oy + 92), ('%d %s %s' % (n, COLOURS[ci][0], sh['name']))[:22], fill=(0x30, 0x30, 0x30))
    p = os.path.join(PREVIEW, 'catalogue.png')
    im.save(p)
    print('preview:', p)

if __name__ == '__main__':
    main()
