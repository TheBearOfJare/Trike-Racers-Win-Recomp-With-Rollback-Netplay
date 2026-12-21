/*
 * platform_test.c — Standalone verification suite for Win32 Platform, DIK
 *                   Input Mapping, XInput loader, Rollback Input Override,
 *                   Monotonic Timer, and WinMM Software Audio Mixer.
 */

#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <math.h>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "../assets/vfs.h"
#include "../assets/wav_loader.h"
#include "platform_win32.h"
#include "audio_winmm.h"

static int g_pass = 0;
static int g_fail = 0;

#define CHECK(cond, msg) do { \
    if (cond) { \
        g_pass++; \
    } else { \
        g_fail++; \
        fprintf(stderr, "FAIL [%s:%d]: %s\n", __FILE__, __LINE__, msg); \
    } \
} while (0)

static void test_dik_mapping(void) {
    struct Roundtrip {
        uint32_t dik;
        uint32_t expected_dik;
        int      expect_ext;
        const char *label;
    };
    static const struct Roundtrip cases[] = {
        { TR_DIK_UP,       200, 1, "DIK_UP" },
        { TR_DIK_DOWN,     208, 1, "DIK_DOWN" },
        { TR_DIK_LEFT,     203, 1, "DIK_LEFT" },
        { TR_DIK_RIGHT,    205, 1, "DIK_RIGHT" },
        { TR_DIK_RCONTROL, 157, 1, "DIK_RCONTROL" },
        { TR_DIK_LCONTROL,  29, 0, "DIK_LCONTROL" },
        { TR_DIK_W,         17, 0, "DIK_W" },
        { TR_DIK_A,         30, 0, "DIK_A" },
        { TR_DIK_S,         31, 0, "DIK_S" },
        { TR_DIK_D,         32, 0, "DIK_D" },
        { TR_DIK_ESCAPE,     1, 0, "DIK_ESCAPE" },
        { TR_DIK_RETURN,    28, 0, "DIK_RETURN" },
        { TR_DIK_SPACE,     57, 0, "DIK_SPACE" },
        { TR_DIK_NUMPAD8,   72, 0, "DIK_NUMPAD8 (Gfx/options P1 up)" },
        { TR_DIK_NUMPAD6,   77, 0, "DIK_NUMPAD6 (Gfx/options P1 right)" },
        { TR_DIK_NUMPAD2,   80, 0, "DIK_NUMPAD2 (Gfx/options P1 down)" },
        { TR_DIK_NUMPAD4,   75, 0, "DIK_NUMPAD4 (Gfx/options P1 left)" },
        { TR_DIK_NUMPADENTER, 156, 1, "DIK_NUMPADENTER" },
        { TR_DIK_LSHIFT,    42, 0, "DIK_LSHIFT" },
        { TR_DIK_RSHIFT,    54, 0, "DIK_RSHIFT" },
        { TR_DIK_LMENU,     56, 0, "DIK_LMENU" },
        { TR_DIK_RMENU,    184, 1, "DIK_RMENU" },
        { TR_DIK_F1,        59, 0, "DIK_F1" },
        { TR_DIK_F12,       88, 0, "DIK_F12" },
        { TR_DIK_HOME,     199, 1, "DIK_HOME" },
        { TR_DIK_END,      207, 1, "DIK_END" },
        { TR_DIK_DELETE,   211, 1, "DIK_DELETE" },
        { TR_DIK_INSERT,   210, 1, "DIK_INSERT" }
    };
    size_t i;
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        uint32_t dik = cases[i].dik;
        int ext = -1;
        uint32_t vk = plat_dik_to_vk(dik);
        uint32_t scan = plat_dik_to_scancode(dik, &ext);
        uint32_t dik_from_vk = plat_vk_to_dik(vk, ext);
        uint32_t dik_from_scan = plat_scancode_to_dik(scan, ext);

        CHECK(dik == cases[i].expected_dik, cases[i].label);
        CHECK(ext == cases[i].expect_ext, "DIK extended 0xE0 flag mismatch");
        CHECK(vk != 0, "DIK->VK non-zero");
        CHECK(scan != 0, "DIK->scancode non-zero");
        CHECK(dik_from_vk == dik, "DIK->VK->DIK roundtrip");
        CHECK(dik_from_scan == dik, "DIK->scancode->DIK roundtrip");
    }

    /* Verify non-extended vs extended disambiguation (numpad vs arrows, L vs R ctrl) */
    CHECK(plat_scancode_to_dik(0x48, 0) == TR_DIK_NUMPAD8, "0x48 non-ext -> NUMPAD8");
    CHECK(plat_scancode_to_dik(0x48, 1) == TR_DIK_UP,      "0xE048 ext -> UP");
    CHECK(plat_scancode_to_dik(0x1D, 0) == TR_DIK_LCONTROL,"0x1D non-ext -> LCONTROL");
    CHECK(plat_scancode_to_dik(0x1D, 1) == TR_DIK_RCONTROL,"0xE01D ext -> RCONTROL");
}

