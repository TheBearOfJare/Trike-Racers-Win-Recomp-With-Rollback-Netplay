/*
 * main.c - Entry point for TrikeRacersRecomp.exe (x64 Win10/11 native build).
 *
 * Wires together:
 *   - VFS (game_files/ read-only, recomp_save/ writable)
 *   - Win32 platform (DPI-aware window, DIK/mouse/XInput, QPC timer)
 *   - WinMM audio mixer (44.1 kHz stereo, silent fallback when headless)
 *   - D3D11 renderer (WARP fallback, BMP capture, GfxSceneProvider adapter)
 *   - BBWorld (deterministic 3D scene, meshes, terrain, anim, collision/pick)
 *   - BBState + lifted #1111 game code (bb_fn___MAIN)
 *   - TRRollbackBridge (--host/--join/--delay/--rollback/--selftest-rollback)
 */

#define _CRT_SECURE_NO_WARNINGS
#include "runtime/bb_runtime.h"
#include "generated/game_recomp.h"
#include "generated/game_data.h"
#include "assets/vfs.h"
#include "assets/tex_loader.h"
#include "world/bb_world.h"
#include "world/bb_mesh.h"
#include "world/bb_collision.h"
#include "gfx/gfx_d3d11.h"
#include "platform/platform_win32.h"
#include "platform/audio_winmm.h"
#include "rollback_bridge.h"
#include "lobby_menu.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* -------------------------------------------------------------------------- */
/* CLI Options                                                                */
/* -------------------------------------------------------------------------- */

typedef struct AppOptions {
    const char *data_dir;
    const char *save_dir;
    const char *capture_bmp;
    int         capture_frames;
    int         max_frames;
    int         click_frame;
    int         click_x;
    int         click_y;
    int         click_frame2;
    int         click_x2;
    int         click_y2;
    int         click_frame3;
    int         click_x3;
    int         click_y3;
    int         click_frame4;
    int         click_x4;
    int         click_y4;
    int         headless;
    int         force_warp;
    int         selftest_rollback;
    int         trace;
    int         arrows_as_numpad;
    int         net_mode;
    uint16_t    port;
    const char *join_host;
    int         delay;
    int         rollback;
    int         open_lobby;
    const char *lan_host_name;
    int         max_players;
    const char *discovery_url;
} AppOptions;

static int parse_args(int argc, char **argv, AppOptions *o) {
    memset(o, 0, sizeof(*o));
    o->data_dir    = NULL; /* auto-detect if omitted */
    o->save_dir    = NULL; /* auto-place next to game_files if omitted */
    o->delay       = RB_DEFAULT_INPUT_DELAY;
    o->rollback    = RB_DEFAULT_ROLLBACK;
    o->net_mode    = NET_MODE_OFFLINE;
    o->max_players = 8;

    for (int i = 1; i < argc; ++i) {
        const char *a = argv[i];
        if (strcmp(a, "--data") == 0 && i + 1 < argc) {
            o->data_dir = argv[++i];
        } else if (strcmp(a, "--save") == 0 && i + 1 < argc) {
            o->save_dir = argv[++i];
        } else if (strcmp(a, "--capture") == 0 && i + 1 < argc) {
            o->capture_bmp = argv[++i];
        } else if (strcmp(a, "--capture-frames") == 0 && i + 1 < argc) {
            o->capture_frames = atoi(argv[++i]);
        } else if (strcmp(a, "--max-frames") == 0 && i + 1 < argc) {
            o->max_frames = atoi(argv[++i]);
        } else if (strcmp(a, "--click") == 0 && i + 3 < argc) {
            o->click_frame = atoi(argv[++i]);
            o->click_x     = atoi(argv[++i]);
            o->click_y     = atoi(argv[++i]);
        } else if (strcmp(a, "--click2") == 0 && i + 3 < argc) {
            o->click_frame2 = atoi(argv[++i]);
            o->click_x2     = atoi(argv[++i]);
            o->click_y2     = atoi(argv[++i]);
        } else if (strcmp(a, "--click3") == 0 && i + 3 < argc) {
            o->click_frame3 = atoi(argv[++i]);
            o->click_x3     = atoi(argv[++i]);
            o->click_y3     = atoi(argv[++i]);
        } else if (strcmp(a, "--click4") == 0 && i + 3 < argc) {
            o->click_frame4 = atoi(argv[++i]);
            o->click_x4     = atoi(argv[++i]);
            o->click_y4     = atoi(argv[++i]);
        } else if (strcmp(a, "--headless") == 0) {
            o->headless = 1;
        } else if (strcmp(a, "--warp") == 0) {
            o->force_warp = 1;
        } else if (strcmp(a, "--selftest-rollback") == 0) {
            o->selftest_rollback = 1;
        } else if (strcmp(a, "--trace") == 0) {
            o->trace = 1;
        } else if (strcmp(a, "--arrows-as-numpad") == 0) {
            o->arrows_as_numpad = 1;
        } else if (strcmp(a, "--host") == 0 && i + 1 < argc) {
            o->net_mode = NET_MODE_HOST;
            o->port = (uint16_t)atoi(argv[++i]);
        } else if (strcmp(a, "--join") == 0 && i + 1 < argc) {
            static char host_buf[128];
            const char *spec = argv[++i];
            const char *colon = strchr(spec, ':');
            if (!colon) {
                fprintf(stderr, "Invalid --join <ip:port> argument: %s\n", spec);
                return 0;
            }
            size_t hlen = (size_t)(colon - spec);
            if (hlen >= sizeof(host_buf)) hlen = sizeof(host_buf) - 1u;
            memcpy(host_buf, spec, hlen);
            host_buf[hlen] = '\0';
            o->net_mode = NET_MODE_JOIN;
            o->join_host = host_buf;
            o->port = (uint16_t)atoi(colon + 1);
        } else if (strcmp(a, "--delay") == 0 && i + 1 < argc) {
            o->delay = atoi(argv[++i]);
        } else if (strcmp(a, "--rollback") == 0 && i + 1 < argc) {
            o->rollback = atoi(argv[++i]);
        } else if (strcmp(a, "--lobby") == 0) {
            o->open_lobby = 1;
        } else if (strcmp(a, "--lan-host") == 0 && i + 1 < argc) {
            o->open_lobby    = 1;
            o->lan_host_name = argv[++i];
            if (o->port == 0) o->port = 7000u;
        } else if (strcmp(a, "--max-players") == 0 && i + 1 < argc) {
            o->max_players = atoi(argv[++i]);
        } else if (strcmp(a, "--discovery-url") == 0 && i + 1 < argc) {
            o->discovery_url = argv[++i];
        } else if (strcmp(a, "--help") == 0 || strcmp(a, "-h") == 0) {
            printf("Usage: TrikeRacersRecomp.exe [options]\n"
                   "  --data <dir>           Game data root (default: game_files)\n"
                   "  --save <dir>           Writable save root (default: recomp_save)\n"
                   "  --lobby                Open 8-player LAN Lobby Browser\n"
                   "  --lan-host <name>      Create 8-player LAN lobby directly\n"
                   "  --max-players <2..8>   Max players for hosted lobby (default: 8)\n"
                   "  --discovery-url <url>  Override Method A discovery_url (direct UDP only)\n"
                   "  --host <port>          Host UDP rollback session\n"
                   "  --join <ip:port>       Join UDP rollback session\n"
                   "  --delay <frames>       Input delay frames (default: %d)\n"
                   "  --rollback <frames>    Rollback window frames (default: %d)\n"
                   "  --headless             Run offscreen without opening a window\n"
                   "  --warp                 Force D3D11 WARP software rasterizer\n"
                   "  --capture <bmp>        Capture backbuffer to BMP file\n"
                   "  --capture-frames <n>   Frame index to capture BMP on\n"
                   "  --max-frames <n>       Exit cleanly after N Flip calls\n"
                   "  --selftest-rollback    Run integrated rollback determinism self-test\n"
                   "  --arrows-as-numpad     Alias Arrow keys to P1 Numpad 8/6/2/4\n"
                   "  --trace                Enable verbose debug & missing-texture logging\n"
                   "\nDefault controls:\n"
                   "  P1: Numpad 8/6/2/4 + Right Ctrl (or use --arrows-as-numpad / Options menu)\n"
                   "  P2: WASD + Left Ctrl (XInput gamepads auto-detected)\n"
                   "\nP2P rollback example:\n"
                   "  Host: TrikeRacersRecomp.exe --host 7000\n"
                   "  Join: TrikeRacersRecomp.exe --join 127.0.0.1:7000\n",
                   RB_DEFAULT_INPUT_DELAY, RB_DEFAULT_ROLLBACK);
            exit(0);
        } else {
            fprintf(stderr, "Unknown option: %s (try --help)\n", a);
            return 0;
        }
    }
    return 1;
}

