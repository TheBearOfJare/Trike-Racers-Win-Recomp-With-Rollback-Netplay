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

static void wr_str(uint8_t *buf, size_t *off, const char *s, size_t n) {
    size_t len = 0;
    if (s) {
        len = strnlen(s, n - 1u);
        memcpy(buf + *off, s, len);
    }
    memset(buf + *off + len, 0, n - len);
    *off += n;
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

static void rd_str(const uint8_t *buf, size_t *off, char *dst, size_t n) {
    memcpy(dst, buf + *off, n);
    dst[n - 1u] = '\0';
    *off += n;
}

static void copy_name(char dst[NET_NAME_LEN], const char *src) {
    if (!src) {
        dst[0] = '\0';
        return;
    }
    strncpy_s(dst, NET_NAME_LEN, src, _TRUNCATE);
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
    uint8_t p;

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
        if (count > RB_REDUNDANT_INPUTS) return 0;
        if (cap < off + 22 + (size_t)count * 4u) return 0;
        wr_u32(dst, &off, pkt->body.input.seq);
        wr_u32(dst, &off, (uint32_t)pkt->body.input.current_frame);
        wr_u32(dst, &off, (uint32_t)pkt->body.input.remote_ack_frame);
        wr_u32(dst, &off, (uint32_t)pkt->body.input.start_frame);
        wr_f32(dst, &off, pkt->body.input.frame_advantage);
        wr_u8(dst, &off, pkt->body.input.player_slot);
        wr_u8(dst, &off, count);
        for (i = 0; i < count; ++i) {
            rb_input_pack(pkt->body.input.inputs[i], dst + off);
            off += 4;
        }
        break;
    }

    case NET_PKT_FRAME_BUNDLE: {
        uint8_t np = pkt->body.bundle.num_players;
        uint8_t count = pkt->body.bundle.count;
        if (np == 0 || np > NET_MAX_PLAYERS || count > RB_REDUNDANT_INPUTS) return 0;
        if (cap < off + 18 + (size_t)count * (1u + (size_t)np * 4u)) return 0;
        wr_u32(dst, &off, pkt->body.bundle.seq);
        wr_u32(dst, &off, (uint32_t)pkt->body.bundle.current_frame);
        wr_u32(dst, &off, (uint32_t)pkt->body.bundle.start_frame);
        wr_f32(dst, &off, pkt->body.bundle.frame_advantage);
        wr_u8(dst, &off, np);
        wr_u8(dst, &off, count);
        for (i = 0; i < count; ++i) {
            wr_u8(dst, &off, pkt->body.bundle.confirmed_mask[i]);
            for (p = 0; p < np; ++p) {
                rb_input_pack(pkt->body.bundle.inputs[i][p], dst + off);
                off += 4;
            }
        }
        break;
    }

    case NET_PKT_CHECKSUM:
        if (cap < off + 9) return 0;
        wr_u32(dst, &off, (uint32_t)pkt->body.checksum.frame);
        wr_u32(dst, &off, pkt->body.checksum.checksum);
        wr_u8(dst, &off, pkt->body.checksum.player_slot);
        break;

    case NET_PKT_PING:
    case NET_PKT_PONG:
        if (cap < off + 4) return 0;
        wr_u32(dst, &off, pkt->body.ping.timestamp_ms);
        break;

    case NET_PKT_DISCONNECT:
        if (cap < off + 5) return 0;
        wr_u32(dst, &off, pkt->body.disconnect.reason);
        wr_u8(dst, &off, pkt->body.disconnect.player_slot);
        break;

    case NET_PKT_BEACON:
        if (cap < off + NET_NAME_LEN * 2u + 6u) return 0;
        wr_str(dst, &off, pkt->body.beacon.lobby_name, NET_NAME_LEN);
        wr_str(dst, &off, pkt->body.beacon.host_name, NET_NAME_LEN);
        wr_u16(dst, &off, pkt->body.beacon.game_port);
        wr_u8(dst, &off, pkt->body.beacon.track_index);
        wr_u8(dst, &off, pkt->body.beacon.player_count);
        wr_u8(dst, &off, pkt->body.beacon.max_players);
        wr_u8(dst, &off, pkt->body.beacon.in_race);
        break;

    case NET_PKT_LOBBY_JOIN:
        if (cap < off + 4u + NET_NAME_LEN) return 0;
        wr_u32(dst, &off, pkt->body.lobby_join.nonce);
        wr_str(dst, &off, pkt->body.lobby_join.player_name, NET_NAME_LEN);
        break;

    case NET_PKT_LOBBY_STATE:
        if (cap < off + NET_NAME_LEN + 8u + NET_MAX_PLAYERS * (2u + NET_NAME_LEN)) return 0;
        wr_str(dst, &off, pkt->body.lobby_state.lobby_name, NET_NAME_LEN);
        wr_u8(dst, &off, pkt->body.lobby_state.track_index);
        wr_u8(dst, &off, pkt->body.lobby_state.num_players);
        wr_u8(dst, &off, pkt->body.lobby_state.max_players);
        wr_u8(dst, &off, pkt->body.lobby_state.in_race);
        wr_u8(dst, &off, pkt->body.lobby_state.assigned_slot);
        wr_u8(dst, &off, pkt->body.lobby_state.phase);
        wr_u8(dst, &off, pkt->body.lobby_state.match_mode);
        wr_u8(dst, &off, pkt->body.lobby_state.stage_count);
        for (p = 0; p < NET_MAX_PLAYERS; ++p) {
            wr_u8(dst, &off, pkt->body.lobby_state.slots[p].active);
            wr_u8(dst, &off, pkt->body.lobby_state.slots[p].ready);
            wr_str(dst, &off, pkt->body.lobby_state.slots[p].name, NET_NAME_LEN);
        }
        break;

    case NET_PKT_LOBBY_READY:
        if (cap < off + 2u + NET_NAME_LEN) return 0;
        wr_u8(dst, &off, pkt->body.lobby_ready.player_slot);
        wr_u8(dst, &off, pkt->body.lobby_ready.ready);
        wr_str(dst, &off, pkt->body.lobby_ready.player_name, NET_NAME_LEN);
        break;

    case NET_PKT_MATCH_START:
        if (cap < off + 11u) return 0;
        wr_u32(dst, &off, pkt->body.match_start.match_seed);
        wr_u8(dst, &off, pkt->body.match_start.track_index);
        wr_u8(dst, &off, pkt->body.match_start.num_players);
        wr_u8(dst, &off, pkt->body.match_start.assigned_slot);
        wr_u8(dst, &off, pkt->body.match_start.rollback_window);
        wr_u8(dst, &off, pkt->body.match_start.input_delay);
        wr_u8(dst, &off, pkt->body.match_start.match_mode);
        wr_u8(dst, &off, pkt->body.match_start.stage_count);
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
    uint8_t p;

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
        if (len < off + 22) return NET_ERR_BAD_PACKET;
        out->body.input.seq              = rd_u32(src, &off);
        out->body.input.current_frame    = (int32_t)rd_u32(src, &off);
        out->body.input.remote_ack_frame = (int32_t)rd_u32(src, &off);
        out->body.input.start_frame      = (int32_t)rd_u32(src, &off);
        out->body.input.frame_advantage  = rd_f32(src, &off);
        out->body.input.player_slot      = rd_u8(src, &off);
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

    case NET_PKT_FRAME_BUNDLE: {
        uint8_t np;
        uint8_t count;
        if (len < off + 18) return NET_ERR_BAD_PACKET;
        out->body.bundle.seq             = rd_u32(src, &off);
        out->body.bundle.current_frame   = (int32_t)rd_u32(src, &off);
        out->body.bundle.start_frame     = (int32_t)rd_u32(src, &off);
        out->body.bundle.frame_advantage = rd_f32(src, &off);
        np    = rd_u8(src, &off);
        count = rd_u8(src, &off);
        if (np == 0 || np > NET_MAX_PLAYERS || count > RB_REDUNDANT_INPUTS ||
            len < off + (size_t)count * (1u + (size_t)np * 4u)) {
            return NET_ERR_BAD_PACKET;
        }
        out->body.bundle.num_players = np;
        out->body.bundle.count       = count;
        for (i = 0; i < count; ++i) {
            out->body.bundle.confirmed_mask[i] = rd_u8(src, &off);
            for (p = 0; p < np; ++p) {
                out->body.bundle.inputs[i][p] = rb_input_unpack(src + off);
                off += 4;
            }
        }
        break;
    }

    case NET_PKT_CHECKSUM:
        if (len < off + 9) return NET_ERR_BAD_PACKET;
        out->body.checksum.frame       = (int32_t)rd_u32(src, &off);
        out->body.checksum.checksum    = rd_u32(src, &off);
        out->body.checksum.player_slot = rd_u8(src, &off);
        break;

    case NET_PKT_PING:
    case NET_PKT_PONG:
        if (len < off + 4) return NET_ERR_BAD_PACKET;
        out->body.ping.timestamp_ms = rd_u32(src, &off);
        break;

    case NET_PKT_DISCONNECT:
        if (len < off + 5) return NET_ERR_BAD_PACKET;
        out->body.disconnect.reason      = rd_u32(src, &off);
        out->body.disconnect.player_slot = rd_u8(src, &off);
        break;

    case NET_PKT_BEACON:
        if (len < off + NET_NAME_LEN * 2u + 6u) return NET_ERR_BAD_PACKET;
        rd_str(src, &off, out->body.beacon.lobby_name, NET_NAME_LEN);
        rd_str(src, &off, out->body.beacon.host_name, NET_NAME_LEN);
        out->body.beacon.game_port    = rd_u16(src, &off);
        out->body.beacon.track_index  = rd_u8(src, &off);
        out->body.beacon.player_count = rd_u8(src, &off);
        out->body.beacon.max_players  = rd_u8(src, &off);
        out->body.beacon.in_race      = rd_u8(src, &off);
        break;

    case NET_PKT_LOBBY_JOIN:
        if (len < off + 4u + NET_NAME_LEN) return NET_ERR_BAD_PACKET;
        out->body.lobby_join.nonce = rd_u32(src, &off);
        rd_str(src, &off, out->body.lobby_join.player_name, NET_NAME_LEN);
        break;

    case NET_PKT_LOBBY_STATE:
        if (len < off + NET_NAME_LEN + 8u + NET_MAX_PLAYERS * (2u + NET_NAME_LEN)) {
            return NET_ERR_BAD_PACKET;
        }
        rd_str(src, &off, out->body.lobby_state.lobby_name, NET_NAME_LEN);
        out->body.lobby_state.track_index   = rd_u8(src, &off);
        out->body.lobby_state.num_players   = rd_u8(src, &off);
        out->body.lobby_state.max_players   = rd_u8(src, &off);
        out->body.lobby_state.in_race       = rd_u8(src, &off);
        out->body.lobby_state.assigned_slot = rd_u8(src, &off);
        out->body.lobby_state.phase         = rd_u8(src, &off);
        out->body.lobby_state.match_mode    = rd_u8(src, &off);
        out->body.lobby_state.stage_count   = rd_u8(src, &off);
        for (p = 0; p < NET_MAX_PLAYERS; ++p) {
            out->body.lobby_state.slots[p].active = rd_u8(src, &off);
            out->body.lobby_state.slots[p].ready  = rd_u8(src, &off);
            rd_str(src, &off, out->body.lobby_state.slots[p].name, NET_NAME_LEN);
        }
        break;

    case NET_PKT_LOBBY_READY:
        if (len < off + 2u + NET_NAME_LEN) return NET_ERR_BAD_PACKET;
        out->body.lobby_ready.player_slot = rd_u8(src, &off);
        out->body.lobby_ready.ready       = rd_u8(src, &off);
        rd_str(src, &off, out->body.lobby_ready.player_name, NET_NAME_LEN);
        break;

    case NET_PKT_MATCH_START:
        if (len < off + 11u) return NET_ERR_BAD_PACKET;
        out->body.match_start.match_seed      = rd_u32(src, &off);
        out->body.match_start.track_index     = rd_u8(src, &off);
        out->body.match_start.num_players     = rd_u8(src, &off);
        out->body.match_start.assigned_slot   = rd_u8(src, &off);
        out->body.match_start.rollback_window = rd_u8(src, &off);
        out->body.match_start.input_delay     = rd_u8(src, &off);
        out->body.match_start.match_mode      = rd_u8(src, &off);
        out->body.match_start.stage_count     = rd_u8(src, &off);
        break;

    default:
        return NET_ERR_BAD_PACKET;
    }

    return NET_OK;
}

