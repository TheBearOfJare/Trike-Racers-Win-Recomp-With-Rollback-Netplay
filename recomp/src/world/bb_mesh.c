#define _CRT_SECURE_NO_WARNINGS
#include "bb_mesh.h"
#include "../assets/b3d_loader.h"
#include "../assets/mesh3ds_loader.h"
#include "../assets/vfs.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* ---------------- Brush Pool ---------------- */

int32_t bb_create_brush(BBWorld *w, float r, float g, float b) {
    if (!w) return 0;
    int32_t slot = 0;
    for (int32_t i = 1; i <= BB_MAX_BRUSHES; ++i) {
        if (!w->brushes[i].used) { slot = i; break; }
    }
    if (slot == 0) return 0;
    if (slot > w->brush_hwm) w->brush_hwm = slot;
    BBBrush *br = &w->brushes[slot];
    memset(br, 0, sizeof(*br));
    br->used = true;
    br->r = r; br->g = g; br->b = b;
    br->alpha = 1.0f;
    br->blend = 1;
    br->dirty_version = ++w->global_dirty_version;
    return slot;
}

int32_t bb_load_brush(BBWorld *w, const char *file, int32_t tex_flags, float u_scale, float v_scale) {
    (void)u_scale; (void)v_scale;
    int32_t br = bb_create_brush(w, 255.0f, 255.0f, 255.0f);
    if (br > 0 && w->tex_load_cb && file) {
        int32_t tex = w->tex_load_cb(w->tex_load_user, file, tex_flags);
        if (tex > 0) bb_brush_texture(w, br, tex, 0, 0);
    }
    return br;
}

void bb_free_brush(BBWorld *w, int32_t brush) {
    if (!w || brush <= 0 || brush > BB_MAX_BRUSHES) return;
    memset(&w->brushes[brush], 0, sizeof(BBBrush));
}

void bb_brush_color(BBWorld *w, int32_t brush, float r, float g, float b) {
    if (!w || brush <= 0 || brush > BB_MAX_BRUSHES || !w->brushes[brush].used) return;
    BBBrush *br = &w->brushes[brush];
    br->r = r; br->g = g; br->b = b;
    br->dirty_version = ++w->global_dirty_version;
}

void bb_brush_alpha(BBWorld *w, int32_t brush, float alpha) {
    if (!w || brush <= 0 || brush > BB_MAX_BRUSHES || !w->brushes[brush].used) return;
    w->brushes[brush].alpha = alpha;
    w->brushes[brush].dirty_version = ++w->global_dirty_version;
}

void bb_brush_fx(BBWorld *w, int32_t brush, int32_t fx) {
    if (!w || brush <= 0 || brush > BB_MAX_BRUSHES || !w->brushes[brush].used) return;
    w->brushes[brush].fx = fx;
    w->brushes[brush].dirty_version = ++w->global_dirty_version;
}

void bb_brush_blend(BBWorld *w, int32_t brush, int32_t blend) {
    if (!w || brush <= 0 || brush > BB_MAX_BRUSHES || !w->brushes[brush].used) return;
    w->brushes[brush].blend = blend;
    w->brushes[brush].dirty_version = ++w->global_dirty_version;
}

void bb_brush_texture(BBWorld *w, int32_t brush, int32_t tex, int32_t frame, int32_t index) {
    if (!w || brush <= 0 || brush > BB_MAX_BRUSHES || !w->brushes[brush].used) return;
    if (index < 0 || index >= BB_MAX_TEX_SLOTS) return;
    w->brushes[brush].tex[index] = tex;
    w->brushes[brush].tex_frame[index] = frame;
    w->brushes[brush].dirty_version = ++w->global_dirty_version;
}

int32_t bb_get_brush_texture(const BBWorld *w, int32_t brush, int32_t index) {
    if (!w || brush <= 0 || brush > BB_MAX_BRUSHES || !w->brushes[brush].used) return 0;
    if (index < 0 || index >= BB_MAX_TEX_SLOTS) return 0;
    return w->brushes[brush].tex[index];
}

/* ---------------- Surface Pool ---------------- */

static BBSurface *surf_get(BBWorld *w, int32_t h) {
    if (!w || h <= 0 || h > BB_MAX_SURFACES) return NULL;
    return w->surfaces[h].used ? &w->surfaces[h] : NULL;
}

static const BBSurface *surf_get_const(const BBWorld *w, int32_t h) {
    if (!w || h <= 0 || h > BB_MAX_SURFACES) return NULL;
    return w->surfaces[h].used ? &w->surfaces[h] : NULL;
}

static void surf_touch(BBWorld *w, BBSurface *sf) {
    sf->dirty_version = ++w->global_dirty_version;
    BBEntity *e = bb_ent_get(w, sf->entity);
    if (e) {
        e->aabb_dirty = true;
        e->dirty_version = sf->dirty_version;
    }
}

/* Deterministic, overlap-proof in-place arena compaction */
static const BBSurface *g_sort_surfaces = NULL;

static int cmp_surf_by_vert_start(const void *a, const void *b) {
    int32_t ia = *(const int32_t *)a;
    int32_t ib = *(const int32_t *)b;
    uint32_t sa = g_sort_surfaces[ia].vert_start;
    uint32_t sb = g_sort_surfaces[ib].vert_start;
    if (sa < sb) return -1;
    if (sa > sb) return 1;
    return (ia < ib) ? -1 : ((ia > ib) ? 1 : 0);
}

static int cmp_surf_by_idx_start(const void *a, const void *b) {
    int32_t ia = *(const int32_t *)a;
    int32_t ib = *(const int32_t *)b;
    uint32_t sa = g_sort_surfaces[ia].idx_start;
    uint32_t sb = g_sort_surfaces[ib].idx_start;
    if (sa < sb) return -1;
    if (sa > sb) return 1;
    return (ia < ib) ? -1 : ((ia > ib) ? 1 : 0);
}

static void compact_vert_arena(BBWorld *w) {
    int32_t live[BB_MAX_SURFACES];
    int32_t nlive = 0;
    for (int32_t i = 1; i <= w->surface_hwm; ++i) {
        if (w->surfaces[i].used && w->surfaces[i].vert_count > 0) {
            live[nlive++] = i;
        }
    }
    if (nlive > 1) {
        g_sort_surfaces = w->surfaces;
        qsort(live, (size_t)nlive, sizeof(int32_t), cmp_surf_by_vert_start);
        g_sort_surfaces = NULL;
    }
    uint32_t cursor = 0;
    for (int32_t k = 0; k < nlive; ++k) {
        BBSurface *s = &w->surfaces[live[k]];
        if (s->vert_start != cursor) {
            memmove(&w->vertices[cursor], &w->vertices[s->vert_start],
                    (size_t)s->vert_count * sizeof(BBVertex));
            s->vert_start = cursor;
        }
        s->vert_cap = s->vert_count;
        cursor += s->vert_count;
    }
    w->vert_hwm = cursor;
    /* Reset empty live surfaces cleanly to arena tail */
    for (int32_t i = 1; i <= w->surface_hwm; ++i) {
        if (w->surfaces[i].used && w->surfaces[i].vert_count == 0) {
            w->surfaces[i].vert_start = cursor;
            w->surfaces[i].vert_cap = 0;
        }
    }
}

