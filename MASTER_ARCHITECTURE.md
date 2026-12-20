# Tricycle Racers — Native Win10/11 x64 Static Recompilation & Rollback
## Master Architecture & Onboarding Document (for Local Models)

> **Purpose:** Give any local model a complete, self-contained mental model of the repo, build system, ABI invariants, subsystem boundaries, and test harnesses so it can safely work on isolated tasks in the background.

---

## 1. What This Project Is

We extracted **Tricycle Racers** (2005, Idigicon / Jeppe Nielsen, Blitz3D v1.90) from its CD image (`Tricycle Racers (Europe).bin` / `.cue`), statically lifted its unencrypted game code (`RCDATA #10/#1111/#1033` `BBModule`, ~338 KB x86, **217 functions / 91,996 instructions** with full symbols) into clean **C11**, and linked it against a custom **native Windows 10/11 x64** runtime featuring:
- **Direct3D 11** renderer (with automatic WARP software fallback & headless offscreen mode)
- **Deterministic arena-backed memory & 3D world** (32-bit guest offsets inside contiguous arenas → `memcpy` snapshots work on x64)
- **GGPO-style rollback netcode** + WinSock2 UDP transport + dual isolated Park-Miller RNG streams
- **Per-Monitor V2 DPI Win32 window**, DIK scancode ↔ VK mapping, dynamic XInput gamepad support, and a pure WinMM `waveOut` software audio mixer.