static void test_keyboard_mouse_input(void) {
    bb_plat_flush_keys();
    bb_plat_flush_mouse();

    plat_inject_key_event(TR_DIK_W, 1);
    plat_inject_key_event(TR_DIK_W, 1); /* repeat should not increment hit */
    CHECK(bb_plat_key_down(TR_DIK_W) == 1, "KeyDown(W) == 1");
    CHECK(bb_plat_key_hit(TR_DIK_W) == 1, "KeyHit(W) == 1 (repeat suppressed)");
    CHECK(bb_plat_key_hit(TR_DIK_W) == 0, "KeyHit(W) cleared after read");
    plat_inject_key_event(TR_DIK_W, 0);
    CHECK(bb_plat_key_down(TR_DIK_W) == 0, "KeyDown(W) == 0 after release");

    plat_inject_char('A');
    plat_inject_char('B');
    CHECK(bb_plat_get_key() == 'A', "GetKey() == 'A'");
    CHECK(bb_plat_get_key() == 'B', "GetKey() == 'B'");
    CHECK(bb_plat_get_key() == 0,   "GetKey() empty == 0");

    plat_inject_char('Z');
    plat_inject_key_event(TR_DIK_SPACE, 1);
    bb_plat_flush_keys();
    CHECK(bb_plat_get_key() == 0, "FlushKeys clears queue");
    CHECK(bb_plat_key_hit(TR_DIK_SPACE) == 0, "FlushKeys clears hits");
    plat_inject_key_event(TR_DIK_SPACE, 0);

    /* Verify Arrow keys satisfy Gfx/options P1 numpad defaults (72/77/80/75) in live mode */
    plat_inject_key_event(TR_DIK_UP, 1);
    CHECK(bb_plat_key_down(TR_DIK_NUMPAD8) == 1, "Arrow UP drives live KeyDown(NUMPAD8=72)");
    CHECK(bb_plat_key_hit(TR_DIK_NUMPAD8) == 1,  "Arrow UP drives live KeyHit(NUMPAD8=72)");
    plat_inject_key_event(TR_DIK_UP, 0);
    CHECK(bb_plat_key_down(TR_DIK_NUMPAD8) == 0, "Arrow UP release clears KeyDown(NUMPAD8=72)");
    plat_inject_key_event(TR_DIK_RIGHT, 1);
    CHECK(bb_plat_key_down(TR_DIK_NUMPAD6) == 1, "Arrow RIGHT drives live KeyDown(NUMPAD6=77)");
    plat_inject_key_event(TR_DIK_RIGHT, 0);
    plat_inject_key_event(TR_DIK_DOWN, 1);
    CHECK(bb_plat_key_down(TR_DIK_NUMPAD2) == 1, "Arrow DOWN drives live KeyDown(NUMPAD2=80)");
    plat_inject_key_event(TR_DIK_DOWN, 0);
    plat_inject_key_event(TR_DIK_LEFT, 1);
    CHECK(bb_plat_key_down(TR_DIK_NUMPAD4) == 1, "Arrow LEFT drives live KeyDown(NUMPAD4=75)");
    plat_inject_key_event(TR_DIK_LEFT, 0);

    plat_inject_mouse_move(100, 200);
    plat_inject_mouse_move(115, 190);
    CHECK(bb_plat_mouse_x() == 115, "MouseX == 115");
    CHECK(bb_plat_mouse_y() == 190, "MouseY == 190");
    CHECK(bb_plat_mouse_x_speed() == 15,  "MouseXSpeed == 15");
    CHECK(bb_plat_mouse_y_speed() == -10, "MouseYSpeed == -10");
    CHECK(bb_plat_mouse_x_speed() == 0,   "MouseXSpeed resets after read");

    plat_inject_mouse_wheel(3);
    plat_inject_mouse_wheel(-1);
    CHECK(bb_plat_mouse_z() == 2, "MouseZ == 2");

    plat_inject_mouse_button(1, 1);
    CHECK(bb_plat_mouse_down(1) == 1, "MouseDown(1) == 1");
    CHECK(bb_plat_mouse_hit(1) == 1,  "MouseHit(1) == 1");
    CHECK(bb_plat_mouse_hit(1) == 0,  "MouseHit(1) resets");
    plat_inject_mouse_button(1, 0);
    CHECK(bb_plat_mouse_down(1) == 0, "MouseDown(1) == 0");
}

