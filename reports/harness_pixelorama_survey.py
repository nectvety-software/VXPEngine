"""Extract, from the upstream Pixelorama clone, the technique facts the core upgrade uses.

The graphics core's Pixelorama workstream (the layer blend-mode set, the
dither-pattern library, gradient map / posterize, outline and drop shadow,
tolerance recolour and animation tags) is justified by what a shipped pixel-art
editor actually implements, not by what blend-mode tutorials say it should.
Every constant quoted in this repo's documentation and tests has to point at a
line of upstream source, so this harness reads the clone, pins it to one commit,
hashes each evidence file, and pulls the numbers out with patterns that fail
loudly when upstream moves.

It also cross-checks the one thing the shared-screen-phase rule depends on:
Pixelorama ships its Bayer thresholds as PNG assets, so the matrices are decoded
here with stdlib zlib (no third-party image library is installed) and
rank-compared against the core's own vxpe_bayer4 / vxpe_bayer8 tables. A rank
mismatch would mean the engine's dither phase disagrees with the reference
editor's, which is precisely the defect the "one matrix per frame" rule exists
to prevent.

Method, stated because the numbers depend on the choices:

  * The evidence is the checked-out commit of the clone, recorded in the report;
    nothing is quoted from documentation or from memory.
  * Blend-mode formulas are taken from the shader switch cases verbatim. The
    enum in BaseLayer.gd and the switch in BlendLayers.gdshader are two lists
    that can drift apart, so both are reported and their counts compared.
  * Bayer matrices are compared by rank order, not raw value: the editor stores
    0..255 thresholds, the core stores 0..N^2-1 levels and scales by 17, so the
    two agree or disagree through which cell owns a pixel first.
  * Every check names the file and pattern it looked in, so a silent no-match
    becomes a FAIL line rather than a missing key in the JSON.

Artifacts: reports/pixelorama-survey/survey.json, the file the docs cite.
The upstream clone itself stays in tmp/ and is never committed.

Run:
  python reports/harness_pixelorama_survey.py [--clone tmp/pixelorama]
                                             [--out reports/pixelorama-survey]
Exits 0 with a SKIP line when the clone is absent: the survey is evidence, not a
build dependency.
"""
import argparse
import hashlib
import json
import re
import struct
import subprocess
import sys
import time
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def sha256(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def git(clone: Path, *args: str) -> str:
    out = subprocess.run(["git", "-C", str(clone), *args], capture_output=True, text=True)
    return out.stdout.strip() if out.returncode == 0 else ""


def locate(clone: Path, basename: str) -> Path | None:
    """Find an evidence file by basename so an upstream folder rename does not
    silently turn a check into a no-match. src/ wins: the repo ships addons that
    carry same-named classes (addons/aimg_io/Frame.gd is not the editor's
    animation frame)."""
    hits = sorted(p for p in clone.rglob(basename) if p.is_file())
    preferred = [p for p in hits if p.relative_to(clone).parts[0] == "src"]
    return (preferred or hits)[0] if hits else None


class Evidence:
    """Accumulates one file's hash plus the facts read out of it."""

    def __init__(self, clone: Path, out: "Survey"):
        self.clone = clone
        self.out = out
        self.record: dict[str, object] = {}

    def file(self, key: str, basename: str) -> Path | None:
        path = locate(self.clone, basename)
        if path is None:
            self.out.fail.append(f"{key}: no file named {basename} anywhere in the clone")
            return None
        rel = path.relative_to(self.clone).as_posix()
        text = path.read_text(encoding="utf-8", errors="replace")
        self.record[key] = {"path": rel, "sha256": sha256(path), "lines": text.count("\n") + 1}
        self.out.by_key[key] = self.record[key]
        self._text = text
        return path

    def regex(self, key: str, pattern: str, group: int = 1, flags: int = 0) -> str | None:
        m = re.search(pattern, getattr(self, "_text", ""), flags)
        if not m:
            self.out.fail.append(f"{key}: pattern {pattern!r} not found in "
                                 f"{self.record.get(key, {}).get('path', '?')}")
            return None
        return m.group(group)

    def findall(self, key: str, pattern: str, flags: int = 0) -> list:
        m = re.findall(pattern, getattr(self, "_text", ""), flags)
        if not m:
            self.out.fail.append(f"{key}: no match for {pattern!r} in "
                                 f"{self.record.get(key, {}).get('path', '?')}")
        return m

    def has(self, key: str, pattern: str, flags: int = 0) -> bool:
        """Presence check for contracts the core relies on but does not quote."""
        return bool(re.search(pattern, getattr(self, "_text", ""), flags))


class Survey:
    def __init__(self) -> None:
        self.fail: list[str] = []
        self.by_key: dict[str, dict] = {}
        self.facts: dict[str, object] = {}

    def check(self, label: str, actual, expected) -> None:
        if actual != expected:
            self.fail.append(f"{label}: got {actual!r}, expected {expected!r}")


def png_gray_matrix(path: Path) -> tuple[int, int, list[list[int]]]:
    """Minimal PNG reader for the shipped dither assets: 8-bit grey or RGB/RGBA,
    which is all four bayer*.png files are. Returns rows of the red/grey channel."""
    data = path.read_bytes()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError(f"{path} is not a PNG")
    idat = bytearray()
    width = height = bit_depth = color_type = 0
    i = 8
    while i < len(data):
        length = struct.unpack(">I", data[i:i + 4])[0]
        kind = data[i + 4:i + 8].decode("latin1")
        payload = data[i + 8:i + 8 + length]
        if kind == "IHDR":
            width, height, bit_depth, color_type = struct.unpack(">IIBB", payload[:10])
        elif kind == "IDAT":
            idat += payload
        elif kind == "IEND":
            break
        i += 12 + length
    if bit_depth != 8 or color_type not in (0, 2, 6):
        raise ValueError(f"{path}: unsupported PNG {width}x{height} depth={bit_depth} ct={color_type}")
    channels = {0: 1, 2: 3, 6: 4}[color_type]
    raw = zlib.decompress(bytes(idat))
    stride = width * channels
    rows: list[list[int]] = []
    prev = bytearray(width * channels)
    pos = 0
    for _ in range(height):
        filter_type = raw[pos]
        pos += 1
        line = bytearray(raw[pos:pos + stride])
        pos += stride
        for x in range(stride):
            a = line[x - channels] if x >= channels else 0
            b = prev[x]
            c = prev[x - channels] if x >= channels else 0
            if filter_type == 1:
                line[x] = (line[x] + a) & 255
            elif filter_type == 2:
                line[x] = (line[x] + b) & 255
            elif filter_type == 3:
                line[x] = (line[x] + ((a + b) >> 1)) & 255
            elif filter_type == 4:
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                pr = a if (pa <= pb and pa <= pc) else (b if pb <= pc else c)
                line[x] = (line[x] + pr) & 255
            elif filter_type != 0:
                raise ValueError(f"{path}: unsupported filter {filter_type}")
        rows.append([line[x * channels] for x in range(width)])
        prev = line
    return width, height, rows


def ranks(matrix: list[int]) -> list[int]:
    """Rank of each cell (0 = smallest threshold). Equal values keep their index
    order, which is what a strict '> threshold' comparison does anyway."""
    order = sorted(range(len(matrix)), key=lambda i: (matrix[i], i))
    out = [0] * len(matrix)
    for rank, index in enumerate(order):
        out[index] = rank
    return out


def parse_core_table(name: str, source: str = "VxpRender2D.cpp") -> list[int] | None:
    src = (ROOT / "engine" / "coremre" / "src" / "graphics" / source)
    if not src.is_file():
        return None
    text = src.read_text(encoding="utf-8", errors="replace")
    m = re.search(rf"{name}\[[0-9]+\]\s*=\s*\{{([^;]*)\}}", text, re.DOTALL)
    if not m:
        return None
    return [int(v) for v in re.findall(r"0x[0-9A-Fa-f]+|\d+", m.group(1))]


def main() -> int:
    parser = argparse.ArgumentParser(description="Pixelorama upstream technique survey")
    parser.add_argument("--clone", default="tmp/pixelorama")
    parser.add_argument("--out", default="reports/pixelorama-survey")
    args = parser.parse_args()

    clone = (ROOT / args.clone).resolve()
    if not clone.is_dir():
        print(f"SKIP  upstream clone absent at {args.clone}")
        print("      git clone --depth 1 https://github.com/Orama-Interactive/Pixelorama "
              + args.clone)
        return 0

    s = Survey()
    commit = git(clone, "rev-parse", "HEAD")
    if not commit:
        s.fail.append("repo: git rev-parse HEAD failed - is the clone a git repository?")
    e = Evidence(clone, s)

    license_path = clone / "LICENSE"
    license_head = ""
    if license_path.is_file():
        license_head = license_path.read_text(encoding="utf-8", errors="replace").splitlines()[0]
    else:
        s.fail.append("license: LICENSE missing from the clone")

    # --- 1. layer blend modes: the enum, and the shader switch that implements it
    e.file("blend_modes_enum", "BaseLayer.gd")
    block = e.regex("blend_modes_enum", r"enum BlendModes \{(.*?)\n\}", 1, re.DOTALL)
    modes: list[dict[str, int | str]] = []
    if block:
        for name, value in re.findall(r"\t([A-Z_]+)(?: = (-?\d+))?,", block):
            modes.append({"name": name, "value": int(value) if value else len(modes)})
    s.facts["blend_mode_enum"] = modes
    s.facts["blend_mode_enum_count"] = len(modes)
    s.check("blend_modes: enum entry count", len(modes), 24)
    s.check("blend_modes: PASS_THROUGH value",
            next((m["value"] for m in modes if m["name"] == "PASS_THROUGH"), None), -2)

    e.file("blend_shader", "BlendLayers.gdshader")
    cases = e.findall("blend_shader", r"case (\d+): // ([A-Za-z ()]+)\n(.*?)\n\t\t\tbreak;",
                      re.DOTALL)
    formulas = [{"id": int(n), "name": name.strip(), "body": body.strip()}
                for n, name, body in cases]
    s.facts["blend_shader_cases"] = formulas
    s.facts["blend_shader_case_count"] = len(formulas)
    s.check("blend_shader: switch case count", len(formulas), 22)
    for want_id, want_name in [(2, "Darken"), (7, "Screen"), (10, "Overlay"),
                               (13, "Difference"), (17, "Hue"), (20, "Luminosity")]:
        got = next((f["name"] for f in formulas if f["id"] == want_id), None)
        s.check(f"blend_shader: case {want_id} name", got, want_name)
    # The three modes whose integer form is not a straight separable expression.
    for needle, label in [("min(prev_color.rgb, current_color.rgb)", "darken uses min"),
                          ("prev_color.rgb / (1.0 - current_color.rgb)", "dodge divides"),
                          ("sqrt(prev_color.rgb)", "soft light uses sqrt"),
                          ("rgb_to_hsl(current_color.rgb)", "hue/sat/color/lum use HSL")]:
        if needle not in e._text:
            s.fail.append(f"blend_shader: {label} - {needle!r} not present")
    # Source-over composition and the alpha equation, which the core has to keep.
    for needle in ["result.rgb = mix(prev_color.rgb, result.rgb, current_color.a)",
                   "result.a = prev_color.a * (1.0 - current_color.a) + current_color.a"]:
        if needle not in e._text:
            s.fail.append(f"blend_shader: alpha composition line missing: {needle!r}")
    dec = e.regex("blend_shader",
                  r"int current_blend_mode = (int\(floor\(blend_mode_float \* 255\.0\)\))", 1)
    s.facts["blend_mode_decode"] = dec

    e.file("blend_encode", "DrawingAlgos.gd")
    enc = e.regex("blend_encode", r"Color\((\(layer\.blend_mode \+ 0\.5\) / 255\.0)[^)]*\)")
    s.facts["blend_mode_encode"] = enc

    # --- 2. dither: shipped matrices, the user matrix folder, and the phase rule
    e.file("shader_loader", "ShaderLoader.gd")
    matrices = e.findall("shader_loader", r'DitherMatrix\.new\(preload\("res://([^"]+)"\), "([^"]+)"\)')
    s.facts["dither_matrices_shipped"] = [{"path": p, "name": n} for p, n in matrices]
    s.check("dither: shipped matrix count", len(matrices), 4)
    s.check("dither: matrix names",
            [n for _, n in matrices], ["Bayer 2x2", "Bayer 4x4", "Bayer 8x8", "Bayer 16x16"])

    e.file("user_dither_dir", "Main.gd")
    user_dir = e.regex("user_dither_dir", r'dither_matrices_path := "([^"]+)"')
    s.facts["user_dither_matrix_dir"] = user_dir

    decoded: dict[str, dict] = {}
    for rel, name in matrices:
        p = clone / rel
        if not p.is_file():
            s.fail.append(f"bayer_pixels: {rel} listed by ShaderLoader.gd but not on disk")
            continue
        w, h, rows = png_gray_matrix(p)
        flat = [v for row in rows for v in row]
        decoded[f"{w}x{h}"] = {"name": name, "path": rel, "sha256": sha256(p),
                               "size": [w, h], "values": flat,
                               "min": min(flat), "max": max(flat),
                               "distinct": len(set(flat))}
    s.facts["bayer_assets"] = decoded
    s.check("bayer: matrices decoded", len(decoded), 4)
    # An exact ordered family satisfies threshold == rank * (256 / N^2). Anything
    # else and the library normalisation the core intends to copy is a guess.
    for size, entry in decoded.items():
        n = int(size.split("x")[0])
        step = 256 // (n * n)
        ordered = ranks(entry["values"])
        if any(v != r * step for v, r in zip(entry["values"], ordered)):
            s.fail.append(f"bayer {size}: not an exact ordered family - a cell breaks "
                          f"threshold == rank * {step}")
        entry["step"] = step

    # Rank parity with the core's own tables - the shared-phase claim, measured.
    # The core stores levels 0..N^2-1 and the 4x4 paths scale them by 17 to cover
    # the full 0..255 alpha range; the editor's asset tops out at 240. Only the
    # owning cell matters for phase, so the comparison is by rank.
    phase: dict[str, dict] = {}
    for n, core_name in ((4, "vxpe_bayer4"), (8, "vxpe_bayer8")):
        asset = decoded.get(f"{n}x{n}")
        core = parse_core_table(core_name)
        if asset is None or core is None:
            s.fail.append(f"phase: cannot compare {n}x{n} "
                          f"(asset {'ok' if asset else 'missing'}, "
                          f"core table {'ok' if core else 'missing'})")
            continue
        if len(core) != n * n:
            s.fail.append(f"phase: core {core_name} has {len(core)} entries, expected {n * n}")
            continue
        want = ranks(asset["values"])
        got = ranks(core)
        differing = [i for i in range(n * n) if want[i] != got[i]]
        phase[f"{n}x{n}"] = {
            "core_table": core_name,
            "rank_order_matches": want == got,
            "cells_differing": len(differing),
            "worst_cell": max(differing, key=lambda i: abs(want[i] - got[i])) if differing else None,
            "max_rank_delta": max((abs(a - b) for a, b in zip(want, got)), default=0),
            "core_level_range": [min(core), max(core)],
            "editor_threshold_range": [asset["min"], asset["max"]],
        }
        if not phase[f"{n}x{n}"]["rank_order_matches"]:
            s.fail.append(f"phase: core {core_name} ranks differ from Pixelorama's {n}x{n} asset "
                          f"in {len(differing)} of {n * n} cells "
                          f"(max rank delta {phase[f'{n}x{n}']['max_rank_delta']})")
    s.facts["core_vs_editor_dither_phase"] = phase

    # The dither library's own byte tables, compared cell for cell against the
    # decoded PNGs. VxpDitherPattern.cpp holds literals transcribed from these
    # assets, so this is the transcription gate: one mistyped number has to fail
    # here rather than surface as a dither that looks almost right on a device.
    byte_tables = {"2x2": "vxpe_dither_bayer2", "4x4": "vxpe_dither_bayer4",
                   "8x8": "vxpe_dither_bayer8", "16x16": "vxpe_dither_bayer16"}
    library: dict[str, dict] = {}
    for size, symbol in byte_tables.items():
        asset = decoded.get(size)
        core = parse_core_table(symbol, source="VxpDitherPattern.cpp")
        if asset is None or core is None:
            s.fail.append(f"dither_library: cannot compare {size} against {symbol} "
                          f"(asset {'ok' if asset else 'missing'}, table "
                          f"{'ok' if core else 'missing'})")
            continue
        differing = [i for i in range(min(len(core), len(asset["values"])))
                     if core[i] != asset["values"][i]]
        exact = (len(core) == len(asset["values"])) and not differing
        library[size] = {
            "core_symbol": symbol,
            "asset_sha256": asset["sha256"][:16],
            "cells": len(core),
            "exact_match": exact,
            "cells_differing": len(differing),
            "first_differing_cell": differing[0] if differing else None,
            "core_min": min(core),
            "core_max": max(core),
        }
        if not exact:
            s.fail.append(f"dither_library: {symbol} is not a cell-exact transcription of "
                          f"{asset['path']} ({len(differing)} of {len(core)} cells differ"
                          f"{', length %d vs %d' % (len(core), len(asset['values'])) if len(core) != len(asset['values']) else ''})")
    # The shared-phase claim made in the headers, measured instead of asserted:
    # the library's 4x4 and 8x8 are the core's historic level tables rescaled, so
    # a dithered blit and a patterned fill land on the same cell.
    for size, legacy_name, shift in (("4x4", "vxpe_bayer4", 4), ("8x8", "vxpe_bayer8", 2)):
        legacy = parse_core_table(legacy_name)
        scaled = library.get(size, {}).get("core_symbol")
        table = parse_core_table(scaled, source="VxpDitherPattern.cpp") if scaled else None
        if legacy is None or table is None or len(legacy) != len(table):
            s.fail.append(f"dither_library: {legacy_name} << {shift} vs {scaled} not comparable")
            continue
        mismatched = [i for i in range(len(legacy)) if legacy[i] << shift != table[i]]
        library[size]["rescale_of_legacy_table"] = {
            "legacy_symbol": legacy_name, "shift": shift,
            "matches": not mismatched, "cells_differing": len(mismatched),
        }
        if mismatched:
            s.fail.append(f"dither_library: {scaled} != {legacy_name} << {shift} in "
                          f"{len(mismatched)} of {len(legacy)} cells")
    s.facts["dither_pattern_library_vs_assets"] = library

    e.file("gradient_shader", "Gradient.gdshaderinc")
    dither_fn = e.regex("gradient_shader", r"float dither\(vec2 uv.*?\n\}", 0, re.DOTALL)
    s.facts["gradient_dither_function"] = " ".join((dither_fn or "").split())
    for needle in ["textureSize(dither_texture, 0)", "modified_uv < threshold ? 0.0 : 1.0",
                   "mix(uv_lower, uv_upper, ramp_val)"]:
        if needle not in (dither_fn or ""):
            s.fail.append(f"gradient_shader: dither() lost {needle!r} - the phase is screen-space "
                          f"and tiling, the core copy must stay that way")

    e.file("posterize_shader", "Posterize.gdshaderinc")
    checker = e.regex("posterize_shader", r"(float c = mod\(a \+ b, 2\.0\))")
    s.facts["posterize_checker"] = checker
    s.facts["posterize_round_pair"] = bool(
        "+ dither_intensity) / colors" in e._text and "- dither_intensity) / colors" in e._text)
    if not s.facts["posterize_round_pair"]:
        s.fail.append("posterize_shader: the +/- dither_intensity round pair is missing")

    # --- 3. tonal mapping: Rec.709 luma into a ramp
    e.file("gradient_map", "GradientMap.gdshaderinc")
    weights = e.regex("gradient_map", r"float value = ([^;]+);", 1)
    s.facts["gradient_map_luma_expression"] = " ".join((weights or "").split())
    for needle in ["0.2126", "0.7152", "0.0722", "vec2(value, 0.5)"]:
        if needle not in e._text:
            s.fail.append(f"gradient_map: {needle!r} missing")
    e.file("luma_shader", "Luma.gdshaderinc")
    s.facts["luma_shader_shares_weights"] = all(
        w in e._text for w in ("0.2126", "0.7152", "0.0722"))
    if not s.facts["luma_shader_shares_weights"]:
        s.fail.append("luma_shader: Rec.709 weights differ from GradientMap - one luma rule expected")

    # --- 4. sprite effects: outline dilate and drop shadow
    e.file("outline_shader", "OutlineInline.gdshaderinc")
    s.facts["outline_uniforms"] = [
        " ".join(line.split("//", 1)[1].split())
        for line in e._text.splitlines() if line.startswith("// @uniform")]
    for needle in ["hint_range(0, 10, 1)", 'hint_enum("Diamond", "Circle", "Square")',
                   "bool inside = false", "bool keep_border_only = false"]:
        if needle not in e._text:
            s.fail.append(f"outline_shader: uniform contract changed: {needle!r}")
    s.facts["outline_circle_kernel"] = e.regex(
        "outline_shader", r"(offset = floor\(sqrt\(pow\(width \+ 0\.5, 2\) - i \* i\)\))")

    e.file("shadow_shader", "DropShadow.gdshaderinc")
    s.facts["shadow_offset_default"] = e.regex(
        "shadow_shader", r"@uniform vec2 offset = (vec2\([^)]*\))")
    s.facts["shadow_color_default"] = e.regex(
        "shadow_shader", r"@uniform vec4 shadow_color : source_color = (vec4\([^)]*\))")
    s.check("shadow: offset default", s.facts["shadow_offset_default"], "vec2(5.0, 5.0)")
    s.check("shadow: colour default", s.facts["shadow_color_default"],
            "vec4(0.08, 0.08, 0.08, 0.63)")
    s.facts["shadow_uses_alpha_only"] = "texture(source_texture, uv - normalized_offset).a" in e._text

    # --- 5. tolerance recolour / region select
    e.file("magic_wand", "MagicWand.gd")
    s.facts["wand_default_tolerance"] = e.regex("magic_wand", r"var _tolerance := ([0-9.]+)")
    s.facts["wand_tolerance_slider_scale"] = e.regex("magic_wand", r"_tolerance = (value / 255\.0)")
    s.check("wand: default tolerance", s.facts["wand_default_tolerance"], "0.003")
    e.file("color_select", "ColorSelect.gd")
    s.facts["color_select_default_tolerance"] = e.regex("color_select", r"var _tolerance := ([0-9.]+)")

    # The per-channel test itself lives in the drawing autoload, shared by the
    # wand and the colour-select tool, and is mirrored in ColorSelect.gdshader.
    e.file("drawing_algos_tol", "DrawingAlgos.gd")
    tol_fn = e.regex("drawing_algos_tol", r"func similar_colors\(.*?\n\t\)", 0, re.DOTALL)
    s.facts["tolerance_test"] = " ".join((tol_fn or "").split())
    s.facts["tolerance_default"] = e.regex("drawing_algos_tol", r"tol := ([0-9.]+)")
    s.facts["tolerance_is_per_channel"] = e.has(
        "drawing_algos_tol",
        r"absf\(c1\.r - c2\.r\) <= tol\s*&&\s*absf\(c1\.g - c2\.g\) <= tol\s*&&\s*"
        r"absf\(c1\.b - c2\.b\) <= tol\s*&&\s*absf\(c1\.a - c2\.a\) <= tol",
        re.DOTALL)
    if not s.facts["tolerance_is_per_channel"]:
        s.fail.append("tolerance: the test is no longer four independent per-channel "
                      "absf comparisons - the core's integer recolour copies exactly that")
    e.file("color_select_shader", "ColorSelect.gdshader")
    s.facts["tolerance_shader_mirror"] = e.has(
        "color_select_shader", r"abs\(c1\.r - c2\.r\) <= tol")

    # --- 6. animation: tags, per-frame duration, loop modes, onion skinning
    e.file("animation_tag", "AnimationTag.gd")
    fields = e.findall("animation_tag", r"^var ([a-z_]+):", re.MULTILINE)
    s.facts["animation_tag_fields"] = fields
    s.check("animation_tag: field list", fields, ["name", "color", "from", "to"])

    e.file("frame_class", "Frame.gd")
    s.facts["frame_duration_default"] = e.regex("frame_class", r"var duration := ([0-9.]+)")
    s.facts["frame_duration_is_multiplier"] = e.has(
        "frame_class", r"return duration \* \(1\.0 / fps\)")

    e.file("timeline", "AnimationTimeline.gd")
    s.facts["loop_types"] = e.findall("timeline", r"enum LoopType \{([^}]*)\}")[0] \
        if re.search(r"enum LoopType \{([^}]*)\}", e._text) else ""
    if s.facts["loop_types"]:
        s.check("loop modes", [x.strip() for x in s.facts["loop_types"].split(",")],
                ["NO", "CYCLE", "PINGPONG"])

    e.file("onion_skin", "OnionSkinning.gd")
    s.facts["onion_base_opacity"] = e.regex("onion_skin", r"var opacity := ([0-9.]+)")
    s.facts["onion_alpha_falloff"] = e.regex("onion_skin", r"(color\.a = opacity / i)")
    s.facts["onion_tints"] = e.findall("onion_skin", r"blue_red_color := (Color\.[A-Z]+)")
    s.check("onion: base opacity", s.facts["onion_base_opacity"], "0.6")
    if not s.facts["onion_alpha_falloff"]:
        s.fail.append("onion: the opacity/i falloff was replaced - the core copies the 1/i rule")

    e.file("global_defaults", "Global.gd")
    for key, pattern in [("onion_skinning_past_rate", r"var onion_skinning_past_rate := (\d+)"),
                         ("onion_skinning_future_rate", r"var onion_skinning_future_rate := (\d+)"),
                         ("onion_skinning_blue_red", r"var onion_skinning_blue_red := (\w+)"),
                         ("onion_skinning_past_color", r"var onion_skinning_past_color := (Color\.[A-Z]+)"),
                         ("onion_skinning_future_color", r"var onion_skinning_future_color := (Color\.[A-Z]+)")]:
        s.facts[key] = e.regex("global_defaults", pattern)
    s.check("onion: blue-red default", s.facts.get("onion_skinning_blue_red"), "false")

    # --- 7. indexed mode ceiling
    e.file("image_extended", "ImageExtended.gd")
    s.facts["indexed_format"] = e.regex("image_extended", r"Image\.FORMAT_([A-Z0-9]+)")
    s.facts["indexed_max_index"] = e.regex("image_extended", r"maximum index size of (\d+)")
    s.facts["index_zero_transparent"] = "0 means that the pixel is transparent" in e._text

    # --- 8. palette sorting and autotile peering (the deferred module)
    e.file("palettes", "Palettes.gd")
    sort_raw = e.regex("palettes", r"enum SortOptions \{([^}]*)\}")
    s.facts["palette_sort_options"] = [x.strip() for x in (sort_raw or "").split(",")]
    e.file("palette_class", "Palette.gd")
    s.facts["lightness_sort_space"] = e.findall("palette_class", r"(oklab_l|lab_l)")[:1]
    s.facts["lightness_matrix_row"] = e.regex("palette_class", r"var l = ([^\n]+)")

    e.file("cel_tilemap", "CelTileMap.gd")
    offsets = e.findall("cel_tilemap", r"CELL_NEIGHBOR_([A-Z_]+): Vector2i\(([-\d, ]+)\)")
    s.facts["peering_bit_order"] = [name for name, _ in offsets]
    s.facts["peering_bit_count"] = len(offsets)
    s.check("autotile: peering bit count", len(offsets), 16)
    s.facts["autotile_score_match"] = e.regex("cel_tilemap", r"\n\t\t\tscore \+= (\d+)")
    s.facts["autotile_score_mismatch"] = e.regex("cel_tilemap", r"\n\t\t\tscore -= (\d+)")
    s.check("autotile: match bonus", s.facts["autotile_score_match"], "10")
    s.check("autotile: mismatch penalty", s.facts["autotile_score_mismatch"], "2")
    s.facts["autotile_is_scoring_not_bitmask"] = e.has("cel_tilemap", r"best_tiles\.append\(i\)")
    s.facts["autotile_random_tie_break"] = bool(
        e.regex("cel_tilemap", r"(tileset\.pick_random_tile\(best_tiles\))"))
    s.facts["autotile_corner_invalidation"] = e.has("cel_tilemap", r"mask\[15\] = -1")

    # --- 9. stroke primitives (already covered by the v4.11 workstream, re-pinned)
    e.file("drawing_algos", "DrawingAlgos.gd")
    s.facts["ellipse_bresenham_init"] = e.regex(
        "drawing_algos", r"(var dx := 4 \* \(1 - a\) \* b \* b)")
    e.file("base_tool", "BaseTool.gd")
    s.facts["stabilizer_divisor"] = e.regex("base_tool", r"difference\.length\(\) / (Tools\.stabilizer_value)")
    e.file("tools_autoload", "Tools.gd")
    s.facts["stabilizer_default"] = e.regex("tools_autoload", r"var stabilizer_value := (\d+)")

    # --- 10. shader inventory: how much of the editor is GPU-only
    shaders = sorted(p.relative_to(clone).as_posix() for p in clone.rglob("*.gdshader"))
    incs = sorted(p.relative_to(clone).as_posix() for p in clone.rglob("*.gdshaderinc"))
    s.facts["shader_inventory"] = {
        "gdshader": len(shaders), "gdshaderinc": len(incs),
        "image_effects": len([p for p in incs if "/Effects/" in p]),
    }
    s.check("inventory: shader sources exist", len(shaders) + len(incs) > 20, True)

    out_dir = (ROOT / args.out).resolve()
    out_dir.mkdir(parents=True, exist_ok=True)
    report = {
        "source_repo": git(clone, "remote", "get-url", "origin"),
        "commit": commit,
        "license": license_head,
        "method": __doc__.strip().splitlines()[0],
        "measured_utc": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()),
        "clone": args.clone.replace("\\", "/"),
        "facts": s.facts,
        "evidence_files": s.by_key,
        "checks_failed": s.fail,
    }
    target = out_dir / "survey.json"
    target.write_text(json.dumps(report, indent=2, ensure_ascii=True) + "\n",
                      encoding="utf-8", newline="\n")

    print(f"commit {commit[:11]}  license: {license_head}")
    print(f"blend modes {len(modes)} in enum / {len(formulas)} shader cases")
    print(f"dither matrices {len(decoded)} shipped, user dir {user_dir}")
    for size, p in phase.items():
        print(f"  phase {size}: rank match {p['rank_order_matches']}, "
              f"cells differing {p['cells_differing']}, "
              f"max rank delta {p['max_rank_delta']}")
    for size, lib in library.items():
        rescale = lib.get("rescale_of_legacy_table")
        extra = (f", {rescale['legacy_symbol']} << {rescale['shift']} matches "
                 f"{rescale['matches']}") if rescale else ""
        print(f"  library {size}: {lib['core_symbol']} cell-exact "
              f"{lib['exact_match']}, cells differing {lib['cells_differing']}, "
              f"asset {lib['asset_sha256']}{extra}")
    print(f"tolerance {s.facts.get('wand_default_tolerance')} per-channel "
          f"{s.facts['tolerance_is_per_channel']}, indexed FORMAT_"
          f"{s.facts.get('indexed_format')} max index {s.facts.get('indexed_max_index')}")
    print(f"onion opacity {s.facts.get('onion_base_opacity')} falloff "
          f"{s.facts.get('onion_alpha_falloff')}")
    print(f"autotile {s.facts['peering_bit_count']} peering bits, score "
          f"+{s.facts.get('autotile_score_match')}/-{s.facts.get('autotile_score_mismatch')}")
    print(f"shaders: {s.facts['shader_inventory']}")
    print(f"OK  wrote {target.relative_to(ROOT)}" if not s.fail else
          f"FAIL {len(s.fail)} check(s)")
    for line in s.fail:
        print("  - " + line[:160])
    return 1 if s.fail else 0


if __name__ == "__main__":
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    sys.exit(main())