### Do-Not-Touch Rules
- **NEVER modify or delete:** `Tricycle Racers (Europe).bin`, `Tricycle Racers (Europe).cue`, `extracted\`, or `game_files\`.
- Runtime writable files (`Setup.ini`, `Gfx\options`, `Tracks\*`, `.alphaguitemp`) are routed to `recomp_save\` by `vfs.c`.
- **Original exe caveat:** `game_files\TricycleRacers.exe` is the untouched 2005 DirectDraw 7 / Direct3D 7 binary (16-bit fullscreen default) — it crashes on Win10/11 with *"could not render 3d scene"*. Always build and test **`recomp\build\TrikeRacersRecomp.exe`**.

---

## 2. Repository Layout

Root: `c:\Users\darkp\Documents\Trike-Racers_Win_EN_CD\`

```text
.
├── Tricycle Racers (Europe).bin / .cue   # Original CD image (READ-ONLY)
├── extracted\                            # Raw ISO9660 contents (READ-ONLY)
├── game_files\                           # 305 extracted game files (READ-ONLY)
│   ├── TricycleRacers.exe                # Original Blitz3D v1.90 PE32 EXE
│   ├── Setup.exe / Setup.ini             # Original 800x600x16 config
│   ├── Gfx\                              # 209 PNG/JPG/GUI/B3D/3DS + tracks 0..10, mt, mc
│   ├── Tracks\                           # 44 ASCII RacerTrack files
│   ├── Models\                           # 42 B3D/3DS/PNG assets
│   ├── Sounds\                           # 4 uncompressed 8-bit mono WAVs (no music)
│   └── Language\                         # 0 (EN UI strings), powernames (0..14)
├── recomp_save\                          # Runtime writable save root
├── analysis\                             # Reverse-engineering docs & dumps
│   ├── bbmodule\                         # bbmodule_full.json, bbcode_annotated.asm, SUMMARY.md
│   ├── assets\                           # SUMMARY.md (exact track/model/UI/audio specs)
│   └── compat\                           # SUMMARY.md (ABI, runtime, architecture)
└── recomp\                               # THE ACTIVE PROJECT
    ├── CMakeLists.txt
    ├── tools\
    │   ├── extract_rtsym.py              # Extracts authoritative rtSym table from EXE
    │   ├── gen_dispatch.py               # Generates src/runtime/bb_dispatch.c
    │   └── lift_bbmodule.py              # Lifts #1111 BBModule → src/generated/*.c
    └── src\
        ├── main.c                        # Entry point, CLI, GfxSceneProvider adapter
        ├── rollback_bridge.{h,c}         # Composite snapshot, bb_game_tick_hook, UDP loop
        ├── generated\                    # Auto-generated C11 (do NOT hand-edit; edit lifter!)
        │   ├── game_data.{h,c}           # 10,884 B static data + 417 abs relocs
        │   ├── game_recomp.h             # BBSymId enum (0..249), x86/x87 helpers, 217 protos
        │   └── game_recomp_0..7.c        # 8 shards (217 funcs, 91,996 insns, 0 unhandled)
        ├── runtime\                      # Core Blitz3D runtime & ABI contracts
        │   ├── bb_api.h                  # Frozen BBState & 32-bit guest memory map
        │   ├── bb_subsystems.h           # Frozen C11 interface for world/gfx/plat/audio
        │   ├── bb_signatures.json        # Authoritative 250/250 rtSym metadata
        │   ├── bb_arenas.{h,c}           # Free-list allocators + bb_sim_{save,load,hash}
        │   ├── bb_math.{h,c}             # Deterministic float degree trig, virtual MilliSecs, fx_rng
        │   ├── bb_string.{h,c}           # Arena BBStr* + 9 string builtins
        │   ├── bb_obj.{h,c}              # BBObj, BBType, BBTYPE_VEC, BBArray, __DATA cursor
        │   ├── bb_file.{h,c}             # VFS file/dir I/O + bb_file_resolve_asset()
        │   ├── bb_runtime.{h,c}          # bb_state_init/destroy/load_data/reset
        │   └── bb_dispatch.c             # Generated 250/250 bb_rt_call(BBState*, int sym_id)
        ├── assets\                       # Zero-dependency asset loaders (WIC for PNG/JPG)
        │   ├── vfs.{h,c}                 # Case-insensitive VFS + writable save-root routing
        │   ├── tex_loader.{h,c}          # WIC PNG/JPG → RGBA8 (non-premultiplied)
        │   ├── b3d_loader.{h,c}          # B3D v1 + auto smooth normals + bones/keyframes
        │   ├── mesh3ds_loader.{h,c}      # Static 3DS parser + auto smooth normals
        │   ├── wav_loader.{h,c}          # PCM WAV → interleaved float [-1, 1]
        │   └── asset_test.c              # Sweeps all 305 files in game_files\
        ├── world\                        # Deterministic handle-indexed 3D scene & physics
        │   ├── bb_world.{h,c}            # Entity pool, LH Y-up Z-fwd transforms, bone eval, snapshots
        │   ├── bb_mesh.{h,c}             # Brushes (copied by value into surfaces!), meshes, terrain
        │   ├── bb_collision.{h,c}        # Ellipsoid-vs-poly slide (5-pass), LinePick, terrain pick
        │   ├── bb_world_api.c            # 118 bb_world_* wrappers matching bb_subsystems.h
        │   └── world_test.c
        ├── gfx\                          # Direct3D 11 renderer
        │   ├── gfx_d3d11.{h,cpp}         # D3D11/WARP/headless, HLSL uber-shader, 2D/fonts/textures
        │   └── gfx_test.cpp
        ├── platform\                     # Win32 window, input, audio
        │   ├── platform_win32.{h,c}      # DPI window, DIK↔VK, dynamic XInput, rollback override
        │   ├── audio_winmm.{h,c}         # WinMM waveOut 44.1 kHz stereo mixer + replay suppression
        │   └── platform_test.c
        └── rollback\                     # Standalone deterministic rollback & UDP
            ├── bb_rng.{h,c}              # Blitz3D Park-Miller LCG, dual sim/fx streams
            ├── rollback.{h,c}            # Ring buffer (max 12), CRC32/FNV-1a, replay state machine
            ├── net_udp.{h,c}             # Non-blocking IPv4 WinSock2 UDP (redundant last-8 inputs)
            └── rollback_test.c
```

---

## 3. Core Architecture & Key Invariants

### A. Static Recomp ABI (`bb_api.h`)
- **Single contiguous guest memory buffer** (`BBState.mem`, `BB_MEM_SIZE = 0x2112000` bytes). All Blitz3D pointers inside lifted code are **32-bit unsigned offsets** so native x64 builds preserve exact 32-bit semantics and can snapshot via `memcpy`:
  - `BB_DATA_BASE = 0x1000` (`0x528F0..0x55373` mapped via `BB_DATA_ADDR(orig_off)`)
  - `BB_RTDESC_BASE = 0x11000` (`BB_TYPE_INT/FLT/STR_ADDR`)
  - `BB_STACK_TOP = 0x111FF0`
  - `BB_OBJ_BASE = 0x112000`
  - `BB_ARR_BASE = 0x912000`
  - `BB_STR_BASE = 0xD12000`
  - `BB_HEAP_BASE = 0x1112000`
  - `BB_GFX_BASE = 0x1912000`
- **Calling conventions:**
  - Internal `#1111` calls (`bb_fn__f*`) push a dummy 4-byte return slot (`bb_push32(s, 0u)`) because callees read `arg0` at `[ebp+0x14]` and exit with `s->esp += 4 + N`.
  - Runtime calls (`bb_rt_call(s, BB_SYM_*)`) push **no** return slot (`[esp+0] = arg0`), callee pops `stack_bytes`.
