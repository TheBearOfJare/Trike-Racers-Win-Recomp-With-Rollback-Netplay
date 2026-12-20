#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include "net_udp.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _MSC_VER
#pragma comment(lib, "ws2_32.lib")
#endif

static LONG g_wsa_refcount = 0;

/* -------------------------------------------------------------------------- */
/* Endian-safe serialization helpers                                          */
/* -------------------------------------------------------------------------- */

static void wr_u8(uint8_t *buf, size_t *off, uint8_t v) {
    buf[(*off)++] = v;
}

static void wr_u16(uint8_t *buf, size_t *off, uint16_t v) {
    buf[(*off)++] = (uint8_t)(v & 0xFFu);
    buf[(*off)++] = (uint8_t)((v >> 8) & 0xFFu);
}

static void wr_u32(uint8_t *buf, size_t *off, uint32_t v) {
    buf[(*off)++] = (uint8_t)(v & 0xFFu);
    buf[(*off)++] = (uint8_t)((v >> 8) & 0xFFu);
    buf[(*off)++] = (uint8_t)((v >> 16) & 0xFFu);
    buf[(*off)++] = (uint8_t)((v >> 24) & 0xFFu);
}

static void wr_f32(uint8_t *buf, size_t *off, float v) {
    uint32_t bits = 0;
    memcpy(&bits, &v, sizeof(bits));
    wr_u32(buf, off, bits);
}

static uint8_t rd_u8(const uint8_t *buf, size_t *off) {
    return buf[(*off)++];
}

static uint16_t rd_u16(const uint8_t *buf, size_t *off) {
    uint16_t v = (uint16_t)buf[*off] | ((uint16_t)buf[*off + 1] << 8);
    *off += 2;
    return v;
}

static uint32_t rd_u32(const uint8_t *buf, size_t *off) {
    uint32_t v = ((uint32_t)buf[*off]) |
                 ((uint32_t)buf[*off + 1] << 8) |
                 ((uint32_t)buf[*off + 2] << 16) |
                 ((uint32_t)buf[*off + 3] << 24);
    *off += 4;
    return v;
}

static float rd_f32(const uint8_t *buf, size_t *off) {
    uint32_t bits = rd_u32(buf, off);
    float v = 0.0f;
    memcpy(&v, &bits, sizeof(v));
    return v;
}

/* -------------------------------------------------------------------------- */
/* WinSock2 init & clock                                                      */
/* -------------------------------------------------------------------------- */

int net_udp_wsa_init(void) {
    if (g_wsa_refcount == 0) {
        WSADATA wsa;
        if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
            return NET_ERR_WSA;
        }
    }
    g_wsa_refcount++;
    return NET_OK;
}

void net_udp_wsa_shutdown(void) {
    if (g_wsa_refcount <= 0) {
        return;
    }
    g_wsa_refcount--;
    if (g_wsa_refcount == 0) {
        WSACleanup();
    }
}

uint32_t net_udp_now_ms(void) {
    static LARGE_INTEGER freq = { { 0, 0 } };
    LARGE_INTEGER counter;
    if (freq.QuadPart == 0) {
        QueryPerformanceFrequency(&freq);
    }
    QueryPerformanceCounter(&counter);
    return (uint32_t)((counter.QuadPart * 1000LL) / freq.QuadPart);
}

/* -------------------------------------------------------------------------- */
/* Wire encoding / decoding                                                   */
/* -------------------------------------------------------------------------- */

