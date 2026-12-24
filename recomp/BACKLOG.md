# Trike Racers Recomp — Backlog

Small, non-blocking items noted during the Win10/11 x64 D3D11 + rollback recompilation so a local model or future pass can tackle them independently.

## Collision & World (`recomp/src/world/`)
- **Hidden `dst` colliders (`bb_collision.c`):** `bb_update_world` now collides hidden `src` entities (`#78`), fixing racers falling through the floor. Audit whether `dst` colliders (`sweep_against_entity` / `bb_update_world`) should also ignore `!dst->visible` if any invisible wall/trigger meshes exist.
- **Rotated terrain broadphase (`bb_collision.c`):** `sweep_against_entity`'s terrain branch only transforms the 2 corners `sweep_box->min` and `sweep_box->max` instead of all 8 AABB corners (only matters if a terrain is ever rotated).
- **`BB_COLL_RESP_SLIDE2` downward velocity (`bb_collision.c`):** Sets `new_dest.y = dest.y` when `st.hit_normal.y > 0.7f`, which could re-introduce downward velocity into flat floors if any collision pair uses response `3` (the main game currently uses response `2` for `(2,1)`, `(2,3)`, `(2,4)`).
- **Single-sided / pre-penetrating triangle sweeps (`bb_collision.c`):** `check_triangle_unit_sphere` is single-sided and clamps `t0` to `0` if already slightly penetrating (`signed_dist < 1.0`). Verify whether any double-sided fences/walls need two-sided collision.
- **Menu `LinePick` / `cam#2` placement (`Gfx\mt`):** Verify whether all menu props/racers pick onto `Gfx\mt` road height consistently after the terrain `LinePick` and `bb_update_world` fixes.

## Rollback & Networking (`recomp/src/rollback_bridge.h/.c`, `recomp/src/rollback/`)
- **Snapshot buffer cap (`rollback_bridge.h`):** `TR_BRIDGE_DEFAULT_CAP` is `4 MB`, while `bb_world_snapshot_max_size()` is `~27.3 MB` after the capacity bump (`4096` surfaces / `262144` verts / `786432` indices). Raise or dynamically size the snapshot buffer cap using `bb_sim_snapshot_size() + bb_world_snapshot_max_size()` before long full-race P2P UDP rollback sessions.
- **Two-PC UDP tuning & UI:** Playtest `--host <port>` / `--join <ip:port>` over real LAN/WAN latency, tune default `--delay` / `--rollback`, and consider adding an in-game HUD indicator for RTT / rollback count / desync warning.
- ~~**Original `SeedRnd` override on netplay match start:**~~ **Fixed & verified:** Cross-device EOS P2P rollback races now reset `sim_rng_state`, `sim_tick`, `g_sim_time_ms`, `_vgamestarttimer`, `_vgameendtimer`, `_vgameevent`, `_vupdatepositiontimer`, `_valphatimer`, `_valphagadgettimer`, and `_vfadetimer` on frame 0 — verified bit-identical across 2 separate PCs through `f=02320` (46.4 s) with rollbacks.

