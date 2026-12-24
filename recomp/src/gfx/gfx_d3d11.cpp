/*
 * gfx_d3d11.cpp - Direct3D 11 Renderer for TricycleRacers (Blitz3D) Recomp
 */

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include "gfx_d3d11.h"
#include "../assets/tex_loader.h"
#include "../assets/vfs.h"

#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include <d3dcompiler.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

/* Internal helpers & state */

static const float kPi = 3.14159265358979323846f;
static const float kDegToRad = kPi / 180.0f;

static const int32_t kMaxTextures = 4096;
static const int32_t kMaxImages   = 1024;
static const int32_t kMaxFonts    = 64;
static const int32_t kMaxLights   = 8;
static const int32_t kMaxCameras  = 8;

/* Buffer handle encoding */
static const int32_t kBufBackBuffer = 1;
static inline bool is_tex_buf(int32_t b) { return (b & 0xF0000000) == 0x10000000; }
static inline bool is_img_buf(int32_t b) { return (b & 0xF0000000) == 0x20000000; }
static inline int32_t make_tex_buf(int32_t id, int32_t frame) {
    return 0x10000000 | ((id & 0xFFFFF) << 8) | (frame & 0xFF);
}
static inline int32_t make_img_buf(int32_t id, int32_t frame) {
    return 0x20000000 | ((id & 0xFFFFF) << 8) | (frame & 0xFF);
}
static inline int32_t buf_id(int32_t b)    { return (b >> 8) & 0xFFFFF; }
static inline int32_t buf_frame(int32_t b) { return b & 0xFF; }

template <typename T>
static inline void safe_release(T *&ptr) {
    if (ptr) {
        ptr->Release();
        ptr = nullptr;
    }
}

static inline uint32_t pack_rgba(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    return (uint32_t)r | ((uint32_t)g << 8) | ((uint32_t)b << 16) | ((uint32_t)a << 24);
}

static inline float clampf(float v, float lo, float hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

static inline int32_t clampi(int32_t v, int32_t lo, int32_t hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

static std::string to_lower_str(const char *s) {
    std::string out;
    if (!s) return out;
    while (*s) {
        char c = *s++;
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        if (c == '\\') c = '/';
        out.push_back(c);
    }
    return out;
}

static bool has_non_opaque_alpha(const uint8_t *rgba, int32_t w, int32_t h) {
    size_t count = (size_t)w * (size_t)h;
    for (size_t i = 0; i < count; ++i) {
        if (rgba[i * 4 + 3] < 250) return true;
    }
    return false;
}

static void apply_color_key(uint8_t *rgba, int32_t w, int32_t h, uint8_t mr, uint8_t mg, uint8_t mb) {
    size_t count = (size_t)w * (size_t)h;
    for (size_t i = 0; i < count; ++i) {
        uint8_t *p = rgba + i * 4;
        if (p[0] == mr && p[1] == mg && p[2] == mb) {
            p[3] = 0;
        }
    }
}

/* ========================================================================== */
/* HLSL Shaders (vs_4_0 / ps_4_0 for FL 10_0..11_0 + WARP)                    */
/* ========================================================================== */

static const char *kShader3DSource = R"(
struct LightData {
    float4 pos_type;   // xyz = pos, w = type (1=dir, 2=point, 3=spot)
    float4 dir_range;  // xyz = forward dir (world), w = range
    float4 color;      // rgb = 0..1, w = enabled (0/1)
};

cbuffer cbPerFrame : register(b0) {
    row_major float4x4 g_view;
    row_major float4x4 g_proj;
    row_major float4x4 g_view_proj;
    float4 g_cam_pos;
    float4 g_ambient;      // rgb = 0..1
    float4 g_fog_color;    // rgb = 0..1
    float4 g_fog_params;   // x = near, y = far, z = mode (0=off, 1=linear), w = light_count
    LightData g_lights[8];
};

cbuffer cbPerObject : register(b1) {
    row_major float4x4 g_world;
    row_major float4x4 g_normal_mat;
    float4 g_entity_color; // rgb = entity*brush color (0..1), a = entity*brush alpha
    uint4  g_flags;        // x = EntityFX, y = tex0_enabled, z = tex1_enabled, w = tex1_blend
    float4 g_alpha_params; // x = alpha_test_thresh, y = tex0_blend, z = tex0_uv_set, w = tex1_uv_set
    float4 g_tex0_row0;    // u' = dot(float3(u,v,1), row0.xyz)
    float4 g_tex0_row1;    // v' = dot(float3(u,v,1), row1.xyz)
    float4 g_tex1_row0;
    float4 g_tex1_row1;
};

Texture2D g_tex0 : register(t0);
Texture2D g_tex1 : register(t1);
SamplerState g_samp0 : register(s0);
SamplerState g_samp1 : register(s1);

struct VSIn {
    float3 pos    : POSITION;
    float3 normal : NORMAL;
    float4 color  : COLOR0;
    float2 uv0    : TEXCOORD0;
    float2 uv1    : TEXCOORD1;
};

struct PSIn {
    float4 pos       : SV_POSITION;
    float3 world_pos : TEXCOORD0;
    float3 world_nrm : TEXCOORD1;
    float4 color     : COLOR0;
    float2 uv0       : TEXCOORD2;
    float2 uv1       : TEXCOORD3;
    float  fog_dist  : TEXCOORD4;
};

PSIn VS_Main(VSIn v) {
    PSIn o;
    float4 wp = mul(float4(v.pos, 1.0), g_world);
    o.world_pos = wp.xyz;
    o.pos = mul(wp, g_view_proj);
    float3 wn = mul(float4(v.normal, 0.0), g_normal_mat).xyz;
    float nlen = length(wn);
    o.world_nrm = (nlen > 1e-6) ? (wn / nlen) : float3(0.0, 1.0, 0.0);

    uint fx = g_flags.x;
    float3 c = g_entity_color.rgb;
    float  a = g_entity_color.a;
    if ((fx & 2u) != 0u) c *= v.color.rgb;
    if ((fx & 32u) != 0u) a *= v.color.a;
    o.color = float4(c, a);

    float2 base_uv0 = (g_alpha_params.z > 0.5) ? v.uv1 : v.uv0;
    float2 base_uv1 = (g_alpha_params.w > 0.5) ? v.uv1 : v.uv0;
    o.uv0 = float2(
        dot(float3(base_uv0, 1.0), g_tex0_row0.xyz),
        dot(float3(base_uv0, 1.0), g_tex0_row1.xyz)
    );
    o.uv1 = float2(
        dot(float3(base_uv1, 1.0), g_tex1_row0.xyz),
        dot(float3(base_uv1, 1.0), g_tex1_row1.xyz)
    );

    float4 vp = mul(wp, g_view);
    o.fog_dist = vp.z;
    return o;
}

float4 PS_Main(PSIn i) : SV_Target {
    uint fx = g_flags.x;
    float4 tex_col = float4(1.0, 1.0, 1.0, 1.0);

    if (g_flags.y != 0u) {
        float4 t0 = g_tex0.Sample(g_samp0, i.uv0);
        if (g_alpha_params.x > 0.0 && t0.a < g_alpha_params.x) {
            discard;
        }
        tex_col = t0;
    }

    if (g_flags.z != 0u) {
        float4 t1 = g_tex1.Sample(g_samp1, i.uv1);
        uint tb = g_flags.w;
        if (tb == 0u) {
            tex_col = t1;
        } else if (tb == 1u) {
            tex_col.rgb = lerp(tex_col.rgb, t1.rgb, t1.a);
        } else if (tb == 3u) {
            tex_col.rgb = tex_col.rgb + t1.rgb;
        } else if (tb == 5u) {
            tex_col.rgb = saturate(tex_col.rgb * t1.rgb * 2.0);
        } else {
            tex_col.rgb *= t1.rgb;
        }
    }

    float3 lit = float3(1.0, 1.0, 1.0);
    if ((fx & 1u) == 0u) {
        float3 n;
        if ((fx & 4u) != 0u) {
            float3 dx = ddx(i.world_pos);
            float3 dy = ddy(i.world_pos);
            n = normalize(cross(dx, dy));
        } else {
            float nl = length(i.world_nrm);
            n = (nl > 1e-6) ? (i.world_nrm / nl) : float3(0.0, 1.0, 0.0);
        }

        lit = g_ambient.rgb;
        int lcnt = (int)g_fog_params.w;
        [loop]
        for (int li = 0; li < lcnt; ++li) {
            LightData l = g_lights[li];
            if (l.color.w < 0.5) continue;
            float ltype = l.pos_type.w;
            if (ltype < 1.5) {
                // Directional: light shines along dir_range.xyz
                float3 L = normalize(-l.dir_range.xyz);
                float ndl = saturate(dot(n, L));
                lit += l.color.rgb * ndl;
            } else {
                // Point / Spot
                float3 to_l = l.pos_type.xyz - i.world_pos;
                float dist = length(to_l);
                float rng = max(l.dir_range.w, 0.001);
                if (dist < rng) {
                    float3 L = to_l / max(dist, 1e-5);
                    float atten = saturate(1.0 - dist / rng);
                    float ndl = saturate(dot(n, L));
                    lit += l.color.rgb * ndl * atten;
                }
            }
        }
    }

    float4 out_col;
    out_col.rgb = saturate(tex_col.rgb * i.color.rgb * lit);
    out_col.a   = saturate(tex_col.a * i.color.a);

    if (g_fog_params.z > 0.5 && (fx & 8u) == 0u) {
        float denom = max(g_fog_params.y - g_fog_params.x, 1e-4);
        float fog_t = saturate((i.fog_dist - g_fog_params.x) / denom);
        out_col.rgb = lerp(out_col.rgb, g_fog_color.rgb, fog_t);
    }

    return out_col;
}
)";

static const char *kShader2DSource = R"(
cbuffer cb2D : register(b0) {
    float4 g_screen; // x = width, y = height, z = use_tex, w = unused
};

Texture2D g_tex : register(t0);
SamplerState g_samp : register(s0);

struct VSIn2D {
    float2 pos   : POSITION;
    float2 uv    : TEXCOORD0;
    float4 color : COLOR0;
};

struct PSIn2D {
    float4 pos   : SV_POSITION;
    float2 uv    : TEXCOORD0;
    float4 color : COLOR0;
};

PSIn2D VS_2D(VSIn2D v) {
    PSIn2D o;
    float nx = (v.pos.x / g_screen.x) * 2.0 - 1.0;
    float ny = 1.0 - (v.pos.y / g_screen.y) * 2.0;
    o.pos = float4(nx, ny, 0.0, 1.0);
    o.uv = v.uv;
    o.color = v.color;
    return o;
}

float4 PS_2D(PSIn2D i) : SV_Target {
    if (g_screen.z > 0.5) {
        float4 t = g_tex.Sample(g_samp, i.uv);
        return t * i.color;
    }
    return i.color;
}
)";

/* ========================================================================== */
/* Constant Buffer & Internal Resource Structs                                */
/* ========================================================================== */

struct GpuLight {
    float pos_type[4];
    float dir_range[4];
    float color[4];
};

struct CbPerFrame {
    GfxMat4  view;
    GfxMat4  proj;
    GfxMat4  view_proj;
    float    cam_pos[4];
    float    ambient[4];
    float    fog_color[4];
    float    fog_params[4];
    GpuLight lights[8];
};

struct CbPerObject {
    GfxMat4  world;
    GfxMat4  normal_mat;
    float    entity_color[4];
    uint32_t flags[4];
    float    alpha_params[4];
    float    tex0_row0[4];
    float    tex0_row1[4];
    float    tex1_row0[4];
    float    tex1_row1[4];
};

struct Cb2D {
    float screen[4];
};

struct Vertex2D {
    float    x, y;
    float    u, v;
    uint32_t color;
};

struct TextureFilterRule {
    std::string match_lower;
    int32_t     flags;
};

struct TexFrame {
    int32_t                   width  = 0;
    int32_t                   height = 0;
    std::vector<uint8_t>      cpu_rgba;
    bool                      locked = false;
    bool                      dirty  = false;
    ID3D11Texture2D          *tex    = nullptr;
    ID3D11ShaderResourceView *srv    = nullptr;
};

struct GfxTexture {
    bool                  used              = false;
    bool                  user_freed        = false;
    uint32_t              last_render_frame = 0;
    int32_t               width             = 0;
    int32_t               height  = 0;
    int32_t               flags   = 1;
    int32_t               blend   = 2; /* Blitz3D default texture blend = 2 (multiply) */
    int32_t               coords  = 0;
    float                 u_scale = 1.0f;
    float                 v_scale = 1.0f;
    float                 u_off   = 0.0f;
    float                 v_off   = 0.0f;
    float                 angle   = 0.0f;
    std::vector<TexFrame> frames;
};

struct ImgFrame {
    int32_t                   width  = 0;
    int32_t                   height = 0;
    std::vector<uint8_t>      cpu_rgba;
    bool                      locked = false;
    bool                      dirty  = false;
    ID3D11Texture2D          *tex    = nullptr;
    ID3D11ShaderResourceView *srv    = nullptr;
};

struct GfxImage {
    bool                  used       = false;
    int32_t               width      = 0;
    int32_t               height     = 0;
    int32_t               hx         = 0;
    int32_t               hy         = 0;
    bool                  has_mask   = false;
    uint8_t               mask_r     = 0;
    uint8_t               mask_g     = 0;
    uint8_t               mask_b     = 0;
    std::vector<ImgFrame> frames;
};

struct FontGlyph {
    float   u0, v0, u1, v1;
    int32_t w;
    int32_t h;
    int32_t advance;
};

struct GfxFont {
    bool                      used   = false;
    int32_t                   height = 14;
    int32_t                   max_w  = 8;
    int32_t                   atlas_w = 0;
    int32_t                   atlas_h = 0;
    FontGlyph                 glyphs[128];
    ID3D11Texture2D          *tex = nullptr;
    ID3D11ShaderResourceView *srv = nullptr;
};

struct MeshCacheKey {
    uint32_t mesh_id;
    uint32_t surface_id;
    bool operator==(const MeshCacheKey &o) const {
        return mesh_id == o.mesh_id && surface_id == o.surface_id;
    }
};

struct MeshCacheKeyHash {
    size_t operator()(const MeshCacheKey &k) const noexcept {
        return ((size_t)k.mesh_id * 1315423911u) ^ ((size_t)k.surface_id * 2654435761u);
    }
};

struct MeshCacheEntry {
    uint32_t      version     = 0;
    ID3D11Buffer *vb          = nullptr;
    ID3D11Buffer *ib          = nullptr;
    uint32_t      vb_cap      = 0;
    uint32_t      ib_cap      = 0;
    uint32_t      index_count = 0;
};

enum class Cmd2DType : uint8_t {
    Cls = 0,
    Plot,
    Line,
    Rect,
    Oval,
    DrawImage,
    DrawBlock,
    DrawImageRect,
    TileImage,
    Text
};

struct Cmd2D {
    Cmd2DType type;
    uint32_t  color;
    int32_t   x, y, w, h;
    int32_t   rx, ry, rw, rh;
    int32_t   handle;
    int32_t   frame;
    int32_t   solid;
    int32_t   font_id;
    int32_t   cx, cy;
    std::string text;
};

struct GfxModeInfo {
    int32_t w, h, depth;
};

/* ========================================================================== */
/* Global Renderer State                                                      */
/* ========================================================================== */

struct GfxState {
    bool initialized = false;
    bool is_warp     = false;
    bool is_headless = false;
    bool fullscreen  = false;
    bool debug_layer = false;
    bool verbose     = false;
    int32_t is_replay = 0;

    HWND    hwnd   = nullptr;
    int32_t width  = 800;
    int32_t height = 600;

    uint32_t error_count   = 0;
    uint32_t draw_calls    = 0;
    uint32_t frame_counter = 1;
    std::string adapter_name;

    /* D3D11 core */
    ID3D11Device           *device     = nullptr;
    ID3D11DeviceContext    *ctx        = nullptr;
    IDXGISwapChain         *swapchain  = nullptr;
    ID3D11Texture2D        *rt_tex     = nullptr; /* offscreen RT (headless) or nullptr */
    ID3D11RenderTargetView *rtv        = nullptr;
    ID3D11Texture2D        *ds_tex     = nullptr;
    ID3D11DepthStencilView *dsv        = nullptr;

    /* 3D pipeline */
    ID3D11VertexShader *vs_3d = nullptr;
    ID3D11PixelShader  *ps_3d = nullptr;
    ID3D11InputLayout  *il_3d = nullptr;
    ID3D11Buffer       *cb_frame  = nullptr;
    ID3D11Buffer       *cb_object = nullptr;

    /* 2D pipeline */
    ID3D11VertexShader *vs_2d = nullptr;
    ID3D11PixelShader  *ps_2d = nullptr;
    ID3D11InputLayout  *il_2d = nullptr;
    ID3D11Buffer       *cb_2d = nullptr;
    ID3D11Buffer       *vb_2d = nullptr;
    uint32_t            vb_2d_cap = 0;