size_t net_encode_packet(const NetPacket *pkt, uint8_t *dst, size_t cap) {
    size_t off = 0;
    uint8_t i;

    if (!pkt || !dst || cap < NET_HEADER_SIZE) {
        return 0;
    }

    wr_u16(dst, &off, NET_WIRE_MAGIC);
    wr_u8(dst, &off, NET_WIRE_VERSION);
    wr_u8(dst, &off, pkt->type);
    wr_u32(dst, &off, pkt->session_id);

    switch (pkt->type) {
    case NET_PKT_HELLO:
        if (cap < off + 6) return 0;
        wr_u32(dst, &off, pkt->body.hello.nonce);
        wr_u8(dst, &off, pkt->body.hello.rollback_window);
        wr_u8(dst, &off, pkt->body.hello.input_delay);
        break;

    case NET_PKT_HELLO_ACK:
        if (cap < off + 11) return 0;
        wr_u32(dst, &off, pkt->body.hello_ack.nonce);
        wr_u32(dst, &off, pkt->body.hello_ack.seed);
        wr_u8(dst, &off, pkt->body.hello_ack.player_slot);
        wr_u8(dst, &off, pkt->body.hello_ack.rollback_window);
        wr_u8(dst, &off, pkt->body.hello_ack.input_delay);
        break;

    case NET_PKT_INPUT: {
        uint8_t count = pkt->body.input.count;
        if (count > RB_REDUNDANT_INPUTS) {
            return 0;
        }
        if (cap < off + 21 + (size_t)count * 4u) return 0;
        wr_u32(dst, &off, pkt->body.input.seq);
        wr_u32(dst, &off, (uint32_t)pkt->body.input.current_frame);
        wr_u32(dst, &off, (uint32_t)pkt->body.input.remote_ack_frame);
        wr_u32(dst, &off, (uint32_t)pkt->body.input.start_frame);
        wr_f32(dst, &off, pkt->body.input.frame_advantage);
        wr_u8(dst, &off, count);
        for (i = 0; i < count; ++i) {
            rb_input_pack(pkt->body.input.inputs[i], dst + off);
            off += 4;
        }
        break;
    }

    case NET_PKT_CHECKSUM:
        if (cap < off + 8) return 0;
        wr_u32(dst, &off, (uint32_t)pkt->body.checksum.frame);
        wr_u32(dst, &off, pkt->body.checksum.checksum);
        break;

    case NET_PKT_PING:
    case NET_PKT_PONG:
        if (cap < off + 4) return 0;
        wr_u32(dst, &off, pkt->body.ping.timestamp_ms);
        break;

    case NET_PKT_DISCONNECT:
        if (cap < off + 4) return 0;
        wr_u32(dst, &off, pkt->body.disconnect.reason);
        break;

    default:
        return 0;
    }

    return off;
}

int net_decode_packet(const uint8_t *src, size_t len, NetPacket *out) {
    size_t off = 0;
    uint16_t magic;
    uint8_t ver;
    uint8_t type;
    uint8_t i;

    if (!src || !out || len < NET_HEADER_SIZE) {
        return NET_ERR_BAD_PACKET;
    }
    memset(out, 0, sizeof(*out));

    magic = rd_u16(src, &off);
    ver   = rd_u8(src, &off);
    type  = rd_u8(src, &off);
    if (magic != NET_WIRE_MAGIC || ver != NET_WIRE_VERSION) {
        return NET_ERR_BAD_PACKET;
    }

    out->version    = ver;
    out->type       = type;
    out->session_id = rd_u32(src, &off);

    switch (type) {
    case NET_PKT_HELLO:
        if (len < off + 6) return NET_ERR_BAD_PACKET;
        out->body.hello.nonce           = rd_u32(src, &off);
        out->body.hello.rollback_window = rd_u8(src, &off);
        out->body.hello.input_delay     = rd_u8(src, &off);
        break;

    case NET_PKT_HELLO_ACK:
        if (len < off + 11) return NET_ERR_BAD_PACKET;
        out->body.hello_ack.nonce           = rd_u32(src, &off);
        out->body.hello_ack.seed            = rd_u32(src, &off);
        out->body.hello_ack.player_slot     = rd_u8(src, &off);
        out->body.hello_ack.rollback_window = rd_u8(src, &off);
        out->body.hello_ack.input_delay     = rd_u8(src, &off);
        break;

    case NET_PKT_INPUT: {
        uint8_t count;
        if (len < off + 21) return NET_ERR_BAD_PACKET;
        out->body.input.seq              = rd_u32(src, &off);
        out->body.input.current_frame    = (int32_t)rd_u32(src, &off);
        out->body.input.remote_ack_frame = (int32_t)rd_u32(src, &off);
        out->body.input.start_frame      = (int32_t)rd_u32(src, &off);
        out->body.input.frame_advantage  = rd_f32(src, &off);
        count = rd_u8(src, &off);
        if (count > RB_REDUNDANT_INPUTS || len < off + (size_t)count * 4u) {
            return NET_ERR_BAD_PACKET;
        }
        out->body.input.count = count;
        for (i = 0; i < count; ++i) {
            out->body.input.inputs[i] = rb_input_unpack(src + off);
            off += 4;
        }
        break;
    }

    case NET_PKT_CHECKSUM:
        if (len < off + 8) return NET_ERR_BAD_PACKET;
        out->body.checksum.frame    = (int32_t)rd_u32(src, &off);
        out->body.checksum.checksum = rd_u32(src, &off);
        break;

    case NET_PKT_PING:
    case NET_PKT_PONG:
        if (len < off + 4) return NET_ERR_BAD_PACKET;
        out->body.ping.timestamp_ms = rd_u32(src, &off);
        break;

    case NET_PKT_DISCONNECT:
        if (len < off + 4) return NET_ERR_BAD_PACKET;
        out->body.disconnect.reason = rd_u32(src, &off);
        break;

    default:
        return NET_ERR_BAD_PACKET;
    }

    return NET_OK;
}

