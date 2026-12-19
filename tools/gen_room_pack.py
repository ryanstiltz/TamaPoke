#!/usr/bin/env python3
"""The room's pack pictures (fork): /room/packart.bin, built from furniture
packs YOU own, on your own computer, for your own card.

    python3 tools/gen_room_pack.py --little-haven DIR --pocketwitch DIR [--out FILE]

    (needs Pillow, numpy and scipy; DIR is where you unzipped the pack)

LITTLE HAVEN - Cozy Interiors (BuzPin Studio) does not allow its pictures, even
changed, to be shared outside a finished game. PocketWitch Interiors
(@Faultbox) is CC BY 4.0. So nothing this writes may go in this repo or the web
installer: the file goes OUTSIDE the repo (the default is ../room-pack/ next to
it) and onto your card with tools/send_sd.py --pack FILE. This script holds no
art, only which pack piece stands for which of ours and how it is fitted.

Each picked piece is redrawn at the room's own scale: a Little Haven piece from
the pack's high-resolution source sheets (area-averaged, 15 colours), a
PocketWitch one at its own pixel size (its little 16 px ones 1.5x), its outline
turned to Little Haven's one-pixel warm brown. It covers about the area ours
does, never more than our piece's slot, and stands where ours stands. A
surface's top (where things stand on it) and a seat's height are measured on
the new picture. Where one of ours comes in several colours, the pack piece is
recoloured to match when that makes sense (sofas, armchairs, tulips).

The file format is in roomart.h.
"""
import argparse
import colorsys
import json
import os
import struct
import sys
import zlib

import numpy as np
from PIL import Image
from scipy import ndimage

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.argv, _argv = [sys.argv[0], os.path.join(ROOT, '..', 'renders', 'room-art')], sys.argv
sys.path.insert(0, HERE)
import gen_room_art as G   # the catalogue (writes nothing on import)
sys.argv = _argv