    /* States */
    ID3D11RasterizerState   *rs_cull_back = nullptr;
    ID3D11RasterizerState   *rs_cull_none = nullptr;
    ID3D11RasterizerState   *rs_cull_back_noclip = nullptr;
    ID3D11RasterizerState   *rs_cull_none_noclip = nullptr;
    ID3D11DepthStencilState *ds_rw        = nullptr;
    ID3D11DepthStencilState *ds_ro        = nullptr;
    ID3D11DepthStencilState *ds_off       = nullptr;
    ID3D11BlendState        *bs_opaque    = nullptr;
    ID3D11BlendState        *bs_alpha     = nullptr;
    ID3D11BlendState        *bs_multiply  = nullptr;
    ID3D11BlendState        *bs_add       = nullptr;
    ID3D11SamplerState      *samp_ww_lin  = nullptr;
    ID3D11SamplerState      *samp_cw_lin  = nullptr;
    ID3D11SamplerState      *samp_wc_lin  = nullptr;
    ID3D11SamplerState      *samp_cc_lin  = nullptr;
    ID3D11SamplerState      *samp_clamp_pt = nullptr;

    /* Fallback 1x1 white texture */
    ID3D11Texture2D          *white_tex = nullptr;
    ID3D11ShaderResourceView *white_srv = nullptr;

    /* Scene provider */
    bool has_scene = false;
    GfxSceneProvider scene = {};

    /* Mesh VB/IB cache */
    std::unordered_map<MeshCacheKey, MeshCacheEntry, MeshCacheKeyHash> mesh_cache;

    /* Pools */
    std::vector<GfxTexture>        textures;
    std::vector<GfxImage>          images;
    std::vector<GfxFont>           fonts;
    std::vector<TextureFilterRule> tex_filters;
    std::vector<Cmd2D>             queue_2d;
    std::vector<GfxModeInfo>       gfx_modes;

    /* 2D drawing state */
    uint8_t cls_r = 0, cls_g = 0, cls_b = 0;
    uint8_t cur_r = 255, cur_g = 255, cur_b = 255;
    int32_t active_buffer   = kBufBackBuffer;
    int32_t active_font     = 0;
    int32_t default_font    = 0;
    bool    auto_mid_handle = false;
    bool    world_rendered  = false;
    bool    did_cls         = false;

    /* CameraProject output */
    float proj_x = 0.0f;
    float proj_y = 0.0f;
    float proj_z = 0.0f;
};

static GfxState g;

static void record_error(const char *msg, HRESULT hr = S_OK) {
    g.error_count++;
    if (FAILED(hr)) {
        fprintf(stderr, "[gfx_d3d11] ERROR: %s (hr=0x%08lX)\n", msg, (unsigned long)hr);
    } else {
        fprintf(stderr, "[gfx_d3d11] ERROR: %s\n", msg);
    }
}

/* ========================================================================== */
/* GPU Texture Helpers                                                        */
/* ========================================================================== */

static bool upload_rgba_texture(
    int32_t w, int32_t h, const uint8_t *rgba, bool mipmap,
    ID3D11Texture2D **out_tex, ID3D11ShaderResourceView **out_srv)
{
    *out_tex = nullptr;
    *out_srv = nullptr;
    if (!g.device || !g.ctx || w <= 0 || h <= 0 || !rgba) return false;

    bool do_mips = mipmap && w > 1 && h > 1;
    D3D11_TEXTURE2D_DESC td = {};
    td.Width = (UINT)w;
    td.Height = (UINT)h;
    td.MipLevels = do_mips ? 0u : 1u;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE | (do_mips ? D3D11_BIND_RENDER_TARGET : 0u);
    td.MiscFlags = do_mips ? D3D11_RESOURCE_MISC_GENERATE_MIPS : 0u;

    ID3D11Texture2D *tex = nullptr;
    HRESULT hr = S_OK;
    if (do_mips) {
        hr = g.device->CreateTexture2D(&td, nullptr, &tex);
        if (FAILED(hr)) {
            do_mips = false;
            td.MipLevels = 1;
            td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            td.MiscFlags = 0;
        }
    }
    if (!do_mips) {
        D3D11_SUBRESOURCE_DATA init = {};
        init.pSysMem = rgba;
        init.SysMemPitch = (UINT)(w * 4);
        hr = g.device->CreateTexture2D(&td, &init, &tex);
        if (FAILED(hr)) {
            record_error("CreateTexture2D failed", hr);
            return false;
        }
    } else {
        g.ctx->UpdateSubresource(tex, 0, nullptr, rgba, (UINT)(w * 4), 0);
    }

    D3D11_SHADER_RESOURCE_VIEW_DESC sd = {};
    sd.Format = td.Format;
    sd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    sd.Texture2D.MostDetailedMip = 0;
    sd.Texture2D.MipLevels = do_mips ? (UINT)-1 : 1u;

    ID3D11ShaderResourceView *srv = nullptr;
    hr = g.device->CreateShaderResourceView(tex, &sd, &srv);
    if (FAILED(hr)) {
        safe_release(tex);
        record_error("CreateShaderResourceView failed", hr);
        return false;
    }

    if (do_mips) {
        g.ctx->GenerateMips(srv);
    }

    *out_tex = tex;
    *out_srv = srv;
    return true;
}

static void sync_tex_frame(TexFrame &f, bool mipmap) {
    if (!f.dirty && f.srv) return;
    if (f.cpu_rgba.empty() || f.width <= 0 || f.height <= 0) return;
    if (!f.tex || mipmap) {
        safe_release(f.srv);
        safe_release(f.tex);
        upload_rgba_texture(f.width, f.height, f.cpu_rgba.data(), mipmap, &f.tex, &f.srv);
    } else {
        g.ctx->UpdateSubresource(f.tex, 0, nullptr, f.cpu_rgba.data(), (UINT)(f.width * 4), 0);
    }
    f.dirty = false;
}

static void sync_img_frame(ImgFrame &f) {
    if (!f.dirty && f.srv) return;
    if (f.cpu_rgba.empty() || f.width <= 0 || f.height <= 0) return;
    if (!f.tex) {
        upload_rgba_texture(f.width, f.height, f.cpu_rgba.data(), false, &f.tex, &f.srv);
    } else {
        g.ctx->UpdateSubresource(f.tex, 0, nullptr, f.cpu_rgba.data(), (UINT)(f.width * 4), 0);
    }
    f.dirty = false;
}

static int32_t apply_texture_filters(const char *file, int32_t flags) {
    std::string lower = to_lower_str(file);
    for (const auto &rule : g.tex_filters) {
        if (rule.match_lower.empty() || lower.find(rule.match_lower) != std::string::npos) {
            flags |= rule.flags;
        }
    }
    return flags;
}

static ID3D11SamplerState *pick_sampler(int32_t flags) {
    bool clamp_u = (flags & GFX_TEX_CLAMP_U) != 0;
    bool clamp_v = (flags & GFX_TEX_CLAMP_V) != 0;
    if (clamp_u && clamp_v) return g.samp_cc_lin;
    if (clamp_u) return g.samp_cw_lin;
    if (clamp_v) return g.samp_wc_lin;
    return g.samp_ww_lin;
}

static void build_tex_transform_rows(const GfxTexture &t, float row0[4], float row1[4]) {
    float su = (fabsf(t.u_scale) > 1e-6f) ? (1.0f / t.u_scale) : 1.0f;
    float sv = (fabsf(t.v_scale) > 1e-6f) ? (1.0f / t.v_scale) : 1.0f;
    float rad = t.angle * kDegToRad;
    float cs = cosf(rad);
    float sn = sinf(rad);
    /* u' = (u*cs - v*sn)*su - u_off, v' = (u*sn + v*cs)*sv - v_off */
    row0[0] = cs * su;
    row0[1] = -sn * su;
    row0[2] = -t.u_off;
    row0[3] = 0.0f;
    row1[0] = sn * sv;
    row1[1] = cs * sv;
    row1[2] = -t.v_off;
    row1[3] = 0.0f;
}

static bool load_image_rgba_helper(const char *file, TRImage *out) {
    memset(out, 0, sizeof(*out));
    if (!file || !file[0]) return false;

    const char *p = file;
    while (p[0] == '.' && (p[1] == '/' || p[1] == '\\')) p += 2;
    if (!p[0]) return false;

    /* Reject bare directory paths like "Gfx/" or "Gfx\" */
    size_t plen = strlen(p);
    if (p[plen - 1] == '/' || p[plen - 1] == '\\') return false;

    if (tex_load_vfs(p, out)) return true;
    if (tex_load_vfs(file, out)) return true;
    if (tex_load_os(file, out)) return true;
    if (!strchr(p, '/') && !strchr(p, '\\')) {
        std::string gfx_path = std::string("Gfx\\") + p;
        if (tex_load_vfs(gfx_path.c_str(), out)) return true;
    }

    static std::unordered_set<std::string> s_warned_missing;
    std::string key = to_lower_str(file);
    if (s_warned_missing.insert(key).second && g.verbose) {
        fprintf(stderr, "[gfx_d3d11] MISSING texture: '%s' -> returning 0 (Blitz3D contract)\n", file);
    }
    return false;
}

static void release_texture(GfxTexture &t);

static int32_t alloc_texture_slot() {
    /* Prefer fresh unused slots so user_freed textures referenced by
     * hidden Blitz3D brushes/sprites (e.g. AlphaGUI Font.png templates)
     * remain valid and are never overwritten. */
    for (int32_t i = 1; i < kMaxTextures; ++i) {
        if (!g.textures[i].used) return i;
    }
    /* Emergency fallback only if all 4096 slots are occupied: recycle
     * the least-recently-rendered user_freed texture. */
    int32_t best = 0;
    uint32_t oldest = UINT32_MAX;
    for (int32_t i = 1; i < kMaxTextures; ++i) {
        if (g.textures[i].user_freed && g.textures[i].last_render_frame < oldest) {
            oldest = g.textures[i].last_render_frame;
            best = i;
        }
    }
    if (best > 0) {
        release_texture(g.textures[best]);
        return best;
    }
    return 0;
}

static int32_t alloc_image_slot() {
    for (int32_t i = 1; i < kMaxImages; ++i) {
        if (!g.images[i].used) return i;
    }
    return 0;
}

static int32_t alloc_font_slot() {
    for (int32_t i = 1; i < kMaxFonts; ++i) {
        if (!g.fonts[i].used) return i;
    }
    return 0;
}

static void release_texture(GfxTexture &t) {
    for (auto &f : t.frames) {
        safe_release(f.srv);
        safe_release(f.tex);
        f.cpu_rgba.clear();
    }
    t.frames.clear();
    t = GfxTexture{};
}

static void release_image(GfxImage &im) {
    for (auto &f : im.frames) {
        safe_release(f.srv);
        safe_release(f.tex);
        f.cpu_rgba.clear();
    }
    im.frames.clear();
    im = GfxImage{};
}

static void release_font(GfxFont &fn) {
    safe_release(fn.srv);
    safe_release(fn.tex);
    fn = GfxFont{};
}

/* ========================================================================== */
/* Render Target / Depth Buffer / SwapChain Creation                          */
/* ========================================================================== */

static void release_render_targets() {
    safe_release(g.dsv);
    safe_release(g.ds_tex);
    safe_release(g.rtv);
    safe_release(g.rt_tex);
}

static bool create_render_targets() {
    release_render_targets();
    if (!g.device || g.width <= 0 || g.height <= 0) return false;

    ID3D11Texture2D *backbuf = nullptr;
    HRESULT hr = S_OK;
    if (g.is_headless) {
        D3D11_TEXTURE2D_DESC td = {};
        td.Width = (UINT)g.width;
        td.Height = (UINT)g.height;
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        hr = g.device->CreateTexture2D(&td, nullptr, &g.rt_tex);
        if (FAILED(hr)) {
            record_error("Failed to create headless RT texture", hr);
            return false;
        }
        backbuf = g.rt_tex;
        backbuf->AddRef();
    } else {
        hr = g.swapchain->GetBuffer(0, __uuidof(ID3D11Texture2D), (void **)&backbuf);
        if (FAILED(hr)) {
            record_error("SwapChain GetBuffer(0) failed", hr);
            return false;
        }
    }

    hr = g.device->CreateRenderTargetView(backbuf, nullptr, &g.rtv);
    safe_release(backbuf);
    if (FAILED(hr)) {
        record_error("CreateRenderTargetView failed", hr);
        return false;
    }

    D3D11_TEXTURE2D_DESC dd = {};
    dd.Width = (UINT)g.width;
    dd.Height = (UINT)g.height;
    dd.MipLevels = 1;
    dd.ArraySize = 1;
    dd.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
    dd.SampleDesc.Count = 1;
    dd.Usage = D3D11_USAGE_DEFAULT;
    dd.BindFlags = D3D11_BIND_DEPTH_STENCIL;
    hr = g.device->CreateTexture2D(&dd, nullptr, &g.ds_tex);
    if (FAILED(hr)) {
        record_error("CreateTexture2D depth failed", hr);
        return false;
    }

    hr = g.device->CreateDepthStencilView(g.ds_tex, nullptr, &g.dsv);
    if (FAILED(hr)) {
        record_error("CreateDepthStencilView failed", hr);
        return false;
    }

    return true;
}

static bool create_swapchain_for_hwnd(HWND hwnd, int32_t w, int32_t h) {
    safe_release(g.swapchain);
    if (!g.device || !hwnd) return false;

    IDXGIDevice *dxgi_dev = nullptr;
    HRESULT hr = g.device->QueryInterface(__uuidof(IDXGIDevice), (void **)&dxgi_dev);
    if (FAILED(hr)) {
        record_error("QueryInterface IDXGIDevice failed", hr);
        return false;
    }
    IDXGIAdapter *adapter = nullptr;
    dxgi_dev->GetAdapter(&adapter);
    IDXGIFactory *factory = nullptr;
    if (adapter) adapter->GetParent(__uuidof(IDXGIFactory), (void **)&factory);
    safe_release(adapter);
    safe_release(dxgi_dev);
    if (!factory) {
        record_error("Failed to obtain IDXGIFactory");
        return false;
    }

    DXGI_SWAP_CHAIN_DESC sd = {};
    sd.BufferCount = 2;
    sd.BufferDesc.Width = (UINT)w;
    sd.BufferDesc.Height = (UINT)h;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferDesc.RefreshRate.Numerator = 60;
    sd.BufferDesc.RefreshRate.Denominator = 1;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = hwnd;
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;

    hr = factory->CreateSwapChain(g.device, &sd, &g.swapchain);
    if (FAILED(hr)) {
        sd.BufferCount = 1;
        sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
        hr = factory->CreateSwapChain(g.device, &sd, &g.swapchain);
    }
    factory->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER);
    safe_release(factory);

    if (FAILED(hr)) {
        record_error("CreateSwapChain failed", hr);
        return false;
    }
    return true;
}

static bool compile_shader(const char *src, const char *entry, const char *target, ID3DBlob **out_blob) {
    *out_blob = nullptr;
    ID3DBlob *err = nullptr;
    UINT flags = D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3;
    HRESULT hr = D3DCompile(src, strlen(src), nullptr, nullptr, nullptr, entry, target, flags, 0, out_blob, &err);
    if (FAILED(hr)) {
        if (err) {
            fprintf(stderr, "[gfx_d3d11] Shader compile error (%s): %s\n",
                    entry, (const char *)err->GetBufferPointer());
            err->Release();
        }
        record_error("D3DCompile failed", hr);
        return false;
    }
    safe_release(err);
    return true;
}