/* -------------------------------------------------------------------------- */
/* BBWorld -> GfxSceneProvider Adapter (transposes column-vec to row-vec!)    */
/* -------------------------------------------------------------------------- */

typedef struct SurfVertCache {
    GfxVertex *verts;
    uint32_t   cap;
    uint32_t   vert_start;
    uint32_t   vert_count;
    uint32_t   version;
    uint8_t    valid;
} SurfVertCache;

static struct {
    BBWorld        *world;
    GfxRenderItem  *items;
    int32_t         items_cap;
    GfxSurfaceDesc *surfs;
    int32_t         surfs_cap;
    GfxVertex      *verts;
    int32_t         verts_cap;
    SurfVertCache  *surf_cache;
    int32_t         surf_cache_cap;
} g_scene;

static uint32_t pack_rgba(float r, float g, float b, float a);

static const GfxVertex *get_cached_surface_verts(const BBWorld *w, int32_t sh, const BBSurface *sf) {
    if (sh >= g_scene.surf_cache_cap) {
        int32_t new_cap = sh + 256;
        g_scene.surf_cache = (SurfVertCache *)realloc(
            g_scene.surf_cache, (size_t)new_cap * sizeof(SurfVertCache));
        memset(g_scene.surf_cache + g_scene.surf_cache_cap, 0,
               (size_t)(new_cap - g_scene.surf_cache_cap) * sizeof(SurfVertCache));
        g_scene.surf_cache_cap = new_cap;
    }
    SurfVertCache *sc = &g_scene.surf_cache[sh];
    if (sc->valid && sc->version == sf->dirty_version &&
        sc->vert_start == sf->vert_start && sc->vert_count == sf->vert_count) {
        return sc->verts;
    }
    if (sf->vert_count > sc->cap) {
        sc->cap = sf->vert_count + 32u;
        sc->verts = (GfxVertex *)realloc(sc->verts, (size_t)sc->cap * sizeof(GfxVertex));
    }
    for (uint32_t vi = 0u; vi < sf->vert_count; ++vi) {
        const BBVertex *bv = &w->vertices[sf->vert_start + vi];
        GfxVertex *gv = &sc->verts[vi];
        gv->x     = bv->x;
        gv->y     = bv->y;
        gv->z     = bv->z;
        gv->nx    = bv->nx;
        gv->ny    = bv->ny;
        gv->nz    = bv->nz;
        gv->color = pack_rgba(bv->r, bv->g, bv->b, bv->a);
        gv->u0    = bv->u[0];
        gv->v0    = bv->v[0];
        gv->u1    = bv->u[1];
        gv->v1    = bv->v[1];
    }
    sc->vert_start = sf->vert_start;
    sc->vert_count = sf->vert_count;
    sc->version    = sf->dirty_version;
    sc->valid      = 1u;
    return sc->verts;
}

static GfxMat4 bb_to_gfx_mat4(const BBMat4 *src) {
    GfxMat4 dst;
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 4; ++c) {
            dst.m[r][c] = src->m[c][r];
        }
    }
    return dst;
}

static BBMat4 interp_world_mat(BBWorld *w, const BBEntity *e, float tween) {
    if (tween >= 0.9999f || tween <= 0.0f) {
        return e->world_mat;
    }
    BBVec3 pos = {
        e->prev_pos.x + (e->pos.x - e->prev_pos.x) * tween,
        e->prev_pos.y + (e->pos.y - e->prev_pos.y) * tween,
        e->prev_pos.z + (e->pos.z - e->prev_pos.z) * tween
    };
    BBVec3 rot = {
        e->prev_rot.x + (e->rot.x - e->prev_rot.x) * tween,
        e->prev_rot.y + (e->rot.y - e->prev_rot.y) * tween,
        e->prev_rot.z + (e->rot.z - e->prev_rot.z) * tween
    };
    BBVec3 scl = {
        e->prev_scale.x + (e->scale.x - e->prev_scale.x) * tween,
        e->prev_scale.y + (e->scale.y - e->prev_scale.y) * tween,
        e->prev_scale.z + (e->scale.z - e->prev_scale.z) * tween
    };
    BBMat4 local = bb_mat4_from_trs(pos, rot, scl);
    if (e->parent > 0 && e->parent <= w->entity_hwm && w->entities[e->parent].used) {
        BBMat4 pm = interp_world_mat(w, &w->entities[e->parent], tween);
        return bb_mat4_mul(&pm, &local);
    }
    return local;
}

static void scene_get_ambient(void *user, float *r, float *g, float *b) {
    BBWorld *w = (BBWorld *)user;
    *r = w->ambient_r;
    *g = w->ambient_g;
    *b = w->ambient_b;
}

static int32_t scene_get_lights(void *user, float tween, GfxLightDesc *out, int32_t max_lights) {
    BBWorld *w = (BBWorld *)user;
    int32_t n = 0;
    for (int32_t i = 1; i <= w->entity_hwm && n < max_lights; ++i) {
        BBEntity *e = &w->entities[i];
        if (!e->used || !e->visible || e->kind != BB_ENT_LIGHT) continue;
        bb_ent_update_world(w, i);
        BBMat4 wm = interp_world_mat(w, e, tween);
        GfxLightDesc *ld = &out[n++];
        memset(ld, 0, sizeof(*ld));
        ld->type    = e->light.light_type;
        ld->px      = wm.m[0][3];
        ld->py      = wm.m[1][3];
        ld->pz      = wm.m[2][3];
        ld->dx      = wm.m[0][2];
        ld->dy      = wm.m[1][2];
        ld->dz      = wm.m[2][2];
        ld->r       = e->light.r;
        ld->g       = e->light.g;
        ld->b       = e->light.b;
        ld->range   = e->light.range;
        ld->enabled = 1;
    }
    return n;
}

static void get_online_cam_override(int32_t *hide_cam, int32_t *full_cam);

static int32_t scene_get_cameras(void *user, float tween, GfxCameraDesc *out, int32_t max_cameras) {
    BBWorld *w = (BBWorld *)user;
    int32_t n = 0;
    int32_t hide_cam = 0;
    int32_t full_cam = 0;
    get_online_cam_override(&hide_cam, &full_cam);
    for (int32_t i = 1; i <= w->entity_hwm && n < max_cameras; ++i) {
        BBEntity *e = &w->entities[i];
        if (!e->used || !e->visible || e->kind != BB_ENT_CAMERA) continue;
        if (hide_cam > 0 && i == hide_cam) continue;
        bb_ent_update_world(w, i);
        BBMat4 wm = interp_world_mat(w, e, tween);
        GfxCameraDesc *cd = &out[n++];
        memset(cd, 0, sizeof(*cd));
        cd->handle      = i;
        cd->world       = bb_to_gfx_mat4(&wm);
        if (full_cam > 0 && i == full_cam) {
            cd->vp_x = 0;
            cd->vp_y = 0;
            cd->vp_w = bb_gfx_graphics_width();
            cd->vp_h = bb_gfx_graphics_height();
        } else {
            cd->vp_x = e->cam.vp_x;
            cd->vp_y = e->cam.vp_y;
            cd->vp_w = e->cam.vp_w > 0 ? e->cam.vp_w : bb_gfx_graphics_width();
            cd->vp_h = e->cam.vp_h > 0 ? e->cam.vp_h : bb_gfx_graphics_height();
        }
        cd->near_z      = e->cam.range_near > 0.0f ? e->cam.range_near : 1.0f;
        cd->far_z       = e->cam.range_far  > 0.0f ? e->cam.range_far  : 1000.0f;
        cd->zoom        = e->cam.zoom       > 0.0f ? e->cam.zoom       : 1.0f;
        cd->cls_r       = e->cam.cls_r;
        cd->cls_g       = e->cam.cls_g;
        cd->cls_b       = e->cam.cls_b;
        cd->cls_color   = e->cam.cls_color;
        cd->cls_zbuffer = e->cam.cls_zbuffer;
        cd->fog_mode    = e->cam.fog_mode;
        cd->fog_r       = e->cam.fog_r;
        cd->fog_g       = e->cam.fog_g;
        cd->fog_b       = e->cam.fog_b;
        cd->fog_near    = e->cam.fog_near;
        cd->fog_far     = e->cam.fog_far;
        cd->order       = e->order;
    }
    return n;
}

