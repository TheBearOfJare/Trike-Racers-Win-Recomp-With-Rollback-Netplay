/*
 * gfx_d3d11.h - Direct3D 11 Renderer for TricycleRacers (Blitz3D) Static Recomp
 *
 * Implements:
 *   1. Hardware D3D11 device + automatic WARP software fallback + headless mode
 *   2. DPI-aware swapchain (FLIP_DISCARD with DISCARD fallback), sRGB-clean UNORM
 *   3. 3D scene rendering (RenderWorld) via decoupled GfxSceneProvider callbacks
 *      supporting tweened transforms, vertex/index cache, 8 lights, linear fog,
 *      EntityFX bitflags, EntityOrder sorting, split-screen cameras, CameraProject
 *   4. Texture pool (WIC via tex_loader + CPU staging shadow buffer for LockBuffer/
 *      ReadPixel/WritePixel + texture transforms + filter rules)
 *   5. 2D image pool + GDI bitmap font atlas + immediate-mode 2D draw queue
 *   6. All bb_gfx_* runtime dispatch entry points declared in bb_subsystems.h
 *   7. Zero-overhead is_replay flag for deterministic rollback re-simulation
 *   8. gfx_capture_bmp() backbuffer capture for automated visual verification
 */

#ifndef TR_GFX_D3D11_H
#define TR_GFX_D3D11_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
typedef void *HWND;
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* ========================================================================== */
/* Math & Scene Provider Types (decoupled from bb_world.h)                    */
/* ========================================================================== */

typedef struct GfxMat4 {
    float m[4][4]; /* row-major, row-vector convention: clip = pos * world * view * proj */
} GfxMat4;

typedef struct GfxVertex {
    float    x, y, z;       /* Position (local or world per item matrix)      */
    float    nx, ny, nz;    /* Normal                                         */
    uint32_t color;         /* Packed RGBA8 (R in LSB: 0xAABBGGRR)            */
    float    u0, v0;        /* Texture coord set 0                            */
    float    u1, v1;        /* Texture coord set 1 (optional / lightmap)      */
} GfxVertex;

typedef struct GfxCameraDesc {
    int32_t handle;
    GfxMat4 world;          /* Camera world transform (row-major)             */
    int32_t vp_x, vp_y;
    int32_t vp_w, vp_h;
    float   near_z;
    float   far_z;
    float   zoom;           /* Blitz3D CameraZoom (default 1.0)               */
    float   cls_r, cls_g, cls_b; /* 0..255 */
    int32_t cls_color;      /* 1 = clear color buffer                         */
    int32_t cls_zbuffer;    /* 1 = clear depth buffer                         */
    int32_t fog_mode;       /* 0 = off, 1 = linear                            */
    float   fog_r, fog_g, fog_b; /* 0..255 */
    float   fog_near;
    float   fog_far;
    int32_t order;          /* Optional camera draw order                     */
} GfxCameraDesc;

typedef struct GfxLightDesc {
    int32_t type;           /* 1 = directional, 2 = point, 3 = spot           */
    float   px, py, pz;     /* World position                                 */
    float   dx, dy, dz;     /* World forward direction (normalized)           */
    float   r, g, b;        /* Color 0..255                                   */
    float   range;          /* Point/spot range                               */
    int32_t enabled;
} GfxLightDesc;

/* Blitz3D EntityFX bitflags */
#define GFX_FX_FULLBRIGHT       1
#define GFX_FX_VERTEX_COLOR     2
#define GFX_FX_FLAT_SHADED      4
#define GFX_FX_DISABLE_FOG      8
#define GFX_FX_DISABLE_CULL     16
#define GFX_FX_VERTEX_ALPHA     32

/* Blitz3D Blend modes */
#define GFX_BLEND_ALPHA         1
#define GFX_BLEND_MULTIPLY      2
#define GFX_BLEND_ADD           3