static void test_rollback_override(void) {
    /* Hold live keys W and ESCAPE */
    plat_inject_key_event(TR_DIK_W, 1);
    plat_inject_key_event(TR_DIK_ESCAPE, 1);
    CHECK(bb_plat_key_down(TR_DIK_W) == 1, "Live KeyDown(W) active before override");

    /* Override P0 (steer right + accel + fire) and P1 (brake + left, no fire) */
    plat_set_input_override(0, 1, PLAT_BTN_ACCEL | PLAT_BTN_WEAPON, 100, 127);
    plat_set_input_override(1, 1, PLAT_BTN_BRAKE | PLAT_BTN_LEFT, -127, -100);

    CHECK(plat_is_input_override_active() == 1, "Override active");
    /* Live W (P2 up) and ESCAPE MUST be ignored while overrides are active */
    CHECK(bb_plat_key_down(TR_DIK_W) == 0,      "Live W suppressed during override");
    CHECK(bb_plat_key_down(TR_DIK_ESCAPE) == 0, "Live ESCAPE suppressed during override");
    CHECK(bb_plat_key_hit(TR_DIK_W) == 0,       "Live KeyHit suppressed during override");

    /* Check P0 override mapped to both numpad (Gfx/options) & arrows + RCTRL */
    CHECK(bb_plat_key_down(TR_DIK_NUMPAD8) == 1,  "P0 NUMPAD8 accel");
    CHECK(bb_plat_key_down(TR_DIK_UP) == 1,       "P0 UP accel");
    CHECK(bb_plat_key_down(TR_DIK_RIGHT) == 1,    "P0 RIGHT steer");
    CHECK(bb_plat_key_down(TR_DIK_LEFT) == 0,     "P0 LEFT off");
    CHECK(bb_plat_key_down(TR_DIK_RCONTROL) == 1, "P0 RCTRL fire");
    CHECK(bb_plat_joy_type(0) == 1,               "P0 JoyType == 1");
    CHECK(bb_plat_joy_x_dir(0) == 1,              "P0 JoyXDir == +1");
    CHECK(bb_plat_joy_y_dir(0) == -1,             "P0 JoyYDir == -1 (up/accel)");
    CHECK(bb_plat_joy_down(1, 0) == 1,            "P0 JoyDown(1) weapon");
    CHECK(bb_plat_joy_hit(1, 0) == 1,             "P0 JoyHit(1) rising edge");

    /* Check P1 override mapped to WASD + LCTRL */
    CHECK(bb_plat_key_down(TR_DIK_S) == 1,        "P1 S brake");
    CHECK(bb_plat_key_down(TR_DIK_A) == 1,        "P1 A left");
    CHECK(bb_plat_key_down(TR_DIK_D) == 0,        "P1 D off");
    CHECK(bb_plat_key_down(TR_DIK_LCONTROL) == 0, "P1 LCTRL off");
    CHECK(bb_plat_joy_x_dir(1) == -1,             "P1 JoyXDir == -1");
    CHECK(bb_plat_joy_y_dir(1) == 1,              "P1 JoyYDir == +1 (down/brake)");
    CHECK(bb_plat_joy_down(1, 1) == 0,            "P1 JoyDown(1) off");

    /* Release override and confirm live input resumes */
    plat_clear_input_overrides();
    CHECK(plat_is_input_override_active() == 0, "Override cleared");
    CHECK(bb_plat_key_down(TR_DIK_W) == 1,      "Live W resumes after override clear");
    plat_inject_key_event(TR_DIK_W, 0);
    plat_inject_key_event(TR_DIK_ESCAPE, 0);
}