static void ensure_scene_buffers(int32_t item_cnt, int32_t surf_cnt, int32_t vert_cnt) {
    if (item_cnt > g_scene.items_cap) {
        g_scene.items_cap = item_cnt + 256;
        g_scene.items = (GfxRenderItem *)realloc(g_scene.items, (size_t)g_scene.items_cap * sizeof(GfxRenderItem));
    }
    if (surf_cnt > g_scene.surfs_cap) {
        g_scene.surfs_cap = surf_cnt + 512;
        g_scene.surfs = (GfxSurfaceDesc *)realloc(g_scene.surfs, (size_t)g_scene.surfs_cap * sizeof(GfxSurfaceDesc));
    }
    if (vert_cnt > g_scene.verts_cap) {
        g_scene.verts_cap = vert_cnt + 16384;
        g_scene.verts = (GfxVertex *)realloc(g_scene.verts, (size_t)g_scene.verts_cap * sizeof(GfxVertex));
    }
}

static uint32_t pack_rgba(float r, float g, float b, float a) {
    int ri = (int)(r < 0.0f ? 0.0f : (r > 255.0f ? 255.0f : r));
    int gi = (int)(g < 0.0f ? 0.0f : (g > 255.0f ? 255.0f : g));
    int bi = (int)(b < 0.0f ? 0.0f : (b > 255.0f ? 255.0f : b));
    int ai = (int)(a < 0.0f ? 0.0f : (a > 1.0f   ? 1.0f   : a) * 255.0f);
    return (uint32_t)ri | ((uint32_t)gi << 8) | ((uint32_t)bi << 16) | ((uint32_t)ai << 24);
}

static const uint32_t kSpriteIndices[6] = { 0u, 1u, 2u, 0u, 2u, 3u };

static GfxMat4 build_sprite_world(BBWorld *w, const BBEntity *e, float tween,
                                  const BBMat4 *cam_mat, int has_cam) {
    bb_ent_update_world(w, (int32_t)(e - w->entities));
    BBMat4 wm = interp_world_mat(w, e, tween);
    GfxMat4 gm = bb_to_gfx_mat4(&wm);

    float sx = e->sprite.scale_x;
    float sy = e->sprite.scale_y;
    if (sx == 0.0f) sx = 1.0f;
    if (sy == 0.0f) sy = 1.0f;

    float ang = e->sprite.angle * 0.01745329251994329577f;
    float ca = cosf(ang), sa = sinf(ang);

    /* Basis vectors (row-major GfxMat4: row0=right, row1=up, row2=fwd, row3=pos) */
    float rx, ry, rz, ux, uy, uz, fx, fy, fz;
    if (e->sprite.view_mode == 2 || !has_cam) {
        rx = gm.m[0][0]; ry = gm.m[0][1]; rz = gm.m[0][2];
        ux = gm.m[1][0]; uy = gm.m[1][1]; uz = gm.m[1][2];
        fx = gm.m[2][0]; fy = gm.m[2][1]; fz = gm.m[2][2];
    } else if (e->sprite.view_mode == 3) {
        /* Upright billboard (Y axis locked to world up) */
        fx = cam_mat->m[0][2]; fy = 0.0f; fz = cam_mat->m[2][2];
        float fl = sqrtf(fx * fx + fz * fz);
        if (fl > 1e-5f) { fx /= fl; fz /= fl; } else { fx = 0.0f; fz = 1.0f; }
        ux = 0.0f; uy = 1.0f; uz = 0.0f;
        rx = fz; ry = 0.0f; rz = -fx;
    } else {
        /* Fixed camera-facing billboard (mode 1 default, mode 4 upright-roll) */
        rx = cam_mat->m[0][0]; ry = cam_mat->m[1][0]; rz = cam_mat->m[2][0];
        ux = cam_mat->m[0][1]; uy = cam_mat->m[1][1]; uz = cam_mat->m[2][1];
        fx = cam_mat->m[0][2]; fy = cam_mat->m[1][2]; fz = cam_mat->m[2][2];
    }

    float rrx = (rx * ca + ux * sa) * sx;
    float rry = (ry * ca + uy * sa) * sx;
    float rrz = (rz * ca + uz * sa) * sx;
    float rux = (-rx * sa + ux * ca) * sy;
    float ruy = (-ry * sa + uy * ca) * sy;
    float ruz = (-rz * sa + uz * ca) * sy;

    GfxMat4 out;
    out.m[0][0] = rrx; out.m[0][1] = rry; out.m[0][2] = rrz; out.m[0][3] = 0.0f;
    out.m[1][0] = rux; out.m[1][1] = ruy; out.m[1][2] = ruz; out.m[1][3] = 0.0f;
    out.m[2][0] = fx;  out.m[2][1] = fy;  out.m[2][2] = fz;  out.m[2][3] = 0.0f;
    out.m[3][0] = gm.m[3][0]; out.m[3][1] = gm.m[3][1]; out.m[3][2] = gm.m[3][2]; out.m[3][3] = 1.0f;
    return out;
}

