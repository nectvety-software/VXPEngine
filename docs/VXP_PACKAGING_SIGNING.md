# Packaging and signing a `.vxp`

Two operations that look like one. **Packaging** assembles the ARM image plus the
tag table and the 86-byte trailer; **signing** is the last write to that trailer
(and, for one of the two routes, to one tag byte). Everything below is measured
on `examples/PocketGearDemo` and re-creatable with
`python reports/harness_pocket_gear_signed.py`; the raw numbers live in
`reports/pocketgear/signing.json`.

## 1. The package

`scripts/build_arm.bat` produces the unsigned package:

| field | value |
| --- | --- |
| path | `examples/PocketGearDemo/build-arm/main/pocket_gear.vxp` |
| size | 395,343 bytes |
| sha256 | `65cfbbef2f4ade4081d98b10a68497e36c496a3c18b98d0bca1c586dc8546c1d` |
| tagpos | 394,924 |
| App ID / Vendor | 7490181 / VXPstore (`project.vxp.json`) |
| RAM tag | 800 KB |
| signature | 0 of 64 bytes non-zero |

The last 86 bytes are the trailer:

```text
offset 0   MARKER  B4 56 44 45 31 30          ("VDE10")
offset 6   cert id, LE32
offset 10  signature, 64 bytes
offset 74  tagpos,   LE32
offset 78  8 zero bytes
```

The RAM tag is not the app's own memory budget. VXPEmu grants
`max(512 KiB, tag × 1024)`, reserves the loaded `PT_LOAD` segment out of it and
then rejects any allocation larger than what is left — the code segment is
effectively charged twice. 800 KB is what the retail games in `VXPstore` ask for
and what this package carries.

## 2. Two signers, two different promises

|  | engine per-app key | retail cert100 key |
| --- | --- | --- |
| tool | `engine/coremre/tools/vxp_signer.py` | `vxpsign.exe go` |
| key | generated per App ID + Vendor, under `%LOCALAPPDATA%\VXPEngine\signing\apps\7490181-VXPstore\private.pem` | the cert100 key in the engine keystore |
| hash | SHA-1 | MD5(MD5(part1) + MD5(tags)) |
| size after | **395,333** (−10 bytes) | **395,343** (unchanged) |
| bytes written | 133 tag bytes + the signature | 1 tag byte + the signature |
| `vxpsign info` | `S30+: PASS` | `S30+: PASS` |
| `vxpsign will-run` | **retail REFUSES** | **RETAIL WILL OPEN** |
| runs on | VXPEmu, dev phones | every S30+ handset |

