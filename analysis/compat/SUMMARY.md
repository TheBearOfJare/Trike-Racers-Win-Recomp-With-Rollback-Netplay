# Technical Analysis: Static Recompilation, Win10/11 Compatibility & Rollback Netcode

Target: `game_files\TricycleRacers.exe` (Blitz3D v1.90, PE32 x86, MSVC 6.0, built 2005-03-02, `ImageBase 0x10000000`, `.reloc` present, `DllChars 0x0000`).  
Companion reports: [analysis/bbmodule/SUMMARY.md](file:///c:/Users/darkp/Documents/Trike-Racers_Win_EN_CD/analysis/bbmodule/SUMMARY.md) and `analysis/bbmodule/bbmodule_full.json`.

---

## 1. Blitz3D Runtime Hosting Mechanism (`TricycleRacers.exe`)

Although compiled as a standalone GUI executable (`characteristics = 0x010E`), `TricycleRacers.exe` statically embeds Blitz3D's `runtime.dll` (still exporting the two standard symbols):

| Export | Ordinal | RVA / VA | Role |
|---|---:|---|---|
| `_bbWinMain@0` | 1 | `0x00001473` / `0x10001473` | PE entry point; initializes runtime, loads `#1111`, parses command line, calls `Runtime::execute`, shuts down |
| `runtimeGetRuntime` | 2 | `0x000013CD` / `0x100013CD` | Returns singleton `Runtime*` (`0x1012ABCC`) with vtable at `0x10100468` |

### `Runtime` Vtable (`0x10100468`)
| Slot | Offset | Function VA | Behavior |
|---:|---:|---|---|
| 0 | `+0x00` | `0x10001043` | `version()` — returns `0x000100BE` (**Blitz3D v1.90**) |
| 1 | `+0x04` | `0x10001049` | `nextSym()` — iterates registered runtime symbols (`std::map` at `0x1012AB90`) |
| 2 | `+0x08` | `0x100010AE` | `symValue(const char*)` — looks up runtime symbol address (`-1` if missing) |
| 3 | `+0x0C` | `0x100010DB` | `startup(HINSTANCE)` — stores `hinst` at `0x1012ABD4` |
| 4 | `+0x10` | `0x100010E7` | `shutdown()` |
| 5–7 | `+0x14..+0x1C` | `0x1000133F..5F` | `asyncStop` / `asyncRun` / `checkmem` stubs forwarding to `0x1012ABD0` |
| 8 | `+0x20` | `0x1000136F` | Runtime error reporting helper |
| 9 | `+0x24` | `0x100010F8` | `execute(void (*pc)(), const char *args, Debugger *dbg)` |

### Startup & Link Sequence (`0x10001473` → `0x10001675`)
1. Calls `GetModuleHandleA(NULL)` → `runtimeGetRuntime()` → `startup(hinst)`.
2. Calls `loadModule()` (`0x10001675`):
   - Iterates every symbol exported by `Runtime::nextSym()` (registered by `bbruntime_link` at `0x10003A30`).
   - **Symbol name munging (`0x100016D6..0x10001883`):**
     - If the raw name begins with `_`: prepend `"_"` (e.g., `_bbStrLoad` → `__bbStrLoad`, `_bbFPow` → `__bbFPow`).
     - Otherwise: strip trailing type/param signature (keep leading alphanumeric characters before non-alnum/`_`), lowercase them, and prepend `"_f"` (e.g., `MilliSecs` → `_fmillisecs`, `#Rnd#from#to` → `_frnd`, `PositionEntity%e#x#y#z%g` → `_fpositionentity`).
   - Inserts `(munged_name, addr)` into `runtime_syms` (`std::map` at `0x1012AB80`).
3. Loads resource `RCDATA` `#10` / `#1111` (`0x457`) / `#1033` (`FindResourceA` → `LoadResource` → `LockResource`, RVA `0x16D398`, file offset `0x12C398`, **623,154 bytes**).
4. Allocates **one contiguous `RWX` slab**: `VirtualAlloc(NULL, code_sz, MEM_COMMIT|MEM_RESERVE /*0x3000*/, PAGE_EXECUTE_READWRITE /*0x40*/)` (base stored at `0x1012ABC0`) and copies the `code` blob (`349,044` bytes).
5. Parses and registers `module_syms` (`0x1012ABA0`), validating every symbol lies in `[base, base + code_sz)`.
6. Applies all **relative relocations** (`*(int32*)(base + off) += (sym_addr - (base + off))`) and **absolute relocations** (`*(int32*)(base + off) += sym_addr`). Symbol resolution (`0x10001A9A`) checks `module_syms` first, then `runtime_syms` (missing symbol triggers `MessageBoxA` + `ExitProcess(0)`).
7. Calls `Runtime::execute((void(*)())base, cmdLine, nullptr)` (`0x100010F8`), which installs SEH exception translation (`0x100012E9`), **configures x87 FPU control word**, calls `bbruntime_run` (`0x1003A990` → `0x10003EF0`), invokes `__MAIN` (`base + 0`), and cleans up all subsystems on return.

### PE Section Summary (`TricycleRacers.exe`)
| Section | VA Range | Virtual Size | Raw Size | Notes |
|---|---|---:|---:|---|
| `.text` | `0x10001000..0x100FF90B` | 1,042,700 B | 1,044,480 B | Generic Blitz3D runtime + CRT + FMOD |
| `.rdata` | `0x10100000..0x1010C806` | 51,207 B | 53,248 B | IAT (`0x10100000`), Runtime vtable (`0x10100468`), exports (`0x1010C7A0`) |
| `.data` | `0x1010D000..0x1016B613` | 386,580 B | 122,880 B | Runtime globals, `rtSym` name strings, PRNG state (`0x1012B9F8`) |
| `.rsrc` | `0x1016C000..0x102055DF` | 628,192 B | 630,784 B | Contains `BBModule` (`#1111`, 623,154 B) + icon/manifest |
| `.reloc` | `0x10206000..0x10214DB3` | 60,852 B | 61,440 B | Base relocations intact (`DllChars = 0x0000`) |

### Key Win32 / Legacy DLL Imports (Runtime-Level)
- **Graphics:** `DDRAW.dll` (`DirectDrawCreateEx`, `DirectDrawEnumerateExA`; D3D7 obtained via COM), `d3dxof.dll` (`DirectXFileCreate`), `GDI32.dll`.
- **Input:** `DINPUT.dll` (`DirectInputCreateEx` — DirectInput 7).
- **Audio:** `WINMM.dll` (`timeGetTime`, `timeBeginPeriod`, waveOut/In, mixer), `MSACM32.dll` (plus embedded FMOD 3.x engine using waveOut/DirectSound).
- **Unused by Game Code:** `WSOCK32.dll`, `DPLAYX.dll` (ordinal 4) — imported by the generic Blitz3D runtime only; **0 network calls** in `#1111`.
- **OS/Misc:** `KERNEL32.dll`, `USER32.dll`, `ole32.dll`, `ADVAPI32.dll` (`RegOpenKeyExA`/`RegQueryValueExA`), `SHELL32.dll`.

---

## 2. Exact `BBModule` (`#1111`) Binary Format

Verified with **0 trailing bytes** (`parsed_end == total_size == 623,154`):

```text
struct BBModule {
    uint32_t code_sz;                 // 349,044 (0x55374)
    uint8_t  code[code_sz];           // single RWX blob (code + data + __LIBS + __DATA)

    uint32_t num_syms;                // 3,966
    struct { char name[]; uint32_t offset; } syms[num_syms]; // null-terminated ASCII

    uint32_t num_rel_relocs;          // 10,290
    struct { char sym[];  uint32_t offset; } rel_relocs[num_rel_relocs];

    uint32_t num_abs_relocs;          // 4,184
    struct { char sym[];  uint32_t offset; } abs_relocs[num_abs_relocs];
};
```

### Internal Layout of `code[0x55374]`
| Offset Range | Size | Contents |
|---|---:|---|
| `0x00000..0x528EF` | 338,160 B | x86 machine code (`__MAIN` at `0x0` + 216 user `_f*` functions; **0 indirect calls, 0 indirect jumps, 0 jump tables**) |
| `0x528F0..0x5503B` | 10,060 B | Writable globals/arrays/type heads + string constants (`0x52904..0x53AC8`, **only 4,548 bytes** cover all 183 `_v*` globals, 39 `_a*` array descriptors, and 24 `_t*` type heads) |
| `0x5503C..0x5503F` | 4 B | `__LIBS` (`00 90 90 90` — **empty**, zero external UserLibs/DLLs) |
| `0x55040..0x55373` | 820 B | `__DATA` (102 Blitz `Data` ints) |

### Runtime Symbol Surface Used by Game (`analysis/bbmodule/bbmodule_full.json`)
Only **247–250** Blitz3D runtime symbols are referenced (out of the entire Blitz3D API):
- **Core `__bb*` helpers (35):** strings (`__bbStrConst`, `__bbStrLoad`, `__bbStrStore`, `__bbStrConcat`, `__bbStrCompare`, ...), objects (`__bbObjNew`, `__bbObjStore`, `__bbObjDelete`, `__bbObjEachFirst/Next`, `__bbObjFromHandle`, ...), arrays (`__bbDimArray`, `__bbUndimArray`), math (`__bbFPow` ×64, `__bbFAbs`, `__bbFSgn`, `__bbMod`).
- **3D scene / entity / mesh / collision (102):** `CreateMesh`/`AddVertex`/`AddTriangle`/`CreateSurface`, `LoadMesh`/`LoadAnimMesh`/`SetAnimTime`, `CreateTerrain`/`ModifyTerrain`, `PositionEntity`/`RotateEntity`/`TurnEntity`/`MoveEntity`/`TranslateEntity`, `Collisions`/`EntityCollided`, `LinePick`/`EntityPick`/`CameraPick`, `UpdateWorld`/`CaptureWorld`/`RenderWorld`.
- **2D gfx / images / text (20):** `Graphics3D`, `Flip`, `VWait`, `BackBuffer`, `DrawImage`, `Text`, `CopyRect`, etc.
- **Input (19):** `KeyDown`/`KeyHit`, `JoyXDir`/`JoyYDir`/`JoyDown`/`JoyHit`, `MouseX`/`MouseY`/`MouseHit`/`MouseDown`, flushers.
- **File / stream / dir (19):** `OpenFile`/`ReadFile`/`WriteFile`, `ReadInt`/`ReadFloat`/`ReadLine`/`ReadByte`, `ReadDir`/`NextFile`.
- **Math / RNG / time (≈15):** `MilliSecs` (90×), `Rnd` (55×), `Rand` (15×), `SeedRnd` (2×), `Sin`/`Cos`/`ATan2`/`Sqr`.
- **Strings (11):** `Len`, `Mid`, `Left`, `Right`, `Instr`, `Upper`, `Lower`, `Asc`, `Chr`.
- **Audio (3 + listener):** `Load3DSound` (1×), `EmitSound` (7×), `FreeSound`, `CreateListener` (2×).
- **Networking / UserLibs / CD checks:** **0**.

*(Per `#9`, only **31 of 216** game functions and **78 of 212** `_f*` runtime calls are reachable inside the core simulation loop `_fgameupdate`.)*

---

## 3. Calling Conventions, FPU Mode & Determinism Findings

### Verified Calling Conventions
| Call Type | Prologue / Stack | Arg Order | Cleanup | Return |
|---|---|---|---|---|
| **Internal `#1111` (`_f*`)** | `push ebx; push esi; push edi; push ebp; mov ebp,esp; sub esp,N` (args start at `[ebp+0x14]`) | Left-to-right at ascending stack addresses (`arg0` at `[esp+0]`, i.e., C right-to-left push) | **Callee-cleanup (`ret N`)** (`__stdcall`-compatible) | `int32`/`BBStr*`/`BBObj*` in `eax`; `float` in x87 `st(0)` |
| **Runtime (`_f*`, `__bb*`)** | Standard MSVC6 Win32 **`__stdcall`** (preserves `ebx, esi, edi, ebp`) | Left-to-right at ascending stack addresses (`[esp+4]`, `[esp+8]`, ...) | **Callee-cleanup (`ret N`)** | `int32`/`ptr` in `eax`; `float` in x87 `st(0)` |

Verified examples in `TricycleRacers.exe`:
- `_bbFPow` (`0x10006AB0`): `fld [esp+4]; fld [esp+8]; call __CIpow; ret 8`
- `_bbObjStore` (`0x10005B50`): `arg0 = [esp+8]` (`BBObj**`), `arg1 = [esp+0xC]` (`BBObj*`); `BBObj` layout: `+0x00` fields, `+0x04` next, `+0x08` prev, `+0x0C` `BBType*`, `+0x10` `ref_cnt`
- `_frnd` (`0x10038AA0`): `arg0 = [esp+4]` (`float from`), `arg1 = [esp+8]` (`float to`), `ret 8`, returns `float` in `st(0)`
- `_fmillisecs` (`0x100035F0`): 0 args, returns `int32` in `eax`
- `BBStr*` wraps an MSVC6 COW `std::string` (`[str+4]` points to `c_str()`, refcount byte at `[ptr-1]`).
- *Note:* In `bbmodule_full.json`, the automated return-type heuristic missed `push eax; fistp [esp]` sites (e.g., classifying `_frnd` as `int_or_ptr`). A lifter should derive authoritative signatures from the Blitz3D `rtSym` strings in `0x1010D000..0x10114000` (which encode exact return/param types: `%`=int, `#`=float, `$`=string).

### Critical FPU / Determinism Discovery: `_control87(_PC_24)`
Inside `Runtime::execute` (`0x10001154..0x10001162`):
```asm
mov  edi, 0FFFFFh
push edi
push 0A001Fh          ; _PC_24 (0x20000) | _RC_NEAR (0x0) | _MCW_EM (0x8001F)
call _control87       ; (0x100997DB)
```
and restored to `0x0009001F` (`_PC_53`) on exit (`0x10001290`).
- Blitz3D runs the entire module in **24-bit single-precision x87 rounding (`_PC_24`)**, round-to-nearest, all exceptions masked — which closely matches IEEE 754 `float` under **SSE2** (`float` ops on x64 or `/arch:SSE2` on x86).
- **Remaining FP divergence risks:**
  1. x87 `_PC_24` still has a 15-bit exponent vs IEEE 754 `float`'s 8-bit exponent (rare overflow/underflow edge cases).
  2. Transcendentals: `_fsin`/`_fcos`/`_fatan2`/`_fsqr` and **`__bbFPow` (`0x10006AB0` → MSVC6 x87 `__CIpow`, called 64×)** can differ by 1 ULP between x87, UCRT, and libm — for cross-machine rollback determinism, use a single pinned SSE2/deterministic math implementation (e.g., `float` + bundled `fdlibm`/custom `powf`/`sinf`/`cosf`/`atan2f`).

### PRNG & Simulation Clock State
- **PRNG (`_frnd` at `0x10038AA0`):** Single `int32` state at `0x1012B9F8` implementing Blitz3D's Park-Miller LCG (`a = 48271`, `q = 44488`, `r = 3399`, `m = 2147483647`). Returns `(state & 0xFFFF) * (1.0f / 65536.0f) + ...` scaled to `[from, to]`.
- **Known rollback hazards (from `#9`):**
  1. **Direct `MilliSecs()` calls inside sim** (90 total, incl. `_fweaponupdate` ×29, `_fplayerupdate` ×5, `_fgameupdate` ×4, `_femitterupdate` ×4, `_fpowerupupdate` ×2) → must be virtualized to deterministic tick clock `tick * 20` ms.
  2. **Global RNG coupling:** `_ftreeupdate` calls `SeedRnd(tree\seed)` mid-race, and particle effects share the global PRNG with gameplay → split cosmetic RNG from gameplay RNG (or snapshot both in full state).
  3. **Already 50 Hz fixed-timestep!** (`_vgamefps = 50`, `period = 20 ms`, accumulator loop with `CaptureWorld` + `_fgameupdate` + `UpdateWorld(1.0)` + `RenderWorld(tween)`).
  4. **In-race input is cleanly centralized:** `_fkeydown(_aplayerkey[...])` + `_fjoyxdir`/`_fjoyydir`/`_fjoydown` in `_fplayerupdate` / `_fweaponupdate`.

---

## 4. Ecosystem & Dependency Research

### Open-Source Blitz3D & Recompilation Tools
- **`blitz-research/blitz3d`** (zlib license): Official open-source Blitz3D engine (`compiler/`, `linker/`, `bbruntime/`, `gxruntime/`). **Exact authoritative reference** for `bbobject`, `bbstring`, `bbmath`, `b3d` loader, and Blitz3D's ellipsoid-vs-polygon slide collision & `LinePick`/`EntityPick` math. However, building it directly on MSVC 2022 is blocked without the legacy **DX7 SDK** (`d3d.lib`, `dinput.lib`, `dplayx.lib`) and closed-source **FMOD 3.x** (`fmod.lib`).
- **`juanjp600/B3DDecomp`** (C#): Open-source Blitz3D/BlitzPlus disassembler & decompiler producing readable `.bb` source (good reference/verification tool, though our `analysis/bbmodule/bbcode_annotated.asm` + `bbmodule_full.json` is already complete).
- **`blitz3d-ng` / BlitzLLVM**: Modernization efforts targeting LLVM/64-bit/cross-platform Blitz3D runtimes (useful architectural reference, not required).

### Direct3D 7 / DirectDraw Wrappers for Windows 10/11
| Wrapper | License | Translation | Best Use / Notes |
|---|---|---|---|
| **DDrawCompat** (narzoul) | **BSD-0** | Intercepts DDraw/D3D1–7 → native GPU driver | **Primary compat recommendation.** Zero-config drop-in `ddraw.dll`, fixes 16-bit palette/color bugs, stuttering, Alt-Tab & timing glitches with native speed & accuracy. No forced widescreen/ReShade. |
| **dgVoodoo2** (Dege) | Closed-source freeware | DDraw/D3D1–8/Glide → **D3D11/D3D12** | **Best enhancement fallback.** Forced internal resolution, AA/AF, windowed/borderless, virtual VRAM, ReShade support. Requires `ddraw.dll` + `d3dim700.dll` + config. |
| **dxwrapper** (elishacloud) | Permissive OSS | DDraw/D3D1–8/DSound/DInput → D3D9 | Swiss-army alternative if DirectInput/DirectSound issues appear alongside D3D7; also supports ASI/hook chaining. |
| **cnc-ddraw** | Permissive OSS | 2D DDraw → D3D9/OpenGL/GDI | **Not recommended** for *Tricycle Racers* (designed for 2D sprite games, not 3D D3D7 polygons). |

### Rollback Netcode Libraries
- **GGPO (`pond3r/ggpo`, MIT license):** Battle-tested C/C++ peer-to-peer rollback library (sync input queue, frame prediction, checksum desync detection, UDP transport). Slightly dated build scripts/WinSock boilerplate, easily wrapped with CMake + MSVC.
- **Custom Fixed-Size Ring-Buffer Rollback (~400–600 LOC C++):** Zero external dependencies; ideal for a 2-player 50 Hz racing game with tiny state snapshots: power-of-two ring buffer of inputs + state blobs, raw WinSock2 UDP with redundant input packets (last N frames per packet), input delay (1–3 frames configurable), and CRC32/xxHash checksum verification.

### Local Environment Readiness (per `#4`)
- **Available now:** MSVC 2022 Build Tools (`cl.exe 19.44.35230` x86 & x64), CMake `3.31.6`, Ninja `1.12.1`, WinSDK `10.0.22621.0` (`ddraw.lib`, `d3d9.lib`, `d3d11.lib`, `dsound.lib`, `dinput8.lib`, `winmm.lib`, `ws2_32.lib`), Zig `0.14.0`, Python `3.14.3` / `3.11.15` / `3.12.13`, `uv 0.13.7`.
- **Missing locally:** Legacy DX7 SDK (`d3d.lib`, `dinput.lib`, `dplayx.lib`), `d3d8.lib`/`d3d8.h`, `d3d9.h`, `fmod.lib`, Ghidra/r2/x64dbg, Rust/cargo.
- **Disk constraint:** ~36 GB free on `C:\` (avoid multi-GB SDKs/LLVM builds).

---

## 5. Architecture Comparison

| Criterion | **A. Static Recomp `#1111` → C/C++ + Modern Custom Runtime** | **B. Static Recomp `#1111` → C/C++ on Patched OSS Blitz3D Runtime** | **C. Original EXE + Proxy Shim DLL + DDrawCompat/dgVoodoo2 + Rollback Hooks** |
|---|---|---|---|
| **Win10/11 Compatibility** | **Native x64/x86** (D3D11/OpenGL + miniaudio/WASAPI + XInput); zero legacy APIs | Relies on DDrawCompat/dgVoodoo2 unless `gxruntime` is rewritten too | **Immediate** via `DDrawCompat` or `dgVoodoo2` drop-in |
| **Effort: Playable on Win11** | High (must implement ~247 runtime APIs + `.b3d` loader + renderer) | High (must fix MSVC6/DX7 SDK/FMOD build blockers first!) | **Very Low** (hours; drop-in wrapper + optional `Setup.ini` tweak) |
| **Effort: Reliable Rollback** | **Low–Medium** once runtime exists (clean arena heap + explicit `Save`/`Load` + deterministic SSE2 float + split RNG) | Medium–High (still must retrofit arena/snapshot into `gxScene`/`bbObject`/collision caches) | **High & Fragile** (must snapshot live MSVC6 CRT heap + C++ `new` entity/collision graphs + D3D7 COM-bound objects) |
| **Physics / Collision Fidelity** | High — **port collision/pick math directly from zlib `blitz-research/blitz3d`** and diff-test against original EXE | Exact (uses Blitz3D C++ directly) | Exact (is the original binary) |
| **Determinism & Sync Risk** | **Low** (single pinned SSE2/deterministic `libm`, virtual `MilliSecs`, split RNG, 0 hidden pointers in state) | Medium (legacy x87 + FMOD/D3D7 side effects) | High (hidden heap/CRT pointers, x87 `__CIpow`, live COM/DirectInput state, mid-race `SeedRnd`) |
| **Cross-Platform / Enhancements** | Native x64, widescreen, 32-bit HDR/AA, unlocked render FPS over 50 Hz sim, Linux/macOS possible | Windows x86 only (unless heavily ported) | Windows x86 only; enhancements limited to dgVoodoo2 |
| **Local Toolchain Fit** | **Excellent** (MSVC 2022 x64 + WinSDK `d3d11.lib` + `ws2_32.lib`, zero legacy SDKs) | **Poor** (missing DX7 SDK `d3d.lib`/`dinput.lib` & `fmod.lib`) | **Excellent** for compat shim (MSVC x86 + WinSDK); poor for full rollback |

### Clear Recommendation: **Two-Track Plan (C-Compat Now → A for Rollback/Port)**
1. **Do NOT attempt full rollback via Option C (live-heap hooking of `TricycleRacers.exe`)** and **do NOT fight Option B's broken DX7/FMOD/MSVC6 build chain.**
2. **Track 1 (Immediate, Low Effort) — Option C (Compat Only):** Run `TricycleRacers.exe` on Win10/11 immediately with **`DDrawCompat`** (BSD-0; fallback **`dgVoodoo2`** for borderless/AA/high-res). Add a minimal MSVC x86 proxy DLL only if needed for XInput gamepad mapping or 32-bit/windowed `Setup.ini` defaults.
3. **Track 2 (Primary Engineering Goal) — Option A (Static Recomp + Clean Modern Runtime):** Because `BBModule` `#1111` is **extraordinarily clean** (338 KB x86, 0 indirect calls/jumps, 0 UserLibs, 0 networking, full symbols, 50 Hz fixed timestep, only 4.5 KB of globals/arrays/type heads, only 78 `_f*` runtime calls in the sim loop), static lifting `#1111` → C/C++ onto a minimal native runtime is both realistic and strictly superior for **deterministic rollback netcode**. Use zlib-licensed **`blitz-research/blitz3d`** strictly as an **algorithmic reference** (copying/adapting pure C++ collision/pick/bezier/b3d logic — zero DX7/FMOD dependency) so physics matches 1:1.

---

## 6. Recommended Milestone Plan

### Phase 0 — Immediate Win10/11 Compatibility (Track 1)
1. Test `game_files\TricycleRacers.exe` with `DDrawCompat` (and `dgVoodoo2` fallback) + `Setup.ini` set to 32-bit color / windowed or borderless.
2. Verify audio (4 WAVs via FMOD), controls, split-screen 2P, and all 44 tracks. Optionally build a tiny MSVC x86 XInput→DirectInput/key shim if modern gamepads fail.

### Phase 1 — Automated `#1111` → C Lifter & Headless Sim Harness (Track 2)
1. Extract exact parameter/return signatures from `TricycleRacers.exe`'s `rtSym` strings (`0x1010D000..0x10114000`) to override the heuristic return types in `bbmodule_full.json`.
2. Write a Python lifter (offline, consuming `bbcode_annotated.asm` + `bbmodule_full.json`) translating all 217 functions to compilable C (register-file / structured-stack model first, or clean SSA expressions for the 31 hot sim functions), enforcing IEEE 754 `float` (SSE2) + deterministic `powf`/`sinf`/`cosf`/`atan2f`.
3. Implement minimal `__bb*` runtime (`BBStr`, arena-backed `BBObj` pool with **integer handle IDs instead of raw pointers** inside snapshots, array descriptors, `__DATA` reader, deterministic Park-Miller RNG split into `sim_rng` and `fx_rng`, virtual `MilliSecs = tick * 20`).
4. Build a headless simulation test harness (`MSVC x64` + `CMake` + `Ninja`) and port the pure-C++ Blitz3D transform hierarchy, ellipsoid-vs-polygon collision, and `LinePick`/`EntityPick` math from `blitz-research/blitz3d` (zlib).

### Phase 2 — Modern Renderer, Assets, Audio & Input
1. Implement D3D11 (using existing WinSDK `d3d11.lib`) or SDL3/raylib backend for the subset of 2D/3D runtime calls actually used by the game (mesh/terrain builders, `.b3d`/`.3ds` loaders, PNG/JPG textures, fog/lighting, split-screen camera viewports, alpha GUI overlays, tweened `RenderWorld(tween)`).
2. Add audio (`Load3DSound`/`EmitSound`/`FreeSound`/`CreateListener` via miniaudio or XAudio2/WASAPI) and unified keyboard + XInput input mapped to a compact `InputFrame` struct (steering/accel/brake/weapon/respawn bits per player).

### Phase 3 — Determinism Verification & Rollback Netcode
1. **Desync torture test (local, no network):** Record a 2-player input replay; run forward once, then run again rolling back every single frame by 7 frames and re-simulating. Assert **bit-exact** CRC32 state-hash match at every tick (fixes any stray `MilliSecs`, `SeedRnd(tree\seed)`, uninitialized fields, or FP edge case).
2. Wire in a **custom ~500-LOC WinSock2 UDP ring-buffer rollback engine** (or MIT-licensed **GGPO**): redundant input packets, 1–3 frame configurable input delay, max 8–12 frame rollback window, per-frame checksum packet, cosmetic audio/particle suppression during re-sim frames.
3. Add simple P2P lobby/direct-IP UI (using the existing `AlphaGUI` system or Dear ImGui overlay) + interpolation polish.