# ---------------------------------------------------------------- the picks
# Ours -> the pack piece that replaces its picture (every colour of it).
SWAP = {
    'CHAIR': 'lh:living_dining_chair', 'POTTED PLANT': 'lh:decor_rubber_plant',
    'WINDOW': 'lh:window_curtains_rose', 'STRIPE WALL': 'lh:wall_stripe_cream', 'FLOWERS': 'lh:decor_daisies',
    'FLOOR LAMP': 'lh:living_fabric_floor_lamp', 'TALL PLANT': 'lh:decor_fig_tree',
    'CLOCK': 'lh:living_round_wall_clock', 'BED': 'lh:bedroom_bed_rose', 'STOOL': 'lh:kitchen_round_stool',
    'BOOKSHELF': 'lh:living_bookcase_low', 'COMPUTER': 'lh:bedroom_desktop_computer',
    'ROUND RUG': 'lh:bedroom_round_bedroom_rug', 'PAINTING': 'lh:living_landscape_painting',
    'DRESSER': 'lh:bedroom_tall_dresser', 'CACTUS': 'lh:decor_tall_cactus', 'GLOBE': 'lh:decor_globe',
    'FISH TANK': 'lh:decor_aquarium', 'DESK LAMP': 'lh:bedroom_bedside_lamp', 'WALL SHELF': 'lh:kitchen_wall_shelf',
    'LOW TABLE': 'lh:living_coffee_table_oval', 'BONSAI': 'lh:decor_bonsai',
    'SMALL TABLE': 'lh:bedroom_nightstand_walnut', 'ROUND TABLE': 'lh:living_dining_table_round',
    'PILLOW': 'lh:bedroom_pillow_stack', 'TOY BOX': 'lh:bedroom_blanket_chest',
    'CARPET FLOOR': 'lh:floor_carpet_rose', 'OCTAGON FLOOR': 'lh:floor_ceramic_cream',
    'ROCKING CHAIR': 'lh:living_rocking_chair', 'FERN': 'lh:decor_fern', 'POUF': 'lh:living_woven_pouf',
    'TULIPS': 'lh:decor_tulips', 'MONSTERA': 'lh:decor_monstera', 'SUCCULENTS': 'lh:decor_succulent',
    'SUNFLOWERS': 'lh:decor_sunflowers', 'HANGING PLANT': 'lh:decor_hanging_ivy',
    'MIRROR': 'lh:bathroom_round_mirror', 'MUSHROOM STOOL': 'pw:mushroom_seat',
    'GLOW MUSHROOMS': 'pw:mushroom_pot_red', 'CRYSTAL BALL': 'pw:glow_orb', 'TREASURE CHEST': 'pw:chest_red',
    'CAULDRON': 'pw:cauldron_green', 'CRYSTAL FLOWER': 'pw:crystal_bulb', 'POTION SHELF': 'pw:potion_shelf',
    'CANDELABRA': 'lh:decor_brass_candle_holder', 'HEARTH': 'lh:living_stone_fireplace',
    'TEAPOT': 'lh:kitchen_teapot', 'WOODPILE': 'lh:living_firewood_basket', 'COCOA': 'lh:kitchen_ceramic_mug',
}
# Ours stays; its pack twin (gen_room_art.py TWINS) gets this picture.
BOTH = {
    'WRITING DESK': 'lh:bedroom_writing_desk', 'COZY RUG': 'lh:bedroom_rectangular_bedroom_rug',
    'WAINSCOT': 'lh:wall_wainscot_honey', 'COZY PLANKS': 'lh:floor_planks_honey',
    'COZY ARMCHAIR': 'lh:living_armchair_sage', 'COZY SOFA': 'lh:living_sofa_sage',
    'ROSE PAPER': 'lh:wall_floral_rose', 'BRAIDED RUG': 'lh:living_braided_rug',
    'COZY CHECKER': 'lh:floor_checker_cream', 'COZY WINDOW': 'lh:window_plain_cream',
    'COZY STONE': 'lh:floor_stone_cream', 'PATTERNED RUG': 'lh:living_patterned_rug',
    'HERRINGBONE': 'lh:floor_herringbone_honey',
}
# Recolouring to the piece's own colour: the hues (degrees, lo > hi wraps) that
# take the colour, and the colours that keep the pack's own.
RECOLOUR = {
    'COZY ARMCHAIR': ((50, 140), ()), 'COZY SOFA': ((50, 140), ()),
    'TULIPS': ((320, 25), ()),
    'ROCKING CHAIR': ((15, 45), ('OAK',)),
    'CRYSTAL FLOWER': ((230, 320), ('PURPLE',)),
    'CARPET FLOOR': ((0, 360), ('ROSE',)),
}
# PocketWitch pieces: (sheet, x0, y0, x1, y1), the brownwood decor sheet unless named
PW_DECOR = 'New/Decor Objects/interior tileset_decor_brownwood.png'
PW = {
    'mushroom_seat': (PW_DECOR, 160, 48, 176, 64), 'mushroom_pot_red': (PW_DECOR, 480, 96, 496, 112),
    'glow_orb': (PW_DECOR, 512, 96, 528, 112), 'cauldron_green': (PW_DECOR, 512, 176, 528, 192),
    'crystal_bulb': (PW_DECOR, 336, 32, 352, 48), 'potion_shelf': (PW_DECOR, 256, 84, 288, 133),
    'chest_red': ('Animated Objects/Treasure Chests/redgold.png', 0, 0, 20, 16),
}
# Things painted on a table's top, taken off so your own things can stand
# there: (x0, y0, x1, y1) fractions of the fitted picture to clear above the
# top, which is then filled with the top's own colours.
CLEAR_TOP = {
    'living_coffee_table_oval': 'table', 'living_dining_table_round': 'table', 'bedroom_writing_desk': 'desk',
}

LH_INK = np.array((76, 46, 27), float)   # Little Haven's outline, measured on its pieces
CROSS = np.array([[0, 1, 0], [1, 1, 1], [0, 1, 0]], bool)

