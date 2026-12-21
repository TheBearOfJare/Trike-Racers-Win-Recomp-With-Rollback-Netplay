# Tricycle Racers — Native Win10/11 x64 Static Recompilation & Rollback

A modern native Windows 10/11 x64 reimplementation of **Tricycle Racers** (2005, Idigicon / Jeppe Nielsen), originally built with Blitz3D v1.90 and DirectDraw 7/Direct3D 7. This project statically recompiles the original game code into clean C11, linking it against a custom runtime featuring:

- **Direct3D 11** renderer (with automatic WARP software fallback & headless offscreen mode)
- **Deterministic arena-backed memory** for snapshot-based rollback netcode
- **GGPO-style rollback netcode** with WinSock2 UDP transport
- **Per-Monitor V2 DPI-aware windowing**, DIK scancode ↔ VK mapping, dynamic XInput gamepad support
- **Pure WinMM waveOut software audio mixer**

Work to support online multiplayer lobby races is currently in progress but not yet ready. Local lan play (up to 8 players currently) is almost ready.
---

## Quick Start

### Prerequisites

- Windows 10/11 x64
- Visual Studio Build Tools (MSVC 14.44) or equivalent C++ compiler
- CMake 3.31+
- Ninja build system (recommended)
- Python 3.14+ (for code generation tools, optional for end users)

### Building

```powershell
# Configure the build
cmake -S recomp -B recomp\build -G Ninja `
  -DCMAKE_BUILD_TYPE=RelWithDebInfo `
  -DCMAKE_POLICY_DEFAULT_CMP0141=NEW `
  -DCMAKE_MSVC_DEBUG_INFORMATION_FORMAT=Embedded `
  -DBB_BUILD_TESTS=ON

# Build everything
cmake --build recomp\build --parallel
```

### Running the Game

| Mode | Command | Description |
|------|---------|-------------|
| **Single Player** | `recomp\build\TrikeRacersRecomp.exe` | Main menu, 1P race setup, play |
| **Local 2-Player** | `recomp\build\TrikeRacersRecomp.exe --rollback 12` | Hotseat or split-screen with rollback netcode |
| **Local Multiplayer lobby (up to 8 players)** | `recomp\build\TrikeRacersRecomp.exe --lobby` (or press f2 after launching the game normally)| Create a lobby to play with friends or join an open lobby, 1 player per device. Local LAN play only for now|
| **Host (Online)** | `recomp\build\TrikeRacersRecomp.exe --host 7000 --rollback 12` | Start a rollback server |
| **Join (Online)** | `recomp\build\TrikeRacersRecomp.exe --join <ip>:7000 --rollback 12` | Connect to a rollback server |
| **Headless Capture** | `recomp\build\TrikeRacersRecomp.exe --headless --warp --capture output.bmp --capture-frames 350` | Render frames to BMP for testing |

### Controls

| Player | Keyboard | Gamepad | Notes |
|--------|----------|---------|-------|
| **Player 1** | Numpad `8/6/2/4` + Right Ctrl (or Arrow keys if configured) | XInput gamepad auto-detected | Default binds in `Gfx\options` |
| **Player 2** | WASD + Left Ctrl | XInput gamepad auto-detected | - |

> **Note:** On laptops or keyboards without a numpad, the original configuration uses Numpad keys. You can rebind controls via the Options menu in-game.

### Test Suites

All tests must pass before considering the build stable:

```powershell
.\recomp\build\asset_test.exe      # 258/258 assets in game_files\
.\recomp\build\world_test.exe      # 49/49 scene/anim/collision/snapshot checks
.\recomp\build\platform_test.exe   # 265/265 DIK/XInput/DPI/pump/WAV mixer checks
.\recomp\build\rollback_test.exe   # 5/5 RNG/rollback/UDP loopback suites
.\recomp\build\gfx_test.exe        # Headless WARP D3D11 + Font.png + SetBuffer 2D

# Rollback self-test (composite snapshot + forced rollback + UDP loopback)
.\recomp\build\TrikeRacersRecomp.exe --selftest-rollback
```

---

## Important Notes

### ⚠️ Do Not Use the Original Executable

`game_files\TricycleRacers.exe` is the untouched 2005 DirectDraw 7 / Direct3D 7 binary. It **crashes on Windows 10/11** with *"could not render 3d scene"*. Always use:

```
recomp\build\TrikeRacersRecomp.exe
```

### File Layout

| Directory | Purpose |
|-----------|---------|
| `game_files\` | Original game assets (READ-ONLY) |
| `recomp_save\` | Runtime writable saves, tracks, options |
| `recomp\build\` | Compiled binaries and test executables |
| `analysis\` | Reverse-engineering documentation |

### CLI Flags Reference

| Flag | Description | Default |
|------|-------------|---------|
| `--data <dir>` | Game data directory | `game_files\` |
| `--save <dir>` | Save directory (tracks, options) | `recomp_save\` |
| `--host <port>` | Start rollback server on port | - |
| `--join <ip:port>` | Connect to rollback server | - |
| `--delay <frames>` | Input delay for rollback | 0 |
| `--rollback <frames>` | Rollback frames (12 recommended) | 0 |
| `--headless` | No window, offscreen rendering | false |
| `--warp` | Use WARP software fallback | false |
| `--capture <bmp>` | Output BMP file path | - |
| `--capture-frames <n>` | Number of frames to capture | - |
| `--max-frames <n>` | Maximum frames before exit | - |
| `--selftest-rollback` | Run rollback self-test suite | false |
| `--trace` | Enable verbose tracing/debug output | false |

---

## Architecture Overview

This project statically recompiles the original Blitz3D game code (~217 functions, ~92K instructions) into clean C11 while preserving:

- **Deterministic 32-bit guest memory layout** for snapshot-based rollback
- **Original game logic and physics** (no gameplay changes)
- **Modern rendering** via Direct3D 11 with WARP fallback
- **Rollback netcode** for online multiplayer (GGPO-style)

See `MASTER_ARCHITECTURE.md` for detailed technical documentation.

---

## License & Credits

This is a fan-made reimplementation of **Tricycle Racers** (2005, Idigicon / Jeppe Nielsen). The original game and all assets in `game_files\` remain untouched and are subject to their original licensing.

Built with:
- MSVC 14.44
- CMake 3.31+
- Direct3D 11 / WARP
- WinSock2 UDP for rollback netcode
- WinMM for audio mixing

---

## Troubleshooting

### "Could not render 3d scene" error
This is expected when running `game_files\TricycleRacers.exe`. Use `recomp\build\TrikeRacersRecomp.exe` instead.

### Missing textures or UI elements
Ensure `game_files\` contains all original assets. The VFS will automatically route missing optional texture probes to debug logs when `--trace` is enabled.

### Rollback self-test fails
Check that:
1. All test executables pass their individual suites
2. UDP port 7000 is not blocked by firewall
3. Both host and join processes can communicate on the same network segment

---

## Contributing

This project is maintained for preservation and modernization purposes. If you find bugs or have suggestions, please open an issue in the repository.

**Do not modify:** `game_files\`, `extracted\`, `.bin`, or `.cue` files — these are read-only originals.
