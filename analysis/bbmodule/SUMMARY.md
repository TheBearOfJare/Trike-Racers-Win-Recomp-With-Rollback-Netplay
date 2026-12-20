# `TricycleRacers.exe` `BBModule` (`RCDATA #10/#1111/#1033`) Analysis Summary

## 1. Deliverables
- **`bbmodule_full.json`** (457 KB): Complete structured dump — header, 217 routines (`__MAIN` + 216 `_f*` functions with exact start/end/size/insn count/x87 count/internal & runtime calls/globals/arrays/types/strings), 183 globals, 39 arrays, 24 `BBType` descriptors (307 total fields with exact offsets & types), 250 imported Blitz3D runtime symbols (212 `_f*` functions + 35 `__bb*` helpers + 3 data type symbols), `__DATA` (102 `int` entries), `__LIBS` (empty), and string literal pool.
- **`bbcode_annotated.asm`** (94,863 lines): Full Intel-syntax disassembly generated offline via MSVC `dumpbin.exe /disasm:nobytes` (wrapped in a minimal i386 COFF `.obj`; `capstone` wheel unavailable offline in sandbox) with all 10,290/10,290 relative relocations and all absolute relocations annotated inline (symbol names, string literals).

## 2. Binary Layout & Header
| Field | Value |
|---|---|
| Total `#1111` resource size | `623,154` B (`0x98232`) |
| `code_sz` (code + static data) | `349,044` B (`0x55374`) |
| Executable code region (`0x00000..0x528f0`) | `338,160` B (`91,996` instructions) |
| Static data region (`0x528f0..0x55374`) | `10,884` B (strings, globals, arrays, types, `__LIBS`, `__DATA`) |
| Defined symbols | `3,966` (`__MAIN`, 216 `_f*`, 183 `_v*`, 39 `_a*`, 24 `_t*`, 3 `_l_*`, `__LIBS`, `__DATA`, 3,498 labels/literals/vectors) |
| Relative relocations | `10,290` (`100%` matched to instructions) |
| Absolute relocations | `4,184` |
| `__LIBS` (`0x5503c`) | Empty (`00 90 90 90` — zero external user DLL calls) |
| `__DATA` (`0x55040..0x55370`) | `102` integer entries (RGB palettes for `_l_2worldlightcolors`, `_l_2playercharactercolors`, `_l_2tracklightpositions`) |

## 3. Codegen & Static-Recompilation Profile
- **Zero indirect calls** (`0`) and **zero indirect jumps** (`0`). No jump tables, no function pointers, no callbacks, no self-modifying code, no inline SIMD.
- **Pure Blitz3D x87 stack-based codegen**: `6,397` x87 instructions (`fld`: 2,080, `fstp`: 1,631, `fild`: 638, `fmulp`: 633, `faddp`: 446, `fsubp`: 254, `fdivp`: 163, `fucompp`: 134, `fnstsw`: 134, `fistp`: 133, `fchs`: 104, `fsubrp`: 43).
- **Transcendental / float helpers called**: `__bbFPow` (64), `_fsin`, `_fcos`, `_fatan2`, `_fsqr`, `__bbFAbs`, `__bbFSgn`. Note: Blitz3D uses 80-bit x87 intermediates rounded to 32-bit `float` at stores (`fstp dword ptr`).
- **Vector fields in `BBType`s**: 14 `BBVecType` descriptors (`_3.._16`, tag `6`) — `_talphafont` has `_3` (size 257), `_talphagadget` has `_4.._11` (sizes 3–5), `_tplayer` has `_12` (size 3), `_tbezier` has `_13.._16` (sizes 4).
- **Runtime surface (`250` total symbols)**: `212` `_f*` functions (`121` inferred `int_or_ptr`, `96` `void`, `16` `float`, `14` `string`), `35` `__bb*` helpers, `3` data symbols (`__bbIntType`, `__bbFltType`, `__bbStrType`). **Zero networking symbols** and **zero CD-check symbols**.

## 4. Top-Level Architecture & Game Loop
### `__MAIN` (`0x00000..0x02d3f`, 11,584 B)
```text
SeedRnd MilliSecs()
gamefps = 50                    ; 0x32 -> period = 1000 / 50 = 20 ms
ScreenModeNew()                 ; loads Setup.ini
LanguageNew("Language\0")
Collisions 2, 1, 2, 2           ; ellipsoid->polygon slide
Collisions 2, 3, 2, 2
Collisions 2, 4, 2, 2
LoadingScreen()
Repeat
    Select MenuNew()
        Case 0: End
        Case 1: EditorNew()
        Case 2: GameNew(0)      ; quick/single race
        Case 3: GameNew(1)      ; championship
    End Select
Forever
```

### Fixed-Timestep Tweened Loop (`_fgamenew` & `_fmenunew`)
In `_fgamenew` (`0x1e0d6..0x1e1aa`):
- `period = 1000 / _vgamefps` (**20 ms / 50 Hz fixed tick**).
- Busy-waits until `elapsed = MilliSecs() - time != 0`.
- `ticks = elapsed / period`, `tween = Float(elapsed Mod period) / Float(period)`.
- For `k = 1 To ticks`:
  1. If `k == ticks`: `CaptureWorld()`
  2. `time += period`
  3. `GameUpdate()`
  4. `UpdateWorld(1.0)`
- After tick loop: `EmitterRender(_vgamecamera)` (plus split-screen `_vgamecamera2` when `_vmenunumberplayers != 0`), `RenderWorld(tween)`, `FadeUpdate()`, `Flip(0)`.

