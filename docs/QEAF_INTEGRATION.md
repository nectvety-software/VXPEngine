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

Two packages on this machine both call themselves `2.0.0`, and until this release
they held three different cores:

| package | manifest files | manifest sha-256 (first 16) | `VxpPalette2D.h` |
| --- | --- | --- | --- |
| `C:\Program Files\VXPEngine\packaging\coremre\2.0.0` (before the v4.17 sync) | 1,371 | `9c144f6178f0c572` | present |
| `C:\Program Files\VXPEngine\packaging\coremre\2.0.0` (after) | 361 | see the note below | present |
| `D:\MRE\VXPEngine\packaging\coremre\2.0.0` | 361 | see the note below | present |
| `D:\MRE\VXPEngine\packaging\coremre\1.0.0` | 194 | `9ff70a372d475136` | absent |

The two "after" cells are deliberately empty of a number. `manifest.json` embeds
the sha-256 of every file in the package, the docs are inside the package, and
this page is one of them - so any digest written here is invalidated by the next
edit to any shipped doc, including this sentence. The digest of the current
package is therefore read from the tool, not from a document:
`reports/harness_qeaf_core.py` writes it into `reports/qeaf/integration.json` as
`package_build.package_manifest` on every gate run, and `tools/verify_core.py`
plus the resolver print it. The two frozen rows above are safe to quote because
those packages no longer move.

The 1,371-file row is the interesting one: same version string, same signature
verdict, and 1,013 of its entries were a stray CMake/MSVC build tree that somebody
had configured inside `engine/coremre/tests/` and `tools/pack_core.py` copytree'd
whole. It signed and verified perfectly. `tools/pack_core.py` now filters build
output on the way in and re-scans the staged tree before writing the manifest, so
a package containing `CMakeCache.txt` or a `*.exe` aborts the pack; the staged
package is 361 files, the junk tree moved to `_archive/core-builds-in-tests-20261027/`,
and `tools/sync_core_to_install.ps1` mirrored the fresh package onto the installed
engine, which is why the two rows now agree.

The count moved twice inside this release and both moves were a gate doing its
job, not a mistake found by eye: re-staging to carry the docs the previous
releases promised took the package to 360 entries, and then the packer's own
doc-link rule refused the next pack because `PIXEL_JOINT_TECHNIQUE.md` - a shipped
guide - had started linking this page while this page was not shipped. Shipping
it made 361.

An installer-built engine can therefore still hand a project a *different* core
while reporting the same version. `coremre_sdk.ps1` refuses to pick on version
alone: it verifies the RSA signature and per-file digests with
`tools/verify_core.py`, then requires every header named by `-Require` to exist
on disk, and prints the manifest digest of whatever it selected. The build
script passes the caller's requirements through, so a stale package aborts the
build instead of producing an app that links against the wrong core.

Measured selection for the sample, now with the seven headers this release ships
(`-Require include/graphics/VxpPalette2D.h,VxpSubpix2D.h,VxpBlend2D.h,
VxpToneMap2D.h,VxpOutline2D.h,VxpAnim2D.h,include/action2d/VxpTilemap2D.h`),
verbatim from `coremre_sdk.ps1`:

```text
SELECTED  coremre 2.0.0  files=361  manifest=2fbd1d5b3ad7d9df  C:\Program Files\VXPEngine\packaging\coremre\2.0.0
candidate coremre 2.0.0  files=361  manifest=2fbd1d5b3ad7d9df  D:\MRE\VXPEngine\packaging\coremre\2.0.0
MISSING:<all seven> coremre 1.0.0  files=194  manifest=9ff70a372d475136  D:\MRE\VXPEngine\packaging\coremre\1.0.0
COREMRE_PACKAGE_DIR=C:\Program Files\VXPEngine\packaging\coremre\2.0.0
```

The `manifest=` field in that transcript is a snapshot of one gate run, and for
the reasons above it is the one number on this page that is guaranteed to be
history the moment a shipped doc is edited again - re-pack, and it moves. What
the transcript demonstrates is the shape of the verdict (selected, candidate,
per-requirement `MISSING:` list, and the single `COREMRE_PACKAGE_DIR` the build
then consumes), and the `files=361` agreement between the installed and the
repo package. The live value is in `reports/qeaf/integration.json`.

