/*
 * platform_win32.c - Win10/11 Platform, Input (DIK/Mouse/XInput), Clock &
 *                    Rollback Override Implementation.
 */

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <windowsx.h>
#include <mmsystem.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "platform_win32.h"

/* -------------------------------------------------------------------------- */
/* Minimal dynamic XInput types (no link dependency on xinput*.lib)           */
/* -------------------------------------------------------------------------- */

#define TR_XINPUT_GAMEPAD_DPAD_UP        0x0001u
#define TR_XINPUT_GAMEPAD_DPAD_DOWN      0x0002u
#define TR_XINPUT_GAMEPAD_DPAD_LEFT      0x0004u
#define TR_XINPUT_GAMEPAD_DPAD_RIGHT     0x0008u
#define TR_XINPUT_GAMEPAD_START          0x0010u
#define TR_XINPUT_GAMEPAD_BACK           0x0020u
#define TR_XINPUT_GAMEPAD_LEFT_THUMB     0x0040u
#define TR_XINPUT_GAMEPAD_RIGHT_THUMB    0x0080u
#define TR_XINPUT_GAMEPAD_LEFT_SHOULDER  0x0100u
#define TR_XINPUT_GAMEPAD_RIGHT_SHOULDER 0x0200u
#define TR_XINPUT_GAMEPAD_A              0x1000u
#define TR_XINPUT_GAMEPAD_B              0x2000u
#define TR_XINPUT_GAMEPAD_X              0x4000u
#define TR_XINPUT_GAMEPAD_Y              0x8000u

#define TR_XINPUT_THUMB_DEADZONE         7849
#define TR_XINPUT_TRIGGER_THRESHOLD      30
#define TR_XINPUT_MAX_PORTS              4

typedef struct TRXInputGamepad {
    WORD  wButtons;
    BYTE  bLeftTrigger;
    BYTE  bRightTrigger;
    SHORT sThumbLX;
    SHORT sThumbLY;
    SHORT sThumbRX;
    SHORT sThumbRY;
} TRXInputGamepad;

typedef struct TRXInputState {
    DWORD           dwPacketNumber;
    TRXInputGamepad Gamepad;
} TRXInputState;

typedef DWORD (WINAPI *PFN_XInputGetState)(DWORD dwUserIndex, TRXInputState *pState);
typedef BOOL  (WINAPI *PFN_SetProcessDpiAwarenessContext)(HANDLE value);
typedef BOOL  (WINAPI *PFN_SetProcessDPIAware)(void);
typedef UINT  (WINAPI *PFN_GetDpiForWindow)(HWND hwnd);
typedef UINT  (WINAPI *PFN_GetDpiForSystem)(void);
typedef BOOL  (WINAPI *PFN_AdjustWindowRectExForDpi)(LPRECT lpRect, DWORD dwStyle, BOOL bMenu, DWORD dwExStyle, UINT dpi);

/* -------------------------------------------------------------------------- */
/* DirectInput DIK <-> VK <-> Hardware Scan Code Table                        */
/* -------------------------------------------------------------------------- */

typedef struct DikMapEntry {
    uint8_t     dik;
    uint8_t     vk;
    uint8_t     hw_scan;
    uint8_t     extended;
    const char *name;
} DikMapEntry;

static const DikMapEntry g_dik_table[] = {
    { TR_DIK_ESCAPE,      VK_ESCAPE,    0x01, 0, "ESCAPE" },
    { TR_DIK_1,           '1',          0x02, 0, "1" },
    { TR_DIK_2,           '2',          0x03, 0, "2" },
    { TR_DIK_3,           '3',          0x04, 0, "3" },
    { TR_DIK_4,           '4',          0x05, 0, "4" },
    { TR_DIK_5,           '5',          0x06, 0, "5" },
    { TR_DIK_6,           '6',          0x07, 0, "6" },
    { TR_DIK_7,           '7',          0x08, 0, "7" },
    { TR_DIK_8,           '8',          0x09, 0, "8" },
    { TR_DIK_9,           '9',          0x0A, 0, "9" },
    { TR_DIK_0,           '0',          0x0B, 0, "0" },
    { TR_DIK_MINUS,       VK_OEM_MINUS, 0x0C, 0, "MINUS" },
    { TR_DIK_EQUALS,      VK_OEM_PLUS,  0x0D, 0, "EQUALS" },
    { TR_DIK_BACK,        VK_BACK,      0x0E, 0, "BACK" },
    { TR_DIK_TAB,         VK_TAB,       0x0F, 0, "TAB" },
    { TR_DIK_Q,           'Q',          0x10, 0, "Q" },
    { TR_DIK_W,           'W',          0x11, 0, "W" },
    { TR_DIK_E,           'E',          0x12, 0, "E" },
    { TR_DIK_R,           'R',          0x13, 0, "R" },
    { TR_DIK_T,           'T',          0x14, 0, "T" },
    { TR_DIK_Y,           'Y',          0x15, 0, "Y" },
    { TR_DIK_U,           'U',          0x16, 0, "U" },
    { TR_DIK_I,           'I',          0x17, 0, "I" },
    { TR_DIK_O,           'O',          0x18, 0, "O" },
    { TR_DIK_P,           'P',          0x19, 0, "P" },
    { TR_DIK_LBRACKET,    VK_OEM_4,     0x1A, 0, "LBRACKET" },
    { TR_DIK_RBRACKET,    VK_OEM_6,     0x1B, 0, "RBRACKET" },
    { TR_DIK_RETURN,      VK_RETURN,    0x1C, 0, "RETURN" },
    { TR_DIK_LCONTROL,    VK_LCONTROL,  0x1D, 0, "LCONTROL" },
    { TR_DIK_A,           'A',          0x1E, 0, "A" },
    { TR_DIK_S,           'S',          0x1F, 0, "S" },
    { TR_DIK_D,           'D',          0x20, 0, "D" },
    { TR_DIK_F,           'F',          0x21, 0, "F" },
    { TR_DIK_G,           'G',          0x22, 0, "G" },
    { TR_DIK_H,           'H',          0x23, 0, "H" },
    { TR_DIK_J,           'J',          0x24, 0, "J" },
    { TR_DIK_K,           'K',          0x25, 0, "K" },
    { TR_DIK_L,           'L',          0x26, 0, "L" },
    { TR_DIK_SEMICOLON,   VK_OEM_1,     0x27, 0, "SEMICOLON" },
    { TR_DIK_APOSTROPHE,  VK_OEM_7,     0x28, 0, "APOSTROPHE" },
    { TR_DIK_GRAVE,       VK_OEM_3,     0x29, 0, "GRAVE" },
    { TR_DIK_LSHIFT,      VK_LSHIFT,    0x2A, 0, "LSHIFT" },
    { TR_DIK_BACKSLASH,   VK_OEM_5,     0x2B, 0, "BACKSLASH" },
    { TR_DIK_Z,           'Z',          0x2C, 0, "Z" },
    { TR_DIK_X,           'X',          0x2D, 0, "X" },
    { TR_DIK_C,           'C',          0x2E, 0, "C" },
    { TR_DIK_V,           'V',          0x2F, 0, "V" },
    { TR_DIK_B,           'B',          0x30, 0, "B" },
    { TR_DIK_N,           'N',          0x31, 0, "N" },
    { TR_DIK_M,           'M',          0x32, 0, "M" },
    { TR_DIK_COMMA,       VK_OEM_COMMA, 0x33, 0, "COMMA" },
    { TR_DIK_PERIOD,      VK_OEM_PERIOD,0x34, 0, "PERIOD" },
    { TR_DIK_SLASH,       VK_OEM_2,     0x35, 0, "SLASH" },
    { TR_DIK_RSHIFT,      VK_RSHIFT,    0x36, 0, "RSHIFT" },
    { TR_DIK_MULTIPLY,    VK_MULTIPLY,  0x37, 0, "MULTIPLY" },
    { TR_DIK_LMENU,       VK_LMENU,     0x38, 0, "LALT" },
    { TR_DIK_SPACE,       VK_SPACE,     0x39, 0, "SPACE" },
    { TR_DIK_CAPITAL,     VK_CAPITAL,   0x3A, 0, "CAPITAL" },
    { TR_DIK_F1,          VK_F1,        0x3B, 0, "F1" },
    { TR_DIK_F2,          VK_F2,        0x3C, 0, "F2" },
    { TR_DIK_F3,          VK_F3,        0x3D, 0, "F3" },
    { TR_DIK_F4,          VK_F4,        0x3E, 0, "F4" },
    { TR_DIK_F5,          VK_F5,        0x3F, 0, "F5" },
    { TR_DIK_F6,          VK_F6,        0x40, 0, "F6" },
    { TR_DIK_F7,          VK_F7,        0x41, 0, "F7" },
    { TR_DIK_F8,          VK_F8,        0x42, 0, "F8" },
    { TR_DIK_F9,          VK_F9,        0x43, 0, "F9" },
    { TR_DIK_F10,         VK_F10,       0x44, 0, "F10" },
    { TR_DIK_NUMLOCK,     VK_NUMLOCK,   0x45, 1, "NUMLOCK" },
    { TR_DIK_SCROLL,      VK_SCROLL,    0x46, 0, "SCROLL" },
    { TR_DIK_NUMPAD7,     VK_NUMPAD7,   0x47, 0, "NUMPAD7" },
    { TR_DIK_NUMPAD8,     VK_NUMPAD8,   0x48, 0, "NUMPAD8" },
    { TR_DIK_NUMPAD9,     VK_NUMPAD9,   0x49, 0, "NUMPAD9" },
    { TR_DIK_SUBTRACT,    VK_SUBTRACT,  0x4A, 0, "SUBTRACT" },
    { TR_DIK_NUMPAD4,     VK_NUMPAD4,   0x4B, 0, "NUMPAD4" },
    { TR_DIK_NUMPAD5,     VK_NUMPAD5,   0x4C, 0, "NUMPAD5" },
    { TR_DIK_NUMPAD6,     VK_NUMPAD6,   0x4D, 0, "NUMPAD6" },
    { TR_DIK_ADD,         VK_ADD,       0x4E, 0, "ADD" },
    { TR_DIK_NUMPAD1,     VK_NUMPAD1,   0x4F, 0, "NUMPAD1" },
    { TR_DIK_NUMPAD2,     VK_NUMPAD2,   0x50, 0, "NUMPAD2" },
    { TR_DIK_NUMPAD3,     VK_NUMPAD3,   0x51, 0, "NUMPAD3" },
    { TR_DIK_NUMPAD0,     VK_NUMPAD0,   0x52, 0, "NUMPAD0" },
    { TR_DIK_DECIMAL,     VK_DECIMAL,   0x53, 0, "DECIMAL" },
    { TR_DIK_OEM_102,     VK_OEM_102,   0x56, 0, "OEM_102" },
    { TR_DIK_F11,         VK_F11,       0x57, 0, "F11" },
    { TR_DIK_F12,         VK_F12,       0x58, 0, "F12" },
    { TR_DIK_NUMPADENTER, VK_RETURN,    0x1C, 1, "NUMPADENTER" },
    { TR_DIK_RCONTROL,    VK_RCONTROL,  0x1D, 1, "RCONTROL" },
    { TR_DIK_DIVIDE,      VK_DIVIDE,    0x35, 1, "DIVIDE" },
    { TR_DIK_SYSRQ,       VK_SNAPSHOT,  0x37, 1, "SYSRQ" },
    { TR_DIK_RMENU,       VK_RMENU,     0x38, 1, "RALT" },
    { TR_DIK_PAUSE,       VK_PAUSE,     0x45, 0, "PAUSE" },
    { TR_DIK_HOME,        VK_HOME,      0x47, 1, "HOME" },
    { TR_DIK_UP,          VK_UP,        0x48, 1, "UP" },
    { TR_DIK_PRIOR,       VK_PRIOR,     0x49, 1, "PAGEUP" },
    { TR_DIK_LEFT,        VK_LEFT,      0x4B, 1, "LEFT" },
    { TR_DIK_RIGHT,       VK_RIGHT,     0x4D, 1, "RIGHT" },
    { TR_DIK_END,         VK_END,       0x4F, 1, "END" },
    { TR_DIK_DOWN,        VK_DOWN,      0x50, 1, "DOWN" },
    { TR_DIK_NEXT,        VK_NEXT,      0x51, 1, "PAGEDOWN" },
    { TR_DIK_INSERT,      VK_INSERT,    0x52, 1, "INSERT" },
    { TR_DIK_DELETE,      VK_DELETE,    0x53, 1, "DELETE" },
    { TR_DIK_LWIN,        VK_LWIN,      0x5B, 1, "LWIN" },
    { TR_DIK_RWIN,        VK_RWIN,      0x5C, 1, "RWIN" },
    { TR_DIK_APPS,        VK_APPS,      0x5D, 1, "APPS" }
};

