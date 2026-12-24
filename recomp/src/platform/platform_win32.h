/*
 * platform_win32.h - Modern Win10/11 Platform, Input (DIK Keyboard + Mouse +
 *                    Dynamic XInput), Clock, and Rollback Override Layer
 *                    for TricycleRacersRecomp.
 *
 * Implements all bb_plat_* functions declared in recomp/src/runtime/bb_subsystems.h
 * plus window lifecycle, DIK<->VK mapping, XInput polling, rollback input override,
 * and Blitz3D system utilities. Zero external deps beyond user32/gdi32/kernel32.
 */

#ifndef TR_PLATFORM_WIN32_H
#define TR_PLATFORM_WIN32_H

#include <stdint.h>
#include <stddef.h>
#include "../runtime/bb_subsystems.h"

#ifdef __cplusplus
extern "C" {
#endif

/* -------------------------------------------------------------------------- */
/* DirectInput (DIK_*) scancodes (subset matching Blitz3D & Gfx\options)      */
/* -------------------------------------------------------------------------- */

#define TR_DIK_ESCAPE          0x01  /* 1   */
#define TR_DIK_1               0x02  /* 2   */
#define TR_DIK_2               0x03  /* 3   */
#define TR_DIK_3               0x04  /* 4   */
#define TR_DIK_4               0x05  /* 5   */
#define TR_DIK_5               0x06  /* 6   */
#define TR_DIK_6               0x07  /* 7   */
#define TR_DIK_7               0x08  /* 8   */
#define TR_DIK_8               0x09  /* 9   */
#define TR_DIK_9               0x0A  /* 10  */
#define TR_DIK_0               0x0B  /* 11  */
#define TR_DIK_MINUS           0x0C  /* 12  */
#define TR_DIK_EQUALS          0x0D  /* 13  */
#define TR_DIK_BACK            0x0E  /* 14  */
#define TR_DIK_TAB             0x0F  /* 15  */
#define TR_DIK_Q               0x10  /* 16  */
#define TR_DIK_W               0x11  /* 17  */
#define TR_DIK_E               0x12  /* 18  */
#define TR_DIK_R               0x13  /* 19  */
#define TR_DIK_T               0x14  /* 20  */
#define TR_DIK_Y               0x15  /* 21  */
#define TR_DIK_U               0x16  /* 22  */
#define TR_DIK_I               0x17  /* 23  */
#define TR_DIK_O               0x18  /* 24  */
#define TR_DIK_P               0x19  /* 25  */
#define TR_DIK_LBRACKET        0x1A  /* 26  */
#define TR_DIK_RBRACKET        0x1B  /* 27  */
#define TR_DIK_RETURN          0x1C  /* 28  */
#define TR_DIK_LCONTROL        0x1D  /* 29  */
#define TR_DIK_A               0x1E  /* 30  */
#define TR_DIK_S               0x1F  /* 31  */
#define TR_DIK_D               0x20  /* 32  */
#define TR_DIK_F               0x21  /* 33  */
#define TR_DIK_G               0x22  /* 34  */
#define TR_DIK_H               0x23  /* 35  */
#define TR_DIK_J               0x24  /* 36  */
#define TR_DIK_K               0x25  /* 37  */
#define TR_DIK_L               0x26  /* 38  */
#define TR_DIK_SEMICOLON       0x27  /* 39  */
#define TR_DIK_APOSTROPHE      0x28  /* 40  */
#define TR_DIK_GRAVE           0x29  /* 41  */
#define TR_DIK_LSHIFT          0x2A  /* 42  */
#define TR_DIK_BACKSLASH       0x2B  /* 43  */
#define TR_DIK_Z               0x2C  /* 44  */
#define TR_DIK_X               0x2D  /* 45  */
#define TR_DIK_C               0x2E  /* 46  */
#define TR_DIK_V               0x2F  /* 47  */
#define TR_DIK_B               0x30  /* 48  */
#define TR_DIK_N               0x31  /* 49  */
#define TR_DIK_M               0x32  /* 50  */
#define TR_DIK_COMMA           0x33  /* 51  */
#define TR_DIK_PERIOD          0x34  /* 52  */
#define TR_DIK_SLASH           0x35  /* 53  */
#define TR_DIK_RSHIFT          0x36  /* 54  */
#define TR_DIK_MULTIPLY        0x37  /* 55  */
#define TR_DIK_LMENU           0x38  /* 56  */
#define TR_DIK_SPACE           0x39  /* 57  */
#define TR_DIK_CAPITAL         0x3A  /* 58  */
#define TR_DIK_F1              0x3B  /* 59  */
#define TR_DIK_F2              0x3C  /* 60  */
#define TR_DIK_F3              0x3D  /* 61  */
#define TR_DIK_F4              0x3E  /* 62  */
#define TR_DIK_F5              0x3F  /* 63  */
#define TR_DIK_F6              0x40  /* 64  */
#define TR_DIK_F7              0x41  /* 65  */
#define TR_DIK_F8              0x42  /* 66  */
#define TR_DIK_F9              0x43  /* 67  */
#define TR_DIK_F10             0x44  /* 68  */
#define TR_DIK_NUMLOCK         0x45  /* 69  */
#define TR_DIK_SCROLL          0x46  /* 70  */
#define TR_DIK_NUMPAD7         0x47  /* 71  */
#define TR_DIK_NUMPAD8         0x48  /* 72  */
#define TR_DIK_NUMPAD9         0x49  /* 73  */
#define TR_DIK_SUBTRACT        0x4A  /* 74  */
#define TR_DIK_NUMPAD4         0x4B  /* 75  */
#define TR_DIK_NUMPAD5         0x4C  /* 76  */
#define TR_DIK_NUMPAD6         0x4D  /* 77  */
#define TR_DIK_ADD             0x4E  /* 78  */
#define TR_DIK_NUMPAD1         0x4F  /* 79  */
#define TR_DIK_NUMPAD2         0x50  /* 80  */
#define TR_DIK_NUMPAD3         0x51  /* 81  */
#define TR_DIK_NUMPAD0         0x52  /* 82  */
#define TR_DIK_DECIMAL         0x53  /* 83  */
#define TR_DIK_OEM_102         0x56  /* 86  */
#define TR_DIK_F11             0x57  /* 87  */
#define TR_DIK_F12             0x58  /* 88  */
#define TR_DIK_NUMPADENTER     0x9C  /* 156 */
#define TR_DIK_RCONTROL        0x9D  /* 157 */
#define TR_DIK_DIVIDE          0xB5  /* 181 */
#define TR_DIK_SYSRQ           0xB7  /* 183 */
#define TR_DIK_RMENU           0xB8  /* 184 */
#define TR_DIK_PAUSE           0xC5  /* 197 */
#define TR_DIK_HOME            0xC7  /* 199 */
#define TR_DIK_UP              0xC8  /* 200 */
#define TR_DIK_PRIOR           0xC9  /* 201 */
#define TR_DIK_LEFT            0xCB  /* 203 */
#define TR_DIK_RIGHT           0xCD  /* 205 */
#define TR_DIK_END             0xCF  /* 207 */
#define TR_DIK_DOWN            0xD0  /* 208 */
#define TR_DIK_NEXT            0xD1  /* 209 */
#define TR_DIK_INSERT          0xD2  /* 210 */
#define TR_DIK_DELETE          0xD3  /* 211 */
#define TR_DIK_LWIN            0xDB  /* 219 */
#define TR_DIK_RWIN            0xDC  /* 220 */
#define TR_DIK_APPS            0xDD  /* 221 */

/* Rollback button bitmask (matches rollback.h RB_BTN_*) */
#define PLAT_BTN_ACCEL         (1u << 0)
#define PLAT_BTN_BRAKE         (1u << 1)
#define PLAT_BTN_LEFT          (1u << 2)
#define PLAT_BTN_RIGHT         (1u << 3)
#define PLAT_BTN_WEAPON        (1u << 4)
#define PLAT_BTN_RESPAWN       (1u << 5)
#define PLAT_BTN_CAMERA        (1u << 6)
#define PLAT_BTN_PAUSE         (1u << 7)

#define PLAT_MAX_PLAYERS       2
#define PLAT_PLAYER_KEY_COUNT  5 /* [0]=up/accel, [1]=right, [2]=down/brake, [3]=left, [4]=fire */

/* Resize callback invoked when client area changes (width, height in physical px). */
typedef void (*plat_resize_cb)(int32_t width, int32_t height, void *user);

/* -------------------------------------------------------------------------- */
/* Lifecycle & Window Management                                              */
/* -------------------------------------------------------------------------- */

int      plat_init(void);
void     plat_shutdown(void);

/* Enable Per-Monitor V2 DPI awareness (called automatically by plat_init). */
void     plat_enable_dpi_awareness(void);

/* Create/recreate the main Win32 window.
 * mode: 0/2 = windowed, 1 = borderless fullscreen.
 * Returns 1 on success, 0 on failure. */
int      plat_create_window(int32_t width, int32_t height, int32_t mode, const char *title);
void     plat_destroy_window(void);

/* Configure the game's logical graphics resolution (e.g. 800x600 or 640x480).
 * Mouse coordinates from Win32 client area are scaled cleanly into [0..w-1, 0..h-1]
 * whenever the user resizes the window or DPI scaling differs. */
void     plat_set_logical_size(int32_t width, int32_t height);
int32_t  plat_get_logical_width(void);
int32_t  plat_get_logical_height(void);
void     plat_client_to_logical(int32_t cx, int32_t cy, int32_t *out_lx, int32_t *out_ly);
void     plat_logical_to_client(int32_t lx, int32_t ly, int32_t *out_cx, int32_t *out_cy);

/* Resize and optionally center the existing windowed client area (DPI-aware). */
int      plat_set_window_client_size(int32_t width, int32_t height, int center);

/* Returns HWND cast as void* so header avoids pulling in <windows.h>. */
void    *plat_get_hwnd(void);
int32_t  plat_get_width(void);
int32_t  plat_get_height(void);
int      plat_is_fullscreen(void);
int      plat_is_minimized(void);
int      plat_has_focus(void);
int      plat_should_quit(void);
void     plat_request_quit(void);
void     plat_set_resize_callback(plat_resize_cb cb, void *user);

/* Pump all pending Win32 messages and refresh XInput gamepad state.
 * Returns 0 if quit was requested, 1 otherwise. */
int      plat_pump_events(void);
/* Throttled pump safe to call from tight MilliSecs() busy-wait loops (no-op
 * during rollback overrides or re-entrant message dispatch). */
void     plat_pump_if_due(void);

/* Suppress modal MessageBox dialogs in headless/automated test runs. */
void     plat_set_headless_dialogs(int suppress);

/* Opt-in QOL: alias Arrow keys to Numpad 8/6/2/4 DIKs for TKL/laptop keyboards. */
void     plat_set_arrows_as_numpad(int enabled);

/* -------------------------------------------------------------------------- */
/* DirectInput (DIK) <-> Win32 VK / Scancode Mapping                          */
/* -------------------------------------------------------------------------- */

uint32_t    plat_dik_to_vk(uint32_t dik);
uint32_t    plat_vk_to_dik(uint32_t vk, int is_extended);
uint32_t    plat_scancode_to_dik(uint32_t hw_scancode, int is_extended);
uint32_t    plat_dik_to_scancode(uint32_t dik, int *out_is_extended);
const char *plat_dik_name(uint32_t dik);

/* -------------------------------------------------------------------------- */
/* Deterministic Rollback Input Override Hook                                 */
/* -------------------------------------------------------------------------- */

/* Configure which DIK scancodes player 0/1 map to:
 * keys = { up/accel, right, down/brake, left, fire }. */
void     plat_set_player_keys(int player, const int32_t keys[PLAT_PLAYER_KEY_COUNT]);

/* When enabled != 0 for a player, bb_plat_keydown / bb_plat_joy_* return ONLY
 * the deterministic state from (buttons_mask, steer, throttle), never live OS input. */
void     plat_set_input_override(int player, int enabled, uint32_t buttons_mask,
                                 int8_t steer, int8_t throttle);
void     plat_set_override_joy_enabled(int enabled);
void     plat_clear_input_overrides(void);
int      plat_is_input_override_active(void);

/* -------------------------------------------------------------------------- */
/* Synthetic Input Injection (for unit tests & automation)                    */
/* -------------------------------------------------------------------------- */

void     plat_inject_key_event(uint32_t dik, int is_down);
void     plat_inject_char(int32_t ch);
void     plat_inject_mouse_move(int32_t x, int32_t y);
void     plat_inject_mouse_button(int32_t button, int is_down);
void     plat_inject_mouse_wheel(int32_t delta);

/* -------------------------------------------------------------------------- */
/* Extended Input APIs (beyond bb_subsystems.h)                               */
/* -------------------------------------------------------------------------- */

void     plat_poll_gamepads(void);
int      plat_is_xinput_loaded(void);
float    plat_joy_x(int32_t port);
float    plat_joy_y(int32_t port);
float    plat_joy_z(int32_t port);
int32_t  plat_joy_z_dir(int32_t port);
void     plat_show_pointer(void);
int32_t  plat_wait_key(void);
int32_t  plat_wait_mouse(void);

/* -------------------------------------------------------------------------- */
/* System Utilities & Dialogs (Blitz3D API)                                   */
/* -------------------------------------------------------------------------- */

void     plat_delay(int32_t ms);
void     plat_runtime_error(const char *msg);
void     plat_notify(const char *msg);
int32_t  plat_confirm(const char *msg);
int32_t  plat_system_property(const char *prop, char *out_buf, size_t cap);
int32_t  plat_command_line(char *out_buf, size_t cap);
int32_t  plat_current_dir(char *out_buf, size_t cap);
int      plat_change_dir(const char *dir);

#ifdef __cplusplus
}
#endif

#endif /* TR_PLATFORM_WIN32_H */
