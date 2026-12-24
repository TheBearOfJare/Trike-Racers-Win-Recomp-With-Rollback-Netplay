/*
 * lobby_menu.c - 8-player Host / Lobby Browser / Lobby Room UI.
 */

#include "lobby_menu.h"

#include "gfx/gfx_d3d11.h"
#include "platform/platform_win32.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
    SCR_BROWSER = 0,
    SCR_HOST_SETUP = 1,
    SCR_ROOM = 2
};

enum {
    DIK_ESC = 1,
    DIK_BACKSPACE = 14,
    DIK_ENTER = 28,
    DIK_SPACE = 57,
    DIK_LEFT = 203,
    DIK_RIGHT = 205,
    DIK_UP = 200,
    DIK_DOWN = 208
};

/* -------------------------------------------------------------------------- */
/* Method A Discovery Directory config & stubs (NO UDP relay fallback)        */
/* -------------------------------------------------------------------------- */

static void trim_crlf(char *s) {
    size_t n = strlen(s);
    while (n > 0 && (s[n - 1] == '\r' || s[n - 1] == '\n' || s[n - 1] == ' ' || s[n - 1] == '\t')) {
        s[--n] = '\0';
    }
}

void lobby_load_config(const char *save_dir, const char *url_override, LobbyDiscoveryConfig *out) {
    char path[512];
    FILE *f;
    if (!out) return;
    memset(out, 0, sizeof(*out));
    out->heartbeat_ms = 15000u;
    out->no_relay = 1;

    if (save_dir && save_dir[0]) {
        sprintf_s(path, sizeof(path), "%s\\lobby.ini", save_dir);
    } else {
        strcpy_s(path, sizeof(path), "recomp_save\\lobby.ini");
    }

    if (fopen_s(&f, path, "r") == 0 && f) {
        char line[384];
        while (fgets(line, (int)sizeof(line), f)) {
            trim_crlf(line);
            if (strncmp(line, "discovery_url=", 14) == 0) {
                strncpy_s(out->base_url, sizeof(out->base_url), line + 14, _TRUNCATE);
            } else if (strncmp(line, "heartbeat_ms=", 13) == 0) {
                int v = atoi(line + 13);
                if (v >= 2000 && v <= 120000) out->heartbeat_ms = (uint32_t)v;
            }
        }
        fclose(f);
    }

    if (url_override && url_override[0]) {
        strncpy_s(out->base_url, sizeof(out->base_url), url_override, _TRUNCATE);
    }
}

int lobby_dir_register(const LobbyDiscoveryConfig *cfg, const NetLobbyBeacon *beacon,
                       char *out_id, size_t id_cap) {
    (void)beacon;
    if (out_id && id_cap > 0) out_id[0] = '\0';
    if (!cfg || !cfg->base_url[0]) return 0; /* LAN-only */
    /* TODO(winhttp): POST <base_url>/lobbies (direct UDP only, no relay) */
    return 0;
}

int lobby_dir_heartbeat(const LobbyDiscoveryConfig *cfg, const char *lobby_id,
                        const NetLobbyBeacon *beacon) {
    (void)lobby_id; (void)beacon;
    if (!cfg || !cfg->base_url[0]) return 0;
    /* TODO(winhttp): POST <base_url>/lobbies/<id>/heartbeat */
    return 0;
}

int lobby_dir_list(const LobbyDiscoveryConfig *cfg, NetLobbyList *out_list, uint32_t now_ms) {
    (void)out_list; (void)now_ms;
    if (!cfg || !cfg->base_url[0]) return 0;
    /* TODO(winhttp): GET <base_url>/lobbies */
    return 0;
}

int lobby_dir_unregister(const LobbyDiscoveryConfig *cfg, const char *lobby_id) {
    (void)lobby_id;
    if (!cfg || !cfg->base_url[0]) return 0;
    /* TODO(winhttp): DELETE <base_url>/lobbies/<id> */
    return 0;
}

