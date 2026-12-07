#!/usr/bin/env python3
"""Generate PixeloramaLab's palette, character atlas, scene strip, blend layer and dither matrix.

The sample exists to drive the seven Pixelorama-derived core modules
(VxpBlend2D, VxpDitherPattern, VxpToneMap2D, VxpPosterize2D, VxpOutline2D,
VxpReplace2D, VxpAnim2D) from a device build, so every asset here is authored in
the two storage forms those modules read:

  * an INDEX PLANE (one palette byte per pixel) with a 1-bit MSB-first mask,
    which is what VxpPalette2D, vxpe2d_blend_rect_pal, vxpe2d_blit_outline_pal,
    vxpe_pal_replace_index_rect and vxpe_pal_gradient_map_rect consume;
  * the same art expanded to RGB565, which is what vxpe2d_blend_rect,
    vxpe2d_gradient_map_rect, vxpe2d_replace_color_rect and the 565 outline
    paths consume.

Both forms come out of ONE index plane, so "the same art stored as indices and
as RGB565 is the same picture" is a property of the generator, and main.c
re-checks it on device.

Header emission is stdlib-only and deterministic; a sha256 over the emitted
const bytes is printed and written into the header, so a docs figure can cite
the artifact that produced it.

    .venv/Scripts/python.exe tools/generate_pixeloramalab_assets.py
    .venv/Scripts/python.exe tools/generate_pixeloramalab_assets.py --preview

The script aborts instead of emitting a bad header when:
  * the palette is not exactly 32 entries, or two entries collide in RGB565,
  * a sprite frame or the scene strip's opaque plane paints index 0 (the hole),
  * two of the twelve frames are the same bake, so a tag toggle would not be
    visible,
  * the grey ladder loses a level, or the scene strip loses luma spread, under
    the core's own widen5/widen6 + Rec.709 law,
  * the authored dither matrix is not a permutation of its level range,
  * an art row is not the declared width, or a character is not in PALETTE.
"""
import hashlib
import math
import os
import sys

OUT_HEADER = "examples/PixeloramaLab/src/assets_lab.h"
SHEETS = {
    "atlas": "tmp/pixeloramalab_atlas_sheet.png",
    "strip": "tmp/pixeloramalab_strip_sheet.png",
    "layer": "tmp/pixeloramalab_layer_sheet.png",
}

FW, FH, NFRAME = 24, 24, 12
ATLAS_W = FW * NFRAME          # 288 - frames side by side, one stride
STRIP_W, STRIP_H = 96, 32
LAYER_W, LAYER_H = 64, 48

# ---- the 32-entry lab palette ---------------------------------------------
# (char, name, (r8, g8, b8)); the list order IS the index-plane value and
# index 0 is the hole, so no sprite frame may paint it.
PALETTE = [
    ('.', 'HOLE',     (0, 0, 0)),       # 0: the transparency code
    ('o', 'OUTLINE',  (24, 26, 40)),    # 1
    ('b', 'BLUE_DK',  (28, 52, 104)),
    ('B', 'BLUE',     (48, 92, 168)),
    ('m', 'BLUE_MI',  (88, 140, 212)),
    ('l', 'BLUE_LT',  (150, 190, 236)),
    ('t', 'TEAL_DK',  (20, 72, 78)),
    ('T', 'TEAL',     (38, 120, 128)),
    ('u', 'TEAL_LT',  (84, 180, 186)),
    ('g', 'GREEN_DK', (26, 64, 32)),
    ('G', 'GREEN',    (48, 110, 52)),
    ('p', 'GREEN_MI', (96, 166, 72)),
    ('q', 'GREEN_LT', (152, 208, 104)),
    ('r', 'RED_DK',   (110, 26, 34)),
    ('R', 'RED',      (180, 44, 52)),
    ('f', 'RED_LT',   (232, 88, 84)),
    ('w', 'BROWN_DK', (74, 58, 40)),
    ('W', 'BROWN',    (126, 96, 58)),
    ('y', 'BROWN_LT', (176, 140, 88)),
    ('d', 'GOLD',     (206, 168, 52)),
    ('D', 'GOLD_LT',  (244, 222, 120)),
    ('s', 'GREY_DK',  (52, 54, 66)),
    ('S', 'GREY',     (104, 108, 122)),
    ('j', 'GREY_MI',  (156, 160, 174)),
    ('n', 'GREY_HI',  (210, 214, 226)),
    ('K', 'WHITE',    (250, 250, 252)),
    ('v', 'MAG_DK',   (150, 40, 140)),
    ('V', 'MAGENTA',  (226, 90, 206)),
    ('c', 'CYAN',     (40, 170, 200)),
    ('a', 'SKIN',     (248, 206, 176)),
    ('z', 'SHADOW',   (16, 18, 28)),
    ('h', 'MINT',     (122, 214, 190)),
]
IDX = {ch: i for i, (ch, _, _) in enumerate(PALETTE)}