static bool create_pipelines_and_states() {
    /* 3D shaders */
    ID3DBlob *vs3_blob = nullptr, *ps3_blob = nullptr;
    if (!compile_shader(kShader3DSource, "VS_Main", "vs_4_0", &vs3_blob)) return false;
    if (!compile_shader(kShader3DSource, "PS_Main", "ps_4_0", &ps3_blob)) {
        safe_release(vs3_blob);
        return false;
    }

    HRESULT hr = g.device->CreateVertexShader(vs3_blob->GetBufferPointer(), vs3_blob->GetBufferSize(), nullptr, &g.vs_3d);
    if (FAILED(hr)) { safe_release(vs3_blob); safe_release(ps3_blob); record_error("CreateVertexShader 3D", hr); return false; }
    hr = g.device->CreatePixelShader(ps3_blob->GetBufferPointer(), ps3_blob->GetBufferSize(), nullptr, &g.ps_3d);
    safe_release(ps3_blob);
    if (FAILED(hr)) { safe_release(vs3_blob); record_error("CreatePixelShader 3D", hr); return false; }

    D3D11_INPUT_ELEMENT_DESC il3_desc[] = {
        { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0,  0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "NORMAL",   0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "COLOR",    0, DXGI_FORMAT_R8G8B8A8_UNORM,  0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,    0, 28, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "TEXCOORD", 1, DXGI_FORMAT_R32G32_FLOAT,    0, 36, D3D11_INPUT_PER_VERTEX_DATA, 0 },
    };
    hr = g.device->CreateInputLayout(il3_desc, 5, vs3_blob->GetBufferPointer(), vs3_blob->GetBufferSize(), &g.il_3d);
    safe_release(vs3_blob);
    if (FAILED(hr)) { record_error("CreateInputLayout 3D", hr); return false; }

    /* 2D shaders */
    ID3DBlob *vs2_blob = nullptr, *ps2_blob = nullptr;
    if (!compile_shader(kShader2DSource, "VS_2D", "vs_4_0", &vs2_blob)) return false;
    if (!compile_shader(kShader2DSource, "PS_2D", "ps_4_0", &ps2_blob)) {
        safe_release(vs2_blob);
        return false;
    }

    hr = g.device->CreateVertexShader(vs2_blob->GetBufferPointer(), vs2_blob->GetBufferSize(), nullptr, &g.vs_2d);
    if (FAILED(hr)) { safe_release(vs2_blob); safe_release(ps2_blob); record_error("CreateVertexShader 2D", hr); return false; }
    hr = g.device->CreatePixelShader(ps2_blob->GetBufferPointer(), ps2_blob->GetBufferSize(), nullptr, &g.ps_2d);
    safe_release(ps2_blob);
    if (FAILED(hr)) { safe_release(vs2_blob); record_error("CreatePixelShader 2D", hr); return false; }

    D3D11_INPUT_ELEMENT_DESC il2_desc[] = {
        { "POSITION", 0, DXGI_FORMAT_R32G32_FLOAT,   0,  0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,   0,  8, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "COLOR",    0, DXGI_FORMAT_R8G8B8A8_UNORM, 0, 16, D3D11_INPUT_PER_VERTEX_DATA, 0 },
    };
    hr = g.device->CreateInputLayout(il2_desc, 3, vs2_blob->GetBufferPointer(), vs2_blob->GetBufferSize(), &g.il_2d);
    safe_release(vs2_blob);
    if (FAILED(hr)) { record_error("CreateInputLayout 2D", hr); return false; }

    /* Constant buffers */
    auto make_cb = [](UINT bytes, ID3D11Buffer **out) -> bool {
        D3D11_BUFFER_DESC bd = {};
        bd.ByteWidth = (bytes + 15u) & ~15u;
        bd.Usage = D3D11_USAGE_DYNAMIC;
        bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        HRESULT h = g.device->CreateBuffer(&bd, nullptr, out);
        if (FAILED(h)) { record_error("CreateBuffer CB failed", h); return false; }
        return true;
    };
    if (!make_cb((UINT)sizeof(CbPerFrame), &g.cb_frame)) return false;
    if (!make_cb((UINT)sizeof(CbPerObject), &g.cb_object)) return false;
    if (!make_cb((UINT)sizeof(Cb2D), &g.cb_2d)) return false;

    /* Dynamic 2D vertex buffer */
    g.vb_2d_cap = 16384;
    D3D11_BUFFER_DESC vbd = {};
    vbd.ByteWidth = g.vb_2d_cap * (UINT)sizeof(Vertex2D);
    vbd.Usage = D3D11_USAGE_DYNAMIC;
    vbd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    vbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    hr = g.device->CreateBuffer(&vbd, nullptr, &g.vb_2d);
    if (FAILED(hr)) { record_error("CreateBuffer 2D VB failed", hr); return false; }

    /* Rasterizer states */
    D3D11_RASTERIZER_DESC rd = {};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_BACK;
    rd.FrontCounterClockwise = FALSE;
    rd.DepthClipEnable = TRUE;
    g.device->CreateRasterizerState(&rd, &g.rs_cull_back);
    rd.CullMode = D3D11_CULL_NONE;
    g.device->CreateRasterizerState(&rd, &g.rs_cull_none);
    rd.DepthClipEnable = FALSE;
    rd.CullMode = D3D11_CULL_BACK;
    g.device->CreateRasterizerState(&rd, &g.rs_cull_back_noclip);
    rd.CullMode = D3D11_CULL_NONE;
    g.device->CreateRasterizerState(&rd, &g.rs_cull_none_noclip);

    /* Depth-stencil states */
    D3D11_DEPTH_STENCIL_DESC dsd = {};
    dsd.DepthEnable = TRUE;
    dsd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
    dsd.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
    g.device->CreateDepthStencilState(&dsd, &g.ds_rw);
    dsd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    g.device->CreateDepthStencilState(&dsd, &g.ds_ro);
    dsd.DepthEnable = FALSE;
    g.device->CreateDepthStencilState(&dsd, &g.ds_off);

    /* Blend states */
    D3D11_BLEND_DESC bd = {};
    bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    bd.RenderTarget[0].BlendEnable = FALSE;
    g.device->CreateBlendState(&bd, &g.bs_opaque);

    bd.RenderTarget[0].BlendEnable = TRUE;
    bd.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA;
    bd.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
    bd.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
    bd.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
    bd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
    bd.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    g.device->CreateBlendState(&bd, &g.bs_alpha);

    bd.RenderTarget[0].SrcBlend = D3D11_BLEND_DEST_COLOR;
    bd.RenderTarget[0].DestBlend = D3D11_BLEND_ZERO;
    bd.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_DEST_ALPHA;
    bd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ZERO;
    g.device->CreateBlendState(&bd, &g.bs_multiply);

    bd.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA;
    bd.RenderTarget[0].DestBlend = D3D11_BLEND_ONE;
    bd.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
    bd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
    g.device->CreateBlendState(&bd, &g.bs_add);

    /* Sampler states */
    auto make_samp = [](D3D11_FILTER filter, D3D11_TEXTURE_ADDRESS_MODE au, D3D11_TEXTURE_ADDRESS_MODE av,
                        ID3D11SamplerState **out) {
        D3D11_SAMPLER_DESC sd = {};
        sd.Filter = filter;
        sd.AddressU = au;
        sd.AddressV = av;
        sd.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
        sd.MaxAnisotropy = 4;
        sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
        sd.MaxLOD = D3D11_FLOAT32_MAX;
        g.device->CreateSamplerState(&sd, out);
    };
    make_samp(D3D11_FILTER_MIN_MAG_MIP_LINEAR, D3D11_TEXTURE_ADDRESS_WRAP,  D3D11_TEXTURE_ADDRESS_WRAP,  &g.samp_ww_lin);
    make_samp(D3D11_FILTER_MIN_MAG_MIP_LINEAR, D3D11_TEXTURE_ADDRESS_CLAMP, D3D11_TEXTURE_ADDRESS_WRAP,  &g.samp_cw_lin);
    make_samp(D3D11_FILTER_MIN_MAG_MIP_LINEAR, D3D11_TEXTURE_ADDRESS_WRAP,  D3D11_TEXTURE_ADDRESS_CLAMP, &g.samp_wc_lin);
    make_samp(D3D11_FILTER_MIN_MAG_MIP_LINEAR, D3D11_TEXTURE_ADDRESS_CLAMP, D3D11_TEXTURE_ADDRESS_CLAMP, &g.samp_cc_lin);
    make_samp(D3D11_FILTER_MIN_MAG_MIP_POINT,  D3D11_TEXTURE_ADDRESS_CLAMP, D3D11_TEXTURE_ADDRESS_CLAMP, &g.samp_clamp_pt);

    /* 1x1 white fallback texture */
    uint8_t white[4] = { 255, 255, 255, 255 };
    upload_rgba_texture(1, 1, white, false, &g.white_tex, &g.white_srv);
    return g.white_srv != nullptr;
}

static void add_gfx_mode_unique(int32_t w, int32_t h, int32_t depth) {
    for (const auto &m : g.gfx_modes) {
        if (m.w == w && m.h == h && m.depth == depth) return;
    }
    g.gfx_modes.push_back({ w, h, depth });
}

static void enumerate_gfx_modes() {
    g.gfx_modes.clear();
    DEVMODEA dm = {};
    dm.dmSize = sizeof(dm);
    for (DWORD i = 0; EnumDisplaySettingsA(nullptr, i, &dm); ++i) {
        if (dm.dmBitsPerPel < 16 || dm.dmPelsWidth < 640 || dm.dmPelsHeight < 480) continue;
        add_gfx_mode_unique((int32_t)dm.dmPelsWidth, (int32_t)dm.dmPelsHeight, (int32_t)dm.dmBitsPerPel);
    }
    /* Ensure standard classic + modern resolutions exist */
    static const int32_t kStdModes[][2] = {
        { 640, 480 }, { 800, 600 }, { 1024, 768 }, { 1280, 960 },
        { 1280, 720 }, { 1920, 1080 }
    };
    for (const auto &sm : kStdModes) {
        add_gfx_mode_unique(sm[0], sm[1], 32);
    }
    /* Expose 16-bit aliases for every 32-bit mode so legacy Setup.ini (e.g. 800x600x16)
     * resolves cleanly without falling back to mode 1 (640x480). */
    size_t base_count = g.gfx_modes.size();
    for (size_t i = 0; i < base_count; ++i) {
        if (g.gfx_modes[i].depth == 32) {
            add_gfx_mode_unique(g.gfx_modes[i].w, g.gfx_modes[i].h, 16);
        }
    }
}

/* ========================================================================== */
/* Matrix Math Helpers                                                        */
/* ========================================================================== */

extern "C" GfxMat4 gfx_mat4_identity(void) {
    GfxMat4 r = {};
    r.m[0][0] = 1.0f;
    r.m[1][1] = 1.0f;
    r.m[2][2] = 1.0f;
    r.m[3][3] = 1.0f;
    return r;
}

extern "C" GfxMat4 gfx_mat4_mul(const GfxMat4 *a, const GfxMat4 *b) {
    GfxMat4 r = {};
    for (int i = 0; i < 4; ++i) {
        for (int j = 0; j < 4; ++j) {
            r.m[i][j] =
                a->m[i][0] * b->m[0][j] +
                a->m[i][1] * b->m[1][j] +
                a->m[i][2] * b->m[2][j] +
                a->m[i][3] * b->m[3][j];
        }
    }
    return r;
}

extern "C" GfxMat4 gfx_mat4_inverse_affine(const GfxMat4 *m) {
    /* Full 4x4 cofactor inversion so scaled/sheared camera transforms also work */
    float a00 = m->m[0][0], a01 = m->m[0][1], a02 = m->m[0][2];
    float a10 = m->m[1][0], a11 = m->m[1][1], a12 = m->m[1][2];
    float a20 = m->m[2][0], a21 = m->m[2][1], a22 = m->m[2][2];

    float c00 =  (a11 * a22 - a12 * a21);
    float c01 = -(a10 * a22 - a12 * a20);
    float c02 =  (a10 * a21 - a11 * a20);

    float det = a00 * c00 + a01 * c01 + a02 * c02;
    if (fabsf(det) < 1e-8f) {
        return gfx_mat4_identity();
    }
    float inv_det = 1.0f / det;

    GfxMat4 r = gfx_mat4_identity();
    r.m[0][0] = c00 * inv_det;
    r.m[1][0] = c01 * inv_det;
    r.m[2][0] = c02 * inv_det;

    r.m[0][1] = -(a01 * a22 - a02 * a21) * inv_det;
    r.m[1][1] =  (a00 * a22 - a02 * a20) * inv_det;
    r.m[2][1] = -(a00 * a21 - a01 * a20) * inv_det;

    r.m[0][2] =  (a01 * a12 - a02 * a11) * inv_det;
    r.m[1][2] = -(a00 * a12 - a02 * a10) * inv_det;
    r.m[2][2] =  (a00 * a11 - a01 * a10) * inv_det;

    float tx = m->m[3][0], ty = m->m[3][1], tz = m->m[3][2];
    r.m[3][0] = -(tx * r.m[0][0] + ty * r.m[1][0] + tz * r.m[2][0]);
    r.m[3][1] = -(tx * r.m[0][1] + ty * r.m[1][1] + tz * r.m[2][1]);
    r.m[3][2] = -(tx * r.m[0][2] + ty * r.m[1][2] + tz * r.m[2][2]);
    return r;
}

static GfxMat4 normal_matrix_from_world(const GfxMat4 *w) {
    /* Inverse-transpose of upper 3x3 for row-vector transform */
    GfxMat4 inv = gfx_mat4_inverse_affine(w);
    GfxMat4 n = gfx_mat4_identity();
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) {
            n.m[i][j] = inv.m[j][i];
        }
    }
    return n;
}

extern "C" GfxMat4 gfx_mat4_translation(float x, float y, float z) {
    GfxMat4 r = gfx_mat4_identity();
    r.m[3][0] = x;
    r.m[3][1] = y;
    r.m[3][2] = z;
    return r;
}

extern "C" GfxMat4 gfx_mat4_scale(float sx, float sy, float sz) {
    GfxMat4 r = {};
    r.m[0][0] = sx;
    r.m[1][1] = sy;
    r.m[2][2] = sz;
    r.m[3][3] = 1.0f;
    return r;
}

extern "C" GfxMat4 gfx_mat4_rotation_x(float deg) {
    float c = cosf(deg * kDegToRad), s = sinf(deg * kDegToRad);
    GfxMat4 r = gfx_mat4_identity();
    r.m[1][1] = c;  r.m[1][2] = s;
    r.m[2][1] = -s; r.m[2][2] = c;
    return r;
}

extern "C" GfxMat4 gfx_mat4_rotation_y(float deg) {
    float c = cosf(deg * kDegToRad), s = sinf(deg * kDegToRad);
    GfxMat4 r = gfx_mat4_identity();
    r.m[0][0] = c;  r.m[0][2] = -s;
    r.m[2][0] = s;  r.m[2][2] = c;
    return r;
}

extern "C" GfxMat4 gfx_mat4_rotation_z(float deg) {
    float c = cosf(deg * kDegToRad), s = sinf(deg * kDegToRad);
    GfxMat4 r = gfx_mat4_identity();
    r.m[0][0] = c;  r.m[0][1] = s;
    r.m[1][0] = -s; r.m[1][1] = c;
    return r;
}

extern "C" GfxMat4 gfx_mat4_projection_blitz(float zoom, float vp_w, float vp_h, float near_z, float far_z) {
    if (zoom < 0.01f) zoom = 1.0f;
    if (vp_w < 1.0f) vp_w = 1.0f;
    if (vp_h < 1.0f) vp_h = 1.0f;
    if (near_z < 0.001f) near_z = 0.001f;
    if (far_z <= near_z + 0.01f) far_z = near_z + 100.0f;

    GfxMat4 p = {};
    p.m[0][0] = zoom;
    p.m[1][1] = zoom * (vp_w / vp_h);
    p.m[2][2] = far_z / (far_z - near_z);
    p.m[2][3] = 1.0f;
    p.m[3][2] = (-near_z * far_z) / (far_z - near_z);
    return p;
}

extern "C" bool gfx_camera_project(const GfxCameraDesc *cam, float wx, float wy, float wz) {
    if (!cam) return false;
    GfxMat4 view = gfx_mat4_inverse_affine(&cam->world);
    float vw = cam->vp_w > 0 ? (float)cam->vp_w : (float)g.width;
    float vh = cam->vp_h > 0 ? (float)cam->vp_h : (float)g.height;
    GfxMat4 proj = gfx_mat4_projection_blitz(cam->zoom, vw, vh, cam->near_z, cam->far_z);

    float vx = wx * view.m[0][0] + wy * view.m[1][0] + wz * view.m[2][0] + view.m[3][0];
    float vy = wx * view.m[0][1] + wy * view.m[1][1] + wz * view.m[2][1] + view.m[3][1];
    float vz = wx * view.m[0][2] + wy * view.m[1][2] + wz * view.m[2][2] + view.m[3][2];

    g.proj_z = vz;
    if (fabsf(vz) < 1e-6f) {
        g.proj_x = 0.0f;
        g.proj_y = 0.0f;
        return false;
    }

    float cx = vx * proj.m[0][0] + vy * proj.m[1][0] + vz * proj.m[2][0] + proj.m[3][0];
    float cy = vx * proj.m[0][1] + vy * proj.m[1][1] + vz * proj.m[2][1] + proj.m[3][1];
    float cw = vx * proj.m[0][3] + vy * proj.m[1][3] + vz * proj.m[2][3] + proj.m[3][3];
    if (fabsf(cw) < 1e-6f) cw = vz;

    float ndc_x = cx / cw;
    float ndc_y = cy / cw;
    g.proj_x = (float)cam->vp_x + (ndc_x * 0.5f + 0.5f) * vw;
    g.proj_y = (float)cam->vp_y + (0.5f - ndc_y * 0.5f) * vh;
    return vz > 0.0f;
}

extern "C" float gfx_projected_x(void) { return g.proj_x; }
extern "C" float gfx_projected_y(void) { return g.proj_y; }
extern "C" float gfx_projected_z(void) { return g.proj_z; }