#define DIK_TABLE_LEN (sizeof(g_dik_table) / sizeof(g_dik_table[0]))

/* -------------------------------------------------------------------------- */
/* Platform State                                                             */
/* -------------------------------------------------------------------------- */

#define TR_WND_CLASS "TricycleRacersRecompWnd"
#define TR_KEY_QUEUE_CAP 64
#define TR_MOUSE_BUTTONS 8
#define TR_JOY_BUTTONS   16

typedef struct PlayerOverrideState {
    int      enabled;
    uint32_t buttons;
    int8_t   steer;
    int8_t   throttle;
    uint32_t prev_buttons;
    int32_t  keys[PLAT_PLAYER_KEY_COUNT]; /* up/accel, right, down/brake, left, fire */
} PlayerOverrideState;

typedef struct GamepadState {
    int     connected;
    uint8_t btn_down[TR_JOY_BUTTONS + 1]; /* 1-based Blitz3D button index */
    int32_t btn_hit[TR_JOY_BUTTONS + 1];
    float   x, y, z;
    int32_t x_dir, y_dir, z_dir;
} GamepadState;

typedef struct PlatState {
    int            initialized;
    int            class_registered;
    int            headless_dialogs;

    HWND           hwnd;
    int32_t        width;
    int32_t        height;
    int32_t        logical_w;
    int32_t        logical_h;
    int            fullscreen;
    int            minimized;
    int            has_focus;
    int            should_quit;
    int            pointer_hidden;
    int            in_pump;
    uint32_t       last_pump_ms;
    char           title[256];
    char           close_prompt[256];
    plat_resize_cb resize_cb;
    void          *resize_user;

    /* High-precision monotonic clock */
    LARGE_INTEGER  qpc_freq;
    LARGE_INTEGER  qpc_start;

    /* Keyboard state indexed by DIK scancode (0..255) */
    uint8_t        key_down[256];
    int32_t        key_hit[256];
    int            arrows_as_numpad;
    int32_t        key_queue[TR_KEY_QUEUE_CAP];
    int            key_q_head;
    int            key_q_tail;

    /* Mouse state */
    int32_t        mouse_x;
    int32_t        mouse_y;
    int32_t        mouse_z;
    int32_t        mouse_dx;
    int32_t        mouse_dy;
    int32_t        mouse_dz;
    int32_t        mouse_last_x;
    int32_t        mouse_last_y;
    int            mouse_has_pos;
    uint8_t        mouse_down[TR_MOUSE_BUTTONS + 1]; /* 1=left, 2=right, 3=middle */
    int32_t        mouse_hit[TR_MOUSE_BUTTONS + 1];

    /* Dynamic XInput state */
    HMODULE             xinput_mod;
    PFN_XInputGetState  pfn_xinput_get_state;
    GamepadState        pads[TR_XINPUT_MAX_PORTS];

    /* Rollback deterministic input overrides */
    PlayerOverrideState ov[PLAT_MAX_PLAYERS];
} PlatState;

static PlatState g_plat;

/* Lookup tables initialized once in plat_init() */
static uint8_t     g_dik_to_vk[256];
static uint8_t     g_dik_to_scan[256];
static uint8_t     g_dik_to_ext[256];
static uint8_t     g_vk_to_dik[256][2];
static uint8_t     g_scan_to_dik[128][2];
static const char *g_dik_names[256];
static int         g_tables_ready = 0;

static void init_dik_tables(void) {
    size_t i;
    if (g_tables_ready) return;
    memset(g_dik_to_vk, 0, sizeof(g_dik_to_vk));
    memset(g_dik_to_scan, 0, sizeof(g_dik_to_scan));
    memset(g_dik_to_ext, 0, sizeof(g_dik_to_ext));
    memset(g_vk_to_dik, 0, sizeof(g_vk_to_dik));
    memset(g_scan_to_dik, 0, sizeof(g_scan_to_dik));
    memset((void *)g_dik_names, 0, sizeof(g_dik_names));

    for (i = 0; i < DIK_TABLE_LEN; i++) {
        const DikMapEntry *e = &g_dik_table[i];
        g_dik_to_vk[e->dik]   = e->vk;
        g_dik_to_scan[e->dik] = e->hw_scan;
        g_dik_to_ext[e->dik]  = e->extended;
        g_dik_names[e->dik]   = e->name;
        if (e->vk < 256 && g_vk_to_dik[e->vk][e->extended] == 0) {
            g_vk_to_dik[e->vk][e->extended] = e->dik;
        }
        if (e->hw_scan < 128 && g_scan_to_dik[e->hw_scan][e->extended] == 0) {
            g_scan_to_dik[e->hw_scan][e->extended] = e->dik;
        }
    }

    /* Fallbacks for generic modifier VKs */
    if (g_vk_to_dik[VK_CONTROL][0] == 0) g_vk_to_dik[VK_CONTROL][0] = TR_DIK_LCONTROL;
    if (g_vk_to_dik[VK_CONTROL][1] == 0) g_vk_to_dik[VK_CONTROL][1] = TR_DIK_RCONTROL;
    if (g_vk_to_dik[VK_MENU][0] == 0)    g_vk_to_dik[VK_MENU][0]    = TR_DIK_LMENU;
    if (g_vk_to_dik[VK_MENU][1] == 0)    g_vk_to_dik[VK_MENU][1]    = TR_DIK_RMENU;
    if (g_vk_to_dik[VK_SHIFT][0] == 0)   g_vk_to_dik[VK_SHIFT][0]   = TR_DIK_LSHIFT;
    if (g_vk_to_dik[VK_SHIFT][1] == 0)   g_vk_to_dik[VK_SHIFT][1]   = TR_DIK_RSHIFT;

    g_tables_ready = 1;
}