# ---------------------------------------------------------------- Little Haven
LH_GROUPS = {
    'kitchen': 'fridge_ivory fridge_sage oven_ivory stove_sage sink_cabinet counter_walnut counter_sage counter_corner kitchen_island wall_cabinet_closed wall_cabinet_open wall_shelf espresso_machine electric_kettle toaster microwave stand_mixer rice_cooker frying_pan cooking_pot cutting_board knife_block dish_rack utensil_crock ceramic_mug teapot sugar_jar cookie_jar bread_basket fruit_bowl kitchen_herb spice_rack dish_soap towel_rail kitchen_bin round_stool',
    'bedroom': 'bed_sage bed_rose bed_cream bed_blue double_bed_sage double_bed_rose nightstand_walnut nightstand_ivory bedside_lamp alarm_clock quilt_stack pillow_stack wardrobe_walnut wardrobe_ivory wardrobe_open tall_dresser low_dresser blanket_chest writing_desk secretary_desk desk_chair padded_desk_chair desktop_computer laptop open_book journal inkwell pencil_cup book_stack desk_calendar round_bedroom_rug rectangular_bedroom_rug slippers laundry_basket coat_rack room_divider',
    'living': 'sofa_sage sofa_rose sofa_ivory armchair_sage armchair_rose rocking_chair coffee_table_rect coffee_table_oval dining_table_round dining_table_square dining_chair dining_chair_padded bookcase_tall bookcase_low glass_cabinet sideboard television_console record_console stone_fireplace iron_stove firewood_basket fabric_floor_lamp paper_floor_lamp standing_fan vintage_radio record_player round_wall_clock cuckoo_clock landscape_painting botanical_print woven_pouf ottoman footstool patterned_rug braided_rug yoga_mat',
    'bathroom': 'clawfoot_bath sink_vanity_ivory shower_stall toilet sink_vanity_sage pedestal_sink round_mirror rectangular_mirror medicine_cabinet towel_rack towel_radiator toilet_paper washing_machine clothes_dryer utility_sink ironing_board vacuum_cleaner laundry_hamper ivory_towels blue_towels rolled_towels soap_dispenser shampoo conditioner soap_dish toothbrush_cup tissue_box toilet_brush waste_basket bath_sponge blue_bathmat sage_bathmat rubber_duck bath_stool cleaning_spray washing_powder',
    'decor': 'monstera snake_plant fern fig_tree rubber_plant bonsai round_cactus tall_cactus succulent aloe lavender geranium hanging_ivy hanging_fern pothos_stand terrarium orchid sunflowers daisies tulips dried_flowers amber_candle pillar_candle brass_candle_holder empty_pot_terracotta empty_pot_ivory empty_pot_blue watering_can hand_trowel garden_gloves woven_basket knitted_throw ceramic_cat tabletop_telescope globe aquarium',
}
LH_GROUPS = {g: v.split() for g, v in LH_GROUPS.items()}


def quantize(im, ncol=15):
    """the opaque pixels to ncol colours (median cut, no dither); alpha stays binary"""
    a = im.getchannel('A')
    rgb = Image.new('RGB', im.size, (0, 0, 0))
    rgb.paste(im.convert('RGB'), mask=a)
    q = rgb.quantize(ncol + 1, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.NONE).convert('RGB')
    out = q.convert('RGBA')
    out.putalpha(a)
    return out


def area_down(cut, mask, tw, th):
    """area-average over opaque pixels only (premultiplied: no fringe), binary alpha"""
    rgb = Image.new('RGB', cut.size)
    rgb.paste(cut.convert('RGB'), mask=mask)
    pm = np.array(rgb).astype(float) * (np.array(mask)[..., None] / 255.0)
    pmi = Image.fromarray(np.clip(pm, 0, 255).astype('uint8')).resize((tw, th), Image.Resampling.BOX)
    al = mask.resize((tw, th), Image.Resampling.BOX)
    a = np.array(al).astype(float)
    col = np.array(pmi).astype(float) / np.maximum(a[..., None] / 255.0, 1e-3)
    out = Image.fromarray(np.clip(col, 0, 255).astype('uint8')).convert('RGBA')
    out.putalpha(al.point(lambda v: 255 if v >= 110 else 0))
    return out