/* -------------------------------------------------------------------------- */
/* Socket lifecycle                                                           */
/* -------------------------------------------------------------------------- */

int net_udp_open(NetUdp *net, uint16_t bind_port, int is_host) {
    SOCKET s;
    struct sockaddr_in addr;
    int addr_len;
    u_long nonblocking = 1;

    if (!net) {
        return NET_ERR_INVALID;
    }
    memset(net, 0, sizeof(*net));
    net->sock = (uintptr_t)INVALID_SOCKET;
    net->last_sent_checksum_frame = -1;

    if (net_udp_wsa_init() != NET_OK) {
        return NET_ERR_WSA;
    }

    s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) {
        net_udp_wsa_shutdown();
        return NET_ERR_SOCKET;
    }

    if (ioctlsocket(s, FIONBIO, &nonblocking) != 0) {
        closesocket(s);
        net_udp_wsa_shutdown();
        return NET_ERR_SOCKET;
    }

    memset(&addr, 0, sizeof(addr));
    addr.sin_family      = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port        = htons(bind_port);

    if (bind(s, (struct sockaddr *)&addr, sizeof(addr)) == SOCKET_ERROR) {
        closesocket(s);
        net_udp_wsa_shutdown();
        return NET_ERR_SOCKET;
    }

    addr_len = (int)sizeof(addr);
    if (getsockname(s, (struct sockaddr *)&addr, &addr_len) == 0) {
        net->local_port = ntohs(addr.sin_port);
    }

    net->sock    = (uintptr_t)s;
    net->is_host = is_host ? 1 : 0;
    net->state   = is_host ? NET_STATE_IDLE : NET_STATE_CONNECTING;
    net->nonce   = net_udp_now_ms() ^ ((uint32_t)net->local_port << 16) ^ 0xA5A55A5Au;
    return NET_OK;
}

void net_udp_close(NetUdp *net) {
    SOCKET s;
    if (!net) {
        return;
    }
    s = (SOCKET)net->sock;
    if (s != INVALID_SOCKET && s != 0) {
        closesocket(s);
        net_udp_wsa_shutdown();
    }
    net->sock  = (uintptr_t)INVALID_SOCKET;
    net->state = NET_STATE_DISCONNECTED;
}

uint16_t net_udp_get_local_port(const NetUdp *net) {
    return net ? net->local_port : 0;
}

int net_udp_set_peer(NetUdp *net, const char *ipv4, uint16_t port) {
    struct in_addr addr;
    if (!net || !ipv4 || port == 0) {
        return NET_ERR_INVALID;
    }
    if (inet_pton(AF_INET, ipv4, &addr) != 1) {
        return NET_ERR_INVALID;
    }
    net->peer_ip_net   = addr.s_addr;
    net->peer_port_net = htons(port);
    net->has_peer      = 1;
    return NET_OK;
}

/* -------------------------------------------------------------------------- */
/* Sending helpers                                                            */
/* -------------------------------------------------------------------------- */

int net_udp_send_packet(NetUdp *net, const NetPacket *pkt) {
    uint8_t buf[NET_MAX_PACKET_SIZE];
    size_t len;
    struct sockaddr_in to;
    int sent;

    if (!net || !pkt) {
        return NET_ERR_INVALID;
    }
    if (!net->has_peer) {
        return NET_ERR_NO_PEER;
    }
    len = net_encode_packet(pkt, buf, sizeof(buf));
    if (len == 0) {
        return NET_ERR_INVALID;
    }

    memset(&to, 0, sizeof(to));
    to.sin_family      = AF_INET;
    to.sin_addr.s_addr = net->peer_ip_net;
    to.sin_port        = net->peer_port_net;

    sent = sendto((SOCKET)net->sock, (const char *)buf, (int)len, 0,
                  (struct sockaddr *)&to, (int)sizeof(to));
    if (sent == SOCKET_ERROR) {
        return NET_ERR_SEND;
    }
    net->packets_sent++;
    net->last_tx_ms = net_udp_now_ms();
    return NET_OK;
}