/* Blitz3D Texture flags */
#define GFX_TEX_COLOR           1
#define GFX_TEX_ALPHA           2
#define GFX_TEX_MASKED          4
#define GFX_TEX_MIPMAP          8
#define GFX_TEX_CLAMP_U         16
#define GFX_TEX_CLAMP_V         32
#define GFX_TEX_SPHERICAL_ENV   64
#define GFX_TEX_CUBIC_ENV       128
#define GFX_TEX_VRAM            256
#define GFX_TEX_HIGH_COLOR      512

typedef struct GfxSurfaceDesc {
    uint32_t         mesh_id;       /* Cache key part 1                       */
    uint32_t         surface_id;    /* Cache key part 2                       */
    uint32_t         version;       /* Increment when verts/indices change    */
    const GfxVertex *vertices;
    uint32_t         vertex_count;
    const uint32_t  *indices;       /* Triangle list (3 * tri_count)          */
    uint32_t         index_count;
    int32_t          tex0;          /* Texture handle (0 = none)              */
    int32_t          tex1;          /* Secondary texture handle (0 = none)    */
    int32_t          tex0_frame;    /* Anim texture frame index for tex0      */
    int32_t          tex1_frame;    /* Anim texture frame index for tex1      */
    int32_t          tex0_blend;    /* 0=replace,1=alpha,2=mul,3=add,5=mul2   */
    int32_t          tex1_blend;
    float            color_r, color_g, color_b; /* 0..1 surface/brush color   */
    float            alpha;         /* 0..1 surface/brush alpha               */
    int32_t          fx;            /* GFX_FX_* bitflags                      */
    int32_t          blend;         /* GFX_BLEND_*                            */
} GfxSurfaceDesc;

typedef struct GfxRenderItem {
    int32_t  entity_handle;
    GfxMat4  world;                 /* Interpolated world transform           */
    int32_t  order;                 /* Blitz3D EntityOrder (<0 sky, 0 normal) */
    float    color_r, color_g, color_b; /* 0..1 entity color                  */
    float    alpha;                 /* 0..1 entity alpha                      */
    int32_t  fx;                    /* GFX_FX_* bitflags                      */
    int32_t  blend;                 /* GFX_BLEND_*                            */
    int32_t  surface_count;
    const GfxSurfaceDesc *surfaces;
} GfxRenderItem;

typedef struct GfxSceneProvider {
    void *user;
    void (*get_ambient)(void *user, float *r, float *g, float *b); /* 0..255 */
    int32_t (*get_lights)(void *user, float tween, GfxLightDesc *out, int32_t max_lights);
    int32_t (*get_cameras)(void *user, float tween, GfxCameraDesc *out, int32_t max_cameras);
    int32_t (*get_render_items)(void *user, float tween, const GfxRenderItem **out_items);
    /* Optional hook invoked after RenderWorld finishes using a temporary item array */
    void (*end_scene)(void *user);
} GfxSceneProvider;

/* ========================================================================== */
/* Device Lifecycle, Replay Mode & Diagnostics                                */
/* ========================================================================== */

typedef struct GfxInitDesc {
    HWND     hwnd;          /* NULL = headless offscreen mode                 */
    int32_t  width;
    int32_t  height;
    int32_t  fullscreen;    /* 0 = windowed, 1 = borderless fullscreen        */
    int32_t  force_warp;    /* 1 = force D3D_DRIVER_TYPE_WARP software driver */
    int32_t  enable_debug;  /* 1 = request D3D11_CREATE_DEVICE_DEBUG if avail */
    int32_t  dpi_aware;     /* 1 = enable Per-Monitor V2 DPI awareness        */
} GfxInitDesc;

bool    gfx_init(const GfxInitDesc *desc);
bool    gfx_init_headless(int32_t width, int32_t height, bool force_warp);
void    gfx_shutdown(void);
bool    gfx_is_initialized(void);
bool    gfx_is_warp(void);
bool    gfx_is_headless(void);
bool    gfx_resize(int32_t width, int32_t height);
void    gfx_set_window(HWND hwnd);

