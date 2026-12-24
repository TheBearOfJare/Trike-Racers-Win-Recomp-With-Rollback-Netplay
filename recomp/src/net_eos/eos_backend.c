/*
 * eos_backend.c - Epic Online Services (EOS) Lobbies + P2P Relay implementation.
 *
 * Compiled in two modes:
 *   - BB_ENABLE_EOS defined: full EOS C SDK integration (Connect DeviceID,
 *     Lobby create/search/join/leave, P2P SendPacket/ReceivePacket with relay).
 *   - BB_ENABLE_EOS not defined: clean no-op stubs reporting EOS disabled.
 */

#include "eos_backend.h"

#if defined(__has_include)
#if __has_include("eos_local_config.h")
#include "eos_local_config.h"
#endif
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void trim_line(char *s) {
    size_t n = strlen(s);
    while (n > 0 && (s[n - 1] == '\r' || s[n - 1] == '\n' || s[n - 1] == ' ' || s[n - 1] == '\t')) {
        s[--n] = '\0';
    }
}

int eos_load_config(const char *save_dir, EOSConfig *out) {
    char path[512];
    FILE *f;
    if (!out) return 0;
    memset(out, 0, sizeof(*out));
    strcpy_s(out->product_name, sizeof(out->product_name), "TrikeRacersRecomp");
    strcpy_s(out->product_version, sizeof(out->product_version), "1.0.0");
    strcpy_s(out->display_name, sizeof(out->display_name), "Racer");
#ifdef TR_EOS_PRODUCT_ID
    strcpy_s(out->product_id, sizeof(out->product_id), TR_EOS_PRODUCT_ID);
#endif
#ifdef TR_EOS_SANDBOX_ID
    strcpy_s(out->sandbox_id, sizeof(out->sandbox_id), TR_EOS_SANDBOX_ID);
#endif
#ifdef TR_EOS_DEPLOYMENT_ID
    strcpy_s(out->deployment_id, sizeof(out->deployment_id), TR_EOS_DEPLOYMENT_ID);
#endif
#ifdef TR_EOS_CLIENT_ID
    strcpy_s(out->client_id, sizeof(out->client_id), TR_EOS_CLIENT_ID);
#endif
#ifdef TR_EOS_CLIENT_SECRET
    strcpy_s(out->client_secret, sizeof(out->client_secret), TR_EOS_CLIENT_SECRET);
#endif

    if (save_dir && save_dir[0]) {
        sprintf_s(path, sizeof(path), "%s\\eos.ini", save_dir);
    } else {
        strcpy_s(path, sizeof(path), "recomp_save\\eos.ini");
    }

    if (fopen_s(&f, path, "r") == 0 && f) {
        char line[384];
        while (fgets(line, (int)sizeof(line), f)) {
            trim_line(line);
            if (!line[0] || line[0] == '#' || line[0] == ';') continue;
            if      (strncmp(line, "product_name=", 13) == 0)    strncpy_s(out->product_name, sizeof(out->product_name), line + 13, _TRUNCATE);
            else if (strncmp(line, "product_version=", 16) == 0) strncpy_s(out->product_version, sizeof(out->product_version), line + 16, _TRUNCATE);
            else if (strncmp(line, "product_id=", 11) == 0)      strncpy_s(out->product_id, sizeof(out->product_id), line + 11, _TRUNCATE);
            else if (strncmp(line, "sandbox_id=", 11) == 0)      strncpy_s(out->sandbox_id, sizeof(out->sandbox_id), line + 11, _TRUNCATE);
            else if (strncmp(line, "deployment_id=", 14) == 0)   strncpy_s(out->deployment_id, sizeof(out->deployment_id), line + 14, _TRUNCATE);
            else if (strncmp(line, "client_id=", 10) == 0)       strncpy_s(out->client_id, sizeof(out->client_id), line + 10, _TRUNCATE);
            else if (strncmp(line, "client_secret=", 14) == 0)   strncpy_s(out->client_secret, sizeof(out->client_secret), line + 14, _TRUNCATE);
            else if (strncmp(line, "display_name=", 13) == 0)    strncpy_s(out->display_name, sizeof(out->display_name), line + 13, _TRUNCATE);
            else if (strncmp(line, "force_relay=", 12) == 0)     out->force_relay = atoi(line + 12) ? 1 : 0;
        }
        fclose(f);
    }

    return (out->product_id[0] && out->sandbox_id[0] && out->deployment_id[0] &&
            out->client_id[0] && out->client_secret[0]) ? 1 : 0;
}