static int32_t scene_get_render_items(void *user, float tween, const GfxRenderItem **out_items) {
    BBWorld *w = (BBWorld *)user;
    ensure_scene_buffers(w->entity_hwm + 1, w->surface_hwm + w->entity_hwm + 2,
                         (w->entity_hwm + 1) * 4 + 1);

    /* Find primary camera transform for billboard sprites. */
    BBMat4 primary_cam = bb_mat4_identity();
    int has_cam = 0;
    for (int32_t i = 1; i <= w->entity_hwm; ++i) {
        BBEntity *ce = &w->entities[i];
        if (ce->used && ce->visible && ce->kind == BB_ENT_CAMERA) {
            bb_ent_update_world(w, i);
            primary_cam = interp_world_mat(w, ce, tween);
            has_cam = 1;
            if (ce->order == 0) break;
        }
    }

    int32_t item_n = 0;
    int32_t surf_n = 0;
    int32_t vert_n = 0;

    for (int32_t i = 1; i <= w->entity_hwm; ++i) {
        BBEntity *e = &w->entities[i];
        if (!e->used || !e->visible) continue;

        if (e->kind == BB_ENT_SPRITE) {
            float hx = e->sprite.handle_x;
            float hy = e->sprite.handle_y;
            float x0 = -1.0f - hx, x1 = 1.0f - hx;
            float y0 = -1.0f - hy, y1 = 1.0f - hy;
            GfxVertex *gv = &g_scene.verts[vert_n];
            gv[0] = (GfxVertex){ x0, y1, 0.0f, 0.0f, 0.0f, -1.0f, 0xFFFFFFFFu, 0.0f, 0.0f, 0.0f, 0.0f };
            gv[1] = (GfxVertex){ x1, y1, 0.0f, 0.0f, 0.0f, -1.0f, 0xFFFFFFFFu, 1.0f, 0.0f, 1.0f, 0.0f };
            gv[2] = (GfxVertex){ x1, y0, 0.0f, 0.0f, 0.0f, -1.0f, 0xFFFFFFFFu, 1.0f, 1.0f, 1.0f, 1.0f };
            gv[3] = (GfxVertex){ x0, y0, 0.0f, 0.0f, 0.0f, -1.0f, 0xFFFFFFFFu, 0.0f, 1.0f, 0.0f, 1.0f };
            vert_n += 4;

            GfxSurfaceDesc *gs = &g_scene.surfs[surf_n++];
            memset(gs, 0, sizeof(*gs));
            gs->mesh_id      = (uint32_t)i;
            gs->surface_id   = 0x80000000u | (uint32_t)i;
            gs->version      = e->dirty_version + 1u;
            gs->vertices     = gv;
            gs->vertex_count = 4u;
            gs->indices      = kSpriteIndices;
            gs->index_count  = 6u;
            gs->tex0         = e->tex[0];
            gs->tex1         = e->tex[1];
            gs->tex0_frame   = e->tex_frame[0];
            gs->tex1_frame   = e->tex_frame[1];
            gs->color_r      = 1.0f;
            gs->color_g      = 1.0f;
            gs->color_b      = 1.0f;
            gs->alpha        = 1.0f;
            gs->fx           = e->fx | GFX_FX_DISABLE_CULL;
            gs->blend        = e->blend;

            GfxRenderItem *ri = &g_scene.items[item_n++];
            memset(ri, 0, sizeof(*ri));
            ri->entity_handle = i;
            ri->world         = build_sprite_world(w, e, tween, &primary_cam, has_cam);
            ri->order         = e->order;
            ri->color_r       = e->color_r / 255.0f;
            ri->color_g       = e->color_g / 255.0f;
            ri->color_b       = e->color_b / 255.0f;
            ri->alpha         = e->alpha;
            ri->fx            = e->fx | GFX_FX_DISABLE_CULL;
            ri->blend         = e->blend;
            ri->surfaces      = gs;
            ri->surface_count = 1;
            continue;
        }

        if (e->kind != BB_ENT_MESH || e->surface_count <= 0) continue;
        bb_ent_update_world(w, i);
        BBMat4 wm = interp_world_mat(w, e, tween);

        GfxRenderItem *ri = &g_scene.items[item_n++];
        memset(ri, 0, sizeof(*ri));
        ri->entity_handle = i;
        ri->world         = bb_to_gfx_mat4(&wm);
        ri->order         = e->order;
        ri->color_r       = e->color_r / 255.0f;
        ri->color_g       = e->color_g / 255.0f;
        ri->color_b       = e->color_b / 255.0f;
        ri->alpha         = e->alpha;
        ri->fx            = e->fx;
        ri->blend         = e->blend;
        ri->surfaces      = &g_scene.surfs[surf_n];

        int32_t local_sc = 0;
        for (int32_t sidx = 0; sidx < e->surface_count; ++sidx) {
            int32_t sh = e->surfaces[sidx];
            if (sh <= 0 || sh > w->surface_hwm || !w->surfaces[sh].used) continue;
            const BBSurface *sf = &w->surfaces[sh];
            if (sf->vert_count == 0u || sf->idx_count == 0u) continue;

            const GfxVertex *gv = get_cached_surface_verts(w, sh, sf);

            GfxSurfaceDesc *gs = &g_scene.surfs[surf_n++];
            memset(gs, 0, sizeof(*gs));
            gs->mesh_id      = (uint32_t)i;
            gs->surface_id   = (uint32_t)sh;
            gs->version      = sf->dirty_version;
            gs->vertices     = gv;
            gs->vertex_count = sf->vert_count;
            gs->indices      = &w->indices[sf->idx_start];
            gs->index_count  = sf->idx_count;

            if (sf->has_brush) {
                gs->tex0       = sf->brush_tex[0] ? sf->brush_tex[0] : e->tex[0];
                gs->tex1       = sf->brush_tex[1] ? sf->brush_tex[1] : e->tex[1];
                gs->tex0_frame = sf->brush_tex[0] ? sf->brush_tex_frame[0] : e->tex_frame[0];
                gs->tex1_frame = sf->brush_tex[1] ? sf->brush_tex_frame[1] : e->tex_frame[1];
                gs->color_r    = sf->brush_r / 255.0f;
                gs->color_g    = sf->brush_g / 255.0f;
                gs->color_b    = sf->brush_b / 255.0f;
                gs->alpha      = sf->brush_alpha;
                gs->fx         = sf->brush_fx;
                gs->blend      = sf->brush_blend;
            } else if (sf->brush > 0 && sf->brush <= w->brush_hwm && w->brushes[sf->brush].used) {
                const BBBrush *br = &w->brushes[sf->brush];
                gs->tex0       = br->tex[0] ? br->tex[0] : e->tex[0];
                gs->tex1       = br->tex[1] ? br->tex[1] : e->tex[1];
                gs->tex0_frame = br->tex[0] ? br->tex_frame[0] : e->tex_frame[0];
                gs->tex1_frame = br->tex[1] ? br->tex_frame[1] : e->tex_frame[1];
                gs->color_r    = br->r / 255.0f;
                gs->color_g    = br->g / 255.0f;
                gs->color_b    = br->b / 255.0f;
                gs->alpha      = br->alpha;
                gs->fx         = br->fx;
                gs->blend      = br->blend;
            } else {
                gs->tex0       = e->tex[0];
                gs->tex1       = e->tex[1];
                gs->tex0_frame = e->tex_frame[0];
                gs->tex1_frame = e->tex_frame[1];
                gs->color_r    = 1.0f;
                gs->color_g    = 1.0f;
                gs->color_b    = 1.0f;
                gs->alpha      = 1.0f;
                gs->fx         = 0;
                gs->blend      = 0;
            }
            local_sc++;
        }
        ri->surface_count = local_sc;
    }

    *out_items = g_scene.items;
    return item_n;
}

static int32_t world_tex_loader_cb(void *user, const char *path, int32_t flags) {
    (void)user;
    return bb_gfx_load_texture(path, flags);
}

/* -------------------------------------------------------------------------- */
/* Host Frame / Flip Hook                                                     */
/* -------------------------------------------------------------------------- */

static struct {
    AppOptions opts;
    int              frame_count;
    int              captured;
    int              trace_count;
    int              pending_lobby;
    int              pending_match_start;
    uint32_t         pending_match_seed;
    int              pending_match_np;
    TRRollbackBridge bridge;
    int              bridge_active;
    GrandPrixState   gp;
    int              gp_in_race;
    int              gp_race_scored;
    int              gp_pending_transition; /* 0 = none, 1 = next race (L_01bcfb), 2 = exit to menu (L_01e702) */
} g_app;

/* Called from bb_fn__fgamenew main loop (L_01e03e).
 * Returns 1 to jump to L_01bcfb (next race), 2 to jump to L_01e702 (exit to menu), 0 for normal tick. */
int tr_gp_poll_transition(BBState *s) {
    int t = g_app.gp_pending_transition;
    (void)s;
    if (t != 0) {
        g_app.gp_pending_transition = 0;
        fprintf(stderr, "[gp-nav] Executing transition=%d (stage %d/%d)\n",
                t, g_app.gp.current_stage + 1, g_app.gp.total_stages);
        fflush(stderr);
    }
    return t;
}

static uint32_t gp_stage_seed(uint32_t base_seed, int stage_idx) {
    uint32_t s = base_seed ^ (uint32_t)(stage_idx * 0x9E3779B9u);
    return s ? s : 0x1234u;
}

/* Invoked by lifted bb_fn__fgamenew right before _ftrackload("Gfx\\" + _vgamerace\name).
 * Walks the _tgamerace linked list to the active Grand Prix / Single / Random track index. */
void tr_gp_apply_track_override(BBState *s) {
    int target;
    uint32_t head;
    uint32_t cur;
    if (!s || !g_app.gp.active) return;
    if (g_app.gp.current_stage < 0 || g_app.gp.current_stage >= g_app.gp.total_stages) return;
    target = (int)g_app.gp.playlist[g_app.gp.current_stage];
    if (target < 0 || target >= (int)NET_STAGE_COUNT) return;

    /* _vgamerace currently points at the first _tgamerace object */
    head = bb_r32(s, BB_DATA_ADDR(0x52cf4u));
    cur = head;
    for (int i = 0; i < target && cur != 0u; ++i) {
        uint32_t next = bb_r32(s, cur + BB_OBJ_OFF_NEXT);
        if (next == 0u || next == BB_DATA_ADDR(0x53474u) || next == cur) break;
        cur = next;
    }
    if (cur != 0u && cur != head) {
        bb_w32(s, BB_DATA_ADDR(0x52cf4u), cur);
    }
    fprintf(stderr, "[gp-track] Stage %d/%d -> Track %d (mode=%d)\n",
            g_app.gp.current_stage + 1, g_app.gp.total_stages, target, g_app.gp.match_mode);
    fflush(stderr);
}

static void get_online_cam_override(int32_t *hide_cam, int32_t *full_cam) {
    *hide_cam = 0;
    *full_cam = 0;
    if (g_app.bridge_active && g_app.bridge.net_open && g_app.bridge.bb) {
        int32_t cam1 = (int32_t)bb_r32(g_app.bridge.bb, BB_DATA_ADDR(0x52c80u)); /* _vgamecamera */
        int32_t cam2 = (int32_t)bb_r32(g_app.bridge.bb, BB_DATA_ADDR(0x52c88u)); /* _vgamecamera2 */
        if (cam1 > 0 && cam2 > 0) {
            int local_slot = g_app.bridge.rb.cfg.local_player;
            *hide_cam = (local_slot == 0) ? cam2 : cam1;
            *full_cam = (local_slot == 0) ? cam1 : cam2;
        }
    }
}

static int g_sym_ring[32];
static uint32_t g_sym_ring_pos = 0u;