def c565(rgb):
    r, g, b = rgb
    return ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)


PAL565 = [c565(rgb) for _, _, rgb in PALETTE]
PALRGB = [rgb for _, _, rgb in PALETTE]


def widen5(code):
    """VxpToneMap2D.cpp:11 - round-to-nearest 5-bit -> 8-bit."""
    return (code * 255 + 15) // 31


def widen6(code):
    """VxpToneMap2D.cpp:15 - the same for the 6-bit green field."""
    return (code * 255 + 31) // 63


def luma565(color):
    """The core's own Rec.709 integer luma, weights and rounding included."""
    r = widen5((color >> 11) & 31)
    g = widen6((color >> 5) & 63)
    b = widen5(color & 31)
    return (55 * r + 183 * g + 18 * b + 128) >> 8


# ---- index canvas ---------------------------------------------------------
class Plane:
    """Palette-index canvas; None is a hole (baked as index 0).

    wrap=True folds out-of-bounds writes back in, which the blend layer needs so
    its pool has no seam against its own edge; sprites and the scene strip clip
    instead, so a stray mark disappears rather than reappearing on the far side.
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
        for y in range(cy - rad, cy + rad + 1):
            for x in range(cx - rad, cx + rad + 1):
                dx, dy = x - cx, y - cy
                if dx * dx + dy * dy <= rad * rad + rad * 3 // 4:
                    self.set(x, y, ch)

    def bake(self, holes_as=0):
        return [holes_as if v is None else v
                for row in self.d for v in row]

    def to565(self):
        """Expand through the palette, hole included, so the RGB565 twin of an
        indexed asset is the same picture rather than a second drawing."""
        return [PAL565[0 if v is None else v]
                for row in self.d for v in row]

    def mask_bits(self):
        """1-bit MSB-first visibility mask, row pitch = self.w bits - the exact
        law mask_visible() in VxpRender2D.cpp:54 applies."""
        bits = [0 if v is None else 1 for row in self.d for v in row]
        return pack_bits(bits)


def pack_bits(bits):
    out = []
    for i in range(0, len(bits), 8):
        byte = 0
        for k in range(8):
            if i + k < len(bits) and bits[i + k]:
                byte |= 0x80 >> k
        out.append(byte)
    return out


# ---- the character: a 24x24 prism golem -----------------------------------
# Twelve frames in three tagged regions, one body with the limbs moved:
#   idle    0..3  - breathing bob, feet planted
#   walk    4..9  - six distinct poses: two contacts, two passes, two reaches
#   attack 10..11 - wind-up with the arm cocked, then the thrust with a flash
# Near limbs are lit and far limbs are dark, so a mirrored pose is not the same
# silhouette and the cycle does not read as a two-frame flicker.
IDLE_BOB = [0, -1, 0, 1]
# (near leg x, far leg x, far lift, near-arm drop, bob)
WALK_POSE = [
    (7, 3, 0, 2, 0),    # contact: near leg forward, far leg trailing
    (6, 5, 2, 1, 1),    # passing: support leg under the hips, far knee tucked
    (4, 7, 0, 0, 0),    # contact mirrored: the far leg is now the leading one
    (4, 7, 1, 3, 0),    # mid-swing: far leg low, both arms wound
    (5, 6, 2, 2, 1),    # passing mirrored: tuck on the other side
    (7, 3, 1, 0, 0),    # pre-contact: near leg reaching, far leg still down
]


def golem_head(r, top):
    """Crystal head: a faceted hexagon in three blues plus a lit mint eye row."""
    r.rect(8, top + 0, 8, 1, 'o')
    r.rect(7, top + 1, 10, 1, 'b')
    r.rect(6, top + 2, 12, 3, 'B')
    r.rect(6, top + 5, 12, 2, 'b')
    r.rect(7, top + 7, 10, 1, 'o')
    r.vline(6, top + 2, top + 5, 'o')
    r.vline(17, top + 2, top + 5, 'o')
    r.rect(8, top + 3, 3, 1, 'm')        # lit facet
    r.set(9, top + 2, 'l')
    r.set(10, top + 2, 'm')
    for x in (8, 9, 14, 15):             # eyes: mint over white
        r.set(x, top + 4, 'h')
        r.set(x, top + 5, 'K')


def golem_torso(r, ty):
    r.rect(6, ty, 12, 7, 'T')
    r.frame(6, ty, 12, 7, 'o')
    r.rect(7, ty + 1, 10, 1, 'u')        # lit chest band
    r.rect(7, ty + 5, 10, 1, 't')        # shadowed belly
    r.rect(10, ty + 2, 4, 3, 'b')        # core socket
    r.rect(11, ty + 3, 2, 1, 'd')        # core gem
    r.set(11, ty + 2, 'D')
    r.set(12, ty + 2, 'D')
    r.set(8, ty + 3, 'S')
    r.set(15, ty + 3, 'S')


def golem_leg(r, x, y, lift, cloth, edge, boot):
    """One leg; lift shortens it, which is how a tucked knee reads at 24 px."""
    h = 4 - lift
    r.rect(x, y, 4, h, cloth)
    r.vline(x, y, y + h - 1, edge)
    r.vline(x + 3, y, y + h - 1, edge)
    r.rect(x, y + h, 4, 2, boot)
    r.rect(x, y + h + 1, 4, 1, 'o')


def golem_arm(r, x, y, drop, sleeve, edge, fist):
    r.rect(x, y + drop, 3, 4, sleeve)
    r.vline(x, y + drop, y + drop + 3, edge)
    r.rect(x, y + drop + 4, 3, 2, fist)
    r.rect(x, y + drop + 5, 3, 1, 'o')


def golem_frame(i):
    r = Plane(FW, FH)
    if i < 4:                                       # idle: breathing
        bob = IDLE_BOB[i]
        ty, ly = 9 + bob, 16 + bob
        drop = 1 if i == 2 else 2                   # frame 2 sways its arms
        golem_head(r, 1 + bob)
        golem_torso(r, ty)
        golem_leg(r, 7, ly, 0, 'B', 'o', 'S')
        golem_leg(r, 13, ly, 0, 'm', 'o', 'j')
        golem_arm(r, 3, ty + 1, drop, 'T', 'o', 'S')
        golem_arm(r, 18, ty + 1, drop, 'u', 'o', 'j')
        if i == 3:                                  # frame 3 blinks
            for x in (8, 9, 14, 15):
                r.set(x, 1 + bob + 4, 'b')
                r.set(x, 1 + bob + 5, 'm')
    elif i < 10:                                    # walk: six poses
        nx, bx, lift, drop, bob = WALK_POSE[i - 4]
        ty, ly = 9 + bob, 16 + bob
        golem_head(r, 1 + bob)
        golem_torso(r, ty)
        golem_arm(r, 3, ty + 1, 2 + drop, 'T', 'o', 'S')
        golem_leg(r, bx, ly, lift, 'B', 'o', 'S')
        golem_arm(r, 18, ty + 1, max(0, 2 - drop), 'u', 'o', 'j')
        golem_leg(r, nx, ly, 0, 'm', 'o', 'j')
    elif i == 10:                                   # attack: wind-up
        ty, ly = 9, 16
        golem_head(r, 0)
        golem_torso(r, ty)
        golem_leg(r, 6, ly, 0, 'B', 'o', 'S')
        golem_leg(r, 14, ly, 1, 'm', 'o', 'j')
        r.rect(2, ty - 4, 5, 4, 'T')                # arm cocked back and up
        r.rect(2, ty - 1, 5, 2, 'S')
        r.vline(2, ty - 4, ty - 1, 'o')
        r.set(1, ty - 3, 'h')                       # charge sparks
        r.set(2, ty - 6, 'K')
        r.set(4, ty - 5, 'h')
        golem_arm(r, 18, ty + 1, 0, 'u', 'o', 'j')
    else:                                           # attack: thrust + flash
        ty, ly = 9, 16
        golem_head(r, 0)
        golem_torso(r, ty)
        golem_leg(r, 5, ly, 0, 'B', 'o', 'S')
        golem_leg(r, 14, ly, 1, 'm', 'o', 'j')
        r.rect(3, ty, 5, 3, 'T')                    # arm thrown forward
        r.rect(1, ty, 4, 3, 'S')
        r.hline(0, 6, ty + 3, 'o')                  # the fist's under-shadow
        r.rect(0, ty - 1, 3, 1, 'D')                # flash
        r.rect(0, ty + 1, 2, 2, 'd')
        r.set(3, ty - 2, 'K')
        r.set(22, ty - 3, 'h')
        r.set(21, ty + 5, 'h')
        golem_arm(r, 18, ty + 1, 3, 'u', 'o', 'j')
    return r


# ---- the scene strip: 96x32, shared by modules C and E ---------------------
def scene_strip():
    """One small picture with everything those two effects read on.

    Four sky tones, a teal ridge and three foliage greens give the gradient map
    a luma spread wide enough to fold; the foliage mass is a chromatic region
    the tolerance recolour can grab without eating the ground; a gold lamp on a
    grey pillar and an eight-swatch ladder at the top are what the posteriser
    bands. Built in INDEX space first, so its RGB565 twin is derived.
    """
    r = Plane(STRIP_W, STRIP_H)
    for y in range(STRIP_H):
        sky = 'l' if y < 5 else ('m' if y < 9 else ('B' if y < 13 else 'b'))
        r.rect(0, y, STRIP_W, 1, sky)
    ridge = [13, 13, 12, 11, 12, 13, 14, 15, 14, 12, 11, 10, 11, 13, 14, 15,
             15, 14, 12, 11, 12, 13, 14, 15, 14, 12, 11, 13, 14, 15] * 4
    for x, top in enumerate(ridge[:STRIP_W]):
        for y in range(top, 20):
            r.set(x, y, 't' if y == top else ('T' if y < top + 3 else 'u'))
    for cx, rad in ((14, 8), (34, 10), (60, 9), (84, 7)):
        r.disc(cx, 21, rad, 'G')
        r.disc(cx - 2, 19, max(1, rad - 4), 'p')
        r.disc(cx + 3, 24, max(1, rad - 5), 'g')
    for x in range(STRIP_W):                        # horizon under the mass
        if r.get(x, 25) is None:
            r.set(x, 25, 'g')
    r.rect(0, 26, STRIP_W, 2, 'y')                  # three ground bands
    r.rect(0, 28, STRIP_W, 2, 'W')
    r.rect(0, 30, STRIP_W, 2, 'w')
    for x in range(2, STRIP_W, 7):
        r.set(x, 27, 'W')
        r.set(x + 3, 29, 'w')
    r.rect(72, 12, 2, 14, 'S')                      # lamp post
    r.vline(72, 12, 25, 'j')
    r.rect(70, 9, 6, 4, 'D')
    r.frame(70, 9, 6, 4, 'd')
    r.set(72, 10, 'K')
    for k in range(8):                              # the posteriser ladder
        ch = ('K', 'n', 'j', 'S', 's', 'B', 'w', 'z')[k]
        r.rect(2 + k * 3, 1, 3, 3, ch)
    return r


# ---- the blend layer: 64x48 light pool with a circular hole mask -----------
def blend_layer():
    """A soft two-tone pool - the shape a game actually composites as a layer.

    The colour is a diagonal cyan-to-gold gradient with a luma falloff at the
    rim and a hot core, so a blend mode has hue, value and a clip to work
    against; the mask is a disc, so the same bytes also exercise the masked form
    of every entry point. All closed-form integer maths - no noise, no float, so
    the header is reproducible from this script alone.
    """
    r = Plane(LAYER_W, LAYER_H, wrap=True)
    cx, cy, rad = LAYER_W // 2, LAYER_H // 2, 21
    for y in range(LAYER_H):
        for x in range(LAYER_W):
            dx, dy = x - cx, y - cy
            d = math.isqrt(dx * dx + dy * dy)
            if d > rad:
                continue
            t = (x + y) * 255 // (LAYER_W + LAYER_H - 2)
            if d > rad - 3:
                ch = 'V' if t < 128 else 'c'
            elif d > rad - 7:
                ch = 'v' if t < 128 else 't'
            elif t < 64:
                ch = 'c'
            elif t < 128:
                ch = 'u'
            elif t < 192:
                ch = 'h'
            else:
                ch = 'D'
            if d > rad - 10 and ch in ('c', 'u'):
                ch = 'T'
            r.set(x, y, ch)
    r.disc(cx, cy, 6, 'K')                          # the hot core
    r.disc(cx, cy, 3, 'a')
    return r


# ---- authored dither matrix: an 8x8 diagonal line screen -------------------
def line_screen():
    """A non-Bayer artist matrix, which is what makes module B's library open.

    Pixelorama preloads bayer{2,4,8,16} and then appends anything found in
    user://dither_matrices, so the engine must accept a table that is not raw
    Bayer. This is a diagonal screen: rank(x,y) = ((x+2y) mod 8)*8 + ((x-y) mod
    8), a bijection because 3 is invertible mod 8, and the threshold is rank*4 -
    all 64 cells distinct, stepping dark to light along a 45-degree line rather
    than as a cluster.
    """
    cells = [0] * 64
    for y in range(8):
        for x in range(8):
            rank = ((x + 2 * y) % 8) * 8 + ((x - y) % 8)
            cells[rank] = rank * 4
    return cells


def grey_ladder(n):
    return [c565(((k * 255) // (n - 1),) * 3) for k in range(n)]


# ---- checks -----------------------------------------------------------------
def check_palette():
    assert len(PALETTE) == 32, "the lab palette is capped at 32 entries"
    assert len(set(PAL565)) == 32, "two lab colours collapse in RGB565"
    for i, (_, _, rgb) in enumerate(PALETTE):
        for v in rgb:
            assert 0 <= v <= 255, "entry %d is not an 8-bit triple" % i
    assert PAL565[0] == 0, "index 0 must bake to black, it is the hole"


def check_ladder(n=24):
    lad = grey_ladder(n)
    lum = [luma565(c) for c in lad]
    assert len(set(lum)) == n, "the grey ladder lost a luma level in 565"
    assert lum == sorted(lum), "the grey ladder is not monotone in luma"
    return lad


def check_frames():
    frames = [golem_frame(i) for i in range(NFRAME)]
    for i, p in enumerate(frames):
        assert (p.w, p.h) == (FW, FH), "frame %d is %dx%d" % (i, p.w, p.h)
        painted = [v for row in p.d for v in row if v is not None]
        assert 0 not in painted, (
            "frame %d inks index 0; 0 is the hole, so that pixel would punch "
            "itself out instead of drawing black" % i)
        used = {v for row in p.d for v in row if v is not None}
        assert len(used) >= 8, "frame %d uses %d colours; too few to blend" % (
            i, len(used))
    bakes = {tuple(p.bake()) for p in frames}
    assert len(bakes) == NFRAME, (
        "two frames bake identically: a tag or mode change would not be "
        "visible on screen, so the frame hash could not attribute it")
    return frames


def check_strip():
    p = scene_strip()
    flat = p.bake()
    assert 0 not in flat, "the scene strip is opaque; index 0 would punch holes"
    used = sorted(set(flat))
    lum = sorted({luma565(PAL565[i]) for i in used})
    assert len(used) >= 14, "the strip needs a wide colour spread, has %d" % len(used)
    assert len(lum) >= 12, "the strip's gradient map would have nothing to fold"
    return p, used


def check_layer():
    p = blend_layer()
    holes = sum(1 for v in p.bake() if v == 0)
    assert 0 < holes < p.w * p.h, "the layer needs both body and hole"
    used = {v for v in p.bake() if v != 0}
    assert len(used) >= 6, "the layer needs hue AND value spread"
    return p


def check_screen():
    cells = line_screen()
    assert len(cells) == 64, "the authored matrix is 8x8"
    assert sorted(cells) == [v * 4 for v in range(64)], \
        "the authored matrix is not a permutation of its level range"
    return cells


# ---- emit -------------------------------------------------------------------
def emit_array(L, ctype, tag, values, per_line, fmt="0x%02X"):
    L.append("static const %s %s[%d] = {" % (ctype, tag, len(values)))
    for j in range(0, len(values), per_line):
        L.append("  " + ", ".join(fmt % v for v in values[j:j + per_line]) + ",")
    L.append("};\n")


def emit_header(checksum_hex):
    check_palette()
    frames = check_frames()
    strip, _ = check_strip()
    layer = check_layer()
    cells = check_screen()
    ladder = check_ladder()

    atlas_ix, atlas_rgb, frame_mask = [], [], []
    atlas_body = []
    for p in frames:
        atlas_ix += p.bake()
        atlas_rgb += p.to565()
        frame_mask += p.mask_bits()
    for y in range(FH):
        for x in range(ATLAS_W):
            f, lx = divmod(x, FW)
            atlas_body.append(0 if frames[f].d[y][lx] is None else 1)
    atlas_mask = pack_bits(atlas_body)

    strip_ix, strip_rgb = strip.bake(), strip.to565()
    layer_ix, layer_rgb, layer_mask = layer.bake(), layer.to565(), layer.mask_bits()

    L = []
    digest = hashlib.sha256()

    def const(ctype, tag, values, fmt="0x%02X"):
        emit_array(L, ctype, tag, values, 16 if fmt == "0x%02X" else 8, fmt)
        for v in values:
            digest.update((v & 0xFF).to_bytes(1, "little"))
            if fmt != "0x%02X":
                digest.update(((v >> 8) & 0xFF).to_bytes(1, "little"))

    L.append("""/* Generated by tools/generate_pixeloramalab_assets.py - do not edit.
 *
 * PixeloramaLab art, in the two storage forms the seven Pixelorama core modules
 * read. Every RGB565 array below is the palette expansion of an index plane in
 * this same file, so a module that only accepts 565 and one that only accepts
 * indices are looking at the same picture - that identity is the generator's
 * job, and PixeloramaLab re-checks it on device before it draws a frame.
 *
 * Index 0 is the hole, exactly like Pixelorama's own indexed format (R8, index
 * zero transparent), so the golem frames and the blend layer need one hole test
 * and the scene strip - which paints a background - never uses it.
 *
 * Character: 12 frames of one 24x24 body with the limbs moved, in three tagged
 * regions (idle 0..3, walk 4..9, attack 10..11), so a tag toggle visibly changes
 * the animation rather than the art. Scene strip: 96x32 with at least twelve
 * distinct Rec.709 lumas for the gradient map and a chromatic foliage mass for
 * the tolerance recolour. Layer: a 64x48 light pool with a disc mask.
 *
 * const-bytes sha256 = %s
 */