static void compact_idx_arena(BBWorld *w) {
    int32_t live[BB_MAX_SURFACES];
    int32_t nlive = 0;
    for (int32_t i = 1; i <= w->surface_hwm; ++i) {
        if (w->surfaces[i].used && w->surfaces[i].idx_count > 0) {
            live[nlive++] = i;
        }
    }
    if (nlive > 1) {
        g_sort_surfaces = w->surfaces;
        qsort(live, (size_t)nlive, sizeof(int32_t), cmp_surf_by_idx_start);
        g_sort_surfaces = NULL;
    }
    uint32_t cursor = 0;
    for (int32_t k = 0; k < nlive; ++k) {
        BBSurface *s = &w->surfaces[live[k]];
        if (s->idx_start != cursor) {
            memmove(&w->indices[cursor], &w->indices[s->idx_start],
                    (size_t)s->idx_count * sizeof(uint32_t));
            s->idx_start = cursor;
        }
        s->idx_cap = s->idx_count;
        cursor += s->idx_count;
    }
    w->idx_hwm = cursor;
    for (int32_t i = 1; i <= w->surface_hwm; ++i) {
        if (w->surfaces[i].used && w->surfaces[i].idx_count == 0) {
            w->surfaces[i].idx_start = cursor;
            w->surfaces[i].idx_cap = 0;
        }
    }
}

static void surf_ensure_vert_cap(BBWorld *w, BBSurface *sf, uint32_t need) {
    uint32_t req = sf->vert_count + need;
    if (req <= sf->vert_cap) return;
    uint32_t new_cap = (sf->vert_cap == 0) ? 8u : sf->vert_cap * 2u;
    while (new_cap < req) new_cap *= 2u;
    if (new_cap > BB_MAX_VERTICES) new_cap = req;

    /* Fast path: surface sits at the tip of the vertex arena */
    if (sf->vert_start + sf->vert_cap == w->vert_hwm &&
        sf->vert_start + new_cap <= BB_MAX_VERTICES) {
        w->vert_hwm = sf->vert_start + new_cap;
        sf->vert_cap = new_cap;
        return;
    }

    /* Compact dead holes if tail cannot accommodate growth */
    if (w->vert_hwm + new_cap > BB_MAX_VERTICES) {
        compact_vert_arena(w);
        if (sf->vert_start + sf->vert_cap == w->vert_hwm &&
            sf->vert_start + req <= BB_MAX_VERTICES) {
            uint32_t grow = (sf->vert_start + new_cap <= BB_MAX_VERTICES) ? new_cap : req;
            w->vert_hwm = sf->vert_start + grow;
            sf->vert_cap = grow;
            return;
        }
        if (w->vert_hwm + new_cap > BB_MAX_VERTICES) new_cap = req;
        if (w->vert_hwm + new_cap > BB_MAX_VERTICES) return;
    }

    uint32_t dst = w->vert_hwm;
    if (sf->vert_count > 0) {
        memcpy(&w->vertices[dst], &w->vertices[sf->vert_start], (size_t)sf->vert_count * sizeof(BBVertex));
    }
    sf->vert_start = dst;
    sf->vert_cap = new_cap;
    w->vert_hwm += new_cap;
}

static void surf_ensure_idx_cap(BBWorld *w, BBSurface *sf, uint32_t need) {
    uint32_t req = sf->idx_count + need;
    if (req <= sf->idx_cap) return;
    uint32_t new_cap = (sf->idx_cap == 0) ? 24u : sf->idx_cap * 2u;
    while (new_cap < req) new_cap *= 2u;
    if (new_cap > BB_MAX_INDICES) new_cap = req;

    if (sf->idx_start + sf->idx_cap == w->idx_hwm &&
        sf->idx_start + new_cap <= BB_MAX_INDICES) {
        w->idx_hwm = sf->idx_start + new_cap;
        sf->idx_cap = new_cap;
        return;
    }

    if (w->idx_hwm + new_cap > BB_MAX_INDICES) {
        compact_idx_arena(w);
        if (sf->idx_start + sf->idx_cap == w->idx_hwm &&
            sf->idx_start + req <= BB_MAX_INDICES) {
            uint32_t grow = (sf->idx_start + new_cap <= BB_MAX_INDICES) ? new_cap : req;
            w->idx_hwm = sf->idx_start + grow;
            sf->idx_cap = grow;
            return;
        }
        if (w->idx_hwm + new_cap > BB_MAX_INDICES) new_cap = req;
        if (w->idx_hwm + new_cap > BB_MAX_INDICES) return;
    }

    uint32_t dst = w->idx_hwm;
    if (sf->idx_count > 0) {
        memcpy(&w->indices[dst], &w->indices[sf->idx_start], (size_t)sf->idx_count * sizeof(uint32_t));
    }
    sf->idx_start = dst;
    sf->idx_cap = new_cap;
    w->idx_hwm += new_cap;
}

static void surface_apply_brush(BBWorld *w, BBSurface *sf, int32_t brush) {
    sf->brush = brush;
    if (brush > 0 && brush <= BB_MAX_BRUSHES && w->brushes[brush].used) {
        const BBBrush *br = &w->brushes[brush];
        sf->has_brush = true;
        sf->brush_r = br->r;
        sf->brush_g = br->g;
        sf->brush_b = br->b;
        sf->brush_alpha = br->alpha;
        sf->brush_shininess = br->shininess;
        sf->brush_blend = br->blend;
        sf->brush_fx = br->fx;
        memcpy(sf->brush_tex, br->tex, sizeof(sf->brush_tex));
        memcpy(sf->brush_tex_frame, br->tex_frame, sizeof(sf->brush_tex_frame));
    } else {
        sf->has_brush = false;
        sf->brush_r = sf->brush_g = sf->brush_b = 255.0f;
        sf->brush_alpha = 1.0f;
        sf->brush_shininess = 0.0f;
        sf->brush_blend = 1;
        sf->brush_fx = 0;
        memset(sf->brush_tex, 0, sizeof(sf->brush_tex));
        memset(sf->brush_tex_frame, 0, sizeof(sf->brush_tex_frame));
    }
}

int32_t bb_create_surface(BBWorld *w, int32_t mesh, int32_t brush) {
    BBEntity *e = bb_ent_get(w, mesh);
    if (!e || e->surface_count >= BB_MAX_SURF_PER_MESH) return 0;

    int32_t slot = 0;
    for (int32_t i = 1; i <= BB_MAX_SURFACES; ++i) {
        if (!w->surfaces[i].used) { slot = i; break; }
    }
    if (slot == 0) return 0;
    if (slot > w->surface_hwm) w->surface_hwm = slot;

    BBSurface *sf = &w->surfaces[slot];
    memset(sf, 0, sizeof(*sf));
    sf->used = true;
    sf->entity = mesh;
    surface_apply_brush(w, sf, brush);
    sf->vert_start = w->vert_hwm;
    sf->idx_start = w->idx_hwm;
    sf->dirty_version = ++w->global_dirty_version;

    e->surfaces[e->surface_count++] = slot;
    e->aabb_dirty = true;
    e->dirty_version = sf->dirty_version;
    return slot;
}

int32_t bb_count_surfaces(const BBWorld *w, int32_t mesh) {
    const BBEntity *e = bb_ent_get_const(w, mesh);
    return e ? e->surface_count : 0;
}

int32_t bb_get_surface(const BBWorld *w, int32_t mesh, int32_t surface_index) {
    const BBEntity *e = bb_ent_get_const(w, mesh);
    if (!e || surface_index < 1 || surface_index > e->surface_count) return 0;
    return e->surfaces[surface_index - 1];
}

void bb_clear_surface(BBWorld *w, int32_t surface, int32_t clear_verts, int32_t clear_tris) {
    BBSurface *sf = surf_get(w, surface);
    if (!sf) return;
    if (clear_verts) sf->vert_count = 0;
    if (clear_tris) sf->idx_count = 0;
    sf->local_aabb.valid = false;
    surf_touch(w, sf);
}

void bb_paint_surface(BBWorld *w, int32_t surface, int32_t brush) {
    BBSurface *sf = surf_get(w, surface);
    if (!sf) return;
    surface_apply_brush(w, sf, brush);
    surf_touch(w, sf);
}