Before the v4.17 re-stage this check had a second job it was not doing: the
installed 1,371-file package carried `include/graphics/VxpBlend2D.h` but not
`docs/PIXELORAMA_TECHNIQUE.md`, i.e. it was a mid-release snapshot, and a
requirement list naming only the pixel-art headers passed it.

**The documentation gap this page recorded is now closed.** Through v4.16 the
manifest shipped 13 `docs/*.md` while `pack_core.py` staged a 14th
(`POCKETGEAR_PRESENTATION.md`) that was absent from every package on the machine,
and re-staging was deferred because it changes the manifest digest quoted here and
in `reports/qeaf/integration.json`. This release is that re-stage: 16 docs,
including `PIXELORAMA_TECHNIQUE.md` and this page, 361 files, and every number
below re-measured against it.

## The build

`build_core_app.ps1` configures with Ninja and the project's own
`.vxpe/cmake/toolchain-arm-none-eabi.cmake`, and adds
`-DCOREMRE_PACKAGE_DIR=<selected package>` so the `coremre` static library is
compiled out of the package's `src/`, never out of `engine/coremre`.

Measured, clean tree, runs through `reports/harness_qeaf_core.py --build`
against this package (2026-10-27; each `manifest=` value below is the digest of
the package as it existed for that run, so these are run transcripts, not claims
about the package this page ships in):

| run | `.vxp` bytes | seconds | harness verdict |
| --- | --- | --- | --- |
| 1 | 395,343 | 10.6 | re-baseline: `30d7d177bc9991e5 -> 2fbd1d5b3ad7d9df` |
| 2 | 395,343 | 10.3 | reproduced the recorded `.vxp` digest for this manifest |
| 3 | 395,343 | 10.4 | reproduced the recorded `.vxp` digest for this manifest |
| 4 | 395,343 | 10.0 | re-baseline: `2fbd1d5b3ad7d9df -> bb41010b2a2b8e1e`, same `.vxp` digest |
| 5 | 395,343 | 10.3 | re-baseline: `bb41010b2a2b8e1e -> 102bb353b2d0d902`, same `.vxp` digest |
| 6 | 395,343 | 10.4 | reproduced the recorded `.vxp` digest for this manifest |
| 7 | 395,343 | 9.9 | re-baseline: `102bb353b2d0d902 -> a2410ad345db6f10`, same `.vxp` digest |
| 8 | 395,343 | 10.2 | reproduced the recorded `.vxp` digest for this manifest |
| 9 | 395,343 | 11.1 | re-baseline: `a8575da5a31dafc0 -> a8c08ac5e184651f`, same `.vxp` digest |
| 10 | 395,343 | 8.9 | reproduced the recorded `.vxp` digest for this manifest |

`sha256(pocket_gear.vxp) = 81a58368c4af4e32d2511d36399b641dc23b378453723eae69e2837d751454d7`
is identical across those runs, and the harness compares against it - but only
when the recorded build came from the *same package manifest*. A new core release
changes the shipped binary on purpose, so the check is
`manifest == recorded manifest AND digest differs` → real non-determinism, while a
different manifest re-baselines and says so. The rule was introduced the same day
it was needed: the first `--build` after the earlier re-stage failed with
`not reproducible: sha256 3b0a65af... -> 81a58368...`, which was the core growing,
not the toolchain drifting. Runs 1, 4, 5, 7 and 9 are that branch firing again, for
the opposite reason - the package gained a doc or a sentence in a doc and the
binary did not change - so both branches of the rule are now covered by
transcripts rather than by argument. The seconds column is the only part of this
table that is not reproducible: 8.9 to 11.1 s for byte-identical output, which is
why the gate keys on the manifest and the digest and never on elapsed time. Poisoning the recorded digest under an
unchanged manifest reproduces the failure this gate exists for:

```text
FAIL same package manifest, different .vxp digest: the cross-build is not
     deterministic (0000000000000000... -> 81a58368c4af4e32...)
```

The package build is now byte-identical in size to the in-tree build the sample's
frame-hash gate was recorded from (395,343 vs 395,343). It used to be 3,432 bytes
smaller (391,911), and that delta was the packaged snapshot lagging the work tree -
which is exactly why the sample inside the engine tree deliberately prefers
`engine/coremre`, and what re-staging closes.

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
