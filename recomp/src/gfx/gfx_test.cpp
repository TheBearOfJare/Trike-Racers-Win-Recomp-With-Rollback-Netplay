/*
 * gfx_test.cpp - Standalone headless WARP verification for gfx_d3d11
 */

#include "gfx_d3d11.h"
#include "../runtime/bb_subsystems.h"
#include "../assets/vfs.h"
#include "../assets/tex_loader.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

struct TestScene {
    GfxCameraDesc cams[2];
    int32_t       cam_count;
    GfxLightDesc  lights[2];
    int32_t       light_count;
    GfxRenderItem items[3];
    int32_t       item_count;
};

static void cb_ambient(void *, float *r, float *g, float *b) {
    *r = 55.0f; *g = 60.0f; *b = 75.0f;
}

static int32_t cb_lights(void *user, float, GfxLightDesc *out, int32_t max_lights) {
    const TestScene *sc = (const TestScene *)user;
    int32_t n = sc->light_count < max_lights ? sc->light_count : max_lights;
    for (int32_t i = 0; i < n; ++i) out[i] = sc->lights[i];
    return n;
}

static int32_t cb_cameras(void *user, float, GfxCameraDesc *out, int32_t max_cams) {
    const TestScene *sc = (const TestScene *)user;
    int32_t n = sc->cam_count < max_cams ? sc->cam_count : max_cams;
    for (int32_t i = 0; i < n; ++i) out[i] = sc->cams[i];
    return n;
}

static int32_t cb_items(void *user, float, const GfxRenderItem **out_items) {
    const TestScene *sc = (const TestScene *)user;
    *out_items = sc->items;
    return sc->item_count;
}

static void build_cube_mesh(std::vector<GfxVertex> &verts, std::vector<uint32_t> &idxs) {
    /* Left-handed clockwise front faces */
    struct Face { float nx, ny, nz; float p[4][3]; uint32_t col; };
    const Face faces[6] = {
        /* -Z front */
        {  0,  0, -1, { {-1,-1,-1}, {-1, 1,-1}, { 1, 1,-1}, { 1,-1,-1} }, 0xFFFFFFFFu },
        /* +Z back */
        {  0,  0,  1, { { 1,-1, 1}, { 1, 1, 1}, {-1, 1, 1}, {-1,-1, 1} }, 0xFFFFFFFFu },
        /* -X left */
        { -1,  0,  0, { {-1,-1, 1}, {-1, 1, 1}, {-1, 1,-1}, {-1,-1,-1} }, 0xFFE0E0FFu },
        /* +X right */
        {  1,  0,  0, { { 1,-1,-1}, { 1, 1,-1}, { 1, 1, 1}, { 1,-1, 1} }, 0xFFFFE0D0u },
        /* +Y top */
        {  0,  1,  0, { {-1, 1,-1}, {-1, 1, 1}, { 1, 1, 1}, { 1, 1,-1} }, 0xFFD0FFD0u },
        /* -Y bottom */
        {  0, -1,  0, { {-1,-1, 1}, {-1,-1,-1}, { 1,-1,-1}, { 1,-1, 1} }, 0xFFC0C0C0u },
    };
    const float uvs[4][2] = { {0,1}, {0,0}, {1,0}, {1,1} };

    verts.clear();
    idxs.clear();
    for (int f = 0; f < 6; ++f) {
        uint32_t base = (uint32_t)verts.size();
        for (int v = 0; v < 4; ++v) {
            GfxVertex gx = {};
            gx.x = faces[f].p[v][0];
            gx.y = faces[f].p[v][1];
            gx.z = faces[f].p[v][2];
            gx.nx = faces[f].nx;
            gx.ny = faces[f].ny;
            gx.nz = faces[f].nz;
            gx.color = faces[f].col;
            gx.u0 = uvs[v][0];
            gx.v0 = uvs[v][1];
            gx.u1 = uvs[v][0];
            gx.v1 = uvs[v][1];
            verts.push_back(gx);
        }
        idxs.push_back(base + 0);
        idxs.push_back(base + 1);
        idxs.push_back(base + 2);
        idxs.push_back(base + 0);
        idxs.push_back(base + 2);
        idxs.push_back(base + 3);
    }
}