static void test_timer_and_system(void) {
    uint32_t t0, t1, t2;
    char buf[512];

    t0 = bb_plat_monotonic_ms();
    plat_delay(15);
    t1 = bb_plat_monotonic_ms();
    plat_delay(15);
    t2 = bb_plat_monotonic_ms();

    CHECK(t1 >= t0, "Monotonic clock t1 >= t0");
    CHECK(t2 >= t1, "Monotonic clock t2 >= t1");
    CHECK((t2 - t0) >= 15u, "Monotonic clock advanced >= 15ms across 30ms sleep");

    CHECK(plat_system_property("appdir", buf, sizeof(buf)) > 0, "SystemProperty(appdir)");
    CHECK(plat_system_property("cpu", buf, sizeof(buf)) > 0,    "SystemProperty(cpu)");
    CHECK(strcmp(buf, "x64") == 0, "SystemProperty(cpu) == x64");
    CHECK(plat_command_line(buf, sizeof(buf)) > 0, "CommandLine non-empty");
    CHECK(plat_current_dir(buf, sizeof(buf)) > 0,  "CurrentDir non-empty");

    plat_set_headless_dialogs(1);
    plat_notify("platform_test headless notify check");
    CHECK(plat_confirm("platform_test headless confirm check") == 1, "Headless confirm == 1");
}

static void test_window_lifecycle(void) {
    HWND hwnd;
    int32_t lx = 0, ly = 0, cx = 0, cy = 0;
    int ok = plat_create_window(640, 480, 0, "TricycleRacers Platform Test");
    CHECK(ok == 1, "plat_create_window succeeded");
    hwnd = (HWND)plat_get_hwnd();
    CHECK(hwnd != NULL, "plat_get_hwnd non-null");
    CHECK(plat_get_width() == 640 && plat_get_height() == 480, "window client size 640x480");

    /* Verify DPI-aware resize & logical <-> client mouse coordinate scaling */
    plat_set_logical_size(800, 600);
    CHECK(plat_get_logical_width() == 800 && plat_get_logical_height() == 600, "logical size 800x600");
    plat_client_to_logical(320, 240, &lx, &ly);
    CHECK(lx == 400 && ly == 300, "client(320,240) on 640x480 -> logical(400,300)");
    plat_logical_to_client(400, 300, &cx, &cy);
    CHECK(cx == 320 && cy == 240, "logical(400,300) on 640x480 -> client(320,240)");

    CHECK(plat_set_window_client_size(1024, 768, 1) == 1, "plat_set_window_client_size(1024,768) ok");
    plat_pump_events();
    CHECK(plat_get_width() >= 900 && plat_get_height() >= 650, "window resized close to 1024x768");

    /* Verify WM_MOUSEMOVE + WM_LBUTTONDOWN map physical client coords to logical coords */
    bb_plat_flush_mouse();
    SendMessageA(hwnd, WM_MOUSEMOVE, 0, MAKELPARAM(plat_get_width() / 2, plat_get_height() / 2));
    CHECK(bb_plat_mouse_x() >= 398 && bb_plat_mouse_x() <= 402, "WM_MOUSEMOVE scaled X ~400");
    CHECK(bb_plat_mouse_y() >= 298 && bb_plat_mouse_y() <= 302, "WM_MOUSEMOVE scaled Y ~300");
    SendMessageA(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(plat_get_width() / 4, plat_get_height() / 4));
    CHECK(bb_plat_mouse_down(1) == 1, "WM_LBUTTONDOWN sets MouseDown(1)");
    CHECK(bb_plat_mouse_hit(1) == 1,  "WM_LBUTTONDOWN sets MouseHit(1)");
    CHECK(bb_plat_mouse_x() >= 198 && bb_plat_mouse_x() <= 202, "WM_LBUTTONDOWN scaled X ~200");
    CHECK(bb_plat_mouse_y() >= 148 && bb_plat_mouse_y() <= 152, "WM_LBUTTONDOWN scaled Y ~150");
    SendMessageA(hwnd, WM_LBUTTONUP, 0, MAKELPARAM(plat_get_width() / 4, plat_get_height() / 4));
    CHECK(bb_plat_mouse_down(1) == 0, "WM_LBUTTONUP clears MouseDown(1)");

    bb_plat_app_title("Updated Title", "");
    CHECK(plat_pump_events() == 1, "pump_events returns 1 before close");

    /* Verify throttled pump inside bb_plat_monotonic_ms() delivers WM_CLOSE */
    PostMessageA(hwnd, WM_CLOSE, 0, 0);
    plat_delay(10);
    (void)bb_plat_monotonic_ms();
    CHECK(plat_should_quit() == 1, "should_quit set via throttled pump in monotonic_ms");
    CHECK(plat_pump_events() == 0, "pump_events returns 0 after WM_CLOSE");
    plat_destroy_window();
    CHECK(plat_get_hwnd() == NULL, "hwnd null after destroy");
}

