# coremre as the app-side core inside VXPQeaf

VXPQeaf (`D:\MRE\VXPQeaf Emu`) is a second host for the same guest binaries
VXPEngine ships. It is not a fork of VXPEmu: it emulates ARM Thumb with
Unicorn and resolves the firmware by *exported symbol name*, so nothing in it
knows about VXPEngine unless an app build is pointed at the core package.

This document records the integration that was actually built and the
measurements that prove it. Every number below traces to a file in
`reports/qeaf/` or to `reports/qeaf/integration.json`.

## What "app-side core" means here

`packaging/coremre/2.0.0` is the signed, self-contained app-side core:
`include/`, `src/`, `cmake/UseCoremre.cmake`, `manifest.json`, `manifest.sig`
and the public key only. An app that compiles against it needs nothing else
from the engine work tree. VXPQeaf's own job is unchanged — it still provides
the `vm_*` firmware the core calls into.

So the integration is three tools on the VXPQeaf side plus one gate on the
engine side:

| piece | role |
| --- | --- |
| `tools/coremre_sdk.ps1` | find, audit and select a signed coremre package |
| `tools/build_core_app.ps1` | cross-build a project with `-DCOREMRE_PACKAGE_DIR` |
| `tools/run_core_app.ps1` | boot the result on the native core, press a key, grab the framebuffer |
| `reports/harness_qeaf_core.py` (engine repo) | gate all of the above |

## The version string is not an identity

Two packages on this machine both call themselves `2.0.0`:

| package | manifest files | manifest sha-256 (first 16) | `VxpPalette2D.h` |
| --- | --- | --- | --- |
| `C:\Program Files\VXPEngine\packaging\coremre\2.0.0` | 271 | `d808eee038f37997` | absent |
| `D:\MRE\VXPEngine\packaging\coremre\2.0.0` | 327 | `82145afafcb6a9fb` | present |
| `D:\MRE\VXPEngine\packaging\coremre\1.0.0` | 194 | `9ff70a372d475136` | absent |

An installer-built engine therefore hands a project the *older* core while
reporting the same version. `coremre_sdk.ps1` refuses to pick on version alone:
it verifies the RSA signature and per-file digests with
`tools/verify_core.py`, then requires every header named by `-Require` to exist
on disk, and prints the manifest digest of whatever it selected. The build
script passes the caller's requirements through, so a stale package aborts the
build instead of producing an app that links against the wrong core.

Measured selection for the sample (`-Require
include/graphics/VxpPalette2D.h,include/graphics/VxpSubpix2D.h,include/action2d/VxpTilemap2D.h`):
the 271-file and 194-file packages are rejected as `MISSING:`, the 327-file
package is `SELECTED`.

**One drift this page has measured and deliberately not fixed.** The 327-file
manifest ships 13 `docs/*.md`, and `tools/pack_core.py` now stages a 14th —
`docs/POCKETGEAR_PRESENTATION.md` — that is absent from every package on this
machine (read from `packaging/coremre/2.0.0/manifest.json`). Re-staging would take
the package to 328 files and change the manifest digest above, which invalidates
the digest this page and `reports/qeaf/integration.json` quote and requires
re-signing the core. That is a core release, not a sample change, so the shipped
2.0.0 stays as it is and the gap is recorded here instead of being papered over.
The doc-link check inside `pack_core.py` does not catch it: it only validates
links *out of* files that were staged.

## The build

`build_core_app.ps1` configures with Ninja and the project's own
`.vxpe/cmake/toolchain-arm-none-eabi.cmake`, and adds
`-DCOREMRE_PACKAGE_DIR=<selected package>` so the `coremre` static library is
compiled out of the package's `src/`, never out of `engine/coremre`.

Measured, clean tree, three runs:

| run | `.vxp` bytes | seconds |
| --- | --- | --- |
| 1 | 391,911 | 11.3 |
| 2 | 391,911 | 10.9 |
| 3 | 391,911 | 10.7 |

`sha256(pocket_gear.vxp) = 3b0a65af0eb8914d419c0d0064940d8eb3c467c460f33ed856f815945bf351ed`
is identical across those runs, and the harness compares against it, so a
package that changes the shipped binary is caught rather than noticed later.

The package build is 3,432 bytes smaller than the in-tree build the sample's
own frame-hash gate was recorded from (391,911 vs 395,343). That is the
packaged snapshot lagging the work tree, not a defect; it is the reason the
sample inside the engine tree deliberately prefers `engine/coremre`.

Two PowerShell traps cost real time here and are commented in the script:
`-DMRE_SDK=$env:MRE_SDK` as a bareword argument reaches cmake unexpanded, and
`"a" + "b", "c"` inside `@(...)` parses as `"a" + ("b","c")` and collapses the
whole define list into one argument. Each concatenation needs its own
parentheses.

## The boot

VXPQeaf must be started with `-n`. Without it the process launches the Kotlin
sidecar (`JVM sidecar runtime: ...java.exe` in the log), which cannot load an
ARM ELF at all and exits having done nothing visible.

