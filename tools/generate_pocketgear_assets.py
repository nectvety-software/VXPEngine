#!/usr/bin/env python3
"""Generate PocketGearDemo's palette, index tiles, parallax strips and sprites.

Reference: reports/reference/ESPboy_GameGear (the ESPboy Game Gear emulator).
The sample borrows that console's presentation, not its CPU, so every asset
here is an INDEX PLANE - one palette byte per pixel, exactly like
render.c:52's `internal_buffer[512]` - and the palette is Game Gear shaped:
4 bits per channel expanded `(n << 4) | n` to 8 bits, as in render.c:446-452.

    py -3 tools/generate_pocketgear_assets.py            # header + sheets
    py -3 tools/generate_pocketgear_assets.py --preview  # sheets only

`-3` matters on this machine: a bare `py` picks a Python without Pillow.

The script aborts instead of emitting a bad header when:
  * the palette is not exactly 32 entries, or an RGB565 code repeats,
  * a sprite uses palette index 0, because index 0 IS the transparency code -
    the VDP's own trick - so a sprite blit needs one hole test and no mask,
  * an art row is not the declared width, or a character is not in PALETTE.

The nibble-ladder claim is measured, not asserted from the datasheet: all 16
Game Gear levels stay distinct after 4-bit -> 8-bit -> RGB565 truncation, which
is why the reference can round-trip its CRAM through `pixel[]` losslessly.
"""
import os
import sys

OUT_HEADER = "examples/PocketGearDemo/src/assets_gen.h"
SHEETS = {
    "tiles":  "tmp/pocketgear_tiles_sheet.png",
    "bands":  "tmp/pocketgear_bands_sheet.png",
    "sprites": "tmp/pocketgear_sprites_sheet.png",
    "digits": "tmp/pocketgear_digits_sheet.png",
    "scene":  "tmp/pocketgear_scene_preview.png",
}

# ---- the 32-entry Game Gear palette, ordered by ramp -----------------------
# (char, name, (r4, g4, b4)); the list order IS the index-plane value.
PALETTE = [
    ('k', 'BLACK',     (0, 0, 0)),    # 0: also the transparency code
    ('o', 'OUTLINE',   (2, 2, 3)),
    ('b', 'BLUE_DK',   (3, 5, 9)),
    ('B', 'BLUE',      (4, 7, 12)),
    ('m', 'BLUE_MI',   (6, 9, 14)),
    ('l', 'BLUE_LT',   (8, 11, 15)),
    ('h', 'BLUE_HI',   (11, 13, 15)),
    ('t', 'TEAL_DK',   (2, 7, 7)),
    ('T', 'TEAL',      (3, 9, 9)),
    ('u', 'TEAL_MI',   (5, 11, 11)),
    ('v', 'TEAL_LT',   (8, 13, 13)),
    ('g', 'GREEN_DK',  (2, 6, 2)),
    ('G', 'GREEN',     (3, 8, 3)),
    ('p', 'GREEN_MI',  (5, 11, 4)),
    ('q', 'GREEN_LT',  (7, 13, 6)),
    ('r', 'GREEN_HI',  (10, 15, 9)),
    ('w', 'BROWN_DK',  (6, 4, 2)),
    ('W', 'BROWN',     (9, 6, 3)),
    ('x', 'BROWN_MI',  (11, 8, 4)),
    ('y', 'TAN',       (13, 11, 7)),
    ('e', 'RED_DK',    (9, 1, 3)),
    ('E', 'RED',       (12, 2, 4)),
    ('f', 'RED_LT',    (15, 4, 6)),
    ('i', 'PINK',      (15, 8, 12)),
    ('z', 'GREY_DK',   (5, 5, 6)),
    ('Z', 'GREY',      (8, 8, 9)),
    ('j', 'GREY_MI',   (11, 11, 12)),
    ('n', 'GREY_HI',   (14, 14, 15)),
    ('K', 'WHITE',     (15, 15, 15)),
    ('s', 'SKY_PALE',  (12, 14, 15)),
    ('d', 'GOLD',      (14, 12, 4)),
    ('a', 'SKIN',      (12, 9, 7)),
]
IDX = {ch: i for i, (ch, _, _) in enumerate(PALETTE)}
NAME = {i: nm for i, (_, nm, _) in enumerate(PALETTE)}
CHAR = {i: ch for ch, i in IDX.items()}


def nib_to8(n):
    """Game Gear CRAM expansion: the nibble is replicated into both halves."""
    return (n << 4) | n


def rgb8(nibbles):
    return tuple(nib_to8(v) for v in nibbles)


def c565(nibbles):
    r, g, b = rgb8(nibbles)
    return ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)


PAL565 = [c565(nib) for _, _, nib in PALETTE]
PALRGB = [rgb8(nib) for _, _, nib in PALETTE]


def nibble_ladder():
    """The 16 GG levels as they arrive in RGB565, per channel."""
    return [sorted(set(nib_to8(n) >> w for n in range(16)))
            for w in (3, 2, 3)]  # R5, G6, B5