## Rendering & UI (`recomp/src/gfx/`, `recomp/src/assets/`)
- **Starting countdown traffic light housing (`final_race_verified.bmp`):** Renders as a solid black rectangle at top-center before disappearing. Check `lighttexture0..3` blending, vertex color, or `EntityFX` on the countdown mesh.
- ~~**Traffic startlight stays visible over players in multiplayer:**~~ **Fixed (pending live re-verify):** Unlocked `_vgamestarttimer` at `f=250 && ev=4` in `rollback_bridge.c` and explicitly called `bb_hide_entity` on `_astartlightcube[0..3]` (`0x52cbcu`) and `_astartlight[0..2]` (`0x52cccu`). (Previous generic `is_entity_tree_visible` helper was reverted because racer meshes are parented to hidden collision entities.)
- **Track railing invisible at certain angles:** Reopened — forcing `rs_cull_none` in `gfx_d3d11.cpp` did not fix the distance railing gap and altered shading, so it was reverted back to `rs_cull_back`. Investigate frustum/near-far clipping or Z-fighting/LOD on the railing mesh.
- **`Race result:` end-screen text clipping & unnamed racers:** Left column clips `6th` → `6`, bottom prompt clips `Press fire to conti`, and 4 of 8 standings rows can show blank names.
- ~~**Single full-screen camera per peer for 2–8P online:**~~ **Implemented (pending 2-PC live test):** Online match start now uses `_vmenunumberplayers = 0` (single full-screen camera + single HUD on every peer). `rollback_bridge.c` maps slots `0..np-1` deterministically to `_tplayer` objects on frame 0 and routes `bb_fn__fplayerupdate` human inputs directly through `rb_bridge_query_player_action(s, pnum, action)` (avoiding `_aplayerkey` bounds limits and `joy_port` leaks). Camera follow swaps `_vplayer1` around `bb_fn__fgameupdate`, HUD updates gate on `rb_bridge_is_local_player_obj()`, and `cb_state_checksum` skips camera/HUD entities.
- **Menu `?` badges (`menu_verified.bmp`):** Three blue `?` icons appear on Track Editor / Options / About buttons — confirm whether those are the original game's artwork/hover hints or a missing/locked-menu state.
- **Fade-in timing / brightness:** Compare `bb_fn__ffadeupdate` fade-in duration and ambient lighting against the original Blitz3D release feel.
- **Track Editor & `.gui` screens:** Playtest Track Editor, Options, About, World Championship progression, and 2P split-screen camera/HUD layouts.
- **`vfs_list_dir` stub (`recomp/src/assets/vfs.c`):** Currently stubbed to `return 0;` because an older unreferenced implementation failed to compile (`ensure_dir_exists` undefined, duplicate locals). Either implement cleanly or remove from `vfs.h` if unused (and wire `bb_file_read_dir` to it if separated `save_root`/`data_root` directory listing is needed).

## Assets & Platform (`game_files/`, `recomp/src/platform/`)
- **Missing upstream refs:** `Gfx\ButtonBackground.png`, `Gfx\EditorPowerUp.png` (`Editor.gui`), and `Gfx\CyclePaint` (`#1111` prefix) do not exist on the original CD image; `LoadTexture` now cleanly returns `0`.
- **Audio & input playtest:** Verify all 4 WAV sound effects, volume slider (`Gfx\options`), keyboard scancodes (P1 defaults `NUMPAD8/6/2/4 + RCONTROL`, P2 `WASD + LCONTROL`), and XInput gamepad steering in live races.
- **Window/fullscreen polish:** Consider optional `--fullscreen` / `--width` / `--height` / `--borderless` CLI flags and clean Alt+Enter toggle.
- **Broken head rotation animations:** Rider head rotation animations during races need inspection (`NewCharacter.b3d` bone hierarchy / quaternion orientation or `Animate`/`SetAnimTime`).
- **Lobby UI scaling:** Scale lobby menu panel, button widths, spacing, and bitmap font dynamically with viewport resolution/DPI (currently tuned around `800×600`).
- ~~**Mouse pointer vs in-game pointer desync on resize:**~~ **Fixed:** `on_window_resize` in `main.c` now updates `plat_set_logical_size(w, h)` alongside `gfx_resize(w, h)` so OS cursor and drawn AlphaGUI / lobby pointers stay aligned after resizing.
- **Optional cleanup:** Clean up temporary verification captures (`recomp/build/boot_final.bmp`, `menu_verified.bmp`, `final_race_verified.bmp`) once no longer needed.
- **Laptop/alternate P1 key alias (`platform_win32.c`):** Arrow keys now alias P1's default numpad bindings (`72/77/80/75`). Consider adding an optional single-player `WASD` / `Space` alias for fire (`RCONTROL=157`) on laptops without a Right Ctrl key, and verify in-game rebinding saves cleanly to `recomp_save\Gfx\options`.
- **`bb_align_to_vector` extreme flips (`bb_world.c`):** For `rate < 1.0`, linear lerp+normalize differs slightly from true quaternion slerp on extreme near-180° flips (fine for normal track slopes).