/* Replay flag: when nonzero, RenderWorld / Flip / 2D draws are skipped (0 GPU cost). */
void    gfx_set_replay(int32_t is_replay);
int32_t gfx_is_replay(void);

/* Verbose logging flag: when nonzero, prints deduped missing texture probes. */
void    gfx_set_verbose(int32_t verbose);

/* Attach scene provider (e.g. bb_world adapter). Pass NULL to detach. */
void    gfx_set_scene_provider(const GfxSceneProvider *provider);

/* Clear cached GPU vertex/index buffers (call on scene reset/shutdown). */
void    gfx_invalidate_mesh_cache(void);

/* Capture current backbuffer / offscreen target to a 32-bit BMP file. */
bool    gfx_capture_bmp(const char *path);

/* Read back current backbuffer / offscreen target into caller RGBA8 buffer. */
bool    gfx_read_backbuffer_rgba(uint8_t *dst, size_t dst_bytes, int32_t *out_w, int32_t *out_h);

/* Diagnostic counters */
uint32_t gfx_get_error_count(void);
uint32_t gfx_get_draw_calls(void);
const char *gfx_get_adapter_name(void);

/* ========================================================================== */
/* Matrix / Camera Math Helpers                                               */
/* ========================================================================== */

GfxMat4 gfx_mat4_identity(void);
GfxMat4 gfx_mat4_mul(const GfxMat4 *a, const GfxMat4 *b);
GfxMat4 gfx_mat4_inverse_affine(const GfxMat4 *m);
GfxMat4 gfx_mat4_translation(float x, float y, float z);
GfxMat4 gfx_mat4_scale(float sx, float sy, float sz);
GfxMat4 gfx_mat4_rotation_x(float deg);
GfxMat4 gfx_mat4_rotation_y(float deg);
GfxMat4 gfx_mat4_rotation_z(float deg);
GfxMat4 gfx_mat4_projection_blitz(float zoom, float vp_w, float vp_h, float near_z, float far_z);

/* CameraProject using a GfxCameraDesc (returns true if in front of camera). */
bool    gfx_camera_project(const GfxCameraDesc *cam, float wx, float wy, float wz);
float   gfx_projected_x(void);
float   gfx_projected_y(void);
float   gfx_projected_z(void);

/* ========================================================================== */
/* Extended Blitz3D Texture / Buffer / Image / Font / 2D API                  */
/* ========================================================================== */

/* Textures */
void    gfx_texture_filter(const char *match_text, int32_t flags);
void    gfx_texture_blend(int32_t texture, int32_t blend);
void    gfx_texture_coords(int32_t texture, int32_t coords);
int32_t gfx_texture_width(int32_t texture);
int32_t gfx_texture_height(int32_t texture);
int32_t gfx_create_texture_from_rgba(int32_t width, int32_t height, const uint8_t *rgba, int32_t flags);
bool    gfx_texture_update_rgba(int32_t texture, int32_t frame, const uint8_t *rgba);

/* Pixel buffer locking / ReadPixel / WritePixel (CPU shadow buffer) */
void    gfx_lock_buffer(int32_t buffer);
void    gfx_unlock_buffer(int32_t buffer);
uint32_t gfx_read_pixel(int32_t x, int32_t y, int32_t buffer);
uint32_t gfx_read_pixel_fast(int32_t x, int32_t y, int32_t buffer);
void    gfx_write_pixel(int32_t x, int32_t y, uint32_t argb, int32_t buffer);
void    gfx_write_pixel_fast(int32_t x, int32_t y, uint32_t argb, int32_t buffer);

/* 2D Images */
int32_t gfx_create_image(int32_t width, int32_t height, int32_t frames);
int32_t gfx_copy_image(int32_t image);
void    gfx_grab_image(int32_t image, int32_t x, int32_t y, int32_t frame);
void    gfx_resize_image(int32_t image, float width, float height);
void    gfx_rotate_image(int32_t image, float angle_deg);
void    gfx_mask_image(int32_t image, int32_t r, int32_t g, int32_t b);
void    gfx_handle_image(int32_t image, int32_t hx, int32_t hy);
void    gfx_auto_mid_handle(int32_t enable);
int32_t gfx_image_buffer(int32_t image, int32_t frame);