# ---- index plane -----------------------------------------------------------
class Plane:
    """Palette-index canvas; None is a hole (emitted as index 0).

    wrap=True folds out-of-bounds writes back in, which is what the parallax
    strips need so they tile in x with no seam. Tiles and sprites clip instead,
    so a decoration drawn past row 0 disappears rather than reappearing at the
    bottom of the frame.
    """

    def __init__(self, w, h, fill=None, wrap=False):
        self.w, self.h = w, h
        self.wrap = wrap
        self.d = [[fill for _ in range(w)] for _ in range(h)]

    def set(self, x, y, ch):
        if ch is None:
            return
        i = IDX[ch] if isinstance(ch, str) else ch
        if self.wrap:
            x %= self.w
            y %= self.h
        elif not (0 <= x < self.w and 0 <= y < self.h):
            return
        self.d[y][x] = i

    def get(self, x, y):
        if 0 <= x < self.w and 0 <= y < self.h:
            return self.d[y][x]
        return None

    def erase(self, x, y):
        if 0 <= x < self.w and 0 <= y < self.h:
            self.d[y][x] = None

    def rect(self, x0, y0, w, h, ch):
        for y in range(y0, y0 + h):
            for x in range(x0, x0 + w):
                self.set(x, y, ch)

    def frame(self, x0, y0, w, h, ch):
        self.rect(x0, y0, w, 1, ch)
        self.rect(x0, y0 + h - 1, w, 1, ch)
        for y in range(y0, y0 + h):
            self.set(x0, y, ch)
            self.set(x0 + w - 1, y, ch)

    def hline(self, x0, x1, y, ch):
        for x in range(x0, x1 + 1):
            self.set(x, y, ch)

    def vline(self, x, y0, y1, ch):
        for y in range(y0, y1 + 1):
            self.set(x, y, ch)

    def disc(self, cx, cy, rad, ch):
        """Round fill; |dx|+|dy| reads as a diamond at these sizes."""
        for y in range(cy - rad, cy + rad + 1):
            for x in range(cx - rad, cx + rad + 1):
                dx, dy = x - cx, y - cy
                if dx * dx + dy * dy <= rad * rad + rad * 0.7:
                    self.set(x, y, ch)

    def rows(self, art):
        """Paint literal art strings, '.'/' ' left as already drawn."""
        assert len(art) <= self.h, "%d rows in a %d tall plane" % (len(art), self.h)
        for y, line in enumerate(art):
            assert len(line) == self.w, "row %d is %d chars, want %d: %r" % (
                y, len(line), self.w, line)
            for x, ch in enumerate(line):
                if ch in ". ":
                    continue
                assert ch in IDX, "unknown character %r" % ch
                self.set(x, y, ch)

    def bake(self, holes_as=0):
        out = []
        for y in range(self.h):
            for x in range(self.w):
                v = self.d[y][x]
                out.append(holes_as if v is None else v)
        return out


# ---- 8x8 tiles -------------------------------------------------------------
def tile_backdrop():
    """The VDP border colour: render.c paints the inactive area BACKDROP_COLOR."""
    r = Plane(8, 8)
    r.rect(0, 0, 8, 8, 'k')
    return r


def tile_sky():
    """Air behind the level: one flat colour, on purpose.

    This tile repeats over the ~84 rows the parallax strips leave open, so any
    mark it holds lands on an 8 px lattice and the sky reads as a pattern instead
    of depth - measured on the rendered console frame, where a four-pixel dash
    tile turned the whole background into diagonal gridlock. The gradient and
    the stars live in band_far, which is a 32x24 strip drawn once per scroll and
    never tiled, so it can hold contrast without repeating it.
    """
    r = Plane(8, 8)
    r.rect(0, 0, 8, 8, 'b')
    return r


def tile_stone():
    r = Plane(8, 8)
    r.rect(0, 0, 8, 8, 'Z')
    r.hline(0, 7, 0, 'j')
    r.vline(0, 0, 6, 'j')
    r.hline(0, 7, 7, 'z')
    r.vline(7, 1, 7, 'z')
    for x, y in ((3, 2), (6, 4), (1, 5)):
        r.set(x, y, 'n')
    for x, y in ((2, 3), (5, 1), (4, 6), (7, 3)):
        r.set(x, y, 'z')
    r.set(3, 3, 'o')
    r.set(4, 3, 'o')
    return r


def tile_stone_top():
    """Grass cap in the TOP rows: the walkable plane is the tile's top edge."""
    r = tile_stone()
    r.rect(0, 0, 8, 1, 'q')
    r.rect(0, 1, 8, 1, 'p')
    for x, y in ((1, 0), (4, 0), (7, 0)):
        r.set(x, y, 'r')
    for x, y in ((2, 1), (6, 1)):
        r.set(x, y, 'G')
    r.set(0, 2, 'g')
    r.set(3, 2, 'g')
    r.set(6, 2, 'g')
    return r


def tile_brick():
    """Two courses with offset mortar - the only tile that must read at 1:1."""
    r = Plane(8, 8)
    r.rect(0, 0, 8, 8, 'E')
    for band in (0, 4):
        r.rect(0, band, 8, 1, 'f')
        r.rect(0, band + 3, 8, 1, 'z')
    r.vline(4, 0, 2, 'z')
    r.vline(0, 4, 6, 'z')
    r.vline(2, 4, 6, 'z')
    r.vline(6, 4, 6, 'z')
    for x, y in ((1, 1), (6, 5)):
        r.set(x, y, 'e')
    return r


def tile_metal():
    r = Plane(8, 8)
    r.rect(0, 0, 8, 8, 'Z')
    r.hline(0, 7, 0, 'n')
    r.hline(0, 7, 1, 'K')
    for x in (1, 3, 5, 7):
        r.set(x, 1, 'j')
    r.hline(0, 7, 6, 'z')
    r.hline(0, 7, 7, 'o')
    r.vline(0, 2, 5, 'j')
    return r