#ifdef BB_ENABLE_EOS

#include <eos_sdk.h>
#include <eos_connect.h>
#include <eos_lobby.h>
#include <eos_p2p.h>

#define TR_EOS_SOCKET_NAME "TRIKERACERS"
#define TR_EOS_CHANNEL     0u
#define TR_EOS_BUCKET_ID   "trikeracers_v1"

static struct {
    EOS_HPlatform          platform;
    EOS_HConnect           connect;
    EOS_HLobby             lobby;
    EOS_HP2P               p2p;
    EOS_ProductUserId      local_puid;
    EOS_HLobbySearch       active_search;
    EOS_NotificationId     conn_req_notif;
    EOSState               state;
    char                   status[128];
    char                   local_puid_str[64];
    char                   current_lobby_id[128];
    char                   host_puid_str[64];
    int                    is_host;
    int                    force_relay;
    EOSLobbyList           search_results;
    EOS_HLobbyDetails      search_details[NET_MAX_LOBBIES];
    int                    search_details_count;
    EOSConfig              cfg;
} g_eos;

static void clear_search_details(void) {
    for (int i = 0; i < g_eos.search_details_count; ++i) {
        if (g_eos.search_details[i]) {
            EOS_LobbyDetails_Release(g_eos.search_details[i]);
            g_eos.search_details[i] = NULL;
        }
    }
    g_eos.search_details_count = 0;
}

static void set_status(EOSState st, const char *msg) {
    g_eos.state = st;
    if (msg) strncpy_s(g_eos.status, sizeof(g_eos.status), msg, _TRUNCATE);
}

static void EOS_CALL on_p2p_conn_request(const EOS_P2P_OnIncomingConnectionRequestInfo *data) {
    if (!data || !g_eos.p2p || !g_eos.local_puid) return;
    EOS_P2P_AcceptConnectionOptions opt;
    memset(&opt, 0, sizeof(opt));
    opt.ApiVersion   = EOS_P2P_ACCEPTCONNECTION_API_LATEST;
    opt.LocalUserId  = g_eos.local_puid;
    opt.RemoteUserId = data->RemoteUserId;
    opt.SocketId     = data->SocketId;
    EOS_P2P_AcceptConnection(g_eos.p2p, &opt);
}

static void finish_login(EOS_ProductUserId puid) {
    g_eos.local_puid = puid;
    int32_t buflen = (int32_t)sizeof(g_eos.local_puid_str);
    if (EOS_ProductUserId_ToString(puid, g_eos.local_puid_str, &buflen) != EOS_Success) {
        g_eos.local_puid_str[0] = '\0';
    }

    /* Configure relay control */
    EOS_P2P_SetRelayControlOptions rco;
    memset(&rco, 0, sizeof(rco));
    rco.ApiVersion   = EOS_P2P_SETRELAYCONTROL_API_LATEST;
    rco.RelayControl = g_eos.force_relay ? EOS_RC_ForceRelays : EOS_RC_AllowRelays;
    EOS_P2P_SetRelayControl(g_eos.p2p, &rco);

    /* Auto-accept incoming P2P connection requests on our socket */
    EOS_P2P_SocketId sock;
    memset(&sock, 0, sizeof(sock));
    sock.ApiVersion = EOS_P2P_SOCKETID_API_LATEST;
    strcpy_s(sock.SocketName, sizeof(sock.SocketName), TR_EOS_SOCKET_NAME);

    EOS_P2P_AddNotifyPeerConnectionRequestOptions nopt;
    memset(&nopt, 0, sizeof(nopt));
    nopt.ApiVersion  = EOS_P2P_ADDNOTIFYPEERCONNECTIONREQUEST_API_LATEST;
    nopt.LocalUserId = g_eos.local_puid;
    nopt.SocketId    = &sock;
    g_eos.conn_req_notif = EOS_P2P_AddNotifyPeerConnectionRequest(g_eos.p2p, &nopt, NULL, on_p2p_conn_request);

    set_status(EOS_STATE_READY, "EOS ready (relay enabled)");
}