/* -------------------------------------------------------------------------- */
/* Socket lifecycle                                                           */
/* -------------------------------------------------------------------------- */

static int open_udp_socket(NetUdp *net, uint16_t bind_port, int is_host, int broadcast, int reuse) {
    SOCKET s;
    struct sockaddr_in addr;
    int addr_len;
    u_long nonblocking = 1;
    BOOL opt = TRUE;

    if (!net) {
        return NET_ERR_INVALID;
    }
    memset(net, 0, sizeof(*net));
    net->sock = (uintptr_t)INVALID_SOCKET;
    net->last_sent_checksum_frame = -1;
    net->max_players = (int)NET_MAX_PLAYERS;
    net->num_players = 1;
    net->local_slot  = is_host ? 0 : -1;
    copy_name(net->lobby_name, "Trike LAN");
    copy_name(net->local_name, is_host ? "Host" : "Player");

    if (net_udp_wsa_init() != NET_OK) {
        return NET_ERR_WSA;
    }

    s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) {
        net_udp_wsa_shutdown();
        return NET_ERR_SOCKET;
    }

    if (reuse) {
        setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (const char *)&opt, sizeof(opt));
    }
    if (broadcast) {
        setsockopt(s, SOL_SOCKET, SO_BROADCAST, (const char *)&opt, sizeof(opt));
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
    if (is_host) {
        net->peers[0].active = 1u;
        net->peers[0].ready  = 1u;
        copy_name(net->peers[0].name, net->local_name);
    }
    return NET_OK;
}

