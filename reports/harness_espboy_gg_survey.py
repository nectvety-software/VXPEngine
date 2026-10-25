"""Measure the ESPboy Game Gear reference instead of transcribing its README.

The snapshot under reports/reference/ESPboy_GameGear/ is upstream commit
abe2b6ce6b6591c5d3c08d23e936b5753fd86480. Every fact this harness emits carries
the file and line it was read from, so the sample's README can cite the source
rather than the prose. It exits non-zero when a constant it depends on moves:
the numbers below are asserted, not quoted.

Why the snapshot is not in docs/: build_release.ps1 stages docs/ into the MSI,
and upstream ships no LICENSE file, so vendored sources stay in the
evidence-only reports/ tree.

What it measures, beyond grepping:
  * the two display modes' exact geometry - which source columns and rows the
    scale LUTs visit, and how many are dropped or cropped
  * the BLEND_50 mask as arithmetic: 0xDEF6 is the standard RGB565 half-blend
    mask 0x7BEF shifted one bit left, which is only correct for byte-swapped
    pixels. The error table proves it, and shows which mask a native-order
    RGB565 framebuffer (MRE's layer buffer) has to use.
  * README-vs-source drift (chunk height)

Run:  python reports/harness_espboy_gg_survey.py
Out:  reports/espboy-gg-survey/survey.json
"""
import hashlib
import json
import os
import re
import shutil
import sys
import tempfile
from pathlib import Path

try:
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")
except Exception:  # pragma: no cover - console without reconfigure
    pass

ROOT = Path(__file__).resolve().parents[1]
# Overridable so the gate itself can be proven: a mutant copy of the snapshot in
# a scratch directory must make this harness fail, otherwise the numbers below are
# transcription and not observation.
SNAP = Path(os.environ.get("VXPE_ESPBOY_SNAPSHOT") or
            ROOT / "reports" / "reference" / "ESPboy_GameGear")
OUT = Path(os.environ.get("VXPE_ESPBOY_SURVEY_OUT") or
           ROOT / "reports" / "espboy-gg-survey" / "survey.json")

COMMIT = "abe2b6ce6b6591c5d3c08d23e936b5753fd86480"
REPO = "https://github.com/ESPboy-edu/ESPboy_GameGear"
FETCHED = "2026-10-23"

FILES = ["render.c", "render.h", "ESPboy_GameGear.ino", "vdp.h", "shared.h",
         "system.c", "ESPboyMCP.cpp", "README.md"]

failures = []


def load(name):
    text = (SNAP / name).read_text(encoding="utf-8", errors="replace")
    return text, text.splitlines()


def line_of(lines, pattern, name):
    """1-based line number of the first match; records a failure when absent."""
    rx = re.compile(pattern)
    for i, line in enumerate(lines, 1):
        if rx.search(line):
            return i, line.strip()
    failures.append("%s: pattern not found: %s" % (name, pattern))
    return None, None


def expect_eq(fact_id, actual, wanted):
    if actual != wanted:
        failures.append("%s: got %r, expected %r" % (fact_id, actual, wanted))


def rgb565_split(color):
    return (color >> 11) & 0x1F, (color >> 5) & 0x3F, color & 0x1F


def half_blend(a, b, mask):
    return (a & b) + (((a ^ b) & mask) >> 1)


def exact_floor_half(a, b):
    """floor mean per channel - what (a&b) + ((a^b)>>1) must reproduce exactly."""
    r1, g1, b1 = rgb565_split(a)
    r2, g2, b2 = rgb565_split(b)
    return ((r1 + r2) >> 1, (g1 + g2) >> 1, (b1 + b2) >> 1)