def tile_crate():
    r = Plane(8, 8)
    r.rect(0, 0, 8, 8, 'x')
    r.frame(0, 0, 8, 8, 'W')
    for i in range(1, 7):
        r.set(i, i, 'w')
        r.set(7 - i, i, 'w')
    r.set(1, 1, 'y')
    r.set(2, 1, 'y')
    r.set(1, 2, 'y')
    r.set(6, 6, 'w')
    return r


def tile_spike():
    r = Plane(8, 8)
    r.rect(0, 0, 8, 8, 'b')
    for base in (1, 5):
        for y in range(8):
            half = y
            for x in range(base - half, base + half + 1):
                if 0 <= x < 8:
                    r.set(x, 7 - y, 'n' if y < 5 else 'j')
        r.set(base, 7, 'K')
    r.rect(0, 7, 8, 1, 'z')
    return r


def tile_water():
    r = Plane(8, 8)
    r.rect(0, 0, 8, 8, 't')
    r.hline(0, 7, 0, 'u')
    for x in (0, 2, 4, 6):
        r.set(x, 0, 'v')
        r.set(x + 1, 1, 'T')
    for x, y in ((1, 3), (5, 4), (3, 6)):
        r.set(x, y, 'T')
    return r


def tile_ladder():
    r = Plane(8, 8)
    r.rect(0, 0, 8, 8, 'b')
    r.vline(1, 0, 7, 'W')
    r.vline(6, 0, 7, 'W')
    r.hline(1, 6, 2, 'x')
    r.hline(1, 6, 6, 'x')
    r.set(1, 2, 'y')
    r.set(1, 6, 'y')
    return r


def tile_door():
    r = Plane(8, 8)
    r.rect(0, 0, 8, 8, 'Z')
    r.rect(1, 2, 6, 6, 'k')
    r.frame(1, 1, 6, 7, 'j')
    r.set(1, 1, 'n')
    r.set(6, 1, 'n')
    r.rect(2, 3, 4, 4, 'o')
    r.set(5, 5, 'd')
    return r


def tile_pillar():
    r = Plane(8, 8)
    r.rect(0, 0, 8, 8, 'b')
    r.rect(2, 0, 4, 8, 'Z')
    r.vline(2, 0, 7, 'j')
    r.vline(5, 0, 7, 'z')
    for y in (1, 4, 6):
        r.set(3, y, 'n')
    return r


TILES = [
    ("BACKDROP", tile_backdrop), ("SKY", tile_sky),
    ("STONE_TOP", tile_stone_top), ("STONE", tile_stone),
    ("BRICK", tile_brick), ("METAL", tile_metal),
    ("CRATE", tile_crate), ("SPIKE", tile_spike),
    ("WATER", tile_water), ("LADDER", tile_ladder),
    ("DOOR", tile_door), ("PILLAR", tile_pillar),
]


# ---- tileable parallax strips ---------------------------------------------
def band_far():
    """32x24: the sky itself plus a distant ridge, dark at the bottom edge."""
    r = Plane(32, 24, wrap=True)
    for y in range(24):
        if y < 8:
            row = 'b'
        elif y < 14:
            row = 'B'
        else:
            row = 'm'
        r.rect(0, y, 32, 1, row)
    for x, y in ((4, 2), (13, 4), (22, 1), (28, 6), (9, 7)):
        r.set(x, y, 's')
    ridge = [16, 15, 14, 13, 14, 15, 12, 10, 8, 7, 8, 10, 12, 14, 15, 16,
             15, 13, 11, 9, 8, 9, 11, 13, 14, 15, 16, 14, 12, 11, 13, 15]
    for x, top in enumerate(ridge):
        for y in range(top, 24):
            r.set(x, y, 'l' if y == top else ('m' if y < top + 3 else 'B'))
    return r


def band_mid():
    """32x20: teal hills with a lit crest and a few dark gaps between them."""
    r = Plane(32, 20, wrap=True)
    r.rect(0, 0, 32, 20, 't')
    crest = [9, 8, 7, 6, 6, 7, 8, 10, 12, 13, 14, 15, 14, 12, 10, 8,
             7, 6, 7, 9, 11, 13, 14, 15, 14, 12, 10, 8, 7, 7, 8, 9]
    for x, top in enumerate(crest):
        r.set(x, top, 'u')
        for y in range(top + 1, 20):
            r.set(x, y, 'T' if y < top + 4 else 't')
    for x in (11, 12, 24, 25):
        for y in range(15, 20):
            r.set(x, y, 'b')
    for x, top in ((3, 5), (17, 4), (28, 6)):
        for y in range(top, 20):
            r.set(x, y, 'T')
        r.set(x - 1, top + 2, 'T')
        r.set(x + 1, top + 2, 'T')
        r.set(x, top, 'u')
    return r


def band_near():
    """32x16: the near treeline, dark enough to sit behind a 16px hero."""
    r = Plane(32, 16, wrap=True)
    r.rect(0, 0, 32, 16, 'g')
    for x in range(32):
        r.set(x, 0, 'G' if x % 2 else 'g')
    for cx in (3, 12, 21, 29):
        for i in range(6):
            top = 1 + i
            for x in range(cx - i, cx + i + 1):
                r.set(x, 16 - (6 - i) * 2 + 6 - 1 - (5 - i), 'G')
        r.rect(cx - 1, 12, 2, 4, 'w')
        r.set(cx, 10, 'p')
        r.set(cx, 11, 'p')
    for x in (7, 8, 9, 25, 26):
        r.rect(x, 13, 1, 3, 'p')
    r.hline(0, 31, 15, 'g')
    for x in (2, 6, 14, 19, 27, 30):
        r.set(x, 14, 'G')
    return r


BANDS = [("FAR", band_far), ("MID", band_mid), ("NEAR", band_near)]


