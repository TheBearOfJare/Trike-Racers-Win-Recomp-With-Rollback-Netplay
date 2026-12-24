/*
 * eos_backend.h - Optional Epic Online Services (EOS) Lobbies + P2P Relay backend.
 *
 * Zero port forwarding, $0/month hosted by Epic:
 *   - Uses EOS Connect (anonymous Device ID login) so players need no launcher.
 *   - Uses EOS Lobbies for public/private room discovery (up to 8 players).
 *   - Uses EOS P2P (hole-punching + automatic Epic relay fallback) to carry our
 *     exact existing NetPacket wire-v2 bytes without touching rollback.c.
 *
 * Build with -DBB_ENABLE_EOS=ON after extracting the EOS C SDK into
 *   recomp/third_party/eos/SDK/
 * When compiled without BB_ENABLE_EOS, safe stubs are provided.
 */

#ifndef TR_EOS_BACKEND_H
#define TR_EOS_BACKEND_H

#include "rollback/net_udp.h"

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct EOSConfig {
    char product_name[64];
    char product_version[32];
    char product_id[128];
    char sandbox_id[128];
    char deployment_id[128];
    char client_id[128];
    char client_secret[128];
    char display_name[32];
    int  force_relay; /* 0 = auto hole-punch + relay fallback, 1 = force Epic relay */
} EOSConfig;

typedef struct EOSLobbyInfo {
    char     lobby_id[128];
    char     lobby_name[NET_NAME_LEN];
    char     host_name[NET_NAME_LEN];
    char     host_puid[64];
    uint8_t  track_index;
    uint8_t  player_count;
    uint8_t  max_players;
    uint8_t  in_race;
} EOSLobbyInfo;

typedef struct EOSLobbyList {
    EOSLobbyInfo items[NET_MAX_LOBBIES];
    int          count;
} EOSLobbyList;

typedef enum EOSState {
    EOS_STATE_DISABLED    = 0,
    EOS_STATE_UNINIT      = 1,
    EOS_STATE_LOGGING_IN  = 2,
    EOS_STATE_READY       = 3,
    EOS_STATE_IN_LOBBY    = 4,
    EOS_STATE_ERROR       = 5
} EOSState;

/* Load credentials from <save_dir>\eos.ini (returns 1 if required IDs are present). */
int  eos_load_config(const char *save_dir, EOSConfig *out);

/* Return 1 if this binary was compiled with -DBB_ENABLE_EOS=ON. */
int  eos_is_compiled_in(void);

/* Initialize EOS Platform + begin anonymous Device ID login. */
int  eos_init(const EOSConfig *cfg);
void eos_shutdown(void);

/* Pump EOS Platform callbacks (call once per frame). */
void eos_tick(void);

EOSState    eos_get_state(void);
const char *eos_get_status_text(void);
const char *eos_get_local_puid(void);
int         eos_is_lobby_host(void);

/* Lobby management (up to 8 players, public searchable). */
int  eos_create_lobby(const char *lobby_name, int max_players, int track_index);
int  eos_search_lobbies(void);
void eos_get_search_results(EOSLobbyList *out);
int  eos_join_lobby(const char *lobby_id);
void eos_leave_lobby(void);
int  eos_update_lobby_attr(int track_index, int in_race);
const char *eos_get_current_lobby_id(void);
const char *eos_get_host_puid(void);
int  eos_get_lobby_members(char out_puids[NET_MAX_PLAYERS][64], int max_members);

/* Transport raw NetPacket wire-v2 bytes over EOS P2P (auto relay fallback). */
int  eos_send_packet(const char *peer_puid, const void *data, size_t len, int reliable);
int  eos_recv_packet(char *out_peer_puid, size_t puid_cap,
                     void *out_data, size_t data_cap, size_t *out_len);

#ifdef __cplusplus
}
#endif

#endif /* TR_EOS_BACKEND_H */