static void dump_sym_ring(void) {
    fprintf(stderr, "[ring] last 32 rt calls before exit:\n");
    for (uint32_t i = 0; i < 32u; ++i) {
        fprintf(stderr, " %d", g_sym_ring[(g_sym_ring_pos + i) & 31u]);
    }
    fprintf(stderr, "\n");
    fflush(stderr);
}

static LONG WINAPI crash_handler(EXCEPTION_POINTERS *ep) {
    fprintf(stderr, "[CRASH] code=0x%08lx addr=%p\n",
            (unsigned long)ep->ExceptionRecord->ExceptionCode,
            ep->ExceptionRecord->ExceptionAddress);
    dump_sym_ring();
    return EXCEPTION_EXECUTE_HANDLER;
}

static void on_rt_trace(BBState *s, int sym_id) {
    g_app.trace_count++;
    g_sym_ring[g_sym_ring_pos++ & 31u] = sym_id;
    /* Trace LoadTexture / LoadAnimTexture / ClsColor / CameraClsColor */
    if (sym_id == 157 || sym_id == 162 || sym_id == 64 || sym_id == 49 || sym_id == 59 || sym_id == 195) {
        uint32_t esp0 = s->esp;
        uint32_t sa0 = bb_r32(s, esp0);
        const char *c0 = ((sym_id == 157 || sym_id == 162 || sym_id == 59 || sym_id == 195) &&
                          sa0 >= BB_STR_BASE && sa0 < BB_STR_BASE + s->arena.str_used) ? bb_str_cstr(s, sa0) : NULL;
        void (*saved)(BBState *, int) = s->cb.on_rt_call;
        s->cb.on_rt_call = NULL;
        bb_rt_call(s, sym_id);
        s->cb.on_rt_call = saved;
        if (sym_id == 157 || sym_id == 162) {
            if (c0 && c0[0]) {
                fprintf(stderr, "[tex] sym=%d \"%s\" -> id=%u\n", sym_id, c0, s->eax);
                fflush(stderr);
            }
        } else if (sym_id == 64) {
            fprintf(stderr, "[clscolor] frame=%d\n", g_app.frame_count);
            fflush(stderr);
        }
        return;
    }
    if (g_app.trace_count <= 5) {
        fprintf(stderr, "[trace #%d] sym=%d esp=0x%x eax=0x%x\n",
                g_app.trace_count, sym_id, s->esp, s->eax);
        fflush(stderr);
    }
    void (*saved)(BBState *, int) = s->cb.on_rt_call;
    s->cb.on_rt_call = NULL;
    bb_rt_call(s, sym_id);
    s->cb.on_rt_call = saved;
}

static void dump_scene_state(BBState *s, int frame) {
    BBWorld *w = g_scene.world;
    if (!w) return;
    fprintf(stderr, "=== SCENE DUMP frame=%d hwm=%d draw_calls=%u gfx_errs=%u ===\n",
            frame, w->entity_hwm, gfx_get_draw_calls(), gfx_get_error_count());
    for (int32_t i = 1; i <= w->entity_hwm; ++i) {
        BBEntity *e = &w->entities[i];
        if (!e->used || e->kind != BB_ENT_CAMERA) continue;
        bb_ent_update_world(w, i);
        fprintf(stderr, "  CAM#%d vis=%d par=%d ord=%d pos=(%.1f,%.1f,%.1f) vp=(%d,%d,%d,%d) cls=%d clsz=%d rgb=(%.0f,%.0f,%.0f) rng=(%.2f,%.1f) zoom=%.2f fwd=(%.2f,%.2f,%.2f)\n",
                i, e->visible ? 1 : 0, e->parent, e->order,
                e->world_pos.x, e->world_pos.y, e->world_pos.z,
                e->cam.vp_x, e->cam.vp_y, e->cam.vp_w, e->cam.vp_h,
                e->cam.cls_color, e->cam.cls_zbuffer,
                e->cam.cls_r, e->cam.cls_g, e->cam.cls_b,
                e->cam.range_near, e->cam.range_far, e->cam.zoom,
                e->world_mat.m[0][2], e->world_mat.m[1][2], e->world_mat.m[2][2]);
    }
    int n_mesh = 0, n_sprite = 0, n_vis_mesh = 0, n_vis_sprite = 0, n_shown = 0, n_nan = 0;
    for (int32_t i = 1; i <= w->entity_hwm; ++i) {
        BBEntity *e = &w->entities[i];
        if (!e->used) continue;
        if (!isfinite(e->world_pos.x) || !isfinite(e->world_pos.y) || !isfinite(e->world_pos.z)) n_nan++;
        if (e->kind == BB_ENT_MESH) { n_mesh++; if (e->visible) n_vis_mesh++; }
        if (e->kind == BB_ENT_SPRITE) { n_sprite++; if (e->visible) n_vis_sprite++; }
        if (e->visible) n_shown++;
    }
    fprintf(stderr, "  totals: vis=%d mesh=%d(vis=%d) sprite=%d(vis=%d) nan_pos=%d\n",
            n_shown, n_mesh, n_vis_mesh, n_sprite, n_vis_sprite, n_nan);
    for (int32_t i = 1; i <= w->entity_hwm; ++i) {
        BBEntity *e = &w->entities[i];
        if (!e->used || !e->visible || (e->kind != BB_ENT_MESH && e->kind != BB_ENT_SPRITE)) continue;
        int32_t tot_vc = 0;
        for (int32_t si = 0; si < e->surface_count; ++si) {
            int32_t sh = e->surfaces[si];
            if (sh > 0 && sh <= w->surface_hwm) {
                tot_vc += w->surfaces[sh].vert_count;
            }
        }
        int32_t sh0 = e->surface_count > 0 ? e->surfaces[0] : 0;
        const BBSurface *sf = (sh0 > 0 && sh0 <= w->surface_hwm) ? &w->surfaces[sh0] : NULL;
        if (e->parent == 0 || e->parent == 930 || e->parent == 931 || i == 286 || i == 287 || tot_vc > 200 || e->order < -900) {
            fprintf(stderr, "  E#%d k=%d par=%d ord=%d sc=%d vc=%d wpos=(%.1f,%.1f,%.1f) scl=(%.2f,%.2f,%.2f) a=%.2f fx=%d etex=%d hb=%d btex=%d\n",
                    i, e->kind, e->parent, e->order, e->surface_count, tot_vc,
                    e->world_pos.x, e->world_pos.y, e->world_pos.z,
                    e->scale.x, e->scale.y, e->scale.z,
                    e->alpha, e->fx, e->tex[0], sf ? (int)sf->has_brush : -1, sf ? sf->brush_tex[0] : -1);
        }
    }
    fprintf(stderr, "  fade: cur=%.3f dir=%.3f complete=%u ent=%u\n",
            bb_rf32(s, BB_ADDR__vfadecurrent), bb_rf32(s, BB_ADDR__vfadedir),
            bb_r32(s, BB_ADDR__vfadecomplete), bb_r32(s, BB_DATA_ADDR(0x52c60u)));
    fflush(stderr);
}

