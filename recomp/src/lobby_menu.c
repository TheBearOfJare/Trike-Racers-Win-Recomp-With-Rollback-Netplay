/*
 * lobby_menu.c - 8-player Host / Lobby Browser / Lobby Room UI.
 */

#include "lobby_menu.h"
#include "net_eos/eos_backend.h"

#include "gfx/gfx_d3d11.h"
#include "platform/platform_win32.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winhttp.h>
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

static int winhttp_request(const char *base_url, const char *path_suffix,
                           const wchar_t *method, const char *json_body,
                           char *resp_buf, size_t resp_cap, DWORD *out_status) {
    char full_url[512];
    wchar_t wurl[512];
    URL_COMPONENTSW uc;
    wchar_t host[256];
    wchar_t path[256];
    HINTERNET hSession = NULL, hConnect = NULL, hRequest = NULL;
    DWORD body_len = json_body ? (DWORD)strlen(json_body) : 0u;
    DWORD status = 0u, status_sz = sizeof(status);
    DWORD timeout_ms = 2500u;
    int ok = 0;

    if (out_status) *out_status = 0u;
    if (resp_buf && resp_cap > 0) resp_buf[0] = '\0';
    if (!base_url || !base_url[0]) return 0;

    /* Strip trailing slash from base_url */
    strncpy_s(full_url, sizeof(full_url), base_url, _TRUNCATE);
    size_t blen = strlen(full_url);
    while (blen > 0 && full_url[blen - 1] == '/') full_url[--blen] = '\0';
    if (path_suffix && path_suffix[0]) {
        strncat_s(full_url, sizeof(full_url), path_suffix, _TRUNCATE);
    }

    if (MultiByteToWideChar(CP_UTF8, 0, full_url, -1, wurl, (int)(sizeof(wurl) / sizeof(wurl[0]))) <= 0) {
        return 0;
    }

    memset(&uc, 0, sizeof(uc));
    memset(host, 0, sizeof(host));
    memset(path, 0, sizeof(path));
    uc.dwStructSize     = sizeof(uc);
    uc.lpszHostName     = host;
    uc.dwHostNameLength = (DWORD)(sizeof(host) / sizeof(host[0]));
    uc.lpszUrlPath      = path;
    uc.dwUrlPathLength  = (DWORD)(sizeof(path) / sizeof(path[0]));
    if (!WinHttpCrackUrl(wurl, 0, 0, &uc)) return 0;

    hSession = WinHttpOpen(L"TrikeRacersRecomp/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                           WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSession) goto done;
    WinHttpSetTimeouts(hSession, timeout_ms, timeout_ms, timeout_ms, timeout_ms);

    hConnect = WinHttpConnect(hSession, host, uc.nPort, 0);
    if (!hConnect) goto done;

    hRequest = WinHttpOpenRequest(hConnect, method, path[0] ? path : L"/",
                                  NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                  (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0);
    if (!hRequest) goto done;

    LPCWSTR hdrs = body_len > 0 ? L"Content-Type: application/json\r\n" : WINHTTP_NO_ADDITIONAL_HEADERS;
    if (!WinHttpSendRequest(hRequest, hdrs, body_len > 0 ? (DWORD)-1 : 0,
                            body_len > 0 ? (LPVOID)json_body : WINHTTP_NO_REQUEST_DATA,
                            body_len, body_len, 0)) {
        goto done;
    }
    if (!WinHttpReceiveResponse(hRequest, NULL)) goto done;
    WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        WINHTTP_HEADER_NAME_BY_INDEX, &status, &status_sz, WINHTTP_NO_HEADER_INDEX);
    if (out_status) *out_status = status;

    if (resp_buf && resp_cap > 1) {
        size_t total = 0;
        for (;;) {
            DWORD avail = 0, read = 0;
            if (!WinHttpQueryDataAvailable(hRequest, &avail) || avail == 0) break;
            if (total + avail >= resp_cap) avail = (DWORD)(resp_cap - 1 - total);
            if (avail == 0) break;
            if (!WinHttpReadData(hRequest, resp_buf + total, avail, &read) || read == 0) break;
            total += read;
        }
        resp_buf[total] = '\0';
    }
    ok = (status >= 200 && status < 300);

done:
    if (hRequest) WinHttpCloseHandle(hRequest);
    if (hConnect) WinHttpCloseHandle(hConnect);
    if (hSession) WinHttpCloseHandle(hSession);
    return ok;
}

static void json_escape(const char *src, char *dst, size_t cap) {
    size_t o = 0;
    if (!dst || cap == 0) return;
    if (!src) { dst[0] = '\0'; return; }
    for (size_t i = 0; src[i] && o + 2 < cap; ++i) {
        unsigned char c = (unsigned char)src[i];
        if (c == '"' || c == '\\') {
            dst[o++] = '\\';
            dst[o++] = (char)c;
        } else if (c >= 32 && c < 127) {
            dst[o++] = (char)c;
        }
    }
    dst[o] = '\0';
}

static int json_get_str(const char *obj, const char *key, char *out, size_t cap) {
    char pat[64];
    const char *p, *q;
    size_t i = 0;
    if (!obj || !key || !out || cap == 0) return 0;
    out[0] = '\0';
    sprintf_s(pat, sizeof(pat), "\"%s\"", key);
    p = strstr(obj, pat);
    if (!p) return 0;
    p += strlen(pat);
    while (*p == ' ' || *p == '\t' || *p == ':') ++p;
    if (*p != '"') return 0;
    ++p;
    q = p;
    while (*q && *q != '"' && i + 1 < cap) {
        if (*q == '\\' && q[1]) ++q;
        out[i++] = *q++;
    }
    out[i] = '\0';
    return 1;
}

static int json_get_int(const char *obj, const char *key, int def_val) {
    char pat[64];
    const char *p;
    if (!obj || !key) return def_val;
    sprintf_s(pat, sizeof(pat), "\"%s\"", key);
    p = strstr(obj, pat);
    if (!p) return def_val;
    p += strlen(pat);
    while (*p == ' ' || *p == '\t' || *p == ':') ++p;
    return atoi(p);
}

int lobby_dir_register(const LobbyDiscoveryConfig *cfg, const NetLobbyBeacon *beacon,
                       char *out_id, size_t id_cap) {
    char ename[96], ehost[96], body[512], resp[1024];
    DWORD status = 0;
    if (out_id && id_cap > 0) out_id[0] = '\0';
    if (!cfg || !cfg->base_url[0] || !beacon) return 0;
    json_escape(beacon->lobby_name, ename, sizeof(ename));
    json_escape(beacon->host_name, ehost, sizeof(ehost));
    sprintf_s(body, sizeof(body),
              "{\"lobby_name\":\"%s\",\"host_name\":\"%s\",\"game_port\":%u,"
              "\"track_index\":%u,\"player_count\":%u,\"max_players\":%u,\"in_race\":%u}",
              ename, ehost, (unsigned)beacon->game_port, (unsigned)beacon->track_index,
              (unsigned)beacon->player_count, (unsigned)beacon->max_players,
              (unsigned)beacon->in_race);
    if (!winhttp_request(cfg->base_url, "/lobbies", L"POST", body, resp, sizeof(resp), &status)) {
        return 0;
    }
    return json_get_str(resp, "id", out_id, id_cap);
}

int lobby_dir_heartbeat(const LobbyDiscoveryConfig *cfg, const char *lobby_id,
                        const NetLobbyBeacon *beacon) {
    char path[128], body[256], resp[512];
    DWORD status = 0;
    if (!cfg || !cfg->base_url[0] || !lobby_id || !lobby_id[0] || !beacon) return 0;
    sprintf_s(path, sizeof(path), "/lobbies/%s/heartbeat", lobby_id);
    sprintf_s(body, sizeof(body),
              "{\"player_count\":%u,\"in_race\":%u,\"track_index\":%u}",
              (unsigned)beacon->player_count, (unsigned)beacon->in_race,
              (unsigned)beacon->track_index);
    return winhttp_request(cfg->base_url, path, L"POST", body, resp, sizeof(resp), &status);
}

int lobby_dir_list(const LobbyDiscoveryConfig *cfg, NetLobbyList *out_list, uint32_t now_ms) {
    char resp[8192];
    DWORD status = 0;
    const char *p;
    int added = 0;
    if (!cfg || !cfg->base_url[0] || !out_list) return 0;
    if (!winhttp_request(cfg->base_url, "/lobbies", L"GET", NULL, resp, sizeof(resp), &status)) {
        return 0;
    }
    p = resp;
    while ((p = strchr(p, '{')) != NULL && out_list->count < (int)NET_MAX_LOBBIES) {
        const char *end = strchr(p, '}');
        char obj[768];
        size_t olen;
        NetLobbyBeacon b;
        int dup = 0;
        if (!end) break;
        olen = (size_t)(end - p + 1);
        if (olen >= sizeof(obj)) olen = sizeof(obj) - 1;
        memcpy(obj, p, olen);
        obj[olen] = '\0';
        p = end + 1;

        memset(&b, 0, sizeof(b));
        json_get_str(obj, "host_ip", b.host_ip, sizeof(b.host_ip));
        json_get_str(obj, "lobby_name", b.lobby_name, sizeof(b.lobby_name));
        json_get_str(obj, "host_name", b.host_name, sizeof(b.host_name));
        b.game_port    = (uint16_t)json_get_int(obj, "game_port", 7000);
        b.track_index  = (uint8_t)json_get_int(obj, "track_index", 0);
        b.player_count = (uint8_t)json_get_int(obj, "player_count", 1);
        b.max_players  = (uint8_t)json_get_int(obj, "max_players", 8);
        b.in_race      = (uint8_t)json_get_int(obj, "in_race", 0);
        if (!b.host_ip[0] || b.game_port == 0) continue;

        for (int i = 0; i < out_list->count; ++i) {
            if (strcmp(out_list->items[i].host_ip, b.host_ip) == 0 &&
                out_list->items[i].game_port == b.game_port) {
                b.last_seen_ms = now_ms;
                out_list->items[i] = b;
                dup = 1;
                break;
            }
        }
        if (!dup) {
            b.last_seen_ms = now_ms;
            out_list->items[out_list->count] = b;
            out_list->count++;
            added++;
        }
    }
    return added;
}

int lobby_dir_unregister(const LobbyDiscoveryConfig *cfg, const char *lobby_id) {
    char path[128], resp[256];
    DWORD status = 0;
    if (!cfg || !cfg->base_url[0] || !lobby_id || !lobby_id[0]) return 0;
    sprintf_s(path, sizeof(path), "/lobbies/%s", lobby_id);
    return winhttp_request(cfg->base_url, path, L"DELETE", NULL, resp, sizeof(resp), &status);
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

static int eos_send_net_pkt(const char *peer_puid, const NetPacket *pkt, int reliable) {
    uint8_t buf[NET_MAX_PACKET_SIZE];
    size_t len;
    if (!peer_puid || !peer_puid[0] || !pkt) return 0;
    len = net_encode_packet(pkt, buf, sizeof(buf));
    if (len == 0) return 0;
    return eos_send_packet(peer_puid, buf, len, reliable);
}

static void eos_broadcast_lobby_state(const NetUdp *game, char eos_peer_puids[NET_MAX_PLAYERS][64]) {
    NetPacket pkt;
    if (!game || !game->is_host) return;
    memset(&pkt, 0, sizeof(pkt));
    pkt.type = NET_PKT_LOBBY_STATE;
    pkt.version = NET_WIRE_VERSION;
    pkt.session_id = game->session_id;
    strncpy_s(pkt.body.lobby_state.lobby_name, sizeof(pkt.body.lobby_state.lobby_name),
              game->lobby_name, _TRUNCATE);
    pkt.body.lobby_state.track_index = (uint8_t)game->track_index;
    pkt.body.lobby_state.num_players = (uint8_t)net_udp_active_peer_count(game);
    pkt.body.lobby_state.max_players = (uint8_t)game->max_players;
    pkt.body.lobby_state.in_race = (uint8_t)(game->in_race ? 1 : 0);
    for (int i = 0; i < (int)NET_MAX_PLAYERS; ++i) {
        pkt.body.lobby_state.slots[i].active = game->peers[i].active;
        pkt.body.lobby_state.slots[i].ready  = game->peers[i].ready;
        strncpy_s(pkt.body.lobby_state.slots[i].name, sizeof(pkt.body.lobby_state.slots[i].name),
                  game->peers[i].name, _TRUNCATE);
    }
    for (int i = 1; i < (int)NET_MAX_PLAYERS; ++i) {
        if (game->peers[i].active && eos_peer_puids[i][0]) {
            pkt.body.lobby_state.assigned_slot = (uint8_t)i;
            eos_send_net_pkt(eos_peer_puids[i], &pkt, 1);
        }
    }
}

static void eos_broadcast_match_start(const NetUdp *game, char eos_peer_puids[NET_MAX_PLAYERS][64],
                                      uint32_t seed, int track_index) {
    NetPacket pkt;
    if (!game || !game->is_host) return;
    memset(&pkt, 0, sizeof(pkt));
    pkt.type = NET_PKT_MATCH_START;
    pkt.version = NET_WIRE_VERSION;
    pkt.session_id = game->session_id;
    pkt.body.match_start.match_seed = seed;
    pkt.body.match_start.track_index = (uint8_t)track_index;
    pkt.body.match_start.num_players = (uint8_t)net_udp_active_peer_count(game);
    pkt.body.match_start.rollback_window = RB_DEFAULT_ROLLBACK;
    pkt.body.match_start.input_delay = RB_DEFAULT_INPUT_DELAY;
    for (int i = 1; i < (int)NET_MAX_PLAYERS; ++i) {
        if (game->peers[i].active && eos_peer_puids[i][0]) {
            pkt.body.match_start.assigned_slot = (uint8_t)i;
            eos_send_net_pkt(eos_peer_puids[i], &pkt, 1);
            fprintf(stderr, "[eos-lobby] Sent MATCH_START slot=%d seed=0x%08x\n", i, seed);
            fflush(stderr);
        }
    }
}

static void eos_pump_room_packets(NetUdp *game, char eos_peer_puids[NET_MAX_PLAYERS][64],
                                  uint32_t now_ms, int *out_start_join,
                                  char *status_msg, size_t status_cap) {
    char from_puid[64];
    uint8_t raw[NET_MAX_PACKET_SIZE];
    size_t raw_len = 0;
    while (eos_recv_packet(from_puid, sizeof(from_puid), raw, sizeof(raw), &raw_len) > 0) {
        NetPacket pkt;
        if (net_decode_packet(raw, raw_len, &pkt) != NET_OK) continue;
        if (game->is_host) {
            if (pkt.type == NET_PKT_LOBBY_JOIN) {
                int slot = -1;
                for (int i = 1; i < game->max_players && i < (int)NET_MAX_PLAYERS; ++i) {
                    if (game->peers[i].active && strcmp(eos_peer_puids[i], from_puid) == 0) {
                        slot = i;
                        break;
                    }
                }
                if (slot < 0) {
                    for (int i = 1; i < game->max_players && i < (int)NET_MAX_PLAYERS; ++i) {
                        if (!game->peers[i].active) {
                            slot = i;
                            break;
                        }
                    }
                }
                if (slot >= 1) {
                    game->peers[slot].active = 1;
                    game->peers[slot].ready = 0;
                    game->peers[slot].last_rx_ms = now_ms;
                    strncpy_s(game->peers[slot].name, sizeof(game->peers[slot].name),
                              pkt.body.lobby_join.player_name[0] ? pkt.body.lobby_join.player_name : "Racer",
                              _TRUNCATE);
                    strncpy_s(eos_peer_puids[slot], sizeof(eos_peer_puids[slot]), from_puid, _TRUNCATE);
                    game->num_players = net_udp_active_peer_count(game);
                    eos_broadcast_lobby_state(game, eos_peer_puids);
                    if (status_msg && status_cap > 0) {
                        sprintf_s(status_msg, status_cap, "%s joined slot %d via EOS",
                                  game->peers[slot].name, slot + 1);
                    }
                    fprintf(stderr, "[eos-lobby] Peer joined slot %d (%s)\n",
                            slot + 1, game->peers[slot].name);
                    fflush(stderr);
                }
            } else if (pkt.type == NET_PKT_LOBBY_READY) {
                for (int i = 1; i < (int)NET_MAX_PLAYERS; ++i) {
                    if (game->peers[i].active && strcmp(eos_peer_puids[i], from_puid) == 0) {
                        game->peers[i].ready = pkt.body.lobby_ready.ready ? 1 : 0;
                        game->peers[i].last_rx_ms = now_ms;
                        eos_broadcast_lobby_state(game, eos_peer_puids);
                        break;
                    }
                }
            }
        } else {
            if (pkt.type == NET_PKT_LOBBY_STATE) {
                strncpy_s(game->lobby_name, sizeof(game->lobby_name),
                          pkt.body.lobby_state.lobby_name, _TRUNCATE);
                game->track_index = pkt.body.lobby_state.track_index;
                game->num_players = pkt.body.lobby_state.num_players;
                game->max_players = pkt.body.lobby_state.max_players;
                game->in_race     = pkt.body.lobby_state.in_race;
                game->local_slot  = pkt.body.lobby_state.assigned_slot;
                for (int i = 0; i < (int)NET_MAX_PLAYERS; ++i) {
                    game->peers[i].active = pkt.body.lobby_state.slots[i].active;
                    game->peers[i].ready  = pkt.body.lobby_state.slots[i].ready;
                    strncpy_s(game->peers[i].name, sizeof(game->peers[i].name),
                              pkt.body.lobby_state.slots[i].name, _TRUNCATE);
                }
                if (status_msg && status_cap > 0) {
                    strcpy_s(status_msg, status_cap, "Connected to EOS lobby - click READY");
                }
            } else if (pkt.type == NET_PKT_MATCH_START) {
                game->match_seed  = pkt.body.match_start.match_seed;
                game->track_index = pkt.body.match_start.track_index;
                game->num_players = pkt.body.match_start.num_players;
                game->local_slot  = pkt.body.match_start.assigned_slot;
                game->state       = NET_STATE_CONNECTED;
                if (out_start_join) *out_start_join = 1;
                fprintf(stderr, "[eos-lobby] MATCH_START received slot=%d seed=0x%08x\n",
                        game->local_slot, game->match_seed);
                fflush(stderr);
            }
        }
    }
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
    int eos_active = 0;
    int eos_searched_once = 0;
    int use_eos = 0;
    int eos_room_open = 0;
    EOSLobbyList eos_list;
    char eos_peer_puids[NET_MAX_PLAYERS][64];
    char joined_host_puid[64];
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
    uint32_t last_eos_search_ms = 0u;
    uint32_t last_eos_join_ms = 0u;
    int result = LOBBY_MENU_RESULT_BACK;

    if (out) memset(out, 0, sizeof(*out));
    memset(&disc, 0, sizeof(disc));
    memset(&game, 0, sizeof(game));
    memset(&list, 0, sizeof(list));
    memset(&eos_list, 0, sizeof(eos_list));
    memset(eos_peer_puids, 0, sizeof(eos_peer_puids));
    joined_host_puid[0] = '\0';
    dir_lobby_id[0] = '\0';
    joined_host_ip[0] = '\0';
    strcpy_s(lobby_name, sizeof(lobby_name), "Trike LAN");
    strcpy_s(player_name, sizeof(player_name), "Racer");
    strcpy_s(status_msg, sizeof(status_msg), "Game UDP 7000 | LAN discovery UDP 7001");

    if (eos_is_compiled_in()) {
        EOSConfig ecfg;
        if (eos_load_config(opts ? opts->save_dir : NULL, &ecfg)) {
            if (eos_get_state() == EOS_STATE_DISABLED || eos_get_state() == EOS_STATE_UNINIT) {
                eos_active = eos_init(&ecfg);
            } else {
                eos_active = 1;
            }
            if (ecfg.display_name[0]) {
                strncpy_s(player_name, sizeof(player_name), ecfg.display_name, _TRUNCATE);
            }
        }
    }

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

        if (eos_active) {
            eos_tick();
            if (!eos_searched_once && eos_get_state() == EOS_STATE_READY) {
                eos_search_lobbies();
                eos_searched_once = 1;
                last_eos_search_ms = now_ms;
                use_eos = 1; /* default to ONLINE (EOS) once logged in */
            }
            if (screen == SCR_BROWSER) {
                if (eos_get_state() == EOS_STATE_READY &&
                    (uint32_t)(now_ms - last_eos_search_ms) >= 4000u) {
                    eos_search_lobbies();
                    last_eos_search_ms = now_ms;
                }
                eos_get_search_results(&eos_list);
            }
            if (screen == SCR_ROOM && eos_room_open) {
                int start_join = 0;
                if (game.is_host) {
                    if (!eos_peer_puids[0][0] && eos_get_local_puid()[0]) {
                        strncpy_s(eos_peer_puids[0], sizeof(eos_peer_puids[0]),
                                  eos_get_local_puid(), _TRUNCATE);
                    }
                } else {
                    if (eos_get_host_puid()[0]) {
                        strncpy_s(joined_host_puid, sizeof(joined_host_puid),
                                  eos_get_host_puid(), _TRUNCATE);
                        strncpy_s(eos_peer_puids[0], sizeof(eos_peer_puids[0]),
                                  eos_get_host_puid(), _TRUNCATE);
                    }
                    if (eos_get_state() == EOS_STATE_IN_LOBBY && joined_host_puid[0] &&
                        game.local_slot < 0 &&
                        (uint32_t)(now_ms - last_eos_join_ms) >= 1000u) {
                        NetPacket jp;
                        memset(&jp, 0, sizeof(jp));
                        jp.type = NET_PKT_LOBBY_JOIN;
                        jp.version = NET_WIRE_VERSION;
                        jp.body.lobby_join.nonce = now_ms;
                        strncpy_s(jp.body.lobby_join.player_name,
                                  sizeof(jp.body.lobby_join.player_name),
                                  player_name, _TRUNCATE);
                        eos_send_net_pkt(joined_host_puid, &jp, 1);
                        last_eos_join_ms = now_ms;
                        fprintf(stderr, "[eos-lobby] Sent LOBBY_JOIN to host\n");
                        fflush(stderr);
                    }
                }
                eos_pump_room_packets(&game, eos_peer_puids, now_ms, &start_join,
                                      status_msg, sizeof(status_msg));
                if (start_join) {
                    result = LOBBY_MENU_RESULT_START_JOIN;
                    break;
                }
            }
        }
        if (disc_open && screen == SCR_BROWSER) {
            net_udp_poll_beacons(&disc, &list, now_ms);
            int total_rooms = list.count + eos_list.count;
            if (selected >= total_rooms) selected = total_rooms - 1;
        }
        if (game_open) {
            int desync = 0;
            net_udp_pump_session(&game, NULL, now_ms, &desync);
            if (!use_eos && game.is_host && disc_open && (uint32_t)(now_ms - last_beacon_ms) >= 1000u) {
                send_host_beacon(&disc, &game, lobby_name, player_name, track_index, max_players);
                last_beacon_ms = now_ms;
            }
            if (!use_eos && game.is_host && use_directory && (uint32_t)(now_ms - last_hb_ms) >= dcfg.heartbeat_ms) {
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
                if (eos_active && eos_get_current_lobby_id()[0]) {
                    eos_leave_lobby();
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
            draw_ui_text(px + 22, py + 78,
                         eos_active ? "ONLINE (EOS) & LAN ROOMS:" : "LAN ROOMS (UDP BROADCAST 7001):", 0, 1);

            draw_panel(px + 20, row_y, pw - 40, 204, 22, 16, 11);
            int total_rooms = list.count + eos_list.count;
            if (selected >= total_rooms) selected = total_rooms - 1;
            if (total_rooms == 0) {
                bb_gfx_color(220, 205, 175);
                draw_ui_text(px + pw / 2, row_y + 102,
                             "No lobbies found yet. Click HOST LOBBY to start one.", 1, 1);
            } else {
                int shown = 0;
                for (int i = 0; i < eos_list.count && shown < 6; ++i, ++shown) {
                    const EOSLobbyInfo *eb = &eos_list.items[i];
                    char line[160];
                    int ry = row_y + 8 + shown * 32;
                    if (pt_in(mx, my, px + 28, ry, pw - 56, 28) && clicked) selected = shown;
                    bb_gfx_color(selected == shown ? 142 : 40,
                                 selected == shown ? 88  : 52,
                                 selected == shown ? 30  : 36);
                    bb_gfx_rect(px + 28, ry, pw - 56, 28, 1);
                    sprintf_s(line, sizeof(line), "[EOS] %s | %u/%u",
                              eb->lobby_name, (unsigned)eb->player_count, (unsigned)eb->max_players);
                    bb_gfx_color(170, 245, 185);
                    draw_ui_text(px + 40, ry + 14, line, 0, 1);
                }
                for (int i = 0; i < list.count && shown < 6; ++i, ++shown) {
                    const NetLobbyBeacon *b = &list.items[i];
                    char line[160];
                    int ry = row_y + 8 + shown * 32;
                    if (pt_in(mx, my, px + 28, ry, pw - 56, 28) && clicked) selected = shown;
                    bb_gfx_color(selected == shown ? 142 : 46,
                                 selected == shown ? 88  : 34,
                                 selected == shown ? 30  : 22);
                    bb_gfx_rect(px + 28, ry, pw - 56, 28, 1);
                    sprintf_s(line, sizeof(line), "[LAN] %s | %s:%u | T%u | %u/%u%s",
                              b->lobby_name, b->host_ip, (unsigned)b->game_port,
                              (unsigned)b->track_index, (unsigned)b->player_count,
                              (unsigned)b->max_players, b->in_race ? " [RACE]" : "");
                    bb_gfx_color(255, 244, 214);
                    draw_ui_text(px + 40, ry + 14, line, 0, 1);
                }
            }

            /* EOS / Discovery Directory status box */
            draw_panel(px + 20, row_y + 218, pw - 40, 74, 26, 20, 14);
            if (eos_is_compiled_in()) {
                bb_gfx_color(246, 208, 118);
                draw_ui_text(px + 34, row_y + 236, "EPIC ONLINE SERVICES (NO PORT FORWARDING):", 0, 1);
                if (eos_active) {
                    EOSState est = eos_get_state();
                    sprintf_s(dir_line, sizeof(dir_line), "%s | Rooms: %d",
                              eos_get_status_text(), eos_list.count);
                    if (est == EOS_STATE_READY || est == EOS_STATE_IN_LOBBY) {
                        bb_gfx_color(140, 230, 165);
                    } else if (est == EOS_STATE_ERROR) {
                        bb_gfx_color(255, 130, 120);
                    } else {
                        bb_gfx_color(230, 202, 130);
                    }
                } else {
                    strcpy_s(dir_line, sizeof(dir_line), "Configure recomp_save\\eos.ini to enable EOS");
                    bb_gfx_color(230, 202, 130);
                }
            } else {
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
            }
            draw_ui_text(px + 34, row_y + 264, dir_line, 0, 1);

            /* Buttons */
            if (draw_button(px + 20, py + ph - 68, 160, 42, "HOST LOBBY", mx, my, clicked, 1)) {
                screen = SCR_HOST_SETUP;
                bb_plat_flush_keys();
            }
            if (draw_button(px + 194, py + ph - 68, 126, 42, "JOIN", mx, my, clicked,
                            (selected >= 0 && selected < total_rooms))) {
                if (selected < eos_list.count) {
                    const EOSLobbyInfo *eb = &eos_list.items[selected];
                    if (eos_join_lobby(eb->lobby_id)) {
                        use_eos = 1;
                        eos_room_open = 1;
                        is_ready = 0;
                        memset(&game, 0, sizeof(game));
                        memset(eos_peer_puids, 0, sizeof(eos_peer_puids));
                        game.is_host = 0;
                        game.state = NET_STATE_LOBBY;
                        game.local_slot = -1;
                        game.max_players = eb->max_players ? eb->max_players : 8;
                        game.track_index = eb->track_index;
                        strncpy_s(game.lobby_name, sizeof(game.lobby_name), eb->lobby_name, _TRUNCATE);
                        strncpy_s(lobby_name, sizeof(lobby_name), eb->lobby_name, _TRUNCATE);
                        strncpy_s(joined_host_puid, sizeof(joined_host_puid), eb->host_puid, _TRUNCATE);
                        strncpy_s(eos_peer_puids[0], sizeof(eos_peer_puids[0]), eb->host_puid, _TRUNCATE);
                        last_eos_join_ms = 0u;
                        screen = SCR_ROOM;
                        strcpy_s(status_msg, sizeof(status_msg), "Joining EOS lobby (relay)...");
                    } else {
                        strcpy_s(status_msg, sizeof(status_msg), "Failed to join EOS lobby");
                    }
                } else {
                    const NetLobbyBeacon *b = &list.items[selected - eos_list.count];
                    if (net_udp_open(&game, 0, 0) == NET_OK &&
                        net_udp_set_peer(&game, b->host_ip, b->game_port) == NET_OK) {
                        game_open = 1;
                        joined_host_port = b->game_port;
                        strncpy_s(joined_host_ip, sizeof(joined_host_ip), b->host_ip, _TRUNCATE);
                        if (out) strncpy_s(out->join_ip, sizeof(out->join_ip), b->host_ip, _TRUNCATE);
                        net_udp_send_lobby_join(&game, player_name);
                        screen = SCR_ROOM;
                        strcpy_s(status_msg, sizeof(status_msg), "Joining LAN lobby...");
                    } else {
                        strcpy_s(status_msg, sizeof(status_msg), "Failed to open UDP socket for join");
                    }
                }
            }
            if (draw_button(px + 334, py + ph - 68, 140, 42, "REFRESH", mx, my, clicked, 1)) {
                if (use_directory) lobby_dir_list(&dcfg, &list, now_ms);
                if (eos_active && eos_get_state() == EOS_STATE_READY) eos_search_lobbies();
                strcpy_s(status_msg, sizeof(status_msg), "Refreshed LAN & online scan");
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
            if (((now_ms / 500u) & 1u) == 0u) {
                int nlen = (int)strlen(lobby_name);
                int cx = fx + 182 + (nlen > 0 ? nlen * 10 + 4 : 0);
                if (cx > fx + 170 + 352) cx = fx + 170 + 352;
                bb_gfx_color(255, 224, 96);
                bb_gfx_rect(cx, fy + 7, 2, 18, 1);
            }
            bb_gfx_color(190, 168, 128);
            draw_ui_text(fx + 544, fy + 16, "(type to edit)", 0, 1);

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
            draw_ui_text(fx, fy + 16, "Mode:", 0, 1);
            int eos_ready = (eos_active && eos_get_state() == EOS_STATE_READY);
            if (draw_button(fx + 170, fy, 260, 36,
                            use_eos ? "ONLINE (EOS)" : (use_directory ? "LAN + DIR" : "LAN ONLY"),
                            mx, my, clicked, eos_ready || dcfg.base_url[0] != '\0')) {
                if (eos_ready) {
                    use_eos = !use_eos;
                } else if (dcfg.base_url[0] != '\0') {
                    use_directory = !use_directory;
                }
            }

            fy += 54;
            bb_gfx_color(230, 205, 160);
            if (use_eos && eos_ready) {
                strcpy_s(buf, sizeof(buf), "Transport: EOS P2P Relay (No Port Forwarding)");
            } else {
                sprintf_s(buf, sizeof(buf), "Transport: LAN UDP %d (Discovery UDP 7001)", game_port);
            }
            draw_ui_text(fx, fy + 16, buf, 0, 1);

            if (draw_button(px + 40, py + ph - 68, 170, 42, "CREATE", mx, my, clicked, 1)) {
                if (net_udp_open(&game, (uint16_t)game_port, 1) == NET_OK) {
                    NetLobbyBeacon b;
                    game_open = 1;
                    net_udp_configure_lobby(&game, lobby_name, player_name, max_players, track_index);
                    if (!use_eos && disc_open) {
                        send_host_beacon(&disc, &game, lobby_name, player_name, track_index, max_players);
                        last_beacon_ms = now_ms;
                    }
                    if (!use_eos && use_directory) {
                        memset(&b, 0, sizeof(b));
                        strncpy_s(b.lobby_name, sizeof(b.lobby_name), lobby_name, _TRUNCATE);
                        b.game_port = net_udp_get_local_port(&game);
                        b.max_players = (uint8_t)max_players;
                        b.player_count = 1u;
                        lobby_dir_register(&dcfg, &b, dir_lobby_id, sizeof(dir_lobby_id));
                        last_hb_ms = now_ms;
                    }
                    if (use_eos && eos_ready) {
                        eos_room_open = 1;
                        memset(eos_peer_puids, 0, sizeof(eos_peer_puids));
                        if (eos_get_local_puid()[0]) {
                            strncpy_s(eos_peer_puids[0], sizeof(eos_peer_puids[0]),
                                      eos_get_local_puid(), _TRUNCATE);
                        }
                        eos_create_lobby(lobby_name, max_players, track_index);
                        strcpy_s(status_msg, sizeof(status_msg), "Hosting EOS online lobby (relay)...");
                    } else {
                        eos_room_open = 0;
                        strcpy_s(status_msg, sizeof(status_msg), "Hosting LAN lobby - waiting for players");
                    }
                    screen = SCR_ROOM;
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
                if (eos_room_open) {
                    if (game.is_host) {
                        game.peers[0].ready = (uint8_t)is_ready;
                        eos_broadcast_lobby_state(&game, eos_peer_puids);
                    } else if (joined_host_puid[0]) {
                        NetPacket rp;
                        memset(&rp, 0, sizeof(rp));
                        rp.type = NET_PKT_LOBBY_READY;
                        rp.version = NET_WIRE_VERSION;
                        rp.body.lobby_ready.player_slot = game.local_slot >= 0 ? (uint8_t)game.local_slot : 1u;
                        rp.body.lobby_ready.ready = (uint8_t)is_ready;
                        eos_send_net_pkt(joined_host_puid, &rp, 1);
                    }
                } else {
                    net_udp_send_lobby_ready(&game, is_ready);
                }
            }
            if (game.is_host) {
                if (draw_button(px + 184, py + ph - 68, 185, 42, "START RACE", mx, my, clicked,
                                net_udp_active_peer_count(&game) >= 1)) {
                    uint32_t seed = now_ms ? now_ms : 0x1234u;
                    game.match_seed = seed;
                    if (eos_room_open) {
                        eos_broadcast_match_start(&game, eos_peer_puids, seed, track_index);
                    } else {
                        net_udp_send_match_start(&game, seed, track_index,
                                                 RB_DEFAULT_ROLLBACK, RB_DEFAULT_INPUT_DELAY);
                    }
                    result = LOBBY_MENU_RESULT_START_HOST;
                    break;
                }
            }
            if (draw_button(px + pw - 144, py + ph - 68, 120, 42, "LEAVE", mx, my, clicked, 1)) {
                if (game_open) {
                    net_udp_send_disconnect(&game, 0);
                    net_udp_close(&game);
                    game_open = 0;
                }
                if (dir_lobby_id[0]) {
                    lobby_dir_unregister(&dcfg, dir_lobby_id);
                    dir_lobby_id[0] = '\0';
                }
                if (eos_active && eos_get_current_lobby_id()[0]) {
                    eos_leave_lobby();
                }
                eos_room_open = 0;
                memset(eos_peer_puids, 0, sizeof(eos_peer_puids));
                joined_host_puid[0] = '\0';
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
        if (game_open || eos_room_open) {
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
            out->use_eos = (use_eos && eos_active && eos_room_open) ? 1 : 0;
            if (out->use_eos) {
                if (!game.is_host) {
                    const char *hp = joined_host_puid[0] ? joined_host_puid : eos_get_host_puid();
                    if (hp && hp[0]) {
                        strncpy_s(out->eos_peer_puid, sizeof(out->eos_peer_puid), hp, _TRUNCATE);
                    }
                } else {
                    for (int i = 1; i < (int)NET_MAX_PLAYERS; ++i) {
                        if (game.peers[i].active && eos_peer_puids[i][0]) {
                            strncpy_s(out->eos_peer_puid, sizeof(out->eos_peer_puid),
                                      eos_peer_puids[i], _TRUNCATE);
                            break;
                        }
                    }
                }
            }
            strncpy_s(out->lobby_name, sizeof(out->lobby_name), lobby_name, _TRUNCATE);
            strncpy_s(out->player_name, sizeof(out->player_name), player_name, _TRUNCATE);
        }
    }

    if (dir_lobby_id[0]) lobby_dir_unregister(&dcfg, dir_lobby_id);
    if (game_open) net_udp_close(&game);
    if (disc_open) net_udp_close(&disc);
    return result;
}