/* ========================================================================== */
/* Device Lifecycle                                                           */
/* ========================================================================== */

extern "C" bool gfx_init(const GfxInitDesc *desc) {
    if (g.initialized) gfx_shutdown();

    GfxInitDesc cfg = {};
    if (desc) {
        cfg = *desc;
    } else {
        cfg.width = 800;
        cfg.height = 600;
        cfg.dpi_aware = 1;
    }

    if (cfg.dpi_aware) {
        /* Safe dynamic lookup for Per-Monitor V2 DPI awareness */
        HMODULE u32 = GetModuleHandleA("user32.dll");
        if (u32) {
            typedef BOOL (WINAPI *SetCtxFn)(HANDLE);
            SetCtxFn fn = (SetCtxFn)(void *)GetProcAddress(u32, "SetProcessDpiAwarenessContext");
            if (fn) {
                fn((HANDLE)(intptr_t)-4); /* DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 */
            }
        }
    }

    g.width = cfg.width > 0 ? cfg.width : 800;
    g.height = cfg.height > 0 ? cfg.height : 600;
    g.hwnd = cfg.hwnd;
    g.is_headless = (cfg.hwnd == nullptr);
    g.fullscreen = (cfg.fullscreen != 0);
    g.is_replay = 0;
    g.error_count = 0;
    g.draw_calls = 0;
    g.world_rendered = false;
    g.did_cls = false;

    g.textures.assign(kMaxTextures, GfxTexture{});
    g.images.assign(kMaxImages, GfxImage{});
    g.fonts.assign(kMaxFonts, GfxFont{});
    g.tex_filters.clear();
    g.queue_2d.clear();
    enumerate_gfx_modes();

    const D3D_FEATURE_LEVEL levels[] = {
        D3D_FEATURE_LEVEL_11_0,
        D3D_FEATURE_LEVEL_10_1,
        D3D_FEATURE_LEVEL_10_0
    };
    D3D_FEATURE_LEVEL got_level = D3D_FEATURE_LEVEL_10_0;
    UINT create_flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
    if (cfg.enable_debug) create_flags |= D3D11_CREATE_DEVICE_DEBUG;

    HRESULT hr = E_FAIL;
    D3D_DRIVER_TYPE drivers[2] = { D3D_DRIVER_TYPE_HARDWARE, D3D_DRIVER_TYPE_WARP };
    int driver_count = cfg.force_warp ? 1 : 2;
    if (cfg.force_warp) drivers[0] = D3D_DRIVER_TYPE_WARP;

    for (int di = 0; di < driver_count; ++di) {
        hr = D3D11CreateDevice(
            nullptr, drivers[di], nullptr, create_flags,
            levels, 3, D3D11_SDK_VERSION,
            &g.device, &got_level, &g.ctx);
        if (FAILED(hr) && (create_flags & D3D11_CREATE_DEVICE_DEBUG)) {
            create_flags &= ~D3D11_CREATE_DEVICE_DEBUG;
            hr = D3D11CreateDevice(
                nullptr, drivers[di], nullptr, create_flags,
                levels, 3, D3D11_SDK_VERSION,
                &g.device, &got_level, &g.ctx);
        }
        if (SUCCEEDED(hr)) {
            g.is_warp = (drivers[di] == D3D_DRIVER_TYPE_WARP);
            g.debug_layer = (create_flags & D3D11_CREATE_DEVICE_DEBUG) != 0;
            break;
        }
    }
    if (FAILED(hr)) {
        record_error("D3D11CreateDevice failed (both HW and WARP)", hr);
        return false;
    }

    /* Record adapter description */
    IDXGIDevice *dxgi_dev = nullptr;
    if (SUCCEEDED(g.device->QueryInterface(__uuidof(IDXGIDevice), (void **)&dxgi_dev))) {
        IDXGIAdapter *adapter = nullptr;
        if (SUCCEEDED(dxgi_dev->GetAdapter(&adapter))) {
            DXGI_ADAPTER_DESC ad = {};
            if (SUCCEEDED(adapter->GetDesc(&ad))) {
                char buf[256] = {};
                WideCharToMultiByte(CP_UTF8, 0, ad.Description, -1, buf, (int)sizeof(buf) - 1, nullptr, nullptr);
                g.adapter_name = buf;
            }
            safe_release(adapter);
        }
        safe_release(dxgi_dev);
    }

    if (!g.is_headless) {
        if (!create_swapchain_for_hwnd(g.hwnd, g.width, g.height)) {
            gfx_shutdown();
            return false;
        }
    }

    if (!create_render_targets() || !create_pipelines_and_states()) {
        gfx_shutdown();
        return false;
    }

    g.initialized = true;

    /* Create crisp default bitmap font for Text() */
    g.default_font = gfx_load_font("Consolas", 16, 1, 0, 0);
    if (!g.default_font) g.default_font = gfx_load_font("Arial", 16, 1, 0, 0);
    g.active_font = g.default_font;
    return true;
}

extern "C" bool gfx_init_headless(int32_t width, int32_t height, bool force_warp) {
    GfxInitDesc d = {};
    d.hwnd = nullptr;
    d.width = width;
    d.height = height;
    d.force_warp = force_warp ? 1 : 0;
    d.enable_debug = 0;
    d.dpi_aware = 0;
    return gfx_init(&d);
}

extern "C" void gfx_invalidate_mesh_cache(void) {
    for (auto &kv : g.mesh_cache) {
        safe_release(kv.second.vb);
        safe_release(kv.second.ib);
    }
    g.mesh_cache.clear();
}

extern "C" void gfx_shutdown(void) {
    gfx_invalidate_mesh_cache();

    for (auto &t : g.textures) {
        if (t.used) release_texture(t);
    }
    g.textures.clear();
    for (auto &im : g.images) {
        if (im.used) release_image(im);
    }
    g.images.clear();
    for (auto &fn : g.fonts) {
        if (fn.used) release_font(fn);
    }
    g.fonts.clear();
    g.queue_2d.clear();
    g.tex_filters.clear();

    safe_release(g.white_srv);
    safe_release(g.white_tex);
    safe_release(g.samp_clamp_pt);
    safe_release(g.samp_cc_lin);
    safe_release(g.samp_wc_lin);
    safe_release(g.samp_cw_lin);
    safe_release(g.samp_ww_lin);
    safe_release(g.bs_add);
    safe_release(g.bs_multiply);
    safe_release(g.bs_alpha);
    safe_release(g.bs_opaque);
    safe_release(g.ds_off);
    safe_release(g.ds_ro);
    safe_release(g.ds_rw);
    safe_release(g.rs_cull_none_noclip);
    safe_release(g.rs_cull_back_noclip);
    safe_release(g.rs_cull_none);
    safe_release(g.rs_cull_back);
    safe_release(g.vb_2d);
    safe_release(g.cb_2d);
    safe_release(g.cb_object);
    safe_release(g.cb_frame);
    safe_release(g.il_2d);
    safe_release(g.ps_2d);
    safe_release(g.vs_2d);
    safe_release(g.il_3d);
    safe_release(g.ps_3d);
    safe_release(g.vs_3d);

    release_render_targets();
    safe_release(g.swapchain);
    safe_release(g.ctx);
    safe_release(g.device);

    g.initialized = false;
    g.is_warp = false;
    g.is_headless = false;
    g.hwnd = nullptr;
    g.has_scene = false;
    g.default_font = 0;
    g.active_font = 0;
}

extern "C" bool gfx_is_initialized(void) { return g.initialized; }
extern "C" bool gfx_is_warp(void) { return g.is_warp; }
extern "C" bool gfx_is_headless(void) { return g.is_headless; }

extern "C" bool gfx_resize(int32_t width, int32_t height) {
    if (!g.initialized || width <= 0 || height <= 0) return false;
    if (width == g.width && height == g.height) return true;

    g.width = width;
    g.height = height;
    release_render_targets();

    if (!g.is_headless && g.swapchain) {
        HRESULT hr = g.swapchain->ResizeBuffers(0, (UINT)width, (UINT)height, DXGI_FORMAT_UNKNOWN, 0);
        if (FAILED(hr)) {
            record_error("SwapChain ResizeBuffers failed", hr);
            return false;
        }
    }
    return create_render_targets();
}

extern "C" void gfx_set_window(HWND hwnd) {
    g.hwnd = hwnd;
    if (!g.initialized) return;
    if (hwnd && g.is_headless) {
        g.is_headless = false;
        release_render_targets();
        if (create_swapchain_for_hwnd(hwnd, g.width, g.height)) {
            create_render_targets();
        }
    } else if (!hwnd && !g.is_headless) {
        g.is_headless = true;
        release_render_targets();
        safe_release(g.swapchain);
        create_render_targets();
    }
}

extern "C" void gfx_set_replay(int32_t is_replay) { g.is_replay = is_replay ? 1 : 0; }
extern "C" int32_t gfx_is_replay(void) { return g.is_replay; }
extern "C" void gfx_set_verbose(int32_t verbose) { g.verbose = (verbose != 0); }

extern "C" void gfx_set_scene_provider(const GfxSceneProvider *provider) {
    if (provider) {
        g.scene = *provider;
        g.has_scene = true;
    } else {
        g.scene = {};
        g.has_scene = false;
    }
}

extern "C" uint32_t gfx_get_error_count(void) { return g.error_count; }
extern "C" uint32_t gfx_get_draw_calls(void) { return g.draw_calls; }
extern "C" const char *gfx_get_adapter_name(void) { return g.adapter_name.c_str(); }

/* ========================================================================== */
/* Backbuffer Readback & BMP Capture                                          */
/* ========================================================================== */

extern "C" bool gfx_read_backbuffer_rgba(uint8_t *dst, size_t dst_bytes, int32_t *out_w, int32_t *out_h) {
    if (!g.initialized || !g.device || !g.ctx) return false;
    size_t needed = (size_t)g.width * (size_t)g.height * 4u;
    if (out_w) *out_w = g.width;
    if (out_h) *out_h = g.height;
    if (!dst || dst_bytes < needed) return false;

    ID3D11Texture2D *src = nullptr;
    if (g.is_headless) {
        src = g.rt_tex;
        if (src) src->AddRef();
    } else if (g.swapchain) {
        g.swapchain->GetBuffer(0, __uuidof(ID3D11Texture2D), (void **)&src);
    }
    if (!src) return false;

    D3D11_TEXTURE2D_DESC td = {};
    src->GetDesc(&td);
    td.Usage = D3D11_USAGE_STAGING;
    td.BindFlags = 0;
    td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    td.MiscFlags = 0;

    ID3D11Texture2D *staging = nullptr;
    HRESULT hr = g.device->CreateTexture2D(&td, nullptr, &staging);
    if (FAILED(hr)) {
        safe_release(src);
        record_error("CreateTexture2D staging failed", hr);
        return false;
    }

    g.ctx->CopyResource(staging, src);
    safe_release(src);

    D3D11_MAPPED_SUBRESOURCE mapped = {};
    hr = g.ctx->Map(staging, 0, D3D11_MAP_READ, 0, &mapped);
    if (FAILED(hr)) {
        safe_release(staging);
        record_error("Map staging failed", hr);
        return false;
    }

    const uint8_t *srows = (const uint8_t *)mapped.pData;
    for (int32_t y = 0; y < g.height; ++y) {
        memcpy(dst + (size_t)y * (size_t)g.width * 4u,
               srows + (size_t)y * mapped.RowPitch,
               (size_t)g.width * 4u);
    }

    g.ctx->Unmap(staging, 0);
    safe_release(staging);
    return true;
}

extern "C" bool gfx_capture_bmp(const char *path) {
    if (!path || !g.initialized) return false;
    int32_t w = g.width, h = g.height;
    std::vector<uint8_t> rgba((size_t)w * (size_t)h * 4u);
    if (!gfx_read_backbuffer_rgba(rgba.data(), rgba.size(), &w, &h)) return false;

    FILE *fp = nullptr;
    if (fopen_s(&fp, path, "wb") != 0 || !fp) return false;

    uint32_t row_bytes = (uint32_t)w * 4u;
    uint32_t img_bytes = row_bytes * (uint32_t)h;

    BITMAPFILEHEADER bfh = {};
    bfh.bfType = 0x4D42; /* 'BM' */
    bfh.bfOffBits = (DWORD)(sizeof(BITMAPFILEHEADER) + sizeof(BITMAPINFOHEADER));
    bfh.bfSize = bfh.bfOffBits + img_bytes;

    BITMAPINFOHEADER bih = {};
    bih.biSize = sizeof(BITMAPINFOHEADER);
    bih.biWidth = w;
    bih.biHeight = h; /* positive = bottom-up standard BMP */
    bih.biPlanes = 1;
    bih.biBitCount = 32;
    bih.biCompression = BI_RGB;
    bih.biSizeImage = img_bytes;

    fwrite(&bfh, sizeof(bfh), 1, fp);
    fwrite(&bih, sizeof(bih), 1, fp);

    std::vector<uint8_t> bgra_row(row_bytes);
    for (int32_t y = h - 1; y >= 0; --y) {
        const uint8_t *src = rgba.data() + (size_t)y * row_bytes;
        for (int32_t x = 0; x < w; ++x) {
            bgra_row[x * 4 + 0] = src[x * 4 + 2]; /* B */
            bgra_row[x * 4 + 1] = src[x * 4 + 1]; /* G */
            bgra_row[x * 4 + 2] = src[x * 4 + 0]; /* R */
            bgra_row[x * 4 + 3] = 255;
        }
        fwrite(bgra_row.data(), row_bytes, 1, fp);
    }
    fclose(fp);
    return true;
}

/* ========================================================================== */
/* Mesh VB/IB Cache                                                           */
/* ========================================================================== */

static MeshCacheEntry *get_or_upload_surface(const GfxSurfaceDesc &s) {
    if (!s.vertices || s.vertex_count == 0 || !s.indices || s.index_count == 0) return nullptr;

    MeshCacheKey key{ s.mesh_id, s.surface_id };
    MeshCacheEntry &e = g.mesh_cache[key];

    if (e.vb && e.ib && e.version == s.version) {
        return &e;
    }

    uint32_t need_vb = s.vertex_count * (uint32_t)sizeof(GfxVertex);
    uint32_t need_ib = s.index_count * (uint32_t)sizeof(uint32_t);

    if (!e.vb || e.vb_cap < need_vb) {
        safe_release(e.vb);
        uint32_t cap = std::max(need_vb, e.vb_cap * 2u);
        D3D11_BUFFER_DESC bd = {};
        bd.ByteWidth = cap;
        bd.Usage = D3D11_USAGE_DEFAULT;
        bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        if (FAILED(g.device->CreateBuffer(&bd, nullptr, &e.vb))) {
            record_error("Mesh VB CreateBuffer failed");
            return nullptr;
        }
        e.vb_cap = cap;
    }

    if (!e.ib || e.ib_cap < need_ib) {
        safe_release(e.ib);
        uint32_t cap = std::max(need_ib, e.ib_cap * 2u);
        D3D11_BUFFER_DESC bd = {};
        bd.ByteWidth = cap;
        bd.Usage = D3D11_USAGE_DEFAULT;
        bd.BindFlags = D3D11_BIND_INDEX_BUFFER;
        if (FAILED(g.device->CreateBuffer(&bd, nullptr, &e.ib))) {
            record_error("Mesh IB CreateBuffer failed");
            return nullptr;
        }
        e.ib_cap = cap;
    }

    D3D11_BOX vbx = { 0, 0, 0, need_vb, 1, 1 };
    D3D11_BOX ibx = { 0, 0, 0, need_ib, 1, 1 };
    g.ctx->UpdateSubresource(e.vb, 0, &vbx, s.vertices, 0, 0);
    g.ctx->UpdateSubresource(e.ib, 0, &ibx, s.indices, 0, 0);
    e.index_count = s.index_count;
    e.version = s.version;
    return &e;
}

/* ========================================================================== */
/* 2D Dynamic Batch Renderer                                                  */
/* ========================================================================== */

struct Batch2D {
    ID3D11ShaderResourceView *srv = nullptr;
    ID3D11BlendState *bs = nullptr;
    std::vector<Vertex2D> verts;

    void begin(ID3D11ShaderResourceView *s, ID3D11BlendState *b) {
        if (srv != s || bs != b) {
            flush();
            srv = s;
            bs = b;
        }
    }

    void push_tri(const Vertex2D &a, const Vertex2D &b, const Vertex2D &c) {
        verts.push_back(a);
        verts.push_back(b);
        verts.push_back(c);
    }

    void push_quad(float x0, float y0, float x1, float y1,
                   float u0, float v0, float u1, float v1, uint32_t col) {
        Vertex2D a{ x0, y0, u0, v0, col };
        Vertex2D b{ x1, y0, u1, v0, col };
        Vertex2D c{ x1, y1, u1, v1, col };
        Vertex2D d{ x0, y1, u0, v1, col };
        push_tri(a, b, c);
        push_tri(a, c, d);
    }