/* -------------------------------------------------------------------------- */
/* Cached base-game visual assets (loaded once, never freed per frame)        */
/* -------------------------------------------------------------------------- */

typedef struct LobbyAssets {
    int loaded;
    int bg_img;      /* Gfx\Winnerground.png (512x512 tiled) */
    int logo_img;    /* Gfx\GameName.png (512x128 -> 320x80) */
    int font_img;    /* Gfx\Font.png (512x512 -> 256x256, 16x16 glyphs) */
    int font_sm_img; /* Gfx\Font.png (512x512 -> 192x192, 12x12 glyphs) */
    int logo_w, logo_h;
    int font_cell;
    int font_sm_cell;
} LobbyAssets;

static LobbyAssets g_lobby_assets;

static void lobby_ensure_assets(void) {
    if (g_lobby_assets.loaded) return;
    g_lobby_assets.loaded = 1;

    g_lobby_assets.bg_img = bb_gfx_load_image("Gfx\\Winnerground.png");
    if (g_lobby_assets.bg_img <= 0) {
        g_lobby_assets.bg_img = bb_gfx_load_image("Gfx\\Tex0.jpg");
    }

    g_lobby_assets.logo_img = bb_gfx_load_image("Gfx\\GameName.png");
    if (g_lobby_assets.logo_img > 0) {
        g_lobby_assets.logo_w = 320;
        g_lobby_assets.logo_h = 80;
        gfx_resize_image(g_lobby_assets.logo_img, 320.0f, 80.0f);
    }

    g_lobby_assets.font_img = bb_gfx_load_image("Gfx\\Font.png");
    if (g_lobby_assets.font_img > 0) {
        g_lobby_assets.font_cell = 24;
        gfx_resize_image(g_lobby_assets.font_img, 384.0f, 384.0f);
    }

    g_lobby_assets.font_sm_img = bb_gfx_load_image("Gfx\\Font.png");
    if (g_lobby_assets.font_sm_img > 0) {
        g_lobby_assets.font_sm_cell = 16;
        gfx_resize_image(g_lobby_assets.font_sm_img, 256.0f, 256.0f);
    }
}

/* Draw string using cached Gfx\Font.png (16x16 grid, ASCII 0..255). Falls back to gfx_text. */
static void draw_font_text_ex(int font_img, int cell, int advance,
                              int x, int y, const char *text, int cx, int cy) {
    int len;
    int total_w;
    int dx, dy;
    int i;
    if (!text || !text[0]) return;
    if (font_img <= 0 || cell <= 0) {
        gfx_text(x, y, text, cx, cy);
        return;
    }
    len = (int)strlen(text);
    total_w = (len > 0) ? ((len - 1) * advance + cell) : 0;
    dx = cx ? (x - total_w / 2) : x;
    dy = cy ? (y - cell / 2) : y;
    for (i = 0; i < len; ++i) {
        unsigned char ch = (unsigned char)text[i];
        int gx = (ch & 15) * cell;
        int gy = (ch >> 4) * cell;
        gfx_draw_image_rect(font_img, dx + i * advance, dy, gx, gy, cell, cell, 0);
    }
}

static void draw_title_text(int x, int y, const char *text, int cx, int cy) {
    draw_font_text_ex(g_lobby_assets.font_img, g_lobby_assets.font_cell, 15, x, y, text, cx, cy);
}

static void draw_ui_text(int x, int y, const char *text, int cx, int cy) {
    draw_font_text_ex(g_lobby_assets.font_sm_img, g_lobby_assets.font_sm_cell, 10, x, y, text, cx, cy);
}

/* -------------------------------------------------------------------------- */
/* Minimal Immediate-Mode 2D UI Helpers                                       */
/* -------------------------------------------------------------------------- */

static int pt_in(int mx, int my, int x, int y, int w, int h) {
    return (mx >= x && mx < x + w && my >= y && my < y + h);
}