int net_udp_send_hello(NetUdp *net, uint8_t rollback_window, uint8_t input_delay) {
    NetPacket pkt;
    memset(&pkt, 0, sizeof(pkt));
    pkt.type                       = NET_PKT_HELLO;
    pkt.session_id                 = net->session_id;
    pkt.body.hello.nonce           = net->nonce;
    pkt.body.hello.rollback_window = rollback_window;
    pkt.body.hello.input_delay     = input_delay;
    net->state = NET_STATE_CONNECTING;
    return net_udp_send_packet(net, &pkt);
}

int net_udp_send_hello_ack(NetUdp *net, uint32_t nonce, uint32_t seed,
                           uint8_t rollback_window, uint8_t input_delay) {
    NetPacket pkt;
    memset(&pkt, 0, sizeof(pkt));
    pkt.type                           = NET_PKT_HELLO_ACK;
    pkt.session_id                     = net->session_id;
    pkt.body.hello_ack.nonce           = nonce;
    pkt.body.hello_ack.seed            = seed;
    pkt.body.hello_ack.player_slot     = 1;
    pkt.body.hello_ack.rollback_window = rollback_window;
    pkt.body.hello_ack.input_delay     = input_delay;
    return net_udp_send_packet(net, &pkt);
}

int net_udp_send_inputs(NetUdp *net, const RBSession *rb, int32_t end_frame) {
    NetPacket pkt;
    int32_t start_frame = 0;
    int count = 0;
    int rc;

    if (!net || !rb) {
        return NET_ERR_INVALID;
    }
    memset(&pkt, 0, sizeof(pkt));
    rc = rb_get_local_input_range(rb, end_frame, RB_REDUNDANT_INPUTS,
                                  &start_frame, pkt.body.input.inputs, &count);
    if (rc != RB_OK) {
        return NET_ERR_INVALID;
    }

    pkt.type                         = NET_PKT_INPUT;
    pkt.session_id                   = net->session_id;
    pkt.body.input.seq               = ++net->tx_seq;
    pkt.body.input.current_frame     = rb->current_frame;
    pkt.body.input.remote_ack_frame  = rb->remote_contiguous_frame;
    pkt.body.input.start_frame       = start_frame;
    pkt.body.input.frame_advantage   = rb_get_frame_advantage(rb);
    pkt.body.input.count             = (uint8_t)count;
    return net_udp_send_packet(net, &pkt);
}

int net_udp_send_checksum(NetUdp *net, int32_t frame, uint32_t checksum) {
    NetPacket pkt;
    memset(&pkt, 0, sizeof(pkt));
    pkt.type                   = NET_PKT_CHECKSUM;
    pkt.session_id             = net->session_id;
    pkt.body.checksum.frame    = frame;
    pkt.body.checksum.checksum = checksum;
    return net_udp_send_packet(net, &pkt);
}

int net_udp_send_ping(NetUdp *net, uint32_t now_ms) {
    NetPacket pkt;
    memset(&pkt, 0, sizeof(pkt));
    pkt.type                   = NET_PKT_PING;
    pkt.session_id             = net->session_id;
    pkt.body.ping.timestamp_ms = now_ms;
    net->last_ping_ms          = now_ms;
    return net_udp_send_packet(net, &pkt);
}

int net_udp_send_pong(NetUdp *net, uint32_t echo_timestamp_ms) {
    NetPacket pkt;
    memset(&pkt, 0, sizeof(pkt));
    pkt.type                   = NET_PKT_PONG;
    pkt.session_id             = net->session_id;
    pkt.body.ping.timestamp_ms = echo_timestamp_ms;
    return net_udp_send_packet(net, &pkt);
}

int net_udp_send_disconnect(NetUdp *net, uint32_t reason) {
    NetPacket pkt;
    int rc;
    memset(&pkt, 0, sizeof(pkt));
    pkt.type                   = NET_PKT_DISCONNECT;
    pkt.session_id             = net->session_id;
    pkt.body.disconnect.reason = reason;
    rc = net_udp_send_packet(net, &pkt);
    net->state = NET_STATE_DISCONNECTED;
    return rc;
}

/* -------------------------------------------------------------------------- */
/* Receiving & session pump                                                   */
/* -------------------------------------------------------------------------- */

