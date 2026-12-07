#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""ARMv5TE build gate for the core graphics sources.

The host regression suite is compiled by a x86 compiler that pulls in standard
headers as a side effect and happily permits exceptions and RTTI. A MediaTek MRE
target is built with `-mthumb -march=armv5te -fno-exceptions -fno-rtti`, where
neither of those liberties holds. That difference is not theoretical: the first
run of this gate failed on VxpBlend2D.cpp, which used `static_cast<size_t>` while
including only its own header, so the module was green in 41 host tests and
unbuildable for the device until `<stddef.h>` was added.

For every source the gate compiles it with the flags read out of a shipped sample
toolchain file - so the gate drifts with the real build instead of diverging from
it - then measures the resulting object's sections:

  * .text / .rodata sizes are recorded, because the documented claim that the
    blend tables cost 192 uint16 of rodata has to come from an ARM object, not
    from counting array literals in a source file.
  * .data and .bss must be empty. Render paths are allocation-free and carry no
    mutable state; a non-zero value here means somebody added a static the
    firmware has no business sharing. .data.rel.ro - the section a PIC-linked
    const struct with a pointer member lands in - is reported apart from .data and
    allowed, because it is relocated once and read-only after that.
  * an optional per-source rodata budget fails the gate when a module grows its
    tables past what the docs promise.
  * the object's undefined symbols are read with objdump's sibling `nm`, and a
    soft-float helper fails the gate. The integer modules compile with no FPU and
    no float source, so a `__aeabi_f*` / `__aeabi_d*` entry means a float crept
    into a render path - the one regression the section sizes cannot see.

Usage:
    python reports/harness_arm_core_gate.py
    python reports/harness_arm_core_gate.py --cxx <arm-none-eabi-g++>

Exit code 0 only when every source built and every section invariant held. Prints
SKIP/0 when the ARM toolchain or the core tree is absent, so a machine without
the SDK is not reported as a failing device build.

Every documented ARM-side number about these modules cites
reports/arm-core-gate/arm-core.json.
"""

import argparse
import datetime
import hashlib
import io
import json
import os
import re
import shutil
import subprocess
import sys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CORE = os.path.join(REPO, "engine", "coremre")
OUT_DIR = os.path.join(REPO, "reports", "arm-core-gate")

ARM_GXX_DEFAULT = "C:/msys64/mingw64/bin/arm-none-eabi-g++.exe"
OBJDUMP_DEFAULT = "C:/msys64/mingw64/bin/arm-none-eabi-objdump.exe"
NM_DEFAULT = "C:/msys64/mingw64/bin/arm-none-eabi-nm.exe"

# The sample whose toolchain file is treated as the device-build contract.
TOOLCHAIN_SAMPLE = os.path.join("examples", "VampireVeilDemo", ".vxpe", "cmake",
                                "toolchain-arm-none-eabi.cmake")

# source -> max rodata bytes the docs promise for that module (None = unbounded)
#
# Năm module Pixelorama đo được rodata = 0 trên ARMv5TE (bảng half-extent của
# outline là ba phép tính per-row, không phải table; posterise/replace/anim cũng
# vậy), nên ngân sách của chúng là 0: thêm một bảng LUT vào đó phải là một quyết
# định có tài liệu, không phải một refactor im lặng.
SOURCES = {
    "src/graphics/VxpBlend2D.cpp": 384,
    "src/graphics/VxpDitherPattern.cpp": 384,
    "src/graphics/VxpToneMap2D.cpp": 0,
    "src/graphics/VxpPosterize2D.cpp": 0,
    "src/graphics/VxpOutline2D.cpp": 0,
    "src/graphics/VxpReplace2D.cpp": 0,
    "src/graphics/VxpAnim2D.cpp": 0,
    "src/graphics/VxpPalette2D.cpp": None,
    "src/graphics/VxpRender2D.cpp": None,
    "src/graphics/VxpSubpix2D.cpp": None,
    "src/graphics/VxpSurface2D.cpp": None,
    "src/graphics/VxpFixedQ14.cpp": 512,  # the 256-entry int16 sine LUT
}

CXX_FLAGS_RE = re.compile(r'set\(CMAKE_CXX_FLAGS\s+"([^"]+)"')
VAR_RE = re.compile(r'\$\{([A-Za-z0-9_]+)\}')

# Soft-float entry points: the aeabi float/double helpers, the int->float
# converters, and libgcc's generic __addsf3/__divdf3 style names. Integer
# helpers (__aeabi_lmul, __aeabi_idiv, mem*/unwind*) deliberately do not match.
FLOAT_SYMBOL_RE = re.compile(
    r"^(?:__aeabi_f|__aeabi_d|__aeabi_[a-z0-9_]+2[fd]$|__aeabi_[fd]2"
    r"|__(?:add|sub|mul|div|neg|eq|cmp|unord|float|fix|flt)(?:sf|df|tf|xf)[0-9]*$)")


def undefined_symbols(nm, obj):
    proc = subprocess.Popen([nm, "-u", obj], stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT, universal_newlines=True)
    out = proc.communicate()[0]
    if proc.returncode != 0:
        raise RuntimeError("%s -u %s exited %d" % (nm, obj, proc.returncode))
    return [line.split()[-1] for line in out.splitlines() if line.split()]


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 16), b""):
            h.update(chunk)
    return h.hexdigest()


def device_cxx_flags(toolchain_path):
    """Return the sample toolchain's C++ flags with its variables expanded."""
    with io.open(toolchain_path, "r", encoding="utf-8", errors="replace") as f:
        text = f.read()
    values = dict(re.findall(r'set\((OBJECT_GEN_FLAGS)\s+"([^"]+)"', text))
    match = CXX_FLAGS_RE.search(text)
    if not match:
        raise RuntimeError("no CMAKE_CXX_FLAGS in %s" % toolchain_path)
    flags = match.group(1)
    for _ in range(4):
        expanded = VAR_RE.sub(lambda m: values.get(m.group(1), ""), flags)
        if expanded == flags:
            break
        for name, val in re.findall(r'set\(([A-Za-z0-9_]+)\s+"([^"]*)"', text):
            values.setdefault(name, val)
        flags = expanded
    return [t for t in flags.split() if t and not t.startswith("-Wl")]