class LittleHaven:
    def __init__(self, root):
        self.root = root
        self.sheets = {}

    def sheet(self, g):
        if g not in self.sheets:
            im = Image.open(os.path.join(self.root, 'Source/InputSheets', g + '.png')).convert('RGBA')
            labels, _ = ndimage.label(np.array(im.getchannel('A')) >= 224, structure=np.ones((3, 3)))
            boxes = json.load(open(os.path.join(self.root, 'Docs', g + '_extraction.json')))
            self.sheets[g] = (im, labels, boxes)
        return self.sheets[g]

    def size(self, name):
        """the piece's size in its 64 px sprite (its proportions)"""
        b = Image.open(os.path.join(self.root, 'Sprites/64px', name + '.png')).getbbox()
        return b[2] - b[0], b[3] - b[1]

    def tile(self, name):
        return Image.open(os.path.join(self.root, 'Sprites/32px', name + '.png')).convert('RGBA')

    def piece(self, name, w, h):
        """redrawn from its source to fit w x h (keeping its proportions), 15 colours"""
        g, item = name.split('_', 1)
        if g in LH_GROUPS:
            im, labels, boxes = self.sheet(g)
            ob = boxes[LH_GROUPS[g].index(item)]
            x0, y0, x1, y1 = ob['bbox']
            cut = im.crop((x0, y0, x1, y1))
            mask = Image.fromarray(((labels[y0:y1, x0:x1] == ob['label']) * 255).astype('uint8'))
        else:   # windows and doors have no source sheet: their 64 px sprite
            cut = Image.open(os.path.join(self.root, 'Sprites/64px', name + '.png')).convert('RGBA')
            cut = cut.crop(cut.getbbox())
            mask = cut.getchannel('A').point(lambda v: 255 if v else 0)
        W, H = cut.size
        s = min(w / W, h / H)
        return quantize(area_down(cut, mask, max(1, round(W * s)), max(1, round(H * s))))


# ---------------------------------------------------------------- PocketWitch
class PocketWitch:
    def __init__(self, root):
        self.root = root

    def piece(self, key):
        sheet, x0, y0, x1, y1 = PW[key]
        im = Image.open(os.path.join(self.root, sheet)).convert('RGBA').crop((x0, y0, x1, y1))
        a = np.array(im.getchannel('A')) > 0
        lab, n = ndimage.label(a, structure=np.ones((3, 3)))
        if n > 1:   # the largest piece only (a neighbour's edge may be in the box)
            big = np.argmax(np.bincount(lab.ravel())[1:]) + 1
            arr = np.array(im)
            arr[lab != big] = 0
            im = Image.fromarray(arr)
        im = im.crop(im.getbbox())
        if max(im.size) <= 20:
            im = up15(im)
        return lh_line(im)


def up15(im):
    """1.5x: 3x nearest, halved by area, each pixel snapped back to the sprite's own colours"""
    a = np.array(im)
    pal = np.unique(a[a[..., 3] > 0][:, :3], axis=0).astype(float)
    big = im.resize((im.width * 3, im.height * 3), Image.NEAREST)
    b = np.array(big).astype(float)
    pm = Image.fromarray(np.clip(b[..., :3] * b[..., 3:4] / 255.0, 0, 255).astype(np.uint8))
    w, h = (big.width + 1) // 2, (big.height + 1) // 2
    pm = np.array(pm.resize((w, h), Image.BOX)).astype(float)
    A = np.array(big.getchannel('A').resize((w, h), Image.BOX)).astype(float)
    col = pm / np.maximum(A[..., None] / 255.0, 1e-3)
    snapped = pal[(((col[:, :, None, :] - pal[None, None]) ** 2).sum(-1)).argmin(-1)]
    out = np.zeros((h, w, 4), np.uint8)
    out[..., :3] = snapped
    out[..., 3] = (A >= 128) * 255
    return Image.fromarray(out, 'RGBA')


def lh_line(im, dark=62):
    """PocketWitch's near-black outline thinned to 1 px and turned Little Haven's brown"""
    a = np.array(im).astype(float)
    m = a[..., 3] > 0
    lum = a[..., :3] @ np.array([0.299, 0.587, 0.114])
    D = m & (lum < dark)
    E = m & ndimage.binary_dilation(~m, CROSS)
    second = D & ~E & ndimage.binary_dilation(D & E, CROSS)
    for _ in range(2):
        acc = np.zeros(a.shape[:2] + (3,))
        n = np.zeros(a.shape[:2])
        ok = m & ~D
        for dy, dx in ((0, 1), (0, -1), (1, 0), (-1, 0)):
            sm = np.roll(np.roll(ok, dy, 0), dx, 1)
            acc += np.roll(np.roll(a[..., :3], dy, 0), dx, 1) * sm[..., None]
            n += sm
        fill = second & (n > 0)
        a[fill, :3] = acc[fill] / n[fill][:, None]
        D &= ~fill
        second &= ~fill
    e = (D | E) & m
    a[e, :3] = a[e, :3] * 0.15 + LH_INK * 0.85
    return Image.fromarray(np.clip(a, 0, 255).astype(np.uint8), 'RGBA')