# ---- sprites ---------------------------------------------------------------
# The run cycle is one body with the limbs moved, not five redrawn pictures:
# that is what keeps the four frames readable as one character. The near leg is
# drawn in the lit blue and the far leg in the dark one, so the two contact
# poses - which would otherwise be the same silhouette mirrored - differ by
# which leg is forward, and the cycle does not read as a two-frame flicker.
RUN_POSE = [
    # (near leg x, far leg x, far lift, near-arm drop, bob)
    (6, 3, 0, 2, 0),   # contact: near leg forward, far leg trailing
    (5, 6, 2, 1, 1),   # passing: support leg under the hips, far leg tucked
    (3, 6, 0, 0, 0),   # contact mirrored: the near leg is now the trailing one
    (5, 4, 2, 1, 1),   # passing mirrored: tuck on the other side
]


def hero_body(r, bob):
    top = 1 + bob
    r.rect(5, top, 6, 5, 'a')            # face
    r.rect(5, top, 6, 2, 'o')            # cap
    r.hline(5, 10, top + 2, 'l')         # goggle band
    r.set(6, top + 2, 'K')
    r.set(7, top + 2, 's')
    r.frame(5, top, 6, 5, 'o')
    r.set(5, top + 2, 'o')
    r.set(10, top + 2, 'o')
    r.set(6, top + 4, 'w')               # mouth line
    r.set(7, top + 4, 'w')


def hero_frame(phase):
    """phase 0..3 = the run cycle, 4 = airborne."""
    r = Plane(16, 16)
    if phase == 4:
        nx, bx, lift, drop, bob = 5, 9, 2, 3, 0
    else:
        nx, bx, lift, drop, bob = RUN_POSE[phase]
    torso_y = 6 + bob
    leg_y = 11 + bob

    # back to front: far arm, far leg, body, near leg, near arm.
    if phase != 4:
        r.rect(3, torso_y + 1 + (2 - drop), 2, 3, 'W')
        r.set(3, torso_y + 3 + (2 - drop), 'a')
    hero_leg(r, bx, leg_y, lift, 'B', 'b', 'z')
    hero_body(r, bob)
    r.rect(4, torso_y, 8, 5, 'E')        # jacket
    r.frame(4, torso_y, 8, 5, 'o')
    r.rect(4, torso_y, 8, 1, 'f')
    r.vline(10, torso_y + 1, torso_y + 3, 'f')
    r.rect(5, torso_y + 3, 6, 1, 'd')    # belt
    r.set(8, torso_y + 3, 'K')
    hero_leg(r, nx, leg_y, 0, 'm', 'B', 'o')
    if phase == 4:
        r.rect(3, torso_y - 3, 2, 3, 'a')   # both arms thrown up
        r.rect(11, torso_y - 3, 2, 3, 'a')
        r.set(3, torso_y - 3, 'o')
        r.set(12, torso_y - 3, 'o')
    else:
        ay = torso_y + 1 + drop
        r.rect(11, ay, 2, 3, 'E')           # near arm: sleeve then hand
        r.rect(11, ay + 2, 2, 1, 'a')
        r.frame(11, ay, 2, 3, 'o')
    return r


def hero_leg(r, x, y, lift, cloth, edge, shoe):
    """One leg; lift shortens it, which is how a tucked knee reads at 16 px."""
    h = 3 - lift
    r.rect(x, y, 3, h, cloth)
    r.vline(x, y, y + h - 1, edge)
    r.rect(x, y + h, 3, 2, shoe)
    r.set(x + 2, y + h + 1, 'z')


def slime(frame):
    """16x12 enemy; frame 1 is the squash, so only the silhouette moves."""
    r = Plane(16, 12)
    if frame == 0:
        body = ((6, 1, 4, 9), (4, 3, 8, 7), (2, 5, 12, 5), (1, 8, 14, 4))
    else:
        body = ((7, 2, 2, 8), (5, 4, 6, 6), (2, 6, 12, 4), (1, 9, 14, 3))
    r.rect(*body[0], 'G')
    r.rect(*body[1], 'G')
    r.rect(*body[2], 'G')
    r.rect(*body[3], 'g')
    r.frame(*body[1], 'o')
    crest = body[1]
    for dx in (1, 3, 5):
        r.set(crest[0] + dx, crest[1], 'r')
    eye_y = body[2][1] + 1
    for ex in (4, 9):
        r.rect(ex, eye_y, 2, 2, 'K')
        r.set(ex + 1, eye_y + 1, 'o')
    mouth_y = body[3][1] - 1
    r.hline(6, 9, mouth_y, 'o')
    r.set(6, mouth_y - 1, 'i')
    return r


def gem():
    r = Plane(8, 8)
    r.rows([
        "...oo...",
        "..ovvo..",
        ".ovvvvo.",
        "ovvKvvvo",
        "ovvvvvvo",
        ".ovvvvo.",
        "..ovvo..",
        "...oo...",
    ])
    return r


def coin():
    r = Plane(8, 8)
    r.disc(3, 3, 4, 'w')
    r.disc(3, 3, 3, 'd')
    r.set(2, 1, 'K')
    r.set(3, 1, 'y')
    r.set(1, 2, 'y')
    r.set(5, 5, 'W')
    r.set(6, 4, 'W')
    return r


def heart():
    r = Plane(8, 8)
    r.rows([
        ".ff..ff.",
        "fKffi.ff",
        "fEEEEEEf",
        "fEEeEEef",
        ".fEEeEf.",
        "..fEEf..",
        "...ff...",
        "........",
    ])
    return r