static void on_frame_flip(BBState *s, int mode) {
    (void)mode;
    if (!g_app.opts.headless) {
        if (!plat_pump_events()) {
            s->should_quit = 1u;
            exit(0);
        }
    }
    g_app.frame_count++;
    if (g_app.frame_count == 1 && !g_app.opts.headless) {
        int32_t lw = bb_gfx_graphics_width();
        int32_t lh = bb_gfx_graphics_height();
        if (lw > 0 && lh > 0) {
            plat_set_logical_size(lw, lh);
        }
    }
    if (g_app.opts.trace && (g_app.frame_count == 800 || g_app.frame_count == 1100)) {
        dump_scene_state(s, g_app.frame_count);
    }
    if (g_app.opts.trace && g_app.frame_count <= 5) {
        fprintf(stderr, "[flip #%d] draw_calls=%u gfx_errs=%u entities=%d surfs=%d verts=%u\n",
                g_app.frame_count, gfx_get_draw_calls(), gfx_get_error_count(),
                g_scene.world ? g_scene.world->entity_hwm : 0,
                g_scene.world ? g_scene.world->surface_hwm : 0,
                g_scene.world ? g_scene.world->vert_hwm : 0u);
        fflush(stderr);
    }
    if (g_app.opts.click_frame > 0) {
        if (g_app.frame_count == g_app.opts.click_frame) {
            plat_inject_mouse_move(g_app.opts.click_x, g_app.opts.click_y);
        } else if (g_app.frame_count == g_app.opts.click_frame + 5) {
            plat_inject_mouse_button(1, 1);
        } else if (g_app.frame_count == g_app.opts.click_frame + 10) {
            plat_inject_mouse_button(1, 0);
        }
    }
    if (g_app.opts.click_frame2 > 0) {
        if (g_app.frame_count == g_app.opts.click_frame2) {
            plat_inject_mouse_move(g_app.opts.click_x2, g_app.opts.click_y2);
        } else if (g_app.frame_count == g_app.opts.click_frame2 + 5) {
            plat_inject_mouse_button(1, 1);
        } else if (g_app.frame_count == g_app.opts.click_frame2 + 10) {
            plat_inject_mouse_button(1, 0);
        }
    }
    if (g_app.opts.click_frame3 > 0) {
        if (g_app.frame_count == g_app.opts.click_frame3) {
            plat_inject_mouse_move(g_app.opts.click_x3, g_app.opts.click_y3);
        } else if (g_app.frame_count == g_app.opts.click_frame3 + 5) {
            plat_inject_mouse_button(1, 1);
        } else if (g_app.frame_count == g_app.opts.click_frame3 + 10) {
            plat_inject_mouse_button(1, 0);
        }
    }
    if (g_app.opts.click_frame4 > 0) {
        if (g_app.frame_count == g_app.opts.click_frame4) {
            plat_inject_mouse_move(g_app.opts.click_x4, g_app.opts.click_y4);
        } else if (g_app.frame_count == g_app.opts.click_frame4 + 5) {
            plat_inject_mouse_button(1, 1);
        } else if (g_app.frame_count == g_app.opts.click_frame4 + 10) {
            plat_inject_mouse_button(1, 0);
        }
    }
    if (g_app.opts.trace) {
        static uint32_t last_fcomp = 999, last_gtype = 999, last_gcam = 999;
        uint32_t fcomp = bb_r32(s, BB_DATA_ADDR(0x52c70u));
        uint32_t gtype = bb_r32(s, BB_DATA_ADDR(0x52cecu));
        uint32_t gcam  = bb_r32(s, BB_DATA_ADDR(0x52c80u));
        if ((g_app.frame_count % 50 == 0) || fcomp != last_fcomp || gtype != last_gtype || gcam != last_gcam) {
            float fc = 0.0f;
            uint32_t fcu = bb_r32(s, BB_DATA_ADDR(0x52c6cu));
            memcpy(&fc, &fcu, 4);
            fprintf(stderr, "[f %d] fcomp=%u fdir=%u fcur=%.2f gtype=%u npl=%u gcam=%u mcam=%u\n",
                    g_app.frame_count, fcomp, bb_r32(s, BB_DATA_ADDR(0x52c68u)), fc,
                    gtype, bb_r32(s, BB_DATA_ADDR(0x52ec4u)), gcam, bb_r32(s, BB_DATA_ADDR(0x52e68u)));
            fflush(stderr);
            last_fcomp = fcomp; last_gtype = gtype; last_gcam = gcam;
        }
    }
    if (g_app.pending_lobby || (!g_app.opts.headless && bb_plat_key_hit(LOBBY_DIK_F2))) {
        int was_pending = g_app.pending_lobby;
        g_app.pending_lobby = 0;
        LobbyMenuOptions lopt;
        LobbyMenuOutcome lout;
        memset(&lopt, 0, sizeof(lopt));
        lopt.save_dir          = g_app.opts.save_dir;
        lopt.discovery_url     = g_app.opts.discovery_url;
        lopt.initial_host_name = was_pending ? g_app.opts.lan_host_name : NULL;
        lopt.max_players       = g_app.opts.max_players;
        lopt.game_port         = g_app.opts.port ? g_app.opts.port : 7000u;
        lopt.max_frames        = g_app.opts.max_frames;
        lopt.capture_frame     = g_app.opts.capture_frames;
        lopt.capture_bmp       = g_app.opts.capture_bmp;
        (void)lobby_menu_run(&lopt, &lout);
        fprintf(stderr,
                "[lobby-exit] result=%d is_host=%d use_eos=%d slot=%d np=%d seed=0x%08x peer=%s\n",
                lout.result, lout.is_host, lout.use_eos, lout.assigned_slot,
                lout.num_players, lout.match_seed,
                lout.eos_peer_puid[0] ? lout.eos_peer_puid : "(none)");
        fflush(stderr);
        if (lout.result == LOBBY_MENU_RESULT_QUIT) {
            s->should_quit = 1u;
        } else if (lout.result == LOBBY_MENU_RESULT_START_HOST ||
                   lout.result == LOBBY_MENU_RESULT_START_JOIN) {
            if (g_app.bridge_active) {
                rb_bridge_set_active(NULL);
                rb_bridge_shutdown(&g_app.bridge);
                g_app.bridge_active = 0;
            }
            TRRollbackBridgeConfig bcfg;
            memset(&bcfg, 0, sizeof(bcfg));
            bcfg.mode            = lout.is_host ? NET_MODE_HOST : NET_MODE_JOIN;
            bcfg.port            = lout.game_port;
            bcfg.join_host       = lout.join_ip[0] ? lout.join_ip : g_app.opts.join_host;
            bcfg.use_eos         = lout.use_eos;
            bcfg.eos_peer_puid   = lout.eos_peer_puid[0] ? lout.eos_peer_puid : NULL;
            bcfg.num_players     = (lout.num_players >= 2) ? lout.num_players : 2;
            bcfg.local_slot      = lout.assigned_slot;
            bcfg.input_delay     = g_app.opts.delay;
            bcfg.rollback_window = g_app.opts.rollback;
            bcfg.base_time_ms    = 0u;
            bcfg.seed            = lout.match_seed ? lout.match_seed : 0x1234u;
            g_app.bridge_active = rb_bridge_init(&g_app.bridge, s, g_scene.world, &bcfg);
            if (g_app.bridge_active) {
                rb_bridge_set_active(&g_app.bridge);
            }
            /* Trigger _fmenunew to exit cleanly into GameNew(0).
             * If the game is still in LoadGame() (_vmenucamera == 0), defer until
             * _fmenunew is actually running so its init doesn't overwrite our writes. */
            g_app.pending_match_start = 1;
            g_app.pending_match_seed  = bcfg.seed ? bcfg.seed : 0x1234u;
            g_app.pending_match_np    = bcfg.num_players;

            /* Populate Grand Prix / Single / Random series state */
            memset(&g_app.gp, 0, sizeof(g_app.gp));
            g_app.gp.active        = 1;
            g_app.gp.match_mode    = lout.match_mode;
            g_app.gp.total_stages  = (lout.stage_count > 0 && lout.stage_count <= (int)NET_STAGE_COUNT)
                                         ? lout.stage_count : 1;
            g_app.gp.current_stage = 0;
            memcpy(g_app.gp.playlist, lout.playlist, sizeof(g_app.gp.playlist));
            g_app.gp.match_seed    = g_app.pending_match_seed;
            g_app.gp.num_players   = bcfg.num_players;
            g_app.gp.local_slot    = bcfg.local_slot;
            g_app.gp.is_host       = lout.is_host;
            g_app.gp.use_eos       = lout.use_eos;
            g_app.gp.game_port     = lout.game_port;
            strncpy_s(g_app.gp.join_ip, sizeof(g_app.gp.join_ip), lout.join_ip, _TRUNCATE);
            strncpy_s(g_app.gp.eos_peer_puid, sizeof(g_app.gp.eos_peer_puid), lout.eos_peer_puid, _TRUNCATE);
            strncpy_s(g_app.gp.lobby_name, sizeof(g_app.gp.lobby_name), lout.lobby_name, _TRUNCATE);
            for (int i = 0; i < (int)NET_MAX_PLAYERS; ++i) {
                strncpy_s(g_app.gp.player_names[i], sizeof(g_app.gp.player_names[i]),
                          lout.player_names[i][0] ? lout.player_names[i] : "RACER", _TRUNCATE);
            }
            g_app.gp_in_race     = 1;
            g_app.gp_race_scored = 0;
            fprintf(stderr, "[gp-init] mode=%d stages=%d first_track=%d seed=0x%08x\n",
                    g_app.gp.match_mode, g_app.gp.total_stages,
                    (int)g_app.gp.playlist[0], g_app.gp.match_seed);
            fflush(stderr);
        }
        bb_plat_flush_keys();
        bb_plat_flush_mouse();
    }
    if (g_app.gp.active && g_app.gp_in_race && !g_app.gp_race_scored &&
        bb_r32(s, BB_DATA_ADDR(0x52cacu)) == 6u) {
        /* Race finished (scoreboard state): record placements & award Grand Prix points */
        g_app.gp_race_scored = 1;
        for (int p = 0; p < g_app.gp.num_players && p < (int)NET_MAX_PLAYERS; ++p) {
            int place = 0;
            uint32_t obj = g_app.bridge_active ? g_app.bridge.slot_player_obj[p] : 0u;
            if (obj != 0u && obj + BB_OBJ_OFF_FIELDS + 4u <= s->mem_size) {
                uint32_t flds = bb_r32(s, obj + BB_OBJ_OFF_FIELDS);
                if (flds != 0u && flds + 0x9Cu <= s->mem_size) {
                    int32_t raw_place = (int32_t)bb_r32(s, flds + 0x98u);
                    if (raw_place >= 0 && raw_place < 8) {
                        place = raw_place + 1;
                    }
                }
            }
            g_app.gp.last_race_place[p] = place;
            g_app.gp.last_race_pts[p]   = (place > 0) ? net_gp_points_for_place(place) : 0;
            g_app.gp.points[p]         += g_app.gp.last_race_pts[p];
        }
        if (g_app.gp.match_mode != (int)NET_MATCH_SINGLE || g_app.gp.total_stages > 1) {
            int action = lobby_menu_standings_run(&g_app.gp, NULL);
            if (action < 0) {
                s->should_quit = 1u;
            } else if (action == 1 && g_app.gp.current_stage + 1 < g_app.gp.total_stages) {
                /* Advance to next race in Grand Prix / Random series */
                g_app.gp.current_stage++;
                g_app.gp_race_scored = 0;
                uint32_t next_seed = gp_stage_seed(g_app.gp.match_seed, g_app.gp.current_stage);
                if (g_app.bridge_active) {
                    rb_bridge_set_active(NULL);
                    rb_bridge_shutdown(&g_app.bridge);
                    g_app.bridge_active = 0;
                }
                TRRollbackBridgeConfig bcfg;
                memset(&bcfg, 0, sizeof(bcfg));
                bcfg.mode            = g_app.gp.is_host ? NET_MODE_HOST : NET_MODE_JOIN;
                bcfg.port            = g_app.gp.game_port;
                bcfg.join_host       = g_app.gp.join_ip[0] ? g_app.gp.join_ip : g_app.opts.join_host;
                bcfg.use_eos         = g_app.gp.use_eos;
                bcfg.eos_peer_puid   = g_app.gp.eos_peer_puid[0] ? g_app.gp.eos_peer_puid : NULL;
                bcfg.num_players     = g_app.gp.num_players;
                bcfg.local_slot      = g_app.gp.local_slot;
                bcfg.input_delay     = g_app.opts.delay;
                bcfg.rollback_window = g_app.opts.rollback;
                bcfg.base_time_ms    = 0u;
                bcfg.seed            = next_seed;
                g_app.bridge_active  = rb_bridge_init(&g_app.bridge, s, g_scene.world, &bcfg);
                if (g_app.bridge_active) {
                    rb_bridge_set_active(&g_app.bridge);
                }
                s->sim_rng_state = next_seed;
                g_app.gp_pending_transition = 1; /* jump cleanly to L_01bcfb inside _fgamenew */
            } else {
                g_app.gp.active  = 0;
                g_app.gp_in_race = 0;
                g_app.gp_pending_transition = 2; /* jump cleanly to L_01e702 (back to menu) */
            }
        } else {
            g_app.gp.active  = 0;
            g_app.gp_in_race = 0;
        }
        bb_plat_flush_keys();
        bb_plat_flush_mouse();
    }
    if (g_app.pending_match_start && bb_r32(s, BB_DATA_ADDR(0x52e68u)) != 0u) {
        g_app.pending_match_start = 0;
        /* Single full-screen camera + single HUD on every peer; direct N-player hook
         * in rollback_bridge.c / _fplayerupdate maps slots 0..np-1 to inputs[slot]. */
        bb_w32(s, BB_DATA_ADDR(0x52ec4u), 0u);
        s->sim_rng_state = g_app.pending_match_seed;
        bb_w32(s, BB_DATA_ADDR(0x52c70u), 2u); /* _vfadecomplete = 2 (exit menu loop) */
        if (s->ebp > 0x40u && s->ebp < s->mem_size) {
            bb_w32(s, (uint32_t)(s->ebp - 0x38u), 2u); /* MenuNew return code = 2 -> GameNew(0) */
        }
        fprintf(stderr, "[lobby-start] Triggered GameNew(0) seed=0x%08x np=%d ebp=0x%08x\n",
                g_app.pending_match_seed, g_app.pending_match_np, (unsigned)s->ebp);
        fflush(stderr);
    }
    if (g_app.opts.capture_bmp && !g_app.captured &&
        g_app.frame_count >= (g_app.opts.capture_frames > 0 ? g_app.opts.capture_frames : 1)) {
        if (gfx_capture_bmp(g_app.opts.capture_bmp)) {
            printf("[recomp] Captured backbuffer frame %d -> %s\n",
                   g_app.frame_count, g_app.opts.capture_bmp);
        } else {
            fprintf(stderr, "[recomp] Failed to capture BMP -> %s\n", g_app.opts.capture_bmp);
        }
        fflush(stdout);
        g_app.captured = 1;
    }
    if (g_app.opts.max_frames > 0 && g_app.frame_count >= g_app.opts.max_frames) {
        printf("[recomp] Reached --max-frames %d, exiting cleanly.\n", g_app.opts.max_frames);
        fflush(stdout);
        s->should_quit = 1u;
        exit(0);
    }
}