/* Fonts & 2D Draw Queue */
int32_t gfx_load_font(const char *name, int32_t height, int32_t bold, int32_t italic, int32_t underline);
void    gfx_free_font(int32_t font);
void    gfx_set_font(int32_t font);
int32_t gfx_font_width(void);
int32_t gfx_font_height(void);
int32_t gfx_string_width(const char *text);
int32_t gfx_string_height(const char *text);

void    gfx_cls(void);
void    gfx_plot(int32_t x, int32_t y);
void    gfx_line(int32_t x1, int32_t y1, int32_t x2, int32_t y2);
void    gfx_oval(int32_t x, int32_t y, int32_t w, int32_t h, int32_t solid);
void    gfx_draw_block(int32_t image, int32_t x, int32_t y, int32_t frame);
void    gfx_draw_image_rect(int32_t image, int32_t x, int32_t y, int32_t rx, int32_t ry, int32_t rw, int32_t rh, int32_t frame);
void    gfx_tile_image(int32_t image, int32_t x, int32_t y, int32_t frame);
void    gfx_text(int32_t x, int32_t y, const char *text, int32_t centre_x, int32_t centre_y);

/* ========================================================================== */
/* Runtime Dispatch Entry Points (exact match with bb_subsystems.h)           */
/* ========================================================================== */

int32_t bb_gfx_back_buffer(void);
void    bb_gfx_cls_color(int32_t r, int32_t g, int32_t b);
void    bb_gfx_color(int32_t r, int32_t g, int32_t b);
void    bb_gfx_copy_rect(int32_t sx, int32_t sy, int32_t w, int32_t h, int32_t dx, int32_t dy, int32_t src_buf, int32_t dst_buf);
int32_t bb_gfx_count_gfx_modes(void);
void    bb_gfx_draw_image(int32_t image, int32_t x, int32_t y, int32_t frame);
void    bb_gfx_flip(int32_t vwait);
void    bb_gfx_free_image(int32_t image);
int32_t bb_gfx_mode_depth(int32_t mode);
int32_t bb_gfx_mode_height(int32_t mode);
int32_t bb_gfx_mode_width(int32_t mode);
void    bb_gfx_graphics3d(int32_t width, int32_t height, int32_t depth, int32_t mode);
int32_t bb_gfx_graphics_height(void);
int32_t bb_gfx_graphics_width(void);
int32_t bb_gfx_image_height(int32_t image);
int32_t bb_gfx_image_width(int32_t image);
int32_t bb_gfx_load_image(const char *file);
void    bb_gfx_mid_handle(int32_t image);
void    bb_gfx_rect(int32_t x, int32_t y, int32_t w, int32_t h, int32_t solid);
void    bb_gfx_set_buffer(int32_t buffer);
void    bb_gfx_vwait(int32_t frames);
void    bb_gfx_render_world(float tween);

/* Textures */
void    bb_gfx_clear_texture_filters(void);
int32_t bb_gfx_create_texture(int32_t width, int32_t height, int32_t flags, int32_t frames);
void    bb_gfx_free_texture(int32_t texture);
int32_t bb_gfx_load_anim_texture(const char *file, int32_t flags, int32_t w, int32_t h, int32_t first, int32_t count);
int32_t bb_gfx_load_texture(const char *file, int32_t flags);
void    bb_gfx_position_texture(int32_t texture, float u_off, float v_off);
void    bb_gfx_rotate_texture(int32_t texture, float angle);
void    bb_gfx_scale_texture(int32_t texture, float u_scale, float v_scale);
int32_t bb_gfx_texture_buffer(int32_t texture, int32_t frame);

#ifdef __cplusplus
}
#endif

#endif /* TR_GFX_D3D11_H */