def section_sizes(objdump, obj):
    """Sum the object's sections by base name.

    `objdump -h` prints "Idx Name Size VMA LMA File off Algn", so the name is the
    second token and the size the third; using the first token silently measured
    the index column and reported every section as empty.

    `.data.rel.ro` is counted apart from `.data`, and the test has to be in that
    order because the section names here are `.data.rel.ro.local.<sym>`, which a
    `.data.` prefix test would swallow. The distinction is not cosmetic: a PIC
    object that holds a const struct with a pointer member lands in
    `.data.rel.ro`, i.e. relocated then read-only, which is exactly what
    VxpArtStyle.cpp has shipped with for a while. Real mutable state - `.data`
    with an initialiser, or `.bss` - is what the render paths must never grow, and
    that stays a hard failure.
    """
    proc = subprocess.Popen([objdump, "-h", obj], stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT, universal_newlines=True)
    out = proc.communicate()[0]
    if proc.returncode != 0:
        raise RuntimeError("%s -h %s exited %d" % (objdump, obj, proc.returncode))
    totals = {"text": 0, "rodata": 0, "data": 0, "bss": 0, "data_rel_ro": 0}
    for line in out.splitlines():
        parts = line.split()
        if len(parts) < 3 or not parts[1].startswith("."):
            continue
        name, size = parts[1], parts[2]
        if not re.match(r"^[0-9a-fA-F]+$", size):
            continue
        nbytes = int(size, 16)
        if name == ".text" or name.startswith(".text."):
            totals["text"] += nbytes
        elif name == ".rodata" or name.startswith(".rodata."):
            totals["rodata"] += nbytes
        elif name.startswith(".data.rel.ro"):
            totals["data_rel_ro"] += nbytes
        elif name == ".data" or name.startswith(".data."):
            totals["data"] += nbytes
        elif name == ".bss" or name.startswith(".bss."):
            totals["bss"] += nbytes
    if sum(totals.values()) == 0:
        raise RuntimeError("no sections parsed from %s -h %s" % (objdump, obj))
    return totals


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--cxx", default=ARM_GXX_DEFAULT)
    ap.add_argument("--objdump", default=OBJDUMP_DEFAULT)
    ap.add_argument("--nm", default=NM_DEFAULT)
    ap.add_argument("--out", default=OUT_DIR)
    args = ap.parse_args()

    toolchain = os.path.join(REPO, TOOLCHAIN_SAMPLE)
    if not (os.path.isfile(args.cxx) and os.path.isdir(CORE)
            and os.path.isfile(toolchain)):
        print("SKIP: ARM toolchain or core tree absent (%s / %s)" % (args.cxx, toolchain))
        return 0

    flags = device_cxx_flags(toolchain)
    include = "-I" + os.path.join(CORE, "include").replace(os.sep, "/")
    scratch = os.path.join(args.out, "_scratch")
    shutil.rmtree(scratch, ignore_errors=True)
    os.makedirs(scratch)

    results, failures = [], []
    for rel, budget in sorted(SOURCES.items()):
        src = os.path.join(CORE, rel)
        obj = os.path.join(scratch, os.path.basename(rel) + ".o")
        entry = {"source": rel, "sha256": sha256(src) if os.path.isfile(src) else None}
        if not os.path.isfile(src):
            entry.update(status="missing", stderr="source not found")
            failures.append(entry)
            results.append(entry)
            continue
        cmd = [args.cxx] + flags + [include, "-Os", "-Wall", "-Wextra",
                                    "-c", src, "-o", obj]
        proc = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                universal_newlines=True)
        log = proc.communicate()[0]
        entry.update(command=" ".join(flags), exit=proc.returncode,
                     warnings=log.count("warning:"), stderr_tail=log.strip()[-1200:])
        if proc.returncode != 0:
            entry["status"] = "compile-failed"
            failures.append(entry)
            results.append(entry)
            print("FAIL  %s (exit %d)\n%s" % (rel, proc.returncode, log.strip()[:3000]))
            continue
        sizes = section_sizes(args.objdump, obj)
        entry["sections"] = sizes
        symbols = undefined_symbols(args.nm, obj)
        floats = sorted(s for s in symbols if FLOAT_SYMBOL_RE.match(s))
        entry["undefined"] = symbols
        entry["float_symbols"] = floats
        problems = []
        if floats:
            problems.append("soft-float symbols in the undefined list: "
                            + ", ".join(floats))
        if sizes["data"]:
            problems.append(".data is %d bytes; render modules must hold no "
                            "mutable state" % sizes["data"])
        if sizes["bss"]:
            problems.append(".bss is %d bytes; render modules must allocate "
                            "nothing" % sizes["bss"])
        if budget is not None and sizes["rodata"] > budget:
            problems.append(".rodata is %d bytes, over the documented %d-byte budget"
                            % (sizes["rodata"], budget))
        entry["problems"] = problems
        if problems:
            entry["status"] = "section-invariant-failed"
            failures.append(entry)
        else:
            entry["status"] = "ok"
        results.append(entry)
        print("%-4s %s  text=%d rodata=%d data=%d bss=%d drelro=%d warn=%d flt=%d"
              % ("PASS" if not problems else "FAIL", rel, sizes["text"],
                 sizes["rodata"], sizes["data"], sizes["bss"],
                 sizes["data_rel_ro"], entry["warnings"], len(floats)))
        for p in problems:
            print("      ! %s" % p)

    doc = {
        "method": ("each source compiled with the CMAKE_CXX_FLAGS parsed from "
                   + TOOLCHAIN_SAMPLE.replace(os.sep, "/") +
                   ", then .text/.rodata/.data/.bss summed from arm-none-eabi-objdump -h"),
        "cxx": args.cxx,
        "flags": flags,
        "measured_utc": datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
        "toolchain_file_sha256": sha256(toolchain),
        "totals": {"sources": len(results), "built": sum(1 for r in results if r["status"] == "ok"),
                   "failures": len(failures)},
        "results": results,
    }
    os.makedirs(args.out, exist_ok=True)
    with io.open(os.path.join(args.out, "arm-core.json"), "w", encoding="utf-8",
                 newline="\n") as f:
        json.dump(doc, f, indent=2, sort_keys=False)
        f.write("\n")

    print("")
    print("sources %d  built %d  failures %d"
          % (doc["totals"]["sources"], doc["totals"]["built"], len(failures)))
    print("artifact: reports/arm-core-gate/arm-core.json")
    shutil.rmtree(scratch, ignore_errors=True)
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