    void flush() {
        if (verts.empty() || !g.ctx || !g.vb_2d) return;

        size_t total = verts.size();
        size_t offset = 0;
        while (offset < total) {
            size_t chunk = std::min(total - offset, (size_t)g.vb_2d_cap);
            D3D11_MAPPED_SUBRESOURCE mv = {};
            if (FAILED(g.ctx->Map(g.vb_2d, 0, D3D11_MAP_WRITE_DISCARD, 0, &mv))) break;
            memcpy(mv.pData, verts.data() + offset, chunk * sizeof(Vertex2D));
            g.ctx->Unmap(g.vb_2d, 0);

            D3D11_MAPPED_SUBRESOURCE mc = {};
            if (SUCCEEDED(g.ctx->Map(g.cb_2d, 0, D3D11_MAP_WRITE_DISCARD, 0, &mc))) {
                Cb2D cb = {};
                cb.screen[0] = (float)g.width;
                cb.screen[1] = (float)g.height;
                cb.screen[2] = (srv != nullptr) ? 1.0f : 0.0f;
                memcpy(mc.pData, &cb, sizeof(cb));
                g.ctx->Unmap(g.cb_2d, 0);
            }

            ID3D11ShaderResourceView *bind_srv = srv ? srv : g.white_srv;
            float blend_factor[4] = { 0, 0, 0, 0 };
            g.ctx->OMSetBlendState(bs ? bs : g.bs_alpha, blend_factor, 0xFFFFFFFFu);
            g.ctx->PSSetShaderResources(0, 1, &bind_srv);
            g.ctx->Draw((UINT)chunk, 0);
            g.draw_calls++;
            offset += chunk;
        }
        verts.clear();
    }
};

static void flush_2d_queue() {
    if (!g.initialized || g.queue_2d.empty()) return;

    D3D11_VIEWPORT vp = {};
    vp.Width = (float)g.width;
    vp.Height = (float)g.height;
    vp.MinDepth = 0.0f;
    vp.MaxDepth = 1.0f;
    g.ctx->RSSetViewports(1, &vp);
    g.ctx->OMSetRenderTargets(1, &g.rtv, nullptr);
    g.ctx->RSSetState(g.rs_cull_none);
    g.ctx->OMSetDepthStencilState(g.ds_off, 0);
    g.ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    g.ctx->IASetInputLayout(g.il_2d);
    UINT stride = (UINT)sizeof(Vertex2D), voff = 0;
    g.ctx->IASetVertexBuffers(0, 1, &g.vb_2d, &stride, &voff);
    g.ctx->VSSetShader(g.vs_2d, nullptr, 0);
    g.ctx->PSSetShader(g.ps_2d, nullptr, 0);
    g.ctx->VSSetConstantBuffers(0, 1, &g.cb_2d);
    g.ctx->PSSetConstantBuffers(0, 1, &g.cb_2d);
    g.ctx->PSSetSamplers(0, 1, &g.samp_clamp_pt);

    Batch2D batch;
    for (const auto &cmd : g.queue_2d) {
        switch (cmd.type) {
            case Cmd2DType::Cls: {
                batch.flush();
                float cc[4] = {
                    ((cmd.color >>  0) & 0xFFu) / 255.0f,
                    ((cmd.color >>  8) & 0xFFu) / 255.0f,
                    ((cmd.color >> 16) & 0xFFu) / 255.0f,
                    1.0f
                };
                g.ctx->ClearRenderTargetView(g.rtv, cc);
                break;
            }
            case Cmd2DType::Plot: {
                batch.begin(nullptr, g.bs_opaque);
                batch.push_quad((float)cmd.x, (float)cmd.y, (float)(cmd.x + 1), (float)(cmd.y + 1), 0, 0, 1, 1, cmd.color);
                break;
            }
            case Cmd2DType::Line: {
                float dx = (float)(cmd.w - cmd.x);
                float dy = (float)(cmd.h - cmd.y);
                float len = sqrtf(dx * dx + dy * dy);
                if (len < 1e-4f) break;
                float nx = -dy / len * 0.5f;
                float ny =  dx / len * 0.5f;
                batch.begin(nullptr, g.bs_opaque);
                Vertex2D a{ cmd.x + nx, cmd.y + ny, 0, 0, cmd.color };
                Vertex2D b{ cmd.w + nx, cmd.h + ny, 0, 0, cmd.color };
                Vertex2D c{ cmd.w - nx, cmd.h - ny, 0, 0, cmd.color };
                Vertex2D d{ cmd.x - nx, cmd.y - ny, 0, 0, cmd.color };
                batch.push_tri(a, b, c);
                batch.push_tri(a, c, d);
                break;
            }
            case Cmd2DType::Rect: {
                batch.begin(nullptr, g.bs_opaque);
                float x0 = (float)cmd.x, y0 = (float)cmd.y;
                float x1 = (float)(cmd.x + cmd.w), y1 = (float)(cmd.y + cmd.h);
                if (cmd.solid) {
                    batch.push_quad(x0, y0, x1, y1, 0, 0, 1, 1, cmd.color);
                } else {
                    batch.push_quad(x0, y0, x1, y0 + 1, 0, 0, 1, 1, cmd.color);
                    batch.push_quad(x0, y1 - 1, x1, y1, 0, 0, 1, 1, cmd.color);
                    batch.push_quad(x0, y0, x0 + 1, y1, 0, 0, 1, 1, cmd.color);
                    batch.push_quad(x1 - 1, y0, x1, y1, 0, 0, 1, 1, cmd.color);
                }
                break;
            }
            case Cmd2DType::Oval: {
                const int segs = 32;
                float rx = cmd.w * 0.5f, ry = cmd.h * 0.5f;
                float cx = cmd.x + rx, cy = cmd.y + ry;
                batch.begin(nullptr, g.bs_opaque);
                for (int s = 0; s < segs; ++s) {
                    float a0 = (float)s / segs * 2.0f * kPi;
                    float a1 = (float)(s + 1) / segs * 2.0f * kPi;
                    float x0 = cx + cosf(a0) * rx, y0 = cy + sinf(a0) * ry;
                    float x1 = cx + cosf(a1) * rx, y1 = cy + sinf(a1) * ry;
                    if (cmd.solid) {
                        batch.push_tri({ cx, cy, 0, 0, cmd.color }, { x0, y0, 0, 0, cmd.color }, { x1, y1, 0, 0, cmd.color });
                    } else {
                        float xi0 = cx + cosf(a0) * (rx - 1.0f), yi0 = cy + sinf(a0) * (ry - 1.0f);
                        float xi1 = cx + cosf(a1) * (rx - 1.0f), yi1 = cy + sinf(a1) * (ry - 1.0f);
                        batch.push_tri({ x0, y0, 0, 0, cmd.color }, { x1, y1, 0, 0, cmd.color }, { xi1, yi1, 0, 0, cmd.color });
                        batch.push_tri({ x0, y0, 0, 0, cmd.color }, { xi1, yi1, 0, 0, cmd.color }, { xi0, yi0, 0, 0, cmd.color });
                    }
                }
                break;
            }
            case Cmd2DType::DrawImage:
            case Cmd2DType::DrawBlock: {
                if (cmd.handle <= 0 || cmd.handle >= kMaxImages || !g.images[cmd.handle].used) break;
                GfxImage &im = g.images[cmd.handle];
                int32_t fi = clampi(cmd.frame, 0, (int32_t)im.frames.size() - 1);
                ImgFrame &fr = im.frames[fi];
                sync_img_frame(fr);
                if (!fr.srv) break;
                ID3D11BlendState *bs = (cmd.type == Cmd2DType::DrawBlock) ? g.bs_opaque : g.bs_alpha;
                batch.begin(fr.srv, bs);
                float x0 = (float)(cmd.x - im.hx);
                float y0 = (float)(cmd.y - im.hy);
                batch.push_quad(x0, y0, x0 + (float)fr.width, y0 + (float)fr.height, 0, 0, 1, 1, 0xFFFFFFFFu);
                break;
            }
            case Cmd2DType::DrawImageRect: {
                if (cmd.handle <= 0 || cmd.handle >= kMaxImages || !g.images[cmd.handle].used) break;
                GfxImage &im = g.images[cmd.handle];
                int32_t fi = clampi(cmd.frame, 0, (int32_t)im.frames.size() - 1);
                ImgFrame &fr = im.frames[fi];
                sync_img_frame(fr);
                if (!fr.srv || fr.width <= 0 || fr.height <= 0) break;
                batch.begin(fr.srv, g.bs_alpha);
                float x0 = (float)(cmd.x - im.hx);
                float y0 = (float)(cmd.y - im.hy);
                float u0 = (float)cmd.rx / (float)fr.width;
                float v0 = (float)cmd.ry / (float)fr.height;
                float u1 = (float)(cmd.rx + cmd.rw) / (float)fr.width;
                float v1 = (float)(cmd.ry + cmd.rh) / (float)fr.height;
                batch.push_quad(x0, y0, x0 + (float)cmd.rw, y0 + (float)cmd.rh, u0, v0, u1, v1, 0xFFFFFFFFu);
                break;
            }
            case Cmd2DType::TileImage: {
                if (cmd.handle <= 0 || cmd.handle >= kMaxImages || !g.images[cmd.handle].used) break;
                GfxImage &im = g.images[cmd.handle];
                int32_t fi = clampi(cmd.frame, 0, (int32_t)im.frames.size() - 1);
                ImgFrame &fr = im.frames[fi];
                sync_img_frame(fr);
                if (!fr.srv || fr.width <= 0 || fr.height <= 0) break;
                batch.begin(fr.srv, g.bs_alpha);
                int32_t ox = ((cmd.x % fr.width) + fr.width) % fr.width - fr.width;
                int32_t oy = ((cmd.y % fr.height) + fr.height) % fr.height - fr.height;
                for (int32_t ty = oy; ty < g.height; ty += fr.height) {
                    for (int32_t tx = ox; tx < g.width; tx += fr.width) {
                        batch.push_quad((float)tx, (float)ty, (float)(tx + fr.width), (float)(ty + fr.height), 0, 0, 1, 1, 0xFFFFFFFFu);
                    }
                }
                break;
            }
            case Cmd2DType::Text: {
                int32_t fid = cmd.font_id > 0 ? cmd.font_id : g.default_font;
                if (fid <= 0 || fid >= kMaxFonts || !g.fonts[fid].used) break;
                GfxFont &fn = g.fonts[fid];
                if (!fn.srv) break;

                int32_t tw = 0;
                for (char ch : cmd.text) {
                    uint8_t uc = (uint8_t)ch;
                    if (uc >= 32 && uc < 127) tw += fn.glyphs[uc].advance;
                }
                float px = floorf((float)cmd.x - (cmd.cx ? tw * 0.5f : 0.0f) + 0.5f);
                float py = floorf((float)cmd.y - (cmd.cy ? fn.height * 0.5f : 0.0f) + 0.5f);

                batch.begin(fn.srv, g.bs_alpha);
                for (char ch : cmd.text) {
                    uint8_t uc = (uint8_t)ch;
                    if (uc < 32 || uc >= 127) continue;
                    const FontGlyph &gl = fn.glyphs[uc];
                    if (gl.w > 0 && gl.h > 0) {
                        batch.push_quad(px, py, px + (float)gl.w, py + (float)gl.h,
                                        gl.u0, gl.v0, gl.u1, gl.v1, cmd.color);
                    }
                    px += (float)gl.advance;
                }
                break;
            }
        }
    }
    batch.flush();
    g.queue_2d.clear();
}

/* ========================================================================== */
/* 3D Scene Rendering (RenderWorld)                                           */
/* ========================================================================== */

struct DrawSortEntry {
    const GfxRenderItem  *item;
    const GfxSurfaceDesc *surf;
    int32_t bucket;   /* 0 = sky/order<0, 1 = opaque, 2 = alpha, 3 = order>0 */
    int32_t order;
    float   cam_dist;
};

static bool is_surface_translucent(const GfxRenderItem &it, const GfxSurfaceDesc &s) {
    float eff_alpha = it.alpha * s.alpha;
    if (eff_alpha < 0.995f) return true;
    int32_t blend = (it.blend > 0) ? it.blend : s.blend;
    if (blend == GFX_BLEND_MULTIPLY || blend == GFX_BLEND_ADD) return true;
    int32_t fx = it.fx | s.fx;
    if (fx & GFX_FX_VERTEX_ALPHA) return true;
    if (s.tex0 > 0 && s.tex0 < kMaxTextures && g.textures[s.tex0].used) {
        if (g.textures[s.tex0].flags & GFX_TEX_ALPHA) return true;
    }
    return false;
}