void bb_copy_surfaces_to(BBWorld *w, int32_t src_mesh, int32_t dst_mesh) {
    const BBEntity *src = bb_ent_get_const(w, src_mesh);
    if (!src) return;
    for (int32_t i = 0; i < src->surface_count; ++i) {
        const BBSurface *ssf = surf_get_const(w, src->surfaces[i]);
        if (!ssf) continue;
        int32_t dsh = bb_create_surface(w, dst_mesh, 0);
        BBSurface *dsf = surf_get(w, dsh);
        if (!dsf) continue;
        dsf->brush = ssf->brush;
        dsf->has_brush = ssf->has_brush;
        dsf->brush_r = ssf->brush_r;
        dsf->brush_g = ssf->brush_g;
        dsf->brush_b = ssf->brush_b;
        dsf->brush_alpha = ssf->brush_alpha;
        dsf->brush_shininess = ssf->brush_shininess;
        dsf->brush_blend = ssf->brush_blend;
        dsf->brush_fx = ssf->brush_fx;
        memcpy(dsf->brush_tex, ssf->brush_tex, sizeof(dsf->brush_tex));
        memcpy(dsf->brush_tex_frame, ssf->brush_tex_frame, sizeof(dsf->brush_tex_frame));
        if (ssf->vert_count > 0) {
            surf_ensure_vert_cap(w, dsf, ssf->vert_count);
            if (dsf->vert_cap >= ssf->vert_count) {
                memcpy(&w->vertices[dsf->vert_start], &w->vertices[ssf->vert_start],
                       (size_t)ssf->vert_count * sizeof(BBVertex));
                dsf->vert_count = ssf->vert_count;
            }
        }
        if (ssf->idx_count > 0) {
            surf_ensure_idx_cap(w, dsf, ssf->idx_count);
            if (dsf->idx_cap >= ssf->idx_count) {
                memcpy(&w->indices[dsf->idx_start], &w->indices[ssf->idx_start],
                       (size_t)ssf->idx_count * sizeof(uint32_t));
                dsf->idx_count = ssf->idx_count;
            }
        }
        dsf->local_aabb = ssf->local_aabb;
        surf_touch(w, dsf);
    }
}

int32_t bb_add_vertex(BBWorld *w, int32_t surface, float x, float y, float z, float u, float v, float w_coord) {
    BBSurface *sf = surf_get(w, surface);
    if (!sf) return -1;
    surf_ensure_vert_cap(w, sf, 1);
    if (sf->vert_count >= sf->vert_cap) return -1;

    uint32_t idx = sf->vert_count++;
    BBVertex *vt = &w->vertices[sf->vert_start + idx];
    vt->x = x; vt->y = y; vt->z = z;
    vt->nx = 0.0f; vt->ny = 1.0f; vt->nz = 0.0f;
    vt->r = 255.0f; vt->g = 255.0f; vt->b = 255.0f; vt->a = 1.0f;
    vt->u[0] = u; vt->v[0] = v; vt->w[0] = w_coord;
    vt->u[1] = u; vt->v[1] = v; vt->w[1] = w_coord;

    if (!sf->local_aabb.valid) {
        sf->local_aabb.min = sf->local_aabb.max = (BBVec3){ x, y, z };
        sf->local_aabb.valid = true;
    } else {
        if (x < sf->local_aabb.min.x) sf->local_aabb.min.x = x;
        if (y < sf->local_aabb.min.y) sf->local_aabb.min.y = y;
        if (z < sf->local_aabb.min.z) sf->local_aabb.min.z = z;
        if (x > sf->local_aabb.max.x) sf->local_aabb.max.x = x;
        if (y > sf->local_aabb.max.y) sf->local_aabb.max.y = y;
        if (z > sf->local_aabb.max.z) sf->local_aabb.max.z = z;
    }
    surf_touch(w, sf);
    return (int32_t)idx;
}

int32_t bb_add_triangle(BBWorld *w, int32_t surface, int32_t v0, int32_t v1, int32_t v2) {
    BBSurface *sf = surf_get(w, surface);
    if (!sf) return -1;
    if (v0 < 0 || v1 < 0 || v2 < 0) return -1;
    surf_ensure_idx_cap(w, sf, 3);
    if (sf->idx_count + 3 > sf->idx_cap) return -1;

    uint32_t tri = sf->idx_count / 3;
    uint32_t *ip = &w->indices[sf->idx_start + sf->idx_count];
    ip[0] = (uint32_t)v0;
    ip[1] = (uint32_t)v1;
    ip[2] = (uint32_t)v2;
    sf->idx_count += 3;
    surf_touch(w, sf);
    return (int32_t)tri;
}

int32_t bb_count_vertices(const BBWorld *w, int32_t surface) {
    const BBSurface *sf = surf_get_const(w, surface);
    return sf ? (int32_t)sf->vert_count : 0;
}

int32_t bb_count_triangles(const BBWorld *w, int32_t surface) {
    const BBSurface *sf = surf_get_const(w, surface);
    return sf ? (int32_t)(sf->idx_count / 3) : 0;
}

int32_t bb_triangle_vertex(const BBWorld *w, int32_t surface, int32_t tri_idx, int32_t corner) {
    const BBSurface *sf = surf_get_const(w, surface);
    if (!sf || tri_idx < 0 || corner < 0 || corner > 2) return 0;
    uint32_t ii = (uint32_t)tri_idx * 3u + (uint32_t)corner;
    if (ii >= sf->idx_count) return 0;
    return (int32_t)w->indices[sf->idx_start + ii];
}

static BBVertex *surf_vert(BBWorld *w, int32_t surface, int32_t index) {
    BBSurface *sf = surf_get(w, surface);
    if (!sf || index < 0 || (uint32_t)index >= sf->vert_count) return NULL;
    return &w->vertices[sf->vert_start + (uint32_t)index];
}

static const BBVertex *surf_vert_const(const BBWorld *w, int32_t surface, int32_t index) {
    const BBSurface *sf = surf_get_const(w, surface);
    if (!sf || index < 0 || (uint32_t)index >= sf->vert_count) return NULL;
    return &w->vertices[sf->vert_start + (uint32_t)index];
}

void bb_vertex_coords(BBWorld *w, int32_t surface, int32_t index, float x, float y, float z) {
    BBVertex *v = surf_vert(w, surface, index);
    if (!v) return;
    v->x = x; v->y = y; v->z = z;
    surf_touch(w, &w->surfaces[surface]);
}

void bb_vertex_normal(BBWorld *w, int32_t surface, int32_t index, float nx, float ny, float nz) {
    BBVertex *v = surf_vert(w, surface, index);
    if (!v) return;
    v->nx = nx; v->ny = ny; v->nz = nz;
    surf_touch(w, &w->surfaces[surface]);
}

void bb_vertex_color(BBWorld *w, int32_t surface, int32_t index, float r, float g, float b, float a) {
    BBVertex *v = surf_vert(w, surface, index);
    if (!v) return;
    v->r = r; v->g = g; v->b = b; v->a = a;
    surf_touch(w, &w->surfaces[surface]);
}

void bb_vertex_tex_coords(BBWorld *w, int32_t surface, int32_t index, float u, float v, float w_coord, int32_t set) {
    BBVertex *vt = surf_vert(w, surface, index);
    if (!vt || set < 0 || set > 1) return;
    vt->u[set] = u; vt->v[set] = v; vt->w[set] = w_coord;
    surf_touch(w, &w->surfaces[surface]);
}