### `_fgameupdate` Call Order (every 20 ms tick)
1. Countdown / intro / event handling (`_vgameevent`; pause = `-11` / `0xFFFFFFF5`).
2. When `_vgameevent != -11`: `_fplayerupdate()` (16,240 B — input, steering, physics, raycasts, collisions, lap/rank tracking, camera).
3. `_fworldupdate()` (water plane/texture animation).
4. `_fpowerupupdate()` (bobbing/respawn).
5. `_fweaponupdate()` (17,584 B — mines, rockets, plasma, sheep, glue, water cannon, calls `_fbulletupdate()`).
6. `_femitterupdate()` (particles).
7. `_fworldupdatesky(_vgamecamera)`.

## 5. Runtime Split: Core Sim vs Outside Sim
Reachable from `_fgameupdate`: **31 of 216 functions** (calls **78 of 212** `_f*` runtime functions):
- **Only in sim subtree (16)**: `_fcollisionentity`, `_fcollisionnx`, `_fcollisionny`, `_fcollisionnz`, `_fcountcollisions`, `_femitsound`, `_fentitycollided`, `_fentitypick`, `_fjoydown`, `_fjoyxdir`, `_fjoyydir`, `_flightrange`, `_fpositiontexture`, `_frotatesprite`, `_frotatetexture`, `_fsetanimtime`.
- **Shared sim + outside (62)**: entity transform/query (`_fentityx/y/z/pitch/yaw/roll`, `_fpositionentity`, `_fmoveentity`, `_ftranslateentity`, `_frotateentity`, `_fturnentity`, `_faligntovector`, `_fpointentity`, `_fscaleentity`, `_ftformpoint/vector`, `_ftformedx/y/z`, `_flinepick`, `_fpicked*`), mesh/vertex/emitter (`_faddmesh`, `_faddvertex`, `_faddtriangle`, `_fvertexcoords`, `_fvertexcolor`, `_fcreatemesh`, `_fcreatesurface`), math (`_fsin`, `_fcos`, `_fatan2`, `_fsqr`, `_frnd`, `_frand`), timing (`_fmillisecs`), input (`_fkeydown`), string helpers.
- **Outside sim only (134)**: graphics init/modes, file I/O, loaders (`_floadmesh`, `_floadanimmesh`, `_floadtexture`, `_fload3dsound`, `_floadimage`), terrain, 2D draw, GUI/alpha font, `_fupdateworld`, `_fcaptureworld`, `_frenderworld`, `_fflip`, `_fvwait`, `_fcollisions`, `_fseedrnd`, `_fkeyhit`, `_fjoyhit`, `_fmouse*`.

## 6. Determinism & Rollback Findings (Critical!)
1. **Fixed 50 Hz tick loop already exists** — ideal for GGPO-style rollback (20 ms step).
2. **Direct `MilliSecs()` calls inside simulation (`90` total call sites)**:
   - `_fgameupdate` (4), `_fplayerupdate` (5), `_fweaponupdate` (**29**), `_fpowerupupdate` (2), `_fpowerupcollide` (1), `_fworldupdate` (1), `_fbulletnew` (1), `_fbulletupdate` (1), `_femitternew` (1), `_femitterupdate` (4), `_fparticlenew` (1), `_fgamenew` (10).
   - **Action needed:** Replace/virtualize `MilliSecs()` in simulation with a deterministic tick clock (`base_time + tick * 20`), keeping real clock only for outer frame pacing and `_falphagui` UI fades (`_valphadelta`).
3. **Global RNG coupling (`_fseedrnd`: 2, `_frnd`: 55, `_frand`: 15)**:
   - `__MAIN` seeds RNG with `MilliSecs()`.
   - **`_ftreeupdate` calls `SeedRnd(tree\seed)` on the global RNG mid-race!**
   - Visual particles (`_femitterupdate`, `_fparticlenew`) share the global RNG with gameplay (`_fplayerupdate`, `_fweaponupdate`, `_fbulletupdate`).
   - **Action needed:** Isolate tree/particle RNG into a separate stream, and save/restore the single deterministic gameplay RNG state across rollbacks (seed exchanged at match start).
4. **Input polling is cleanly centralized**:
   - In-race controls read only `_fkeydown(_aplayerkey[...])` (in `_fplayerupdate` ×5 and `_fweaponupdate` ×2) plus `_fjoyxdir` (2), `_fjoyydir` (2), `_fjoydown` (1).
   - Pause/menu/skip read `_fkeydown(1)` (Esc), `_fkeyhit`, `_fjoyhit` in `_fgamenew` / `_fwinnernew`.
5. **Physics & collision live inside Blitz3D C++ runtime**:
   - `_fplayerupdate`, `_fweaponupdate`, and `_fbulletupdate` rely on `UpdateWorld(1.0)` ellipsoid-vs-polygon collision + `LinePick` + `EntityPick` + `TFormPoint`/`TFormVector`.
   - For rollback, **either** (a) snapshot/restore Blitz3D entity transform/prev-transform/collision/anim states alongside the 183 globals + 39 arrays + 24 linked-list Types, **or** (b) re-host the statically recompiled C game code on a clean C++ runtime whose entire entity world lives in a trivially snapshottable arena (recommended long-term for cross-platform determinism).
6. **Floating-point determinism**: Lock x87 control word / SSE `float` rounding and use deterministic `pow`/`sin`/`cos`/`atan2`/`sqrt` implementations if cross-CPU/cross-compiler rollback is required.