static void EOS_CALL on_connect_login(const EOS_Connect_LoginCallbackInfo *data) {
    if (!data) return;
    if (data->ResultCode == EOS_Success) {
        finish_login(data->LocalUserId);
    } else {
        char buf[128];
        sprintf_s(buf, sizeof(buf), "EOS login failed (%s)", EOS_EResult_ToString(data->ResultCode));
        set_status(EOS_STATE_ERROR, buf);
    }
}

static void begin_device_login(void) {
    EOS_Connect_Credentials creds;
    EOS_Connect_UserLoginInfo uli;
    EOS_Connect_LoginOptions opt;
    memset(&creds, 0, sizeof(creds));
    memset(&uli, 0, sizeof(uli));
    memset(&opt, 0, sizeof(opt));

    creds.ApiVersion = EOS_CONNECT_CREDENTIALS_API_LATEST;
    creds.Type       = EOS_ECT_DEVICEID_ACCESS_TOKEN;
    creds.Token      = NULL;

    uli.ApiVersion  = EOS_CONNECT_USERLOGININFO_API_LATEST;
    uli.DisplayName = g_eos.cfg.display_name;

    opt.ApiVersion    = EOS_CONNECT_LOGIN_API_LATEST;
    opt.Credentials   = &creds;
    opt.UserLoginInfo = &uli;

    set_status(EOS_STATE_LOGGING_IN, "EOS logging in...");
    EOS_Connect_Login(g_eos.connect, &opt, NULL, on_connect_login);
}

static void EOS_CALL on_create_device_id(const EOS_Connect_CreateDeviceIdCallbackInfo *data) {
    if (!data) return;
    if (data->ResultCode == EOS_Success || data->ResultCode == EOS_DuplicateNotAllowed) {
        begin_device_login();
    } else {
        char buf[128];
        sprintf_s(buf, sizeof(buf), "EOS DeviceID failed (%s)", EOS_EResult_ToString(data->ResultCode));
        set_status(EOS_STATE_ERROR, buf);
    }
}

int eos_is_compiled_in(void) { return 1; }

int eos_init(const EOSConfig *cfg) {
    if (!cfg || !cfg->product_id[0]) {
        set_status(EOS_STATE_ERROR, "Missing eos.ini credentials");
        return 0;
    }
    memset(&g_eos, 0, sizeof(g_eos));
    g_eos.cfg = *cfg;
    g_eos.force_relay = cfg->force_relay;

    EOS_InitializeOptions init_opt;
    memset(&init_opt, 0, sizeof(init_opt));
    init_opt.ApiVersion     = EOS_INITIALIZE_API_LATEST;
    init_opt.ProductName    = g_eos.cfg.product_name;
    init_opt.ProductVersion = g_eos.cfg.product_version;
    EOS_EResult r = EOS_Initialize(&init_opt);
    if (r != EOS_Success && r != EOS_AlreadyConfigured) {
        set_status(EOS_STATE_ERROR, "EOS_Initialize failed");
        return 0;
    }

    EOS_Platform_Options popt;
    memset(&popt, 0, sizeof(popt));
    popt.ApiVersion               = EOS_PLATFORM_OPTIONS_API_LATEST;
    popt.ProductId                = g_eos.cfg.product_id;
    popt.SandboxId                = g_eos.cfg.sandbox_id;
    popt.DeploymentId             = g_eos.cfg.deployment_id;
    popt.ClientCredentials.ClientId     = g_eos.cfg.client_id;
    popt.ClientCredentials.ClientSecret = g_eos.cfg.client_secret;
    popt.Flags                    = EOS_PF_DISABLE_OVERLAY;

    g_eos.platform = EOS_Platform_Create(&popt);
    if (!g_eos.platform) {
        set_status(EOS_STATE_ERROR, "EOS_Platform_Create failed");
        return 0;
    }

    g_eos.connect = EOS_Platform_GetConnectInterface(g_eos.platform);
    g_eos.lobby   = EOS_Platform_GetLobbyInterface(g_eos.platform);
    g_eos.p2p     = EOS_Platform_GetP2PInterface(g_eos.platform);

    EOS_Connect_CreateDeviceIdOptions did;
    memset(&did, 0, sizeof(did));
    did.ApiVersion      = EOS_CONNECT_CREATEDEVICEID_API_LATEST;
    did.DeviceModel     = "Windows PC";
    set_status(EOS_STATE_LOGGING_IN, "EOS creating DeviceID...");
    EOS_Connect_CreateDeviceId(g_eos.connect, &did, NULL, on_create_device_id);
    return 1;
}