float bb_vertex_x(const BBWorld *w, int32_t surface, int32_t index) { const BBVertex *v = surf_vert_const(w, surface, index); return v ? v->x : 0.0f; }
float bb_vertex_y(const BBWorld *w, int32_t surface, int32_t index) { const BBVertex *v = surf_vert_const(w, surface, index); return v ? v->y : 0.0f; }
float bb_vertex_z(const BBWorld *w, int32_t surface, int32_t index) { const BBVertex *v = surf_vert_const(w, surface, index); return v ? v->z : 0.0f; }
float bb_vertex_nx(const BBWorld *w, int32_t surface, int32_t index) { const BBVertex *v = surf_vert_const(w, surface, index); return v ? v->nx : 0.0f; }
float bb_vertex_ny(const BBWorld *w, int32_t surface, int32_t index) { const BBVertex *v = surf_vert_const(w, surface, index); return v ? v->ny : 0.0f; }
float bb_vertex_nz(const BBWorld *w, int32_t surface, int32_t index) { const BBVertex *v = surf_vert_const(w, surface, index); return v ? v->nz : 0.0f; }
float bb_vertex_red(const BBWorld *w, int32_t surface, int32_t index) { const BBVertex *v = surf_vert_const(w, surface, index); return v ? v->r : 0.0f; }
float bb_vertex_green(const BBWorld *w, int32_t surface, int32_t index) { const BBVertex *v = surf_vert_const(w, surface, index); return v ? v->g : 0.0f; }
float bb_vertex_blue(const BBWorld *w, int32_t surface, int32_t index) { const BBVertex *v = surf_vert_const(w, surface, index); return v ? v->b : 0.0f; }
float bb_vertex_u(const BBWorld *w, int32_t surface, int32_t index, int32_t set) { const BBVertex *v = surf_vert_const(w, surface, index); return (v && set >= 0 && set <= 1) ? v->u[set] : 0.0f; }
float bb_vertex_v(const BBWorld *w, int32_t surface, int32_t index, int32_t set) { const BBVertex *v = surf_vert_const(w, surface, index); return (v && set >= 0 && set <= 1) ? v->v[set] : 0.0f; }

/* ---------------- Mesh Primitives & Transforms ---------------- */

int32_t bb_create_mesh(BBWorld *w, int32_t parent) {
    return bb_ent_alloc(w, BB_ENT_MESH, parent);
}

int32_t bb_copy_mesh(BBWorld *w, int32_t mesh, int32_t parent) {
    const BBEntity *src = bb_ent_get_const(w, mesh);
    if (!src) return 0;
    int32_t dst = bb_create_mesh(w, parent);
    if (dst > 0) bb_copy_surfaces_to(w, mesh, dst);
    return dst;
}

int32_t bb_create_cube(BBWorld *w, int32_t parent) {
    int32_t m = bb_create_mesh(w, parent);
    int32_t sf = bb_create_surface(w, m, 0);
    if (!sf) return m;

    /* 6 faces * 4 verts (unit cube [-1, +1] matching Blitz3D CreateCube) */
    static const float faces[6][4][3] = {
        { {-1,-1,-1}, {-1, 1,-1}, { 1, 1,-1}, { 1,-1,-1} }, /* front -Z */
        { { 1,-1, 1}, { 1, 1, 1}, {-1, 1, 1}, {-1,-1, 1} }, /* back +Z */
        { {-1,-1, 1}, {-1, 1, 1}, {-1, 1,-1}, {-1,-1,-1} }, /* left -X */
        { { 1,-1,-1}, { 1, 1,-1}, { 1, 1, 1}, { 1,-1, 1} }, /* right +X */
        { {-1, 1,-1}, {-1, 1, 1}, { 1, 1, 1}, { 1, 1,-1} }, /* top +Y */
        { {-1,-1, 1}, {-1,-1,-1}, { 1,-1,-1}, { 1,-1, 1} }, /* bottom -Y */
    };
    static const float uvs[4][2] = { {0,1}, {0,0}, {1,0}, {1,1} };
    for (int f = 0; f < 6; ++f) {
        int32_t v0 = bb_add_vertex(w, sf, faces[f][0][0], faces[f][0][1], faces[f][0][2], uvs[0][0], uvs[0][1], 1.0f);
        int32_t v1 = bb_add_vertex(w, sf, faces[f][1][0], faces[f][1][1], faces[f][1][2], uvs[1][0], uvs[1][1], 1.0f);
        int32_t v2 = bb_add_vertex(w, sf, faces[f][2][0], faces[f][2][1], faces[f][2][2], uvs[2][0], uvs[2][1], 1.0f);
        int32_t v3 = bb_add_vertex(w, sf, faces[f][3][0], faces[f][3][1], faces[f][3][2], uvs[3][0], uvs[3][1], 1.0f);
        bb_add_triangle(w, sf, v0, v1, v2);
        bb_add_triangle(w, sf, v0, v2, v3);
    }
    bb_update_normals(w, m);
    return m;
}

int32_t bb_create_sphere(BBWorld *w, int32_t segments, int32_t parent) {
    if (segments < 3) segments = 3;
    int32_t rings = segments;
    int32_t cols = segments * 2;
    int32_t m = bb_create_mesh(w, parent);
    int32_t sf = bb_create_surface(w, m, 0);
    if (!sf) return m;

    for (int r = 0; r <= rings; ++r) {
        float v = (float)r / (float)rings;
        float phi = v * (float)M_PI;
        float y = cosf(phi);
        float sr = sinf(phi);
        for (int c = 0; c <= cols; ++c) {
            float u = (float)c / (float)cols;
            float theta = u * 2.0f * (float)M_PI;
            /* Blitz3D CreateSphere puts UV seam (u=0) at -Z and center (u=0.5) at +Z */
            float x = sinf(theta) * sr;
            float z = -cosf(theta) * sr;
            int32_t vi = bb_add_vertex(w, sf, x, y, z, u, v, 1.0f);
            bb_vertex_normal(w, sf, vi, x, y, z);
        }
    }
    int stride = cols + 1;
    for (int r = 0; r < rings; ++r) {
        for (int c = 0; c < cols; ++c) {
            int32_t a = r * stride + c;
            int32_t b = a + stride;
            bb_add_triangle(w, sf, a, b, b + 1);
            bb_add_triangle(w, sf, a, b + 1, a + 1);
        }
    }
    bb_recompute_aabb(w, m);
    return m;
}

int32_t bb_create_cylinder(BBWorld *w, int32_t segments, int32_t solid, int32_t parent) {
    if (segments < 3) segments = 3;
    int32_t m = bb_create_mesh(w, parent);
    int32_t sf = bb_create_surface(w, m, 0);
    if (!sf) return m;

    for (int i = 0; i <= segments; ++i) {
        float u = (float)i / (float)segments;
        float ang = u * 2.0f * (float)M_PI;
        float x = cosf(ang), z = sinf(ang);
        bb_add_vertex(w, sf, x, -1.0f, z, u, 1.0f, 1.0f);
        bb_add_vertex(w, sf, x,  1.0f, z, u, 0.0f, 1.0f);
    }
    for (int i = 0; i < segments; ++i) {
        int32_t b0 = i * 2, t0 = b0 + 1, b1 = b0 + 2, t1 = b0 + 3;
        bb_add_triangle(w, sf, b0, t0, t1);
        bb_add_triangle(w, sf, b0, t1, b1);
    }
    if (solid) {
        int32_t tc = bb_add_vertex(w, sf, 0,  1.0f, 0, 0.5f, 0.5f, 1.0f);
        int32_t bc = bb_add_vertex(w, sf, 0, -1.0f, 0, 0.5f, 0.5f, 1.0f);
        for (int i = 0; i < segments; ++i) {
            int32_t t0 = i * 2 + 1, t1 = t0 + 2;
            int32_t b0 = i * 2,     b1 = b0 + 2;
            bb_add_triangle(w, sf, tc, t1, t0);
            bb_add_triangle(w, sf, bc, b0, b1);
        }
    }
    bb_update_normals(w, m);
    return m;
}

