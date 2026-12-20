# Tricycle Racers Recomp — Minor Fixes & Polish Backlog
## Small, Self-Contained Tasks for Local Models

> **How to use:** Pick **one** item at a time. Each item includes the exact files, need-to-know context, constraints, and how to verify. Do **not** touch `game_files\`, `extracted\`, `.bin`, or `.cue`. Always run the relevant test executable after editing.

---

## 1. Remove Stray Checked-In Build Artifact (`platform_test.exe`)
- **Priority:** Low (cleanup)
- **File:** `recomp\src\platform\platform_test.exe` (and check `recomp\src\gfx\gfx_test.bmp`)
- **Context:** An earlier standalone compile left `platform_test.exe` inside `recomp\src\platform\` (and `gfx_test.bmp` inside `recomp\src\gfx\`). CMake builds tests into `recomp\build\`.
- **Action:** Delete stray binaries/BMPs inside `recomp\src\` and ensure `.gitignore` ignores `*.exe`, `*.obj`, `*.bmp`, `recomp/build/`, and `recomp_save/` (check existing `.gitignore` first so you don't overwrite intentional rules).
- **Verify:** `git status` shows no untracked compiled binaries in `src\`.

---

## 2. Support `16`-bit → `32`-bit Display Mode Fallback & Modern Resolutions
- **Priority:** Medium (UX)
- **Files:** `recomp\src\gfx\gfx_d3d11.cpp` (only mode enumeration functions: `bb_gfx_count_gfx_modes3d`, `bb_gfx_gfx_mode3d_width/height/depth/exists`), `recomp\src\main.c`
- **Context:** `game_files\Setup.ini` defaults to `800\r\n600\r\n16\r\n0\r\n`. Because modern DXGI/D3D11 doesn't expose 16-bit modes, the game falls back to mode 1 (`640×480`), which is why logical UI resolution is `640×480` instead of `800×600` (or higher).
- **Need-to-know:** `_fscreenmodeload` validates `Setup.ini` against `CountGfxModes3D` / `GfxMode3DWidth/Height/Depth`. `_fscreenmodenew` passes `1 + _vscreenmodewindow` to `Graphics3D(w, h, d, mode)`.
- **Action:** Expose `16`-bit aliases or accept `depth == 16` as matching `32`-bit in `GfxMode3DExists` / mode table (including `800×600×32`, `1024×768×32`, `1280×960×32`, etc.) so `Setup.ini`'s `800×600` works natively without falling back to `640×480`.
- **Verify:** `gfx_test.exe` passes; launching with default `Setup.ini` selects `800×600` logical resolution instead of `640×480`.

---

## 3. Clean Up `vfs.h` Directory Listing Helper (Separate `save_root` vs `data_root`)
- **Priority:** Low–Medium (correctness)
- **Files:** `recomp\src\assets\vfs.{h,c}`, `recomp\src\runtime\bb_file.c`
- **Context:** Currently `bb_file_read_dir` uses a separate `bb_file_set_data_root()` workaround because `vfs.h` didn't originally expose a dedicated read-root directory listing function when `save_root` differs from `data_root`.
- **Need-to-know:** Writable directory is `Tracks\` (user-created tracks go into `recomp_save\Tracks\`, shipped tracks live in `game_files\Tracks\`).
- **Action:** Add a clean `vfs_list_dir()` (merging/deduplicating case-insensitively across `data_root` and `save_root`) in `vfs.{h,c}`, add a test case in `asset_test.c`, and simplify `bb_file_read_dir()` to use it.
- **Verify:** `asset_test.exe` passes (`>= 258 pass, 0 fail`) and `ReadDir("Tracks\")` lists all shipped tracks even when `recomp_save\` is empty.

---

## 4. Deduplicate & Quiet Missing Optional Texture Probes
- **Priority:** Low (polish/log hygiene)
- **Files:** `recomp\src\assets\vfs.c` or `recomp\src\gfx\gfx_d3d11.cpp`
- **Context:** The original game loops over numbered assets until `LoadTexture` returns `0` (probing `Leaf4..10.png`, `Bark5..10.png`, `powerup15..20.png`, `CyclePaint1.bmp`). There are also **3 genuinely missing refs** from the original CD: `Gfx\ButtonBackground.png`, `Gfx\EditorPowerUp.png` (referenced by `Editor.gui`), and `Gfx\CyclePaint` (prefix in `#1111`).
- **Action:** Keep deduped logging behind a verbose/`--trace` flag (or downgrade expected numeric probe misses to debug log) so normal launches have clean stderr output.
- **Verify:** Running `TrikeRacersRecomp.exe` without `--trace` produces minimal/clean stderr; with `--trace` still shows missing non-empty paths once.

---

## 5. Fix `bb_file_change_dir` Edge Cases & Path Normalization Tests
- **Priority:** Low (unit test hardening)
- **Files:** `recomp\src\runtime\bb_file.c`
- **Context:** `_falphaguiload` calls `ChangeDir("MainBack.gui")` on a file (not a directory), which Blitz3D silently ignores. That bug was fixed by checking directory existence before updating `g_cwd`, and `bb_file_resolve_asset()` was added for bare filenames like `Font.png`.
- **Action:** Add unit tests covering:
  - `ChangeDir` onto a regular file is a no-op
  - `ChangeDir` with `..`, trailing slashes, mixed `/` and `\`, and wrong case (`"gfx\\"`)
  - `bb_file_resolve_asset()` on empty string `""`, author-prefixed `D:/BlitzSource/TriCycleRacer/Gfx/Font.png`, bare `Font.png`, and nonexistent files.
- **Verify:** Standalone runtime test compiles and passes under MSVC x64 `/W4 /WX /std:c11`.

---

## 6. Guard `0 / Sqr(0)` NaN in Lifted `_fplayerupdate` (Optional Lifter Enhancement)
- **Priority:** Low (already guarded in `bb_world.c` & `bb_collision.c`)
- **Files:** `recomp\src\world\bb_world.c` (reference), `recomp\src\generated\game_recomp_0.c` (do NOT hand-edit; see `recomp\tools\lift_bbmodule.py`)
- **Context:** In the *original* Blitz3D game code (`_fplayerupdate`, `game_recomp_0.c:5963/5981/5999`), when two players overlap exactly (`dist_sq == 0`), the game computes `0.0f / Sqr(0.0f) = -nan(ind)`. Right now `bb_world.c` and `bb_collision.c` safely reject non-finite inputs so nothing crashes or poisons `cam#2`.
- **Action (optional):** Document the exact original bug in `analysis\bbmodule\SUMMARY.md`, or add a tiny defensive check in `bb_player_overlap` if you ever verify exact separation impulse behavior during rollback races. **Do not** break existing determinism/checksums!
- **Verify:** `world_test.exe` (49/49) and `TrikeRacersRecomp.exe --selftest-rollback` (EXIT 0, identical hashes).

---

## 7. Expand `bb_rng` / `rollback` Diagnostics & CLI Help Text
- **Priority:** Low (developer ergonomics)
- **Files:** `recomp\src\main.c` (`--help` / `-h` flag), `recomp\src\rollback\net_udp.c`
- **Context:** `TrikeRacersRecomp.exe` supports `--data`, `--save`, `--host`, `--join`, `--delay`, `--rollback`, `--headless`, `--warp`, `--capture`, `--capture-frames`, `--max-frames`, `--selftest-rollback`, and `--trace`, but there is no clean `--help` output documenting them for players.
- **Action:** Add `--help` / `-h` printing usage, all CLI flags, default controls (P1: Numpad 8/6/2/4 + RCtrl or edit in Options; P2: WASD + LCtrl; XInput gamepads auto-detected), and P2P rollback example commands, then exit `0`.
- **Verify:** `.\recomp\build\TrikeRacersRecomp.exe --help` prints clean usage and exits `0`.

---

## 8. Write a Concise `recomp\README.md`
- **Priority:** Low (documentation)
- **Files:** `recomp\README.md` (new file)
- **Context:** There is currently no README inside `recomp\`.
- **Action:** Summarize how to build (`cmake -S recomp -B recomp\build -G Ninja ...`), how to run single-player / local 2P / online P2P rollback (`--host` / `--join`), controls, and how to run the 5 standalone test suites + `--selftest-rollback`. Note clearly that `game_files\TricycleRacers.exe` is the untouched original 2005 binary and users should run `recomp\build\TrikeRacersRecomp.exe`.
- **Verify:** Commands in README match `recomp\CMakeLists.txt` and `recomp\src\main.c`.

---

## 9. Add a 2-Process Real UDP Rollback Smoke Script
- **Priority:** Medium (testing)
- **Files:** New script in `recomp\tools\test_udp_rollback.ps1` (do not alter core source files)
- **Context:** `--selftest-rollback` runs an in-process UDP loopback test (80 frames, bit-exact hash `0x2e1b78399461055b`). Having a quick PowerShell script that spawns two separate `TrikeRacersRecomp.exe --headless` processes (`--host 7000` and `--join 127.0.0.1:7000`) catches real OS socket/startup ordering bugs.
- **Action:** Write a tiny PowerShell script that launches host + join with timeouts, captures stdout/stderr, checks both exit cleanly (once race-screen bug is resolved), and reports pass/fail.
- **Verify:** Script parses cleanly and flags missing exe or non-zero exits.

---

## 10. Check Left-Edge Panel Sliver in `MainBack.gui` (Visual Polish)
- **Priority:** Low (cosmetic)
- **Files:** Read-only check of `game_files\Gfx\MainBack.gui` and `recomp\src\gfx\gfx_d3d11.cpp`
- **Context:** In `menu_verified.bmp` and the hovering-`1` screenshot, a tilted purple/teal/white sliver appears at `x=0..12` on the far-left edge. `gfx-d3d11` confirmed it is the geometric border of the rotated `MainBack.gui` dirt panel (not a UV wrap bug).
- **Action:** Inspect `MainBack.gui` quad coordinates/scale and compare against the original Blitz3D `CameraZoom` / aspect ratio (`800×600` vs `640×480` fallback). Once Item #2 (`800×600` logical resolution) is fixed, re-check if the sliver disappears automatically before touching any geometry!
- **Verify:** Headless capture `menu_check.bmp` at frame 350 shows clean frame edges.

---

## 11. Keyboard Control Quality-of-Life (Arrow Keys Alias Option)
- **Priority:** Low (UX)
- **Files:** `recomp\src\platform\platform_win32.c`
- **Context:** The original `game_files\Gfx\options` binds Player 1 to **Numpad `8/6/2/4` + Right Ctrl** (DIK `72, 77, 80, 75, 157`), which is awkward on laptops/TKL keyboards without a numpad.
- **Action:** Either document clearly in `README.md` / `--help` how to rebind in the Options menu, OR consider an opt-in CLI flag (e.g. `--arrows-as-numpad`) that maps Arrow keys to Numpad DIKs without breaking `Gfx\options` compatibility or rollback determinism.
- **Verify:** `platform_test.exe` passes (265/265+) and default behavior stays identical when flag is off.

---

## 12. Audit `recomp\src\gfx\gfx_d3d11.cpp` Compiler Warnings Under `/W4 /WX`
- **Priority:** Low (hygiene)
- **Files:** `recomp\src\gfx\gfx_d3d11.cpp` (note: wait until parent thread finishes current edits!)
- **Context:** All standalone tests compile cleanly at `/W4 /WX`, and `CMakeLists.txt` compiles non-generated sources with `/W4 /O2`. Keep any new edits warning-free.
- **Action:** When fixing any of the items above, verify zero new MSVC `/W4` warnings across all edited `.c`/`.cpp` files.
- **Verify:** `cmake --build recomp\build --parallel` emits 0 errors and 0 new warnings.

---

## Items to **Leave to the Main Thread** (Do Not Overlap Right Now)
- **Blue `(0,0,255)` race screen with magenta/white/cyan bars & overlapping top-left ovals** (active root-cause trace in `_fgamenew` / `main.c` / `gfx_d3d11.cpp`).
- **Live verification of the `LoadTexture("")` → `0` fix** for the magenta/black checker tooltip blocks.
- **1P/2P hover background switch** (`media_1797774307791_3f3e329e.jpg` vs `media_1797774310553_ee2cc0f3.jpg`).
