#ifndef NET_UDP_H
#define NET_UDP_H

#include "rollback.h"

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define NET_WIRE_MAGIC        0x5452u /* "TR" */
#define NET_WIRE_VERSION      1u
#define NET_HEADER_SIZE       8u
#define NET_MAX_PACKET_SIZE   128u

/* Wire packet types */
#define NET_PKT_HELLO         1u
#define NET_PKT_HELLO_ACK     2u
#define NET_PKT_INPUT         3u
#define NET_PKT_CHECKSUM      4u
#define NET_PKT_PING          5u
#define NET_PKT_PONG          6u
#define NET_PKT_DISCONNECT    7u

/* Connection states */
#define NET_STATE_IDLE         0
#define NET_STATE_CONNECTING   1
#define NET_STATE_CONNECTED    2
#define NET_STATE_DISCONNECTED 3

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
            uint8_t  count; /* 0..RB_REDUNDANT_INPUTS */
            RBInput  inputs[RB_REDUNDANT_INPUTS];
        } input;
        struct {
            int32_t  frame;
            uint32_t checksum;
        } checksum;
        struct {
            uint32_t timestamp_ms;
        } ping;
        struct {
            uint32_t reason;
        } disconnect;
    } body;
} NetPacket;

typedef struct NetUdp {
    uintptr_t sock;          /* SOCKET stored as uintptr_t to keep header free of winsock2.h */
    uint16_t  local_port;
    uint32_t  peer_ip_net;   /* network byte order */
    uint16_t  peer_port_net; /* network byte order */
    int       has_peer;

    int       is_host;
    int       state;
    uint32_t  session_id;
    uint32_t  nonce;
    uint32_t  match_seed;
    uint32_t  tx_seq;
    uint32_t  rx_highest_seq;
    uint32_t  last_disconnect_reason;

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
    int      mode;            /* NET_MODE_OFFLINE / HOST / JOIN */
    uint16_t listen_port;     /* --host <port> */
    char     join_ip[64];     /* --join <ip:port> */
    uint16_t join_port;
    int      input_delay;     /* --delay <frames>, -1 if unspecified */
    int      rollback_window; /* --rollback <frames>, -1 if unspecified */
} NetCliOptions;

/* WinSock2 reference-counted initialization */
int      net_udp_wsa_init(void);
void     net_udp_wsa_shutdown(void);
uint32_t net_udp_now_ms(void);

/* Socket lifecycle & addressing */
int      net_udp_open(NetUdp *net, uint16_t bind_port, int is_host);
void     net_udp_close(NetUdp *net);
uint16_t net_udp_get_local_port(const NetUdp *net);
int      net_udp_set_peer(NetUdp *net, const char *ipv4, uint16_t port);

/* Raw packet encode/decode (exported for unit tests & custom relays) */
size_t net_encode_packet(const NetPacket *pkt, uint8_t *dst, size_t cap);
int    net_decode_packet(const uint8_t *src, size_t len, NetPacket *out);

/* Sending helpers */
int net_udp_send_packet(NetUdp *net, const NetPacket *pkt);
int net_udp_send_hello(NetUdp *net, uint8_t rollback_window, uint8_t input_delay);
int net_udp_send_hello_ack(NetUdp *net, uint32_t nonce, uint32_t seed,
                           uint8_t rollback_window, uint8_t input_delay);
int net_udp_send_inputs(NetUdp *net, const RBSession *rb, int32_t end_frame);
int net_udp_send_checksum(NetUdp *net, int32_t frame, uint32_t checksum);
int net_udp_send_ping(NetUdp *net, uint32_t now_ms);
int net_udp_send_pong(NetUdp *net, uint32_t echo_timestamp_ms);
int net_udp_send_disconnect(NetUdp *net, uint32_t reason);

/* Non-blocking receive (returns 1 if a valid packet was decoded, 0 if no data, <0 on error) */
int net_udp_poll(NetUdp *net, NetPacket *out_pkt);

/* High-level session pump: drains incoming packets, applies inputs/checksums/RTT, handles disconnect. */
int net_udp_pump_session(NetUdp *net, RBSession *rb, uint32_t now_ms, int *out_desync);

/* CLI helper parser: supports --host <port>, --join <ip:port>, --delay <frames>, --rollback <frames> */
int net_parse_cli(int argc, const char *const *argv, NetCliOptions *out, char *err_buf, size_t err_cap);

#ifdef __cplusplus
}
#endif

#endif /* NET_UDP_H */