# ---------------------------------------------------------------- fitting
def recolour(im, ramp, lo, hi, min_sat=0.12):
    """the colours in a hue band, mapped by lightness onto the ramp's shade..shine"""
    a = np.array(im).astype(float)
    m = a[..., 3] > 0
    flat = a[m][:, :3] / 255.0
    hsv = np.array([colorsys.rgb_to_hsv(*p) for p in flat])
    lum = flat @ np.array([0.299, 0.587, 0.114])
    hue = hsv[:, 0] * 360
    band = (hue >= lo) & (hue <= hi) if lo <= hi else (hue >= lo) | (hue <= hi)
    sel = band & (hsv[:, 1] >= min_sat) & (lum > 0.22)
    if (lo, hi) == (0, 360):
        sel = lum > 0.22
    if not sel.any():
        return im
    l0, l1 = np.percentile(lum[sel], 2), np.percentile(lum[sel], 98)
    stops = np.array(ramp[1:5], float) / 255.0
    t = np.clip((lum[sel] - l0) / max(l1 - l0, 1e-3), 0, 1) * 2.6
    i = np.minimum(t.astype(int), 2)
    f = (t - i)[:, None]
    out = flat.copy()
    out[sel] = stops[i] * (1 - f) + stops[i + 1] * f
    a[m, :3] = out * 255
    return quantize(Image.fromarray(np.clip(a, 0, 255).astype(np.uint8), 'RGBA'))