static void init_default_player_keys(void) {
    /* Matches game_files/Gfx/options defaults:
     * P1 = numpad 8/6/2/4 (72, 77, 80, 75) + RCtrl (157)
     * P2 = W/D/S/A (17, 32, 31, 30) + LCtrl (29) */
    static const int32_t p0_keys[PLAT_PLAYER_KEY_COUNT] = {
        TR_DIK_NUMPAD8, TR_DIK_NUMPAD6, TR_DIK_NUMPAD2, TR_DIK_NUMPAD4, TR_DIK_RCONTROL
    };
    static const int32_t p1_keys[PLAT_PLAYER_KEY_COUNT] = {
        TR_DIK_W, TR_DIK_D, TR_DIK_S, TR_DIK_A, TR_DIK_LCONTROL
    };
    memcpy(g_plat.ov[0].keys, p0_keys, sizeof(p0_keys));
    memcpy(g_plat.ov[1].keys, p1_keys, sizeof(p1_keys));
}

/* -------------------------------------------------------------------------- */
/* Helpers                                                                    */
/* -------------------------------------------------------------------------- */

static void push_key_char(int32_t ch) {
    int next = (g_plat.key_q_tail + 1) % TR_KEY_QUEUE_CAP;
    if (next == g_plat.key_q_head) {
        g_plat.key_q_head = (g_plat.key_q_head + 1) % TR_KEY_QUEUE_CAP;
    }
    g_plat.key_queue[g_plat.key_q_tail] = ch;
    g_plat.key_q_tail = next;
}

static uint32_t query_window_dpi(HWND hwnd) {
    HMODULE user32 = GetModuleHandleA("user32.dll");
    if (user32) {
        if (hwnd) {
            PFN_GetDpiForWindow pfn_win =
                (PFN_GetDpiForWindow)(uintptr_t)GetProcAddress(user32, "GetDpiForWindow");
            if (pfn_win) {
                UINT dpi = pfn_win(hwnd);
                if (dpi >= 72u && dpi <= 480u) return (uint32_t)dpi;
            }
        }
        {
            PFN_GetDpiForSystem pfn_sys =
                (PFN_GetDpiForSystem)(uintptr_t)GetProcAddress(user32, "GetDpiForSystem");
            if (pfn_sys) {
                UINT dpi = pfn_sys();
                if (dpi >= 72u && dpi <= 480u) return (uint32_t)dpi;
            }
        }
    }
    {
        HDC hdc = GetDC(hwnd);
        int dpi = hdc ? GetDeviceCaps(hdc, LOGPIXELSX) : 96;
        if (hdc) ReleaseDC(hwnd, hdc);
        return (dpi >= 72 && dpi <= 480) ? (uint32_t)dpi : 96u;
    }
}

static void adjust_window_rect_dpi(RECT *rc, DWORD style, DWORD ex_style, uint32_t dpi) {
    HMODULE user32 = GetModuleHandleA("user32.dll");
    if (user32) {
        PFN_AdjustWindowRectExForDpi pfn_adj =
            (PFN_AdjustWindowRectExForDpi)(uintptr_t)GetProcAddress(user32, "AdjustWindowRectExForDpi");
        if (pfn_adj && pfn_adj(rc, style, FALSE, ex_style, (UINT)dpi)) {
            return;
        }
    }
    AdjustWindowRectEx(rc, style, FALSE, ex_style);
}

static void on_client_mouse_move(int32_t cx, int32_t cy) {
    int32_t lx = cx, ly = cy;
    plat_client_to_logical(cx, cy, &lx, &ly);
    plat_inject_mouse_move(lx, ly);
}

static void clear_live_input_states(void) {
    memset(g_plat.key_down, 0, sizeof(g_plat.key_down));
    memset(g_plat.mouse_down, 0, sizeof(g_plat.mouse_down));
    g_plat.mouse_dx = 0;
    g_plat.mouse_dy = 0;
    g_plat.mouse_dz = 0;
    g_plat.mouse_has_pos = 0;
}

static void handle_key_transition(uint32_t dik, int is_down) {
    if (dik == 0 || dik >= 256) return;
    if (g_plat.arrows_as_numpad) {
        if (dik == TR_DIK_UP)         dik = TR_DIK_NUMPAD8;
        else if (dik == TR_DIK_RIGHT) dik = TR_DIK_NUMPAD6;
        else if (dik == TR_DIK_DOWN)  dik = TR_DIK_NUMPAD2;
        else if (dik == TR_DIK_LEFT)  dik = TR_DIK_NUMPAD4;
    }
    if (is_down) {
        if (!g_plat.key_down[dik]) {
            g_plat.key_hit[dik]++;
        }
        g_plat.key_down[dik] = 1;
    } else {
        g_plat.key_down[dik] = 0;
    }
}

void plat_set_arrows_as_numpad(int enabled) {
    g_plat.arrows_as_numpad = enabled ? 1 : 0;
}

static uint32_t translate_msg_to_dik(WPARAM wParam, LPARAM lParam) {
    uint32_t hw_scan = (uint32_t)((lParam >> 16) & 0xFFu);
    int is_ext = (lParam & (1L << 24)) ? 1 : 0;
    uint32_t vk = (uint32_t)wParam;
    uint32_t dik;

    if (vk == VK_SHIFT) {
        UINT mapped = MapVirtualKeyA(hw_scan, MAPVK_VSC_TO_VK_EX);
        if (mapped == VK_RSHIFT) return TR_DIK_RSHIFT;
        return TR_DIK_LSHIFT;
    }
    if (vk == VK_CONTROL) {
        return is_ext ? TR_DIK_RCONTROL : TR_DIK_LCONTROL;
    }
    if (vk == VK_MENU) {
        return is_ext ? TR_DIK_RMENU : TR_DIK_LMENU;
    }
    if (vk == VK_PAUSE) {
        return TR_DIK_PAUSE;
    }
    if (vk == VK_NUMLOCK) {
        return TR_DIK_NUMLOCK;
    }
    if (vk == VK_SNAPSHOT) {
        return TR_DIK_SYSRQ;
    }

    dik = plat_scancode_to_dik(hw_scan, is_ext);
    if (dik != 0) return dik;
    return plat_vk_to_dik(vk, is_ext);
}

static float normalize_thumb(SHORT val) {
    int32_t v = (int32_t)val;
    int32_t abs_v = (v < 0) ? -v : v;
    if (abs_v <= TR_XINPUT_THUMB_DEADZONE) return 0.0f;
    if (abs_v > 32767) abs_v = 32767;
    {
        float norm = (float)(abs_v - TR_XINPUT_THUMB_DEADZONE) /
                     (float)(32767 - TR_XINPUT_THUMB_DEADZONE);
        return (v < 0) ? -norm : norm;
    }
}

static int32_t axis_to_dir(float v) {
    if (v <= -0.35f) return -1;
    if (v >=  0.35f) return  1;
    return 0;
}

static int player_override_key_down(int player, int32_t dik) {
    const PlayerOverrideState *ov;
    int is_up, is_down, is_left, is_right, is_fire;

    if (player < 0 || player >= PLAT_MAX_PLAYERS) return 0;
    ov = &g_plat.ov[player];
    if (!ov->enabled) return 0;

    is_up    = (ov->throttle > 32)  || ((ov->buttons & PLAT_BTN_ACCEL) != 0u);
    is_down  = (ov->throttle < -32) || ((ov->buttons & PLAT_BTN_BRAKE) != 0u);
    is_left  = (ov->steer < -32)    || ((ov->buttons & PLAT_BTN_LEFT)  != 0u);
    is_right = (ov->steer > 32)     || ((ov->buttons & PLAT_BTN_RIGHT) != 0u);
    is_fire  = ((ov->buttons & PLAT_BTN_WEAPON) != 0u);

    if (dik == ov->keys[0]) return is_up;
    if (dik == ov->keys[1]) return is_right;
    if (dik == ov->keys[2]) return is_down;
    if (dik == ov->keys[3]) return is_left;
    if (dik == ov->keys[4]) return is_fire;

    /* Also accept standard arrow keys for player 0 when configured with numpad defaults */
    if (player == 0 && ov->keys[0] == TR_DIK_NUMPAD8) {
        if (dik == TR_DIK_UP)    return is_up;
        if (dik == TR_DIK_RIGHT) return is_right;
        if (dik == TR_DIK_DOWN)  return is_down;
        if (dik == TR_DIK_LEFT)  return is_left;
    }

    if (dik == TR_DIK_ESCAPE && (ov->buttons & PLAT_BTN_PAUSE)) {
        return 1;
    }
    return 0;
}