int32_t bb_create_cone(BBWorld *w, int32_t segments, int32_t solid, int32_t parent) {
    if (segments < 3) segments = 3;
    int32_t m = bb_create_mesh(w, parent);
    int32_t sf = bb_create_surface(w, m, 0);
    if (!sf) return m;

    int32_t tip = bb_add_vertex(w, sf, 0, 1.0f, 0, 0.5f, 0.0f, 1.0f);
    for (int i = 0; i <= segments; ++i) {
        float u = (float)i / (float)segments;
        float ang = u * 2.0f * (float)M_PI;
        bb_add_vertex(w, sf, cosf(ang), -1.0f, sinf(ang), u, 1.0f, 1.0f);
    }
    for (int i = 0; i < segments; ++i) {
        bb_add_triangle(w, sf, 1 + i, tip, 2 + i);
    }
    if (solid) {
        int32_t bc = bb_add_vertex(w, sf, 0, -1.0f, 0, 0.5f, 0.5f, 1.0f);
        for (int i = 0; i < segments; ++i) {
            bb_add_triangle(w, sf, bc, 1 + i, 2 + i);
        }
    }
    bb_update_normals(w, m);
    return m;
}

int32_t bb_create_plane(BBWorld *w, int32_t segments, int32_t parent) {
    if (segments < 1) segments = 1;
    int32_t m = bb_create_mesh(w, parent);
    int32_t sf = bb_create_surface(w, m, 0);
    if (!sf) return m;

    const float half = 50.0f;
    for (int z = 0; z <= segments; ++z) {
        float fz = (float)z / (float)segments;
        float pz = (fz * 2.0f - 1.0f) * half;
        for (int x = 0; x <= segments; ++x) {
            float fx = (float)x / (float)segments;
            float px = (fx * 2.0f - 1.0f) * half;
            int32_t vi = bb_add_vertex(w, sf, px, 0.0f, pz, fx, 1.0f - fz, 1.0f);
            bb_vertex_normal(w, sf, vi, 0.0f, 1.0f, 0.0f);
        }
    }
    int stride = segments + 1;
    for (int z = 0; z < segments; ++z) {
        for (int x = 0; x < segments; ++x) {
            int32_t a = z * stride + x;
            int32_t b = a + stride;
            bb_add_triangle(w, sf, a, b, b + 1);
            bb_add_triangle(w, sf, a, b + 1, a + 1);
        }
    }
    bb_recompute_aabb(w, m);
    return m;
}

int32_t bb_create_sprite(BBWorld *w, int32_t parent) {
    int32_t s = bb_ent_alloc(w, BB_ENT_SPRITE, parent);
    int32_t sf = bb_create_surface(w, s, 0);
    if (sf > 0) {
        int32_t v0 = bb_add_vertex(w, sf, -1.0f,  1.0f, 0.0f, 0.0f, 0.0f, 1.0f);
        int32_t v1 = bb_add_vertex(w, sf,  1.0f,  1.0f, 0.0f, 1.0f, 0.0f, 1.0f);
        int32_t v2 = bb_add_vertex(w, sf,  1.0f, -1.0f, 0.0f, 1.0f, 1.0f, 1.0f);
        int32_t v3 = bb_add_vertex(w, sf, -1.0f, -1.0f, 0.0f, 0.0f, 1.0f, 1.0f);
        bb_add_triangle(w, sf, v0, v1, v2);
        bb_add_triangle(w, sf, v0, v2, v3);
        bb_update_normals(w, s);
    }
    return s;
}

void bb_update_normals(BBWorld *w, int32_t mesh) {
    BBEntity *e = bb_ent_get(w, mesh);
    if (!e) return;
    for (int32_t si = 0; si < e->surface_count; ++si) {
        BBSurface *sf = surf_get(w, e->surfaces[si]);
        if (!sf) continue;
        BBVertex *verts = &w->vertices[sf->vert_start];
        const uint32_t *idxs = &w->indices[sf->idx_start];

        for (uint32_t i = 0; i < sf->vert_count; ++i) {
            verts[i].nx = 0.0f; verts[i].ny = 0.0f; verts[i].nz = 0.0f;
        }
        for (uint32_t t = 0; t + 2 < sf->idx_count; t += 3) {
            uint32_t i0 = idxs[t + 0], i1 = idxs[t + 1], i2 = idxs[t + 2];
            if (i0 >= sf->vert_count || i1 >= sf->vert_count || i2 >= sf->vert_count) continue;
            BBVertex *a = &verts[i0], *b = &verts[i1], *c = &verts[i2];
            float e1x = b->x - a->x, e1y = b->y - a->y, e1z = b->z - a->z;
            float e2x = c->x - a->x, e2y = c->y - a->y, e2z = c->z - a->z;
            float nx = e1y * e2z - e1z * e2y;
            float ny = e1z * e2x - e1x * e2z;
            float nz = e1x * e2y - e1y * e2x;
            a->nx += nx; a->ny += ny; a->nz += nz;
            b->nx += nx; b->ny += ny; b->nz += nz;
            c->nx += nx; c->ny += ny; c->nz += nz;
        }
        for (uint32_t i = 0; i < sf->vert_count; ++i) {
            float len = sqrtf(verts[i].nx * verts[i].nx + verts[i].ny * verts[i].ny + verts[i].nz * verts[i].nz);
            if (len > 1e-8f) {
                float inv = 1.0f / len;
                verts[i].nx *= inv; verts[i].ny *= inv; verts[i].nz *= inv;
            } else {
                verts[i].ny = 1.0f;
            }
        }
        sf->dirty_version = ++w->global_dirty_version;
    }
    e->dirty_version = w->global_dirty_version;
}

void bb_flip_mesh(BBWorld *w, int32_t mesh) {
    BBEntity *e = bb_ent_get(w, mesh);
    if (!e) return;
    for (int32_t si = 0; si < e->surface_count; ++si) {
        BBSurface *sf = surf_get(w, e->surfaces[si]);
        if (!sf) continue;
        uint32_t *idxs = &w->indices[sf->idx_start];
        for (uint32_t t = 0; t + 2 < sf->idx_count; t += 3) {
            uint32_t tmp = idxs[t + 1];
            idxs[t + 1] = idxs[t + 2];
            idxs[t + 2] = tmp;
        }
        BBVertex *verts = &w->vertices[sf->vert_start];
        for (uint32_t i = 0; i < sf->vert_count; ++i) {
            verts[i].nx = -verts[i].nx;
            verts[i].ny = -verts[i].ny;
            verts[i].nz = -verts[i].nz;
        }
        sf->dirty_version = ++w->global_dirty_version;
    }
    e->dirty_version = w->global_dirty_version;
}

void bb_scale_mesh(BBWorld *w, int32_t mesh, float sx, float sy, float sz) {
    BBEntity *e = bb_ent_get(w, mesh);
    if (!e) return;
    for (int32_t si = 0; si < e->surface_count; ++si) {
        BBSurface *sf = surf_get(w, e->surfaces[si]);
        if (!sf) continue;
        BBVertex *verts = &w->vertices[sf->vert_start];
        for (uint32_t i = 0; i < sf->vert_count; ++i) {
            verts[i].x *= sx;
            verts[i].y *= sy;
            verts[i].z *= sz;
        }
        sf->local_aabb.valid = false;
        surf_touch(w, sf);
    }
    bb_recompute_aabb(w, mesh);
}