int net_udp_open(NetUdp *net, uint16_t bind_port, int is_host) {
    return open_udp_socket(net, bind_port, is_host, 0, 0);
}

int net_udp_open_discovery(NetUdp *disc, uint16_t port) {
    return open_udp_socket(disc, port, 0, 1, 1);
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

void net_udp_configure_lobby(NetUdp *net, const char *lobby_name, const char *player_name,
                             int max_players, int track_index) {
    if (!net) return;
    if (lobby_name && lobby_name[0]) copy_name(net->lobby_name, lobby_name);
    if (player_name && player_name[0]) {
        copy_name(net->local_name, player_name);
        if (net->is_host) {
            copy_name(net->peers[0].name, player_name);
        }
    }
    if (max_players >= 2 && max_players <= (int)NET_MAX_PLAYERS) {
        net->max_players = max_players;
    }
    if (track_index >= 0 && track_index <= 255) {
        net->track_index = track_index;
    }
}

int net_udp_active_peer_count(const NetUdp *net) {
    int count = 0;
    uint8_t p;
    if (!net) return 0;
    for (p = 0; p < NET_MAX_PLAYERS; ++p) {
        if (net->peers[p].active) count++;
    }
    return count;
}

/* -------------------------------------------------------------------------- */
/* Sending helpers                                                            */
/* -------------------------------------------------------------------------- */

int net_udp_send_to(NetUdp *net, uint32_t ip_net, uint16_t port_net, const NetPacket *pkt) {
    uint8_t buf[NET_MAX_PACKET_SIZE];
    size_t len;
    struct sockaddr_in to;
    int sent;

    if (!net || !pkt) {
        return NET_ERR_INVALID;
    }
    len = net_encode_packet(pkt, buf, sizeof(buf));
    if (len == 0) {
        return NET_ERR_INVALID;
    }

    memset(&to, 0, sizeof(to));
    to.sin_family      = AF_INET;
    to.sin_addr.s_addr = ip_net;
    to.sin_port        = port_net;

    sent = sendto((SOCKET)net->sock, (const char *)buf, (int)len, 0,
                  (struct sockaddr *)&to, (int)sizeof(to));
    if (sent == SOCKET_ERROR) {
        return NET_ERR_SEND;
    }
    net->packets_sent++;
    net->last_tx_ms = net_udp_now_ms();
    return NET_OK;
}

int net_udp_send_packet(NetUdp *net, const NetPacket *pkt) {
    if (!net || !pkt) {
        return NET_ERR_INVALID;
    }
    if (!net->has_peer) {
        return NET_ERR_NO_PEER;
    }
    return net_udp_send_to(net, net->peer_ip_net, net->peer_port_net, pkt);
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

    pkt.type                        = NET_PKT_INPUT;
    pkt.session_id                  = net->session_id;
    pkt.body.input.seq              = ++net->tx_seq;
    pkt.body.input.current_frame    = rb->current_frame;
    pkt.body.input.remote_ack_frame = rb->remote_contiguous_frame;
    pkt.body.input.start_frame      = start_frame;
    pkt.body.input.frame_advantage  = rb_get_frame_advantage(rb);
    pkt.body.input.player_slot      = (uint8_t)((rb->cfg.local_player >= 0) ? rb->cfg.local_player : 0);
    pkt.body.input.count            = (uint8_t)count;
    return net_udp_send_packet(net, &pkt);
}

int net_udp_send_frame_bundle(NetUdp *net, const RBSession *rb, int32_t end_frame) {
    NetPacket pkt;
    int np;
    int32_t start;
    int32_t f;
    int count = 0;
    int p;
    int sent_any = 0;
    int last_rc = NET_OK;

    if (!net || !rb || !net->is_host) {
        return NET_ERR_INVALID;
    }
    np = rb->num_players;
    if (np < 1 || np > (int)NET_MAX_PLAYERS) {
        return NET_ERR_INVALID;
    }
    if (end_frame < 0) {
        end_frame = rb->current_frame - 1;
    }
    if (end_frame < 0) {
        return NET_OK;
    }
    start = end_frame - (RB_REDUNDANT_INPUTS - 1);
    if (start < 0) {
        start = 0;
    }

    memset(&pkt, 0, sizeof(pkt));
    pkt.type                        = NET_PKT_FRAME_BUNDLE;
    pkt.session_id                  = net->session_id;
    pkt.body.bundle.seq             = ++net->tx_seq;
    pkt.body.bundle.current_frame   = rb->current_frame;
    pkt.body.bundle.start_frame     = start;
    pkt.body.bundle.frame_advantage = rb_get_frame_advantage(rb);
    pkt.body.bundle.num_players     = (uint8_t)np;

    for (f = start; f <= end_frame && count < RB_REDUNDANT_INPUTS; ++f) {
        uint8_t mask = 0u;
        for (p = 0; p < np; ++p) {
            const RBInputEntry *e = &rb->inputs[p][f & (RB_INPUT_RING_SIZE - 1)];
            if (e->frame == f && e->confirmed) {
                pkt.body.bundle.inputs[count][p] = e->input;
                mask |= (uint8_t)(1u << p);
            } else {
                pkt.body.bundle.inputs[count][p] = rb_input_zero();
            }
        }
        pkt.body.bundle.confirmed_mask[count] = mask;
        count++;
    }
    pkt.body.bundle.count = (uint8_t)count;

    for (p = 1; p < (int)NET_MAX_PLAYERS; ++p) {
        if (net->peers[p].active && net->peers[p].has_addr) {
            int rc = net_udp_send_to(net, net->peers[p].ip_net, net->peers[p].port_net, &pkt);
            sent_any = 1;
            if (rc != NET_OK) {
                last_rc = rc;
            }
        }
    }
    if (!sent_any && net->has_peer) {
        return net_udp_send_packet(net, &pkt);
    }
    return last_rc;
}

int net_udp_send_checksum(NetUdp *net, int32_t frame, uint32_t checksum) {
    NetPacket pkt;
    memset(&pkt, 0, sizeof(pkt));
    pkt.type                      = NET_PKT_CHECKSUM;
    pkt.session_id                = net->session_id;
    pkt.body.checksum.frame       = frame;
    pkt.body.checksum.checksum    = checksum;
    pkt.body.checksum.player_slot = (uint8_t)((net->local_slot >= 0) ? net->local_slot : 0);

    if (net->is_host) {
        int p;
        int sent_any = 0;
        for (p = 1; p < (int)NET_MAX_PLAYERS; ++p) {
            if (net->peers[p].active && net->peers[p].has_addr) {
                net_udp_send_to(net, net->peers[p].ip_net, net->peers[p].port_net, &pkt);
                sent_any = 1;
            }
        }
        if (sent_any) return NET_OK;
    }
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
    int rc = NET_OK;
    memset(&pkt, 0, sizeof(pkt));
    pkt.type                        = NET_PKT_DISCONNECT;
    pkt.session_id                  = net->session_id;
    pkt.body.disconnect.reason      = reason;
    pkt.body.disconnect.player_slot = (uint8_t)((net->local_slot >= 0) ? net->local_slot : 0);

    if (net->is_host) {
        int p;
        for (p = 1; p < (int)NET_MAX_PLAYERS; ++p) {
            if (net->peers[p].active && net->peers[p].has_addr) {
                net_udp_send_to(net, net->peers[p].ip_net, net->peers[p].port_net, &pkt);
            }
        }
    } else if (net->has_peer) {
        rc = net_udp_send_packet(net, &pkt);
    }
    net->state = NET_STATE_DISCONNECTED;
    return rc;
}

/* -------------------------------------------------------------------------- */
/* LAN Lobby & Discovery                                                      */
/* -------------------------------------------------------------------------- */

int net_udp_send_beacon_to(NetUdp *disc, const NetLobbyBeacon *beacon, const char *ipv4, uint16_t port) {
    NetPacket pkt;
    struct in_addr addr;
    if (!disc || !beacon || !ipv4 || port == 0) {
        return NET_ERR_INVALID;
    }
    if (inet_pton(AF_INET, ipv4, &addr) != 1) {
        return NET_ERR_INVALID;
    }
    memset(&pkt, 0, sizeof(pkt));
    pkt.type                     = NET_PKT_BEACON;
    pkt.session_id               = beacon->session_id;
    copy_name(pkt.body.beacon.lobby_name, beacon->lobby_name);
    copy_name(pkt.body.beacon.host_name, beacon->host_name);
    pkt.body.beacon.game_port    = beacon->game_port;
    pkt.body.beacon.track_index  = beacon->track_index;
    pkt.body.beacon.player_count = beacon->player_count;
    pkt.body.beacon.max_players  = beacon->max_players;
    pkt.body.beacon.in_race      = beacon->in_race;
    return net_udp_send_to(disc, addr.s_addr, htons(port), &pkt);
}

int net_udp_send_beacon(NetUdp *disc, const NetLobbyBeacon *beacon, uint16_t port) {
    uint16_t target_port = port ? port : NET_DISCOVERY_PORT;
    int rc = net_udp_send_beacon_to(disc, beacon, "255.255.255.255", target_port);
#ifdef _WIN32
    /* Also send directed subnet broadcast on every active IPv4 adapter so
     * multi-NIC / Wi-Fi / Hyper-V / Tailscale PCs always see LAN beacons. */
    SOCKET s = disc ? (SOCKET)disc->sock : INVALID_SOCKET;
    if (s != INVALID_SOCKET && s != 0) {
        INTERFACE_INFO ifaces[32];
        DWORD bytes = 0;
        if (WSAIoctl(s, SIO_GET_INTERFACE_LIST, NULL, 0,
                     ifaces, sizeof(ifaces), &bytes, NULL, NULL) == 0) {
            DWORD count = bytes / (DWORD)sizeof(INTERFACE_INFO);
            for (DWORD i = 0; i < count; ++i) {
                ULONG flags = ifaces[i].iiFlags;
                if (!(flags & IFF_UP) || (flags & IFF_LOOPBACK)) continue;
                uint32_t ip   = ifaces[i].iiAddress.AddressIn.sin_addr.s_addr;
                uint32_t mask = ifaces[i].iiNetmask.AddressIn.sin_addr.s_addr;
                if (ip == 0u || mask == 0u || mask == 0xFFFFFFFFu) continue;
                struct in_addr bcast;
                char ipbuf[32];
                bcast.s_addr = ip | ~mask;
                if (inet_ntop(AF_INET, &bcast, ipbuf, sizeof(ipbuf))) {
                    net_udp_send_beacon_to(disc, beacon, ipbuf, target_port);
                }
            }
        }
    }
#endif
    return rc;
}

void net_lobby_list_prune(NetLobbyList *list, uint32_t now_ms, uint32_t max_age_ms) {
    int i = 0;
    if (!list) return;
    while (i < list->count) {
        if ((uint32_t)(now_ms - list->items[i].last_seen_ms) > max_age_ms) {
            list->items[i] = list->items[list->count - 1];
            list->count--;
        } else {
            i++;
        }
    }
}

int net_udp_poll_beacons(NetUdp *disc, NetLobbyList *list, uint32_t now_ms) {
    NetPacket pkt;
    int rc;
    int updated = 0;
    if (!disc || !list) {
        return NET_ERR_INVALID;
    }
    while ((rc = net_udp_poll(disc, &pkt)) > 0) {
        char ip_str[64];
        struct in_addr addr;
        int found = -1;
        int i;

        if (pkt.type != NET_PKT_BEACON) {
            continue;
        }
        addr.s_addr = htonl(pkt.from_ip_host);
        if (!inet_ntop(AF_INET, &addr, ip_str, sizeof(ip_str))) {
            ip_str[0] = '\0';
        }
        for (i = 0; i < list->count; ++i) {
            if (list->items[i].game_port == pkt.body.beacon.game_port &&
                strcmp(list->items[i].host_ip, ip_str) == 0 &&
                list->items[i].session_id == pkt.session_id) {
                found = i;
                break;
            }
        }
        if (found < 0 && list->count < (int)NET_MAX_LOBBIES) {
            found = list->count++;
        }
        if (found >= 0) {
            NetLobbyBeacon *b = &list->items[found];
            copy_name(b->lobby_name, pkt.body.beacon.lobby_name);
            copy_name(b->host_name, pkt.body.beacon.host_name);
            strncpy_s(b->host_ip, sizeof(b->host_ip), ip_str, _TRUNCATE);
            b->game_port    = pkt.body.beacon.game_port;
            b->track_index  = pkt.body.beacon.track_index;
            b->player_count = pkt.body.beacon.player_count;
            b->max_players  = pkt.body.beacon.max_players;
            b->in_race      = pkt.body.beacon.in_race;
            b->last_seen_ms = now_ms;
            b->session_id   = pkt.session_id;
            updated++;
        }
    }
    net_lobby_list_prune(list, now_ms, NET_BEACON_STALE_MS);
    return (rc < 0) ? rc : updated;
}

int net_udp_send_lobby_join(NetUdp *net, const char *player_name) {
    NetPacket pkt;
    if (!net) return NET_ERR_INVALID;
    if (player_name && player_name[0]) copy_name(net->local_name, player_name);
    memset(&pkt, 0, sizeof(pkt));
    pkt.type                  = NET_PKT_LOBBY_JOIN;
    pkt.session_id            = net->session_id;
    pkt.body.lobby_join.nonce = net->nonce;
    copy_name(pkt.body.lobby_join.player_name, net->local_name);
    net->state = NET_STATE_CONNECTING;
    return net_udp_send_packet(net, &pkt);
}

int net_udp_send_lobby_ready(NetUdp *net, int ready) {
    NetPacket pkt;
    if (!net) return NET_ERR_INVALID;
    memset(&pkt, 0, sizeof(pkt));
    pkt.type                   = NET_PKT_LOBBY_READY;
    pkt.session_id             = net->session_id;
    pkt.body.lobby_ready.player_slot = (uint8_t)((net->local_slot >= 0) ? net->local_slot : 0);
    pkt.body.lobby_ready.ready       = ready ? 1u : 0u;
    net_clamp_player_name(net->local_name, pkt.body.lobby_ready.player_name);
    if (net->local_slot >= 0 && net->local_slot < (int)NET_MAX_PLAYERS) {
        net->peers[net->local_slot].ready = pkt.body.lobby_ready.ready;
        copy_name(net->peers[net->local_slot].name, pkt.body.lobby_ready.player_name);
    }
    if (net->is_host) {
        return net_udp_send_lobby_state(net);
    }
    return net_udp_send_packet(net, &pkt);
}

int net_udp_send_lobby_state(NetUdp *net) {
    NetPacket pkt;
    int p;
    if (!net || !net->is_host) return NET_ERR_INVALID;
    memset(&pkt, 0, sizeof(pkt));
    pkt.type                          = NET_PKT_LOBBY_STATE;
    pkt.session_id                    = net->session_id;
    copy_name(pkt.body.lobby_state.lobby_name, net->lobby_name);
    pkt.body.lobby_state.track_index  = (uint8_t)net->track_index;
    pkt.body.lobby_state.num_players  = (uint8_t)net_udp_active_peer_count(net);
    pkt.body.lobby_state.max_players  = (uint8_t)net->max_players;
    pkt.body.lobby_state.in_race      = (uint8_t)(net->in_race ? 1 : 0);
    pkt.body.lobby_state.phase        = (uint8_t)net->lobby_phase;
    pkt.body.lobby_state.match_mode   = (uint8_t)net->match_mode;
    pkt.body.lobby_state.stage_count  = (uint8_t)(net->stage_count > 0 ? net->stage_count : 1);
    for (p = 0; p < (int)NET_MAX_PLAYERS; ++p) {
        pkt.body.lobby_state.slots[p].active = net->peers[p].active;
        pkt.body.lobby_state.slots[p].ready  = net->peers[p].ready;
        copy_name(pkt.body.lobby_state.slots[p].name, net->peers[p].name);
    }
    for (p = 1; p < (int)NET_MAX_PLAYERS; ++p) {
        if (net->peers[p].active && net->peers[p].has_addr) {
            pkt.body.lobby_state.assigned_slot = (uint8_t)p;
            net_udp_send_to(net, net->peers[p].ip_net, net->peers[p].port_net, &pkt);
        }
    }
    return NET_OK;
}

int net_udp_send_match_start(NetUdp *net, uint32_t seed, int track_index,
                             uint8_t rollback_window, uint8_t input_delay) {
    NetPacket pkt;
    int p;
    int np;
    if (!net || !net->is_host) return NET_ERR_INVALID;

    net->match_seed            = seed ? seed : 0x1234u;
    net->track_index           = track_index;
    net->in_race               = 1;
    net->match_rollback_window = rollback_window;
    net->match_input_delay     = input_delay;
    np = net_udp_active_peer_count(net);
    if (np < 1) np = 1;
    net->num_players = np;
    net->state       = NET_STATE_CONNECTED;

    memset(&pkt, 0, sizeof(pkt));
    pkt.type                            = NET_PKT_MATCH_START;
    pkt.session_id                      = net->session_id;
    pkt.body.match_start.match_seed     = net->match_seed;
    pkt.body.match_start.track_index    = (uint8_t)track_index;
    pkt.body.match_start.num_players    = (uint8_t)np;
    pkt.body.match_start.rollback_window = rollback_window;
    pkt.body.match_start.input_delay    = input_delay;
    pkt.body.match_start.match_mode     = (uint8_t)net->match_mode;
    pkt.body.match_start.stage_count    = (uint8_t)(net->stage_count > 0 ? net->stage_count : 1);

    for (p = 1; p < (int)NET_MAX_PLAYERS; ++p) {
        if (net->peers[p].active && net->peers[p].has_addr) {
            pkt.body.match_start.assigned_slot = (uint8_t)p;
            net_udp_send_to(net, net->peers[p].ip_net, net->peers[p].port_net, &pkt);
        }
    }
    return NET_OK;
}

void net_clamp_player_name(const char *src, char dst[NET_NAME_LEN]) {
    char tmp[NET_NAME_LEN];
    size_t i = 0;
    if (!dst) return;
    memset(tmp, 0, sizeof(tmp));
    if (src) {
        while (src[i] && i < NET_PLAYER_NAME_MAX) {
            unsigned char c = (unsigned char)src[i];
            tmp[i] = (c >= 32 && c < 127) ? (char)c : '?';
            i++;
        }
    }
    memcpy(dst, tmp, NET_NAME_LEN);
}

void net_build_stage_playlist(int match_mode, int selected_track, int requested_count,
                              uint32_t seed, uint8_t out_playlist[NET_STAGE_COUNT],
                              int *out_count) {
    int i;
    if (!out_playlist || !out_count) return;
    memset(out_playlist, 0, NET_STAGE_COUNT);
    if (match_mode == (int)NET_MATCH_GRAND_PRIX) {
        for (i = 0; i < (int)NET_STAGE_COUNT; ++i) {
            out_playlist[i] = (uint8_t)i;
        }
        *out_count = (int)NET_STAGE_COUNT;
    } else if (match_mode == (int)NET_MATCH_RANDOM) {
        uint8_t pool[NET_STAGE_COUNT];
        uint32_t rng = seed ? seed : 0x9E3779B9u;
        int count = requested_count;
        if (count < 1) count = 1;
        if (count > (int)NET_STAGE_COUNT) count = (int)NET_STAGE_COUNT;
        for (i = 0; i < (int)NET_STAGE_COUNT; ++i) pool[i] = (uint8_t)i;
        /* Deterministic Fisher-Yates shuffle so host and every peer match identically */
        for (i = (int)NET_STAGE_COUNT - 1; i > 0; --i) {
            int j;
            uint8_t tmp;
            rng = rng * 1664525u + 1013904223u;
            j = (int)((rng >> 16) % (uint32_t)(i + 1));
            tmp = pool[i];
            pool[i] = pool[j];
            pool[j] = tmp;
        }
        for (i = 0; i < count; ++i) out_playlist[i] = pool[i];
        *out_count = count;
    } else {
        int t = selected_track;
        if (t < 0) t = 0;
        if (t >= (int)NET_STAGE_COUNT) t = (int)NET_STAGE_COUNT - 1;
        out_playlist[0] = (uint8_t)t;
        *out_count = 1;
    }
}

int net_gp_points_for_place(int place_1based) {
    static const int pts_table[8] = { 10, 8, 6, 5, 4, 3, 2, 1 };
    if (place_1based >= 1 && place_1based <= 8) {
        return pts_table[place_1based - 1];
    }
    return 0;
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

    /* Host learns primary peer address on legacy HELLO. */
    if (net->is_host && out_pkt->type == NET_PKT_HELLO && !net->has_peer) {
        net->peer_ip_net   = from.sin_addr.s_addr;
        net->peer_port_net = from.sin_port;
        net->has_peer      = 1;
    }

    net->packets_recv++;
    net->last_rx_ms = net_udp_now_ms();
    return 1;
}

static int find_peer_by_addr(const NetUdp *net, uint32_t ip_net, uint16_t port_net) {
    int p;
    for (p = 1; p < (int)NET_MAX_PLAYERS; ++p) {
        if (net->peers[p].active && net->peers[p].has_addr &&
            net->peers[p].ip_net == ip_net && net->peers[p].port_net == port_net) {
            return p;
        }
    }
    return -1;
}

int net_udp_pump_session(NetUdp *net, RBSession *rb, uint32_t now_ms, int *out_desync) {
    NetPacket pkt;
    int rc;

    if (out_desync) {
        *out_desync = 0;
    }
    if (!net) {
        return NET_ERR_INVALID;
    }

    while ((rc = net_udp_poll(net, &pkt)) > 0) {
        uint32_t from_ip_net   = htonl(pkt.from_ip_host);
        uint16_t from_port_net = htons(pkt.from_port);

        switch (pkt.type) {
        case NET_PKT_HELLO:
            if (net->is_host && rb) {
                if (net->session_id == 0) {
                    net->session_id = now_ms ^ pkt.body.hello.nonce ^ 0x54523031u;
                }
                if (net->match_seed == 0) {
                    net->match_seed = 0x1234u;
                }
                net->peers[1].active   = 1u;
                net->peers[1].ready    = 1u;
                net->peers[1].has_addr = 1u;
                net->peers[1].ip_net   = from_ip_net;
                net->peers[1].port_net = from_port_net;
                net->peers[1].nonce    = pkt.body.hello.nonce;
                net->num_players       = 2;
                net->state             = NET_STATE_CONNECTED;
                net_udp_send_hello_ack(net, pkt.body.hello.nonce, net->match_seed,
                                       (uint8_t)rb->cfg.rollback_window,
                                       (uint8_t)rb->cfg.input_delay);
            }
            break;

        case NET_PKT_HELLO_ACK:
            if (!net->is_host && pkt.body.hello_ack.nonce == net->nonce) {
                net->session_id  = pkt.session_id;
                net->match_seed  = pkt.body.hello_ack.seed;
                net->local_slot  = pkt.body.hello_ack.player_slot;
                net->num_players = 2;
                net->state       = NET_STATE_CONNECTED;
            }
            break;

        case NET_PKT_LOBBY_JOIN:
            if (net->is_host && !net->in_race) {
                int slot = find_peer_by_addr(net, from_ip_net, from_port_net);
                int p;
                if (net->session_id == 0) {
                    net->session_id = now_ms ^ pkt.body.lobby_join.nonce ^ 0x54524C31u;
                }
                if (slot < 0) {
                    for (p = 1; p < net->max_players; ++p) {
                        if (!net->peers[p].active) {
                            slot = p;
                            break;
                        }
                    }
                }
                if (slot >= 1) {
                    net->peers[slot].active     = 1u;
                    net->peers[slot].ready      = 0u;
                    net->peers[slot].has_addr   = 1u;
                    net->peers[slot].ip_net     = from_ip_net;
                    net->peers[slot].port_net   = from_port_net;
                    net->peers[slot].nonce      = pkt.body.lobby_join.nonce;
                    net->peers[slot].last_rx_ms = now_ms;
                    copy_name(net->peers[slot].name, pkt.body.lobby_join.player_name);
                    if (!net->has_peer) {
                        net->peer_ip_net   = from_ip_net;
                        net->peer_port_net = from_port_net;
                        net->has_peer      = 1;
                    }
                    net->num_players = net_udp_active_peer_count(net);
                    net->state       = NET_STATE_LOBBY;
                    net_udp_send_lobby_state(net);
                }
            }
            break;

        case NET_PKT_LOBBY_STATE:
            if (!net->is_host) {
                int p;
                net->session_id  = pkt.session_id;
                net->track_index = pkt.body.lobby_state.track_index;
                net->num_players = pkt.body.lobby_state.num_players;
                net->max_players = pkt.body.lobby_state.max_players;
                net->in_race     = pkt.body.lobby_state.in_race;
                net->lobby_phase = pkt.body.lobby_state.phase;
                net->match_mode  = pkt.body.lobby_state.match_mode;
                net->stage_count = pkt.body.lobby_state.stage_count > 0
                                       ? pkt.body.lobby_state.stage_count : 1;
                if (pkt.body.lobby_state.assigned_slot < NET_MAX_PLAYERS) {
                    net->local_slot = pkt.body.lobby_state.assigned_slot;
                }
                copy_name(net->lobby_name, pkt.body.lobby_state.lobby_name);
                for (p = 0; p < (int)NET_MAX_PLAYERS; ++p) {
                    net->peers[p].active = pkt.body.lobby_state.slots[p].active;
                    net->peers[p].ready  = pkt.body.lobby_state.slots[p].ready;
                    copy_name(net->peers[p].name, pkt.body.lobby_state.slots[p].name);
                }
                if (net->state != NET_STATE_CONNECTED) {
                    net->state = NET_STATE_LOBBY;
                }
            }
            break;

        case NET_PKT_LOBBY_READY:
            if (net->is_host) {
                int slot = find_peer_by_addr(net, from_ip_net, from_port_net);
                if (slot >= 1) {
                    net->peers[slot].ready      = pkt.body.lobby_ready.ready ? 1u : 0u;
                    net->peers[slot].last_rx_ms = now_ms;
                    if (pkt.body.lobby_ready.player_name[0]) {
                        net_clamp_player_name(pkt.body.lobby_ready.player_name,
                                              net->peers[slot].name);
                    }
                    net_udp_send_lobby_state(net);
                }
            }
            break;

        case NET_PKT_MATCH_START:
            if (!net->is_host) {
                net->session_id            = pkt.session_id;
                net->match_seed            = pkt.body.match_start.match_seed;
                net->track_index           = pkt.body.match_start.track_index;
                net->num_players           = pkt.body.match_start.num_players;
                net->local_slot            = pkt.body.match_start.assigned_slot;
                net->match_rollback_window = pkt.body.match_start.rollback_window;
                net->match_input_delay     = pkt.body.match_start.input_delay;
                net->match_mode            = pkt.body.match_start.match_mode;
                net->stage_count           = pkt.body.match_start.stage_count > 0
                                                 ? pkt.body.match_start.stage_count : 1;
                net->in_race               = 1;
                net->state                 = NET_STATE_CONNECTED;
            }
            break;

        case NET_PKT_INPUT:
            if (rb) {
                uint8_t i;
                int slot = pkt.body.input.player_slot;
                if (net->is_host) {
                    int found = find_peer_by_addr(net, from_ip_net, from_port_net);
                    if (found >= 1) {
                        slot = found;
                        if (pkt.body.input.seq > net->peers[found].rx_highest_seq) {
                            net->peers[found].rx_highest_seq = pkt.body.input.seq;
                        }
                        net->peers[found].last_rx_ms = now_ms;
                    }
                }
                if (pkt.body.input.seq > net->rx_highest_seq) {
                    net->rx_highest_seq = pkt.body.input.seq;
                }
                if (slot >= 0 && slot < rb->num_players && slot != rb->cfg.local_player) {
                    rb_update_player_frame(rb, slot, pkt.body.input.current_frame,
                                           pkt.body.input.frame_advantage);
                    for (i = 0; i < pkt.body.input.count; ++i) {
                        rb_add_player_input(rb, slot,
                                            pkt.body.input.start_frame + (int32_t)i,
                                            pkt.body.input.inputs[i]);
                    }
                }
            }
            break;

        case NET_PKT_FRAME_BUNDLE:
            if (rb && !net->is_host) {
                uint8_t fi;
                uint8_t p;
                if (pkt.body.bundle.seq > net->rx_highest_seq) {
                    net->rx_highest_seq = pkt.body.bundle.seq;
                }
                rb_update_player_frame(rb, 0, pkt.body.bundle.current_frame,
                                       pkt.body.bundle.frame_advantage);
                for (fi = 0; fi < pkt.body.bundle.count; ++fi) {
                    int32_t f = pkt.body.bundle.start_frame + (int32_t)fi;
                    uint8_t mask = pkt.body.bundle.confirmed_mask[fi];
                    for (p = 0; p < pkt.body.bundle.num_players && p < rb->num_players; ++p) {
                        if ((int)p != rb->cfg.local_player && (mask & (uint8_t)(1u << p)) != 0u) {
                            rb_add_player_input(rb, (int)p, f, pkt.body.bundle.inputs[fi][p]);
                        }
                    }
                }
            }
            break;

        case NET_PKT_CHECKSUM:
            if (rb) {
                int crc = rb_record_remote_checksum(rb, pkt.body.checksum.frame,
                                                    pkt.body.checksum.checksum);
                if (crc == RB_ERR_DESYNC && out_desync) {
                    *out_desync = 1;
                }
            }
            break;

        case NET_PKT_PING:
            net_udp_send_to(net, from_ip_net, from_port_net, &(NetPacket){
                .type = NET_PKT_PONG,
                .session_id = net->session_id,
                .body = { .ping = { .timestamp_ms = pkt.body.ping.timestamp_ms } }
            });
            break;

        case NET_PKT_PONG: {
            float sample = (float)(now_ms - pkt.body.ping.timestamp_ms);
            if (!net->rtt_valid) {
                net->rtt_ms    = sample;
                net->rtt_valid = 1;
            } else {
                net->rtt_ms = net->rtt_ms * 0.75f + sample * 0.25f;
            }
            if (net->is_host) {
                int found = find_peer_by_addr(net, from_ip_net, from_port_net);
                if (found >= 1) {
                    net->peers[found].rtt_ms    = sample;
                    net->peers[found].rtt_valid = 1u;
                }
            }
            break;
        }

        case NET_PKT_DISCONNECT:
            net->last_disconnect_reason = pkt.body.disconnect.reason;
            if (net->is_host && net->num_players > 2) {
                int found = find_peer_by_addr(net, from_ip_net, from_port_net);
                if (found >= 1) {
                    net->peers[found].active   = 0u;
                    net->peers[found].ready    = 0u;
                    net->peers[found].has_addr = 0u;
                    net->num_players = net_udp_active_peer_count(net);
                    if (!net->in_race) {
                        net_udp_send_lobby_state(net);
                    }
                }
            } else {
                net->state = NET_STATE_DISCONNECTED;
            }
            break;

        default:
            break;
        }
    }

    /* Send newly confirmed frame checksum at ~5 Hz (every 10 confirmed frames). */
    if (rb && net->state == NET_STATE_CONNECTED &&
        rb->confirmed_frame >= net->last_sent_checksum_frame + 10) {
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
    out->max_players     = -1;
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
        } else if (strcmp(arg, "--lan-host") == 0) {
            if (i + 1 >= argc || argv[i + 1][0] == '\0') {
                set_err(err_buf, err_cap, "Missing argument for --lan-host <name>");
                return NET_ERR_INVALID;
            }
            if (out->mode == NET_MODE_JOIN) {
                set_err(err_buf, err_cap, "Cannot combine --lan-host and --join");
                return NET_ERR_INVALID;
            }
            copy_name(out->lobby_name, argv[++i]);
            out->mode = NET_MODE_HOST;
            if (out->listen_port == 0) {
                out->listen_port = 7000u;
            }
        } else if (strcmp(arg, "--max-players") == 0) {
            int mp = 0;
            if (i + 1 >= argc || !parse_int_strict(argv[++i], &mp) || mp < 2 || mp > (int)NET_MAX_PLAYERS) {
                set_err(err_buf, err_cap, "Invalid --max-players <2..8>");
                return NET_ERR_INVALID;
            }
            out->max_players = mp;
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