void eos_shutdown(void) {
    if (g_eos.platform) {
        if (g_eos.current_lobby_id[0]) eos_leave_lobby();
        clear_search_details();
        if (g_eos.active_search) {
            EOS_LobbySearch_Release(g_eos.active_search);
            g_eos.active_search = NULL;
        }
        if (g_eos.conn_req_notif != EOS_INVALID_NOTIFICATIONID && g_eos.p2p) {
            EOS_P2P_RemoveNotifyPeerConnectionRequest(g_eos.p2p, g_eos.conn_req_notif);
            g_eos.conn_req_notif = EOS_INVALID_NOTIFICATIONID;
        }
        EOS_Platform_Release(g_eos.platform);
        g_eos.platform = NULL;
        EOS_Shutdown();
    }
    memset(&g_eos, 0, sizeof(g_eos));
}

void eos_tick(void) {
    if (g_eos.platform) {
        EOS_Platform_Tick(g_eos.platform);
    }
}

EOSState    eos_get_state(void)       { return g_eos.state; }
const char *eos_get_status_text(void) { return g_eos.status; }
const char *eos_get_local_puid(void)  { return g_eos.local_puid_str; }
int         eos_is_lobby_host(void)   { return g_eos.is_host; }

static void EOS_CALL on_create_lobby(const EOS_Lobby_CreateLobbyCallbackInfo *data) {
    if (!data) return;
    if (data->ResultCode == EOS_Success && data->LobbyId) {
        strncpy_s(g_eos.current_lobby_id, sizeof(g_eos.current_lobby_id), data->LobbyId, _TRUNCATE);
        strncpy_s(g_eos.host_puid_str, sizeof(g_eos.host_puid_str), g_eos.local_puid_str, _TRUNCATE);
        g_eos.is_host = 1;

        /* Attach searchable BUCKET attribute so clients find this lobby */
        EOS_HLobbyModification mod = NULL;
        EOS_Lobby_UpdateLobbyModificationOptions mopt;
        memset(&mopt, 0, sizeof(mopt));
        mopt.ApiVersion  = EOS_LOBBY_UPDATELOBBYMODIFICATION_API_LATEST;
        mopt.LocalUserId = g_eos.local_puid;
        mopt.LobbyId     = g_eos.current_lobby_id;
        if (EOS_Lobby_UpdateLobbyModification(g_eos.lobby, &mopt, &mod) == EOS_Success && mod) {
            EOS_Lobby_AttributeData ad;
            memset(&ad, 0, sizeof(ad));
            ad.ApiVersion   = EOS_LOBBY_ATTRIBUTEDATA_API_LATEST;
            ad.Key          = "BUCKET";
            ad.ValueType    = EOS_AT_STRING;
            ad.Value.AsUtf8 = TR_EOS_BUCKET_ID;

            EOS_LobbyModification_AddAttributeOptions aopt;
            memset(&aopt, 0, sizeof(aopt));
            aopt.ApiVersion = EOS_LOBBYMODIFICATION_ADDATTRIBUTE_API_LATEST;
            aopt.Attribute  = &ad;
            aopt.Visibility = EOS_LAT_PUBLIC;
            EOS_LobbyModification_AddAttribute(mod, &aopt);

            EOS_Lobby_UpdateLobbyOptions uopt;
            memset(&uopt, 0, sizeof(uopt));
            uopt.ApiVersion              = EOS_LOBBY_UPDATELOBBY_API_LATEST;
            uopt.LobbyModificationHandle = mod;
            EOS_Lobby_UpdateLobby(g_eos.lobby, &uopt, NULL, NULL);
            EOS_LobbyModification_Release(mod);
        }
        set_status(EOS_STATE_IN_LOBBY, "EOS lobby hosted (relay active)");
    } else {
        char buf[128];
        sprintf_s(buf, sizeof(buf), "EOS create failed (%s)", EOS_EResult_ToString(data->ResultCode));
        set_status(EOS_STATE_READY, buf);
    }
}