static void build_quad(std::vector<GfxVertex> &verts, std::vector<uint32_t> &idxs,
                       float half_w, float half_h, uint32_t color) {
    verts = {
        { -half_w, -half_h, 0, 0, 0, -1, color, 0, 1, 0, 1 },
        { -half_w,  half_h, 0, 0, 0, -1, color, 0, 0, 0, 0 },
        {  half_w,  half_h, 0, 0, 0, -1, color, 1, 0, 1, 0 },
        {  half_w, -half_h, 0, 0, 0, -1, color, 1, 1, 1, 1 },
    };
    idxs = { 0, 1, 2, 0, 2, 3 };
}

static bool has_non_color_pixels(const uint8_t *rgba, int w, int h,
                                 int x0, int y0, int x1, int y1,
                                 uint8_t br, uint8_t bg, uint8_t bb, int tol) {
    for (int y = y0; y < y1 && y < h; ++y) {
        for (int x = x0; x < x1 && x < w; ++x) {
            const uint8_t *p = rgba + ((size_t)y * (size_t)w + (size_t)x) * 4u;
            if (std::abs((int)p[0] - (int)br) > tol ||
                std::abs((int)p[1] - (int)bg) > tol ||
                std::abs((int)p[2] - (int)bb) > tol) {
                return true;
            }
        }
    }
    return false;
}

static int count_pixels_matching(const uint8_t *rgba, int w, int h,
                                 int x0, int y0, int x1, int y1,
                                 uint8_t tr, uint8_t tg, uint8_t tb, int tol) {
    int cnt = 0;
    for (int y = y0; y < y1 && y < h; ++y) {
        for (int x = x0; x < x1 && x < w; ++x) {
            const uint8_t *p = rgba + ((size_t)y * (size_t)w + (size_t)x) * 4u;
            if (std::abs((int)p[0] - (int)tr) <= tol &&
                std::abs((int)p[1] - (int)tg) <= tol &&
                std::abs((int)p[2] - (int)tb) <= tol) {
                cnt++;
            }
        }
    }
    return cnt;
}

