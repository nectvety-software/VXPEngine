"""Measure every PixeloramaLab on-screen string with the core's own font metrics.

The lab has no runtime text layout: a string wider than its panel or the 240px
screen is silently clipped by vxpe_font_draw's clip, which reads as a typo in
the screenshot instead of a bug. This script replays vxpe_font_measure
(sum(glyph width) + spacing*(n-1), spacing=1, scale=1) over the two faces used by
the sample and reports each string against the box it is drawn into.

Budgets come from examples/PixeloramaLab/src/main.c geometry:
  panel stage  cx = rx + 2, panel inner right edge rx + 114  -> 112 px
  readout      x = 6, box right edge 238                      -> 232 px
  header status x = 94                                        -> 144 px
  footer       x = 3                                          -> 235 px
"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
INC = ROOT / "engine" / "coremre" / "src" / "graphics" / "PixelFontData.inc"

def face_widths(name: str) -> list[int]:
    text = INC.read_text(encoding="utf-8")
    m = re.search(rf"static const uint8_t {name}\[\]=(\{{[^;]*\}});", text)
    assert m, name
    return [int(v) for v in re.findall(r"\d+", m.group(1))]

W0 = face_widths("font_widths_0")   # UI face, 5x7
W1 = face_widths("font_widths_1")   # DISPLAY face, 7x9

def measure(s: str, widths: list[int], spacing: int = 1) -> int:
    if not s:
        return 0
    total = 0
    for i, ch in enumerate(s):
        idx = ord(ch) - 32 if 32 <= ord(ch) <= 126 else ord('?') - 32
        if i:
            total += spacing
        total += widths[idx]
    return total

def esc(s: str) -> str:
    return s.replace('\\"', '"').replace("\\'", "'")

READ = 232      # readout column, x=6 .. 238
STAGE = 112     # panel stage
CASES: list[tuple[str, int, str, int]] = [
    # (string, face, label, budget)
]

def add(s, face, label, budget):
    CASES.append((s, face, label, budget))

# --- readout chrome -------------------------------------------------------
add("PIXELORAMA LAB", 0, "header brand", 90)
for i, s in enumerate(["CARD off ......", "LIVE 1/6 opt 8/20", "LIVE 6/6 opt 8/8"]):
    add(s, 0, f"header status {i}", 144)
add("1..6 OFF   OK LIVE   CLEAR EXIT", 0, "footer card", 235)
add("ARM <>   OPT ^v   OK CARD   CLEAR EXIT", 0, "footer live", 235)
for s in ["selfcheck 0000 OK  tick 1080", "selfcheck 003F FAIL  tick 1080"]:
    add(s, 0, "selfcheck line", READ)

# --- panel titles ---------------------------------------------------------
for s in ["A BLEND 21 MODES", "B DITHER MATRIX", "C MAP+POSTERISE",
          "D OUTLINE+SHADOW", "E RECOLOUR TOL", "F TAGS + ONION",
          "MODE SWEEP", "MATRIX SWEEP", "TONE SWEEP", "BRUSH SWEEP",
          "TOLERANCE SWEEP", "TAG x MODE"]:
    add(s, 0, "panel title", 109)

# --- in-panel labels ------------------------------------------------------
for s in ["chip = dark>light ramp", "blended with one ink",
          "cov 153 / cov 77", "bayer vs line8 rank",
          "ladder through maps", "i idle w walk a atk",
          "owned: line8 size 8", "sel 20 LINEAR_BURN",
          "walk PINGPONG"]:
    add(s, 0, "stage label", STAGE)
add("raw mapped ramp", 0, "tone caption", STAGE - 8)
add("plane / palette", 0, "replace caption", STAGE - 8)
for s in ["g sel", "g scl", "g tool", "s tool"]:
    add(s, 0, "replace cell", 36)
for s in ["1 D 1", "2 C 2", "3 S 3", "4 C 4"]:
    add(s, 0, "outline cell", 36)
for s in ["duo+4", "fire+3", "ice+2"]:
    add(s, 0, "tone cell", 36)
for s in ["i0", "w1", "a2"]:
    add(s, 0, "anim cell", 36)
for s in ["past=red", "future=blue", "alpha/layer"]:
    add(s, 0, "onion legend", STAGE - 40)

# --- dynamic readout rows (worst case per arm) -----------------------------
for s in ["mode 20 LINEAR_ADDITION cov 176 dither 1",
          "pattern line8 size 8 mask 7 shift 2",
          "map DUOFIRE count 6 posterise 4 levels",
          "w 4 CIRCLE inside 0 border 1 alpha 128",
          "target idx 10 tol 100 entries moved 14",
          "tag attack CYCLE dur 120 scale 256 mode 3",
          "[12] LINEAR_ADDITION", "[20] HARD_MIX 0.255"]:
    add(s, 0, "readout row", READ)

# --- arm tables (filled from main.c below) --------------------------------
SRC = (ROOT / "examples" / "PixeloramaLab" / "src" / "main.c").read_text(encoding="utf-8")

def table(name: str) -> list[str]:
    m = re.search(rf"static const char\* {name}\[ARM_N\] = \{{(.*?)\}};", SRC, re.S)
    assert m, name
    return re.findall(r'"((?:[^"\\]|\\.)*)"', m.group(1))

def block(name: str) -> list[list[str]]:
    """LAW rows: a table of const char* arrays, one sub-list per arm."""
    m = re.search(rf"static const char\* const {name}\[ARM_N\]\[LAW_N\] = \{{(.*?)\n\}};",
                  SRC, re.S)
    if not m:
        return []
    rows = re.findall(r"\{([^{}]*)\}", m.group(1))
    return [re.findall(r'"((?:[^"\\]|\\.)*)"', r) for r in rows]

for i, s in enumerate(table("ARM_HEAD")):
    add(s, 1, f"ARM_HEAD[{i}]", READ)
for i, s in enumerate(table("ARM_CALL")):
    add(s, 0, f"ARM_CALL[{i}]", READ)
for i, s in enumerate(table("ARM_IDENTITY")):
    add(s, 0, f"ARM_IDENTITY[{i}]", READ)
for i, rows in enumerate(block("LAW")):
    for k, s in enumerate(rows):
        add(s, 0, f"LAW[{i}][{k}]", READ)

fails = []
for s, face, label, budget in CASES:
    widths = W0 if face == 0 else W1
    w = measure(s, widths)
    flag = "OVER" if w > budget else "    "
    if w > budget:
        fails.append((label, w, budget, s))
    print(f"{flag} {label:22s} {w:4d}px / {budget:4d}px  {s}")

print()
if fails:
    print(f"TEXT_BUDGET FAIL: {len(fails)} of {len(CASES)} strings overflow")
    sys.exit(1)
print(f"TEXT_BUDGET PASS: {len(CASES)} strings inside their boxes")