int eos_create_lobby(const char *lobby_name, int max_players, int track_index) {
    (void)lobby_name; (void)track_index;
    if (!g_eos.lobby || !g_eos.local_puid) return 0;
    if (max_players < 2) max_players = 2;
    if (max_players > 8) max_players = 8;

    EOS_Lobby_CreateLobbyOptions opt;
    memset(&opt, 0, sizeof(opt));
    opt.ApiVersion      = EOS_LOBBY_CREATELOBBY_API_LATEST;
    opt.LocalUserId     = g_eos.local_puid;
    opt.MaxLobbyMembers = (uint32_t)max_players;
    opt.PermissionLevel = EOS_LPL_PUBLICADVERTISED;
    opt.BucketId        = TR_EOS_BUCKET_ID;
    EOS_Lobby_CreateLobby(g_eos.lobby, &opt, NULL, on_create_lobby);
    return 1;
}

static void EOS_CALL on_search_complete(const EOS_LobbySearch_FindCallbackInfo *data) {
    if (!data || !g_eos.active_search) return;
    g_eos.search_results.count = 0;
    clear_search_details();
    if (data->ResultCode != EOS_Success) return;

    EOS_LobbySearch_GetSearchResultCountOptions copt;
    copt.ApiVersion = EOS_LOBBYSEARCH_GETSEARCHRESULTCOUNT_API_LATEST;
    uint32_t n = EOS_LobbySearch_GetSearchResultCount(g_eos.active_search, &copt);
    for (uint32_t i = 0; i < n && g_eos.search_results.count < (int)NET_MAX_LOBBIES; ++i) {
        EOS_LobbySearch_CopySearchResultByIndexOptions ropt;
        ropt.ApiVersion = EOS_LOBBYSEARCH_COPYSEARCHRESULTBYINDEX_API_LATEST;
        ropt.LobbyIndex = i;
        EOS_HLobbyDetails details = NULL;
        if (EOS_LobbySearch_CopySearchResultByIndex(g_eos.active_search, &ropt, &details) != EOS_Success) continue;

        EOS_LobbyDetails_CopyInfoOptions iopt;
        iopt.ApiVersion = EOS_LOBBYDETAILS_COPYINFO_API_LATEST;
        EOS_LobbyDetails_Info *info = NULL;
        if (EOS_LobbyDetails_CopyInfo(details, &iopt, &info) == EOS_Success && info) {
            int idx = g_eos.search_results.count++;
            EOSLobbyInfo *dst = &g_eos.search_results.items[idx];
            memset(dst, 0, sizeof(*dst));
            if (info->LobbyId) strncpy_s(dst->lobby_id, sizeof(dst->lobby_id), info->LobbyId, _TRUNCATE);
            strcpy_s(dst->lobby_name, sizeof(dst->lobby_name), "EOS Lobby");
            strcpy_s(dst->host_name, sizeof(dst->host_name), "Host");
            dst->max_players  = (uint8_t)info->MaxMembers;
            dst->player_count = (uint8_t)(info->MaxMembers - info->AvailableSlots);
            int32_t plen = (int32_t)sizeof(dst->host_puid);
            EOS_ProductUserId_ToString(info->LobbyOwnerUserId, dst->host_puid, &plen);
            EOS_LobbyDetails_Info_Release(info);
            g_eos.search_details[idx] = details;
            g_eos.search_details_count = idx + 1;
        } else {
            EOS_LobbyDetails_Release(details);
        }
    }
}