int net_udp_poll(NetUdp *net, NetPacket *out_pkt) {
    uint8_t buf[NET_MAX_PACKET_SIZE];
    struct sockaddr_in from;
    int from_len = (int)sizeof(from);
    int n;

    if (!net || !out_pkt) {
        return NET_ERR_INVALID;
    }

    n = recvfrom((SOCKET)net->sock, (char *)buf, (int)sizeof(buf), 0,
                 (struct sockaddr *)&from, &from_len);
    if (n == SOCKET_ERROR) {
        int err = WSAGetLastError();
        if (err == WSAEWOULDBLOCK || err == WSAECONNRESET) {
            return 0;
        }
        return NET_ERR_SOCKET;
    }
    if (n == 0) {
        return 0;
    }

    if (net_decode_packet(buf, (size_t)n, out_pkt) != NET_OK) {
        net->packets_dropped_bad++;
        return 0;
    }

    out_pkt->from_ip_host = ntohl(from.sin_addr.s_addr);
    out_pkt->from_port    = ntohs(from.sin_port);

    /* Host learns peer address on HELLO. */
    if (net->is_host && out_pkt->type == NET_PKT_HELLO && !net->has_peer) {
        net->peer_ip_net   = from.sin_addr.s_addr;
        net->peer_port_net = from.sin_port;
        net->has_peer      = 1;
    }

    net->packets_recv++;
    net->last_rx_ms = net_udp_now_ms();
    return 1;
}

int net_udp_pump_session(NetUdp *net, RBSession *rb, uint32_t now_ms, int *out_desync) {
    NetPacket pkt;
    int rc;

    if (out_desync) {
        *out_desync = 0;
    }
    if (!net || !rb) {
        return NET_ERR_INVALID;
    }

    while ((rc = net_udp_poll(net, &pkt)) > 0) {
        switch (pkt.type) {
        case NET_PKT_HELLO:
            if (net->is_host) {
                if (net->session_id == 0) {
                    net->session_id = now_ms ^ pkt.body.hello.nonce ^ 0x54523031u;
                }
                if (net->match_seed == 0) {
                    net->match_seed = 0x1234u; /* Match Blitz3D default RNG seed. */
                }
                net->state = NET_STATE_CONNECTED;
                net_udp_send_hello_ack(net, pkt.body.hello.nonce, net->match_seed,
                                       (uint8_t)rb->cfg.rollback_window,
                                       (uint8_t)rb->cfg.input_delay);
            }
            break;

        case NET_PKT_HELLO_ACK:
            if (!net->is_host && pkt.body.hello_ack.nonce == net->nonce) {
                net->session_id = pkt.session_id;
                net->match_seed = pkt.body.hello_ack.seed;
                net->state      = NET_STATE_CONNECTED;
            }
            break;

        case NET_PKT_INPUT: {
            uint8_t i;
            if (pkt.body.input.seq > net->rx_highest_seq) {
                net->rx_highest_seq = pkt.body.input.seq;
            }
            rb_update_remote_frame(rb, pkt.body.input.current_frame,
                                   pkt.body.input.frame_advantage);
            for (i = 0; i < pkt.body.input.count; ++i) {
                rb_add_remote_input(rb,
                                    pkt.body.input.start_frame + (int32_t)i,
                                    pkt.body.input.inputs[i]);
            }
            break;
        }

        case NET_PKT_CHECKSUM: {
            int crc = rb_record_remote_checksum(rb, pkt.body.checksum.frame,
                                                pkt.body.checksum.checksum);
            if (crc == RB_ERR_DESYNC && out_desync) {
                *out_desync = 1;
            }
            break;
        }

        case NET_PKT_PING:
            net_udp_send_pong(net, pkt.body.ping.timestamp_ms);
            break;

        case NET_PKT_PONG: {
            float sample = (float)(now_ms - pkt.body.ping.timestamp_ms);
            if (!net->rtt_valid) {
                net->rtt_ms    = sample;
                net->rtt_valid = 1;
            } else {
                net->rtt_ms = net->rtt_ms * 0.75f + sample * 0.25f;
            }
            break;
        }

        case NET_PKT_DISCONNECT:
            net->last_disconnect_reason = pkt.body.disconnect.reason;
            net->state = NET_STATE_DISCONNECTED;
            break;

        default:
            break;
        }
    }

    /* Send newly confirmed frame checksum if available. */
    if (net->state == NET_STATE_CONNECTED && rb->confirmed_frame > net->last_sent_checksum_frame) {
        uint32_t cs = 0;
        if (rb_get_confirmed_checksum(rb, rb->confirmed_frame, &cs) == RB_OK) {
            net_udp_send_checksum(net, rb->confirmed_frame, cs);
            net->last_sent_checksum_frame = rb->confirmed_frame;
        }
    }

    return (rc < 0) ? rc : NET_OK;
}