extern "C" void bb_gfx_render_world(float tween) {
    if (!g.initialized || g.is_replay) return;

    g.world_rendered = true;
    g.did_cls = false;

    if (!g.has_scene || !g.scene.get_cameras || !g.scene.get_render_items) {
        float cc[4] = { g.cls_r / 255.0f, g.cls_g / 255.0f, g.cls_b / 255.0f, 1.0f };
        g.ctx->ClearRenderTargetView(g.rtv, cc);
        g.ctx->ClearDepthStencilView(g.dsv, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.0f, 0);
        return;
    }

    float amb_r = 127.0f, amb_g = 127.0f, amb_b = 127.0f;
    if (g.scene.get_ambient) g.scene.get_ambient(g.scene.user, &amb_r, &amb_g, &amb_b);

    GfxLightDesc lights[kMaxLights] = {};
    int32_t light_count = 0;
    if (g.scene.get_lights) {
        light_count = g.scene.get_lights(g.scene.user, tween, lights, kMaxLights);
        if (light_count < 0) light_count = 0;
        if (light_count > kMaxLights) light_count = kMaxLights;
    }

    GfxCameraDesc cams[kMaxCameras] = {};
    int32_t cam_count = g.scene.get_cameras(g.scene.user, tween, cams, kMaxCameras);
    if (cam_count <= 0) return;
    if (cam_count > kMaxCameras) cam_count = kMaxCameras;

    std::sort(cams, cams + cam_count, [](const GfxCameraDesc &a, const GfxCameraDesc &b) {
        if (a.order != b.order) return a.order > b.order; /* Blitz3D: higher order drawn first, lower on top */
        return a.handle < b.handle;
    });

    const GfxRenderItem *items = nullptr;
    int32_t item_count = g.scene.get_render_items(g.scene.user, tween, &items);

    /* Bind common 3D pipeline state */
    g.ctx->OMSetRenderTargets(1, &g.rtv, g.dsv);
    g.ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    g.ctx->IASetInputLayout(g.il_3d);
    g.ctx->VSSetShader(g.vs_3d, nullptr, 0);
    g.ctx->PSSetShader(g.ps_3d, nullptr, 0);
    g.ctx->VSSetConstantBuffers(0, 1, &g.cb_frame);
    g.ctx->VSSetConstantBuffers(1, 1, &g.cb_object);
    g.ctx->PSSetConstantBuffers(0, 1, &g.cb_frame);
    g.ctx->PSSetConstantBuffers(1, 1, &g.cb_object);

    std::vector<DrawSortEntry> draw_list;
    draw_list.reserve((size_t)std::max(item_count, 0) * 2u);

    for (int32_t ci = 0; ci < cam_count; ++ci) {
        const GfxCameraDesc &cam = cams[ci];
        int32_t vpx = cam.vp_x;
        int32_t vpy = cam.vp_y;
        int32_t vpw = cam.vp_w > 0 ? cam.vp_w : g.width;
        int32_t vph = cam.vp_h > 0 ? cam.vp_h : g.height;

        D3D11_VIEWPORT vp = {};
        vp.TopLeftX = (float)vpx;
        vp.TopLeftY = (float)vpy;
        vp.Width    = (float)vpw;
        vp.Height   = (float)vph;
        vp.MinDepth = 0.0f;
        vp.MaxDepth = 1.0f;
        g.ctx->RSSetViewports(1, &vp);

        /* Respect camera viewport clear region */
        if (cam.cls_color) {
            float cc[4] = { cam.cls_r / 255.0f, cam.cls_g / 255.0f, cam.cls_b / 255.0f, 1.0f };
            if (vpx == 0 && vpy == 0 && vpw == g.width && vph == g.height) {
                g.ctx->ClearRenderTargetView(g.rtv, cc);
            } else {
                /* Sub-viewport clear (split screen) via a quick fullscreen quad */
                g.ctx->RSSetState(g.rs_cull_none);
                g.ctx->OMSetDepthStencilState(g.ds_off, 0);
                g.ctx->IASetInputLayout(g.il_2d);
                UINT st2 = (UINT)sizeof(Vertex2D), off2 = 0;
                g.ctx->IASetVertexBuffers(0, 1, &g.vb_2d, &st2, &off2);
                g.ctx->VSSetShader(g.vs_2d, nullptr, 0);
                g.ctx->PSSetShader(g.ps_2d, nullptr, 0);
                g.ctx->VSSetConstantBuffers(0, 1, &g.cb_2d);
                g.ctx->PSSetConstantBuffers(0, 1, &g.cb_2d);
                uint32_t cpack = pack_rgba(
                    (uint8_t)clampf(cam.cls_r, 0, 255),
                    (uint8_t)clampf(cam.cls_g, 0, 255),
                    (uint8_t)clampf(cam.cls_b, 0, 255), 255);
                Batch2D cb;
                cb.begin(nullptr, g.bs_opaque);
                cb.push_quad((float)vpx, (float)vpy, (float)(vpx + vpw), (float)(vpy + vph), 0, 0, 1, 1, cpack);
                cb.flush();
                /* Restore 3D pipeline state */
                g.ctx->IASetInputLayout(g.il_3d);
                g.ctx->VSSetShader(g.vs_3d, nullptr, 0);
                g.ctx->PSSetShader(g.ps_3d, nullptr, 0);
                g.ctx->VSSetConstantBuffers(0, 1, &g.cb_frame);
                g.ctx->PSSetConstantBuffers(0, 1, &g.cb_frame);
            }
        }
        if (cam.cls_zbuffer) {
            g.ctx->ClearDepthStencilView(g.dsv, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.0f, 0);
        }

        if (!items || item_count <= 0) continue;

        GfxMat4 view = gfx_mat4_inverse_affine(&cam.world);
        GfxMat4 proj = gfx_mat4_projection_blitz(cam.zoom, (float)vpw, (float)vph, cam.near_z, cam.far_z);
        GfxMat4 vp_mat = gfx_mat4_mul(&view, &proj);

        D3D11_MAPPED_SUBRESOURCE mf = {};
        if (SUCCEEDED(g.ctx->Map(g.cb_frame, 0, D3D11_MAP_WRITE_DISCARD, 0, &mf))) {
            CbPerFrame cb = {};
            cb.view = view;
            cb.proj = proj;
            cb.view_proj = vp_mat;
            cb.cam_pos[0] = cam.world.m[3][0];
            cb.cam_pos[1] = cam.world.m[3][1];
            cb.cam_pos[2] = cam.world.m[3][2];
            cb.cam_pos[3] = 1.0f;
            cb.ambient[0] = amb_r / 255.0f;
            cb.ambient[1] = amb_g / 255.0f;
            cb.ambient[2] = amb_b / 255.0f;
            cb.ambient[3] = 1.0f;
            cb.fog_color[0] = cam.fog_r / 255.0f;
            cb.fog_color[1] = cam.fog_g / 255.0f;
            cb.fog_color[2] = cam.fog_b / 255.0f;
            cb.fog_color[3] = 1.0f;
            cb.fog_params[0] = cam.fog_near;
            cb.fog_params[1] = cam.fog_far;
            cb.fog_params[2] = cam.fog_mode ? 1.0f : 0.0f;
            cb.fog_params[3] = (float)light_count;
            for (int32_t li = 0; li < light_count; ++li) {
                const GfxLightDesc &ld = lights[li];
                cb.lights[li].pos_type[0] = ld.px;
                cb.lights[li].pos_type[1] = ld.py;
                cb.lights[li].pos_type[2] = ld.pz;
                cb.lights[li].pos_type[3] = (float)ld.type;
                cb.lights[li].dir_range[0] = ld.dx;
                cb.lights[li].dir_range[1] = ld.dy;
                cb.lights[li].dir_range[2] = ld.dz;
                cb.lights[li].dir_range[3] = ld.range;
                cb.lights[li].color[0] = ld.r / 255.0f;
                cb.lights[li].color[1] = ld.g / 255.0f;
                cb.lights[li].color[2] = ld.b / 255.0f;
                cb.lights[li].color[3] = ld.enabled ? 1.0f : 0.0f;
            }
            memcpy(mf.pData, &cb, sizeof(cb));
            g.ctx->Unmap(g.cb_frame, 0);
        }

        /* Collect & sort surfaces by EntityOrder + translucency */
        draw_list.clear();
        float cam_x = cam.world.m[3][0], cam_y = cam.world.m[3][1], cam_z = cam.world.m[3][2];
        for (int32_t ii = 0; ii < item_count; ++ii) {
            const GfxRenderItem &it = items[ii];
            if (!it.surfaces || it.surface_count <= 0) continue;
            float dx = it.world.m[3][0] - cam_x;
            float dy = it.world.m[3][1] - cam_y;
            float dz = it.world.m[3][2] - cam_z;
            float dist2 = dx * dx + dy * dy + dz * dz;
            for (int32_t si = 0; si < it.surface_count; ++si) {
                const GfxSurfaceDesc &sf = it.surfaces[si];
                int32_t bucket = 1;
                if (it.order > 0) bucket = 0;      /* Blitz3D: positive order drawn FIRST (skybox) */
                else if (it.order < 0) bucket = 3; /* Blitz3D: negative order drawn LAST (UI/fade) */
                else if (is_surface_translucent(it, sf)) bucket = 2;
                draw_list.push_back({ &it, &sf, bucket, it.order, dist2 });
            }
        }

        std::sort(draw_list.begin(), draw_list.end(), [](const DrawSortEntry &a, const DrawSortEntry &b) {
            if (a.bucket != b.bucket) return a.bucket < b.bucket;
            if (a.bucket == 0 || a.bucket == 3) return a.order > b.order; /* descending order */
            if (a.bucket == 2) return a.cam_dist > b.cam_dist; /* back-to-front */
            return a.cam_dist < b.cam_dist; /* front-to-back opaque */
        });

        for (const auto &entry : draw_list) {
            const GfxRenderItem &it = *entry.item;
            const GfxSurfaceDesc &sf = *entry.surf;
            MeshCacheEntry *mc = get_or_upload_surface(sf);
            if (!mc || !mc->vb || !mc->ib) continue;

            int32_t fx = it.fx | sf.fx;
            int32_t blend = (it.blend > 0) ? it.blend : sf.blend;
            bool translucent = is_surface_translucent(it, sf);

            /* Resolve textures */
            ID3D11ShaderResourceView *srv0 = g.white_srv;
            ID3D11ShaderResourceView *srv1 = g.white_srv;
            ID3D11SamplerState *samp0 = g.samp_ww_lin;
            ID3D11SamplerState *samp1 = g.samp_ww_lin;
            uint32_t t0_on = 0, t1_on = 0;
            float alpha_thresh = 0.0f;
            float t0_r0[4] = { 1, 0, 0, 0 }, t0_r1[4] = { 0, 1, 0, 0 };
            float t1_r0[4] = { 1, 0, 0, 0 }, t1_r1[4] = { 0, 1, 0, 0 };
            float t0_uv_set = 0.0f, t1_uv_set = 1.0f;
            int32_t t0_blend = sf.tex0_blend;
            int32_t t1_blend = sf.tex1_blend;

            if (sf.tex0 > 0 && sf.tex0 < kMaxTextures && g.textures[sf.tex0].used) {
                GfxTexture &tx = g.textures[sf.tex0];
                tx.last_render_frame = g.frame_counter;
                if (!tx.frames.empty()) {
                    int32_t fi = clampi(sf.tex0_frame, 0, (int32_t)tx.frames.size() - 1);
                    sync_tex_frame(tx.frames[fi], (tx.flags & GFX_TEX_MIPMAP) != 0);
                    if (tx.frames[fi].srv) {
                        srv0 = tx.frames[fi].srv;
                        samp0 = pick_sampler(tx.flags);
                        t0_on = 1;
                        if (tx.flags & GFX_TEX_MASKED) alpha_thresh = 0.5f;
                        t0_uv_set = (float)tx.coords;
                        build_tex_transform_rows(tx, t0_r0, t0_r1);
                        if (t0_blend == 0) t0_blend = tx.blend;
                    }
                }
            }

            if (sf.tex1 > 0 && sf.tex1 < kMaxTextures && g.textures[sf.tex1].used) {
                GfxTexture &tx = g.textures[sf.tex1];
                tx.last_render_frame = g.frame_counter;
                if (!tx.frames.empty()) {
                    int32_t fi = clampi(sf.tex1_frame, 0, (int32_t)tx.frames.size() - 1);
                    sync_tex_frame(tx.frames[fi], (tx.flags & GFX_TEX_MIPMAP) != 0);
                    if (tx.frames[fi].srv) {
                        srv1 = tx.frames[fi].srv;
                        samp1 = pick_sampler(tx.flags);
                        t1_on = 1;
                        t1_uv_set = (float)tx.coords;
                        build_tex_transform_rows(tx, t1_r0, t1_r1);
                        if (t1_blend == 0) t1_blend = tx.blend;
                    }
                }
            }

            D3D11_MAPPED_SUBRESOURCE mo = {};
            if (SUCCEEDED(g.ctx->Map(g.cb_object, 0, D3D11_MAP_WRITE_DISCARD, 0, &mo))) {
                CbPerObject cb = {};
                cb.world = it.world;
                cb.normal_mat = normal_matrix_from_world(&it.world);
                cb.entity_color[0] = it.color_r * sf.color_r;
                cb.entity_color[1] = it.color_g * sf.color_g;
                cb.entity_color[2] = it.color_b * sf.color_b;
                cb.entity_color[3] = it.alpha * sf.alpha;
                cb.flags[0] = (uint32_t)fx;
                cb.flags[1] = t0_on;
                cb.flags[2] = t1_on;
                cb.flags[3] = (uint32_t)t1_blend;
                cb.alpha_params[0] = alpha_thresh;
                cb.alpha_params[1] = (float)t0_blend;
                cb.alpha_params[2] = t0_uv_set;
                cb.alpha_params[3] = t1_uv_set;
                memcpy(cb.tex0_row0, t0_r0, sizeof(t0_r0));
                memcpy(cb.tex0_row1, t0_r1, sizeof(t0_r1));
                memcpy(cb.tex1_row0, t1_r0, sizeof(t1_r0));
                memcpy(cb.tex1_row1, t1_r1, sizeof(t1_r1));
                memcpy(mo.pData, &cb, sizeof(cb));
                g.ctx->Unmap(g.cb_object, 0);
            }

            bool no_depth_clip = (entry.bucket == 3); /* UI/overlay quads may sit exactly at near_z (e.g. z=1.0) */
            if (no_depth_clip) {
                g.ctx->RSSetState((fx & GFX_FX_DISABLE_CULL) ? g.rs_cull_none_noclip : g.rs_cull_back_noclip);
            } else {
                g.ctx->RSSetState((fx & GFX_FX_DISABLE_CULL) ? g.rs_cull_none : g.rs_cull_back);
            }

            if (entry.bucket == 0 || entry.bucket == 3) {
                g.ctx->OMSetDepthStencilState(g.ds_off, 0);
            } else if (entry.bucket == 2) {
                g.ctx->OMSetDepthStencilState(g.ds_ro, 0);
            } else {
                g.ctx->OMSetDepthStencilState(g.ds_rw, 0);
            }

            float bf[4] = { 0, 0, 0, 0 };
            ID3D11BlendState *bs = g.bs_opaque;
            if (blend == GFX_BLEND_MULTIPLY) bs = g.bs_multiply;
            else if (blend == GFX_BLEND_ADD) bs = g.bs_add;
            else if (translucent) bs = g.bs_alpha;
            g.ctx->OMSetBlendState(bs, bf, 0xFFFFFFFFu);

            ID3D11ShaderResourceView *srvs[2] = { srv0, srv1 };
            ID3D11SamplerState *samps[2] = { samp0, samp1 };
            g.ctx->PSSetShaderResources(0, 2, srvs);
            g.ctx->PSSetSamplers(0, 2, samps);

            UINT stride = (UINT)sizeof(GfxVertex), voff = 0;
            g.ctx->IASetVertexBuffers(0, 1, &mc->vb, &stride, &voff);
            g.ctx->IASetIndexBuffer(mc->ib, DXGI_FORMAT_R32_UINT, 0);
            g.ctx->DrawIndexed(mc->index_count, 0, 0);
            g.draw_calls++;
        }
    }

    if (g.scene.end_scene) g.scene.end_scene(g.scene.user);
}

/* ========================================================================== */
/* Texture Pool & Pixel Buffers                                               */
/* ========================================================================== */

extern "C" void bb_gfx_clear_texture_filters(void) {
    g.tex_filters.clear();
}

extern "C" void gfx_texture_filter(const char *match_text, int32_t flags) {
    g.tex_filters.push_back({ to_lower_str(match_text), flags });
}

extern "C" int32_t bb_gfx_create_texture(int32_t width, int32_t height, int32_t flags, int32_t frames) {
    if (!g.initialized || width <= 0 || height <= 0) return 0;
    if (frames <= 0) frames = 1;
    int32_t id = alloc_texture_slot();
    if (!id) return 0;

    GfxTexture &t = g.textures[id];
    t.used = true;
    t.width = width;
    t.height = height;
    t.flags = flags;
    t.blend = 2;
    t.frames.resize((size_t)frames);

    for (auto &fr : t.frames) {
        fr.width = width;
        fr.height = height;
        fr.cpu_rgba.assign((size_t)width * (size_t)height * 4u, 255);
        fr.dirty = true;
        sync_tex_frame(fr, (flags & GFX_TEX_MIPMAP) != 0);
    }
    return id;
}

extern "C" int32_t gfx_create_texture_from_rgba(int32_t width, int32_t height, const uint8_t *rgba, int32_t flags) {
    if (!g.initialized || width <= 0 || height <= 0 || !rgba) return 0;
    int32_t id = alloc_texture_slot();
    if (!id) return 0;

    GfxTexture &t = g.textures[id];
    t.used = true;
    t.width = width;
    t.height = height;
    t.flags = flags;
    t.blend = 2;
    t.frames.resize(1);

    TexFrame &fr = t.frames[0];
    fr.width = width;
    fr.height = height;
    fr.cpu_rgba.assign(rgba, rgba + (size_t)width * (size_t)height * 4u);
    if ((flags & GFX_TEX_MASKED) && !has_non_opaque_alpha(fr.cpu_rgba.data(), width, height)) {
        apply_color_key(fr.cpu_rgba.data(), width, height, 0, 0, 0);
    }
    fr.dirty = true;
    sync_tex_frame(fr, (flags & GFX_TEX_MIPMAP) != 0);
    return id;
}

extern "C" bool gfx_texture_update_rgba(int32_t texture, int32_t frame, const uint8_t *rgba) {
    if (!g.initialized || texture <= 0 || texture >= kMaxTextures || !g.textures[texture].used || !rgba) return false;
    GfxTexture &t = g.textures[texture];
    if (frame < 0 || frame >= (int32_t)t.frames.size()) return false;
    TexFrame &fr = t.frames[frame];
    memcpy(fr.cpu_rgba.data(), rgba, (size_t)fr.width * (size_t)fr.height * 4u);
    fr.dirty = true;
    sync_tex_frame(fr, (t.flags & GFX_TEX_MIPMAP) != 0);
    return true;
}

extern "C" int32_t bb_gfx_load_texture(const char *file, int32_t flags) {
    if (!g.initialized) return 0;
    flags = apply_texture_filters(file, flags);
    TRImage img = {};
    if (!load_image_rgba_helper(file, &img) || !img.rgba) return 0;
    int32_t id = gfx_create_texture_from_rgba((int32_t)img.width, (int32_t)img.height, img.rgba, flags);
    tex_free(&img);
    return id;
}

extern "C" int32_t bb_gfx_load_anim_texture(const char *file, int32_t flags, int32_t w, int32_t h, int32_t first, int32_t count) {
    if (!g.initialized || w <= 0 || h <= 0 || count <= 0) return 0;
    flags = apply_texture_filters(file, flags);
    TRImage src = {};
    if (!load_image_rgba_helper(file, &src) || !src.rgba) return 0;

    int32_t id = alloc_texture_slot();
    if (!id) { tex_free(&src); return 0; }

    GfxTexture &t = g.textures[id];
    t.used = true;
    t.width = w;
    t.height = h;
    t.flags = flags;
    t.blend = 2;
    t.frames.resize((size_t)count);

    int32_t cols = std::max(1, (int32_t)src.width / w);
    int32_t rows = std::max(1, (int32_t)src.height / h);

    for (int32_t i = 0; i < count; ++i) {
        int32_t idx = first + i;
        int32_t cx = (idx % cols) * w;
        int32_t cy = ((idx / cols) % rows) * h;
        TexFrame &fr = t.frames[i];
        fr.width = w;
        fr.height = h;
        fr.cpu_rgba.assign((size_t)w * (size_t)h * 4u, 0);
        for (int32_t yy = 0; yy < h; ++yy) {
            if (cy + yy >= (int32_t)src.height) break;
            for (int32_t xx = 0; xx < w; ++xx) {
                if (cx + xx >= (int32_t)src.width) break;
                const uint8_t *sp = src.rgba + ((size_t)(cy + yy) * src.width + (size_t)(cx + xx)) * 4u;
                uint8_t *dp = fr.cpu_rgba.data() + ((size_t)yy * w + (size_t)xx) * 4u;
                memcpy(dp, sp, 4);
            }
        }
        if ((flags & GFX_TEX_MASKED) && !has_non_opaque_alpha(fr.cpu_rgba.data(), w, h)) {
            apply_color_key(fr.cpu_rgba.data(), w, h, 0, 0, 0);
        }
        fr.dirty = true;
        sync_tex_frame(fr, (flags & GFX_TEX_MIPMAP) != 0);
    }

    tex_free(&src);
    return id;
}