def clear_top(im, desk=False):
    """take the things off a table's top: what stands above the top's widest
    rows goes; then every pixel left that is not wood (wood is red over green
    over blue: cups, a mat, a plant's leaves) becomes the top's own colour"""
    a = np.array(im)
    m = a[..., 3] > 0
    if desk:   # square: nothing past its legs' width, nothing above its back edge
        h = m.shape[0]
        cols = np.where(m[int(h * 0.7):].any(0))[0]
        a[:, :cols[0]] = 0
        a[:, cols[-1] + 1:] = 0
        m = a[..., 3] > 0
        # its top's back edge: where its bare left end starts (the things on it
        # stand in from the ends)
        back = int(np.argmax(m[:, cols[0] + 1]))
        a[:back] = 0
        m = a[..., 3] > 0
    # what stands up off the top: everything above its widest rows, gone
    widths = m.sum(1)
    upper = max(2, int(m.shape[0] * 0.55))
    top_row = int(np.argmax(widths[:upper] >= widths[:upper].max() * 0.85))
    a[:top_row] = 0
    m = a[..., 3] > 0
    f = a[..., :3].astype(int)
    r, g, b = f[..., 0], f[..., 1], f[..., 2]
    lum = f @ np.array([299, 587, 114]) // 1000
    # wood: red over green over blue, orange-brown (hue under ~38 degrees) and
    # well coloured (a cream cup is warm too, but pale; a mat is olive)
    hue = 60.0 * (g - b) / np.maximum(r - b, 1)
    sat = (r - b) / np.maximum(r, 1)
    wood = (r > g) & (g >= b) & (hue <= 38) & (sat >= 0.33)
    ink = lum < 62
    body = f[m & wood & ~ink]
    lw = body @ np.array([299, 587, 114]) // 1000
    fillc = np.median(body[lw >= np.percentile(lw, 50)], 0) if len(body) else np.array((170, 120, 80))
    shade = np.median(body[lw < np.percentile(lw, 25)], 0) if len(body) else fillc * 0.6
    # a thing's outline inside the top goes too; the table's own stays (it is on the
    # silhouette's edge, or a long line: the top's front edge, a drawer's)
    edge = m & ndimage.binary_dilation(~m, CROSS)
    runs = ndimage.binary_opening(ink, np.ones((1, 5), bool))
    top_zone = np.zeros_like(m)
    top_zone[:max(3, int(m.shape[0] * 0.5))] = True
    off = m & ~wood & ~ink
    a[top_zone & ink & ~edge & ~runs, :3] = shade
    a[off & (lum >= 90), :3] = fillc
    a[off & (lum < 90), :3] = shade
    # the top's surface (down to its front edge, the first long dark line):
    # anything left on it that stands out from the wood, smoothed to it
    f = a[..., :3].astype(int)
    lum = f @ np.array([299, 587, 114]) // 1000
    fl = int(np.dot(fillc, [0.299, 0.587, 0.114]))
    darker = m & (lum < fl - 30)
    front = next((y for y in range(2, m.shape[0]) if darker[y].sum() >= 0.4 * max(1, m[y].sum())), m.shape[0] // 2)
    surf = np.zeros_like(m)
    surf[:front] = True
    inside = m & ~ndimage.binary_dilation(~m, CROSS)
    a[surf & inside & (np.abs(lum - fl) > 22), :3] = fillc
    out = Image.fromarray(a, 'RGBA')
    return quantize(out.crop(out.getbbox()))


def bbox_of(si):
    return G.SHAPES[si]['art'].im.getbbox()


def fit_lh(lh, name, si):
    """covers about the area ours does, never past our piece's slot"""
    x0, y0, x1, y1 = bbox_of(si)
    bw, bh = x1 - x0, y1 - y0
    SW, SH = lh.size(name)
    f = (bw * bh / (SW * SH)) ** 0.5
    ab = G.SHAPES[si]['art']
    f = min(f, (ab.w + 2) / SW, (ab.h + 4) / SH)
    im = lh.piece(name, max(4, round(SW * f)), max(4, round(SH * f)))
    if name in CLEAR_TOP:
        im = clear_top(im, CLEAR_TOP[name] == 'desk')
    return im


def place(si, im):
    """where the picture sits in the piece's box, and its surface/seat"""
    sh = G.SHAPES[si]
    ab = sh['art']
    x0, y0, x1, y1 = bbox_of(si)
    w, h = im.size
    cx = (x0 + x1) / 2
    if sh['layer'] in ('MAT', 'WALL'):
        dx, dy = round(cx - w / 2), round((y0 + y1) / 2 - h / 2)
    else:
        dx, dy = round(cx - w / 2), y1 - h
    lift, seat = 255, 255
    al = np.array(im)[..., 3] > 0
    if sh['lift']:   # things stand a little way into the top
        col = al[:, w // 2]
        top = int(np.argmax(col)) if col.any() else 0
        lift = max(1, min(254, ab.h - (dy + top + 4)))
    if sh['seat']:   # the seat as high up the new piece as it was up ours
        sy = sh['seat'][1]
        oh = y1 - y0
        seat = int(max(0, min(254, round(ab.h - (ab.h - sy) * h / max(oh, 1)))))
    return dx, dy, lift, seat


def to_record(entry, im, dx, dy, lift, seat, sky_glass):
    """palette (index 0 clear) and 4-bit pixels"""
    a = np.array(im)
    m = a[..., 3] > 0
    cols = [tuple(int(v) for v in c) for c in np.unique(a[m][:, :3], axis=0)]
    if len(cols) > 15:
        im = quantize(im)
        a = np.array(im)
        m = a[..., 3] > 0
        cols = [tuple(int(v) for v in c) for c in np.unique(a[m][:, :3], axis=0)]
    assert len(cols) <= 15, (entry, len(cols))
    idx = {c: i + 1 for i, c in enumerate(cols)}
    h, w = m.shape
    px = bytearray()
    for y in range(h):
        row = [idx[tuple(int(v) for v in a[y, x, :3])] if m[y, x] else 0 for x in range(w)]
        if len(row) % 2:
            row.append(0)
        for i in range(0, len(row), 2):
            px.append((row[i] << 4) | row[i + 1])
    pal = [0] + [G.rgb565(c) for c in cols] + [0] * (15 - len(cols))
    sky = 0
    if sky_glass:   # a window's glass: light, and greener or bluer than it is red (not the cream frame)
        for c, i in idx.items():
            r, g, b = c
            if max(g, b) >= r + 8 and (r * 299 + g * 587 + b * 114) / 1000 > 95:
                sky |= 1 << i
    assert -128 <= dx <= 127 and -128 <= dy <= 127 and w <= 255 and h <= 255, (entry, dx, dy, w, h)
    return dict(entry=entry, w=w, h=h, dx=dx, dy=dy, lift=lift, seat=seat, sky=sky, pal=pal, px=bytes(px))


def build(lh, pw):
    recs = []
    jobs = []
    for key, src in SWAP.items():
        si = G.SK[key]
        for e, (s, c) in enumerate(G.CATALOGUE):
            if s == si:
                jobs.append((e, key, src))
    for key, src in BOTH.items():
        si = G.SK[key]
        for e, (s, c) in enumerate(G.CATALOGUE):
            if s == si:
                jobs.append((e, key, src))
    for e, key, src in jobs:
        si, ci = G.CATALOGUE[e]
        sh = G.SHAPES[si]
        kind, name = src.split(':', 1)
        layer = sh['layer']
        if layer in ('PAPER', 'TRIM', 'GROUND'):
            im = lh.tile(name)
            if layer == 'TRIM':
                im = im.crop((0, 32 - G.TRIM_H, 32, 32))
            im = quantize(im)
            dx = dy = 0
            lift = seat = 255
        else:
            im = fit_lh(lh, name, si) if kind == 'lh' else pw.piece(name)
        rc = RECOLOUR.get(key)
        if rc and G.COLOURS[ci][0] not in rc[1]:
            im = recolour(im, G.ramp(G.COLOURS[ci][1]), *rc[0])
        if layer not in ('PAPER', 'TRIM', 'GROUND'):
            dx, dy, lift, seat = place(si, im)
        recs.append(to_record(e, im, dx, dy, lift, seat, bool(sh['flags'] & G.FLAG_SKY)))
    return recs


def pack(recs):
    REC = 48
    base = REC * len(recs)
    body, pixels = bytearray(), bytearray()
    for r in recs:
        off = base + len(pixels)
        body += struct.pack('<HBBbbBBHH16HI', r['entry'], r['w'], r['h'], r['dx'], r['dy'], r['lift'], r['seat'],
                            r['sky'], 0, *r['pal'], off)
        pixels += r['px']
    payload = bytes(body + pixels)
    assert len(body) == base
    crc = zlib.crc32(payload) & 0xFFFFFFFF
    return b'TPRS' + struct.pack('<HHII', 1, len(recs), len(payload), crc) + payload


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--little-haven', required=True, help='the unzipped LITTLE_HAVEN_Cozy_Interiors folder')
    ap.add_argument('--pocketwitch', required=True, help='the unzipped PocketWitch-Interiors folder')
    ap.add_argument('--out', default=os.path.join(ROOT, '..', 'room-pack', 'packart.bin'))
    ap.add_argument('--preview', help='a PNG of every picture, to look at')
    a = ap.parse_args()
    out = os.path.abspath(a.out)
    if os.path.commonpath([out, ROOT]) == ROOT:
        sys.exit('refusing to write the pack pictures inside the repo (their licences): pick a path outside it')
    recs = build(LittleHaven(a.little_haven), PocketWitch(a.pocketwitch))
    blob = pack(recs)
    os.makedirs(os.path.dirname(out), exist_ok=True)
    open(out, 'wb').write(blob)
    print('%s: %d pictures, %d bytes' % (out, len(recs), len(blob)))
    if a.preview:
        cell = 80
        cols = 12
        sheet = Image.new('RGBA', (cols * cell, ((len(recs) + cols - 1) // cols) * cell), (240, 232, 218, 255))
        for i, r in enumerate(recs):
            pal = [(0, 0, 0, 0)] + [(((v >> 11) & 31) * 255 // 31, ((v >> 5) & 63) * 255 // 63, (v & 31) * 255 // 31, 255) for v in r['pal'][1:]]
            im = Image.new('RGBA', (r['w'], r['h']))
            pxl = im.load()
            rowb = (r['w'] + 1) // 2
            for y in range(r['h']):
                for x in range(r['w']):
                    b = r['px'][y * rowb + x // 2]
                    v = (b & 15) if x & 1 else (b >> 4)
                    if v:
                        pxl[x, y] = pal[v]
            s = 2 if max(im.size) <= 38 else 1
            im = im.resize((im.width * s, im.height * s), Image.NEAREST)
            sheet.alpha_composite(im, ((i % cols) * cell + (cell - im.width) // 2, (i // cols) * cell + cell - 4 - im.height))
        sheet.save(a.preview)
        print('preview:', a.preview)


if __name__ == '__main__':
    main()