static int draw_button(int x, int y, int w, int h, const char *label,
                       int mx, int my, int clicked, int enabled) {
    int hover = enabled && pt_in(mx, my, x, y, w, h);
    /* Warm racing wood/amber button style matching base-game palette */
    if (!enabled) {
        bb_gfx_color(48, 42, 36);
    } else if (hover) {
        bb_gfx_color(196, 126, 36);
    } else {
        bb_gfx_color(138, 78, 28);
    }
    bb_gfx_rect(x, y, w, h, 1);

    /* Top bevel highlight */
    bb_gfx_color(enabled ? (hover ? 248 : 210) : 82,
                 enabled ? (hover ? 212 : 158) : 72,
                 enabled ? (hover ? 120 : 80)  : 62);
    bb_gfx_rect(x, y, w, h, 0);

    bb_gfx_color(enabled ? 255 : 155, enabled ? 244 : 145, enabled ? 210 : 130);
    draw_title_text(x + w / 2, y + h / 2, label, 1, 1);
    return (hover && clicked);
}

static void draw_panel(int x, int y, int w, int h, int r, int g, int b) {
    bb_gfx_color(r, g, b);
    bb_gfx_rect(x, y, w, h, 1);
    bb_gfx_color(202, 152, 68);
    bb_gfx_rect(x, y, w, h, 0);
}

static void send_host_beacon(NetUdp *disc, const NetUdp *game, const char *lobby_name,
                             const char *host_name, int track_index, int max_players) {
    NetLobbyBeacon b;
    if (!disc || !game) return;
    memset(&b, 0, sizeof(b));
    strncpy_s(b.lobby_name, sizeof(b.lobby_name), lobby_name, _TRUNCATE);
    strncpy_s(b.host_name, sizeof(b.host_name), host_name, _TRUNCATE);
    b.game_port    = net_udp_get_local_port(game);
    b.track_index  = (uint8_t)track_index;
    b.player_count = (uint8_t)net_udp_active_peer_count(game);
    b.max_players  = (uint8_t)max_players;
    b.in_race      = (uint8_t)(game->in_race ? 1 : 0);
    b.session_id   = game->session_id ? game->session_id : 0x54524C31u;
    net_udp_send_beacon(disc, &b, NET_DISCOVERY_PORT);
    net_udp_send_beacon_to(disc, &b, "127.0.0.1", NET_DISCOVERY_PORT);
}

/* -------------------------------------------------------------------------- */
/* Modal Lobby Loop                                                           */
/* -------------------------------------------------------------------------- */