The engine signer also rewrites the IMSI tag to `*` (its length byte goes 12 → 2
at offset 395,037), which is why the file shrinks by the difference — 11
characters replaced by one. That is a deliberate change of audience (the package
stops being tied to the descriptor's IMSI), not a corruption, but it means the
engine route is **not** byte-neutral.

The retail route is. Its entire footprint on the 395,343-byte package is:

* one tag byte at 394,961: `0x01` → `0x64`, i.e. cert id 1 → 100;
* all 64 signature bytes.

Nothing else moved, and the size did not change. Counting the bytes both ways:
65 of 395,343 differ, and the last one is at 395,330 — inside the trailer.

### The cert id lives in the tag table, not the trailer

`vxpsign info` prints both files' `const` word, and they disagree:

```text
engine-signed  const = B45644453130 64000000   trailer cert id = 100
retail-signed  const = B45644453130 01000000   trailer cert id = 1
```

The retail file — the one the firmware actually accepts — still has `1` in the
trailer word. The value the ROM reads is the tag-table byte. So a tool that only
inspects the trailer will misjudge a real retail signature, and a tool that only
inspects the trailer will also misjudge the fake one.

### Only `will-run` is a verdict

`info` reports `S30+: PASS` whenever appid > 0, certid reads as 100 and the
signature is non-zero. That is true of a signature the ROM cannot decrypt.
`vxpsign will-run` performs the RSA decrypt with the in-ROM retail key, which is
what the firmware does, and it is the only command here whose output means
anything. The gate asserts the two commands **disagree** for the engine key, so
if `info` ever learns to check the key the gate notices instead of quietly
passing.

## 3. Key handling

* Private keys never enter a project folder. The engine's own store is
  `%LOCALAPPDATA%\VXPEngine\signing\`, outside the Git working tree; the retail
  key lives in the keystore next to `vxpsign.exe`.
* The retail key is passed to `vxpsign` as a **bare filename** with the keystore
  as the working directory, so no absolute key path is written into a project, a
  log or a script.
* The project's `scripts/build_arm.bat` and `tools/sign_build.py` contain no key
  material and no key path — only the keystore location, overridable with
  `VXPE_KEYSTORE` / `VXPE_RETAIL_KEY`.
* `app/signing_service.py` owns the cleanup side of the same rule:
  `leaked_signing_artifacts()` scans a project for the exact engine-owned key
  file names and `purge_signing_artifacts()` removes them when a project was
  copied out of an older build. Verified empty for this project.

## 4. The gate

`reports/harness_pocket_gear_signed.py` (registered in `run_windows.bat test`)
checks container integrity, both verdicts, and behaviour:

```text
OK    engine certid: info=PASS (retail opens on 225/220/230)
OK    engine is dev-only: will-run: retail REFUSES (...)
NOTE  engine signer rewrote 133 tag bytes and shifted the package by -10 bytes (IMSI -> '*')
OK    package starts unsigned: will-run: UNSIGNED (all-zero sig) - retail will NOT open.
OK    retail byte-neutral size: 395343 bytes == package 395343
OK    retail touched only cert-id tag: tag diffs [(394961, 1, 100)]
OK    retail wrote only the signature field: 64 of 64 sig bytes changed
OK    retail will run: will-run: ** RETAIL WILL OPEN ** - one file runs on every S30+ phone
OK  boot: state=Stopped frames=62 fps=5
OK  semantics: 4 distinct presentations, card deterministic, live frames animating
OK    behaviour neutral: signed package matches all 5 golden frames
```

The behaviour check re-runs the *same* VXPTest tour that
`reports/harness_pocket_gear.py` gates the unsigned build with, against the
retail-signed file, and requires all five golden frames to match — so the claim
"signing changed nothing" is measured, not assumed. `--shots` keeps the signed
build's own frames under `reports/pocketgear/signed/` for by-eye review.

## 5. Traps found while doing this

* **A size delta means something re-packed the file.** For the retail route a
  changed byte count is a hard failure, not a detail — signing writes 65 bytes
  and reads 65 bytes.
* **`vxpsign info` will tell you a dev build is retail-clean.** Gate on
  `will-run`.
* **The signer keeps a backup of every previous output.**
  `vxp_signer.py:_backup()` copies the target aside with a microsecond timestamp,
  so a gate that re-signs on every test run adds ~395 KB each time. Both
  `tools/sign_build.py` and the gate prune to the newest one.
* **`for /f` cannot parse a quoted program path** in this batch file:
  `for /f ... in ('"C:\...\python.exe" "script.py"')` fails with *"The filename,
  directory name, or volume label syntax is incorrect"* even though the same
  command works when called directly. Keep the batch file trivial and put the
  logic in Python.
* **`.bat` files need CRLF**, and `* text=auto` in `.gitattributes` will store
  them as LF — a bare-LF batch file mis-parses inside parenthesised blocks.
* **The console is cp1252.** `signing_service.describe()` returns a
  diacritic-heavy Vietnamese string that arrives as mojibake through a batch
  file; scripts that print through `cmd` should stay ASCII.
* **Repacking `coremre` does not update the IDE that builds against it.** The
  installed IDE links its *own* bundled core: `app/vxp_runner.py:_core_package_dir()`
  resolves `packaging/coremre/<version>` relative to the IDE root and passes
  `-DCOREMRE_PACKAGE_DIR=<that path>`. Running `tools/pack_core.py` refreshes the
  repository's copy only — a build launched from `C:\Program Files\VXPEngine`
  keeps compiling the core that shipped with the installer. The symptom is a link
  failure such as `undefined reference to 'vxpe_soft3d_mesh16_gouraud'` for a
  function that is plainly declared in the header the compiler just accepted,
  because an example puts `../../engine/coremre/include` on the include path while
  linking the packaged library. Two ways to tell which copy was used: the
  `[Core] coremre <ver> — chữ ký và toàn vẹn OK (N tệp)` line, whose `N` matches
  whichever package the IDE verified (compare it with your freshly packed one),
  and the `coremre.dir/...` object paths in the compile log, which spell out the
  package root. Fix by refreshing the installed `packaging/coremre/<version>`
  (needs admin) or by running the IDE from the repository (`run_windows.bat`).
  `examples/Soft3DShowcase/CMakeLists.txt` now hashes the in-tree headers against
  the package's and fails at *configure* time with the list of skewed files, so
  this stops presenting itself as a core defect.