extern "C" void bb_gfx_free_texture(int32_t texture) {
    /* Blitz3D refcounts textures across brushes/surfaces/entities; calling
     * FreeTexture only drops the user's handle while existing surfaces keep
     * rendering from it (e.g. AlphaGUI calls FreeTexture right after painting
     * Font.png onto hidden glyph sprites). Actual release happens on shutdown
     * or emergency pool eviction. */
    if (texture > 0 && texture < kMaxTextures && g.textures[texture].used) {
        g.textures[texture].user_freed = true;
    }
}

extern "C" void gfx_texture_blend(int32_t texture, int32_t blend) {
    if (texture > 0 && texture < kMaxTextures && g.textures[texture].used) {
        g.textures[texture].blend = blend;
    }
}

extern "C" void gfx_texture_coords(int32_t texture, int32_t coords) {
    if (texture > 0 && texture < kMaxTextures && g.textures[texture].used) {
        g.textures[texture].coords = coords ? 1 : 0;
    }
}

extern "C" int32_t gfx_texture_width(int32_t texture) {
    return (texture > 0 && texture < kMaxTextures && g.textures[texture].used) ? g.textures[texture].width : 0;
}

extern "C" int32_t gfx_texture_height(int32_t texture) {
    return (texture > 0 && texture < kMaxTextures && g.textures[texture].used) ? g.textures[texture].height : 0;
}

extern "C" void bb_gfx_position_texture(int32_t texture, float u_off, float v_off) {
    if (texture > 0 && texture < kMaxTextures && g.textures[texture].used) {
        g.textures[texture].u_off = u_off;
        g.textures[texture].v_off = v_off;
    }
}

extern "C" void bb_gfx_rotate_texture(int32_t texture, float angle) {
    if (texture > 0 && texture < kMaxTextures && g.textures[texture].used) {
        g.textures[texture].angle = angle;
    }
}

extern "C" void bb_gfx_scale_texture(int32_t texture, float u_scale, float v_scale) {
    if (texture > 0 && texture < kMaxTextures && g.textures[texture].used) {
        g.textures[texture].u_scale = u_scale;
        g.textures[texture].v_scale = v_scale;
    }
}

extern "C" int32_t bb_gfx_texture_buffer(int32_t texture, int32_t frame) {
    if (texture <= 0 || texture >= kMaxTextures || !g.textures[texture].used) return 0;
    return make_tex_buf(texture, frame);
}

static uint8_t *resolve_cpu_buffer(int32_t buffer, int32_t *out_w, int32_t *out_h, bool mark_dirty) {
    if (buffer == 0) buffer = g.active_buffer;
    if (is_tex_buf(buffer)) {
        int32_t id = buf_id(buffer), fr = buf_frame(buffer);
        if (id > 0 && id < kMaxTextures && g.textures[id].used && fr >= 0 && fr < (int32_t)g.textures[id].frames.size()) {
            TexFrame &f = g.textures[id].frames[fr];
            if (mark_dirty) f.dirty = true;
            *out_w = f.width;
            *out_h = f.height;
            return f.cpu_rgba.data();
        }
    } else if (is_img_buf(buffer)) {
        int32_t id = buf_id(buffer), fr = buf_frame(buffer);
        if (id > 0 && id < kMaxImages && g.images[id].used && fr >= 0 && fr < (int32_t)g.images[id].frames.size()) {
            ImgFrame &f = g.images[id].frames[fr];
            if (mark_dirty) f.dirty = true;
            *out_w = f.width;
            *out_h = f.height;
            return f.cpu_rgba.data();
        }
    }
    return nullptr;
}

extern "C" void gfx_lock_buffer(int32_t buffer) {
    if (buffer == 0) buffer = g.active_buffer;
    if (is_tex_buf(buffer)) {
        int32_t id = buf_id(buffer), fr = buf_frame(buffer);
        if (id > 0 && id < kMaxTextures && g.textures[id].used && fr >= 0 && fr < (int32_t)g.textures[id].frames.size()) {
            g.textures[id].frames[fr].locked = true;
        }
    } else if (is_img_buf(buffer)) {
        int32_t id = buf_id(buffer), fr = buf_frame(buffer);
        if (id > 0 && id < kMaxImages && g.images[id].used && fr >= 0 && fr < (int32_t)g.images[id].frames.size()) {
            g.images[id].frames[fr].locked = true;
        }
    }
}

extern "C" void gfx_unlock_buffer(int32_t buffer) {
    if (buffer == 0) buffer = g.active_buffer;
    if (is_tex_buf(buffer)) {
        int32_t id = buf_id(buffer), fr = buf_frame(buffer);
        if (id > 0 && id < kMaxTextures && g.textures[id].used && fr >= 0 && fr < (int32_t)g.textures[id].frames.size()) {
            TexFrame &f = g.textures[id].frames[fr];
            f.locked = false;
            if (f.dirty) sync_tex_frame(f, (g.textures[id].flags & GFX_TEX_MIPMAP) != 0);
        }
    } else if (is_img_buf(buffer)) {
        int32_t id = buf_id(buffer), fr = buf_frame(buffer);
        if (id > 0 && id < kMaxImages && g.images[id].used && fr >= 0 && fr < (int32_t)g.images[id].frames.size()) {
            ImgFrame &f = g.images[id].frames[fr];
            f.locked = false;
            if (f.dirty) sync_img_frame(f);
        }
    }
}

extern "C" uint32_t gfx_read_pixel(int32_t x, int32_t y, int32_t buffer) {
    int32_t w = 0, h = 0;
    uint8_t *p = resolve_cpu_buffer(buffer, &w, &h, false);
    if (!p || x < 0 || y < 0 || x >= w || y >= h) return 0;
    const uint8_t *px = p + ((size_t)y * (size_t)w + (size_t)x) * 4u;
    /* Blitz3D ARGB8888 */
    return ((uint32_t)px[3] << 24) | ((uint32_t)px[0] << 16) | ((uint32_t)px[1] << 8) | (uint32_t)px[2];
}

extern "C" uint32_t gfx_read_pixel_fast(int32_t x, int32_t y, int32_t buffer) {
    return gfx_read_pixel(x, y, buffer);
}

extern "C" void gfx_write_pixel(int32_t x, int32_t y, uint32_t argb, int32_t buffer) {
    int32_t w = 0, h = 0;
    uint8_t *p = resolve_cpu_buffer(buffer, &w, &h, true);
    if (!p || x < 0 || y < 0 || x >= w || y >= h) return;
    uint8_t *px = p + ((size_t)y * (size_t)w + (size_t)x) * 4u;
    px[0] = (uint8_t)((argb >> 16) & 0xFFu); /* R */
    px[1] = (uint8_t)((argb >>  8) & 0xFFu); /* G */
    px[2] = (uint8_t)((argb >>  0) & 0xFFu); /* B */
    px[3] = (uint8_t)((argb >> 24) & 0xFFu); /* A */
}

extern "C" void gfx_write_pixel_fast(int32_t x, int32_t y, uint32_t argb, int32_t buffer) {
    gfx_write_pixel(x, y, argb, buffer);
}

/* ========================================================================== */
/* 2D Image Pool                                                              */
/* ========================================================================== */

extern "C" int32_t gfx_create_image(int32_t width, int32_t height, int32_t frames) {
    if (!g.initialized || width <= 0 || height <= 0) return 0;
    if (frames <= 0) frames = 1;
    int32_t id = alloc_image_slot();
    if (!id) return 0;

    GfxImage &im = g.images[id];
    im.used = true;
    im.width = width;
    im.height = height;
    if (g.auto_mid_handle) {
        im.hx = width / 2;
        im.hy = height / 2;
    }
    im.frames.resize((size_t)frames);
    for (auto &fr : im.frames) {
        fr.width = width;
        fr.height = height;
        fr.cpu_rgba.assign((size_t)width * (size_t)height * 4u, 0);
        fr.dirty = true;
    }
    return id;
}

extern "C" int32_t bb_gfx_load_image(const char *file) {
    if (!g.initialized) return 0;
    TRImage src = {};
    if (!load_image_rgba_helper(file, &src) || !src.rgba) return 0;
    int32_t id = alloc_image_slot();
    if (!id) { tex_free(&src); return 0; }

    GfxImage &im = g.images[id];
    im.used = true;
    im.width = (int32_t)src.width;
    im.height = (int32_t)src.height;
    if (g.auto_mid_handle) {
        im.hx = im.width / 2;
        im.hy = im.height / 2;
    }
    im.frames.resize(1);
    ImgFrame &fr = im.frames[0];
    fr.width = im.width;
    fr.height = im.height;
    fr.cpu_rgba.assign(src.rgba, src.rgba + (size_t)src.width * (size_t)src.height * 4u);
    fr.dirty = true;
    sync_img_frame(fr);
    tex_free(&src);
    return id;
}

extern "C" int32_t gfx_copy_image(int32_t image) {
    if (image <= 0 || image >= kMaxImages || !g.images[image].used) return 0;
    int32_t dst_id = alloc_image_slot();
    if (!dst_id) return 0;
    const GfxImage &src = g.images[image];
    GfxImage &dst = g.images[dst_id];
    dst.used = true;
    dst.width = src.width;
    dst.height = src.height;
    dst.hx = src.hx;
    dst.hy = src.hy;
    dst.has_mask = src.has_mask;
    dst.mask_r = src.mask_r;
    dst.mask_g = src.mask_g;
    dst.mask_b = src.mask_b;
    dst.frames.resize(src.frames.size());
    for (size_t i = 0; i < src.frames.size(); ++i) {
        dst.frames[i].width = src.frames[i].width;
        dst.frames[i].height = src.frames[i].height;
        dst.frames[i].cpu_rgba = src.frames[i].cpu_rgba;
        dst.frames[i].dirty = true;
    }
    return dst_id;
}

extern "C" void gfx_grab_image(int32_t image, int32_t x, int32_t y, int32_t frame) {
    if (image <= 0 || image >= kMaxImages || !g.images[image].used) return;
    bb_gfx_copy_rect(x, y, g.images[image].width, g.images[image].height, 0, 0,
                     g.active_buffer, make_img_buf(image, frame));
}

extern "C" void bb_gfx_free_image(int32_t image) {
    if (image > 0 && image < kMaxImages && g.images[image].used) {
        release_image(g.images[image]);
    }
}

extern "C" void gfx_resize_image(int32_t image, float width, float height) {
    if (image <= 0 || image >= kMaxImages || !g.images[image].used) return;
    int32_t nw = std::max(1, (int32_t)lroundf(width));
    int32_t nh = std::max(1, (int32_t)lroundf(height));
    GfxImage &im = g.images[image];
    for (auto &fr : im.frames) {
        std::vector<uint8_t> dst((size_t)nw * (size_t)nh * 4u, 0);
        for (int32_t dy = 0; dy < nh; ++dy) {
            int32_t sy = clampi((int32_t)((int64_t)dy * fr.height / nh), 0, fr.height - 1);
            for (int32_t dx = 0; dx < nw; ++dx) {
                int32_t sx = clampi((int32_t)((int64_t)dx * fr.width / nw), 0, fr.width - 1);
                memcpy(dst.data() + ((size_t)dy * nw + (size_t)dx) * 4u,
                       fr.cpu_rgba.data() + ((size_t)sy * fr.width + (size_t)sx) * 4u, 4);
            }
        }
        fr.cpu_rgba.swap(dst);
        fr.width = nw;
        fr.height = nh;
        safe_release(fr.srv);
        safe_release(fr.tex);
        fr.dirty = true;
    }
    im.width = nw;
    im.height = nh;
}

extern "C" void gfx_rotate_image(int32_t image, float angle_deg) {
    if (image <= 0 || image >= kMaxImages || !g.images[image].used) return;
    GfxImage &im = g.images[image];
    float rad = -angle_deg * kDegToRad;
    float cs = cosf(rad), sn = sinf(rad);
    for (auto &fr : im.frames) {
        int32_t w = fr.width, h = fr.height;
        float cx = w * 0.5f, cy = h * 0.5f;
        std::vector<uint8_t> dst((size_t)w * (size_t)h * 4u, 0);
        for (int32_t dy = 0; dy < h; ++dy) {
            for (int32_t dx = 0; dx < w; ++dx) {
                float ox = dx - cx, oy = dy - cy;
                int32_t sx = (int32_t)lroundf(ox * cs - oy * sn + cx);
                int32_t sy = (int32_t)lroundf(ox * sn + oy * cs + cy);
                if (sx >= 0 && sx < w && sy >= 0 && sy < h) {
                    memcpy(dst.data() + ((size_t)dy * w + (size_t)dx) * 4u,
                           fr.cpu_rgba.data() + ((size_t)sy * w + (size_t)sx) * 4u, 4);
                }
            }
        }
        fr.cpu_rgba.swap(dst);
        fr.dirty = true;
    }
}

extern "C" void gfx_mask_image(int32_t image, int32_t r, int32_t g_, int32_t b) {
    if (image <= 0 || image >= kMaxImages || !g.images[image].used) return;
    GfxImage &im = g.images[image];
    im.has_mask = true;
    im.mask_r = (uint8_t)clampi(r, 0, 255);
    im.mask_g = (uint8_t)clampi(g_, 0, 255);
    im.mask_b = (uint8_t)clampi(b, 0, 255);
    for (auto &fr : im.frames) {
        apply_color_key(fr.cpu_rgba.data(), fr.width, fr.height, im.mask_r, im.mask_g, im.mask_b);
        fr.dirty = true;
    }
}

extern "C" void gfx_handle_image(int32_t image, int32_t hx, int32_t hy) {
    if (image > 0 && image < kMaxImages && g.images[image].used) {
        g.images[image].hx = hx;
        g.images[image].hy = hy;
    }
}

extern "C" void bb_gfx_mid_handle(int32_t image) {
    if (image > 0 && image < kMaxImages && g.images[image].used) {
        g.images[image].hx = g.images[image].width / 2;
        g.images[image].hy = g.images[image].height / 2;
    }
}

extern "C" void gfx_auto_mid_handle(int32_t enable) {
    g.auto_mid_handle = (enable != 0);
}

extern "C" int32_t gfx_image_buffer(int32_t image, int32_t frame) {
    if (image <= 0 || image >= kMaxImages || !g.images[image].used) return 0;
    return make_img_buf(image, frame);
}

extern "C" int32_t bb_gfx_image_width(int32_t image) {
    return (image > 0 && image < kMaxImages && g.images[image].used) ? g.images[image].width : 0;
}

extern "C" int32_t bb_gfx_image_height(int32_t image) {
    return (image > 0 && image < kMaxImages && g.images[image].used) ? g.images[image].height : 0;
}

/* ========================================================================== */
/* GDI Bitmap Font Atlas                                                      */
/* ========================================================================== */