def spark():
    r = Plane(8, 8)
    r.rows([
        "...K....",
        "..KdK...",
        ".KdddK..",
        "KdddddK.",
        ".KdddK..",
        "..KdK...",
        "...K....",
        "........",
    ])
    return r


def mode_glyph():
    """The dual-chevron LFT+RGT mark drawn on the shell's side buttons.

    Built from row offsets rather than literal art: the two arrows must mirror
    exactly, and a hand-typed 8x8 block is where that kind of symmetry breaks.
    """
    r = Plane(8, 8)
    for y in range(8):
        d = abs(2 * y - 7) // 2          # 3,2,1,0,0,1,2,3 away from the middle
        for x in range(d, 3):
            r.set(x, y, 'n')             # left arrow, apex at the left edge
        for x in range(5, 8 - d):
            r.set(x, y, 'n')             # right arrow, apex at the right edge
    return r


# The console HUD needs numerals, and they have to live in the index plane -
# text drawn on the RGB565 layer would not be resampled by the two display
# modes and would sit outside the LCD. So the digits are art, like everything
# else here: 5x7 one-bit glyphs, inked at runtime with whatever palette index
# the HUD wants. Slot order is '0'..'9', then ':' then '-'.
DIGITS = [
    ('0', [".###.", "#...#", "#...#", "#...#", "#...#", "#...#", ".###."]),
    ('1', ["..#..", ".##..", "..#..", "..#..", "..#..", "..#..", ".###."]),
    ('2', [".###.", "#...#", "....#", "..##.", ".#...", "#....", "#####"]),
    ('3', [".###.", "#...#", "....#", "..##.", "....#", "#...#", ".###."]),
    ('4', ["...#.", "..##.", ".#.#.", "#..#.", "#####", "...#.", "...#."]),
    ('5', ["#####", "#....", "#....", "####.", "....#", "#...#", ".###."]),
    ('6', ["..##.", ".#...", "#....", "####.", "#...#", "#...#", ".###."]),
    ('7', ["#####", "....#", "...#.", "..#..", ".#...", ".#...", ".#..."]),
    ('8', [".###.", "#...#", "#...#", ".###.", "#...#", "#...#", ".###."]),
    ('9', [".###.", "#...#", "#...#", ".####", "....#", "...#.", ".##.."]),
    (':', [".....", "..#..", "..#..", ".....", "..#..", "..#..", "....."]),
    ('-', [".....", ".....", ".....", ".###.", ".....", ".....", "....."]),
]
DIGIT_W = 5
DIGIT_H = 7
DIGIT_ORDER = "".join(ch for ch, _ in DIGITS)


def digit_planes():
    out = []
    for ch, art in DIGITS:
        p = Plane(DIGIT_W, DIGIT_H)
        for y, line in enumerate(art):
            for x, c in enumerate(line):
                if c == '#':
                    p.set(x, y, 1)      # 1 = ink; the HUD substitutes the colour
        out.append((ch, p))
    return out


SPRITES = [
    ("HERO0", lambda: hero_frame(0)), ("HERO1", lambda: hero_frame(1)),
    ("HERO2", lambda: hero_frame(2)), ("HERO3", lambda: hero_frame(3)),
    ("HERO_JUMP", lambda: hero_frame(4)),
    ("SLIME0", lambda: slime(0)), ("SLIME1", lambda: slime(1)),
    ("GEM", gem), ("COIN", coin), ("HEART", heart),
    ("SPARK", spark), ("MODE", mode_glyph),
]


# ---- checks ----------------------------------------------------------------
def check_palette():
    assert len(PALETTE) == 32, "the GG palette is capped at 32 entries"
    assert len(set(PAL565)) == 32, "two GG colours collapse in RGB565"
    ladder = nibble_ladder()
    assert all(len(l) == 16 for l in ladder), \
        "GG nibble levels lost in RGB565: %r" % (ladder,)
    for i, (_, _, nib) in enumerate(PALETTE):
        for v in nib:
            assert 0 <= v <= 15, "entry %d is not a 4-bit triple" % i
    return ladder


def check_planes():
    for name, fn in TILES:
        p = fn()
        assert (p.w, p.h) == (8, 8), "tile %s is %dx%d" % (name, p.w, p.h)
    for name, fn in BANDS:
        p = fn()
        assert None not in [v for row in p.d for v in row], \
            "band %s has holes; strips are opaque backgrounds" % name
    for name, fn in SPRITES:
        p = fn()
        for y in range(p.h):
            for x in range(p.w):
                v = p.d[y][x]
                assert v != 0, ("sprite %s uses index 0 at (%d,%d); 0 is the "
                                "transparency code" % (name, x, y))
    for ch, p in digit_planes():
        assert (p.w, p.h) == (DIGIT_W, DIGIT_H), "digit %r is not 5x7" % ch
        for y in range(p.h):
            for x in range(p.w):
                assert p.d[y][x] in (None, 1), \
                    "digit %r carries a colour index; it is a 1-bit glyph" % ch
    assert len(DIGITS) == 12, "10 digits plus ':' and '-' is 12 slots"


# ---- emit ------------------------------------------------------------------
def emit_array(L, ctype, tag, values, per_line, fmt="0x%02X"):
    L.append("static const %s %s[%d] = {" % (ctype, tag, len(values)))
    for j in range(0, len(values), per_line):
        L.append("  " + ", ".join(fmt % v for v in values[j:j + per_line]) + ",")
    L.append("};\n")