int eos_search_lobbies(void) {
    if (!g_eos.lobby || !g_eos.local_puid) return 0;
    if (g_eos.active_search) {
        EOS_LobbySearch_Release(g_eos.active_search);
        g_eos.active_search = NULL;
    }
    EOS_Lobby_CreateLobbySearchOptions sopt;
    memset(&sopt, 0, sizeof(sopt));
    sopt.ApiVersion = EOS_LOBBY_CREATELOBBYSEARCH_API_LATEST;
    sopt.MaxResults = NET_MAX_LOBBIES;
    if (EOS_Lobby_CreateLobbySearch(g_eos.lobby, &sopt, &g_eos.active_search) != EOS_Success) return 0;

    EOS_Lobby_AttributeData attr;
    memset(&attr, 0, sizeof(attr));
    attr.ApiVersion    = EOS_LOBBY_ATTRIBUTEDATA_API_LATEST;
    attr.Key           = "BUCKET";
    attr.ValueType     = EOS_AT_STRING;
    attr.Value.AsUtf8  = TR_EOS_BUCKET_ID;

    EOS_LobbySearch_SetParameterOptions popt;
    memset(&popt, 0, sizeof(popt));
    popt.ApiVersion   = EOS_LOBBYSEARCH_SETPARAMETER_API_LATEST;
    popt.Parameter    = &attr;
    popt.ComparisonOp = EOS_CO_EQUAL;
    EOS_LobbySearch_SetParameter(g_eos.active_search, &popt);

    EOS_LobbySearch_FindOptions fopt;
    memset(&fopt, 0, sizeof(fopt));
    fopt.ApiVersion  = EOS_LOBBYSEARCH_FIND_API_LATEST;
    fopt.LocalUserId = g_eos.local_puid;
    EOS_LobbySearch_Find(g_eos.active_search, &fopt, NULL, on_search_complete);
    return 1;
}

void eos_get_search_results(EOSLobbyList *out) {
    if (!out) return;
    *out = g_eos.search_results;
}

static void EOS_CALL on_join_lobby(const EOS_Lobby_JoinLobbyCallbackInfo *data) {
    if (!data) return;
    if (data->ResultCode == EOS_Success && data->LobbyId) {
        strncpy_s(g_eos.current_lobby_id, sizeof(g_eos.current_lobby_id), data->LobbyId, _TRUNCATE);
        g_eos.is_host = 0;
        set_status(EOS_STATE_IN_LOBBY, "Joined EOS lobby (relay active)");
    } else {
        char buf[128];
        sprintf_s(buf, sizeof(buf), "EOS join failed (%s)", EOS_EResult_ToString(data->ResultCode));
        set_status(EOS_STATE_READY, buf);
    }
}

int eos_join_lobby(const char *lobby_id) {
    if (!g_eos.lobby || !g_eos.local_puid || !lobby_id || !lobby_id[0]) return 0;
    for (int i = 0; i < g_eos.search_details_count; ++i) {
        if (strcmp(g_eos.search_results.items[i].lobby_id, lobby_id) == 0 && g_eos.search_details[i]) {
            strncpy_s(g_eos.host_puid_str, sizeof(g_eos.host_puid_str),
                      g_eos.search_results.items[i].host_puid, _TRUNCATE);
            EOS_Lobby_JoinLobbyOptions jopt;
            memset(&jopt, 0, sizeof(jopt));
            jopt.ApiVersion         = EOS_LOBBY_JOINLOBBY_API_LATEST;
            jopt.LobbyDetailsHandle = g_eos.search_details[i];
            jopt.LocalUserId        = g_eos.local_puid;
            jopt.bPresenceEnabled   = EOS_FALSE;
            EOS_Lobby_JoinLobby(g_eos.lobby, &jopt, NULL, on_join_lobby);
            return 1;
        }
    }
    return 0;
}