/* -------------------------------------------------------------------------- */
/* Win32 Window Procedure                                                     */
/* -------------------------------------------------------------------------- */

static LRESULT CALLBACK tr_wnd_proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_CLOSE:
        if (g_plat.close_prompt[0] != '\0' && !g_plat.headless_dialogs) {
            int res = MessageBoxA(hwnd, g_plat.close_prompt,
                                  g_plat.title[0] ? g_plat.title : "Tricycle Racers",
                                  MB_OKCANCEL | MB_ICONQUESTION);
            if (res != IDOK) {
                return 0;
            }
        }
        g_plat.should_quit = 1;
        return 0;

    case WM_DESTROY:
        if (g_plat.hwnd == hwnd) {
            g_plat.hwnd = NULL;
        }
        return 0;

    case WM_ACTIVATE:
        if (LOWORD(wParam) == WA_INACTIVE) {
            g_plat.has_focus = 0;
            clear_live_input_states();
        } else {
            g_plat.has_focus = 1;
        }
        return 0;

    case WM_KILLFOCUS:
        g_plat.has_focus = 0;
        clear_live_input_states();
        return 0;

    case WM_SETFOCUS:
        g_plat.has_focus = 1;
        return 0;

    case WM_SIZE:
        if (wParam == SIZE_MINIMIZED) {
            g_plat.minimized = 1;
            clear_live_input_states();
        } else {
            int32_t nw = (int32_t)LOWORD(lParam);
            int32_t nh = (int32_t)HIWORD(lParam);
            g_plat.minimized = 0;
            if (nw > 0 && nh > 0 && (nw != g_plat.width || nh != g_plat.height)) {
                g_plat.width = nw;
                g_plat.height = nh;
                if (g_plat.resize_cb) {
                    g_plat.resize_cb(nw, nh, g_plat.resize_user);
                }
            }
        }
        return 0;

    case WM_KEYDOWN:
    case WM_SYSKEYDOWN: {
        uint32_t dik = translate_msg_to_dik(wParam, lParam);
        handle_key_transition(dik, 1);
        if (msg == WM_SYSKEYDOWN && wParam == VK_F4) {
            return DefWindowProcA(hwnd, msg, wParam, lParam);
        }
        return 0;
    }

    case WM_KEYUP:
    case WM_SYSKEYUP: {
        uint32_t dik = translate_msg_to_dik(wParam, lParam);
        handle_key_transition(dik, 0);
        return 0;
    }

    case WM_CHAR:
        if (wParam >= 1 && wParam <= 127) {
            push_key_char((int32_t)wParam);
        }
        return 0;

    case WM_GETMINMAXINFO: {
        MINMAXINFO *mmi = (MINMAXINFO *)lParam;
        if (mmi) {
            mmi->ptMinTrackSize.x = 320;
            mmi->ptMinTrackSize.y = 240;
        }
        return 0;
    }

    case WM_DPICHANGED: {
        const RECT *suggested = (const RECT *)lParam;
        if (suggested && !g_plat.fullscreen) {
            SetWindowPos(hwnd, NULL,
                         suggested->left, suggested->top,
                         suggested->right - suggested->left,
                         suggested->bottom - suggested->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
        }
        return 0;
    }

    case WM_MOUSEMOVE:
        on_client_mouse_move((int32_t)GET_X_LPARAM(lParam),
                             (int32_t)GET_Y_LPARAM(lParam));
        return 0;

    case WM_LBUTTONDOWN:
        g_plat.has_focus = 1;
        if (GetFocus() != hwnd) SetFocus(hwnd);
        SetCapture(hwnd);
        on_client_mouse_move((int32_t)GET_X_LPARAM(lParam),
                             (int32_t)GET_Y_LPARAM(lParam));
        plat_inject_mouse_button(1, 1);
        return 0;
    case WM_LBUTTONUP:
        if (GetCapture() == hwnd) ReleaseCapture();
        on_client_mouse_move((int32_t)GET_X_LPARAM(lParam),
                             (int32_t)GET_Y_LPARAM(lParam));
        plat_inject_mouse_button(1, 0);
        return 0;

    case WM_RBUTTONDOWN:
        g_plat.has_focus = 1;
        if (GetFocus() != hwnd) SetFocus(hwnd);
        SetCapture(hwnd);
        on_client_mouse_move((int32_t)GET_X_LPARAM(lParam),
                             (int32_t)GET_Y_LPARAM(lParam));
        plat_inject_mouse_button(2, 1);
        return 0;
    case WM_RBUTTONUP:
        if (GetCapture() == hwnd) ReleaseCapture();
        on_client_mouse_move((int32_t)GET_X_LPARAM(lParam),
                             (int32_t)GET_Y_LPARAM(lParam));
        plat_inject_mouse_button(2, 0);
        return 0;

    case WM_MBUTTONDOWN:
        g_plat.has_focus = 1;
        if (GetFocus() != hwnd) SetFocus(hwnd);
        SetCapture(hwnd);
        on_client_mouse_move((int32_t)GET_X_LPARAM(lParam),
                             (int32_t)GET_Y_LPARAM(lParam));
        plat_inject_mouse_button(3, 1);
        return 0;
    case WM_MBUTTONUP:
        if (GetCapture() == hwnd) ReleaseCapture();
        on_client_mouse_move((int32_t)GET_X_LPARAM(lParam),
                             (int32_t)GET_Y_LPARAM(lParam));
        plat_inject_mouse_button(3, 0);
        return 0;

    case WM_MOUSEWHEEL: {
        int32_t delta = (int32_t)GET_WHEEL_DELTA_WPARAM(wParam) / WHEEL_DELTA;
        plat_inject_mouse_wheel(delta);
        return 0;
    }

    case WM_SETCURSOR:
        if (LOWORD(lParam) == HTCLIENT && g_plat.pointer_hidden) {
            SetCursor(NULL);
            return TRUE;
        }
        break;

    case WM_SYSCOMMAND:
        if ((wParam & 0xFFF0u) == SC_KEYMENU) {
            return 0;
        }
        break;

    default:
        break;
    }
    return DefWindowProcA(hwnd, msg, wParam, lParam);
}

/* -------------------------------------------------------------------------- */
/* Lifecycle & Window API                                                     */
/* -------------------------------------------------------------------------- */

void plat_enable_dpi_awareness(void) {
    HMODULE user32 = GetModuleHandleA("user32.dll");
    if (user32) {
        PFN_SetProcessDpiAwarenessContext pfn_v2 =
            (PFN_SetProcessDpiAwarenessContext)(uintptr_t)
                GetProcAddress(user32, "SetProcessDpiAwarenessContext");
        if (pfn_v2) {
            /* DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 = (HANDLE)-4 */
            if (pfn_v2((HANDLE)(intptr_t)-4)) {
                return;
            }
        }
        {
            PFN_SetProcessDPIAware pfn_legacy =
                (PFN_SetProcessDPIAware)(uintptr_t)
                    GetProcAddress(user32, "SetProcessDPIAware");
            if (pfn_legacy) {
                pfn_legacy();
            }
        }
    }
}

static void load_xinput(void) {
    static const char *const dlls[] = {
        "xinput1_4.dll",
        "xinput9_1_0.dll",
        "xinput1_3.dll"
    };
    size_t i;
    if (g_plat.xinput_mod) return;
    for (i = 0; i < sizeof(dlls) / sizeof(dlls[0]); i++) {
        HMODULE mod = LoadLibraryA(dlls[i]);
        if (mod) {
            PFN_XInputGetState pfn =
                (PFN_XInputGetState)(uintptr_t)GetProcAddress(mod, "XInputGetState");
            if (pfn) {
                g_plat.xinput_mod = mod;
                g_plat.pfn_xinput_get_state = pfn;
                return;
            }
            FreeLibrary(mod);
        }
    }
}

int plat_init(void) {
    if (g_plat.initialized) return 1;
    memset(&g_plat, 0, sizeof(g_plat));
    init_dik_tables();
    init_default_player_keys();

    plat_enable_dpi_awareness();
    QueryPerformanceFrequency(&g_plat.qpc_freq);
    QueryPerformanceCounter(&g_plat.qpc_start);
    timeBeginPeriod(1);
    load_xinput();

    g_plat.has_focus = 1;
    g_plat.initialized = 1;
    return 1;
}

void plat_shutdown(void) {
    if (!g_plat.initialized) return;
    plat_destroy_window();
    if (g_plat.class_registered) {
        UnregisterClassA(TR_WND_CLASS, GetModuleHandleA(NULL));
        g_plat.class_registered = 0;
    }
    if (g_plat.xinput_mod) {
        FreeLibrary(g_plat.xinput_mod);
        g_plat.xinput_mod = NULL;
        g_plat.pfn_xinput_get_state = NULL;
    }
    timeEndPeriod(1);
    g_plat.initialized = 0;
}