def emit_header():
    check_palette()
    L = ["/* Generated by tools/generate_pocketgear_assets.py - do not edit.\n"
         " *\n"
         " * PocketGearDemo art, in the shape the ESPboy Game Gear reference uses:\n"
         " * one palette byte per pixel, so the 160x144 console frame costs 23,040\n"
         " * bytes instead of the 46,080 an RGB565 frame would (see\n"
         " * reports/espboy-gg-survey/survey.json, native_frame).\n"
         " *\n"
         " * Palette: 32 Game Gear colours, 4 bits per channel expanded (n<<4)|n and\n"
         " * truncated into RGB565. All 16 nibble levels survive that truncation on\n"
         " * every channel (R and B land on 0,2,4..14,17..31; G on 0,4..29,34..63),\n"
         " * so no two GG colours collide here - measured, not assumed, by the\n"
         " * generator. That is why the reference can hold CRAM as two bytes per\n"
         " * colour (render.c:446) and still fill a 565 lookup table.\n"
         " *\n"
         " * Index 0 is the transparency code, exactly like VDP colour 0, so the\n"
         " * sprites carry NO mask: one hole test per pixel and the merge table does\n"
         " * the rest. Tiles and strips are opaque - they paint the background, so\n"
         " * they never use index 0 for a hole either; the backdrop tile paints\n"
         " * index 0 on purpose, that is the border colour.\n"
         " *\n"
         " * Strips tile in x with no seam; the hero's four run frames move only the\n"
         " * limbs, so the cycle reads as one character rather than four drawings.\n"
         " */\n"
         "#ifndef VXPE_POCKETGEAR_ASSETS_GEN_H\n"
         "#define VXPE_POCKETGEAR_ASSETS_GEN_H\n\n"
         "#include <stdint.h>\n"
         "#include <graphics/VxpPalette2D.h>\n\n"
         "#define PG_TILE 8\n"
         "#define PG_PALETTE_N 32\n\n"]

    total = 0
    emit_array(L, "uint16_t", "PG_PAL565", PAL565, 8, "0x%04X")
    L.append("/* Index-plane names, so main.c can say PG_C_SKIN rather than 31. */\n"
             "enum {")
    for i, (_, nm, _) in enumerate(PALETTE):
        L.append("    PG_C_%s = %d," % (nm, i))
    L.append("    PG_NCOLOR = 32\n};\n")
    total += len(PAL565) * 2

    L.append("/* --- 8x8 index tiles, one atlas, cell order = the enum below --- */")
    cells = []
    for name, fn in TILES:
        cells += fn().bake()
    emit_array(L, "uint8_t", "PG_TILE_IX", cells, 16)
    L.append("enum {")
    for i, (name, _) in enumerate(TILES):
        L.append("    PG_T_%s = %d," % (name, i))
    L.append("    PG_N_TILE = %d\n};\n" % len(TILES))
    total += len(cells)

    L.append("/* --- tileable background strips (opaque index planes) --- */")
    for name, fn in BANDS:
        p = fn()
        tag = "PG_BAND_%s" % name
        L.append("#define %s_W %d" % (tag, p.w))
        L.append("#define %s_H %d" % (tag, p.h))
        vals = p.bake()
        emit_array(L, "uint8_t", tag, vals, 16)
        L.append("/* transparent = 0xFF disables the hole test: a strip paints every\n"
                 " * pixel of its rectangle, including the sky above its ridge. */\n"
                 "static const VxpeSpritePal %s_SPR = {\n"
                 "    %s, 0, %d, %d, %d, 0xFF\n};\n" % (tag, tag, p.w, p.h, p.w))
        total += len(vals)

    L.append("/* --- masked-free indexed sprites: index 0 is the hole --- */")
    for name, fn in SPRITES:
        p = fn()
        vals = p.bake()
        L.append("/* %s %dx%d */" % (name, p.w, p.h))
        emit_array(L, "uint8_t", "PG_SP_%s_IX" % name, vals, 16)
        total += len(vals)
    L.append("enum {")
    for i, (name, _) in enumerate(SPRITES):
        L.append("    PG_SP_%s = %d," % (name, i))
    L.append("    PG_N_SPRITE = %d\n};\n" % len(SPRITES))
    L.append("static const VxpeSpritePal PG_SPRITES[PG_N_SPRITE] = {")
    for name, fn in SPRITES:
        p = fn()
        L.append("    { PG_SP_%s_IX, 0, %d, %d, %d, 0 }," % (name, p.w, p.h, p.w))
    L.append("};\n")

    L.append("/* --- HUD digits: 5x7 one-bit glyphs, slot order '0'..'9' ':' '-' ---\n"
             " * The console HUD has to live inside the index plane: text drawn on the\n"
             " * RGB565 layer would skip the resampler and sit outside the LCD, so it\n"
             " * would not show what the two display modes actually do.\n"
             " */")
    vals = []
    for ch, p in digit_planes():
        vals += p.bake(0)
    emit_array(L, "uint8_t", "PG_DIGIT_IX", vals, 16)
    total += len(vals)
    L.append("#define PG_DIGIT_W 5\n#define PG_DIGIT_H 7\n#define PG_DIGIT_ADV 6\n"
             "#define PG_N_DIGIT %d\n" % len(DIGITS))
    L.append("/* PG_DIGIT_SLOT(c): '0'..'9' -> 0..9, ':' -> 10, '-' -> 11, else -1. */\n"
             "#define PG_DIGIT_SLOT(c) ((c) >= '0' && (c) <= '9' ? (c) - '0' : "
             "((c) == ':' ? 10 : ((c) == '-' ? 11 : -1)))\n")

    L.append("/* The merge table's shape, for the record: the reference packs a\n"
             " * sprite-priority bit into the background byte (render.c:70) and\n"
             " * resolves bg/sprite pairs through merge_lut[256][16] (render.c:120). PocketGear\n"
             " * keeps 5 bits of palette index plus one PG_MERGE_SPRITE flag in the\n"
             " * same byte, so the table is 64x32 rather than 256x16.\n"
             " */\n"
             "#define PG_MERGE_SPRITE 0x20\n"
             "#define PG_MERGE_INDEX(v) ((v) & (PG_PALETTE_N - 1))\n")

    L.append("#endif /* VXPE_POCKETGEAR_ASSETS_GEN_H */")

    folder = os.path.dirname(OUT_HEADER)
    if folder:
        os.makedirs(folder, exist_ok=True)
    with open(OUT_HEADER, "w", newline="\n") as f:
        f.write("\n".join(L) + "\n")
    return total