- **x87 rounding:** Blitz3D sets `_control87(0x000A001F, 0x000FFFFF)` (`_PC_24` single-precision rounding). `bb_api.h` provides `bb_f24()` to match this deterministically.
- **Zero raw host pointers inside simulation state** (`BBState` arenas or `BBWorld` pools). Everything in `BBWorld` uses fixed integer handles (`1..N`).

### B. Fixed-Timestep Loop & Rollback Hooks
- The original game already runs at **50 Hz** (`period = 1000 / 50 = 20 ms`).
- **One surgical hook** in `_fgamenew` (`game_recomp_7.c`): `{ _fgameupdate(); UpdateWorld(1.0); }` is replaced with `bb_game_tick_hook(s, 1.0f)` (implemented in `rollback_bridge.c`).
- When rollback is active, `rb_step()` saves/restores the composite snapshot `[TRS1 header, sim_bytes, world_bytes]` (~279 KB typical), overrides inputs via `plat_set_input_override()`, suppresses audio via `audio_set_suppressed(is_replay)`, skips D3D11 rendering via `gfx_set_replay(is_replay)`, and virtualizes `MilliSecs()` to `sim_base_ms + sim_tick * 20`.
- **RNG stream isolation:** Park-Miller LCG (`a=48271, q=44488, r=3399, m=2^31-1`). Because `_ftreeupdate` calls `SeedRnd(tree\seed)` mid-race, 8 visual/tree/particle functions are wrapped with `bb_rng_is_fx`/`bb_rng_use_fx(s, 1)` so they touch `fx_rng_state` instead of `sim_rng_state`.

### C. Asset & Coordinate Conventions
- **Blitz3D world space:** Left-handed, Y-up, Z-forward, Euler order `Ry * Rx * Rz`.
- **`.3ds` models:** Stored on disk as RH Z-up; `bb_mesh.c` converts `(x, z, y)`, normals `(nx, nz, ny)`, `v = 1 - v`, winding `(i0, i2, i1)`.
- **`.b3d` models:** v1 format, `VRTS` lacks pre-baked normals (auto-generated smooth normals in `b3d_loader.c`). Hardcoded `D:/BlitzSource/TriCycleRacer(s)/` prefixes are stripped by `vfs_strip_author_path()`. Only `NewCharacter.b3d` (30 bones) and `Weapon8.b3d` (20 bones) are truly animated; their quaternions are conjugated to match `bb_mat4_from_quat_trs`.
- **Brushes:** Game code calls `CreateBrush`/`LoadBrush` → `CreateSurface`/`PaintSurface` → `FreeBrush`. `BBSurface` copies brush fields **by value** (`has_brush`, `brush_r/g/b/alpha/shininess/blend/fx/tex[]/tex_frame[]`) so freeing a brush does not blank surfaces.
- **`EntityOrder` & cameras (Blitz3D semantics):** Higher order renders **first** (skybox = `+2`, world = `0`), lower order renders **last/on top** (AlphaGUI `cam#552` = `-1`, fade `cam#555` = `-1000`). AlphaGUI places gadgets directly on `cam#552`'s exact near plane (`z = +1.0`), so `gfx_d3d11.cpp` uses `DepthClipEnable = FALSE` for `bucket == 3` (`order < 0`).
- **Missing textures:** In Blitz3D, `LoadTexture`/`LoadAnimTexture`/`LoadImage` **must return `0`** on `NULL`, empty `""`, trailing-slash dirs, or missing files (the game loops `While tex <> 0` and leaves empty UI slots untextured). Never return a magenta/black placeholder texture from `Load*`.
- **Bare asset paths:** `.gui` files store bare filenames like `Font.png` with no `Gfx\` prefix. `bb_file_resolve_asset()` checks raw → `g_cwd\` → `Gfx\` → `Models\` → `Sounds\`.

### D. Input & Platform
- `Gfx\options` stores **DirectInput DIK scancodes** (P1 default: `72, 77, 80, 75, 157` = `NUMPAD8/6/2/4 + RCONTROL`; P2 default: `WASD + LCONTROL`). `platform_win32.c` maps DIK ↔ VK ↔ scan codes (incl. `0xE0` extended flags).
- Window opens DPI-aware, centered `1024×768` bordered/resizable. Logical game coords (`GraphicsWidth()×GraphicsHeight()`, currently `640×480` fallback when `Setup.ini` asks for `800×600×16`) are scaled to/from physical client coords via `plat_set_logical_size()`.
- `bb_plat_monotonic_ms()` calls throttled `plat_pump_if_due()` (4 ms) so tight `MilliSecs()` busy-wait loops never freeze input or `WM_CLOSE`.

---

## 4. Build & Test Commands

Run from **x64 Native Tools Command Prompt** (or after calling `C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat`).
Tools available: MSVC 14.44 (`cl.exe`), CMake 3.31, Ninja 1.12, Python 3.14 (`C:\Users\darkp\AppData\Local\Python\pythoncore-3.14-64\python.exe`), Windows SDK `10.0.22621.0`.

```powershell
# Configure (Embedded debug info avoids sandbox mspdbsrv C1902 errors)
& "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe" `
  -S recomp -B recomp\build -G Ninja `
  -DCMAKE_BUILD_TYPE=RelWithDebInfo `
  -DCMAKE_POLICY_DEFAULT_CMP0141=NEW `
  -DCMAKE_MSVC_DEBUG_INFORMATION_FORMAT=Embedded `
  -DBB_BUILD_TESTS=ON

# Build everything (or omit -DBB_BUILD_TESTS=ON for just the game)
& "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe" `
  --build recomp\build --parallel