void bb_rotate_mesh(BBWorld *w, int32_t mesh, float pitch, float yaw, float roll) {
    BBEntity *e = bb_ent_get(w, mesh);
    if (!e) return;
    BBMat4 r = bb_mat4_from_trs((BBVec3){0,0,0}, (BBVec3){ pitch, yaw, roll }, (BBVec3){1,1,1});
    for (int32_t si = 0; si < e->surface_count; ++si) {
        BBSurface *sf = surf_get(w, e->surfaces[si]);
        if (!sf) continue;
        BBVertex *verts = &w->vertices[sf->vert_start];
        for (uint32_t i = 0; i < sf->vert_count; ++i) {
            BBVec3 p = bb_mat4_mul_point(&r, (BBVec3){ verts[i].x, verts[i].y, verts[i].z });
            BBVec3 n = bb_vec3_normalize(bb_mat4_mul_vec(&r, (BBVec3){ verts[i].nx, verts[i].ny, verts[i].nz }));
            verts[i].x = p.x; verts[i].y = p.y; verts[i].z = p.z;
            verts[i].nx = n.x; verts[i].ny = n.y; verts[i].nz = n.z;
        }
        sf->local_aabb.valid = false;
        surf_touch(w, sf);
    }
    bb_recompute_aabb(w, mesh);
}

void bb_position_mesh(BBWorld *w, int32_t mesh, float x, float y, float z) {
    BBEntity *e = bb_ent_get(w, mesh);
    if (!e) return;
    for (int32_t si = 0; si < e->surface_count; ++si) {
        BBSurface *sf = surf_get(w, e->surfaces[si]);
        if (!sf) continue;
        BBVertex *verts = &w->vertices[sf->vert_start];
        for (uint32_t i = 0; i < sf->vert_count; ++i) {
            verts[i].x += x;
            verts[i].y += y;
            verts[i].z += z;
        }
        sf->local_aabb.valid = false;
        surf_touch(w, sf);
    }
    bb_recompute_aabb(w, mesh);
}

void bb_add_mesh(BBWorld *w, int32_t src_mesh, int32_t dst_mesh) {
    const BBEntity *src = bb_ent_get_const(w, src_mesh);
    BBEntity *dst = bb_ent_get(w, dst_mesh);
    if (!src || !dst) return;
    bb_copy_surfaces_to(w, src_mesh, dst_mesh);
    bb_recompute_aabb(w, dst_mesh);
}

void bb_recompute_aabb(BBWorld *w, int32_t mesh) {
    BBEntity *e = bb_ent_get(w, mesh);
    if (!e) return;
    BBAABB box = { {0,0,0}, {0,0,0}, false };
    for (int32_t si = 0; si < e->surface_count; ++si) {
        BBSurface *sf = surf_get(w, e->surfaces[si]);
        if (!sf || sf->vert_count == 0) continue;
        const BBVertex *verts = &w->vertices[sf->vert_start];
        BBAABB sb;
        sb.min = sb.max = (BBVec3){ verts[0].x, verts[0].y, verts[0].z };
        sb.valid = true;
        for (uint32_t i = 1; i < sf->vert_count; ++i) {
            if (verts[i].x < sb.min.x) sb.min.x = verts[i].x;
            if (verts[i].y < sb.min.y) sb.min.y = verts[i].y;
            if (verts[i].z < sb.min.z) sb.min.z = verts[i].z;
            if (verts[i].x > sb.max.x) sb.max.x = verts[i].x;
            if (verts[i].y > sb.max.y) sb.max.y = verts[i].y;
            if (verts[i].z > sb.max.z) sb.max.z = verts[i].z;
        }
        sf->local_aabb = sb;
        if (!box.valid) {
            box = sb;
        } else {
            if (sb.min.x < box.min.x) box.min.x = sb.min.x;
            if (sb.min.y < box.min.y) box.min.y = sb.min.y;
            if (sb.min.z < box.min.z) box.min.z = sb.min.z;
            if (sb.max.x > box.max.x) box.max.x = sb.max.x;
            if (sb.max.y > box.max.y) box.max.y = sb.max.y;
            if (sb.max.z > box.max.z) box.max.z = sb.max.z;
        }
    }
    e->local_aabb = box;
    e->aabb_dirty = false;
}

float bb_mesh_width(BBWorld *w, int32_t mesh) {
    BBEntity *e = bb_ent_get(w, mesh);
    if (!e) return 0.0f;
    if (e->aabb_dirty) bb_recompute_aabb(w, mesh);
    return e->local_aabb.valid ? (e->local_aabb.max.x - e->local_aabb.min.x) : 0.0f;
}

float bb_mesh_height(BBWorld *w, int32_t mesh) {
    BBEntity *e = bb_ent_get(w, mesh);
    if (!e) return 0.0f;
    if (e->aabb_dirty) bb_recompute_aabb(w, mesh);
    return e->local_aabb.valid ? (e->local_aabb.max.y - e->local_aabb.min.y) : 0.0f;
}

float bb_mesh_depth(BBWorld *w, int32_t mesh) {
    BBEntity *e = bb_ent_get(w, mesh);
    if (!e) return 0.0f;
    if (e->aabb_dirty) bb_recompute_aabb(w, mesh);
    return e->local_aabb.valid ? (e->local_aabb.max.z - e->local_aabb.min.z) : 0.0f;
}

/* ---------------- Sprites ---------------- */

int32_t bb_load_sprite(BBWorld *w, const char *file, int32_t tex_flags, int32_t parent) {
    int32_t s = bb_create_sprite(w, parent);
    if (s > 0 && w->tex_load_cb && file) {
        int32_t tex = w->tex_load_cb(w->tex_load_user, file, tex_flags);
        if (tex > 0) bb_entity_texture(w, s, tex, 0, 0);
    }
    return s;
}

void bb_sprite_view_mode(BBWorld *w, int32_t sprite, int32_t mode) {
    BBEntity *e = bb_ent_get(w, sprite);
    if (e) e->sprite.view_mode = mode;
}

void bb_rotate_sprite(BBWorld *w, int32_t sprite, float angle) {
    BBEntity *e = bb_ent_get(w, sprite);
    if (e) e->sprite.angle = angle;
}

void bb_scale_sprite(BBWorld *w, int32_t sprite, float sx, float sy) {
    BBEntity *e = bb_ent_get(w, sprite);
    if (e) { e->sprite.scale_x = sx; e->sprite.scale_y = sy; }
}

void bb_handle_sprite(BBWorld *w, int32_t sprite, float hx, float hy) {
    BBEntity *e = bb_ent_get(w, sprite);
    if (e) { e->sprite.handle_x = hx; e->sprite.handle_y = hy; }
}

/* ---------------- Terrain ---------------- */

int32_t bb_create_terrain(BBWorld *w, int32_t grid_size, int32_t parent) {
    if (!w || grid_size <= 0) return 0;
    if (grid_size >= BB_MAX_TERRAIN_GRID) grid_size = BB_MAX_TERRAIN_GRID - 1;

    int32_t tslot = 0;
    for (int32_t i = 1; i <= BB_MAX_TERRAINS; ++i) {
        if (!w->terrains[i].used) { tslot = i; break; }
    }
    if (tslot == 0) return 0;
    if (tslot > w->terrain_hwm) w->terrain_hwm = tslot;

    int32_t ent = bb_ent_alloc(w, BB_ENT_TERRAIN, parent);
    if (ent == 0) return 0;

    BBTerrainData *td = &w->terrains[tslot];
    memset(td, 0, sizeof(*td));
    td->used = true;
    td->entity = ent;
    td->grid_size = grid_size;
    td->detail = 2000;
    td->shading = 1;
    td->dirty_version = ++w->global_dirty_version;

    BBEntity *e = &w->entities[ent];
    e->terrain_id = tslot;
    e->local_aabb.valid = true;
    e->local_aabb.min = (BBVec3){ 0.0f, 0.0f, 0.0f };
    e->local_aabb.max = (BBVec3){ (float)grid_size, 1.0f, (float)grid_size };
    e->aabb_dirty = false;
    return ent;
}