static void on_runtime_error(BBState *s, const char *msg) {
    fprintf(stderr, "[recomp ERROR] %s\n", msg ? msg : "(null)");
    plat_runtime_error(msg ? msg : "Runtime error");
    s->should_quit = 1u;
}

static void on_window_resize(int32_t w, int32_t h, void *user) {
    (void)user;
    if (w > 0 && h > 0 && gfx_is_initialized()) {
        gfx_resize(w, h);
        plat_set_logical_size(w, h);
    }
}

/* -------------------------------------------------------------------------- */
/* Main                                                                       */
/* -------------------------------------------------------------------------- */

static char g_resolved_data_dir[MAX_PATH];
static char g_resolved_save_dir[MAX_PATH];

static int is_dir_exists(const char *path) {
    DWORD attr;
    if (!path || !path[0]) return 0;
    attr = GetFileAttributesA(path);
    return (attr != INVALID_FILE_ATTRIBUTES) && ((attr & FILE_ATTRIBUTE_DIRECTORY) != 0);
}

static int get_exe_dir(char *out, size_t cap) {
    DWORD n;
    char *slash;
    if (!out || cap == 0) return 0;
    n = GetModuleFileNameA(NULL, out, (DWORD)cap);
    if (n == 0 || n >= cap) {
        out[0] = '\0';
        return 0;
    }
    slash = strrchr(out, '\\');
    if (!slash) slash = strrchr(out, '/');
    if (!slash) {
        out[0] = '\0';
        return 0;
    }
    *slash = '\0';
    return 1;
}

static int mount_data_dir(AppOptions *o) {
    if (o->data_dir && o->data_dir[0]) {
        if (!vfs_set_root(o->data_dir)) {
            fprintf(stderr, "[recomp] Failed to mount --data %s\n", o->data_dir);
            return 0;
        }
        if (GetFullPathNameA(o->data_dir, (DWORD)sizeof(g_resolved_data_dir),
                             g_resolved_data_dir, NULL) > 0) {
            o->data_dir = g_resolved_data_dir;
        }
    } else {
        char exe_dir[MAX_PATH];
        char cand[6][MAX_PATH];
        int  num_cand = 0;
        int  found = 0;

        strcpy_s(cand[num_cand++], MAX_PATH, "game_files");
        if (get_exe_dir(exe_dir, sizeof(exe_dir))) {
            sprintf_s(cand[num_cand++], MAX_PATH, "%s\\game_files", exe_dir);
            sprintf_s(cand[num_cand++], MAX_PATH, "%s\\..\\game_files", exe_dir);
            sprintf_s(cand[num_cand++], MAX_PATH, "%s\\..\\..\\game_files", exe_dir);
        }
        strcpy_s(cand[num_cand++], MAX_PATH, "..\\game_files");
        strcpy_s(cand[num_cand++], MAX_PATH, "..\\..\\game_files");

        for (int i = 0; i < num_cand; ++i) {
            if (!is_dir_exists(cand[i])) continue;
            if (vfs_set_root(cand[i])) {
                if (GetFullPathNameA(cand[i], (DWORD)sizeof(g_resolved_data_dir),
                                     g_resolved_data_dir, NULL) > 0) {
                    o->data_dir = g_resolved_data_dir;
                } else {
                    strcpy_s(g_resolved_data_dir, sizeof(g_resolved_data_dir), cand[i]);
                    o->data_dir = g_resolved_data_dir;
                }
                found = 1;
                break;
            }
        }
        if (!found) {
            fprintf(stderr, "[recomp] Failed to locate game_files directory "
                    "(checked CWD and executable parent folders). Pass --data <path>.\n");
            return 0;
        }
    }

    if (!o->save_dir || !o->save_dir[0]) {
        /* Place recomp_save alongside the resolved game_files directory. */
        char parent[MAX_PATH];
        char *slash;
        strcpy_s(parent, sizeof(parent), o->data_dir);
        slash = strrchr(parent, '\\');
        if (!slash) slash = strrchr(parent, '/');
        if (slash) {
            *slash = '\0';
            sprintf_s(g_resolved_save_dir, sizeof(g_resolved_save_dir), "%s\\recomp_save", parent);
        } else {
            strcpy_s(g_resolved_save_dir, sizeof(g_resolved_save_dir), "recomp_save");
        }
        o->save_dir = g_resolved_save_dir;
    }
    return 1;
}

