#ifndef NET_UDP_H
#define NET_UDP_H

#include "rollback.h"

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define NET_WIRE_MAGIC        0x5452u /* "TR" */
#define NET_WIRE_VERSION      2u
#define NET_HEADER_SIZE       8u
#define NET_MAX_PLAYERS       8u
#define NET_DISCOVERY_PORT    7001u
#define NET_MAX_PACKET_SIZE   512u
#define NET_NAME_LEN          32u
#define NET_PLAYER_NAME_MAX   5u
#define NET_STAGE_COUNT       11u
#define NET_MAX_LOBBIES       16u
#define NET_BEACON_STALE_MS   4000u

/* Match modes chosen on the Stage Select screen */
#define NET_MATCH_SINGLE      0u /* single picked stage */
#define NET_MATCH_GRAND_PRIX  1u /* all 11 stages in order */
#define NET_MATCH_RANDOM      2u /* X random stages */

/* Lobby room sub-phases */
#define NET_LOBBY_PHASE_ROOM         0u /* join / ready screen */
#define NET_LOBBY_PHASE_STAGE_SELECT 1u /* stage / mode select screen */

/* Wire packet types */
#define NET_PKT_HELLO         1u
#define NET_PKT_HELLO_ACK     2u
#define NET_PKT_INPUT         3u
#define NET_PKT_CHECKSUM      4u
#define NET_PKT_PING          5u
#define NET_PKT_PONG          6u
#define NET_PKT_DISCONNECT    7u
#define NET_PKT_FRAME_BUNDLE  8u
#define NET_PKT_BEACON        9u
#define NET_PKT_LOBBY_JOIN    10u
#define NET_PKT_LOBBY_STATE   11u
#define NET_PKT_LOBBY_READY   12u
#define NET_PKT_MATCH_START   13u

/* Connection states */
#define NET_STATE_IDLE         0
#define NET_STATE_CONNECTING   1
#define NET_STATE_LOBBY        2
#define NET_STATE_CONNECTED    3
#define NET_STATE_DISCONNECTED 4

/* CLI modes */
#define NET_MODE_OFFLINE 0
#define NET_MODE_HOST    1
#define NET_MODE_JOIN    2

/* Error codes */
#define NET_OK              0
#define NET_ERR_INVALID    -1
#define NET_ERR_WSA        -2
#define NET_ERR_SOCKET     -3
#define NET_ERR_SEND       -4
#define NET_ERR_NO_PEER    -5
#define NET_ERR_BAD_PACKET -6

typedef struct NetLobbySlot {
    uint8_t active;
    uint8_t ready;
    char    name[NET_NAME_LEN];
} NetLobbySlot;

typedef struct NetLobbyBeacon {
    char     lobby_name[NET_NAME_LEN];
    char     host_name[NET_NAME_LEN];
    char     host_ip[64];
    uint16_t game_port;
    uint8_t  track_index;
    uint8_t  player_count;
    uint8_t  max_players;
    uint8_t  in_race;
    uint32_t last_seen_ms;
    uint32_t session_id;
} NetLobbyBeacon;

typedef struct NetLobbyList {
    NetLobbyBeacon items[NET_MAX_LOBBIES];
    int            count;
} NetLobbyList;

typedef struct NetPeerSlot {
    uint8_t  active;
    uint8_t  ready;
    uint8_t  has_addr;
    uint8_t  rtt_valid;
    uint32_t ip_net;         /* network byte order */
    uint16_t port_net;       /* network byte order */
    uint32_t nonce;
    uint32_t last_rx_ms;
    uint32_t rx_highest_seq;
    float    rtt_ms;
    char     name[NET_NAME_LEN];
} NetPeerSlot;

