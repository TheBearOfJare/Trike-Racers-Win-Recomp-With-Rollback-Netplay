# Tricycle Racers — Asset Formats & Configuration Summary

Inventory of all **305 files** under [`game_files/`](file:///c:/Users/darkp/Documents/Trike-Racers_Win_EN_CD/game_files/):
- Top-level: 4 files (`TricycleRacers.exe`, `Setup.exe`, `Setup.ini`, `Idigicon Website.url`)
- `Tracks\`: 44 files (all unique MD5, `RacerTrack` ASCII format)
- `Gfx\`: 209 files (168 PNG, 8 JPG, 6 `.gui`, 7 `.3ds`, 5 `.b3d`, 11 championship tracks `0`–`10`, `mc`, `mt`, `Fnames`, `options`)
- `Models\`: 42 files (21 PNG, 17 `.3ds`, 4 `.b3d`)
- `Sounds\`: 4 WAV files
- `Language\`: 2 text files (`0`, `powernames`)

---

## 1. Configuration (`Setup.ini`, `Setup.exe`, `Gfx\options`, `Gfx\Fnames`)

### `Setup.ini` (17 bytes, CRLF text)
Raw contents: `800\r\n600\r\n16\r\n0\r\n`

| Line | Default | Meaning |
|---:|---:|---|
| 1 | `800` | Display width (pixels) |
| 2 | `600` | Display height (pixels) |
| 3 | `16` | Color bit depth (**16-bit default** — primary Win10/11 compat risk!) |
| 4 | `0` | Display mode flag (`_fscreenmodeload` / `_fscreenmodesave`; passed to Blitz3D `Graphics3D` mode) |

### `Setup.exe` (1,449,984 B, Blitz3D PE32 x86)
- Dedicated launcher/config utility compiled with Blitz3D (uses the same AlphaGUI library as the main game).
- `#1111` `BBModule`: 157,129 B (`code_sz=97,952`, 1,088 symbols). Key functions: `_fscreenmodeload`, `_fscreenmodenew`, `_fscreenmodesave`, `_fsetresolution`, plus AlphaGUI functions.
- Loads [`Gfx\Setup.gui`](file:///c:/Users/darkp/Documents/Trike-Racers_Win_EN_CD/game_files/Gfx/Setup.gui) (1 screen `Main`, 4 gadgets; placeholder label shows `1600 x 1200 x 32`, populated at runtime by enumerating Blitz3D `GfxMode*` display modes).
- Window title: `"Tricycle Racers setup.."`. Writes `Setup.ini` (and AlphaGUI temp file `.alphaguitemp`).
- Controls/audio are **not** stored in `Setup.ini` — they live in `Gfx\options`.

### `Gfx\options` (65 bytes, mixed text header + binary)
Read/written by `_fmenuloadoptions` / `_fmenusaveoptions` / `_fmenudefaultoptions`:

| Offset | Type | Default Value | Meaning |
|---:|---|---|---|
| `0x00` | CRLF line | `"TrikeRacerOptions\r\n"` | Magic header (19 bytes) |
| `0x13` | `float32` LE | `1.0` | Sound volume |
| `0x17` | `int32[5]` LE | `72, 77, 80, 75, 157` (`0x48,0x4D,0x50,0x4B,0x9D`) | Player 1 DirectInput/Blitz3D scancodes: Up, Right, Down, Left, Fire (RCtrl) |
| `0x2B` | `int32[5]` LE | `17, 32, 31, 30, 29` (`0x11,0x20,0x1F,0x1E,0x1D`) | Player 2 DirectInput/Blitz3D scancodes: W, D, S, A, Fire (LCtrl) |
| `0x3F` | `uint8[2]` | `0, 1` | Control mode per player (P1=`0`, P2=`1`) |

### `Gfx\Fnames` (1,152 bytes, CRLF text)
- **149** default AI/racer first names (e.g. `Michael`, `Joshua`, ... `Emil`, `Jools`, `Jobs`).

---

## 2. Tracks (`Tracks\` — 44 files, plus `Gfx\0`–`10`, `Gfx\mt`, `Gfx\mc`)

### `RacerTrack` Format (56/56 files validated with 0 errors, 0 leftover bytes)
100% **plain ASCII CRLF-delimited text** (one value per line). Parsed cleanly across all **44** `Tracks\*`, all **11** `Gfx\0`–`10`, and `Gfx\mt`:

1. **Magic**: `"RacerTrack"`
2. **Header (15 lines)**:
   - `h01` (`int`): Sky index (`0`–`7` -> `Gfx\Sky{n}_0..4.png`)
   - `h02`–`h06` (`int`): Always `0` in all 56 shipped files
   - `h07` (`float`): Always `0.0` in all 56 shipped files
   - `h08` (`int`): Ground texture index (`0,1,3,4,5,6,7,8` observed -> `Gfx\Track{n}.png`)
   - `h09` (`int`): Wall texture index (`0`–`4` -> `Gfx\Wall{n}.png`)
   - `h10` (`float`): Track width (always `30.0`)
   - `h11` (`float`): Wall height (always `2.5`)
   - `h12` (`float`): Constant `4.0` (wall/edge parameter)
   - `h13` (`int`): Light/theme preset (`-1`, `0`–`3` -> `Gfx\LightTexture{n}.png` / `Models\Light{n}.3ds`)
   - `h14` (`int`): Bezier subdivision count (always `10`)
   - `n_bez` (`int`): Number of Bezier track segments (`2`–`19` observed)
3. **Bezier Control Points (`n_bez * 8` floats)**:
   - Per segment: 4 2D `(x, z)` points (`x0, z0, x1, z1, cx0, cz0, cx1, cz1` — endpoints + two handles in `[0, 1024]` terrain space).
4. **Segment Connectivity (`n_bez * 2` ints)**:
   - Per segment: two vertex/link indices forming a closed loop (e.g. `n=4`: `(0,2),(1,3),(2,4),(3,0)`).
5. **Terrain Heightmap (`65,536` floats = `256 × 256`)**:
   - Normalized float heights in `[0.0, 1.0]` (flat default `0.25`).
6. **Track Objects**: `n_objs` (`int`, `0`–`236`), followed by `n_objs` records of **7 lines**:
   - `type` (`int`, `0`–`5`; `0` accounts for 1,372 of 1,503 total objects — trees/props)
   - `x, y, z` (`float`)
   - `yaw` (`float`, degrees)
   - `scale` (`float`, always `10.0` in all 56 shipped files)
   - `flag` (`int`, always `4` in all 56 shipped files)
7. **Power-up Spawns**: `n_pu` (`int`, `0`–`70`), followed by `n_pu` records of **4 lines**:
   - `type` (`int`, `0`–`14` — matches the 15 entries in `Language\powernames`)
   - `x, y, z` (`float`)
8. **Point Lights / Track Light Nodes**: `n_lights` (`int`, `0`–`114`), followed by `n_lights` records of **8 lines**:
   - `x, y, z` (`float`)
   - `range` (`float`, always `25.0`)
   - `r, g, b` (`int`, always `255, 255, 255`)
   - `type` (`int`, always `0`)
   - Present in 10 files (`Tracks\Cloudy` 44, `Darkness` 66, `DarkNewOne` 50, `Grey` 26, `Long2` 114, `new` 72, `Night` 40, `Twilight` 56, `WhiteFence` 34, `Gfx\2` 34).

> **Note on Checkpoints/Collision**: There are **no** separate checkpoint or collision mesh sections in `RacerTrack`. Track spline geometry, walls, and lap/checkpoint progression are generated procedurally at load time from the Bezier segments + connectivity + `256×256` heightmap (via `_ftrackload`, `_ftrackloadbezier`, `_fplayertrackposition`).

### World Championship Tracks (`Gfx\0`–`10`) vs `Tracks\`
`Gfx\0`–`10` are the **11 built-in championship tracks**. 10 of 11 are byte-identical (MD5 match) to files in `Tracks\`:

| File | Size | `Tracks\` Match | Bez | Objs | PU | Lights | Sky/Gnd/Wall/Lgt | Height |
|---|---:|---|---:|---:|---:|---:|---|---|
| `Gfx\0` | 393,778 | `TestDualRockets` | 4 | 0 | 8 | 0 | 0/0/0/-1 | `[0.25, 0.25]` |
| `Gfx\1` | 393,815 | `Desert` | 7 | 0 | 0 | 0 | 1/4/0/-1 | `[0.25, 0.25]` |
| `Gfx\2` | 396,204 | `WhiteFence` | 5 | 0 | 36 | 34 | 0/7/4/1 | `[0.25, 0.25]` |
| `Gfx\3` | 406,266 | `WeaponMania` | 10 | 0 | 37 | 0 | 4/3/0/-1 | `[0.25, 0.45]` |
| `Gfx\4` | 401,053 | `Road` | 12 | 2 | 19 | 0 | 0/8/0/-1 | `[0.25, 0.48]` |
| `Gfx\5` | 399,719 | *(unique — no match)* | 4 | 36 | 8 | 0 | 0/0/0/-1 | `[0.25, 0.41]` |
| `Gfx\6` | 395,619 | `HighVelocity` | 5 | 28 | 22 | 0 | 0/0/0/-1 | `[0.25, 0.25]` |
| `Gfx\7` | 411,453 | `GreenMountain` | 5 | 135 | 16 | 0 | 0/0/0/-1 | `[0.25, 1.00]` |
| `Gfx\8` | 405,917 | `GreenHaven` | 7 | 90 | 0 | 0 | 0/6/1/-1 | `[0.08, 0.58]` |
| `Gfx\9` | 410,193 | `Curvy` | 19 | 40 | 42 | 0 | 0/0/0/-1 | `[0.16, 0.54]` |
| `Gfx\10` | 407,921 | `TestingAllWeapons` | 11 | 10 | 52 | 0 | 0/0/0/-1 | `[0.25, 0.53]` |

### Special Track/Scene Files: `Gfx\mt` and `Gfx\mc`
- **`Gfx\mt`** (428,301 B): Standard `RacerTrack` (5 beziers, 5 objs, 9 PUs, sky=1, gnd=4, wall=3, `h=[0.25, 1.00]`). Used for menu/title backdrop. No MD5 match in `Tracks\`.
- **`Gfx\mc`** (423,026 B, 65,717 lines): **Legacy/menu-scene format** (no `"RacerTrack"` magic — starts with blank line): 12-line header (includes 2 3D coordinates), `65,536` (`256×256`) float heights, then `24` objects × 7 lines (`scale=30.0`, `flag=4`). Exact match: `12 + 65536 + 1 + 24*7 = 65717`.

---

## 3. 3D Models (`Models\` & `Gfx\`)

### Format Overview
- **`.b3d` (Blitz3D, version 1)**: 9 files total (4 in `Models\`, 5 in `Gfx\`). All use `VRTS` flags=`0` (position + 1 UV set `tc=1`, **no** pre-baked normals or vertex colors — normals computed by runtime), `TEXS` flags=`1`, `BRUS` blend=`1` / fx=`0`.
- **`.3ds` (3D Studio)**: 24 files total (17 in `Models\`, 7 in `Gfx\`). **All static** (`has_kfdata=False`, **no** embedded texture filenames — textures bound dynamically at runtime).

### `.b3d` Inventory (all 9 files)

| Path | Size | Verts | Tris | Nodes | Bones | Keys | Anim (`frames @ fps`) | Key Flags / Indices | Status |
|---|---:|---:|---:|---:|---:|---:|---|---|---|
| `Models\NewCharacter.b3d` | 30,950 | 453 | 532 | 31 | 30 | 300 | `40 @ 25.0` | `{1,4}` pos+quat at `[1,10,20,30,40]` | **Animated (skinned)** |
| `Models\Trophy.b3d` | 15,407 | 256 | 516 | 31 | 30 | 60 | `40 @ 25.0` | `{1,4}` at `[1]` only (all `w=0`!) | Static (empty rig) |
| `Models\Winner.b3d` | 26,747 | 453 | 532 | 31 | 30 | 60 | `40 @ 25.0` | `{1,4}` at `[1]` only (weighted) | Static (single pose) |
| `Models\Wheel.b3d` | 2,305 | 66 | 60 | 1 | 0 | 0 | `48 @ 24.0` | none | Static |
| `Gfx\Weapon0.b3d` | 2,304 | 66 | 60 | 1 | 0 | 0 | `48 @ 24.0` | none | Static |
| `Gfx\Weapon1.b3d` | 4,336 | 131 | 120 | 1 | 0 | 0 | `48 @ 24.0` | none | Static |
| `Gfx\Weapon8.b3d` | 48,173 | 966 | 1,240 | 21 | 20 | 240 | `48 @ 24.0` | `{1,4}` pos+quat at `[1,2,6,10,14,18]` | **Animated (skinned, sheep)** |
| `Gfx\Weapon9.b3d` | 25,046 | 663 | 960 | 1 | 0 | 0 | `48 @ 24.0` | none | Static (banana) |
| `Gfx\Weapon10.b3d` | 13,030 | 334 | 504 | 1 | 0 | 0 | `48 @ 24.0` | none | Static |

**Renderer / Animation requirements (very light!):**
- Only **2 truly animated meshes**: `NewCharacter.b3d` (30 bones, 5 pos+quat keyframes) and `Gfx\Weapon8.b3d` (loose suicide sheep, 20 bones, 6 pos+quat keyframes).
- Both use **linear position + quaternion slerp** skeletal skinning (`KEYS` flags `1`=pos, `4`=quat; no scale keyframes!).
- Vertex normal generation is required (`.b3d` `VRTS` omits normals).
- **Quirk**: All `.b3d` `TEXS` chunks contain **hardcoded author absolute paths** (`D:/BlitzSource/TriCycleRacer/...`, with a typo `TriCycleRacers` in `Weapon10.b3d`!). Runtime either falls back to basename/directory or overrides via `EntityTexture`.

### `.3ds` Inventory (24 static meshes)
- `Models\Trike0.3ds`–`Trike3.3ds`: 708–984 verts, 236–328 tris (unwelded/per-face verts, no material chunk)
- `Models\Trike4.3ds`–`Trike9.3ds`: 86–138 verts, 172–276 tris (indexed, `default` material)
- `Models\Light0.3ds`–`Light3.3ds`: 16–69 verts, 28–134 tris
- `Models\Pedals.3ds`: 146 verts, 288 tris; `Models\Stand.3ds`: 108 verts, 36 tris; `Models\Wheel.3ds`: 32 verts, 60 tris
- `Gfx\Object5.3ds`: 72 verts, 24 tris
- `Gfx\Weapon2.3ds` (13v/22t), `Weapon4.3ds` (8v/12t), `Weapon6.3ds` (132v/44t), `Weapon11.3ds` (1,116v/372t), `Weapon12.3ds` (516v/172t), `Weapon13.3ds` (558v/186t)

### Character/Trike Textures (`Models\`, 21 PNGs)
- `Body0.png`–`Body9.png`: 256×256, 8-bit RGB (no alpha)
- `Head0.png`–`Head9.png`: 256×256, 8-bit RGB (no alpha)
- `Wheel.png`: 256×256, 8-bit RGBA

---

## 4. 2D Graphics, UI (`.gui`), & Fonts (`Gfx\`)

### Image Formats
- **168 PNGs** (all 8-bit/channel, no `tRNS` chunks):
  - **92** RGB (`color_type=2`), **74** RGBA (`color_type=6`), **1** Grayscale (`Leaf0.png`, `ct=0`), **1** Gray+Alpha (`Leaf2.png`, `ct=4`).
  - **25 interlaced PNGs** (Adam7): `PowerUp0`–`14.png`, `ArrowDown/Up.png`, `Back.png`, `BrushSize.png`, `GameName.png`, `Leaf2.png`, `logo.png`, `Menu0_4.png`, `Objectshadow.png`, `Weapon14.png`.
  - **5 non-power-of-2 PNGs**: `Dir.png` (192×64), `EditorButtons.png` (320×64), `EditorTopButtons.png` (384×64), `Heads.png` (640×64), `Loading.png` (300×300). All other 163 PNGs are power-of-2 (32×32 to 512×512).
  - **Skyboxes**: `Sky0`–`Sky7`: each has a 64×64 icon (`Sky{n}.png`) + 5 faces of 512×512 RGB (`Sky{n}_0..4.png`, no bottom face).
- **8 JPEGs** (8-bit baseline 3-component RGB, non-progressive):
  - `Tex0.jpg`, `tex1.jpg`, `tex2.jpg`, `tex4.jpg`–`tex7.jpg`: 512×512; `tex3.jpg`: **96×96** (non-POT).
- **Bitmap Font**: `Gfx\Font.png` (512×512 RGBA) — 16×16 grid of `32×32` glyphs covering ASCII `0..255` (confirmed in `ToolTip.gui`: `Font.png`, `3`, `32`, `32`, `0`, `255`).
- **Exact Duplicate Textures** (by MD5):
  - `Gfx\Bark0.png` == `Gfx\Bark4.png`
  - `Gfx\LightTexture0.png` == `LightTexture1.png` == `LightTexture2.png` == `LightTexture3.png`
  - `Gfx\tex5.jpg` == `Gfx\tex7.jpg`
  - *(Note: `Gfx\Tex0.png` and `Gfx\Winnerground.png` are both 278,330 B, 512×512 RGB, but have different MD5s.)*

### `.gui` File Format (AlphaGUI — 6 files, CRLF text)
Plain ASCII line-delimited layout files loaded by `_falphaguiload`:
1. `n_screens` (`int`), followed by `n_screens` × `(name, offset_x, offset_y)`.
2. `n_layers` (`int`), followed by `n_layers` × `(name, visible_flag)`.
3. `n_gadgets` (`int`), followed by gadget definitions (name, type, normalized parent/screen rects `x,y,w,h` as floats, default text, flags, texture filename, font metrics `cell_w, cell_h, char_start, char_end`, RGB color, alpha, layer/order indices).

| File | Bytes | Screens | Layers | Gadgets | Notable Screens |
|---|---:|---:|---:|---:|---|
| `Main.gui` | 63,158 | 11 | 12 | 76 | `Main`, `Players`, `Options`, `About`, `Start`, `Worldchampionship`, `Customchampionship`, `Screensaver`, `Presskey`, `1player`, `2player` |
| `MainBack.gui` | 2,813 | 2 | 2 | 3 | `Back`, `BackScreensaver` |
| `Game.gui` | 36,932 | 7 | 7 | 46 | `Main1`, `Main2`, `Raceover`, `Score`, `Winner`, `Worldchampionship`, `Quit` |
| `Editor.gui` | 50,690 | 4 | 10 | 57 | `Front`, `Loadsave`, `Quit`, `New` |
| `Setup.gui` | 3,807 | 1 | 1 | 4 | `Main` |
| `ToolTip.gui` | 1,241 | 1 | 1 | 1 | `Tooltipscreen` |

---

## 5. Audio (`Sounds\`) & Localization (`Language\`)

### `Sounds\` (4 uncompressed PCM WAVs, mono, 8-bit!)
| File | Size | Channels | Bit Depth | Sample Rate | Frames | Duration |
|---|---:|---:|---:|---:|---:|---:|
| `Sound0.wav` | 15,543 B | 1 | 8-bit | 11,025 Hz | 15,499 | 1.406 s |
| `Sound1.wav` | 28,798 B | 1 | 8-bit | 8,000 Hz | 28,754 | 3.594 s |
| `Sound2.wav` | 13,896 B | 1 | 8-bit | 16,000 Hz | 13,852 | 0.866 s |
| `Sound3.wav` | 13,470 B | 1 | 8-bit | 11,025 Hz | 13,382 | 1.214 s |

*(No music files shipped on disc or in `game_files\`.)*

### `Language\` (2 Latin-1 CRLF text files)
- **`Language\0`** (2,338 B): Key/value pairs separated by newlines, `;` comments. Covers menus, options, world/custom championship, race results, and track editor tooltips. (Typos in source: `Envionment`, `Banana peal`.)
- **`Language\powernames`** (217 B): 15 line-delimited power-up names matching IDs `0`–`14`:
  `0` Booster, `1` Mega booster, `2` Rocket launcher, `3` Twin rocket launcher, `4` Mine, `5` Sticky glue, `6` Javelin, `7` Immortal sphere, `8` Loose suicide sheep, `9` Banana peal, `10` Hypnotic eyes, `11` Water cannon, `12` Plasma gun, `13` Helmet of inverse, `14` Defensive matrix.

---

## 6. Hardcoded Paths, Save Files, Registry Keys & Quirks

### Registry & Writable Files
- **Zero game-specific registry keys** in either `TricycleRacers.exe` or `Setup.exe`. Only generic Blitz3D/FMOD runtime strings appear (`Software\Microsoft\Windows\CurrentVersion\Multimedia\MIDIMap`, `software\asio`).
- **Writable files at runtime** (all relative to CWD / install dir):
  - `Setup.ini` (written by `Setup.exe`)
  - `Gfx\options` (written by `TricycleRacers.exe` on Options save)
  - `Tracks\<name>` (written by built-in Track Editor)
  - `.alphaguitemp` (temporary file created by AlphaGUI in both EXEs)
- **No highscore/championship save file** exists in `#1111` strings.

### Case-Sensitivity Mismatches (Critical for Non-Windows / Case-Sensitive VFS)
20+ mismatches between EXE/`.gui` references and on-disk casing:
- **EXE strings**: `Gfx\pointer.png` (`Pointer.png`), `Gfx\objectshadow.png` (`Objectshadow.png`), `Gfx\editorground.png` (`EditorGround.PNG`), `Gfx\maproad.png` (`MapRoad.png`), `Gfx\stand{,1,2,3}.png` (`Stand*.png`), `Gfx\winnerground.png` (`Winnerground.png`), `Gfx\weapon{1,2,7,10}.png` (`Weapon*.png`), `Gfx\powerup` (`PowerUp*`), `Gfx\sky` (`Sky*`), `Gfx\tex` (`Tex0.jpg` vs `tex1..7.jpg`), `Gfx\lighttexture` (`LightTexture*`), `Gfx\track` (`Track*`), `Gfx\wall` (`Wall*`), `Gfx\object` (`Object5*`), `Models\wheel.b3d` (`Wheel.b3d`), `Models\pedals.3ds` (`Pedals.3ds`), `Models\stand.3ds` (`Stand.3ds`), `Models\trike` (`Trike*`), `Models\head`/`body` (`Head*`/`Body*`), plus mixed `gfx\` vs `Gfx\`.
- **`.gui` strings**: `back.png` (`Back.png`), `gamename.png` (`GameName.png`), `heads.png` (`Heads.png`), `line.png` (`Line.png`).

### Missing Assets Referenced in `#1111` / `.gui`
- **`Gfx\ButtonBackground.png`** — referenced in `Editor.gui`, missing on disk.
- **`Gfx\EditorPowerUp.png`** — referenced in `Editor.gui`, missing on disk.
- **`Gfx\CyclePaint`** — path prefix in `TricycleRacers.exe` `#1111`, no matching file in `Gfx\`.

### Compatibility / Porting Takeaways
1. **16-bit default** (`Setup.ini` line 3 = `16`) — modern Win10/11 requires DDraw7/D3D7 wrapper or switching to 32-bit mode.
2. **All data formats are trivial** — `RacerTrack`, `.gui`, `Language\*`, `Setup.ini`, and `Fnames` are plain CRLF ASCII; only `Gfx\options` mixes a text header with 46 bytes of LE binary.
3. **Lightweight 3D requirements** — only 2 skeletal-animated `.b3d` meshes (`NewCharacter.b3d`, `Weapon8.b3d`) needing pos+quat linear/slerp skinning, vertex normal generation, and runtime texture binding (ignoring embedded `D:/BlitzSource/...` paths).
4. **Texture loader requirements** — must handle 25 Adam7 interlaced PNGs, grayscale/gray+alpha PNGs (`Leaf0.png`, `Leaf2.png`), 5 non-POT PNGs, and 1 non-POT JPEG (`tex3.jpg`, 96×96).
5. **Audio loader requirements** — 8-bit unsigned mono PCM WAVs at 8,000 / 11,025 / 16,000 Hz (modern audio APIs usually expect resampling to float32/int16 stereo).
6. **File I/O shim** — any cross-platform/modern runtime must use **case-insensitive path lookup** and redirect writable files (`Setup.ini`, `Gfx\options`, `Tracks\*`, `.alphaguitemp`) out of read-only directories if installed under `Program Files`.