int lobby_menu_run(const LobbyMenuOptions *opts, LobbyMenuOutcome *out) {
    LobbyDiscoveryConfig dcfg;
    NetUdp disc;
    NetUdp game;
    NetLobbyList list;
    int disc_open = 0;
    int game_open = 0;
    int screen = SCR_BROWSER;
    int selected = -1;
    int is_ready = 0;
    int use_directory = 0;
    int max_players = (opts && opts->max_players >= 2 && opts->max_players <= 8) ? opts->max_players : 8;
    int track_index = 0;
    int game_port = (opts && opts->game_port > 0) ? (int)opts->game_port : 7000;
    uint16_t joined_host_port = 0;
    char joined_host_ip[64];
    char lobby_name[NET_NAME_LEN];
    char player_name[NET_NAME_LEN];
    char dir_lobby_id[64];
    char status_msg[128];
    int frames = 0;
    int captured = 0;
    uint32_t last_beacon_ms = 0u;
    uint32_t last_hb_ms = 0u;
    int result = LOBBY_MENU_RESULT_BACK;

    if (out) memset(out, 0, sizeof(*out));
    memset(&disc, 0, sizeof(disc));
    memset(&game, 0, sizeof(game));
    memset(&list, 0, sizeof(list));
    dir_lobby_id[0] = '\0';
    joined_host_ip[0] = '\0';
    strcpy_s(lobby_name, sizeof(lobby_name), "Trike LAN");
    strcpy_s(player_name, sizeof(player_name), "Racer");
    strcpy_s(status_msg, sizeof(status_msg), "Game UDP 7000 | LAN discovery UDP 7001");

    lobby_load_config(opts ? opts->save_dir : NULL,
                      opts ? opts->discovery_url : NULL,
                      &dcfg);
    use_directory = dcfg.base_url[0] ? 1 : 0;

    if (net_udp_open_discovery(&disc, NET_DISCOVERY_PORT) == NET_OK) {
        disc_open = 1;
    } else if (net_udp_open_discovery(&disc, 0) == NET_OK) {
        disc_open = 1;
    }

    if (opts && opts->initial_host_name && opts->initial_host_name[0]) {
        strncpy_s(lobby_name, sizeof(lobby_name), opts->initial_host_name, _TRUNCATE);
        if (net_udp_open(&game, (uint16_t)game_port, 1) == NET_OK) {
            game_open = 1;
            net_udp_configure_lobby(&game, lobby_name, player_name, max_players, track_index);
            screen = SCR_ROOM;
            strcpy_s(status_msg, sizeof(status_msg), "Hosting lobby — waiting for racers");
        }
    }

    lobby_ensure_assets();
    plat_show_pointer();
    bb_plat_flush_keys();
    bb_plat_flush_mouse();

    while (!plat_should_quit()) {
        uint32_t now_ms = bb_plat_monotonic_ms();
        int mx = bb_plat_mouse_x();
        int my = bb_plat_mouse_y();
        int clicked = bb_plat_mouse_hit(1);
        int w = bb_gfx_graphics_width();
        int h = bb_gfx_graphics_height();
        int px, py, pw, ph;
        if (w <= 0) w = 800;
        if (h <= 0) h = 600;
        pw = w - 24;
        ph = h - 24;
        if (pw < 320) pw = w;
        if (ph < 240) ph = h;
        px = (w - pw) / 2;
        py = (h - ph) / 2;

        if (disc_open && screen == SCR_BROWSER) {
            net_udp_poll_beacons(&disc, &list, now_ms);
            if (selected >= list.count) selected = list.count - 1;
        }
        if (game_open) {
            int desync = 0;
            net_udp_pump_session(&game, NULL, now_ms, &desync);
            if (game.is_host && disc_open && (uint32_t)(now_ms - last_beacon_ms) >= 1000u) {
                send_host_beacon(&disc, &game, lobby_name, player_name, track_index, max_players);
                last_beacon_ms = now_ms;
            }
            if (game.is_host && use_directory && (uint32_t)(now_ms - last_hb_ms) >= dcfg.heartbeat_ms) {
                NetLobbyBeacon b;
                memset(&b, 0, sizeof(b));
                strncpy_s(b.lobby_name, sizeof(b.lobby_name), lobby_name, _TRUNCATE);
                b.game_port = net_udp_get_local_port(&game);
                b.player_count = (uint8_t)net_udp_active_peer_count(&game);
                b.max_players = (uint8_t)max_players;
                lobby_dir_heartbeat(&dcfg, dir_lobby_id, &b);
                last_hb_ms = now_ms;
            }
            if (!game.is_host && game.state == NET_STATE_CONNECTED) {
                result = LOBBY_MENU_RESULT_START_JOIN;
                break;
            }
        }

        if (bb_plat_key_hit(DIK_ESC)) {
            if (screen == SCR_BROWSER) {
                result = LOBBY_MENU_RESULT_BACK;
                break;
            } else if (screen == SCR_HOST_SETUP) {
                screen = SCR_BROWSER;
            } else if (screen == SCR_ROOM) {
                if (game_open) {
                    net_udp_send_disconnect(&game, 0);
                    net_udp_close(&game);
                    game_open = 0;
                }
                if (dir_lobby_id[0]) {
                    lobby_dir_unregister(&dcfg, dir_lobby_id);
                    dir_lobby_id[0] = '\0';
                }
                screen = SCR_BROWSER;
            }
        }

        /* Background: tiled base-game ground texture with warm framed panel + GameName logo */
        bb_gfx_cls_color(34, 24, 16);
        gfx_cls();
        if (g_lobby_assets.bg_img > 0) {
            gfx_tile_image(g_lobby_assets.bg_img, 0, 0, 0);
        }
        /* Subtle outer shadow border around main panel */
        bb_gfx_color(14, 10, 6);
        bb_gfx_rect(px + 6, py + 6, pw, ph, 1);
        draw_panel(px, py, pw, ph, 32, 24, 16);

        /* Header bar with GameName.png logo */
        bb_gfx_color(56, 38, 22);
        bb_gfx_rect(px + 2, py + 2, pw - 4, 62, 1);
        bb_gfx_color(214, 164, 70);
        bb_gfx_rect(px + 2, py + 64, pw - 4, 2, 1);
        if (g_lobby_assets.logo_img > 0) {
            bb_gfx_draw_image(g_lobby_assets.logo_img, px + 14, py - 8, 0);
            bb_gfx_color(255, 226, 132);
            draw_title_text(px + pw - 138, py + 34,
                            screen == SCR_BROWSER ? "8P LOBBY" :
                            screen == SCR_HOST_SETUP ? "HOST SETUP" :
                            "LOBBY ROOM",
                            0, 1);
        } else {
            bb_gfx_color(255, 232, 150);
            draw_title_text(px + 20, py + 34,
                            screen == SCR_BROWSER ? "TRICYCLE RACERS - 8P LOBBY" :
                            screen == SCR_HOST_SETUP ? "HOST 8-PLAYER LOBBY SETUP" :
                            "LOBBY ROOM (1-8 PLAYERS)",
                            0, 1);
        }

        if (screen == SCR_BROWSER) {
            int row_y = py + 92;
            char dir_line[320];
            bb_gfx_color(246, 208, 118);
            draw_ui_text(px + 22, py + 78, "LAN ROOMS (UDP BROADCAST 7001):", 0, 1);

            draw_panel(px + 20, row_y, pw - 40, 204, 22, 16, 11);
            if (list.count == 0) {
                bb_gfx_color(220, 205, 175);
                draw_ui_text(px + pw / 2, row_y + 102,
                             "No LAN lobbies found yet. Click HOST LOBBY to start one.", 1, 1);
            } else {
                int i;
                for (i = 0; i < list.count && i < 6; ++i) {
                    const NetLobbyBeacon *b = &list.items[i];
                    char line[160];
                    int ry = row_y + 8 + i * 32;
                    if (pt_in(mx, my, px + 28, ry, pw - 56, 28) && clicked) {
                        selected = i;
                    }
                    bb_gfx_color(selected == i ? 142 : 46,
                                 selected == i ? 88  : 34,
                                 selected == i ? 30  : 22);
                    bb_gfx_rect(px + 28, ry, pw - 56, 28, 1);
                    sprintf_s(line, sizeof(line), "%s | %s:%u | T%u | %u/%u%s",
                              b->lobby_name, b->host_ip, (unsigned)b->game_port,
                              (unsigned)b->track_index, (unsigned)b->player_count,
                              (unsigned)b->max_players, b->in_race ? " [RACE]" : "");
                    bb_gfx_color(255, 244, 214);
                    draw_ui_text(px + 40, ry + 14, line, 0, 1);
                }
            }

            /* Method A Discovery Directory status box */
            draw_panel(px + 20, row_y + 218, pw - 40, 74, 26, 20, 14);
            bb_gfx_color(246, 208, 118);
            draw_ui_text(px + 34, row_y + 236, "DISCOVERY DIRECTORY (DIRECT UDP, NO RELAY):", 0, 1);
            if (dcfg.base_url[0]) {
                sprintf_s(dir_line, sizeof(dir_line), "URL: %s (%ums)",
                          dcfg.base_url, (unsigned)dcfg.heartbeat_ms);
                bb_gfx_color(140, 230, 165);
            } else {
                strcpy_s(dir_line, sizeof(dir_line), "LAN-only (set discovery_url in lobby.ini)");
                bb_gfx_color(230, 202, 130);
            }
            draw_ui_text(px + 34, row_y + 264, dir_line, 0, 1);

            /* Buttons */
            if (draw_button(px + 20, py + ph - 68, 160, 42, "HOST LOBBY", mx, my, clicked, 1)) {
                screen = SCR_HOST_SETUP;
                bb_plat_flush_keys();
            }
            if (draw_button(px + 194, py + ph - 68, 126, 42, "JOIN", mx, my, clicked,
                            (selected >= 0 && selected < list.count))) {
                const NetLobbyBeacon *b = &list.items[selected];
                if (net_udp_open(&game, 0, 0) == NET_OK &&
                    net_udp_set_peer(&game, b->host_ip, b->game_port) == NET_OK) {
                    game_open = 1;
                    joined_host_port = b->game_port;
                    strncpy_s(joined_host_ip, sizeof(joined_host_ip), b->host_ip, _TRUNCATE);
                    if (out) strncpy_s(out->join_ip, sizeof(out->join_ip), b->host_ip, _TRUNCATE);
                    net_udp_send_lobby_join(&game, player_name);
                    screen = SCR_ROOM;
                    strcpy_s(status_msg, sizeof(status_msg), "Joining lobby...");
                } else {
                    strcpy_s(status_msg, sizeof(status_msg), "Failed to open UDP socket for join");
                }
            }
            if (draw_button(px + 334, py + ph - 68, 140, 42, "REFRESH", mx, my, clicked, 1)) {
                if (use_directory) lobby_dir_list(&dcfg, &list, now_ms);
                strcpy_s(status_msg, sizeof(status_msg), "Refreshed LAN & directory scan");
            }
            if (draw_button(px + pw - 140, py + ph - 68, 120, 42, "BACK", mx, my, clicked, 1)) {
                result = LOBBY_MENU_RESULT_BACK;
                break;
            }
        } else if (screen == SCR_HOST_SETUP) {
            int ch;
            char buf[128];
            int fx = px + 40;
            int fy = py + 98;

            /* Keyboard editing for lobby name */
            while ((ch = bb_plat_get_key()) > 0) {
                size_t len = strlen(lobby_name);
                if (ch == 8 && len > 0) {
                    lobby_name[len - 1] = '\0';
                } else if (ch >= 32 && ch < 127 && len + 1 < sizeof(lobby_name)) {
                    lobby_name[len] = (char)ch;
                    lobby_name[len + 1] = '\0';
                }
            }

            bb_gfx_color(246, 208, 118);
            draw_ui_text(fx, fy + 16, "Lobby Name:", 0, 1);
            draw_panel(fx + 170, fy, 360, 32, 18, 13, 9);
            bb_gfx_color(255, 245, 220);
            draw_ui_text(fx + 182, fy + 16, lobby_name, 0, 1);

            fy += 54;
            bb_gfx_color(246, 208, 118);
            draw_ui_text(fx, fy + 16, "Max Players:", 0, 1);
            sprintf_s(buf, sizeof(buf), "%d", max_players);
            if (draw_button(fx + 170, fy, 42, 32, "-", mx, my, clicked, max_players > 2)) max_players--;
            bb_gfx_color(255, 245, 220);
            draw_title_text(fx + 245, fy + 16, buf, 1, 1);
            if (draw_button(fx + 278, fy, 42, 32, "+", mx, my, clicked, max_players < 8)) max_players++;

            fy += 54;
            bb_gfx_color(246, 208, 118);
            draw_ui_text(fx, fy + 16, "Track (0..10):", 0, 1);
            sprintf_s(buf, sizeof(buf), "Track %d", track_index);
            if (draw_button(fx + 170, fy, 42, 32, "-", mx, my, clicked, track_index > 0)) track_index--;
            bb_gfx_color(255, 245, 220);
            draw_ui_text(fx + 265, fy + 16, buf, 1, 1);
            if (draw_button(fx + 318, fy, 42, 32, "+", mx, my, clicked, track_index < 10)) track_index++;

            fy += 54;
            bb_gfx_color(246, 208, 118);
            draw_ui_text(fx, fy + 16, "Visibility:", 0, 1);
            if (draw_button(fx + 170, fy, 240, 32,
                            use_directory ? "LAN + DIR" : "LAN ONLY",
                            mx, my, clicked, dcfg.base_url[0] != '\0')) {
                use_directory = !use_directory;
            }

            fy += 54;
            bb_gfx_color(230, 205, 160);
            sprintf_s(buf, sizeof(buf), "UDP Port: %d (Direct UDP / No Relay)", game_port);
            draw_ui_text(fx, fy + 16, buf, 0, 1);

            if (draw_button(px + 40, py + ph - 68, 170, 42, "CREATE", mx, my, clicked, 1)) {
                if (net_udp_open(&game, (uint16_t)game_port, 1) == NET_OK) {
                    NetLobbyBeacon b;
                    game_open = 1;
                    net_udp_configure_lobby(&game, lobby_name, player_name, max_players, track_index);
                    if (disc_open) {
                        send_host_beacon(&disc, &game, lobby_name, player_name, track_index, max_players);
                        last_beacon_ms = now_ms;
                    }
                    if (use_directory) {
                        memset(&b, 0, sizeof(b));
                        strncpy_s(b.lobby_name, sizeof(b.lobby_name), lobby_name, _TRUNCATE);
                        b.game_port = net_udp_get_local_port(&game);
                        b.max_players = (uint8_t)max_players;
                        b.player_count = 1u;
                        lobby_dir_register(&dcfg, &b, dir_lobby_id, sizeof(dir_lobby_id));
                        last_hb_ms = now_ms;
                    }
                    screen = SCR_ROOM;
                    strcpy_s(status_msg, sizeof(status_msg), "Lobby created - waiting for players");
                } else {
                    strcpy_s(status_msg, sizeof(status_msg), "Failed to bind host UDP port");
                }
            }
            if (draw_button(px + pw - 160, py + ph - 68, 120, 42, "CANCEL", mx, my, clicked, 1)) {
                screen = SCR_BROWSER;
            }
        } else { /* SCR_ROOM */
            int i;
            char hdr[128];
            sprintf_s(hdr, sizeof(hdr), "Room: %s | T%d | Port %u | %d/%d Players",
                      game.lobby_name, game.track_index, (unsigned)net_udp_get_local_port(&game),
                      net_udp_active_peer_count(&game), game.max_players);
            bb_gfx_color(246, 208, 118);
            draw_ui_text(px + 22, py + 82, hdr, 0, 1);

            for (i = 0; i < (int)NET_MAX_PLAYERS; ++i) {
                int sy = py + 102 + i * 37;
                char sline[128];
                const NetPeerSlot *ps = &game.peers[i];
                draw_panel(px + 24, sy, pw - 48, 31,
                           ps->active ? 68 : 26,
                           ps->active ? 48 : 20,
                           ps->active ? 26 : 14);
                if (ps->active) {
                    const char *role = (i == 0) ? "HOST" : "PEER";
                    const char *rdy  = ps->ready ? "READY" : "WAIT";
                    sprintf_s(sline, sizeof(sline), "Slot %d | %s | %s | %s",
                              i + 1, ps->name[0] ? ps->name : "Player", role, rdy);
                    bb_gfx_color(ps->ready ? 155 : 255, ps->ready ? 245 : 230, ps->ready ? 140 : 150);
                } else {
                    sprintf_s(sline, sizeof(sline), "Slot %d | OPEN", i + 1);
                    bb_gfx_color(145, 132, 112);
                }
                draw_ui_text(px + 38, sy + 15, sline, 0, 1);
            }

            if (draw_button(px + 24, py + ph - 68, 145, 42,
                            is_ready ? "UNREADY" : "READY", mx, my, clicked, 1)) {
                is_ready = !is_ready;
                net_udp_send_lobby_ready(&game, is_ready);
            }
            if (game.is_host) {
                if (draw_button(px + 184, py + ph - 68, 185, 42, "START RACE", mx, my, clicked,
                                net_udp_active_peer_count(&game) >= 1)) {
                    uint32_t seed = now_ms ? now_ms : 0x1234u;
                    net_udp_send_match_start(&game, seed, track_index,
                                             RB_DEFAULT_ROLLBACK, RB_DEFAULT_INPUT_DELAY);
                    result = LOBBY_MENU_RESULT_START_HOST;
                    break;
                }
            }
            if (draw_button(px + pw - 144, py + ph - 68, 120, 42, "LEAVE", mx, my, clicked, 1)) {
                net_udp_send_disconnect(&game, 0);
                net_udp_close(&game);
                game_open = 0;
                if (dir_lobby_id[0]) {
                    lobby_dir_unregister(&dcfg, dir_lobby_id);
                    dir_lobby_id[0] = '\0';
                }
                screen = SCR_BROWSER;
            }
        }

        /* Status footer */
        bb_gfx_color(220, 198, 152);
        draw_ui_text(px + 22, py + ph - 14, status_msg, 0, 1);

        /* Crisp logical mouse cursor (visible even if AlphaGUI hid the OS pointer) */
        {
            int r;
            bb_gfx_color(20, 14, 8);
            for (r = 0; r < 14; ++r) {
                int span = (r < 9) ? (r + 2) : ((14 - r) * 2 / 3 + 2);
                bb_gfx_rect(mx - 1, my + r - 1, span + 2, 2, 1);
            }
            bb_gfx_color(255, 224, 96);
            for (r = 0; r < 12; ++r) {
                int span = (r < 8) ? (r + 1) : ((12 - r) * 2 / 3 + 1);
                bb_gfx_rect(mx, my + r, span, 1, 1);
            }
        }

        bb_gfx_flip(0);
        frames++;

        if (opts && opts->capture_bmp && !captured && opts->capture_frame > 0 &&
            frames >= opts->capture_frame) {
            if (gfx_capture_bmp(opts->capture_bmp)) {
                printf("[lobby] Captured frame %d -> %s\n", frames, opts->capture_bmp);
            } else {
                fprintf(stderr, "[lobby] Failed to capture BMP -> %s\n", opts->capture_bmp);
            }
            captured = 1;
        }
        if (opts && opts->max_frames > 0 && frames >= opts->max_frames) {
            result = LOBBY_MENU_RESULT_QUIT;
            break;
        }
    }

    if (out) {
        out->result = result;
        if (game_open) {
            out->is_host = game.is_host;
            out->game_port = game.is_host ? net_udp_get_local_port(&game)
                                          : (joined_host_port ? joined_host_port : net_udp_get_local_port(&game));
            if (!game.is_host && joined_host_ip[0]) {
                strncpy_s(out->join_ip, sizeof(out->join_ip), joined_host_ip, _TRUNCATE);
            }
            out->max_players = game.max_players;
            out->num_players = game.num_players > 0 ? game.num_players : net_udp_active_peer_count(&game);
            out->assigned_slot = game.local_slot >= 0 ? game.local_slot : 0;
            out->track_index = game.track_index;
            out->match_seed = game.match_seed ? game.match_seed : 0x1234u;
            strncpy_s(out->lobby_name, sizeof(out->lobby_name), lobby_name, _TRUNCATE);
            strncpy_s(out->player_name, sizeof(out->player_name), player_name, _TRUNCATE);
        }
    }

    if (dir_lobby_id[0]) lobby_dir_unregister(&dcfg, dir_lobby_id);
    if (game_open) net_udp_close(&game);
    if (disc_open) net_udp_close(&disc);
    return result;
}