typedef struct NetPacket {
    uint8_t  type;
    uint8_t  version;
    uint32_t session_id;

    /* Sender IPv4 address & port (host byte order) */
    uint32_t from_ip_host;
    uint16_t from_port;

    union {
        struct {
            uint32_t nonce;
            uint8_t  rollback_window;
            uint8_t  input_delay;
        } hello;
        struct {
            uint32_t nonce;
            uint32_t seed;
            uint8_t  player_slot; /* 1 for joining client */
            uint8_t  rollback_window;
            uint8_t  input_delay;
        } hello_ack;
        struct {
            uint32_t seq;
            int32_t  current_frame;
            int32_t  remote_ack_frame;
            int32_t  start_frame;
            float    frame_advantage;
            uint8_t  player_slot;
            uint8_t  count; /* 0..RB_REDUNDANT_INPUTS */
            RBInput  inputs[RB_REDUNDANT_INPUTS];
        } input;
        struct {
            uint32_t seq;
            int32_t  current_frame;
            int32_t  start_frame;
            float    frame_advantage;
            uint8_t  num_players; /* 1..NET_MAX_PLAYERS */
            uint8_t  count;       /* 0..RB_REDUNDANT_INPUTS */
            uint8_t  confirmed_mask[RB_REDUNDANT_INPUTS]; /* bit p = slot p input confirmed */
            RBInput  inputs[RB_REDUNDANT_INPUTS][NET_MAX_PLAYERS]; /* [frame_off][player] */
        } bundle;
        struct {
            int32_t  frame;
            uint32_t checksum;
            uint8_t  player_slot;
        } checksum;
        struct {
            uint32_t timestamp_ms;
        } ping;
        struct {
            uint32_t reason;
            uint8_t  player_slot;
        } disconnect;
        struct {
            char     lobby_name[NET_NAME_LEN];
            char     host_name[NET_NAME_LEN];
            uint16_t game_port;
            uint8_t  track_index;
            uint8_t  player_count;
            uint8_t  max_players;
            uint8_t  in_race;
        } beacon;
        struct {
            uint32_t nonce;
            char     player_name[NET_NAME_LEN];
        } lobby_join;
        struct {
            char         lobby_name[NET_NAME_LEN];
            uint8_t      track_index;
            uint8_t      num_players;
            uint8_t      max_players;
            uint8_t      in_race;
            uint8_t      assigned_slot;
            uint8_t      phase;       /* NET_LOBBY_PHASE_* */
            uint8_t      match_mode;  /* NET_MATCH_* */
            uint8_t      stage_count; /* 1..NET_STAGE_COUNT */
            NetLobbySlot slots[NET_MAX_PLAYERS];
        } lobby_state;
        struct {
            uint8_t player_slot;
            uint8_t ready;
            char    player_name[NET_NAME_LEN];
        } lobby_ready;
        struct {
            uint32_t match_seed;
            uint8_t  track_index;
            uint8_t  num_players;
            uint8_t  assigned_slot;
            uint8_t  rollback_window;
            uint8_t  input_delay;
            uint8_t  match_mode;  /* NET_MATCH_* */
            uint8_t  stage_count; /* 1..NET_STAGE_COUNT */
        } match_start;
    } body;
} NetPacket;

typedef struct NetUdp {
    uintptr_t sock;          /* SOCKET stored as uintptr_t to keep header free of winsock2.h */
    uint16_t  local_port;
    uint32_t  peer_ip_net;   /* Primary peer (host for client, slot 1 for 2P host) */
    uint16_t  peer_port_net;
    int       has_peer;

    int       is_host;
    int       state;
    uint32_t  session_id;
    uint32_t  nonce;
    uint32_t  match_seed;
    uint32_t  tx_seq;
    uint32_t  rx_highest_seq;
    uint32_t  last_disconnect_reason;

    /* 8-player host-relay / lobby state */
    int         local_slot;
    int         num_players;
    int         max_players;
    int         track_index;
    int         lobby_phase;  /* NET_LOBBY_PHASE_* */
    int         match_mode;   /* NET_MATCH_* */
    int         stage_count;  /* 1..NET_STAGE_COUNT */
    int         in_race;
    uint8_t     match_rollback_window;
    uint8_t     match_input_delay;
    char        lobby_name[NET_NAME_LEN];
    char        local_name[NET_NAME_LEN];
    NetPeerSlot peers[NET_MAX_PLAYERS];

    /* Timing & RTT tracking */
    float     rtt_ms;
    int       rtt_valid;
    uint32_t  last_ping_ms;
    uint32_t  last_rx_ms;
    uint32_t  last_tx_ms;
    int32_t   last_sent_checksum_frame;

    /* Counters */
    uint32_t  packets_sent;
    uint32_t  packets_recv;
    uint32_t  packets_dropped_bad;
} NetUdp;

typedef struct NetCliOptions {
    int      mode;                  /* NET_MODE_OFFLINE / HOST / JOIN */
    uint16_t listen_port;           /* --host <port> */
    char     join_ip[64];           /* --join <ip:port> */
    uint16_t join_port;
    int      input_delay;           /* --delay <frames>, -1 if unspecified */
    int      rollback_window;       /* --rollback <frames>, -1 if unspecified */
    char     lobby_name[NET_NAME_LEN]; /* --lan-host <name> */
    int      max_players;           /* --max-players <2..8>, -1 if unspecified */
} NetCliOptions;