void bb_modify_terrain(BBWorld *w, int32_t terrain, int32_t tx, int32_t tz, float height, int32_t realtime) {
    (void)realtime;
    BBEntity *e = bb_ent_get(w, terrain);
    if (!e || e->terrain_id <= 0 || e->terrain_id > BB_MAX_TERRAINS) return;
    BBTerrainData *td = &w->terrains[e->terrain_id];
    if (!td->used) return;
    if (tx < 0 || tz < 0 || tx > td->grid_size || tz > td->grid_size) return;
    int stride = td->grid_size + 1;
    td->heights[tz * stride + tx] = height;
    td->dirty_version = ++w->global_dirty_version;
    e->dirty_version = td->dirty_version;
}

float bb_terrain_height(const BBWorld *w, int32_t terrain, int32_t tx, int32_t tz) {
    const BBEntity *e = bb_ent_get_const(w, terrain);
    if (!e || e->terrain_id <= 0 || e->terrain_id > BB_MAX_TERRAINS) return 0.0f;
    const BBTerrainData *td = &w->terrains[e->terrain_id];
    if (!td->used) return 0.0f;
    if (tx < 0) tx = 0; if (tx > td->grid_size) tx = td->grid_size;
    if (tz < 0) tz = 0; if (tz > td->grid_size) tz = td->grid_size;
    return td->heights[tz * (td->grid_size + 1) + tx];
}

float bb_terrain_y(BBWorld *w, int32_t terrain, float wx, float wy, float wz) {
    BBEntity *e = bb_ent_get(w, terrain);
    if (!e || e->terrain_id <= 0 || e->terrain_id > BB_MAX_TERRAINS) return 0.0f;
    const BBTerrainData *td = &w->terrains[e->terrain_id];
    if (!td->used) return 0.0f;

    bb_ent_update_world(w, terrain);
    BBMat4 inv = bb_mat4_inverse_affine(&e->world_mat);
    BBVec3 lp = bb_mat4_mul_point(&inv, (BBVec3){ wx, wy, wz });

    float fx = lp.x, fz = lp.z;
    if (fx < 0.0f) fx = 0.0f; if (fx > (float)(td->grid_size - 1)) fx = (float)(td->grid_size - 1);
    if (fz < 0.0f) fz = 0.0f; if (fz > (float)(td->grid_size - 1)) fz = (float)(td->grid_size - 1);
    int ix = (int)floorf(fx);
    int iz = (int)floorf(fz);
    float tx = fx - (float)ix;
    float tz = fz - (float)iz;
    int stride = td->grid_size + 1;
    float h00 = td->heights[iz * stride + ix];
    float h10 = td->heights[iz * stride + ix + 1];
    float h01 = td->heights[(iz + 1) * stride + ix];
    float h11 = td->heights[(iz + 1) * stride + ix + 1];
    float h0 = h00 + (h10 - h00) * tx;
    float h1 = h01 + (h11 - h01) * tx;
    float ly = h0 + (h1 - h0) * tz;
    return bb_mat4_mul_point(&e->world_mat, (BBVec3){ lp.x, ly, lp.z }).y;
}

void bb_terrain_detail(BBWorld *w, int32_t terrain, int32_t detail, int32_t morph) {
    BBEntity *e = bb_ent_get(w, terrain);
    if (!e || e->terrain_id <= 0 || e->terrain_id > BB_MAX_TERRAINS) return;
    w->terrains[e->terrain_id].detail = detail;
    w->terrains[e->terrain_id].morph = morph;
}

void bb_terrain_shading(BBWorld *w, int32_t terrain, int32_t enable) {
    BBEntity *e = bb_ent_get(w, terrain);
    if (!e || e->terrain_id <= 0 || e->terrain_id > BB_MAX_TERRAINS) return;
    w->terrains[e->terrain_id].shading = enable;
}

/* ---------------- Asset Loading (.b3d / .3ds) ---------------- */

static bool ends_with_ci(const char *s, const char *suffix) {
    size_t sl = strlen(s), xl = strlen(suffix);
    return (sl >= xl) && (_stricmp(s + sl - xl, suffix) == 0);
}

static int32_t find_or_create_skel(BBWorld *w, const char *file, const B3DModel *bm) {
    for (int32_t i = 1; i <= w->skel_count; ++i) {
        if (w->skeletons[i].used && _stricmp(w->skeletons[i].path, file) == 0) {
            return i;
        }
    }
    if (w->skel_count >= BB_MAX_SKELETONS) return 0;
    int32_t id = ++w->skel_count;
    BBSkeletonTemplate *sk = &w->skeletons[id];
    memset(sk, 0, sizeof(*sk));
    sk->used = true;
    snprintf(sk->path, sizeof(sk->path), "%s", file);

    /* Map raw B3D node index -> compact bone index (-1 if not a bone) */
    int32_t node_to_bone[256];
    for (int i = 0; i < 256; ++i) node_to_bone[i] = -1;

    /* Record animation header + bind-pose mesh vertices + bone definitions */
    for (uint32_t i = 0; i < bm->node_count; ++i) {
        const B3DNode *n = &bm->nodes[i];
        if (n->has_anim) {
            sk->anim_frames = n->anim.frames;
            sk->anim_fps = n->anim.fps;
        }
        if (n->has_mesh && sk->base_vert_count == 0 && n->mesh.vertex_count > 0) {
            uint32_t nv = n->mesh.vertex_count < BB_MAX_SKEL_VERTS ? n->mesh.vertex_count : BB_MAX_SKEL_VERTS;
            sk->base_vert_count = nv;
            for (uint32_t v = 0; v < nv; ++v) {
                const B3DVertex *vt = &n->mesh.vertices[v];
                sk->base_pos[v]  = (BBVec3){ vt->x, vt->y, vt->z };
                sk->base_norm[v] = (BBVec3){ vt->nx, vt->ny, vt->nz };
            }
        }
        if (n->has_bone && sk->bone_count < BB_MAX_BONES) {
            int32_t bi = (int32_t)sk->bone_count++;
            if (i < 256) node_to_bone[i] = bi;
            BBBoneDef *bd = &sk->bones[bi];
            snprintf(bd->name, sizeof(bd->name), "%s", n->name);
            int32_t raw_par = n->parent_index;
            bd->parent = (raw_par >= 0 && raw_par < 256) ? node_to_bone[raw_par] : -1;
            bd->rest_pos = (BBVec3){ n->pos[0], n->pos[1], n->pos[2] };
            bd->rest_scale = (BBVec3){ n->scale[0], n->scale[1], n->scale[2] };
            /* Blitz3D B3D quaternions are stored conjugated relative to bb_mat4_from_quat_trs */
            bd->rest_rot = (BBQuat){ n->rot[0], -n->rot[1], -n->rot[2], -n->rot[3] };

            uint32_t kc = n->key_count < BB_MAX_BONE_KEYS ? n->key_count : BB_MAX_BONE_KEYS;
            bd->key_count = kc;
            for (uint32_t k = 0; k < kc; ++k) {
                bd->keys[k].frame = (float)n->keys[k].frame;
                bd->keys[k].pos = (BBVec3){ n->keys[k].pos[0], n->keys[k].pos[1], n->keys[k].pos[2] };
                bd->keys[k].rot = (BBQuat){ n->keys[k].rot[0], -n->keys[k].rot[1], -n->keys[k].rot[2], -n->keys[k].rot[3] };
                bd->keys[k].flags = n->keys[k].flags;
            }

            bd->weight_start = sk->weight_count;
            uint32_t wc = n->bone_weight_count;
            if (sk->weight_count + wc > BB_MAX_BONE_WEIGHTS) wc = BB_MAX_BONE_WEIGHTS - sk->weight_count;
            for (uint32_t wi = 0; wi < wc; ++wi) {
                sk->weights[sk->weight_count + wi].vert_id = n->bone_weights[wi].vertex_id;
                sk->weights[sk->weight_count + wi].weight = n->bone_weights[wi].weight;
            }
            bd->weight_count = wc;
            sk->weight_count += wc;
        }
    }

    /* Compute rest global & inverse bind matrices for linear-blend skinning */
    BBMat4 bind_glob[BB_MAX_BONES];
    bool computed[BB_MAX_BONES];
    memset(computed, 0, sizeof(computed));
    for (uint32_t pass = 0; pass < sk->bone_count; ++pass) {
        bool progress = false;
        for (uint32_t bi = 0; bi < sk->bone_count; ++bi) {
            if (computed[bi]) continue;
            int32_t par = sk->bones[bi].parent;
            if (par >= 0 && (uint32_t)par < sk->bone_count && !computed[par]) continue;
            BBMat4 loc = bb_mat4_from_quat_trs(sk->bones[bi].rest_pos, sk->bones[bi].rest_rot, sk->bones[bi].rest_scale);
            if (par >= 0 && (uint32_t)par < sk->bone_count) {
                bind_glob[bi] = bb_mat4_mul(&bind_glob[par], &loc);
            } else {
                bind_glob[bi] = loc;
            }
            sk->inv_bind[bi] = bb_mat4_inverse_affine(&bind_glob[bi]);
            computed[bi] = true;
            progress = true;
        }
        if (!progress) break;
    }
    return id;
}