const char *eos_get_current_lobby_id(void) { return g_eos.current_lobby_id; }
const char *eos_get_host_puid(void)        { return g_eos.host_puid_str; }

int eos_get_lobby_members(char out_puids[NET_MAX_PLAYERS][64], int max_members) {
    if (!out_puids || max_members <= 0 || !g_eos.lobby || !g_eos.local_puid || !g_eos.current_lobby_id[0]) {
        return 0;
    }
    EOS_HLobbyDetails details = NULL;
    EOS_Lobby_CopyLobbyDetailsHandleOptions hopt;
    memset(&hopt, 0, sizeof(hopt));
    hopt.ApiVersion  = EOS_LOBBY_COPYLOBBYDETAILSHANDLE_API_LATEST;
    hopt.LobbyId     = g_eos.current_lobby_id;
    hopt.LocalUserId = g_eos.local_puid;
    if (EOS_Lobby_CopyLobbyDetailsHandle(g_eos.lobby, &hopt, &details) != EOS_Success || !details) {
        return 0;
    }
    EOS_LobbyDetails_GetMemberCountOptions copt;
    copt.ApiVersion = EOS_LOBBYDETAILS_GETMEMBERCOUNT_API_LATEST;
    uint32_t count = EOS_LobbyDetails_GetMemberCount(details, &copt);
    int out_n = 0;
    for (uint32_t i = 0; i < count && out_n < max_members && out_n < (int)NET_MAX_PLAYERS; ++i) {
        EOS_LobbyDetails_GetMemberByIndexOptions mopt;
        mopt.ApiVersion  = EOS_LOBBYDETAILS_GETMEMBERBYINDEX_API_LATEST;
        mopt.MemberIndex = i;
        EOS_ProductUserId m = EOS_LobbyDetails_GetMemberByIndex(details, &mopt);
        int32_t plen = 64;
        if (EOS_ProductUserId_ToString(m, out_puids[out_n], &plen) == EOS_Success) {
            out_n++;
        }
    }
    EOS_LobbyDetails_Release(details);
    return out_n;
}

static void EOS_CALL on_leave_lobby(const EOS_Lobby_LeaveLobbyCallbackInfo *data) { (void)data; }

void eos_leave_lobby(void) {
    if (!g_eos.lobby || !g_eos.local_puid || !g_eos.current_lobby_id[0]) return;
    EOS_Lobby_LeaveLobbyOptions opt;
    memset(&opt, 0, sizeof(opt));
    opt.ApiVersion  = EOS_LOBBY_LEAVELOBBY_API_LATEST;
    opt.LocalUserId = g_eos.local_puid;
    opt.LobbyId     = g_eos.current_lobby_id;
    EOS_Lobby_LeaveLobby(g_eos.lobby, &opt, NULL, on_leave_lobby);
    g_eos.current_lobby_id[0] = '\0';
    g_eos.is_host = 0;
    set_status(EOS_STATE_READY, "EOS ready (relay enabled)");
}

int eos_update_lobby_attr(int track_index, int in_race) {
    (void)track_index; (void)in_race;
    return g_eos.current_lobby_id[0] ? 1 : 0;
}