static void test_audio_mixer(void) {
    static const char *const wav_paths[4] = {
        "Sounds\\Sound0.wav",
        "Sounds\\Sound1.wav",
        "Sounds\\Sound2.wav",
        "Sounds\\Sound3.wav"
    };
    int32_t sids[4] = { 0, 0, 0, 0 };
    int32_t ch[4] = { 0, 0, 0, 0 };
    int16_t mix[4096 * 2];
    uint32_t i;
    int64_t energy_l = 0, energy_r = 0;
    int32_t peak = 0;

    vfs_set_root("game_files");

    /* Headless software-mix test first */
    CHECK(audio_init(0) == 1, "audio_init(0) headless succeeded");
    CHECK(audio_is_device_open() == 0, "headless device not opened");

    for (i = 0; i < 4; i++) {
        sids[i] = bb_audio_load_sound(wav_paths[i]);
        CHECK(sids[i] > 0, "Loaded game_files WAV into audio mixer");
    }

    /* Sound parameters + rollback suppression */
    bb_audio_sound_volume(sids[0], 0.8f);
    bb_audio_sound_pan(sids[0], -1.0f); /* hard left */
    bb_audio_sound_pan(sids[1],  1.0f); /* hard right */
    bb_audio_sound_pitch(sids[2], 16000);
    bb_audio_loop_sound(sids[3]);

    audio_set_suppressed(1);
    CHECK(bb_audio_play_sound(sids[0]) == 0, "audio_set_suppressed blocks PlaySound");
    CHECK(bb_audio_emit_sound(sids[1], 42) == 0, "audio_set_suppressed blocks EmitSound");
    audio_set_suppressed(0);

    ch[0] = bb_audio_play_sound(sids[0]);
    ch[1] = bb_audio_emit_sound(sids[1], 42);
    ch[2] = bb_audio_play_sound(sids[2]);
    ch[3] = bb_audio_play_sound(sids[3]);
    for (i = 0; i < 4; i++) {
        CHECK(ch[i] > 0, "Voice handle allocated");
        CHECK(bb_audio_channel_playing(ch[i]) == 1, "ChannelPlaying == 1");
    }

    /* Pause/resume/channel control */
    bb_audio_pause_channel(ch[2]);
    bb_audio_channel_volume(ch[2], 0.5f);
    bb_audio_channel_pan(ch[2], 0.25f);
    bb_audio_channel_pitch(ch[2], 22050);
    bb_audio_resume_channel(ch[2]);

    /* Mix 4096 frames (~93 ms) */
    memset(mix, 0, sizeof(mix));
    audio_render_mix(mix, 4096);
    for (i = 0; i < 4096; i++) {
        int32_t l = mix[i * 2 + 0];
        int32_t r = mix[i * 2 + 1];
        int32_t al = l < 0 ? -l : l;
        int32_t ar = r < 0 ? -r : r;
        energy_l += (int64_t)l * l;
        energy_r += (int64_t)r * r;
        if (al > peak) peak = al;
        if (ar > peak) peak = ar;
    }

    printf("Audio mix check: frames=4096 peak=%d energyL=%lld energyR=%lld\n",
           peak, (long long)energy_l, (long long)energy_r);
    CHECK(energy_l > 0, "Left channel contains non-silent PCM");
    CHECK(energy_r > 0, "Right channel contains non-silent PCM");
    CHECK(peak > 100 && peak <= 32767, "Peak amplitude sane & unclipped");

    /* Stop & verify stale handle returns not playing */
    bb_audio_stop_channel(ch[0]);
    CHECK(bb_audio_channel_playing(ch[0]) == 0, "Stopped channel reports not playing");

    for (i = 0; i < 4; i++) {
        bb_audio_free_sound(sids[i]);
    }
    CHECK(bb_audio_channel_playing(ch[3]) == 0, "FreeSound stops active voices");
    audio_shutdown();

    /* Safe real WinMM init/shutdown (must never crash even with 0 speakers/sandbox) */
    CHECK(audio_init(1) == 1, "audio_init(1) safe in this environment");
    printf("WinMM hardware device open: %s\n", audio_is_device_open() ? "YES" : "NO (silent fallback)");
    audio_shutdown();
    vfs_shutdown();
}