int plat_create_window(int32_t width, int32_t height, int32_t mode, const char *title) {
    HINSTANCE hinst = GetModuleHandleA(NULL);
    DWORD style, ex_style;
    RECT rc;
    int win_x = CW_USEDEFAULT;
    int win_y = CW_USEDEFAULT;
    int win_w, win_h;

    if (!g_plat.initialized) plat_init();
    if (width <= 0) width = 800;
    if (height <= 0) height = 600;

    if (title && title[0] != '\0') {
        strncpy_s(g_plat.title, sizeof(g_plat.title), title, _TRUNCATE);
    } else if (g_plat.title[0] == '\0') {
        strncpy_s(g_plat.title, sizeof(g_plat.title), "Tricycle Racers", _TRUNCATE);
    }

    if (!g_plat.class_registered) {
        WNDCLASSEXA wc;
        memset(&wc, 0, sizeof(wc));
        wc.cbSize        = sizeof(wc);
        wc.style         = CS_HREDRAW | CS_VREDRAW | CS_OWNDC;
        wc.lpfnWndProc   = tr_wnd_proc;
        wc.hInstance     = hinst;
        wc.hCursor       = LoadCursorA(NULL, IDC_ARROW);
        wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
        wc.lpszClassName = TR_WND_CLASS;
        if (!RegisterClassExA(&wc)) {
            return 0;
        }
        g_plat.class_registered = 1;
    }

    if (g_plat.hwnd) {
        plat_destroy_window();
    }

    g_plat.fullscreen = (mode == 1) ? 1 : 0;
    g_plat.minimized = 0;
    g_plat.should_quit = 0;

    if (g_plat.fullscreen) {
        HMONITOR mon = MonitorFromPoint((POINT){ 0, 0 }, MONITOR_DEFAULTTOPRIMARY);
        MONITORINFO mi;
        mi.cbSize = sizeof(mi);
        style = WS_POPUP | WS_VISIBLE;
        ex_style = WS_EX_APPWINDOW;
        if (GetMonitorInfoA(mon, &mi)) {
            win_x = mi.rcMonitor.left;
            win_y = mi.rcMonitor.top;
            win_w = mi.rcMonitor.right - mi.rcMonitor.left;
            win_h = mi.rcMonitor.bottom - mi.rcMonitor.top;
            g_plat.width = win_w;
            g_plat.height = win_h;
        } else {
            win_x = 0;
            win_y = 0;
            win_w = GetSystemMetrics(SM_CXSCREEN);
            win_h = GetSystemMetrics(SM_CYSCREEN);
            g_plat.width = win_w;
            g_plat.height = win_h;
        }
    } else {
        uint32_t dpi = query_window_dpi(NULL);
        HMONITOR mon = MonitorFromPoint((POINT){ 0, 0 }, MONITOR_DEFAULTTOPRIMARY);
        MONITORINFO mi;
        int work_x = 0, work_y = 0;
        int work_w = GetSystemMetrics(SM_CXSCREEN);
        int work_h = GetSystemMetrics(SM_CYSCREEN);
        mi.cbSize = sizeof(mi);
        if (GetMonitorInfoA(mon, &mi)) {
            work_x = mi.rcWork.left;
            work_y = mi.rcWork.top;
            work_w = mi.rcWork.right - mi.rcWork.left;
            work_h = mi.rcWork.bottom - mi.rcWork.top;
        }

        style = WS_OVERLAPPEDWINDOW | WS_VISIBLE;
        ex_style = WS_EX_APPWINDOW;
        rc.left = 0;
        rc.top = 0;
        rc.right = width;
        rc.bottom = height;
        adjust_window_rect_dpi(&rc, style, ex_style, dpi);
        win_w = rc.right - rc.left;
        win_h = rc.bottom - rc.top;

        /* Clamp to monitor work area while preserving aspect ratio if oversized */
        if (work_w > 100 && work_h > 100 && (win_w > work_w || win_h > work_h)) {
            int max_cw = work_w - ((rc.right - rc.left) - width);
            int max_ch = work_h - ((rc.bottom - rc.top) - height);
            if (max_cw > 320 && max_ch > 240) {
                double sx = (double)max_cw / (double)width;
                double sy = (double)max_ch / (double)height;
                double sc = (sx < sy) ? sx : sy;
                if (sc < 1.0) {
                    width  = (int32_t)((double)width * sc);
                    height = (int32_t)((double)height * sc);
                    rc.left = 0; rc.top = 0; rc.right = width; rc.bottom = height;
                    adjust_window_rect_dpi(&rc, style, ex_style, dpi);
                    win_w = rc.right - rc.left;
                    win_h = rc.bottom - rc.top;
                }
            }
        }
        win_x = work_x + (work_w - win_w) / 2;
        win_y = work_y + (work_h - win_h) / 2;
        g_plat.width = width;
        g_plat.height = height;
    }

    if (g_plat.logical_w <= 0 || g_plat.logical_h <= 0) {
        g_plat.logical_w = g_plat.width;
        g_plat.logical_h = g_plat.height;
    }

    g_plat.hwnd = CreateWindowExA(
        ex_style, TR_WND_CLASS, g_plat.title, style,
        win_x, win_y, win_w, win_h,
        NULL, NULL, hinst, NULL
    );
    if (!g_plat.hwnd) {
        return 0;
    }

    ShowWindow(g_plat.hwnd, SW_SHOW);
    UpdateWindow(g_plat.hwnd);
    SetForegroundWindow(g_plat.hwnd);
    SetFocus(g_plat.hwnd);
    g_plat.has_focus = 1;

    /* Initialize mouse position cleanly inside logical bounds */
    {
        POINT pt;
        if (GetCursorPos(&pt) && ScreenToClient(g_plat.hwnd, &pt) &&
            pt.x >= 0 && pt.x < g_plat.width && pt.y >= 0 && pt.y < g_plat.height) {
            plat_client_to_logical(pt.x, pt.y, &g_plat.mouse_x, &g_plat.mouse_y);
        } else {
            g_plat.mouse_x = g_plat.logical_w / 2;
            g_plat.mouse_y = g_plat.logical_h / 2;
        }
        g_plat.mouse_last_x = g_plat.mouse_x;
        g_plat.mouse_last_y = g_plat.mouse_y;
        g_plat.mouse_has_pos = 1;
    }
    return 1;
}

void plat_set_logical_size(int32_t width, int32_t height) {
    if (width > 0) g_plat.logical_w = width;
    if (height > 0) g_plat.logical_h = height;
}

int32_t plat_get_logical_width(void) {
    return (g_plat.logical_w > 0) ? g_plat.logical_w : g_plat.width;
}

int32_t plat_get_logical_height(void) {
    return (g_plat.logical_h > 0) ? g_plat.logical_h : g_plat.height;
}

void plat_client_to_logical(int32_t cx, int32_t cy, int32_t *out_lx, int32_t *out_ly) {
    int32_t lw = plat_get_logical_width();
    int32_t lh = plat_get_logical_height();
    int32_t cw = g_plat.width;
    int32_t ch = g_plat.height;
    int32_t lx = cx, ly = cy;
    if (lw > 0 && cw > 0 && lw != cw) {
        lx = (int32_t)(((int64_t)cx * (int64_t)lw) / (int64_t)cw);
    }
    if (lh > 0 && ch > 0 && lh != ch) {
        ly = (int32_t)(((int64_t)cy * (int64_t)lh) / (int64_t)ch);
    }
    if (lw > 0) {
        if (lx < 0) lx = 0;
        if (lx >= lw) lx = lw - 1;
    }
    if (lh > 0) {
        if (ly < 0) ly = 0;
        if (ly >= lh) ly = lh - 1;
    }
    if (out_lx) *out_lx = lx;
    if (out_ly) *out_ly = ly;
}

void plat_logical_to_client(int32_t lx, int32_t ly, int32_t *out_cx, int32_t *out_cy) {
    int32_t lw = plat_get_logical_width();
    int32_t lh = plat_get_logical_height();
    int32_t cw = g_plat.width;
    int32_t ch = g_plat.height;
    int32_t cx = lx, cy = ly;
    if (lw > 0 && cw > 0 && lw != cw) {
        cx = (int32_t)(((int64_t)lx * (int64_t)cw) / (int64_t)lw);
    }
    if (lh > 0 && ch > 0 && lh != ch) {
        cy = (int32_t)(((int64_t)ly * (int64_t)ch) / (int64_t)lh);
    }
    if (out_cx) *out_cx = cx;
    if (out_cy) *out_cy = cy;
}