static int32_t load_b3d_into_world(BBWorld *w, const char *file, int32_t parent, bool as_anim) {
    B3DModel bm;
    if (!b3d_load_vfs(file, &bm)) return 0;

    int32_t root = bb_create_mesh(w, parent);
    if (!root) { b3d_free(&bm); return 0; }
    bb_name_entity(w, root, file);

    /* Optionally load textures via host callback */
    int32_t tex_handles[32];
    memset(tex_handles, 0, sizeof(tex_handles));
    if (w->tex_load_cb) {
        for (uint32_t t = 0; t < bm.texture_count && t < 32; ++t) {
            if (bm.textures[t].filename[0] && vfs_exists(bm.textures[t].filename)) {
                tex_handles[t] = w->tex_load_cb(w->tex_load_user, bm.textures[t].filename, (int32_t)bm.textures[t].flags);
            }
        }
    }

    /* Populate mesh surfaces */
    for (uint32_t ni = 0; ni < bm.node_count; ++ni) {
        const B3DNode *n = &bm.nodes[ni];
        if (!n->has_mesh) continue;
        const B3DMesh *m = &n->mesh;
        int32_t sf = bb_create_surface(w, root, 0);
        if (!sf) continue;

        /* Attach brush texture if present */
        if (m->brush_id >= 0 && (uint32_t)m->brush_id < bm.brush_count) {
            const B3DBrush *bb = &bm.brushes[m->brush_id];
            if (bb->tex_id_count > 0 && bb->tex_ids[0] >= 0 && bb->tex_ids[0] < 32 && tex_handles[bb->tex_ids[0]] > 0) {
                int32_t br = bb_create_brush(w, bb->color[0] * 255.0f, bb->color[1] * 255.0f, bb->color[2] * 255.0f);
                bb_brush_texture(w, br, tex_handles[bb->tex_ids[0]], 0, 0);
                bb_paint_surface(w, sf, br);
            }
        }

        for (uint32_t vi = 0; vi < m->vertex_count; ++vi) {
            const B3DVertex *vt = &m->vertices[vi];
            int32_t idx = bb_add_vertex(w, sf, vt->x, vt->y, vt->z, vt->u[0], vt->v[0], 1.0f);
            bb_vertex_normal(w, sf, idx, vt->nx, vt->ny, vt->nz);
            bb_vertex_color(w, sf, idx, vt->r * 255.0f, vt->g * 255.0f, vt->b * 255.0f, vt->a);
        }
        for (uint32_t g = 0; g < m->tri_group_count; ++g) {
            const B3DTriGroup *tg = &m->tri_groups[g];
            for (uint32_t t = 0; t < tg->tri_count; ++t) {
                bb_add_triangle(w, sf,
                    (int32_t)tg->indices[t * 3 + 0],
                    (int32_t)tg->indices[t * 3 + 1],
                    (int32_t)tg->indices[t * 3 + 2]);
            }
        }
    }

    if (as_anim && bm.bone_node_count > 0) {
        int32_t skel_id = find_or_create_skel(w, file, &bm);
        BBEntity *re = bb_ent_get(w, root);
        if (re && skel_id > 0) {
            re->skel_id = skel_id;
            const BBSkeletonTemplate *sk = &w->skeletons[skel_id];
            re->anim_last = (int32_t)sk->anim_frames;
            /* Create child bone entities in flat pool */
            for (uint32_t bi = 0; bi < sk->bone_count; ++bi) {
                int32_t bh = bb_ent_alloc(w, BB_ENT_BONE, root);
                BBEntity *be = bb_ent_get(w, bh);
                if (be) {
                    be->bone_index = (int32_t)bi;
                    snprintf(be->name, sizeof(be->name), "%s", sk->bones[bi].name);
                    be->pos = sk->bones[bi].rest_pos;
                    be->scale = sk->bones[bi].rest_scale;
                    BBMat4 lm = bb_mat4_from_quat_trs(sk->bones[bi].rest_pos, sk->bones[bi].rest_rot, sk->bones[bi].rest_scale);
                    be->rot = bb_mat4_to_euler_deg(&lm);
                }
            }
            /* Pose mesh at initial keyframe (frame 1) if keyframes exist */
            re->anim_time = 1.0f;
            bb_world_eval_skeleton(w, root);
        }
    }

    bb_recompute_aabb(w, root);
    b3d_free(&bm);
    return root;
}

static int32_t load_3ds_into_world(BBWorld *w, const char *file, int32_t parent) {
    M3DSModel m;
    if (!mesh3ds_load_vfs(file, &m)) return 0;

    int32_t root = bb_create_mesh(w, parent);
    if (!root) { mesh3ds_free(&m); return 0; }
    bb_name_entity(w, root, file);

    for (uint32_t oi = 0; oi < m.object_count; ++oi) {
        const M3DSObject *obj = &m.objects[oi];
        int32_t sf = bb_create_surface(w, root, 0);
        if (!sf) continue;
        /* Match Blitz3D loader_3ds.cpp: 3DS is RH Z-up -> Blitz3D LH Y-up (swap Y/Z, flip V, reverse winding) */
        for (uint32_t vi = 0; vi < obj->vertex_count; ++vi) {
            const M3DSVertex *vt = &obj->vertices[vi];
            int32_t idx = bb_add_vertex(w, sf, vt->x, vt->z, vt->y, vt->u, 1.0f - vt->v, 1.0f);
            bb_vertex_normal(w, sf, idx, vt->nx, vt->nz, vt->ny);
        }
        for (uint32_t t = 0; t < obj->tri_count; ++t) {
            bb_add_triangle(w, sf,
                (int32_t)obj->indices[t * 3 + 0],
                (int32_t)obj->indices[t * 3 + 2],
                (int32_t)obj->indices[t * 3 + 1]);
        }
    }

    bb_recompute_aabb(w, root);
    mesh3ds_free(&m);
    return root;
}

int32_t bb_load_mesh(BBWorld *w, const char *file, int32_t parent) {
    if (!w || !file) return 0;
    if (ends_with_ci(file, ".b3d")) return load_b3d_into_world(w, file, parent, false);
    if (ends_with_ci(file, ".3ds")) return load_3ds_into_world(w, file, parent);
    return 0;
}

int32_t bb_load_anim_mesh(BBWorld *w, const char *file, int32_t parent) {
    if (!w || !file) return 0;
    if (ends_with_ci(file, ".b3d")) return load_b3d_into_world(w, file, parent, true);
    if (ends_with_ci(file, ".3ds")) return load_3ds_into_world(w, file, parent);
    return 0;
}