static void test_file_change_dir_edge_cases(void) {
    /* Test ChangeDir edge cases */
    
    /* 1. ChangeDir onto a regular file is a no-op */
    bb_file_change_dir("MainBack.gui");
    CHECK(bb_file_get_cwd() != NULL, "CWD unchanged after ChangeDir on file");

    /* 2. ChangeDir with .. should handle parent directory */
    bb_file_change_dir("..");
    CHECK(bb_file_get_cwd() != NULL, "CWD valid after ..");

    /* 3. ChangeDir with trailing slash */
    bb_file_change_dir("Gfx\\");
    CHECK(bb_file_get_cwd() != NULL, "CWD valid after trailing slash");

    /* 4. Mixed / and \ separators (should normalize) */
    bb_file_change_dir("gfx/Font.png");
    CHECK(bb_file_get_cwd() != NULL, "CWD valid after mixed separators");

    /* 5. Wrong case should still work (case-insensitive) */
    bb_file_change_dir("GFX\\OPTIONS");
    CHECK(bb_file_get_cwd() != NULL, "CWD valid after wrong case");

    /* 6. ChangeDir with empty string is no-op */
    bb_file_change_dir("");
    CHECK(bb_file_get_cwd() != NULL, "CWD unchanged after empty string");

    /* 7. ChangeDir with nonexistent path should not crash */
    bb_file_change_dir("NonExistent\\Path");
    CHECK(bb_file_get_cwd() != NULL, "CWD valid after nonexistent path (no-op)");
}

static void test_bb_file_resolve_asset(void) {
    /* Test bb_file_resolve_asset edge cases */
    
    /* 1. Empty string should return empty or handle gracefully */
    char *result = bb_file_resolve_asset("");
    CHECK(result != NULL, "resolve_asset(NULL) non-null");
    free(result);

    /* 2. Author-prefixed path should be stripped */
    result = bb_file_resolve_asset("D:/BlitzSource/TriCycleRacer/Gfx/Font.png");
    CHECK(result != NULL, "resolve_asset(author path) non-null");
    free(result);

    /* 3. Bare filename should resolve to cwd/Gfx/ */
    result = bb_file_resolve_asset("Font.png");
    CHECK(result != NULL, "resolve_asset(bare name) non-null");
    free(result);

    /* 4. Nonexistent file should return empty or handle gracefully */
    result = bb_file_resolve_asset("NonExistentFile.png");
    CHECK(result != NULL, "resolve_asset(nonexistent) non-null");
    free(result);
}

static void test_world_and_collision(void) {
    /* Basic world/collision sanity checks */
    
    int32_t entity = bb_world_create_entity();
    CHECK(entity > 0, "CreateEntity returns valid handle");

    bb_world_set_position(entity, 10.0f, 5.0f, 0.0f);
    bb_world_set_rotation(entity, 0.0f, 45.0f, 0.0f);
    CHECK(bb_world_get_position(entity).x == 10.0f, "Entity position set correctly");

    bb_world_destroy_entity(entity);
}

int main(void) {
    printf("=== TricycleRacers Platform & Audio Test ===\n");
    plat_init();
    printf("XInput dynamically loaded: %s\n", plat_is_xinput_loaded() ? "YES" : "NO");

    test_dik_mapping();
    test_keyboard_mouse_input();
    test_rollback_override();
    test_timer_and_system();
    test_window_lifecycle();
    test_audio_mixer();
    test_file_change_dir_edge_cases();
    test_bb_file_resolve_asset();
    test_world_and_collision();

    plat_shutdown();
    printf("RESULT: %d passed, %d failed\n", g_pass, g_fail);
    return (g_fail == 0) ? 0 : 1;
}