`reports/qeaf/vxpqeaf-symbol-log.txt` is the emulator's own log of the sample's
firmware surface: 22 distinct `vm_get_sym_entry` lookups, all returning a
non-zero guest address, zero `-> 00000000` misses. The set is the graphics,
timer, keyboard/pen/sysevt callback and `vm_file_*` surface the core requests —
`Bridge.cpp` resolves by name and hands back NULL with a warning on a miss, so
a missing entry would show up as a silent no-op rather than a load error. This
is why the render comparison, not the load, is the real test.

## The render comparison

`ShotRec::capture()` (rail icon 5) writes the guest framebuffer at native
resolution, so the capture is directly comparable with the VXPEmu golden — no
window scaling, no crop guesswork.

`tools/verify_qeaf_capture.py` compares both channel orders and reports both:

| capture | golden | differ as saved | differ after R/B exchange |
| --- | --- | --- | --- |
| `vxpqeaf-pocketgear-card.png` (in-tree build) | `reports/pocketgear/card.png` | 66,382 | **0** |
| `vxpqeaf-packagebuild-card.png` (package build) | same | 66,382 | **0** |
| `vxpqeaf-live-capture.png` (harness, package build) | same | 66,382 | **0** |
| `vxpqeaf-pocketgear-live.png` (unpinned, still animating) | same | 66,535 | 1,115 |

The last row is the control: the same tool, on a frame taken seconds earlier
without pressing `7`, reports 1,115 differing pixels across the 240×320 grab. A
match therefore means "same host, same frozen state", not "the comparison
cannot see a difference". The gate adds a second, independent proof of that: a
one-pixel mutation of a matching capture is rejected with `differing=1`.

So an app compiled against the signed package, cross-built by VXPQeaf's
toolchain and run on VXPQeaf's native core, produces a frame identical to the
one VXPEmu produced for the engine's own build — 76,800 of 76,800 pixels.

## Key input is exercised, not assumed

`run_core_app.ps1 -Press 7` clicks the phone keypad through Win32 mouse events
at the layout constants `drive.ps1` uses. `7` is `ACT_CARD` in the sample, which
calls `card_enter()` and pins mode, anchor, player, camera, score, lives, timer,
animation phase and the PSG blip decay. The capture only matches the golden once
that press lands, so the click → VM key → `vm_reg_keyboard_callback` → app →
framebuffer path is proven by the same 0-pixel result.

## Known VXPQeaf defects found while testing

**`ShotRec::capture()` exchanges red and blue.** `core/ShotRec.cpp:53-59`
fills the buffer as B,G,R,A and `:87` hands it straight to
`sf::Image::create`, which expects R,G,B,A. The saved PNG is therefore
channel-swapped — measured: 66,382 of 76,800 pixels differ from the correct
image, and 0 after the exchange. The live on-screen render is fine; only the
screenshot path is wrong, because the AVI recorder consumes the same buffer as
24-bit BGR, which *is* the correct DIB order. Not fixed here: it needs an MSVC
rebuild of the emulator, and `verify_qeaf_capture.py` reports both orders so the
defect stays visible instead of being silently absorbed. The harness asserts the
defect is still present, so whoever fixes it gets told to update the verifier.

**No headless mode.** `core/VXPQeafEmu.cpp:176` and `:187` construct the
`sf::RenderWindow` on every path, so `--live` needs a desktop session and
cannot run in the CI shell. The default client size is 980x880; the window rect
measured through Win32 is 998x927, which is where `drive.ps1`'s +9 / +38 chrome
offsets come from. `harness_qeaf_core.py` without `--live` is the headless half
of the gate.

**Rail clicks race window activation.** The first click after
`SetForegroundWindow` is occasionally dropped by ImGui; `run_core_app.ps1`
settles for 1.5 s and retries the screenshot up to four times. Observed once
before that fix: `RUN-ABORT ShotRec produced no file`.

**`ArmApp.cpp:85` opens `vxpqeaf_debug.log` relative to the working
directory**, so `run_core_app.ps1` starts the emulator from a temp dir rather
than dropping a log into whatever the caller's CWD was.

**The host does not check app signatures.** `core/ArmApp.cpp:43-53` accepts a
file purely on its magic bytes — `\x7fELF` or a zlib header — and neither
`ArmApp.cpp`, `MreTags.cpp` nor `AppManager.cpp` looks at a certificate. VXPQeaf
will therefore run an unsigned build. That is host behaviour, not an integration
defect, but it means a green `--live` run says nothing about the signing route;
`tools/verify_core.py` on the *core package* is the only signature check in this
pipeline.

## Reproducing

```
:: engine repo, headless half of the gate
python reports/harness_qeaf_core.py

:: plus the clean cross-build and the digest check
python reports/harness_qeaf_core.py --build

:: plus booting VXPQeaf and capturing a fresh frame (needs a desktop)
python reports/harness_qeaf_core.py --build --live
```

`harness_qeaf_core.py` prints `SKIP` and exits 0 when
`D:\MRE\VXPQeaf Emu\tools\coremre_sdk.ps1` is absent, so the engine test suite
stays green on a machine without the second emulator.
