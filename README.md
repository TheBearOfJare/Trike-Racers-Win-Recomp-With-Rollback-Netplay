# Tricycle Racers — Native Win10/11 x64 Static Recompilation & Rollback

A modern native Windows 10/11 x64 static recompilation of **Tricycle Racers** (2005, Idigicon / Jeppe Nielsen), originally built with Blitz3D v1.90 and DirectDraw 7 / Direct3D 7. All 217 original game routines (~92K x86 instructions) are lifted into clean C11 and linked against a custom runtime featuring:

- **Direct3D 11** renderer (with automatic WARP software fallback & headless offscreen mode)
- **Static VC++ CRT (`/MT`)** — testers on fresh Windows 10/11 PCs need no redistributable installs
- **Auto-detected `game_files\` & `recomp_save\`** — double-click the exe from anywhere without passing `--data`
- **Deterministic arena-backed memory** with fast dynamic-only world snapshots (`bb_world_save_fast`) and a canonical gameplay checksum (`state_checksum`)
- **8-player host-relay GGPO-style rollback engine** (`RB_MAX_PLAYERS = 8`, dual isolated Park-Miller RNG streams, deterministic 50 Hz fixed timestep, frame-locked race countdown)
- **Full-screen per-peer camera** in online/multiplayer races (offline 2P split-screen preserved)
- **Themed 8-player Lobby Browser** (`F2` or `--lobby`) reusing base-game assets (`Winnerground.png`, `GameName.png`, `Font.png`), supporting:
  - **LAN UDP broadcast discovery** (`UDP 7001` beacons / `UDP 7000` game traffic)
  - **Optional Epic Online Services (EOS)** Lobbies + P2P Relay (`-DBB_ENABLE_EOS=ON`, zero port forwarding, DeviceID login)
  - **Optional Cloudflare Worker** HTTP directory (`recomp/server/cloudflare-worker/`, built-in `winhttp.lib` client)
- **Per-Monitor V2 DPI-aware windowing**, DIK scancode ↔ VK mapping (live Arrow→Numpad alias), dynamic XInput gamepad support
- **Pure WinMM `waveOut` software audio mixer** (with replay suppression during rollback)

## Current Status

- ✅ **Single-player & offline 2P split-screen:** Playable (menus, AlphaGUI text, racer customizer, 3D tracks, terrain collision, AI, items, sound).
- ✅ **Synced 2P LAN multiplayer:** Working with full-screen per-peer cameras, fixed 2D `_aplayerkey` controls, fast dynamic snapshots, and verified bit-identical entity hashes across instances.
- ✅ **8-player host-relay rollback engine:** Verified in automated loopback tests (`rollback_test` 5/5, `--selftest-rollback` 4/4 including 8P packet loss).
- 🚧 **Epic Online Services (EOS) online play:** SDK build, DeviceID login, lobby UI (`ONLINE (EOS)` default + `LAN ONLY` toggle), embedded gitignored config fallback, and `rollback_bridge` P2P packet relay are implemented; cross-PC live EOS race testing is in progress.
- See [recomp/BACKLOG.md](recomp/BACKLOG.md) for tracked visual/UI polish items (railing culling angle, countdown startlight overlay, standings text clipping, head rotation animation, lobby scaling, cursor resize alignment).

---

## Quick Start

### Prerequisites

- Windows 10/11 x64
- Visual Studio 2022 Build Tools (MSVC 14.44+)
- CMake 3.31+ & Ninja
- Python 3.14+ (optional — only needed to re-run lifter/generator scripts)
- *(Optional)* EOS C SDK placed in `recomp/third_party/eos/SDK/` — see [recomp/server/eos/README.md](recomp/server/eos/README.md)

### Building

```powershell
# Configure (add -DBB_ENABLE_EOS=ON if the EOS C SDK is installed)
cmake -S recomp -B recomp\build -G Ninja `
  -DCMAKE_BUILD_TYPE=RelWithDebInfo `
  -DCMAKE_POLICY_DEFAULT_CMP0141=NEW `
  -DCMAKE_MSVC_DEBUG_INFORMATION_FORMAT=Embedded `
  -DBB_BUILD_TESTS=ON

# Build
cmake --build recomp\build --parallel
```

### Packaging a Playtest Zip

```powershell
# Binaries + EOSSDK-Win64-Shipping.dll (if built with EOS) + README_PLAYTEST.txt
.\recomp\tools\package_release.ps1 -Version "v0.1"

# Rebuild first, then zip
.\recomp\tools\package_release.ps1 -Version "v0.1" -Build