# Run standalone tests (all currently PASS)
.\recomp\build\asset_test.exe      # 258/258 assets in game_files\
.\recomp\build\world_test.exe      # 49/49 scene/anim/collision/snapshot checks
.\recomp\build\platform_test.exe   # 265/265 DIK/XInput/DPI/pump/WAV mixer checks
.\recomp\build\rollback_test.exe   # 5/5 RNG/rollback/UDP loopback suites
.\recomp\build\gfx_test.exe        # Headless WARP D3D11 + Font.png + SetBuffer 2D

# Run game rollback self-test (composite snapshot + forced rollback + UDP loopback)
.\recomp\build\TrikeRacersRecomp.exe --selftest-rollback

# Run game headless capture
.\recomp\build\TrikeRacersRecomp.exe --headless --warp --trace `
  --capture recomp\build\test_out.bmp --capture-frames 350 --max-frames 351
```

### Runtime CLI Flags (`TrikeRacersRecomp.exe`)
`--data <dir>` (default `game_files\`), `--save <dir>` (default `recomp_save\`), `--host <port>`, `--join <ip:port>`, `--delay <frames>`, `--rollback <frames>`, `--headless`, `--warp`, `--capture <bmp>`, `--capture-frames <n>`, `--max-frames <n>`, `--selftest-rollback`, `--trace`.

### Code Generation Scripts (only if changing runtime signatures or lifter)
- `recomp\tools\gen_dispatch.py` → regenerates `recomp\src\runtime\bb_dispatch.c` from `bb_signatures.json`.
- `recomp\tools\lift_bbmodule.py` → regenerates `recomp\src\generated\*` from `game_files\TricycleRacers.exe`.

---

## 5. Current Status Snapshot
- **Working:** Full static recompilation compiles & links cleanly; `--selftest-rollback` passes (0 failures, `size=279664 B`, bit-exact replay & UDP loopback); main menu renders full UI + live 3D cutout + posed riders; mouse/keyboard navigate into 1P/2P menu, racer customizer, and race entry; DPI-aware `1024×768` window.
- **Active bugs being worked in main thread:** Race screen stuck on solid blue `(0,0,255)` with magenta/white/cyan bars & overlapping top-left ovals (`g.world_rendered == false` in `bb_gfx_flip` using leftover `_fmenunew` `ClsColor(0,0,255)`); verifying the `LoadTexture("")`→`0` fix removes remaining magenta checker tooltip blocks; 1P/2P hover background switch.
- **Rule for background/local-model work:** Avoid editing `recomp\src\gfx\gfx_d3d11.cpp`, `recomp\src\main.c`, or `recomp\src\runtime\bb_dispatch.c` simultaneously with active bug-fix work — stick to self-contained items in `MINOR_FIXES_BACKLOG.md`!