int plat_set_window_client_size(int32_t width, int32_t height, int center) {
    DWORD style, ex_style;
    RECT rc;
    uint32_t dpi;
    int win_w, win_h;
    int win_x = 0, win_y = 0;
    UINT flags = SWP_NOZORDER | SWP_NOACTIVATE;

    if (!g_plat.hwnd || g_plat.fullscreen || width <= 0 || height <= 0) return 0;

    style    = (DWORD)GetWindowLongPtrA(g_plat.hwnd, GWL_STYLE);
    ex_style = (DWORD)GetWindowLongPtrA(g_plat.hwnd, GWL_EXSTYLE);
    dpi      = query_window_dpi(g_plat.hwnd);
    rc.left = 0; rc.top = 0; rc.right = width; rc.bottom = height;
    adjust_window_rect_dpi(&rc, style, ex_style, dpi);
    win_w = rc.right - rc.left;
    win_h = rc.bottom - rc.top;

    if (center) {
        HMONITOR mon = MonitorFromWindow(g_plat.hwnd, MONITOR_DEFAULTTOPRIMARY);
        MONITORINFO mi;
        mi.cbSize = sizeof(mi);
        if (GetMonitorInfoA(mon, &mi)) {
            int work_w = mi.rcWork.right - mi.rcWork.left;
            int work_h = mi.rcWork.bottom - mi.rcWork.top;
            if (win_w > work_w) win_w = work_w;
            if (win_h > work_h) win_h = work_h;
            win_x = mi.rcWork.left + (work_w - win_w) / 2;
            win_y = mi.rcWork.top  + (work_h - win_h) / 2;
        }
    } else {
        flags |= SWP_NOMOVE;
    }

    return SetWindowPos(g_plat.hwnd, NULL, win_x, win_y, win_w, win_h, flags) ? 1 : 0;
}

void plat_destroy_window(void) {
    if (g_plat.hwnd) {
        DestroyWindow(g_plat.hwnd);
        g_plat.hwnd = NULL;
    }
    if (g_plat.pointer_hidden) {
        ShowCursor(TRUE);
        g_plat.pointer_hidden = 0;
    }
}

void *plat_get_hwnd(void)             { return (void *)g_plat.hwnd; }
int32_t plat_get_width(void)          { return g_plat.width; }
int32_t plat_get_height(void)         { return g_plat.height; }
int plat_is_fullscreen(void)          { return g_plat.fullscreen; }
int plat_is_minimized(void)           { return g_plat.minimized; }
int plat_has_focus(void)              { return g_plat.has_focus; }
int plat_should_quit(void)            { return g_plat.should_quit; }
void plat_request_quit(void)          { g_plat.should_quit = 1; }
void plat_set_headless_dialogs(int s) { g_plat.headless_dialogs = s ? 1 : 0; }

void plat_set_resize_callback(plat_resize_cb cb, void *user) {
    g_plat.resize_cb = cb;
    g_plat.resize_user = user;
}

static uint32_t monotonic_ms_raw(void) {
    LARGE_INTEGER now;
    int64_t delta, freq, q, r;
    if (!g_plat.initialized || g_plat.qpc_freq.QuadPart <= 0) {
        return (uint32_t)GetTickCount64();
    }
    QueryPerformanceCounter(&now);
    delta = now.QuadPart - g_plat.qpc_start.QuadPart;
    if (delta < 0) return 0u;
    freq = g_plat.qpc_freq.QuadPart;
    q = delta / freq;
    r = delta % freq;
    return (uint32_t)(q * 1000 + (r * 1000) / freq);
}

int plat_pump_events(void) {
    MSG msg;
    if (g_plat.in_pump) {
        return g_plat.should_quit ? 0 : 1;
    }
    g_plat.in_pump = 1;
    while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
        if (msg.message == WM_QUIT) {
            g_plat.should_quit = 1;
            continue;
        }
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
    plat_poll_gamepads();
    g_plat.last_pump_ms = monotonic_ms_raw();
    g_plat.in_pump = 0;
    return g_plat.should_quit ? 0 : 1;
}

void plat_pump_if_due(void) {
    uint32_t now;
    if (!g_plat.initialized || !g_plat.hwnd || g_plat.in_pump) return;
    if (plat_is_input_override_active()) return;
    now = monotonic_ms_raw();
    if ((uint32_t)(now - g_plat.last_pump_ms) >= 4u) {
        plat_pump_events();
    }
}

/* -------------------------------------------------------------------------- */
/* Monotonic Clock                                                            */
/* -------------------------------------------------------------------------- */

uint32_t bb_plat_monotonic_ms(void) {
    /* Keep Win32 message queue responsive even during tight MilliSecs() wait loops. */
    plat_pump_if_due();
    return monotonic_ms_raw();
}

/* -------------------------------------------------------------------------- */
/* DIK <-> VK <-> Hardware Scancode Mapping                                   */
/* -------------------------------------------------------------------------- */

uint32_t plat_dik_to_vk(uint32_t dik) {
    init_dik_tables();
    if (dik >= 256) return 0;
    return g_dik_to_vk[dik];
}

uint32_t plat_vk_to_dik(uint32_t vk, int is_extended) {
    int ext = is_extended ? 1 : 0;
    init_dik_tables();
    if (vk >= 256) return 0;
    if (g_vk_to_dik[vk][ext] != 0) return g_vk_to_dik[vk][ext];
    return g_vk_to_dik[vk][ext ^ 1];
}

uint32_t plat_scancode_to_dik(uint32_t hw_scancode, int is_extended) {
    int ext = is_extended ? 1 : 0;
    init_dik_tables();
    if (hw_scancode >= 128) return 0;
    return g_scan_to_dik[hw_scancode][ext];
}

uint32_t plat_dik_to_scancode(uint32_t dik, int *out_is_extended) {
    init_dik_tables();
    if (dik >= 256) {
        if (out_is_extended) *out_is_extended = 0;
        return 0;
    }
    if (out_is_extended) *out_is_extended = (int)g_dik_to_ext[dik];
    return g_dik_to_scan[dik];
}

const char *plat_dik_name(uint32_t dik) {
    init_dik_tables();
    if (dik >= 256 || !g_dik_names[dik]) return "UNKNOWN";
    return g_dik_names[dik];
}

/* -------------------------------------------------------------------------- */
/* Rollback Deterministic Input Override Hook                                 */
/* -------------------------------------------------------------------------- */

void plat_set_player_keys(int player, const int32_t keys[PLAT_PLAYER_KEY_COUNT]) {
    if (player < 0 || player >= PLAT_MAX_PLAYERS || !keys) return;
    memcpy(g_plat.ov[player].keys, keys, sizeof(g_plat.ov[player].keys));
}

static int g_override_joy_enabled = 1;

void plat_set_override_joy_enabled(int enabled) {
    g_override_joy_enabled = enabled ? 1 : 0;
}

void plat_set_input_override(int player, int enabled, uint32_t buttons_mask,
                             int8_t steer, int8_t throttle) {
    PlayerOverrideState *ov;
    if (player < 0 || player >= PLAT_MAX_PLAYERS) return;
    ov = &g_plat.ov[player];
    ov->prev_buttons = ov->buttons;
    ov->enabled      = enabled ? 1 : 0;
    ov->buttons      = buttons_mask;
    ov->steer        = steer;
    ov->throttle     = throttle;
}

void plat_clear_input_overrides(void) {
    int i;
    for (i = 0; i < PLAT_MAX_PLAYERS; i++) {
        g_plat.ov[i].enabled      = 0;
        g_plat.ov[i].buttons      = 0;
        g_plat.ov[i].prev_buttons = 0;
        g_plat.ov[i].steer        = 0;
        g_plat.ov[i].throttle     = 0;
    }
}

int plat_is_input_override_active(void) {
    return (g_plat.ov[0].enabled || g_plat.ov[1].enabled) ? 1 : 0;
}

/* -------------------------------------------------------------------------- */
/* Synthetic Input Injection                                                  */
/* -------------------------------------------------------------------------- */

void plat_inject_key_event(uint32_t dik, int is_down) {
    handle_key_transition(dik, is_down);
}

void plat_inject_char(int32_t ch) {
    push_key_char(ch);
}

void plat_inject_mouse_move(int32_t x, int32_t y) {
    if (g_plat.mouse_has_pos) {
        g_plat.mouse_dx += (x - g_plat.mouse_last_x);
        g_plat.mouse_dy += (y - g_plat.mouse_last_y);
    }
    g_plat.mouse_x = x;
    g_plat.mouse_y = y;
    g_plat.mouse_last_x = x;
    g_plat.mouse_last_y = y;
    g_plat.mouse_has_pos = 1;
}

void plat_inject_mouse_button(int32_t button, int is_down) {
    if (button < 1 || button > TR_MOUSE_BUTTONS) return;
    if (is_down) {
        if (!g_plat.mouse_down[button]) {
            g_plat.mouse_hit[button]++;
        }
        g_plat.mouse_down[button] = 1;
    } else {
        g_plat.mouse_down[button] = 0;
    }
}

void plat_inject_mouse_wheel(int32_t delta) {
    g_plat.mouse_z += delta;
    g_plat.mouse_dz += delta;
}

/* -------------------------------------------------------------------------- */
/* Dynamic XInput Polling                                                     */
/* -------------------------------------------------------------------------- */

int plat_is_xinput_loaded(void) {
    return g_plat.pfn_xinput_get_state ? 1 : 0;
}