# ---- sheets ----------------------------------------------------------------
HOLE = (34, 30, 46)


def plane_rgb(p, bg=HOLE, ink=None):
    from PIL import Image
    img = Image.new("RGB", (p.w, p.h), bg)
    px = img.load()
    for y in range(p.h):
        for x in range(p.w):
            v = p.d[y][x]
            if v is not None:
                px[x, y] = PALRGB[IDX[ink]] if ink else PALRGB[v]
    return img


def write_sheet(items, path, scale, ink=None):
    from PIL import Image, ImageDraw
    cols = min(len(items), 8)
    rows = (len(items) + cols - 1) // cols
    cw = max(p.w for _, p in items)
    ch = max(p.h for _, p in items)
    sheet = Image.new("RGB", (cols * (cw * scale + 6) + 6,
                              rows * (ch * scale + 16) + 6), (18, 18, 26))
    d = ImageDraw.Draw(sheet)
    for i, (name, p) in enumerate(items):
        img = plane_rgb(p, ink=ink).resize((p.w * scale, p.h * scale),
                                           Image.NEAREST)
        x = 6 + (i % cols) * (cw * scale + 6)
        y = 6 + (i // cols) * (ch * scale + 16)
        sheet.paste(img, (x, y))
        d.text((x, y + p.h * scale + 2), name, fill=(200, 205, 220))
    folder = os.path.dirname(path)
    if folder:
        os.makedirs(folder, exist_ok=True)
    sheet.save(path)
    print("sheet ->", path, sheet.size, "(%d items)" % len(items))


def write_scene(path):
    """One 160x144 console frame at 1:1, then shown in every LCD mode.

    This is the by-eye gate for the transfer: the same source pixels must read
    as a subsampled-plus-blend image in Fullscreen Scaled and as an exact 1:1
    crop in Pixel-Perfect Crop, and the three ESPBOY_Y_OFFSET anchors must
    visibly slide the crop. If the scaled panel and the crop panel come out
    identical, the modes are not actually two different resamplers.
    """
    from PIL import Image, ImageDraw
    src = scene_source()
    panels = [("Fullscreen Scaled", "subsample + blend",
               scale_fullscreen(src)),
              ("Crop Y_OFF 0", "top anchored", scale_crop(src, 0)),
              ("Crop Y_OFF 8", "centred", scale_crop(src, 8)),
              ("Crop Y_OFF 16", "bottom anchored", scale_crop(src, 16))]
    gap, top = 10, 26
    w = src.width + 6 + (128 + gap) * len(panels)
    out = Image.new("RGB", (w, top + max(src.height, 128) + 20), (12, 12, 18))
    d = ImageDraw.Draw(out)
    d.text((2, 4), "source index frame 160x144", fill=(200, 205, 220))
    d.text((2, 14), "one byte per pixel", fill=(140, 145, 160))
    out.paste(src, (2, top))
    x = 2 + src.width + 6
    for label, sub, img in panels:
        d.text((x, 4), label, fill=(200, 205, 220))
        d.text((x, 14), sub, fill=(140, 145, 160))
        out.paste(img, (x, top))
        x += 128 + gap
    d.text((2, top + 148),
           "scaled resamples 160->128 and 144->128 (every 5th column dropped); "
           "crop cuts 16 columns each side and 16 rows total, no resampling",
           fill=(150, 155, 170))
    folder = os.path.dirname(path)
    if folder:
        os.makedirs(folder, exist_ok=True)
    out.save(path)
    print("scene ->", path, out.size, "(%d panels)" % (len(panels) + 1))


def scale_fullscreen(src):
    """The reference's scaled mode, in visible-window coordinates.

    render.c:143 is `scale_x_lut[i] = 48 + (i * 160) / 128` and :149 is
    `gg_line = 24 + (i * 144) / 128`. Those are indices into the VDP's
    256-pixel / 192-line internal buffer (render.c:52), where 48 is where the
    Game Gear's 160 visible columns start and 24 the first visible row - not
    offsets inside the 160x144 picture. Here the source already IS the visible
    window, so the same resampler is (i*160)/128 and (i*144)/128.

    Horizontal gets the two-tap blend, vertical is a pure subsample - the
    survey measures 128 of 160 columns kept and 128 of 144 rows kept, with 32
    columns needing the blend because their neighbour was dropped. The blend is
    the floor mean; the C side uses the 0xF7DE integer identity, which the
    survey proves is exact for that mean in native RGB565 order.
    """
    from PIL import Image
    w, h = src.size
    px = src.load()
    out = Image.new("RGB", (128, 128), (0, 0, 0))
    op = out.load()
    for j in range(128):
        sy = (j * h) // 128
        for i in range(128):
            sx = (i * w) // 128
            c1 = px[sx, sy]
            c2 = px[min(sx + 1, w - 1), sy]
            op[i, j] = c1 if c1 == c2 else tuple((a + b) // 2
                                                 for a, b in zip(c1, c2))
    return out


def scale_crop(src, y_offset=8):
    """The reference's crop mode: rows 24+offset, column 64 of the line buffer.

    VDP_START_LINE is 24 + offset with offset in {0, 8, 16}, and the crop reads
    `&internal_buffer[64]` (render.c:286), which is 16 columns past the visible
    window's start - so the picture loses 16 columns on each side and 16 rows
    in total, at 1:1 with no resampling. That is the whole point of the mode.
    """
    return src.crop((16, y_offset, 16 + 128, y_offset + 128))


SRC_CACHE = {}


def scene_source():
    return SRC_CACHE["scene"]


def main():
    check_palette()
    check_planes()
    tiles = [(n, f()) for n, f in TILES]
    bands = [(n, f()) for n, f in BANDS]
    sprites = [(n, f()) for n, f in SPRITES]

    if "--preview" not in sys.argv:
        total = emit_header()
        ladder = nibble_ladder()
        print("header -> %s" % OUT_HEADER)
        print("  palette %d entries = %d B of RGB565; nibble levels kept per "
              "channel R/G/B = %d/%d/%d"
              % (len(PAL565), len(PAL565) * 2,
                 len(ladder[0]), len(ladder[1]), len(ladder[2])))
        print("  tiles %d x 8x8 = %d B" % (len(tiles), len(tiles) * 64))
        for n, p in bands:
            print("  strip %-4s %3dx%-2d = %5d B (tiles in x, opaque)"
                  % (n, p.w, p.h, p.w * p.h))
        print("  sprites %d = %d B index planes, no mask (index 0 is the hole)"
              % (len(sprites), sum(p.w * p.h for _, p in sprites)))
        print("  HUD digits %d x %dx%d = %d B (1-bit: the HUD inks the colour)"
              % (len(DIGITS), DIGIT_W, DIGIT_H,
                 len(DIGITS) * DIGIT_W * DIGIT_H))
        print("  total const %d B" % total)
        print("  console frame 160x144: %d B as an index plane vs %d B in "
              "RGB565 (saves %d B)"
              % (160 * 144, 160 * 144 * 2, 160 * 144))

    write_sheet(tiles, SHEETS["tiles"], scale=6)
    write_sheet(bands, SHEETS["bands"], scale=3)
    write_sheet(sprites, SHEETS["sprites"], scale=5)
    write_sheet(digit_planes(), SHEETS["digits"], scale=6, ink='K')

    from PIL import Image
    tmp = "tmp/_pocketgear_source.png"
    write_scene_to(tmp)
    SRC_CACHE["scene"] = Image.open(tmp).convert("RGB")
    write_scene(SHEETS["scene"])


SCENE_W, SCENE_H = 160, 144


def build_console_frame():
    """Composite the demo's level into one 160x144 RGB image, 1:1 with the art."""
    from PIL import Image
    frame = Image.new("RGB", (SCENE_W, SCENE_H), PALRGB[0])
    px = frame.load()
    far, mid, near = band_far(), band_mid(), band_near()

    def blit_plane(p, ox, oy, opaque=False, bg=None, ink=None):
        for y in range(p.h):
            for x in range(p.w):
                v = p.d[y][x]
                dx, dy = ox + x, oy + y
                if not (0 <= dx < SCENE_W and 0 <= dy < SCENE_H):
                    continue
                if v is None:
                    if opaque:
                        px[dx, dy] = bg
                    continue
                px[dx, dy] = PALRGB[IDX[ink] if ink else v]

    sky = PALRGB[IDX['b']]
    for ox in range(0, SCENE_W, far.w):
        blit_plane(far, ox, 6, True, sky)
    for ox in range(0, SCENE_W, mid.w):
        blit_plane(mid, ox, 44, True, sky)
    for ox in range(0, SCENE_W, near.w):
        blit_plane(near, ox, 74, True, sky)

    tiles = {n: f() for n, f in TILES}
    surface = 112
    for col in range(SCENE_W // 8 + 1):
        x = col * 8
        top = tiles["SPIKE"] if col % 5 == 3 else tiles["STONE_TOP"]
        blit_plane(top, x, surface, True, sky)
        for y in range(surface + 8, SCENE_H, 8):
            body = tiles["CRATE"] if (col % 5 == 1 and y == surface + 8) \
                else tiles["STONE"]
            blit_plane(body, x, y, True, sky)
    for x in (24, 64, 96):
        blit_plane(tiles["LADDER"], x, surface - 8, True, sky)
    blit_plane(tiles["DOOR"], 120, surface - 24, True, sky)

    blit_plane(hero_frame(1), 18, surface - 16)
    blit_plane(slime(0), 58, surface - 12)
    blit_plane(gem(), 84, surface - 22)
    blit_plane(coin(), 108, surface - 30)
    blit_plane(heart(), 2, 2)
    blit_plane(heart(), 11, 2)
    blit_plane(mode_glyph(), 150, 2)

    digits = dict(digit_planes())

    def hud_text(s, ox, oy, ink):
        for k, c in enumerate(s):
            blit_plane(digits[c], ox + k * 6, oy, ink=ink)

    hud_text("9:30", 62, 2, 'd')
    hud_text("12400", 112, 2, 'K')
    return frame


def write_scene_to(path):
    build_console_frame().save(path)


if __name__ == "__main__":
    sys.exit(main())
