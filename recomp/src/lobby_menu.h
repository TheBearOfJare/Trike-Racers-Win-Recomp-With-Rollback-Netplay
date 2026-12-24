/*
 * lobby_menu.h - Self-contained 8-player Host / Lobby Browser UI and
 *                Method A Discovery Directory interface (direct UDP / hole-punch
 *                only — NO UDP relay fallback).
 */

#ifndef TR_LOBBY_MENU_H
#define TR_LOBBY_MENU_H

#include "rollback/net_udp.h"

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define LOBBY_MENU_RESULT_BACK       0
#define LOBBY_MENU_RESULT_QUIT       1
#define LOBBY_MENU_RESULT_START_HOST 2
#define LOBBY_MENU_RESULT_START_JOIN 3

#define LOBBY_DIR_URL_MAX 256u
#define LOBBY_DIK_F2      60

/* Method A Discovery Directory configuration (loaded from recomp_save\lobby.ini).
 * Strictly discovery-only (POST/GET/DELETE /lobbies): all race traffic uses
 * direct UDP / NAT hole-punching with NO relay fallback. */
typedef struct LobbyDiscoveryConfig {
    char     base_url[LOBBY_DIR_URL_MAX]; /* Blank = LAN-only mode */
    char     player_name[NET_PLAYER_NAME_MAX + 1u]; /* Saved 5-char display name */
    uint32_t heartbeat_ms;                /* Default 15000 ms */
    int      no_relay;                    /* Always 1 (direct UDP only) */
} LobbyDiscoveryConfig;

typedef struct GrandPrixState {
    int      active;                                  /* 1 while a series is active */
    int      match_mode;                              /* NET_MATCH_* */
    int      total_stages;                            /* 1..NET_STAGE_COUNT */
    int      current_stage;                           /* 0..total_stages-1 */
    uint8_t  playlist[NET_STAGE_COUNT];               /* ordered track indices 0..10 */
    uint32_t match_seed;
    int      num_players;
    int      local_slot;
    int      is_host;
    int      use_eos;
    uint16_t game_port;
    char     join_ip[64];
    char     eos_peer_puid[64];
    char     lobby_name[NET_NAME_LEN];
    char     player_names[NET_MAX_PLAYERS][NET_PLAYER_NAME_MAX + 1u];
    int      points[NET_MAX_PLAYERS];                 /* cumulative points */
    int      last_race_pts[NET_MAX_PLAYERS];          /* points earned in last race */
    int      last_race_place[NET_MAX_PLAYERS];        /* 1-based place in last race */
} GrandPrixState;

typedef struct LobbyMenuOutcome {
    int      result;           /* LOBBY_MENU_RESULT_* */
    int      is_host;
    uint16_t game_port;
    char     join_ip[64];
    char     lobby_name[NET_NAME_LEN];
    char     player_name[NET_NAME_LEN];
    int      max_players;      /* 2..8 */
    int      num_players;      /* actual joined player count */
    int      assigned_slot;    /* 0 host, 1..7 client */
    int      track_index;      /* 0..10 */
    int      match_mode;       /* NET_MATCH_* */
    int      stage_count;      /* 1..NET_STAGE_COUNT */
    uint8_t  playlist[NET_STAGE_COUNT];
    char     player_names[NET_MAX_PLAYERS][NET_PLAYER_NAME_MAX + 1u];
    uint32_t match_seed;
    int      use_eos;          /* 1 = use EOS P2P relay instead of raw UDP */
    char     eos_peer_puid[64];
} LobbyMenuOutcome;

typedef struct LobbyMenuOptions {
    const char *save_dir;          /* e.g. "recomp_save" */
    const char *discovery_url;     /* optional --discovery-url override */
    const char *initial_host_name; /* optional --lan-host <name> (opens straight into Lobby Room) */
    int         max_players;       /* optional --max-players <2..8> (0 = default 8) */
    uint16_t    game_port;         /* default 7000 */
    int         max_frames;        /* 0 = unlimited; >0 exits after N flips */
    int         capture_frame;     /* 0 = disabled */
    const char *capture_bmp;       /* optional BMP capture path */
} LobbyMenuOptions;

/* Config loader (reads `discovery_url=`, `heartbeat_ms=`, and `player_name=` from `<save_dir>\lobby.ini`). */
void lobby_load_config(const char *save_dir, const char *url_override, LobbyDiscoveryConfig *out);
void lobby_save_player_name(const char *save_dir, const LobbyDiscoveryConfig *cfg, const char *player_name);

/* Method A Discovery Directory interface (stubbed LAN-only when base_url is empty).
 * Future winhttp.lib implementation will issue:
 *   lobby_dir_register   -> POST   <base_url>/lobbies
 *   lobby_dir_heartbeat  -> POST   <base_url>/lobbies/<id>/heartbeat
 *   lobby_dir_list       -> GET    <base_url>/lobbies
 *   lobby_dir_unregister -> DELETE <base_url>/lobbies/<id>
 */
int lobby_dir_register(const LobbyDiscoveryConfig *cfg, const NetLobbyBeacon *beacon, char *out_id, size_t id_cap);
int lobby_dir_heartbeat(const LobbyDiscoveryConfig *cfg, const char *lobby_id, const NetLobbyBeacon *beacon);
int lobby_dir_list(const LobbyDiscoveryConfig *cfg, NetLobbyList *out_list, uint32_t now_ms);
int lobby_dir_unregister(const LobbyDiscoveryConfig *cfg, const char *lobby_id);

/* Run modal 8-player Lobby Browser / Host Setup / Lobby Room loop using existing
 * D3D11 2D draw queue and Win32 keyboard/mouse APIs. */
int lobby_menu_run(const LobbyMenuOptions *opts, LobbyMenuOutcome *out);

/* Show Grand Prix / Random Series standings between races or crown the winner after
 * the final race. Returns 1 to advance to the next race, 0 to return to menu/lobby,
 * or -1 if the window closed / user quit. */
int lobby_menu_standings_run(const GrandPrixState *gp, const char *capture_bmp);

#ifdef __cplusplus
}
#endif

#endif /* TR_LOBBY_MENU_H */