/* -------------------------------------------------------------------------- */
/* CLI helper parser                                                          */
/* -------------------------------------------------------------------------- */

static int parse_int_strict(const char *s, int *out) {
    char *end = NULL;
    long val;
    if (!s || !*s) {
        return 0;
    }
    val = strtol(s, &end, 10);
    if (!end || *end != '\0' || val < -1000000L || val > 1000000L) {
        return 0;
    }
    *out = (int)val;
    return 1;
}

static void set_err(char *err_buf, size_t err_cap, const char *msg) {
    if (err_buf && err_cap > 0) {
        strncpy_s(err_buf, err_cap, msg, _TRUNCATE);
    }
}

int net_parse_cli(int argc, const char *const *argv, NetCliOptions *out, char *err_buf, size_t err_cap) {
    int i;
    if (!out) {
        return NET_ERR_INVALID;
    }
    memset(out, 0, sizeof(*out));
    out->mode            = NET_MODE_OFFLINE;
    out->input_delay     = -1;
    out->rollback_window = -1;
    if (err_buf && err_cap > 0) {
        err_buf[0] = '\0';
    }

    for (i = 1; i < argc; ++i) {
        const char *arg = argv[i];
        if (!arg) {
            continue;
        }
        if (strcmp(arg, "--host") == 0) {
            int port = 0;
            if (i + 1 >= argc || !parse_int_strict(argv[++i], &port) || port <= 0 || port > 65535) {
                set_err(err_buf, err_cap, "Invalid --host <port> (expected 1..65535)");
                return NET_ERR_INVALID;
            }
            if (out->mode == NET_MODE_JOIN) {
                set_err(err_buf, err_cap, "Cannot combine --host and --join");
                return NET_ERR_INVALID;
            }
            out->mode        = NET_MODE_HOST;
            out->listen_port = (uint16_t)port;
        } else if (strcmp(arg, "--join") == 0) {
            const char *spec;
            const char *colon;
            size_t ip_len;
            int port = 0;
            struct in_addr dummy;

            if (i + 1 >= argc) {
                set_err(err_buf, err_cap, "Missing argument for --join <ip:port>");
                return NET_ERR_INVALID;
            }
            spec  = argv[++i];
            colon = strrchr(spec, ':');
            if (!colon || colon == spec || *(colon + 1) == '\0') {
                set_err(err_buf, err_cap, "Invalid --join <ip:port> format");
                return NET_ERR_INVALID;
            }
            ip_len = (size_t)(colon - spec);
            if (ip_len >= sizeof(out->join_ip)) {
                set_err(err_buf, err_cap, "IP string too long in --join");
                return NET_ERR_INVALID;
            }
            memcpy(out->join_ip, spec, ip_len);
            out->join_ip[ip_len] = '\0';
            if (inet_pton(AF_INET, out->join_ip, &dummy) != 1) {
                set_err(err_buf, err_cap, "Invalid IPv4 address in --join");
                return NET_ERR_INVALID;
            }
            if (!parse_int_strict(colon + 1, &port) || port <= 0 || port > 65535) {
                set_err(err_buf, err_cap, "Invalid port in --join <ip:port> (expected 1..65535)");
                return NET_ERR_INVALID;
            }
            if (out->mode == NET_MODE_HOST) {
                set_err(err_buf, err_cap, "Cannot combine --host and --join");
                return NET_ERR_INVALID;
            }
            out->mode      = NET_MODE_JOIN;
            out->join_port = (uint16_t)port;
        } else if (strcmp(arg, "--delay") == 0) {
            int delay = 0;
            if (i + 1 >= argc || !parse_int_strict(argv[++i], &delay) ||
                delay < 0 || delay > RB_MAX_INPUT_DELAY) {
                set_err(err_buf, err_cap, "Invalid --delay <frames> (expected 0..6)");
                return NET_ERR_INVALID;
            }
            out->input_delay = delay;
        } else if (strcmp(arg, "--rollback") == 0) {
            int win = 0;
            if (i + 1 >= argc || !parse_int_strict(argv[++i], &win) ||
                win < 1 || win > RB_MAX_ROLLBACK) {
                set_err(err_buf, err_cap, "Invalid --rollback <frames> (expected 1..12)");
                return NET_ERR_INVALID;
            }
            out->rollback_window = win;
        }
    }

    return NET_OK;
}