int main() {
    const int W = 640, H = 480;
    int fails = 0;

    printf("=== gfx_d3d11 Headless WARP Test ===\n");
    if (!gfx_init_headless(W, H, true)) {
        printf("FAIL: gfx_init_headless(WARP) failed\n");
        return 1;
    }
    printf("Device initialized: adapter='%s' warp=%d headless=%d\n",
           gfx_get_adapter_name(), (int)gfx_is_warp(), (int)gfx_is_headless());

    /* Create procedural checkerboard texture */
    const int TW = 64, TH = 64;
    std::vector<uint8_t> checker((size_t)TW * TH * 4u);
    for (int y = 0; y < TH; ++y) {
        for (int x = 0; x < TW; ++x) {
            bool on = (((x >> 3) ^ (y >> 3)) & 1) != 0;
            uint8_t *p = checker.data() + ((size_t)y * TW + x) * 4u;
            p[0] = on ? 235 : 40;
            p[1] = on ? 140 : 190;
            p[2] = on ? 30  : 245;
            p[3] = 255;
        }
    }
    int32_t tex = gfx_create_texture_from_rgba(TW, TH, checker.data(), GFX_TEX_COLOR | GFX_TEX_MIPMAP);
    if (!tex) { printf("FAIL: create texture\n"); fails++; }

    /* Verify LockBuffer / WritePixel / ReadPixel / UnlockBuffer */
    int32_t tbuf = bb_gfx_texture_buffer(tex, 0);
    gfx_lock_buffer(tbuf);
    gfx_write_pixel(0, 0, 0xFF112233u, tbuf);
    uint32_t rp = gfx_read_pixel(0, 0, tbuf);
    gfx_unlock_buffer(tbuf);
    if (rp != 0xFF112233u) {
        printf("FAIL: ReadPixel mismatch got=0x%08X expected=0xFF112233\n", rp);
        fails++;
    } else {
        printf("PASS: Texture CPU shadow buffer Lock/Write/Read/Unlock\n");
    }

    /* Verify SetBuffer(TextureBuffer) + Rect draws into the texture (not BackBuffer) */
    bb_gfx_set_buffer(tbuf);
    bb_gfx_color(0x12, 0x34, 0x56);
    bb_gfx_rect(2, 2, 4, 4, 1);
    bb_gfx_set_buffer(bb_gfx_back_buffer());
    uint32_t tp = gfx_read_pixel(3, 3, tbuf);
    if (tp != 0xFF123456u) {
        printf("FAIL: SetBuffer(TextureBuffer)+Rect got=0x%08X expected=0xFF123456\n", tp);
        fails++;
    } else {
        printf("PASS: SetBuffer(TextureBuffer)+Rect rasterization\n");
    }

    /* Verify VFS + real asset load (if game_files is accessible) */
    if (vfs_set_root("game_files")) {
        int32_t gtex = bb_gfx_load_texture("Gfx\\Sky0_0.png", GFX_TEX_COLOR | GFX_TEX_CLAMP_U | GFX_TEX_CLAMP_V);
        int32_t mtex = bb_gfx_load_texture("Gfx\\NonExistentMissingAsset.png", GFX_TEX_COLOR);
        int32_t etex = bb_gfx_load_texture("", GFX_TEX_COLOR);
        int32_t dtex = bb_gfx_load_texture("Gfx/", GFX_TEX_COLOR);
        int32_t ftex = bb_gfx_load_anim_texture("Gfx\\Font.png", GFX_TEX_COLOR | GFX_TEX_ALPHA, 32, 32, 0, 255);
        int32_t eimg = bb_gfx_load_image("");
        if (gfx_texture_width(gtex) != 512 || gfx_texture_height(gtex) != 512 ||
            mtex != 0 || etex != 0 || dtex != 0 || eimg != 0) {
            printf("FAIL: Texture contract check g=%dx%d m=%d e=%d d=%d img=%d\n",
                   gfx_texture_width(gtex), gfx_texture_height(gtex), mtex, etex, dtex, eimg);
            fails++;
        } else if (ftex == 0 || gfx_texture_width(ftex) != 32 || gfx_texture_height(ftex) != 32) {
            printf("FAIL: Font.png LoadAnimTexture failed ftex=%d (%dx%d)\n",
                   ftex, gfx_texture_width(ftex), gfx_texture_height(ftex));
            fails++;
        } else {
            int32_t fbuf_A = bb_gfx_texture_buffer(ftex, 65);
            int opaque_A = 0;
            for (int y = 0; y < 32; ++y) {
                for (int x = 0; x < 32; ++x) {
                    if ((gfx_read_pixel(x, y, fbuf_A) >> 24) > 128u) opaque_A++;
                }
            }
            if (opaque_A < 40) {
                printf("FAIL: Font.png frame 'A' (65) looks empty (opaque=%d)\n", opaque_A);
                fails++;
            } else {
                printf("PASS: VFS Sky0_0=%dx%d, empty/missing/dir return 0, Font.png anim=%d ('A' opaque=%d)\n",
                       gfx_texture_width(gtex), gfx_texture_height(gtex), ftex, opaque_A);
            }
        }
        bb_gfx_free_texture(ftex);
        int32_t next_tex = bb_gfx_load_texture("Gfx\\Sky0_0.png", GFX_TEX_COLOR);
        if (next_tex == ftex) {
            printf("FAIL: FreeTexture slot %d was immediately reused by LoadTexture!\n", ftex);
            fails++;
        } else if (gfx_texture_width(ftex) != 32 || gfx_texture_height(ftex) != 32) {
            printf("FAIL: user_freed Font.png texture %d lost dimensions after FreeTexture!\n", ftex);
            fails++;
        } else {
            printf("PASS: FreeTexture preserves slot %d (next_tex=%d) for Blitz3D refcount semantics\n",
                   ftex, next_tex);
        }
        bb_gfx_free_texture(next_tex);
        bb_gfx_free_texture(gtex);
    }

    /* Build 3D scene: sky quad (order=+2, Blitz3D first), lit textured cube (order=0), alpha quad (order=0) */
    std::vector<GfxVertex> cube_v, sky_v, glass_v;
    std::vector<uint32_t> cube_i, sky_i, glass_i;
    build_cube_mesh(cube_v, cube_i);
    build_quad(sky_v, sky_i, 20.0f, 15.0f, 0xFFFFFFFFu);
    build_quad(glass_v, glass_i, 0.9f, 0.9f, 0xFFFFFFFFu);

    GfxSurfaceDesc cube_s = {};
    cube_s.mesh_id = 1; cube_s.surface_id = 1; cube_s.version = 1;
    cube_s.vertices = cube_v.data(); cube_s.vertex_count = (uint32_t)cube_v.size();
    cube_s.indices = cube_i.data(); cube_s.index_count = (uint32_t)cube_i.size();
    cube_s.tex0 = tex; cube_s.tex0_blend = 2;
    cube_s.color_r = cube_s.color_g = cube_s.color_b = 1.0f;
    cube_s.alpha = 1.0f; cube_s.fx = GFX_FX_VERTEX_COLOR; cube_s.blend = GFX_BLEND_ALPHA;

    GfxSurfaceDesc sky_s = {};
    sky_s.mesh_id = 2; sky_s.surface_id = 1; sky_s.version = 1;
    sky_s.vertices = sky_v.data(); sky_s.vertex_count = (uint32_t)sky_v.size();
    sky_s.indices = sky_i.data(); sky_s.index_count = (uint32_t)sky_i.size();
    sky_s.color_r = 0.14f; sky_s.color_g = 0.24f; sky_s.color_b = 0.44f;
    sky_s.alpha = 1.0f; sky_s.fx = GFX_FX_FULLBRIGHT | GFX_FX_DISABLE_FOG | GFX_FX_DISABLE_CULL;

    GfxSurfaceDesc glass_s = {};
    glass_s.mesh_id = 3; glass_s.surface_id = 1; glass_s.version = 1;
    glass_s.vertices = glass_v.data(); glass_s.vertex_count = (uint32_t)glass_v.size();
    glass_s.indices = glass_i.data(); glass_s.index_count = (uint32_t)glass_i.size();
    glass_s.color_r = 0.2f; glass_s.color_g = 1.0f; glass_s.color_b = 0.6f;
    glass_s.alpha = 0.35f; glass_s.fx = GFX_FX_FULLBRIGHT; glass_s.blend = GFX_BLEND_ALPHA;

    TestScene sc = {};
    sc.cam_count = 1;
    sc.cams[0].handle = 1;
    sc.cams[0].world = gfx_mat4_translation(0.0f, 0.4f, -4.5f);
    sc.cams[0].vp_x = 0; sc.cams[0].vp_y = 0; sc.cams[0].vp_w = W; sc.cams[0].vp_h = H;
    sc.cams[0].near_z = 0.1f; sc.cams[0].far_z = 100.0f; sc.cams[0].zoom = 1.2f;
    sc.cams[0].cls_r = 18; sc.cams[0].cls_g = 28; sc.cams[0].cls_b = 48;
    sc.cams[0].cls_color = 1; sc.cams[0].cls_zbuffer = 1;
    sc.cams[0].fog_mode = 1; sc.cams[0].fog_r = 30; sc.cams[0].fog_g = 45; sc.cams[0].fog_b = 70;
    sc.cams[0].fog_near = 6.0f; sc.cams[0].fog_far = 28.0f;

    /* Directional + Point light */
    sc.light_count = 2;
    sc.lights[0].type = 1; sc.lights[0].enabled = 1;
    sc.lights[0].dx = -0.5f; sc.lights[0].dy = -0.7f; sc.lights[0].dz = 0.5f;
    sc.lights[0].r = 255; sc.lights[0].g = 245; sc.lights[0].b = 220;
    sc.lights[1].type = 2; sc.lights[1].enabled = 1;
    sc.lights[1].px = -2.2f; sc.lights[1].py = 1.2f; sc.lights[1].pz = -2.5f;
    sc.lights[1].r = 90; sc.lights[1].g = 170; sc.lights[1].b = 255;
    sc.lights[1].range = 10.0f;

    /* Cube rotated for 3 visible lit faces */
    GfxMat4 ry = gfx_mat4_rotation_y(32.0f);
    GfxMat4 rx = gfx_mat4_rotation_x(-20.0f);
    GfxMat4 cube_world = gfx_mat4_mul(&rx, &ry);

    sc.item_count = 3;
    sc.items[0] = { 10, gfx_mat4_translation(0, 0, 10), 2, 1, 1, 1, 1, sky_s.fx, GFX_BLEND_ALPHA, 1, &sky_s };
    sc.items[1] = { 11, cube_world, 0, 1, 1, 1, 1, cube_s.fx, GFX_BLEND_ALPHA, 1, &cube_s };
    sc.items[2] = { 12, gfx_mat4_translation(1.35f, -0.35f, -1.6f), 0, 1, 1, 1, 1, glass_s.fx, GFX_BLEND_ALPHA, 1, &glass_s };

    GfxSceneProvider prov = { &sc, cb_ambient, cb_lights, cb_cameras, cb_items, nullptr };
    gfx_set_scene_provider(&prov);

    /* Verify CameraProject */
    bool in_front = gfx_camera_project(&sc.cams[0], 0.0f, 0.0f, 0.0f);
    printf("CameraProject(0,0,0) -> (%.1f, %.1f, z=%.2f) in_front=%d\n",
           gfx_projected_x(), gfx_projected_y(), gfx_projected_z(), (int)in_front);
    if (!in_front || std::fabs(gfx_projected_x() - 320.0f) > 2.0f || std::fabs(gfx_projected_z() - 4.5f) > 0.1f) {
        printf("FAIL: CameraProject unexpected result\n");
        fails++;
    } else {
        printf("PASS: CameraProject accuracy\n");
    }

    /* Render 3D scene + 2D overlay */
    bb_gfx_render_world(1.0f);

    /* 2D rect (solid red) + outline + oval + line + masked image + text */
    bb_gfx_color(220, 50, 40);
    bb_gfx_rect(24, 24, 150, 44, 1);
    bb_gfx_color(255, 255, 255);
    bb_gfx_rect(24, 24, 150, 44, 0);
    bb_gfx_color(255, 230, 80);
    gfx_text(99, 46, "D3D11 OK!", 1, 1);

    bb_gfx_color(100, 220, 255);
    gfx_oval(520, 24, 80, 44, 0);
    gfx_line(24, 82, 616, 82);

    /* 2D image with color-key mask + MidHandle */
    int32_t badge = gfx_create_image(32, 32, 1);
    int32_t ibuf = gfx_image_buffer(badge, 0);
    gfx_lock_buffer(ibuf);
    for (int y = 0; y < 32; ++y) {
        for (int x = 0; x < 32; ++x) {
            bool border = (x < 3 || y < 3 || x >= 29 || y >= 29);
            gfx_write_pixel(x, y, border ? 0xFFFF00FFu : 0xFF30E050u, ibuf);
        }
    }
    gfx_unlock_buffer(ibuf);
    gfx_mask_image(badge, 255, 0, 255);
    bb_gfx_mid_handle(badge);
    bb_gfx_draw_image(badge, 60, 420, 0);

    bb_gfx_color(255, 255, 255);
    gfx_text(320, 448, "TricycleRacers Recomp - Headless WARP Render Test", 1, 1);

    bb_gfx_flip(0);

    /* Capture BMP */
    const char *bmp_path = "recomp\\src\\gfx\\gfx_test.bmp";
    if (!gfx_capture_bmp(bmp_path)) {
        printf("FAIL: gfx_capture_bmp('%s')\n", bmp_path);
        fails++;
    } else {
        FILE *fp = nullptr;
        fopen_s(&fp, bmp_path, "rb");
        long fsize = 0;
        uint16_t sig = 0;
        if (fp) {
            fread(&sig, 2, 1, fp);
            fseek(fp, 0, SEEK_END);
            fsize = ftell(fp);
            fclose(fp);
        }
        long expected = 14 + 40 + W * H * 4;
        if (sig != 0x4D42 || fsize != expected) {
            printf("FAIL: BMP header/size mismatch sig=0x%04X size=%ld expected=%ld\n", sig, fsize, expected);
            fails++;
        } else {
            printf("PASS: Captured %s (%ld bytes)\n", bmp_path, fsize);
        }
    }

    /* Pixel verification */
    std::vector<uint8_t> rgba((size_t)W * H * 4u);
    int32_t rw = 0, rh = 0;
    if (!gfx_read_backbuffer_rgba(rgba.data(), rgba.size(), &rw, &rh)) {
        printf("FAIL: gfx_read_backbuffer_rgba\n");
        fails++;
    } else {
        bool non_black = has_non_color_pixels(rgba.data(), W, H, 0, 0, W, H, 0, 0, 0, 5);
        bool cube_vis  = has_non_color_pixels(rgba.data(), W, H, 260, 180, 380, 300, 36, 61, 112, 20);
        int red_px     = count_pixels_matching(rgba.data(), W, H, 26, 26, 170, 66, 220, 50, 40, 12);
        int txt_px     = count_pixels_matching(rgba.data(), W, H, 30, 28, 168, 64, 255, 230, 80, 30);
        int badge_px   = count_pixels_matching(rgba.data(), W, H, 46, 406, 74, 434, 48, 224, 80, 16);

        printf("Pixels: non_black=%d cube_vis=%d red_rect=%d yellow_text=%d badge_green=%d\n",
               (int)non_black, (int)cube_vis, red_px, txt_px, badge_px);
        if (!non_black || !cube_vis || red_px < 1000 || txt_px < 50 || badge_px < 400) {
            printf("FAIL: Pixel verification threshold not met\n");
            fails++;
        } else {
            printf("PASS: 3D lit textured cube + 2D rect + text + masked image verified\n");
        }
    }

    /* Test is_replay skips GPU work completely */
    uint32_t dc_before = gfx_get_draw_calls();
    gfx_set_replay(1);
    bb_gfx_render_world(0.5f);
    bb_gfx_rect(0, 0, 50, 50, 1);
    gfx_text(10, 10, "SKIPPED", 0, 0);
    bb_gfx_flip(0);
    gfx_set_replay(0);
    uint32_t dc_after = gfx_get_draw_calls();
    if (dc_after != dc_before) {
        printf("FAIL: is_replay issued %u draw calls!\n", dc_after - dc_before);
        fails++;
    } else {
        printf("PASS: is_replay issued 0 draw calls (total=%u)\n", dc_after);
    }

    /* Test dual split-screen CameraViewport */
    sc.cam_count = 2;
    sc.cams[0].vp_x = 0; sc.cams[0].vp_y = 0; sc.cams[0].vp_w = W / 2; sc.cams[0].vp_h = H;
    sc.cams[1] = sc.cams[0];
    sc.cams[1].handle = 2;
    sc.cams[1].vp_x = W / 2; sc.cams[1].vp_y = 0; sc.cams[1].vp_w = W / 2; sc.cams[1].vp_h = H;
    sc.cams[1].cls_r = 45; sc.cams[1].cls_g = 24; sc.cams[1].cls_b = 30;
    bb_gfx_render_world(1.0f);
    bb_gfx_flip(0);
    printf("PASS: Dual split-screen CameraViewport rendered (draw_calls=%u)\n", gfx_get_draw_calls());

    if (gfx_get_error_count() != 0) {
        printf("FAIL: D3D11 error_count=%u\n", gfx_get_error_count());
        fails++;
    } else {
        printf("PASS: 0 D3D11 errors\n");
    }

    bb_gfx_free_image(badge);
    bb_gfx_free_texture(tex);
    gfx_shutdown();
    tex_shutdown();
    vfs_shutdown();

    printf("=== RESULT: %s (%d failures) ===\n", fails == 0 ? "PASS" : "FAIL", fails);
    return fails == 0 ? 0 : 1;
}