void plat_poll_gamepads(void) {
    DWORD port;
    if (!g_plat.pfn_xinput_get_state) return;

    for (port = 0; port < TR_XINPUT_MAX_PORTS; port++) {
        TRXInputState xs;
        GamepadState *gp = &g_plat.pads[port];
        DWORD res = g_plat.pfn_xinput_get_state(port, &xs);
        if (res != ERROR_SUCCESS) {
            gp->connected = 0;
            gp->x = gp->y = gp->z = 0.0f;
            gp->x_dir = gp->y_dir = gp->z_dir = 0;
            memset(gp->btn_down, 0, sizeof(gp->btn_down));
            continue;
        }

        gp->connected = 1;
        {
            WORD b = xs.Gamepad.wButtons;
            float lx = normalize_thumb(xs.Gamepad.sThumbLX);
            float ly = -normalize_thumb(xs.Gamepad.sThumbLY); /* Blitz3D: -1=up, +1=down */
            float lt = (xs.Gamepad.bLeftTrigger  > TR_XINPUT_TRIGGER_THRESHOLD)
                       ? (float)xs.Gamepad.bLeftTrigger / 255.0f : 0.0f;
            float rt = (xs.Gamepad.bRightTrigger > TR_XINPUT_TRIGGER_THRESHOLD)
                       ? (float)xs.Gamepad.bRightTrigger / 255.0f : 0.0f;

            if (b & TR_XINPUT_GAMEPAD_DPAD_LEFT)  lx = -1.0f;
            if (b & TR_XINPUT_GAMEPAD_DPAD_RIGHT) lx =  1.0f;
            if (b & TR_XINPUT_GAMEPAD_DPAD_UP)    ly = -1.0f;
            if (b & TR_XINPUT_GAMEPAD_DPAD_DOWN)  ly =  1.0f;

            gp->x = lx;
            gp->y = ly;
            gp->z = rt - lt;
            gp->x_dir = axis_to_dir(lx);
            gp->y_dir = axis_to_dir(ly);
            gp->z_dir = axis_to_dir(gp->z);

            {
                static const WORD btn_masks[11] = {
                    0,
                    TR_XINPUT_GAMEPAD_A,
                    TR_XINPUT_GAMEPAD_B,
                    TR_XINPUT_GAMEPAD_X,
                    TR_XINPUT_GAMEPAD_Y,
                    TR_XINPUT_GAMEPAD_LEFT_SHOULDER,
                    TR_XINPUT_GAMEPAD_RIGHT_SHOULDER,
                    TR_XINPUT_GAMEPAD_BACK,
                    TR_XINPUT_GAMEPAD_START,
                    TR_XINPUT_GAMEPAD_LEFT_THUMB,
                    TR_XINPUT_GAMEPAD_RIGHT_THUMB
                };
                int idx;
                for (idx = 1; idx <= 10; idx++) {
                    uint8_t down = (b & btn_masks[idx]) ? 1u : 0u;
                    if (down && !gp->btn_down[idx]) {
                        gp->btn_hit[idx]++;
                    }
                    gp->btn_down[idx] = down;
                }
            }
        }
    }
}

/* -------------------------------------------------------------------------- */
/* bb_plat_* Keyboard / Mouse / Joy APIs (bb_subsystems.h)                    */
/* -------------------------------------------------------------------------- */

static int32_t dik_arrow_alias_for_numpad(int32_t dik) {
    /* game_files/Gfx/options stores P1 directions as 72/77/80/75 (NUMPAD8/6/2/4).
     * Accept standard arrow keys (200/205/208/203) seamlessly on modern keyboards. */
    switch (dik) {
    case TR_DIK_NUMPAD8: return TR_DIK_UP;
    case TR_DIK_NUMPAD6: return TR_DIK_RIGHT;
    case TR_DIK_NUMPAD2: return TR_DIK_DOWN;
    case TR_DIK_NUMPAD4: return TR_DIK_LEFT;
    default:             return 0;
    }
}

int32_t bb_plat_key_down(int32_t key) {
    int32_t alias;
    if (key <= 0 || key >= 256) return 0;
    if (plat_is_input_override_active()) {
        /* Strict determinism: never read live async OS keyboard state during sim/replay. */
        int hit = player_override_key_down(0, key) || player_override_key_down(1, key);
        return hit ? 1 : 0;
    }
    if (g_plat.key_down[key]) return 1;
    alias = dik_arrow_alias_for_numpad(key);
    if (alias > 0 && g_plat.key_down[alias]) return 1;
    return 0;
}

int32_t bb_plat_key_hit(int32_t key) {
    int32_t count, alias;
    if (key <= 0 || key >= 256) return 0;
    if (plat_is_input_override_active()) {
        return 0;
    }
    count = g_plat.key_hit[key];
    g_plat.key_hit[key] = 0;
    alias = dik_arrow_alias_for_numpad(key);
    if (alias > 0) {
        count += g_plat.key_hit[alias];
        g_plat.key_hit[alias] = 0;
    }
    return count;
}

int32_t bb_plat_get_key(void) {
    int32_t ch;
    if (g_plat.key_q_head == g_plat.key_q_tail) return 0;
    ch = g_plat.key_queue[g_plat.key_q_head];
    g_plat.key_q_head = (g_plat.key_q_head + 1) % TR_KEY_QUEUE_CAP;
    return ch;
}

void bb_plat_flush_keys(void) {
    memset(g_plat.key_hit, 0, sizeof(g_plat.key_hit));
    g_plat.key_q_head = 0;
    g_plat.key_q_tail = 0;
}

int32_t bb_plat_mouse_x(void) { return g_plat.mouse_x; }
int32_t bb_plat_mouse_y(void) { return g_plat.mouse_y; }
int32_t bb_plat_mouse_z(void) { return g_plat.mouse_z; }

int32_t bb_plat_mouse_x_speed(void) {
    int32_t d = g_plat.mouse_dx;
    g_plat.mouse_dx = 0;
    return d;
}

int32_t bb_plat_mouse_y_speed(void) {
    int32_t d = g_plat.mouse_dy;
    g_plat.mouse_dy = 0;
    return d;
}

int32_t bb_plat_mouse_down(int32_t button) {
    if (button < 1 || button > TR_MOUSE_BUTTONS) return 0;
    return g_plat.mouse_down[button] ? 1 : 0;
}

int32_t bb_plat_mouse_hit(int32_t button) {
    int32_t c;
    if (button < 1 || button > TR_MOUSE_BUTTONS) return 0;
    c = g_plat.mouse_hit[button];
    g_plat.mouse_hit[button] = 0;
    return c;
}

void bb_plat_flush_mouse(void) {
    memset(g_plat.mouse_hit, 0, sizeof(g_plat.mouse_hit));
    g_plat.mouse_dx = 0;
    g_plat.mouse_dy = 0;
    g_plat.mouse_dz = 0;
}

void bb_plat_move_mouse(int32_t x, int32_t y) {
    int32_t lw = plat_get_logical_width();
    int32_t lh = plat_get_logical_height();
    if (lw > 0) {
        if (x < 0) x = 0;
        if (x >= lw) x = lw - 1;
    }
    if (lh > 0) {
        if (y < 0) y = 0;
        if (y >= lh) y = lh - 1;
    }
    g_plat.mouse_x = x;
    g_plat.mouse_y = y;
    g_plat.mouse_last_x = x;
    g_plat.mouse_last_y = y;
    g_plat.mouse_has_pos = 1;
    if (g_plat.hwnd) {
        int32_t cx = x, cy = y;
        POINT pt;
        plat_logical_to_client(x, y, &cx, &cy);
        pt.x = cx;
        pt.y = cy;
        ClientToScreen(g_plat.hwnd, &pt);
        SetCursorPos(pt.x, pt.y);
    }
}

void bb_plat_hide_pointer(void) {
    if (!g_plat.pointer_hidden) {
        ShowCursor(FALSE);
        g_plat.pointer_hidden = 1;
    }
}

void plat_show_pointer(void) {
    if (g_plat.pointer_hidden) {
        ShowCursor(TRUE);
        g_plat.pointer_hidden = 0;
    }
}

static uint32_t override_button_mask_for_joy(int32_t button) {
    switch (button) {
    case 1: return PLAT_BTN_WEAPON;
    case 2: return PLAT_BTN_RESPAWN;
    case 3: return PLAT_BTN_CAMERA;
    case 4: return PLAT_BTN_PAUSE;
    default:
        if (button >= 5 && button <= 32) return (1u << (button - 1));
        return 0u;
    }
}

int32_t bb_plat_joy_type(int32_t port) {
    if (port < 0 || port >= TR_XINPUT_MAX_PORTS) return 0;
    if (port < PLAT_MAX_PLAYERS && g_plat.ov[port].enabled) {
        return g_override_joy_enabled ? 1 : 0;
    }
    return g_plat.pads[port].connected ? 1 : 0;
}