int main(int argc, char **argv) {
    if (!parse_args(argc, argv, &g_app.opts)) {
        return 1;
    }
    rb_bridge_set_trace_enabled(g_app.opts.trace);
    gfx_set_verbose(g_app.opts.trace);

    if (g_app.opts.selftest_rollback) {
        plat_init();
        plat_set_headless_dialogs(1);
        int rc = rb_bridge_selftest();
        plat_shutdown();
        return rc;
    }

    if (!mount_data_dir(&g_app.opts)) {
        return 1;
    }
    if (g_app.opts.save_dir && g_app.opts.save_dir[0]) {
        vfs_set_save_root(g_app.opts.save_dir);
    }

    plat_init();
    plat_set_headless_dialogs(g_app.opts.headless);
    plat_set_arrows_as_numpad(g_app.opts.arrows_as_numpad);
    plat_set_resize_callback(on_window_resize, NULL);

    audio_init(g_app.opts.headless ? 0 : 1);

    if (g_app.opts.headless) {
        if (!gfx_init_headless(800, 600, g_app.opts.force_warp ? true : false)) {
            fprintf(stderr, "[recomp] Failed to init headless D3D11\n");
            audio_shutdown();
            plat_shutdown();
            vfs_shutdown();
            return 1;
        }
    } else {
        if (!plat_create_window(1024, 768, 0, "Tricycle Racers Recomp")) {
            fprintf(stderr, "[recomp] Failed to create Win32 window\n");
            audio_shutdown();
            plat_shutdown();
            vfs_shutdown();
            return 1;
        }
        plat_set_logical_size(1024, 768);
        gfx_set_window((HWND)plat_get_hwnd());
    }

    BBWorld *world = bb_world_create();
    if (!world) {
        fprintf(stderr, "[recomp] Failed to allocate BBWorld\n");
        gfx_shutdown();
        audio_shutdown();
        plat_shutdown();
        vfs_shutdown();
        return 1;
    }
    bb_world_set_active(world);
    bb_world_set_texture_loader(world, world_tex_loader_cb, NULL);

    g_scene.world = world;
    GfxSceneProvider prov;
    memset(&prov, 0, sizeof(prov));
    prov.user             = world;
    prov.get_ambient      = scene_get_ambient;
    prov.get_lights       = scene_get_lights;
    prov.get_cameras      = scene_get_cameras;
    prov.get_render_items = scene_get_render_items;
    gfx_set_scene_provider(&prov);

    BBState state;
    if (!bb_state_init(&state, BB_MEM_SIZE)) {
        fprintf(stderr, "[recomp] Failed to init BBState\n");
        bb_world_destroy(world);
        gfx_shutdown();
        audio_shutdown();
        plat_shutdown();
        vfs_shutdown();
        return 1;
    }
    state.cb.on_frame_flip    = on_frame_flip;
    state.cb.on_runtime_error = on_runtime_error;
    if (g_app.opts.trace) {
        atexit(dump_sym_ring);
        SetUnhandledExceptionFilter(crash_handler);
        state.cb.on_rt_call = on_rt_trace;
    }
    bb_file_set_data_root(g_app.opts.data_dir);
    bb_game_data_init(&state);

    /* In windowed mode, defer --lobby / --lan-host until frame 1 inside
     * on_frame_flip (after Graphics3D initializes the real D3D11 device &
     * swapchain — identical working path as pressing F2). */
    LobbyMenuOutcome last_lobby;
    memset(&last_lobby, 0, sizeof(last_lobby));
    if (g_app.opts.open_lobby) {
        if (g_app.opts.headless) {
            LobbyMenuOptions lopt;
            memset(&lopt, 0, sizeof(lopt));
            lopt.save_dir          = g_app.opts.save_dir;
            lopt.discovery_url     = g_app.opts.discovery_url;
            lopt.initial_host_name = g_app.opts.lan_host_name;
            lopt.max_players       = g_app.opts.max_players;
            lopt.game_port         = g_app.opts.port ? g_app.opts.port : 7000u;
            lopt.max_frames        = g_app.opts.max_frames;
            lopt.capture_frame     = g_app.opts.capture_frames;
            lopt.capture_bmp       = g_app.opts.capture_bmp;
            (void)lobby_menu_run(&lopt, &last_lobby);
            if (last_lobby.result == LOBBY_MENU_RESULT_QUIT) {
                bb_state_destroy(&state);
                free(g_scene.items);
                free(g_scene.surfs);
                free(g_scene.verts);
                gfx_set_scene_provider(NULL);
                bb_world_destroy(world);
                gfx_shutdown();
                audio_shutdown();
                tex_shutdown();
                plat_shutdown();
                vfs_shutdown();
                return 0;
            }
            if (last_lobby.result == LOBBY_MENU_RESULT_START_HOST ||
                last_lobby.result == LOBBY_MENU_RESULT_START_JOIN) {
                g_app.opts.net_mode = last_lobby.is_host ? NET_MODE_HOST : NET_MODE_JOIN;
                g_app.opts.port     = last_lobby.game_port;
                if (last_lobby.join_ip[0]) g_app.opts.join_host = last_lobby.join_ip;
            }
        } else {
            g_app.pending_lobby = 1;
        }
    }

    if (g_app.opts.net_mode != NET_MODE_OFFLINE) {
        TRRollbackBridgeConfig bcfg;
        memset(&bcfg, 0, sizeof(bcfg));
        bcfg.mode            = g_app.opts.net_mode;
        bcfg.port            = g_app.opts.port;
        bcfg.join_host       = g_app.opts.join_host;
        bcfg.num_players     = (last_lobby.num_players >= 2) ? last_lobby.num_players : 2;
        bcfg.local_slot      = last_lobby.assigned_slot;
        bcfg.input_delay     = g_app.opts.delay;
        bcfg.rollback_window = g_app.opts.rollback;
        bcfg.base_time_ms    = 0u;
        bcfg.seed            = last_lobby.match_seed ? last_lobby.match_seed : 0x1234u;
        g_app.bridge_active = rb_bridge_init(&g_app.bridge, &state, world, &bcfg);
        if (g_app.bridge_active) {
            rb_bridge_set_active(&g_app.bridge);
        } else {
            fprintf(stderr, "[recomp] Failed to initialize UDP rollback bridge\n");
        }
    }

    printf("[recomp] Launching Tricycle Racers (__MAIN), data=%s, save=%s, headless=%d\n",
           g_app.opts.data_dir, g_app.opts.save_dir, g_app.opts.headless);

    bb_fn___MAIN(&state);

    if (g_app.bridge_active) {
        rb_bridge_set_active(NULL);
        rb_bridge_shutdown(&g_app.bridge);
        g_app.bridge_active = 0;
    }
    bb_state_destroy(&state);
    free(g_scene.items);
    free(g_scene.surfs);
    free(g_scene.verts);
    gfx_set_scene_provider(NULL);
    bb_world_destroy(world);
    gfx_shutdown();
    audio_shutdown();
    tex_shutdown();
    plat_shutdown();
    vfs_shutdown();
    printf("[recomp] Exited cleanly after %d frames.\n", g_app.frame_count);
    return 0;
}