/* WinSock2 reference-counted initialization */
int      net_udp_wsa_init(void);
void     net_udp_wsa_shutdown(void);
uint32_t net_udp_now_ms(void);

/* Socket lifecycle & addressing */
int      net_udp_open(NetUdp *net, uint16_t bind_port, int is_host);
int      net_udp_open_discovery(NetUdp *disc, uint16_t port);
void     net_udp_close(NetUdp *net);
uint16_t net_udp_get_local_port(const NetUdp *net);
int      net_udp_set_peer(NetUdp *net, const char *ipv4, uint16_t port);
void     net_udp_configure_lobby(NetUdp *net, const char *lobby_name, const char *player_name,
                                 int max_players, int track_index);
int      net_udp_active_peer_count(const NetUdp *net);

/* Raw packet encode/decode (exported for unit tests & custom relays) */
size_t net_encode_packet(const NetPacket *pkt, uint8_t *dst, size_t cap);
int    net_decode_packet(const uint8_t *src, size_t len, NetPacket *out);

/* Sending helpers */
int net_udp_send_to(NetUdp *net, uint32_t ip_net, uint16_t port_net, const NetPacket *pkt);
int net_udp_send_packet(NetUdp *net, const NetPacket *pkt);
int net_udp_send_hello(NetUdp *net, uint8_t rollback_window, uint8_t input_delay);
int net_udp_send_hello_ack(NetUdp *net, uint32_t nonce, uint32_t seed,
                           uint8_t rollback_window, uint8_t input_delay);
int net_udp_send_inputs(NetUdp *net, const RBSession *rb, int32_t end_frame);
int net_udp_send_frame_bundle(NetUdp *net, const RBSession *rb, int32_t end_frame);
int net_udp_send_checksum(NetUdp *net, int32_t frame, uint32_t checksum);
int net_udp_send_ping(NetUdp *net, uint32_t now_ms);
int net_udp_send_pong(NetUdp *net, uint32_t echo_timestamp_ms);
int net_udp_send_disconnect(NetUdp *net, uint32_t reason);

/* LAN Lobby & Discovery helpers */
int  net_udp_send_beacon(NetUdp *disc, const NetLobbyBeacon *beacon, uint16_t port);
int  net_udp_send_beacon_to(NetUdp *disc, const NetLobbyBeacon *beacon, const char *ipv4, uint16_t port);
int  net_udp_poll_beacons(NetUdp *disc, NetLobbyList *list, uint32_t now_ms);
void net_lobby_list_prune(NetLobbyList *list, uint32_t now_ms, uint32_t max_age_ms);
int  net_udp_send_lobby_join(NetUdp *net, const char *player_name);
int  net_udp_send_lobby_ready(NetUdp *net, int ready);
int  net_udp_send_lobby_state(NetUdp *net);
int  net_udp_send_match_start(NetUdp *net, uint32_t seed, int track_index,
                              uint8_t rollback_window, uint8_t input_delay);

/* Stage playlist & Grand Prix scoring helpers (deterministic across all peers) */
void net_clamp_player_name(const char *src, char dst[NET_NAME_LEN]);
void net_build_stage_playlist(int match_mode, int selected_track, int requested_count,
                              uint32_t seed, uint8_t out_playlist[NET_STAGE_COUNT],
                              int *out_count);
int  net_gp_points_for_place(int place_1based);

/* Non-blocking receive (returns 1 if a valid packet was decoded, 0 if no data, <0 on error) */
int net_udp_poll(NetUdp *net, NetPacket *out_pkt);

/* High-level session pump: handles lobby, 2P P2P, and 8P host-relay packets.
 * rb may be NULL while still in the lobby prior to MATCH_START. */
int net_udp_pump_session(NetUdp *net, RBSession *rb, uint32_t now_ms, int *out_desync);

/* CLI helper parser: supports --host <port>, --join <ip:port>, --delay <frames>,
 * --rollback <frames>, --lan-host <name>, --max-players <2..8> */
int net_parse_cli(int argc, const char *const *argv, NetCliOptions *out, char *err_buf, size_t err_cap);

#ifdef __cplusplus
}
#endif

#endif /* NET_UDP_H */