# Include game_files\ (private friend playtests only — do NOT distribute publicly)
.\recomp\tools\package_release.ps1 -Version "v0.1-playtest" -Build -IncludeGameFiles
```

Output is written to `recomp/dist/TrikeRacersRecomp-<version>.zip` with size and SHA-256 hash.

### Running the Game

| Mode | Command | Description |
|------|---------|-------------|
| **Single Player / Menu** | `recomp\build\TrikeRacersRecomp.exe` | Launches straight into the main menu (`game_files\` auto-detected) |
| **Lobby Browser (LAN / EOS)** | `recomp\build\TrikeRacersRecomp.exe --lobby` *(or press `F2` on menu)* | Browse/host 2–8 player rooms (`ONLINE (EOS)` default when logged in, or `LAN ONLY`) |
| **Quick LAN Host** | `recomp\build\TrikeRacersRecomp.exe --lan-host "My Lobby" --max-players 8` | Opens directly into a hosted lobby room |
| **Direct Host (UDP)** | `recomp\build\TrikeRacersRecomp.exe --host 7000 --delay 2 --rollback 8` | Host rollback session directly on UDP `7000` |
| **Direct Join (UDP)** | `recomp\build\TrikeRacersRecomp.exe --join <ip>:7000 --delay 2 --rollback 8` | Join rollback session directly |
| **Headless Capture** | `recomp\build\TrikeRacersRecomp.exe --headless --warp --capture output.bmp --capture-frames 350 --max-frames 351` | Render offscreen BMP via WARP |

### Controls

| Player | Keyboard | Gamepad | Notes |
|--------|----------|---------|-------|
| **Player 1** | **Arrow keys** or Numpad `8/6/2/4` + **Right Ctrl** | XInput auto-detected | Rebindable in Options |
| **Player 2** | **WASD** + **Left Ctrl** | XInput auto-detected | Local 2P split-screen |

### Test Suites

```powershell
.\recomp\build\asset_test.exe                  # 258/258 assets in game_files\
.\recomp\build\world_test.exe                  # 59/59 scene/anim/collision/snapshot checks
.\recomp\build\platform_test.exe               # 271/271 DIK/Arrow/XInput/DPI/pump/WAV checks
.\recomp\build\rollback_test.exe               # 5/5 RNG/rollback/8P host-relay/beacon suites
.\recomp\build\gfx_test.exe                    # Headless WARP D3D11 + Font.png + SetBuffer 2D
.\recomp\build\TrikeRacersRecomp.exe --selftest-rollback  # 4/4 integrated self-tests (incl. 8P loopback)
```

---

## Important Notes

### Do Not Use the Original Executable

`game_files\TricycleRacers.exe` is the untouched 2005 DirectDraw 7 / Direct3D 7 binary. It crashes on Windows 10/11 with *"could not render 3d scene"*. Always run:

```text
recomp\build\TrikeRacersRecomp.exe
```

### Networking Ports

- **UDP `7001`:** LAN broadcast **discovery beacons** (Lobby Browser).
- **UDP `7000`:** **Game traffic / host-relay** port (LAN & direct UDP mode).
- **EOS mode (`-DBB_ENABLE_EOS=ON`):** Uses Epic's P2P relay fallback — **no port forwarding needed**.

### File Layout

| Path | Purpose |
|------|---------|
| `game_files\` | Original game assets (READ-ONLY) |
| `recomp_save\` | Runtime writable saves, tracks, options, optional `eos.ini` / `lobby.ini` |
| `recomp\src\generated\` | Statically lifted C11 game code (`217` routines) |
| `recomp\src\runtime\` | Arena-backed Blitz3D runtime, `bb_signatures.json`, `250/250` dispatch |
| `recomp\src\world\` | Scene graph, procedural meshes, bone animation, collision, fast snapshots |
| `recomp\src\gfx\` | Direct3D 11 renderer + WARP fallback + 2D/font overlay |
| `recomp\src\platform\` | Win32 DPI window, DIK/XInput input, WinMM audio mixer |
| `recomp\src\rollback\` | Dual-stream Park-Miller RNG, 8P rollback ring buffer, host-relay UDP v2 |
| `recomp\src\net_eos\` | Optional EOS Lobbies + P2P Relay backend |
| `recomp\server\eos\` | EOS Developer Portal & SDK setup guide |
| `recomp\server\cloudflare-worker\` | Optional Cloudflare Worker HTTP lobby directory |
| `recomp\tools\package_release.ps1` | Release zip packager for playtesters |
| `recomp\BACKLOG.md` | Tracked minor fixes and polish backlog |

### CLI Flags Reference

| Flag | Description | Default |
|------|-------------|---------|
| `--data <dir>` | Game data directory | auto-detected `game_files\` |
| `--save <dir>` | Save directory | auto-placed `recomp_save\` |
| `--lobby` | Open the 8-player Lobby Browser on launch | false |
| `--lan-host <name>` | Launch directly into a hosted lobby room | - |
| `--max-players <2..8>` | Max players for hosted lobby | `8` |
| `--discovery-url <url>` | Optional HTTP discovery directory URL | from `lobby.ini` |
| `--host <port>` | Host direct UDP rollback session | - |
| `--join <ip:port>` | Join direct UDP rollback session | - |
| `--delay <frames>` | Input delay frames | `2` |
| `--rollback <frames>` | Rollback window frames (max `12`) | `8` |
| `--headless` | Offscreen rendering without a window | false |
| `--warp` | Force D3D11 WARP software renderer | false |
| `--capture <bmp>` | Capture backbuffer to BMP | - |
| `--capture-frames <n>` | Frame index to capture | - |
| `--max-frames <n>` | Exit after N frames | - |
| `--selftest-rollback` | Run integrated rollback self-test suite | false |
| `--trace` | Enable verbose runtime trace output | false |

---

## Troubleshooting

- **"Could not render 3d scene":** Expected if launching `game_files\TricycleRacers.exe`. Use `recomp\build\TrikeRacersRecomp.exe`.
- **`[gfx_d3d11] MISSING texture: 'Gfx/Leaf4.png'` etc.:** Harmless diagnostic output — the original game probes `Leaf0..10`, `Bark0..10`, and `powerup0..20` in loops and expects `0` for unused indices.
- **LAN rooms not visible across PCs:** Allow inbound UDP `7000` and `7001` in Windows Firewall and confirm Wi-Fi client isolation is off (or use **EOS** / Tailscale / ZeroTier).
- **EOS secrets & Git:** Never commit `recomp_save/eos.ini` or `recomp/src/net_eos/eos_local_config.h` — both are `.gitignore`d.

## License & Credits

Fan-made preservation/modernization project for **Tricycle Racers** (2005, Idigicon / Jeppe Nielsen). Original disc files and `game_files\` remain untouched and subject to their original licensing. Do not redistribute copyrighted `game_files\` publicly.