int32_t bb_plat_joy_down(int32_t button, int32_t port) {
    if (port < 0 || port >= TR_XINPUT_MAX_PORTS || button < 1 || button > TR_JOY_BUTTONS) return 0;
    if (port < PLAT_MAX_PLAYERS && g_plat.ov[port].enabled) {
        if (!g_override_joy_enabled) return 0;
        uint32_t mask = override_button_mask_for_joy(button);
        return (g_plat.ov[port].buttons & mask) ? 1 : 0;
    }
    return g_plat.pads[port].btn_down[button] ? 1 : 0;
}

int32_t bb_plat_joy_hit(int32_t button, int32_t port) {
    int32_t c;
    if (port < 0 || port >= TR_XINPUT_MAX_PORTS || button < 1 || button > TR_JOY_BUTTONS) return 0;
    if (port < PLAT_MAX_PLAYERS && g_plat.ov[port].enabled) {
        if (!g_override_joy_enabled) return 0;
        uint32_t mask = override_button_mask_for_joy(button);
        int cur  = (g_plat.ov[port].buttons & mask) ? 1 : 0;
        int prev = (g_plat.ov[port].prev_buttons & mask) ? 1 : 0;
        return (cur && !prev) ? 1 : 0;
    }
    c = g_plat.pads[port].btn_hit[button];
    g_plat.pads[port].btn_hit[button] = 0;
    return c;
}

int32_t bb_plat_joy_x_dir(int32_t port) {
    if (port < 0 || port >= TR_XINPUT_MAX_PORTS) return 0;
    if (port < PLAT_MAX_PLAYERS && g_plat.ov[port].enabled) {
        if (!g_override_joy_enabled) return 0;
        const PlayerOverrideState *ov = &g_plat.ov[port];
        if (ov->steer < -32 || (ov->buttons & PLAT_BTN_LEFT))  return -1;
        if (ov->steer >  32 || (ov->buttons & PLAT_BTN_RIGHT)) return  1;
        return 0;
    }
    return g_plat.pads[port].x_dir;
}

int32_t bb_plat_joy_y_dir(int32_t port) {
    if (port < 0 || port >= TR_XINPUT_MAX_PORTS) return 0;
    if (port < PLAT_MAX_PLAYERS && g_plat.ov[port].enabled) {
        if (!g_override_joy_enabled) return 0;
        const PlayerOverrideState *ov = &g_plat.ov[port];
        /* Blitz3D JoyYDir: -1 = up/accelerate, +1 = down/brake */
        if (ov->throttle >  32 || (ov->buttons & PLAT_BTN_ACCEL)) return -1;
        if (ov->throttle < -32 || (ov->buttons & PLAT_BTN_BRAKE)) return  1;
        return 0;
    }
    return g_plat.pads[port].y_dir;
}

void bb_plat_flush_joy(void) {
    int i;
    for (i = 0; i < TR_XINPUT_MAX_PORTS; i++) {
        memset(g_plat.pads[i].btn_hit, 0, sizeof(g_plat.pads[i].btn_hit));
    }
}

float plat_joy_x(int32_t port) {
    if (port < 0 || port >= TR_XINPUT_MAX_PORTS) return 0.0f;
    if (port < PLAT_MAX_PLAYERS && g_plat.ov[port].enabled) {
        return (float)g_plat.ov[port].steer / 127.0f;
    }
    return g_plat.pads[port].x;
}

float plat_joy_y(int32_t port) {
    if (port < 0 || port >= TR_XINPUT_MAX_PORTS) return 0.0f;
    if (port < PLAT_MAX_PLAYERS && g_plat.ov[port].enabled) {
        return -(float)g_plat.ov[port].throttle / 127.0f;
    }
    return g_plat.pads[port].y;
}

float plat_joy_z(int32_t port) {
    if (port < 0 || port >= TR_XINPUT_MAX_PORTS) return 0.0f;
    return g_plat.pads[port].z;
}

int32_t plat_joy_z_dir(int32_t port) {
    if (port < 0 || port >= TR_XINPUT_MAX_PORTS) return 0;
    return g_plat.pads[port].z_dir;
}

int32_t plat_wait_key(void) {
    bb_plat_flush_keys();
    while (!g_plat.should_quit) {
        int32_t k;
        plat_pump_events();
        k = bb_plat_get_key();
        if (k != 0) return k;
        Sleep(1);
    }
    return 0;
}

int32_t plat_wait_mouse(void) {
    bb_plat_flush_mouse();
    while (!g_plat.should_quit) {
        int b;
        plat_pump_events();
        for (b = 1; b <= 3; b++) {
            if (bb_plat_mouse_hit(b)) return b;
        }
        Sleep(1);
    }
    return 0;
}

/* -------------------------------------------------------------------------- */
/* System Utilities & Dialogs                                                 */
/* -------------------------------------------------------------------------- */

void bb_plat_app_title(const char *title, const char *close_prompt) {
    if (title) {
        strncpy_s(g_plat.title, sizeof(g_plat.title), title, _TRUNCATE);
        if (g_plat.hwnd) {
            SetWindowTextA(g_plat.hwnd, g_plat.title);
        }
    }
    if (close_prompt) {
        strncpy_s(g_plat.close_prompt, sizeof(g_plat.close_prompt), close_prompt, _TRUNCATE);
    } else {
        g_plat.close_prompt[0] = '\0';
    }
}

void plat_delay(int32_t ms) {
    if (ms > 0) {
        Sleep((DWORD)ms);
    }
}

void plat_runtime_error(const char *msg) {
    const char *text = msg ? msg : "Runtime error";
    fprintf(stderr, "[RuntimeError] %s\n", text);
    if (!g_plat.headless_dialogs) {
        MessageBoxA(g_plat.hwnd, text,
                    g_plat.title[0] ? g_plat.title : "Runtime Error",
                    MB_OK | MB_ICONERROR);
    }
    g_plat.should_quit = 1;
}

void plat_notify(const char *msg) {
    const char *text = msg ? msg : "";
    if (g_plat.headless_dialogs) {
        fprintf(stdout, "[Notify] %s\n", text);
        return;
    }
    MessageBoxA(g_plat.hwnd, text,
                g_plat.title[0] ? g_plat.title : "Tricycle Racers",
                MB_OK | MB_ICONINFORMATION);
}

int32_t plat_confirm(const char *msg) {
    const char *text = msg ? msg : "";
    if (g_plat.headless_dialogs) {
        return 1;
    }
    return (MessageBoxA(g_plat.hwnd, text,
                        g_plat.title[0] ? g_plat.title : "Tricycle Racers",
                        MB_OKCANCEL | MB_ICONQUESTION) == IDOK) ? 1 : 0;
}

int32_t plat_system_property(const char *prop, char *out_buf, size_t cap) {
    if (!out_buf || cap == 0) return 0;
    out_buf[0] = '\0';
    if (!prop) return 0;

    if (_stricmp(prop, "appdir") == 0) {
        DWORD n = GetModuleFileNameA(NULL, out_buf, (DWORD)cap);
        if (n > 0 && n < cap) {
            char *slash = strrchr(out_buf, '\\');
            if (slash) slash[1] = '\0';
            return (int32_t)strlen(out_buf);
        }
        return 0;
    }
    if (_stricmp(prop, "windowsdir") == 0) {
        return (int32_t)GetWindowsDirectoryA(out_buf, (UINT)cap);
    }
    if (_stricmp(prop, "systemdir") == 0) {
        return (int32_t)GetSystemDirectoryA(out_buf, (UINT)cap);
    }
    if (_stricmp(prop, "tempdir") == 0) {
        return (int32_t)GetTempPathA((DWORD)cap, out_buf);
    }
    if (_stricmp(prop, "apphwnd") == 0) {
        return snprintf(out_buf, cap, "%llu", (unsigned long long)(uintptr_t)g_plat.hwnd);
    }
    if (_stricmp(prop, "cpu") == 0) {
        SYSTEM_INFO si;
        GetSystemInfo(&si);
        return snprintf(out_buf, cap, "%s",
                        (si.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_AMD64) ? "x64" : "x86");
    }
    return 0;
}

int32_t plat_command_line(char *out_buf, size_t cap) {
    const char *cmd = GetCommandLineA();
    if (!out_buf || cap == 0) return 0;
    if (!cmd) {
        out_buf[0] = '\0';
        return 0;
    }
    strncpy_s(out_buf, cap, cmd, _TRUNCATE);
    return (int32_t)strlen(out_buf);
}

int32_t plat_current_dir(char *out_buf, size_t cap) {
    if (!out_buf || cap == 0) return 0;
    DWORD n = GetCurrentDirectoryA((DWORD)cap, out_buf);
    if (n > 0 && n + 1 < cap && out_buf[n - 1] != '\\') {
        out_buf[n] = '\\';
        out_buf[n + 1] = '\0';
        n++;
    }
    return (int32_t)n;
}

int plat_change_dir(const char *dir) {
    if (!dir || dir[0] == '\0') return 0;
    return SetCurrentDirectoryA(dir) ? 1 : 0;
}