extern "C" int32_t gfx_load_font(const char *name, int32_t height, int32_t bold, int32_t italic, int32_t underline) {
    if (!g.initialized) return 0;
    int32_t id = alloc_font_slot();
    if (!id) return 0;

    int32_t fh = height > 0 ? height : 14;
    HDC hdc = CreateCompatibleDC(nullptr);
    if (!hdc) return 0;

    HFONT hf = CreateFontA(
        -fh, 0, 0, 0, bold ? FW_BOLD : FW_NORMAL,
        italic ? TRUE : FALSE, underline ? TRUE : FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
        (name && name[0]) ? name : "Arial");
    if (!hf) {
        DeleteDC(hdc);
        return 0;
    }

    HGDIOBJ old_font = SelectObject(hdc, hf);
    TEXTMETRICA tm = {};
    GetTextMetricsA(hdc, &tm);
    int32_t cell_h = std::max<int32_t>(tm.tmHeight + 4, fh + 4);
    int32_t cell_w = std::max<int32_t>(tm.tmMaxCharWidth + 4, fh + 4);

    const int32_t cols = 16;
    const int32_t rows = 6; /* ASCII 32..127 */
    int32_t atlas_w = cols * cell_w;
    int32_t atlas_h = rows * cell_h;

    BITMAPINFO bmi = {};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = atlas_w;
    bmi.bmiHeader.biHeight = -atlas_h; /* top-down */
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void *bits = nullptr;
    HBITMAP bmp = CreateDIBSection(hdc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!bmp || !bits) {
        SelectObject(hdc, old_font);
        DeleteObject(hf);
        DeleteDC(hdc);
        return 0;
    }

    HGDIOBJ old_bmp = SelectObject(hdc, bmp);
    memset(bits, 0, (size_t)atlas_w * (size_t)atlas_h * 4u);
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, RGB(255, 255, 255));

    GfxFont &fn = g.fonts[id];
    fn = GfxFont{};
    fn.used = true;
    fn.height = tm.tmHeight > 0 ? tm.tmHeight : fh;
    fn.atlas_w = atlas_w;
    fn.atlas_h = atlas_h;

    for (int32_t c = 32; c < 127; ++c) {
        int32_t idx = c - 32;
        int32_t gx = (idx % cols) * cell_w;
        int32_t gy = (idx / cols) * cell_h;
        char s[2] = { (char)c, 0 };
        SIZE sz = {};
        GetTextExtentPoint32A(hdc, s, 1, &sz);
        TextOutA(hdc, gx + 1, gy + 1, s, 1);

        int32_t gw = std::min<int32_t>(cell_w, std::max<int32_t>(sz.cx + 2, 1));
        int32_t gh = cell_h;
        FontGlyph &gl = fn.glyphs[c];
        gl.u0 = (float)gx / (float)atlas_w;
        gl.v0 = (float)gy / (float)atlas_h;
        gl.u1 = (float)(gx + gw) / (float)atlas_w;
        gl.v1 = (float)(gy + gh) / (float)atlas_h;
        gl.w = gw;
        gl.h = gh;
        gl.advance = std::max<int32_t>(sz.cx, 1);
        if (gl.advance > fn.max_w) fn.max_w = gl.advance;
    }

    GdiFlush();
    std::vector<uint8_t> rgba((size_t)atlas_w * (size_t)atlas_h * 4u);
    const uint8_t *src = (const uint8_t *)bits;
    for (size_t i = 0; i < (size_t)atlas_w * (size_t)atlas_h; ++i) {
        /* GDI writes intensity into RGB; convert to crisp white glyph with alpha */
        uint8_t lum = src[i * 4 + 2];
        rgba[i * 4 + 0] = 255;
        rgba[i * 4 + 1] = 255;
        rgba[i * 4 + 2] = 255;
        rgba[i * 4 + 3] = lum;
    }

    SelectObject(hdc, old_bmp);
    SelectObject(hdc, old_font);
    DeleteObject(bmp);
    DeleteObject(hf);
    DeleteDC(hdc);

    if (!upload_rgba_texture(atlas_w, atlas_h, rgba.data(), false, &fn.tex, &fn.srv)) {
        fn = GfxFont{};
        return 0;
    }
    return id;
}

extern "C" void gfx_free_font(int32_t font) {
    if (font > 0 && font < kMaxFonts && g.fonts[font].used) {
        release_font(g.fonts[font]);
        if (g.active_font == font) g.active_font = g.default_font;
    }
}

extern "C" void gfx_set_font(int32_t font) {
    if (font > 0 && font < kMaxFonts && g.fonts[font].used) {
        g.active_font = font;
    }
}

extern "C" int32_t gfx_font_width(void) {
    int32_t fid = g.active_font > 0 ? g.active_font : g.default_font;
    return (fid > 0 && fid < kMaxFonts && g.fonts[fid].used) ? g.fonts[fid].max_w : 8;
}

extern "C" int32_t gfx_font_height(void) {
    int32_t fid = g.active_font > 0 ? g.active_font : g.default_font;
    return (fid > 0 && fid < kMaxFonts && g.fonts[fid].used) ? g.fonts[fid].height : 14;
}

extern "C" int32_t gfx_string_width(const char *text) {
    if (!text) return 0;
    int32_t fid = g.active_font > 0 ? g.active_font : g.default_font;
    if (fid <= 0 || fid >= kMaxFonts || !g.fonts[fid].used) return (int32_t)strlen(text) * 8;
    const GfxFont &fn = g.fonts[fid];
    int32_t w = 0;
    while (*text) {
        uint8_t uc = (uint8_t)(*text++);
        if (uc >= 32 && uc < 127) w += fn.glyphs[uc].advance;
    }
    return w;
}

extern "C" int32_t gfx_string_height(const char *text) {
    (void)text;
    return gfx_font_height();
}

/* ========================================================================== */
/* 2D Queue Submission & Buffer Operations                                    */
/* ========================================================================== */

extern "C" void bb_gfx_cls_color(int32_t r, int32_t g_, int32_t b) {
    g.cls_r = (uint8_t)clampi(r, 0, 255);
    g.cls_g = (uint8_t)clampi(g_, 0, 255);
    g.cls_b = (uint8_t)clampi(b, 0, 255);
}

extern "C" void bb_gfx_color(int32_t r, int32_t g_, int32_t b) {
    g.cur_r = (uint8_t)clampi(r, 0, 255);
    g.cur_g = (uint8_t)clampi(g_, 0, 255);
    g.cur_b = (uint8_t)clampi(b, 0, 255);
}

static inline void cpu_put_pixel(uint8_t *buf, int32_t w, int32_t h, int32_t x, int32_t y, uint8_t r, uint8_t g_, uint8_t b, uint8_t a) {
    if (x < 0 || y < 0 || x >= w || y >= h) return;
    uint8_t *p = buf + ((size_t)y * (size_t)w + (size_t)x) * 4u;
    p[0] = r; p[1] = g_; p[2] = b; p[3] = a;
}

extern "C" void gfx_cls(void) {
    if (g.is_replay) return;
    if (g.active_buffer != kBufBackBuffer) {
        int32_t w = 0, h = 0;
        uint8_t *p = resolve_cpu_buffer(g.active_buffer, &w, &h, true);
        if (p) {
            size_t count = (size_t)w * (size_t)h;
            for (size_t i = 0; i < count; ++i) {
                p[i * 4 + 0] = g.cls_r;
                p[i * 4 + 1] = g.cls_g;
                p[i * 4 + 2] = g.cls_b;
                p[i * 4 + 3] = 255;
            }
        }
        return;
    }
    Cmd2D c = {};
    c.type = Cmd2DType::Cls;
    c.color = pack_rgba(g.cls_r, g.cls_g, g.cls_b, 255);
    g.queue_2d.clear();
    g.queue_2d.push_back(c);
    g.did_cls = true;
}

extern "C" void gfx_plot(int32_t x, int32_t y) {
    if (g.is_replay) return;
    if (g.active_buffer != kBufBackBuffer) {
        int32_t w = 0, h = 0;
        uint8_t *p = resolve_cpu_buffer(g.active_buffer, &w, &h, true);
        if (p) cpu_put_pixel(p, w, h, x, y, g.cur_r, g.cur_g, g.cur_b, 255);
        return;
    }
    Cmd2D c = {};
    c.type = Cmd2DType::Plot;
    c.color = pack_rgba(g.cur_r, g.cur_g, g.cur_b, 255);
    c.x = x; c.y = y;
    g.queue_2d.push_back(c);
}

extern "C" void gfx_line(int32_t x1, int32_t y1, int32_t x2, int32_t y2) {
    if (g.is_replay) return;
    if (g.active_buffer != kBufBackBuffer) {
        int32_t w = 0, h = 0;
        uint8_t *p = resolve_cpu_buffer(g.active_buffer, &w, &h, true);
        if (p) {
            int32_t dx = abs(x2 - x1), sx = x1 < x2 ? 1 : -1;
            int32_t dy = -abs(y2 - y1), sy = y1 < y2 ? 1 : -1;
            int32_t err = dx + dy;
            for (;;) {
                cpu_put_pixel(p, w, h, x1, y1, g.cur_r, g.cur_g, g.cur_b, 255);
                if (x1 == x2 && y1 == y2) break;
                int32_t e2 = 2 * err;
                if (e2 >= dy) { err += dy; x1 += sx; }
                if (e2 <= dx) { err += dx; y1 += sy; }
            }
        }
        return;
    }
    Cmd2D c = {};
    c.type = Cmd2DType::Line;
    c.color = pack_rgba(g.cur_r, g.cur_g, g.cur_b, 255);
    c.x = x1; c.y = y1; c.w = x2; c.h = y2;
    g.queue_2d.push_back(c);
}

extern "C" void bb_gfx_rect(int32_t x, int32_t y, int32_t w, int32_t h, int32_t solid) {
    if (g.is_replay) return;
    if (g.active_buffer != kBufBackBuffer) {
        int32_t bw = 0, bh = 0;
        uint8_t *p = resolve_cpu_buffer(g.active_buffer, &bw, &bh, true);
        if (p && w > 0 && h > 0) {
            for (int32_t yy = y; yy < y + h; ++yy) {
                for (int32_t xx = x; xx < x + w; ++xx) {
                    if (solid || yy == y || yy == y + h - 1 || xx == x || xx == x + w - 1) {
                        cpu_put_pixel(p, bw, bh, xx, yy, g.cur_r, g.cur_g, g.cur_b, 255);
                    }
                }
            }
        }
        return;
    }
    Cmd2D c = {};
    c.type = Cmd2DType::Rect;
    c.color = pack_rgba(g.cur_r, g.cur_g, g.cur_b, 255);
    c.x = x; c.y = y; c.w = w; c.h = h; c.solid = solid;
    g.queue_2d.push_back(c);
}

extern "C" void gfx_oval(int32_t x, int32_t y, int32_t w, int32_t h, int32_t solid) {
    if (g.is_replay) return;
    if (g.active_buffer != kBufBackBuffer) {
        int32_t bw = 0, bh = 0;
        uint8_t *p = resolve_cpu_buffer(g.active_buffer, &bw, &bh, true);
        if (p && w > 0 && h > 0) {
            float rx = w * 0.5f, ry = h * 0.5f;
            float cx = x + rx, cy = y + ry;
            for (int32_t yy = y; yy < y + h; ++yy) {
                for (int32_t xx = x; xx < x + w; ++xx) {
                    float nx = (xx + 0.5f - cx) / rx;
                    float ny = (yy + 0.5f - cy) / ry;
                    float d = nx * nx + ny * ny;
                    if (solid ? (d <= 1.0f) : (d <= 1.0f && d >= 0.78f)) {
                        cpu_put_pixel(p, bw, bh, xx, yy, g.cur_r, g.cur_g, g.cur_b, 255);
                    }
                }
            }
        }
        return;
    }
    Cmd2D c = {};
    c.type = Cmd2DType::Oval;
    c.color = pack_rgba(g.cur_r, g.cur_g, g.cur_b, 255);
    c.x = x; c.y = y; c.w = w; c.h = h; c.solid = solid;
    g.queue_2d.push_back(c);
}

extern "C" void bb_gfx_draw_image(int32_t image, int32_t x, int32_t y, int32_t frame) {
    if (g.is_replay) return;
    Cmd2D c = {};
    c.type = Cmd2DType::DrawImage;
    c.handle = image; c.x = x; c.y = y; c.frame = frame;
    g.queue_2d.push_back(c);
}

extern "C" void gfx_draw_block(int32_t image, int32_t x, int32_t y, int32_t frame) {
    if (g.is_replay) return;
    Cmd2D c = {};
    c.type = Cmd2DType::DrawBlock;
    c.handle = image; c.x = x; c.y = y; c.frame = frame;
    g.queue_2d.push_back(c);
}

extern "C" void gfx_draw_image_rect(int32_t image, int32_t x, int32_t y, int32_t rx, int32_t ry, int32_t rw, int32_t rh, int32_t frame) {
    if (g.is_replay) return;
    Cmd2D c = {};
    c.type = Cmd2DType::DrawImageRect;
    c.handle = image; c.x = x; c.y = y;
    c.rx = rx; c.ry = ry; c.rw = rw; c.rh = rh;
    c.frame = frame;
    g.queue_2d.push_back(c);
}

extern "C" void gfx_tile_image(int32_t image, int32_t x, int32_t y, int32_t frame) {
    if (g.is_replay) return;
    Cmd2D c = {};
    c.type = Cmd2DType::TileImage;
    c.handle = image; c.x = x; c.y = y; c.frame = frame;
    g.queue_2d.push_back(c);
}

extern "C" void gfx_text(int32_t x, int32_t y, const char *text, int32_t centre_x, int32_t centre_y) {
    if (g.is_replay || !text || !text[0]) return;
    Cmd2D c = {};
    c.type = Cmd2DType::Text;
    c.color = pack_rgba(g.cur_r, g.cur_g, g.cur_b, 255);
    c.x = x; c.y = y;
    c.cx = centre_x; c.cy = centre_y;
    c.font_id = g.active_font;
    c.text = text;
    g.queue_2d.push_back(c);
}

extern "C" void bb_gfx_copy_rect(int32_t sx, int32_t sy, int32_t w, int32_t h, int32_t dx, int32_t dy, int32_t src_buf, int32_t dst_buf) {
    if (!g.initialized || w <= 0 || h <= 0) return;
    if (src_buf == 0) src_buf = g.active_buffer;
    if (dst_buf == 0) dst_buf = g.active_buffer;

    std::vector<uint8_t> bb_rgba;
    int32_t sw = 0, sh = 0;
    uint8_t *sp = nullptr;
    if (src_buf == kBufBackBuffer) {
        bb_rgba.resize((size_t)g.width * (size_t)g.height * 4u);
        if (!gfx_read_backbuffer_rgba(bb_rgba.data(), bb_rgba.size(), &sw, &sh)) return;
        sp = bb_rgba.data();
    } else {
        sp = resolve_cpu_buffer(src_buf, &sw, &sh, false);
    }
    if (!sp) return;

    int32_t dw = 0, dh = 0;
    uint8_t *dp = resolve_cpu_buffer(dst_buf, &dw, &dh, true);
    if (!dp) return;

    for (int32_t yy = 0; yy < h; ++yy) {
        int32_t s_y = sy + yy, d_y = dy + yy;
        if (s_y < 0 || s_y >= sh || d_y < 0 || d_y >= dh) continue;
        for (int32_t xx = 0; xx < w; ++xx) {
            int32_t s_x = sx + xx, d_x = dx + xx;
            if (s_x < 0 || s_x >= sw || d_x < 0 || d_x >= dw) continue;
            memcpy(dp + ((size_t)d_y * dw + (size_t)d_x) * 4u,
                   sp + ((size_t)s_y * sw + (size_t)s_x) * 4u, 4);
        }
    }
}

extern "C" void bb_gfx_flip(int32_t vwait) {
    if (!g.initialized || g.is_replay) {
        g.queue_2d.clear();
        return;
    }

    if (!g.world_rendered && !g.did_cls) {
        float cc[4] = { g.cls_r / 255.0f, g.cls_g / 255.0f, g.cls_b / 255.0f, 1.0f };
        g.ctx->ClearRenderTargetView(g.rtv, cc);
    }

    flush_2d_queue();

    if (!g.is_headless && g.swapchain) {
        g.swapchain->Present(vwait ? 1u : 0u, 0u);
    }
    g.world_rendered = false;
    g.did_cls = false;
    g.frame_counter++;
}

extern "C" int32_t bb_gfx_back_buffer(void) { return kBufBackBuffer; }
extern "C" void bb_gfx_set_buffer(int32_t buffer) { g.active_buffer = buffer ? buffer : kBufBackBuffer; }
extern "C" void bb_gfx_vwait(int32_t frames) { (void)frames; }

extern "C" int32_t bb_gfx_count_gfx_modes(void) {
    if (g.gfx_modes.empty()) enumerate_gfx_modes();
    return (int32_t)g.gfx_modes.size();
}
extern "C" int32_t bb_gfx_mode_width(int32_t mode) {
    if (g.gfx_modes.empty()) enumerate_gfx_modes();
    return (mode >= 1 && mode <= (int32_t)g.gfx_modes.size()) ? g.gfx_modes[mode - 1].w : 0;
}
extern "C" int32_t bb_gfx_mode_height(int32_t mode) {
    if (g.gfx_modes.empty()) enumerate_gfx_modes();
    return (mode >= 1 && mode <= (int32_t)g.gfx_modes.size()) ? g.gfx_modes[mode - 1].h : 0;
}
extern "C" int32_t bb_gfx_mode_depth(int32_t mode) {
    if (g.gfx_modes.empty()) enumerate_gfx_modes();
    return (mode >= 1 && mode <= (int32_t)g.gfx_modes.size()) ? g.gfx_modes[mode - 1].depth : 0;
}

extern "C" void bb_gfx_graphics3d(int32_t width, int32_t height, int32_t depth, int32_t mode) {
    (void)depth;
    if (width <= 0) width = 800;
    if (height <= 0) height = 600;
    if (!g.initialized) {
        GfxInitDesc d = {};
        d.hwnd = g.hwnd;
        d.width = width;
        d.height = height;
        d.fullscreen = (mode == 1) ? 1 : 0;
        d.dpi_aware = 1;
        gfx_init(&d);
    } else {
        gfx_resize(width, height);
    }
}

extern "C" int32_t bb_gfx_graphics_width(void)  { return g.width; }
extern "C" int32_t bb_gfx_graphics_height(void) { return g.height; }