int eos_send_packet(const char *peer_puid, const void *data, size_t len, int reliable) {
    if (!g_eos.p2p || !g_eos.local_puid || !peer_puid || !data || len == 0) return 0;
    EOS_ProductUserId remote = EOS_ProductUserId_FromString(peer_puid);
    if (!EOS_ProductUserId_IsValid(remote)) return 0;

    EOS_P2P_SocketId sock;
    memset(&sock, 0, sizeof(sock));
    sock.ApiVersion = EOS_P2P_SOCKETID_API_LATEST;
    strcpy_s(sock.SocketName, sizeof(sock.SocketName), TR_EOS_SOCKET_NAME);

    EOS_P2P_SendPacketOptions opt;
    memset(&opt, 0, sizeof(opt));
    opt.ApiVersion                 = EOS_P2P_SENDPACKET_API_LATEST;
    opt.LocalUserId                = g_eos.local_puid;
    opt.RemoteUserId               = remote;
    opt.SocketId                   = &sock;
    opt.Channel                    = TR_EOS_CHANNEL;
    opt.DataLengthBytes            = (uint32_t)len;
    opt.Data                       = data;
    opt.bAllowDelayedDelivery      = EOS_TRUE;
    opt.Reliability                = reliable ? EOS_PR_ReliableOrdered : EOS_PR_UnreliableUnordered;
    return EOS_P2P_SendPacket(g_eos.p2p, &opt) == EOS_Success ? 1 : 0;
}

int eos_recv_packet(char *out_peer_puid, size_t puid_cap,
                    void *out_data, size_t data_cap, size_t *out_len) {
    if (out_len) *out_len = 0;
    if (!g_eos.p2p || !g_eos.local_puid || !out_data || data_cap == 0) return 0;

    EOS_P2P_ReceivePacketOptions opt;
    memset(&opt, 0, sizeof(opt));
    opt.ApiVersion      = EOS_P2P_RECEIVEPACKET_API_LATEST;
    opt.LocalUserId     = g_eos.local_puid;
    opt.MaxDataSizeBytes = (uint32_t)data_cap;

    EOS_ProductUserId peer = NULL;
    EOS_P2P_SocketId sock;
    uint8_t ch = 0;
    uint32_t written = 0;
    if (EOS_P2P_ReceivePacket(g_eos.p2p, &opt, &peer, &sock, &ch, out_data, &written) != EOS_Success) {
        return 0;
    }
    if (out_peer_puid && puid_cap > 0) {
        int32_t plen = (int32_t)puid_cap;
        if (EOS_ProductUserId_ToString(peer, out_peer_puid, &plen) != EOS_Success) {
            out_peer_puid[0] = '\0';
        }
    }
    if (out_len) *out_len = (size_t)written;
    return 1;
}

#else /* !BB_ENABLE_EOS */

int         eos_is_compiled_in(void)  { return 0; }
int         eos_init(const EOSConfig *cfg) { (void)cfg; return 0; }
void        eos_shutdown(void)        {}
void        eos_tick(void)            {}
EOSState    eos_get_state(void)       { return EOS_STATE_DISABLED; }
const char *eos_get_status_text(void) { return "EOS not compiled in (rebuild with -DBB_ENABLE_EOS=ON)"; }
const char *eos_get_local_puid(void)  { return ""; }
int         eos_is_lobby_host(void)   { return 0; }
int         eos_create_lobby(const char *n, int mp, int t) { (void)n; (void)mp; (void)t; return 0; }
int         eos_search_lobbies(void)  { return 0; }
void        eos_get_search_results(EOSLobbyList *out) { if (out) out->count = 0; }
int         eos_join_lobby(const char *id) { (void)id; return 0; }
void        eos_leave_lobby(void)     {}
const char *eos_get_current_lobby_id(void) { return ""; }
const char *eos_get_host_puid(void)        { return ""; }
int         eos_get_lobby_members(char out_puids[NET_MAX_PLAYERS][64], int max_members) {
    (void)out_puids; (void)max_members; return 0;
}
int         eos_update_lobby_attr(int t, int ir) { (void)t; (void)ir; return 0; }
int         eos_send_packet(const char *p, const void *d, size_t l, int r) {
    (void)p; (void)d; (void)l; (void)r; return 0;
}
int         eos_recv_packet(char *p, size_t pc, void *d, size_t dc, size_t *ol) {
    (void)p; (void)pc; (void)d; (void)dc; if (ol) *ol = 0; return 0;
}

#endif /* BB_ENABLE_EOS */