def blend_error(mask, pairs, swapped=False):
    """Max and mean per-channel distance from a true floor 50/50 mean.

    swapped=False blends native-order values, which is what an MRE layer buffer
    holds. swapped=True replays upstream's path: the two colours enter blended and
    leave as bytes-worth of panel data, so each is byte-swapped before the math
    and the result is swapped back before it is judged. Judging a swapped blend
    without swapping the result back is not a byte-order test, it is the same
    arithmetic with the channel fields permuted.
    """
    worst = {"r": 0, "g": 0, "b": 0}
    total = {"r": 0, "g": 0, "b": 0}
    for a, b in pairs:
        er, eg, eb = exact_floor_half(a, b)
        blended = half_blend(swap_bytes(a), swap_bytes(b), mask) if swapped \
            else half_blend(a, b, mask)
        if swapped:
            blended = swap_bytes(blended)
        dr, dg, db = rgb565_split(blended)
        for key, err in (("r", abs(dr - er)), ("g", abs(dg - eg)), ("b", abs(db - eb))):
            worst[key] = max(worst[key], err)
            total[key] += err
    n = max(1, len(pairs))
    return {
        "mask": "0x%04X" % mask,
        "byte_order": "swapped" if swapped else "native",
        "bits_dropped": [p for p in range(16) if not (mask >> p) & 1],
        "pairs": len(pairs),
        "max_error": worst,
        "mean_error": {k: round(total[k] / n, 4) for k in worst},
    }


def swap_bytes(color):
    return ((color & 0x00FF) << 8) | ((color >> 8) & 0x00FF)


def gg_color_to_565(cr, cg, cb):
    """Upstream palette_sync (render.c:442) expands 4-bit channels with (v<<4)|v;
    that 8-bit triple quantises onto RGB565 as v>>3 with a rounding-free top bits."""
    r8 = (cr << 4) | cr
    g8 = (cg << 4) | cg
    b8 = (cb << 4) | cb
    return ((r8 >> 3) << 11) | ((g8 >> 2) << 5) | (b8 >> 3)