#ifndef VXPE_PIXELORAMALAB_ASSETS_H
#define VXPE_PIXELORAMALAB_ASSETS_H

#include <stdint.h>

#include <graphics/VxpDitherPattern.h>
#include <graphics/VxpPalette2D.h>
#include <graphics/VxpRender2D.h>
#include <graphics/VxpAnim2D.h>
#include <graphics/VxpToneMap2D.h>

#define LAB_FW %d
#define LAB_FH %d
#define LAB_NFRAME %d
#define LAB_ATLAS_W %d
#define LAB_STRIP_W %d
#define LAB_STRIP_H %d
#define LAB_LAYER_W %d
#define LAB_LAYER_H %d
#define LAB_PALETTE_N 32
#define LAB_RAMP_N 6
""" % (checksum_hex, FW, FH, NFRAME, ATLAS_W, STRIP_W, STRIP_H, LAYER_W, LAYER_H))

    L.append("/* --- 32-entry palette; index 0 is the hole --- */")
    const("uint16_t", "LAB_PAL565", PAL565, "0x%04X")
    L.append("enum {")
    for i, (_, nm, _) in enumerate(PALETTE):
        L.append("    LAB_C_%s = %d," % (nm, i))
    L.append("    LAB_NCOLOR = 32\n};\n")

    L.append("/* --- character atlas: 12 frames x 24x24, frames side by side --- */")
    const("uint8_t", "LAB_ATLAS_IX", atlas_ix)
    const("uint8_t", "LAB_ATLAS_MASK", atlas_mask)
    const("uint8_t", "LAB_FRAME_MASK", frame_mask)
    const("uint16_t", "LAB_ATLAS_RGB", atlas_rgb, "0x%04X")
    L.append("/* The atlas form is what the crop-capable paths read: vxpe2d_blit\n"
             " * with a per-frame src rect, vxpe_pal_blit, and VxpAnim2D, whose\n"
             " * clip frame rects index into this one sprite. mask_visible() takes\n"
             " * the row pitch from sprite->width, so width == stride here. */\n"
             "static const VxpeSpritePal LAB_ATLAS_SPR = {\n"
             "    LAB_ATLAS_IX, LAB_ATLAS_MASK, %d, %d, %d, 0\n};\n"
             % (ATLAS_W, FH, ATLAS_W))
    L.append("static const VxpeSprite565 LAB_ATLAS_SPR565 = {\n"
             "    LAB_ATLAS_RGB, LAB_ATLAS_MASK, %d, %d, %d, 0\n};\n"
             % (ATLAS_W, FH, ATLAS_W))
    L.append("/* VxpOutline2D takes no source crop on purpose - a crop edge would\n"
             " * grow a ring in the middle of the art - so the outline and shadow\n"
             " * paths read per-frame views: the pixel pointer walks into the same\n"
             " * atlas with its stride, and each frame carries its own mask at the\n"
             " * 24-bit row pitch the mask law needs. */")
    L.append("static const VxpeSprite565 LAB_FRAME_SPR[%d] = {" % NFRAME)
    for f in range(NFRAME):
        L.append("    { LAB_ATLAS_RGB + %d, LAB_FRAME_MASK + %d, %d, %d, %d, 0 },"
                 % (f * FW, f * FW * FH // 8, FW, FH, ATLAS_W))
    L.append("};\n")
    L.append("static const VxpeSpritePal LAB_FRAME_SPRPAL[%d] = {" % NFRAME)
    for f in range(NFRAME):
        L.append("    { LAB_ATLAS_IX + %d, LAB_FRAME_MASK + %d, %d, %d, %d, 0 },"
                 % (f * FW, f * FW * FH // 8, FW, FH, ATLAS_W))
    L.append("};\n")

    L.append("/* --- animation: frame rects, tags, per-frame durations, a clip --- */")
    L.append("static const VxpeRectI LAB_FRAMES[%d] = {" % NFRAME)
    for f in range(NFRAME):
        L.append("    { %d, 0, %d, %d }," % (f * FW, FW, FH))
    L.append("};\n")
    tags = [("idle", 0, 3), ("walk", 4, 9), ("attack", 10, 11)]
    L.append("static const VxpeAnimTag LAB_TAGS[%d] = {" % len(tags))
    for nm, a, b in tags:
        L.append('    { "%s", %d, %d },' % (nm, a, b))
    L.append("};\n")
    L.append("#define LAB_NTAG %d\n" % len(tags))
    L.append("/* A 4x faster arm and a 3x slower arm than the base 120 ms: the\n"
             " * duration law is per frame, so idle breathes slow and attack snaps. */\n"
             "static const uint16_t LAB_DURATIONS[%d] = {\n"
             "  110, 140, 140, 110, 90, 70, 90, 90, 70, 90, 150, 60\n};\n" % NFRAME)
    L.append("/* CYCLE over the whole clip; the live arms copy this and change only\n"
             " * the fields VxpAnim2D owns (tag, mode, duration_scale_q8), so a live\n"
             " * frame and the fixture differ by exactly the animation law. */\n"
             "static const VxpeAnimClip LAB_CLIP = {\n"
             "    LAB_FRAMES, LAB_DURATIONS, %d, 120, 1, 0,\n"
             "    LAB_TAGS, %d, 256, VXPE_ANIM_MODE_CYCLE, 0\n"
             "};\n" % (NFRAME, len(tags)))

    L.append("/* --- scene strip: one picture, two storages (C and E read it) --- */")
    const("uint8_t", "LAB_STRIP_IX", strip_ix)
    const("uint16_t", "LAB_STRIP_RGB", strip_rgb, "0x%04X")
    L.append("static const VxpeSpritePal LAB_STRIP_SPR = {\n"
             "    LAB_STRIP_IX, 0, %d, %d, %d, 0xFF\n};\n" % (STRIP_W, STRIP_H, STRIP_W))
    L.append("static const VxpeSprite565 LAB_STRIP_SPR565 = {\n"
             "    LAB_STRIP_RGB, 0, %d, %d, %d, 1\n};\n" % (STRIP_W, STRIP_H, STRIP_W))

    L.append("/* --- blend layer: light pool, colours plus a disc mask --- */")
    const("uint8_t", "LAB_LAYER_IX", layer_ix)
    const("uint16_t", "LAB_LAYER_RGB", layer_rgb, "0x%04X")
    const("uint8_t", "LAB_LAYER_MASK", layer_mask)
    L.append("/* transparent = 0xFF disables the index hole test here, so the layer's\n"
             " * only hole is the mask: op.opaque 0 and 1 are then two visibly\n"
             " * different composites of the same bytes. */\n"
             "static const VxpeSpritePal LAB_LAYER_SPR = {\n"
             "    LAB_LAYER_IX, LAB_LAYER_MASK, %d, %d, %d, 0xFF\n};\n"
             % (LAYER_W, LAYER_H, LAYER_W))
    L.append("static const VxpeSprite565 LAB_LAYER_SPR565 = {\n"
             "    LAB_LAYER_RGB, LAB_LAYER_MASK, %d, %d, %d, 0\n};\n"
             % (LAYER_W, LAYER_H, LAYER_W))

    L.append("/* --- ladders and ramps the tone modules sample from --- */")
    const("uint16_t", "LAB_LADDER24", ladder, "0x%04X")
    duo = [c565((12, 10, 34)), c565((28, 52, 104)), c565((38, 120, 128)),
           c565((122, 214, 190)), c565((244, 222, 120)), c565((250, 250, 252))]
    const("uint16_t", "LAB_RAMP_DUO", duo, "0x%04X")
    fire = [c565((18, 8, 20)), c565((110, 26, 34)), c565((232, 88, 84)),
            c565((244, 168, 60)), c565((248, 206, 176)), c565((250, 250, 252))]
    const("uint16_t", "LAB_RAMP_FIRE", fire, "0x%04X")
    ice = [c565((8, 12, 28)), c565((28, 52, 104)), c565((88, 140, 212)),
           c565((150, 190, 236)), c565((210, 226, 240)), c565((250, 250, 252))]
    const("uint16_t", "LAB_RAMP_ICE", ice, "0x%04X")
    L.append("/* Three ready gradient maps: the ramp arrays above are what the maps\n"
             " * sample. The fixture uses DUO, the live tone arm cycles all three. */\n"
             "static const VxpeGradientMap2D LAB_MAP_DUO  = { LAB_RAMP_DUO,  LAB_RAMP_N };\n"
             "static const VxpeGradientMap2D LAB_MAP_FIRE = { LAB_RAMP_FIRE, LAB_RAMP_N };\n"
             "static const VxpeGradientMap2D LAB_MAP_ICE  = { LAB_RAMP_ICE,  LAB_RAMP_N };\n")

    L.append("/* --- the authored (non-Bayer) dither matrix: module B's open library --- */")
    const("uint8_t", "LAB_DITHER_LINE8", cells)
    L.append("/* Pixelorama appends user://dither_matrices to its four shipped\n"
             " * matrices, so vxpe_dither_pattern_init() has to accept a table that\n"
             " * is not Bayer. This one is a 45-degree line screen, rank =\n"
             " * ((x+2y) mod 8)*8 + ((x-y) mod 8) - a bijection, because 3 is\n"
             " * invertible mod 8 - with threshold rank*4, so all 64 cells are\n"
             " * distinct and the grid steps along a line instead of a cluster. */\n"
             "static const VxpeDitherPattern LAB_PATTERN_LINE8 = {\n"
             "    LAB_DITHER_LINE8, 8, 7, 2, \"line8\"\n};\n")

    L.append("#endif /* VXPE_PIXELORAMALAB_ASSETS_H */")

    text = "\n".join(L)
    folder = os.path.dirname(OUT_HEADER)
    if folder:
        os.makedirs(folder, exist_ok=True)
    with open(OUT_HEADER, "w", newline="\n") as f:
        f.write(text + "\n")
    return digest.hexdigest(), len(text)


# ---- preview sheets ---------------------------------------------------------
def write_sheets():
    from PIL import Image, ImageDraw
    for path in SHEETS.values():
        folder = os.path.dirname(path)
        if folder:
            os.makedirs(folder, exist_ok=True)
    frames = check_frames()
    # six per row, and the palette index printed under each frame, so the sheet
    # is a reviewable artifact rather than a wall of pixels
    scale, cols = 7, 6
    cw, ch = FW * scale, FH * scale
    rows = (NFRAME + cols - 1) // cols
    sheet = Image.new("RGB", (cols * (cw + 6) + 6,
                              rows * (ch + 26) + 6), (14, 14, 20))
    d = ImageDraw.Draw(sheet)
    for i, p in enumerate(frames):
        x = 6 + (i % cols) * (cw + 6)
        y = 6 + (i // cols) * (ch + 26)
        sheet.paste(plane_image(p).resize((cw, ch), Image.NEAREST), (x, y))
        d.text((x, y + ch + 2), "frame %d" % i, fill=(200, 205, 220))
        used = sorted({v for row in p.d for v in row if v is not None})
        d.text((x, y + ch + 12), "%d tones" % len(used), fill=(150, 155, 170))
    sheet.save(SHEETS["atlas"])
    print("atlas ->", SHEETS["atlas"], sheet.size)

    strip = scene_strip()
    out = Image.new("RGB", (STRIP_W * 3, STRIP_H * 3), (14, 14, 20))
    out.paste(plane_image(strip).resize((STRIP_W * 3, STRIP_H * 3), Image.NEAREST))
    out.save(SHEETS["strip"])
    print("strip ->", SHEETS["strip"], out.size)

    layer = blend_layer()
    out = Image.new("RGB", (LAYER_W * 2, LAYER_H * 2), (6, 6, 10))
    out.paste(plane_image(layer, holes=(6, 6, 10)).resize(
        (LAYER_W * 2, LAYER_H * 2), Image.NEAREST))
    out.save(SHEETS["layer"])
    print("layer ->", SHEETS["layer"], out.size)


def plane_image(p, holes=None):
    from PIL import Image
    img = Image.new("RGB", (p.w, p.h), holes or (0, 0, 0))
    px = img.load()
    for y in range(p.h):
        for x in range(p.w):
            v = p.d[y][x]
            if v is not None:
                px[x, y] = PALRGB[v]
    return img


def main():
    check_palette()
    frames = check_frames()
    strip, used = check_strip()
    layer = check_layer()
    check_screen()
    ladder = check_ladder()
    print("checks: palette 32 distinct in 565, %d frames %dx%d all distinct, "
          "strip %dx%d in %d tones, layer %dx%d masked, ladder %d lumas"
          % (len(frames), FW, FH, STRIP_W, STRIP_H, len(used),
             LAYER_W, LAYER_H, len(ladder)))
    digest, _ = emit_header("pending")
    digest2, nbytes = emit_header(digest)
    assert digest2 == digest, "header const bytes are not stable across two passes"
    print("header -> %s (%d B of text)" % (OUT_HEADER, nbytes))
    print("  const sha256 = %s" % digest)
    print("  atlas: index %d B + rgb %d B + atlas mask %d B + per-frame masks %d B"
          % (ATLAS_W * FH, ATLAS_W * FH * 2, ATLAS_W * FH // 8,
             NFRAME * FW * FH // 8))
    print("  strip: index %d B + rgb %d B (one picture, two storages)"
          % (STRIP_W * STRIP_H, STRIP_W * STRIP_H * 2))
    print("  layer: index %d B + rgb %d B + mask %d B"
          % (LAYER_W * LAYER_H, LAYER_W * LAYER_H * 2,
             (LAYER_W * LAYER_H + 7) // 8))
    if "--preview" in sys.argv or "--sheets" in sys.argv:
        write_sheets()
    return 0


if __name__ == "__main__":
    sys.exit(main())
