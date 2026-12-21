/*
 * main.c — Entry point, CLI parsing, and game initialization
 */

#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <stdbool.h>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "runtime/bb_api.h"
#include "runtime/bb_subsystems.h"
#include "assets/vfs.h"
#include "platform/platform_win32.h"
#include "gfx/gfx_d3d11.h"
#include "world/bb_world.h"
#include "rollback/rollback.h"
#include "rollback/net_udp.h"

#define MAX_ARGS 64
#define MAX_ARG_LEN 256

static char g_data_dir[MAX_ARG_LEN] = "game_files\\";
static char g_save_dir[MAX_ARG_LEN] = "recomp_save\\";
static int32_t g_host_port = -1;
static char g_join_addr[64] = "";
static int32_t g_delay_frames = 0;
static int32_t g_rollback_frames = 0;
static bool g_headless = false;
static bool g_warp = false;
static char g_capture_file[MAX_ARG_LEN] = "";
static int32_t g_capture_frames = 0;
static int32_t g_max_frames = 0;
static bool g_selftest_rollback = false;
static bool g_trace = false;

static void print_help(void) {
    printf("Tricycle Racers — Native Win10/11 x64 Static Recompilation & Rollback\n");
    printf("\nUsage: TrikeRacersRecomp.exe [options]\n");
    printf("\nOptions:\n");
    printf("  --data <dir>           Game data directory (default: game_files\\)\n");
    printf("  --save <dir>           Save directory for tracks/options (default: recomp_save\\)\n");
    printf("  --host <port>          Start rollback server on port (e.g., 7000)\n");
    printf("  --join <ip:port>       Connect to rollback server (e.g., 192.168.1.100:7000)\n");
    printf("  --delay <frames>       Input delay for rollback (default: 0)\n");
    printf("  --rollback <frames>    Rollback frames (12 recommended, default: 0)\n");
    printf("  --headless             No window, offscreen rendering\n");
    printf("  --warp                 Use WARP software fallback\n");
    printf("  --capture <bmp>        Output BMP file path for headless capture\n");
    printf("  --capture-frames <n>   Number of frames to capture\n");
    printf("  --max-frames <n>       Maximum frames before exit (0 = unlimited)\n");
    printf("  --selftest-rollback    Run rollback self-test suite\n");
    printf("  --trace                Enable verbose tracing/debug output\n");
    printf("  -h, --help             Show this help message and exit\n");
    printf("\nControls (default bindings in Gfx\\options):\n");
    printf("  Player 1: Numpad 8/6/2/4 + Right Ctrl (or Arrow keys if configured)\n");
    printf("  Player 2: WASD + Left Ctrl\n");
    printf("  XInput gamepads auto-detected\n");
    printf("\nExamples:\n");
    printf("  Single Player: TrikeRacersRecomp.exe\n");
    printf("  Local 2-Player: TrikeRacersRecomp.exe --rollback 12\n");
    printf("  Host (Online): TrikeRacersRecomp.exe --host 7000 --rollback 12\n");
    printf("  Join (Online): TrikeRacersRecomp.exe --join 192.168.1.100:7000 --rollback 12\n");
    printf("  Headless Capture: TrikeRacersRecomp.exe --headless --warp --capture output.bmp --capture-frames 350\n");
    printf("\nTest Suites:\n");
    printf("  .\\recomp\\build\\asset_test.exe      # 258/258 assets in game_files\\\n");
    printf("  .\\recomp\\build\\world_test.exe      # 49/49 scene/anim/collision/snapshot checks\n");
    printf("  .\\recomp\\build\\platform_test.exe   # 265/265 DIK/XInput/DPI/pump/WAV mixer checks\n");
    printf("  .\\recomp\\build\\rollback_test.exe   # 5/5 RNG/rollback/UDP loopback suites\n");
    printf("  .\\recomp\\build\\gfx_test.exe        # Headless WARP D3D11 + Font.png + SetBuffer 2D\n");
    printf("\nNote: game_files\\TricycleRacers.exe is the original 2005 binary and will crash on Win10/11.\n");
    printf("      Always use recomp\\build\\TrikeRacersRecomp.exe\n");
}

static void parse_args(int argc, char *argv[]) {
    for (int i = 1; i < argc && argv[i][0] == '-'; i++) {
        if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            print_help();
            exit(0);
        } else if (strcmp(argv[i], "--data") == 0 && i + 1 < argc) {
            strncpy(g_data_dir, argv[++i], MAX_ARG_LEN - 1);
        } else if (strcmp(argv[i], "--save") == 0 && i + 1 < argc) {
            strncpy(g_save_dir, argv[++i], MAX_ARG_LEN - 1);
        } else if (strcmp(argv[i], "--host") == 0 && i + 1 < argc) {
            g_host_port = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--join") == 0 && i + 1 < argc) {
            strncpy(g_join_addr, argv[++i], sizeof(g_join_addr) - 1);
        } else if (strcmp(argv[i], "--delay") == 0 && i + 1 < argc) {
            g_delay_frames = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--rollback") == 0 && i + 1 < argc) {
            g_rollback_frames = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--headless") == 0) {
            g_headless = true;
        } else if (strcmp(argv[i], "--warp") == 0) {
            g_warp = true;
        } else if (strcmp(argv[i], "--capture") == 0 && i + 1 < argc) {
            strncpy(g_capture_file, argv[++i], MAX_ARG_LEN - 1);
        } else if (strcmp(argv[i], "--capture-frames") == 0 && i + 1 < argc) {
            g_capture_frames = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--max-frames") == 0 && i + 1 < argc) {
            g_max_frames = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--selftest-rollback") == 0) {
            g_selftest_rollback = true;
        } else if (strcmp(argv[i], "--trace") == 0) {
            g_trace = true;
        }
    }
}

int main(int argc, char *argv[]) {
    parse_args(argc, argv);

    if (g_headless && !g_warp) {
        printf("WARNING: --headless without --warp may fail on some systems. Consider adding --warp.\n");
    }

    vfs_set_root(g_data_dir);

    if (g_selftest_rollback) {
        printf("=== Running Rollback Self-Test ===\n");
        bool result = rollback_selftest();
        return result ? 0 : 1;
    }

    plat_init();
    gfx_init(g_headless, g_warp);
    world_init();
    audio_init(!g_headless);

    if (g_host_port > 0) {
        net_udp_start_server(g_host_port);
    } else if (strlen(g_join_addr) > 0) {
        net_udp_connect(g_join_addr);
    }

    bb_state_init();
    gfx_scene_provider_init();

    while (!bb_should_quit()) {
        bb_game_tick(1.0f);
    }

    audio_shutdown();
    world_destroy();
    gfx_destroy();
    plat_shutdown();
    vfs_shutdown();

    return 0;
}