def main():
    del failures[:]
    for name in FILES:
        if not (SNAP / name).is_file():
            print("FAIL  snapshot file missing: %s" % (SNAP / name))
            return 1

    render_c, render_lines = load("render.c")
    ino, ino_lines = load("ESPboy_GameGear.ino")
    readme, _ = load("README.md")
    vdp_h, _ = load("vdp.h")

    facts = []

    def fact(fact_id, claim, lines, pattern, file_name, extra=None):
        line, quote = line_of(lines, pattern, file_name + ":" + fact_id)
        entry = {"id": fact_id, "claim": claim, "file": file_name, "line": line,
                 "quote": quote}
        if extra:
            entry.update(extra)
        facts.append(entry)
        return entry

    # --- geometry of the emulated screen and of the physical LCD -------------
    fact("lcd_width", "the panel is written 128 px wide in every chunk",
         ino_lines, r"setAddrWindow\(0, y, 128", "ESPboy_GameGear.ino")
    fact("chunk_lines", "one SPI chunk holds CHUNK_LINES screen rows",
         render_lines, r"#define\s+CHUNK_LINES", "render.c")
    fact("native_start_line", "line 24 is the first visible Game Gear row",
         render_lines, r"#define\s+VDP_START_LINE", "render.c")
    fact("native_visible_rows", "the crop mode shows 128 of the 144 visible rows",
         render_lines, r"#define\s+VDP_END_LINE", "render.c")
    fact("crop_x_offset", "the crop mode reads the 256-px VDP line from byte 64",
         render_lines, r"internal_buffer\[64\]", "render.c")
    fact("scale_lut_x", "scale_x_lut maps 128 dest columns into the 160-wide frame",
         render_lines, r"scale_x_lut\[128\]", "render.c")
    fact("scale_lut_y", "scale_y_lut/render_this_gg_line mark the rows to keep",
         render_lines, r"scale_y_lut\[192\]", "render.c")
    fact("blend_macro", "BLEND_50 is the two-op integer mean of two RGB565 pixels",
         render_lines, r"#define\s+BLEND_50", "render.c")
    fact("blend_neighbour", "scaled mode blends each pixel with its right neighbour",
         render_lines, r"dst16\[x\] = \(p1 == p2\)", "render.c")
    fact("indexed_line_buffer", "the console draws 8-bit palette indices per line, "
         "RGB565 only appears at the LCD stage",
         render_lines, r"static uint8_t internal_buffer\[512\]", "render.c")
    fact("pixel_lut", "one small LUT converts index -> RGB565 at present time",
         render_lines, r"static uint16_t pixel\[PALETTE_SIZE\]", "render.c")
    fact("merge_lut", "sprite priority + transparency is a precomputed 256x16 table",
         render_lines, r"static uint8_t merge_lut\[256\]\[16\]", "render.c")
    fact("gg_palette_bits", "Game Gear colour is 4 bits per channel from CRAM",
         render_lines, r"r = \(r << 4\) \| r;", "render.c")
    fact("mode_flag_default", "the build boots in scaled mode",
         ino_lines, r"scale_fullscreen = 1", "ESPboy_GameGear.ino")
    fact("mode_flag_reads", "render_line branches on the flag per line",
         render_lines, r"if \(scale_fullscreen\)", "render.c")
    fact("toggle_combo", "LFT+RGT together flips the display mode",
         ino_lines, r"scale_fullscreen = !scale_fullscreen", "ESPboy_GameGear.ino")
    fact("toggle_latch", "the combo fires once per press - a latch, not an edge timer",
         ino_lines, r"combo_handled = true", "ESPboy_GameGear.ino")
    fact("combo_debounce", "a single side key needs 2 frames before it sends Start",
         ino_lines, r"side_keys_timer < 2", "ESPboy_GameGear.ino")
    fact("key_act", "ACT maps to Game Gear Button 1",
         ino_lines, r"keys & PAD_ACT\)\s+input.pad\[0\] \|= INPUT_BUTTON1", "ESPboy_GameGear.ino")
    fact("key_esc", "ESC maps to Game Gear Button 2",
         ino_lines, r"keys & PAD_ESC\)\s+input.pad\[0\] \|= INPUT_BUTTON2", "ESPboy_GameGear.ino")
    fact("key_rgt", "RGT alone maps to Start",
         ino_lines, r"if \(rgt\) input.system \|= INPUT_START", "ESPboy_GameGear.ino")
    fact("key_lft", "LFT alone is suppressed on GG - the NMI crash guard",
         ino_lines, r"if \(lft && !IS_GG\)", "ESPboy_GameGear.ino")
    fact("audio_rate", "PSG samples are produced at 11025 Hz",
         ino_lines, r"#define AUDIO_SAMPLE_RATE 11025", "ESPboy_GameGear.ino")
    fact("audio_carrier", "the sigma-delta carrier runs ultrasonically at 312500 Hz",
         ino_lines, r"sigmaDeltaSetup\(0, 312500\)", "ESPboy_GameGear.ino")
    fact("audio_ring", "audio crosses domains through a 1024-byte ring buffer",
         ino_lines, r"#define AUDIO_BUFFER_SIZE 1024", "ESPboy_GameGear.ino")
    fact("audio_isr", "the ISR writes the sample register directly, no framework call",
         ino_lines, r"GPSD = \(GPSD & 0xFFFFFF00\) \| sample", "ESPboy_GameGear.ino")
    fact("audio_silence", "an empty ring emits code 128, the mid-point of the 8-bit DAC",
         ino_lines, r"GPSD & 0xFFFFFF00\) \| 128", "ESPboy_GameGear.ino")
    fact("frame_skip", "the loop renders every other frame when the audio ring drains",
         ino_lines, r"system_frame\(skip\)", "ESPboy_GameGear.ino")
    fact("boot_title", "the boot string is drawn by the board init",
         ino_lines, r'myESPboy.begin\("SEGA GameGear"\)', "ESPboy_GameGear.ino")

    # --- constants parsed out of the source, not typed from the README -------
    def parse(pattern, name):
        m = re.search(pattern, render_c, re.M)
        if not m:
            failures.append("parse: %s not found (%s)" % (name, pattern))
            return None
        return m.groups()

    x_lut = parse(r"scale_x_lut\[i\]\s*=\s*(\d+)\s*\+\s*\(i\s*\*\s*(\d+)\)\s*/\s*(\d+)",
                  "scale_x_lut formula")
    y_lut = parse(r"gg_line\s*=\s*(\d+)\s*\+\s*\(i\s*\*\s*(\d+)\)\s*/\s*(\d+)",
                  "scale_y_lut formula")
    start_line = parse(r"#define\s+VDP_START_LINE\s*\(\s*(\d+)\s*\+\s*ESPBOY_Y_OFFSET",
                       "VDP_START_LINE")
    crop_offset = parse(r"uint32_t \*src32 = \(uint32_t \*\)&internal_buffer\[(\d+)\]",
                        "crop source offset")
    blend_mask = parse(r"#define\s+BLEND_50\(c1, c2\)\s*\(\(\(c1 & c2\)"
                       r"\s*\+ \(\(\(c1 \^ c2\) & (0x[0-9A-Fa-f]+)\)",
                       "BLEND_50 mask")
    addr_w = re.search(r"setAddrWindow\(0, y, (\d+)", ino)
    if not addr_w:
        failures.append("parse: setAddrWindow panel width not found")
    if not x_lut or not y_lut or not crop_offset or not blend_mask or not addr_w:
        return 1

    x_base, x_span, x_dst = [int(v) for v in x_lut]
    y_base, y_span, y_dst = [int(v) for v in y_lut]
    vdp_start = int(start_line[0])
    src_off = int(crop_offset[0])
    mask_used = int(blend_mask[0], 16)
    panel_width = int(addr_w.group(1))

    expect_eq("geometry.x_dst_rows_eq_y", x_dst, y_dst)
    expect_eq("geometry.panel_matches_lut_dst", panel_width, x_dst)
    expect_eq("geometry.crop_uses_same_start_line", vdp_start, y_base)
    expect_eq("geometry.native_width", x_span, 160)
    expect_eq("geometry.native_height", y_span, 144)

    # --- derive the two modes' geometry from the parsed formulas -------------
    lx = [x_base + (i * x_span) // x_dst for i in range(x_dst)]
    ly = [y_base + (i * y_span) // y_dst for i in range(y_dst)]
    visited_x = set(lx) | set(v + 1 for v in lx)             # the +1 blend partner
    kept_x = set(lx)
    kept_y = set(ly)
    scaled = {
        "dst": [x_dst, y_dst],
        "src_visible": [x_span, y_span],
        "src_x_formula": "%d + (i * %d) / %d" % (x_base, x_span, x_dst),
        "src_y_formula": "%d + (i * %d) / %d" % (y_base, y_span, y_dst),
        "src_x_first": lx[0], "src_x_last": lx[-1],
        "src_y_first": ly[0], "src_y_last": ly[-1],
        "columns_kept": len(kept_x),
        "columns_dropped": x_span - len(kept_x),
        "rows_kept": len(kept_y),
        "rows_dropped": y_span - len(kept_y),
        "dropped_columns": sorted(set(x_base + k for k in range(x_span)) - kept_x),
        "dropped_rows": sorted(set(y_base + k for k in range(y_span)) - kept_y),
        "blend_partner_columns": len(visited_x - kept_x),
        "horizontal_only_aa": True,
        "note": "the vertical axis is a pure subsample; only X gets the 50/50 tap",
    }
    expect_eq("scaled.columns_kept", len(kept_x), 128)
    expect_eq("scaled.columns_dropped", 160 - len(kept_x), 32)
    expect_eq("scaled.rows_kept", len(kept_y), 128)
    expect_eq("scaled.rows_dropped", 144 - len(kept_y), 16)

    crop = {
        "dst": [y_dst, y_dst],
        "src_first_column": src_off,
        "src_last_column": src_off + y_dst - 1,
        "visible_first_column": x_base,
        "visible_last_column": x_base + x_span - 1,
        "columns_cut_left": src_off - x_base,
        "columns_cut_right": (x_base + x_span - 1) - (src_off + y_dst - 1),
        "columns_cut_each_side": src_off - x_base,
        "rows_cut_total": y_span - y_dst,
        "y_offsets": {
            "0": {"name": "top-anchored", "rows_cut_above": 0,
                  "rows_cut_below": y_span - y_dst},
            "8": {"name": "centered", "rows_cut_above": 8, "rows_cut_below": 8},
            "16": {"name": "bottom-anchored", "rows_cut_above": y_span - y_dst,
                   "rows_cut_below": 0},
        },
        "note": "1:1 pixel aspect, so a HUD line placed outside the kept window is gone",
    }
    expect_eq("crop.columns_cut_each_side", crop["columns_cut_each_side"], 16)
    expect_eq("crop.columns_cut_right", crop["columns_cut_right"], 16)
    expect_eq("crop.rows_cut_total", crop["rows_cut_total"], 16)

    # --- the blend mask, as arithmetic ---------------------------------------
    # A half-blend written on a packed 565 integer only stays inside each channel
    # if it drops the bit that would carry across the field edge. Which bit that
    # is depends on the byte order of the value being blended, so the candidate
    # masks are measured instead of assumed:
    #   0xF7DE drops b11/b5/b0 - the LOW bit of R/G/B in native order
    #   0x7BEF drops b15/b10/b4 - the HIGH bit of each channel, which belongs to
    #          the other identity ((a>>1)+(b>>1)+(a&b&0x8421))
    #   0xDEF6 is what upstream writes, and byteswap(0xF7DE) is 0xDEF7
    gg_colors = [gg_color_to_565(r, g, b) for r in range(16) for g in range(16) for b in range(16)]
    # Adjacent-in-the-cube pairs cover the whole GG colour space; the 32-entry
    # ramp cross-product is where the right-neighbour tap actually fires, because
    # a shaded strip blends a pixel with its own ramp neighbour.
    step = 5
    pairs = [(a, gg_colors[i + step]) for i, a in enumerate(gg_colors[:-step])
             if a != gg_colors[i + step]]
    ramp = [gg_color_to_565(i * 5 % 16, i * 3 % 16, i * 7 % 16) for i in range(32)]
    pairs += [(x, y) for x in ramp for y in ramp]

    masks = {m: blend_error(m, pairs) for m in (0xF7DE, 0x7BEF, mask_used)}
    swapped_pixels = blend_error(mask_used, pairs, swapped=True)
    native_mask_swapped_pixels = blend_error(0xF7DE, pairs, swapped=True)
    expect_eq("blend.native_mask_is_exact",
              max(masks[0xF7DE]["max_error"].values()), 0)
    expect_eq("blend.upstream_mask_dropped_bits", masks[mask_used]["bits_dropped"],
              [0, 3, 8, 13])
    expect_eq("blend.native_mask_dropped_bits", masks[0xF7DE]["bits_dropped"],
              [0, 5, 11])
    if max(masks[mask_used]["max_error"].values()) == 0:
        failures.append("blend: the upstream mask unexpectedly exact on native pixels")
    if swapped_pixels["max_error"]["r"] or swapped_pixels["max_error"]["b"]:
        failures.append("blend: 0x%04X is not the swapped-order mask at all: %s"
                        % (mask_used, swapped_pixels["max_error"]))
    if swapped_pixels["max_error"]["g"] > 4:
        failures.append("blend: 0x%04X green error grew past the one interior bit: %s"
                        % (mask_used, swapped_pixels["max_error"]))
    if max(native_mask_swapped_pixels["max_error"].values()) < 10:
        failures.append("blend: the native mask is not order-sensitive, the "
                        "byte-order test proves nothing: %s"
                        % native_mask_swapped_pixels["max_error"])
    blend = {
        "mask_parsed_from_source": "0x%04X" % mask_used,
        "pairs_measured": masks[0xF7DE]["pairs"],
        "measured": {
            "native_pixels_native_mask_0xF7DE": masks[0xF7DE],
            "native_pixels_0x7BEF": masks[0x7BEF],
            "native_pixels_upstream_mask": masks[mask_used],
            "swapped_pixels_upstream_mask": swapped_pixels,
            "swapped_pixels_native_mask_0xF7DE": native_mask_swapped_pixels,
        },
        "relation": "byteswap(0xF7DE) == 0xDEF7. Upstream's %04X is that mask with "
                    "one more bit cleared, and that bit is native green bit 8 - worth "
                    "4 of the 64 green steps, which is exactly the residual the "
                    "swapped-space measurement reports (r=0, b=0, g<=4)." % mask_used,
        "upstream_reason": "README: 'tuned for little-endian SPI byte order' - the "
                           "panel is fed bytes, so each 565 pixel reaches it swapped",
        "verdict": "the blend is byte-order dependent and the mask has to travel with "
                   "it: 0xF7DE is exact on a native RGB565 framebuffer (the MRE layer "
                   "buffer) and wrong in swapped space, 0xDEF6 is near-exact in "
                   "swapped space and loses up to 36 green steps in native space. A "
                   "port that copies the macro without the byte order gets a colour "
                   "drift, not an anti-alias.",
    }

    # --- README vs source ----------------------------------------------------
    readme_chunk = re.search(r"(\d+)-line chunks", readme)
    src_chunk = int(re.search(r"#define\s+CHUNK_LINES\s+(\d+)", render_c).group(1))
    doc_drift = {
        "readme_claim": readme_chunk.group(0) if readme_chunk else None,
        "readme_chunk_lines": int(readme_chunk.group(1)) if readme_chunk else None,
        "source_chunk_lines": src_chunk,
        "agree": (int(readme_chunk.group(1)) if readme_chunk else None) == src_chunk,
        "free_heap_claim": "README says '~45+ KB of free heap at cold boot'",
        "ram_claim": "README title block says ESP8266 @ 160 MHz, ~80 KB RAM",
    }

    vram_bytes = int(re.search(r"uint8 vram\[0x([0-9A-Fa-f]+)\]", vdp_h).group(1), 16)
    cram_bytes = int(re.search(r"uint8 cram\[0x([0-9A-Fa-f]+)\]", vdp_h).group(1), 16)
    expect_eq("vdp.vram_bytes", vram_bytes, 16384)
    expect_eq("vdp.cram_bytes", cram_bytes, 64)
    vdp_note = {
        "file": "vdp.h",
        "vram_bytes": vram_bytes,
        "cram_bytes": cram_bytes,
        "note": "the emulated console carries 16 KB of VRAM plus a 64-byte CRAM; the "
                "160x144 frame PocketGearDemo recreates is a snapshot of that state, "
                "not a Z80 port",
    }

    digest = {}
    for name in FILES:
        raw = (SNAP / name).read_bytes()
        digest[name] = {"bytes": len(raw), "sha256": hashlib.sha256(raw).hexdigest()}

    survey = {
        "source": {
            "repo": REPO,
            "branch": "main",
            "commit": COMMIT,
            "fetched": FETCHED,
            "snapshot_dir": "reports/reference/ESPboy_GameGear",
            "license": "no LICENSE file at this commit; README credits SMS Plus "
                       "(Charles Mac Donald / Eke-Eke) and Juergen Buchmueller's Z80 core",
            "why_not_in_docs": "packaging/windows/build_release.ps1 stages docs/ into "
                               "the MSI; upstream sources stay evidence-only",
            "files": digest,
        },
        "hardware": {
            "mcu": "ESP8266 @ 160 MHz",
            "display": "ST7735 128x128 SPI TFT",
            "io": "MCP23017 over I2C",
            "audio_pin": "D3, sigma-delta channel 0",
        },
        "native_frame": {"width": x_span, "height": y_span,
                         "vdp_line_pixels": 256, "first_visible_line": y_base},
        "modes": {"scaled_fullscreen": scaled, "pixel_perfect_crop": crop},
        "blend": blend,
        "controls": {
            "dpad": "up/down/left/right pass through",
            "ACT": "Button 1 (and Start on GG)",
            "ESC": "Button 2",
            "RGT": "Start",
            "LFT": "suppressed on GG, Pause on Master System",
            "LFT+RGT": "toggle display mode, latched once per press, "
                       "2-frame debounce before a lone side key sends Start",
        },
        "audio": {"sample_rate_hz": 11025, "carrier_hz": 312500,
                  "ring_bytes": 1024, "silence_code": 128},
        "facts": facts,
        "doc_drift": doc_drift,
        "vdp": vdp_note,
        "transfer_to_vxpengine": {
            "adopt": [
                "index-plane console frame (1 byte per pixel) + a palette LUT at "
                "present time, which is how the frame stays 23 KB instead of 46 KB",
                "merge_lut[256][16]-style precomputed sprite priority merge",
                "two presentation modes over one frame: LUT-scaled whole screen vs "
                "1:1 centered crop, with the crop's vertical anchor selectable",
                "the whole-screen scaled mode's cheap AA: blend the sampled pixel "
                "with its right neighbour only when they differ",
                "a latched, debounced side-button combo as the mode switch",
            ],
            "correct": [
                "BLEND_50's 0xDEF6 mask is tied to the panel's byte order, not to "
                "RGB565 itself. VXPEngine blends in a native-order layer buffer, so "
                "the same two-op floor mean uses 0xF7DE, where it measures exact "
                "(max channel error 0 over %d pairs); 0xDEF6 there loses up to 36 of "
                "64 green steps." % len(pairs),
            ],
            "out_of_scope": [
                "the Z80 / VDP / SN76489 emulation itself - this sample ships a fake "
                "cartridge, not an emulator",
                "sigma-delta audio and nbSPI chunked DMA - MRE has neither; the PSG "
                "panel is a visualiser, not a sound path",
                "heap/IRAM placement tricks; the MRE app gets one .bss budget",
            ],
        },
    }

    OUT.parent.mkdir(parents=True, exist_ok=True)
    OUT.write_text(json.dumps(survey, indent=2, ensure_ascii=True) + "\n",
                   encoding="utf-8")

    print("facts asserted: %d" % len(facts))
    print("scaled mode: keeps %d/160 columns, %d/144 rows; drops %d + %d"
          % (scaled["columns_kept"], scaled["rows_kept"],
             scaled["columns_dropped"], scaled["rows_dropped"]))
    print("crop mode: 1:1, %d columns cut each side, %d rows cut in total"
          % (crop["columns_cut_each_side"], crop["rows_cut_total"]))
    for key, m in blend["measured"].items():
        print("blend %s: mask %s order %s max %s mean %s over %d pairs"
              % (key, m["mask"], m["byte_order"], m["max_error"],
                 m["mean_error"], m["pairs"]))
    print("chunk lines: README %s vs source %d -> agree=%s"
          % (doc_drift["readme_chunk_lines"], doc_drift["source_chunk_lines"],
             doc_drift["agree"]))
    print("wrote %s" % OUT)
    if failures:
        for f in failures:
            print("FAIL  " + f)
        return 1
    print("PASS_ALL")
    return 0


MUTATIONS = [
    ("the scale LUT stops covering 128 dest columns", "render.c",
     "scale_x_lut[i] = 48 + (i * 160) / 128;",
     "scale_x_lut[i] = 48 + (i * 160) / 120;"),
    ("BLEND_50 is rewritten with the native-order mask", "render.c",
     "(((c1 ^ c2) & 0xDEF6) >> 1)",
     "(((c1 ^ c2) & 0xF7DE) >> 1)"),
    ("the PSG sample rate moves off 11025 Hz", "ESPboy_GameGear.ino",
     "#define AUDIO_SAMPLE_RATE 11025",
     "#define AUDIO_SAMPLE_RATE 22050"),
    ("the crop source offset stops matching the visible window", "render.c",
     "(uint32_t *)&internal_buffer[64]",
     "(uint32_t *)&internal_buffer[48]"),
]


def selftest() -> int:
    """Prove the harness reads the snapshot instead of reciting it.

    Each mutant edits one constant in a scratch copy; the survey has to fail on
    every one of them, and the untouched copy still has to pass afterwards. One
    mutation at a time - a copy that accumulated all four would prove nothing
    about which constant the harness actually watches.
    """
    tmp = Path(tempfile.mkdtemp(prefix="espboy_survey_mutant_"))
    clean = tmp / "clean"
    shutil.copytree(SNAP, clean)
    saved = (globals()["SNAP"], globals()["OUT"])
    bad = 0
    try:
        for name, fname, old, new in MUTATIONS:
            snap = tmp / "snap"
            shutil.rmtree(snap, ignore_errors=True)
            shutil.copytree(clean, snap)
            target = snap / fname
            text = target.read_text(encoding="utf-8")
            if old not in text:
                print("FAIL  selftest baseline: %r is not in the snapshot's %s"
                      % (old, fname))
                bad += 1
                continue
            target.write_text(text.replace(old, new, 1), encoding="utf-8")
            globals()["SNAP"] = snap
            globals()["OUT"] = tmp / "survey.json"
            rc = main()
            if rc == 0:
                print("FAIL  mutant survived: %s" % name)
                bad += 1
            else:
                print("OK    mutant rejected: %s" % name)
        snap = tmp / "snap"
        shutil.rmtree(snap, ignore_errors=True)
        shutil.copytree(clean, snap)
        globals()["SNAP"], globals()["OUT"] = snap, tmp / "survey.json"
        rc = main()
        print("control (unmutated copy): rc=%d" % rc)
        if rc != 0:
            bad += 1
    finally:
        globals()["SNAP"], globals()["OUT"] = saved
        shutil.rmtree(tmp, ignore_errors=True)
    if bad:
        print("FAIL  selftest: %d problem(s)" % bad)
        return 1
    print("PASS_SELFTEST  %d mutants rejected" % len(MUTATIONS))
    return 0


if __name__ == "__main__":
    sys.exit(selftest() if "--selftest" in sys.argv[1:] else main())
