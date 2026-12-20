#define _CRT_SECURE_NO_WARNINGS
#include "bb_collision.h"
#include "bb_mesh.h"

#include <float.h>
#include <math.h>
#include <string.h>

/* ---------------- Small Vector Helpers ---------------- */

static BBVec3 v_add(BBVec3 a, BBVec3 b) { return (BBVec3){ a.x + b.x, a.y + b.y, a.z + b.z }; }
static BBVec3 v_sub(BBVec3 a, BBVec3 b) { return (BBVec3){ a.x - b.x, a.y - b.y, a.z - b.z }; }
static BBVec3 v_scale(BBVec3 a, float s) { return (BBVec3){ a.x * s, a.y * s, a.z * s }; }
static float  v_len_sq(BBVec3 a) { return a.x * a.x + a.y * a.y + a.z * a.z; }
static float  v_len(BBVec3 a) { return sqrtf(v_len_sq(a)); }

static bool point_in_triangle(BBVec3 p, BBVec3 a, BBVec3 b, BBVec3 c) {
    BBVec3 v0 = v_sub(c, a);
    BBVec3 v1 = v_sub(b, a);
    BBVec3 v2 = v_sub(p, a);
    float d00 = bb_vec3_dot(v0, v0);
    float d01 = bb_vec3_dot(v0, v1);
    float d02 = bb_vec3_dot(v0, v2);
    float d11 = bb_vec3_dot(v1, v1);
    float d12 = bb_vec3_dot(v1, v2);
    float denom = d00 * d11 - d01 * d01;
    if (fabsf(denom) < 1e-12f) return false;
    float inv = 1.0f / denom;
    float u = (d11 * d02 - d01 * d12) * inv;
    float v = (d00 * d12 - d01 * d02) * inv;
    return (u >= -1e-4f) && (v >= -1e-4f) && (u + v <= 1.0001f);
}

static bool get_lowest_root(float a, float b, float c, float max_r, float *root) {
    float det = b * b - 4.0f * a * c;
    if (det < 0.0f || fabsf(a) < 1e-12f) return false;
    float sdet = sqrtf(det);
    float r1 = (-b - sdet) / (2.0f * a);
    float r2 = (-b + sdet) / (2.0f * a);
    if (r1 > r2) { float t = r1; r1 = r2; r2 = t; }
    if (r1 > 0.0f && r1 < max_r) { *root = r1; return true; }
    if (r2 > 0.0f && r2 < max_r) { *root = r2; return true; }
    return false;
}

/* ---------------- Swept Unit-Sphere vs Triangle (Ellipsoid Space) ---------------- */

typedef struct SweepState {
    BBVec3 base_pt;      /* ellipsoid-space origin */
    BBVec3 vel;          /* ellipsoid-space displacement */
    BBVec3 vel_norm;
    float  vel_len;
    bool   found;
    float  nearest_dist; /* in [0, vel_len] */
    float  t;            /* in [0, 1] */
    BBVec3 hit_pt;       /* ellipsoid-space contact point on triangle */
    BBVec3 hit_normal;   /* unit normal in ellipsoid space */
    int32_t entity;
    int32_t surface;
    int32_t triangle;
    int32_t type;
} SweepState;

static void check_triangle_unit_sphere(SweepState *st, BBVec3 p1, BBVec3 p2, BBVec3 p3,
                                       int32_t ent, int32_t surf, int32_t tri, int32_t ctype) {
    BBVec3 e1 = v_sub(p2, p1);
    BBVec3 e2 = v_sub(p3, p1);
    BBVec3 n = bb_vec3_normalize(bb_vec3_cross(e1, e2));
    if (v_len_sq(n) < 0.5f) return;

    float n_dot_v = bb_vec3_dot(n, st->vel);
    /* Back-face reject when moving away from or along triangle front */
    if (n_dot_v >= 0.0f) return;

    float signed_dist = bb_vec3_dot(n, v_sub(st->base_pt, p1));
    float t0, t1;
    bool embedded = false;

    if (fabsf(n_dot_v) < 1e-8f) {
        if (fabsf(signed_dist) >= 1.0f) return;
        embedded = true;
        t0 = 0.0f;
        t1 = 1.0f;
    } else {
        t0 = (1.0f - signed_dist) / n_dot_v;
        t1 = (-1.0f - signed_dist) / n_dot_v;
        if (t0 > t1) { float tmp = t0; t0 = t1; t1 = tmp; }
        if (t0 > 1.0f || t1 < 0.0f) return;
        if (t0 < 0.0f) t0 = 0.0f;
        if (t1 > 1.0f) t1 = 1.0f;
    }

    bool found_tri = false;
    float best_t = 1.0f;
    BBVec3 hit = {0,0,0};

    /* 1. Interior plane intersection */
    if (!embedded) {
        BBVec3 plane_pt = v_add(v_sub(st->base_pt, n), v_scale(st->vel, t0));
        if (point_in_triangle(plane_pt, p1, p2, p3)) {
            found_tri = true;
            best_t = t0;
            hit = plane_pt;
        }
    }

    /* 2. Vertices & edges fallback */
    if (!found_tri) {
        float a = v_len_sq(st->vel);
        BBVec3 verts[3] = { p1, p2, p3 };
        for (int i = 0; i < 3; ++i) {
            BBVec3 diff = v_sub(st->base_pt, verts[i]);
            float b = 2.0f * bb_vec3_dot(st->vel, diff);
            float c = v_len_sq(diff) - 1.0f;
            float rt;
            if (get_lowest_root(a, b, c, best_t, &rt)) {
                best_t = rt;
                found_tri = true;
                hit = verts[i];
            }
        }
        /* Edges */
        BBVec3 es[3][2] = { {p1, p2}, {p2, p3}, {p3, p1} };
        for (int i = 0; i < 3; ++i) {
            BBVec3 edge = v_sub(es[i][1], es[i][0]);
            BBVec3 base_to_v = v_sub(es[i][0], st->base_pt);
            float edge_sq = v_len_sq(edge);
            float edge_dot_v = bb_vec3_dot(edge, st->vel);
            float edge_dot_btv = bb_vec3_dot(edge, base_to_v);
            float ea = edge_sq * (-a) + edge_dot_v * edge_dot_v;
            float eb = edge_sq * (2.0f * bb_vec3_dot(st->vel, base_to_v)) - 2.0f * edge_dot_v * edge_dot_btv;
            float ec = edge_sq * (1.0f - v_len_sq(base_to_v)) + edge_dot_btv * edge_dot_btv;
            float rt;
            if (get_lowest_root(ea, eb, ec, best_t, &rt)) {
                float f = (edge_dot_v * rt - edge_dot_btv) / edge_sq;
                if (f >= 0.0f && f <= 1.0f) {
                    best_t = rt;
                    found_tri = true;
                    hit = v_add(es[i][0], v_scale(edge, f));
                }
            }
        }
    }

    if (found_tri) {
        float dist = best_t * st->vel_len;
        if (!st->found || dist < st->nearest_dist) {
            st->found = true;
            st->nearest_dist = dist;
            st->t = best_t;
            st->hit_pt = hit;
            st->hit_normal = n;
            st->entity = ent;
            st->surface = surf;
            st->triangle = tri;
            st->type = ctype;
        }
    }
}

/* ---------------- Broadphase AABB Helpers ---------------- */

static BBAABB compute_world_aabb(BBWorld *w, int32_t ent_h) {
    BBEntity *e = bb_ent_get(w, ent_h);
    BBAABB out = { {0,0,0}, {0,0,0}, false };
    if (!e) return out;
    if (e->aabb_dirty && e->kind == BB_ENT_MESH) bb_recompute_aabb(w, ent_h);
    if (!e->local_aabb.valid) return out;
    bb_ent_update_world(w, ent_h);

    BBVec3 mn = e->local_aabb.min, mx = e->local_aabb.max;
    for (int i = 0; i < 8; ++i) {
        BBVec3 c = {
            (i & 1) ? mx.x : mn.x,
            (i & 2) ? mx.y : mn.y,
            (i & 4) ? mx.z : mn.z
        };
        BBVec3 wc = bb_mat4_mul_point(&e->world_mat, c);
        if (!out.valid) { out.min = out.max = wc; out.valid = true; }
        else {
            if (wc.x < out.min.x) out.min.x = wc.x;
            if (wc.y < out.min.y) out.min.y = wc.y;
            if (wc.z < out.min.z) out.min.z = wc.z;
            if (wc.x > out.max.x) out.max.x = wc.x;
            if (wc.y > out.max.y) out.max.y = wc.y;
            if (wc.z > out.max.z) out.max.z = wc.z;
        }
    }
    return out;
}

static bool aabb_overlap(const BBAABB *a, const BBAABB *b) {
    if (!a->valid || !b->valid) return false;
    return (a->min.x <= b->max.x && a->max.x >= b->min.x) &&
           (a->min.y <= b->max.y && a->max.y >= b->min.y) &&
           (a->min.z <= b->max.z && a->max.z >= b->min.z);
}

static void sweep_against_entity(BBWorld *w, SweepState *st, BBVec3 e_rad, int32_t dst_h, const BBAABB *sweep_box) {
    BBEntity *dst = bb_ent_get(w, dst_h);
    if (!dst || !dst->visible) return;
    BBAABB dst_box = compute_world_aabb(w, dst_h);
    if (!aabb_overlap(sweep_box, &dst_box)) return;

    BBVec3 inv_r = { 1.0f / e_rad.x, 1.0f / e_rad.y, 1.0f / e_rad.z };

    if (dst->kind == BB_ENT_MESH || dst->kind == BB_ENT_SPRITE) {
        bb_ent_update_world(w, dst_h);
        for (int32_t si = 0; si < dst->surface_count; ++si) {
            int32_t sh = dst->surfaces[si];
            const BBSurface *sf = &w->surfaces[sh];
            if (!sf->used) continue;
            const BBVertex *verts = &w->vertices[sf->vert_start];
            const uint32_t *idxs = &w->indices[sf->idx_start];
            int32_t tri_n = (int32_t)(sf->idx_count / 3);
            for (int32_t t = 0; t < tri_n; ++t) {
                BBVec3 a = bb_mat4_mul_point(&dst->world_mat, (BBVec3){ verts[idxs[t*3+0]].x, verts[idxs[t*3+0]].y, verts[idxs[t*3+0]].z });
                BBVec3 b = bb_mat4_mul_point(&dst->world_mat, (BBVec3){ verts[idxs[t*3+1]].x, verts[idxs[t*3+1]].y, verts[idxs[t*3+1]].z });
                BBVec3 c = bb_mat4_mul_point(&dst->world_mat, (BBVec3){ verts[idxs[t*3+2]].x, verts[idxs[t*3+2]].y, verts[idxs[t*3+2]].z });
                a = (BBVec3){ a.x * inv_r.x, a.y * inv_r.y, a.z * inv_r.z };
                b = (BBVec3){ b.x * inv_r.x, b.y * inv_r.y, b.z * inv_r.z };
                c = (BBVec3){ c.x * inv_r.x, c.y * inv_r.y, c.z * inv_r.z };
                check_triangle_unit_sphere(st, a, b, c, dst_h, sh, t, dst->coll_type);
            }
        }
    } else if (dst->kind == BB_ENT_TERRAIN && dst->terrain_id > 0) {
        const BBTerrainData *td = &w->terrains[dst->terrain_id];
        if (!td->used) return;
        bb_ent_update_world(w, dst_h);
        BBMat4 inv_m = bb_mat4_inverse_affine(&dst->world_mat);
        BBVec3 lmin = bb_mat4_mul_point(&inv_m, sweep_box->min);
        BBVec3 lmax = bb_mat4_mul_point(&inv_m, sweep_box->max);
        int x0 = (int)floorf(lmin.x < lmax.x ? lmin.x : lmax.x) - 1;
        int x1 = (int)ceilf (lmin.x > lmax.x ? lmin.x : lmax.x) + 1;
        int z0 = (int)floorf(lmin.z < lmax.z ? lmin.z : lmax.z) - 1;
        int z1 = (int)ceilf (lmin.z > lmax.z ? lmin.z : lmax.z) + 1;
        if (x0 < 0) x0 = 0; if (x1 >= td->grid_size) x1 = td->grid_size - 1;
        if (z0 < 0) z0 = 0; if (z1 >= td->grid_size) z1 = td->grid_size - 1;
        int stride = td->grid_size + 1;

        for (int z = z0; z <= z1; ++z) {
            for (int x = x0; x <= x1; ++x) {
                BBVec3 p00 = bb_mat4_mul_point(&dst->world_mat, (BBVec3){ (float)x,     td->heights[z*stride + x],       (float)z });
                BBVec3 p10 = bb_mat4_mul_point(&dst->world_mat, (BBVec3){ (float)(x+1), td->heights[z*stride + x+1],     (float)z });
                BBVec3 p01 = bb_mat4_mul_point(&dst->world_mat, (BBVec3){ (float)x,     td->heights[(z+1)*stride + x],   (float)(z+1) });
                BBVec3 p11 = bb_mat4_mul_point(&dst->world_mat, (BBVec3){ (float)(x+1), td->heights[(z+1)*stride + x+1], (float)(z+1) });
                p00 = (BBVec3){ p00.x * inv_r.x, p00.y * inv_r.y, p00.z * inv_r.z };
                p10 = (BBVec3){ p10.x * inv_r.x, p10.y * inv_r.y, p10.z * inv_r.z };
                p01 = (BBVec3){ p01.x * inv_r.x, p01.y * inv_r.y, p01.z * inv_r.z };
                p11 = (BBVec3){ p11.x * inv_r.x, p11.y * inv_r.y, p11.z * inv_r.z };
                int32_t tid = (z * td->grid_size + x) * 2;
                check_triangle_unit_sphere(st, p00, p01, p11, dst_h, 0, tid, dst->coll_type);
                check_triangle_unit_sphere(st, p00, p11, p10, dst_h, 0, tid + 1, dst->coll_type);
            }
        }
    }
}

/* ---------------- Collision Config & UpdateWorld ---------------- */

void bb_collisions(BBWorld *w, int32_t src_type, int32_t dst_type, int32_t method, int32_t response) {
    if (!w) return;
    for (int32_t i = 0; i < w->coll_pair_count; ++i) {
        if (w->coll_pairs[i].src_type == src_type && w->coll_pairs[i].dst_type == dst_type) {
            w->coll_pairs[i].method = method;
            w->coll_pairs[i].response = response;
            return;
        }
    }
    if (w->coll_pair_count >= BB_MAX_COLLISION_PAIRS) return;
    BBCollisionPair *cp = &w->coll_pairs[w->coll_pair_count++];
    cp->used = true;
    cp->src_type = src_type;
    cp->dst_type = dst_type;
    cp->method = method;
    cp->response = response;
}

void bb_clear_collisions(BBWorld *w) {
    if (!w) return;
    memset(w->coll_pairs, 0, sizeof(w->coll_pairs));
    w->coll_pair_count = 0;
}

static void set_entity_type_rec(BBWorld *w, int32_t ent_h, int32_t ctype, int32_t rec) {
    BBEntity *e = bb_ent_get(w, ent_h);
    if (!e) return;
    int32_t prev = e->coll_type;
    e->coll_type = ctype;
    /* Blitz3D resets collision previous-position on 0 -> non-zero (teleport pattern) */
    if (prev == 0 && ctype != 0) {
        bb_ent_update_world(w, ent_h);
        e->old_world_pos = e->world_pos;
        e->reset_pending = false;
    }
    if (rec) {
        for (int32_t c = e->first_child; c > 0; c = w->entities[c].next_sibling) {
            set_entity_type_rec(w, c, ctype, 1);
        }
    }
}

void bb_entity_type(BBWorld *w, int32_t entity, int32_t coll_type, int32_t recursive) {
    set_entity_type_rec(w, entity, coll_type, recursive);
}

void bb_entity_radius(BBWorld *w, int32_t entity, float rx, float ry) {
    BBEntity *e = bb_ent_get(w, entity);
    if (!e) return;
    e->radius_x = rx > 0.0f ? rx : 1.0f;
    e->radius_y = ry > 0.0f ? ry : e->radius_x;
}

void bb_entity_box(BBWorld *w, int32_t entity, float x, float y, float z, float wd, float ht, float dp) {
    BBEntity *e = bb_ent_get(w, entity);
    if (!e) return;
    e->box_x = x; e->box_y = y; e->box_z = z;
    e->box_w = wd; e->box_h = ht; e->box_d = dp;
}

void bb_entity_pick_mode(BBWorld *w, int32_t entity, int32_t pick_geom, int32_t obscurer) {
    BBEntity *e = bb_ent_get(w, entity);
    if (!e) return;
    e->pick_mode = pick_geom;
    e->pick_obscurer = obscurer;
}

void bb_reset_entity(BBWorld *w, int32_t entity) {
    BBEntity *e = bb_ent_get(w, entity);
    if (!e) return;
    bb_ent_update_world(w, entity);
    e->old_world_pos = e->world_pos;
    e->prev_pos = e->pos;
    e->prev_rot = e->rot;
    e->prev_scale = e->scale;
    e->hit_count = 0;
    e->reset_pending = false;
}

void bb_capture_world(BBWorld *w) {
    if (!w) return;
    for (int32_t i = 1; i <= w->entity_hwm; ++i) {
        BBEntity *e = &w->entities[i];
        if (!e->used) continue;
        e->prev_pos = e->pos;
        e->prev_rot = e->rot;
        e->prev_scale = e->scale;
    }
}

void bb_update_world(BBWorld *w, float elapsed) {
    if (!w) return;

    /* 1. Advance active skeletal animations */
    for (int32_t i = 1; i <= w->entity_hwm; ++i) {
        BBEntity *e = &w->entities[i];
        if (!e->used || e->anim_mode == 0 || e->skel_id <= 0) continue;
        float len = (float)(e->anim_last > 0 ? e->anim_last : 1);
        e->anim_time += e->anim_speed * elapsed;
        if (e->anim_mode == 1) {
            while (e->anim_time >= len) e->anim_time -= len;
            while (e->anim_time < 0.0f) e->anim_time += len;
        } else if (e->anim_mode == 3) {
            if (e->anim_time >= len) { e->anim_time = len; e->anim_mode = 0; }
            if (e->anim_time < 0.0f) { e->anim_time = 0.0f; e->anim_mode = 0; }
        }
        bb_world_eval_skeleton(w, i);
    }

    /* 2. Update world transforms and clear last-frame collision hits */
    for (int32_t i = 1; i <= w->entity_hwm; ++i) {
        BBEntity *e = &w->entities[i];
        if (!e->used) continue;
        bb_ent_update_world(w, i);
        e->hit_count = 0;
        if (e->reset_pending) {
            e->old_world_pos = e->world_pos;
            e->reset_pending = false;
        }
    }

    /* 3. Resolve collision pairs deterministically in handle order */
    const float eps = 0.002f;
    for (int32_t si = 1; si <= w->entity_hwm; ++si) {
        BBEntity *src = &w->entities[si];
        /* Blitz3D UpdateWorld collides hidden entities too (e.g. hidden player collision pivots) */
        if (!src->used || src->coll_type == 0) continue;

        /* Check if this entity participates as a source in any pair */
        bool is_src = false;
        int32_t response = BB_COLL_RESP_SLIDE;
        for (int32_t p = 0; p < w->coll_pair_count; ++p) {
            if (w->coll_pairs[p].src_type == src->coll_type) {
                is_src = true;
                response = w->coll_pairs[p].response;
                break;
            }
        }
        if (!is_src) continue;

        BBVec3 disp = v_sub(src->world_pos, src->old_world_pos);
        if (!(v_len_sq(disp) >= 1e-10f)) {
            src->old_world_pos = src->world_pos;
            continue;
        }

        float rx = src->radius_x > 1e-4f ? src->radius_x : 1.0f;
        float ry = src->radius_y > 1e-4f ? src->radius_y : rx;
        BBVec3 rad = { rx, ry, rx };

        BBVec3 cur_pos = (BBVec3){ src->old_world_pos.x / rad.x, src->old_world_pos.y / rad.y, src->old_world_pos.z / rad.z };
        BBVec3 cur_vel = (BBVec3){ disp.x / rad.x, disp.y / rad.y, disp.z / rad.z };

        for (int iter = 0; iter < 5; ++iter) {
            float vlen = v_len(cur_vel);
            if (!(vlen >= 1e-6f)) break;

            SweepState st;
            memset(&st, 0, sizeof(st));
            st.base_pt = cur_pos;
            st.vel = cur_vel;
            st.vel_len = vlen;
            st.vel_norm = v_scale(cur_vel, 1.0f / vlen);

            /* World-space swept AABB */
            BBVec3 wp0 = { cur_pos.x * rad.x, cur_pos.y * rad.y, cur_pos.z * rad.z };
            BBVec3 wp1 = { (cur_pos.x + cur_vel.x) * rad.x, (cur_pos.y + cur_vel.y) * rad.y, (cur_pos.z + cur_vel.z) * rad.z };
            BBAABB swbox;
            swbox.valid = true;
            swbox.min.x = (wp0.x < wp1.x ? wp0.x : wp1.x) - rad.x - 0.1f;
            swbox.min.y = (wp0.y < wp1.y ? wp0.y : wp1.y) - rad.y - 0.1f;
            swbox.min.z = (wp0.z < wp1.z ? wp0.z : wp1.z) - rad.z - 0.1f;
            swbox.max.x = (wp0.x > wp1.x ? wp0.x : wp1.x) + rad.x + 0.1f;
            swbox.max.y = (wp0.y > wp1.y ? wp0.y : wp1.y) + rad.y + 0.1f;
            swbox.max.z = (wp0.z > wp1.z ? wp0.z : wp1.z) + rad.z + 0.1f;

            for (int32_t di = 1; di <= w->entity_hwm; ++di) {
                if (di == si) continue;
                const BBEntity *dst = &w->entities[di];
                if (!dst->used || !dst->visible || dst->coll_type == 0) continue;
                bool pair_ok = false;
                for (int32_t p = 0; p < w->coll_pair_count; ++p) {
                    if (w->coll_pairs[p].src_type == src->coll_type &&
                        w->coll_pairs[p].dst_type == dst->coll_type) {
                        pair_ok = true;
                        response = w->coll_pairs[p].response;
                        break;
                    }
                }
                if (!pair_ok) continue;
                sweep_against_entity(w, &st, rad, di, &swbox);
            }

            if (!st.found) {
                cur_pos = v_add(cur_pos, cur_vel);
                break;
            }

            /* Record collision hit in world space */
            if (src->hit_count < BB_MAX_ENTITY_COLLISIONS) {
                BBCollisionHit *hit = &src->hits[src->hit_count++];
                hit->entity = st.entity;
                hit->surface = st.surface;
                hit->triangle = st.triangle;
                hit->type = st.type;
                hit->x = st.hit_pt.x * rad.x;
                hit->y = st.hit_pt.y * rad.y;
                hit->z = st.hit_pt.z * rad.z;
                BBVec3 wn = bb_vec3_normalize((BBVec3){ st.hit_normal.x / rad.x, st.hit_normal.y / rad.y, st.hit_normal.z / rad.z });
                hit->nx = wn.x; hit->ny = wn.y; hit->nz = wn.z;
                hit->time = st.t;
            }

            BBVec3 dest = v_add(cur_pos, cur_vel);
            if (st.nearest_dist >= eps) {
                BBVec3 step = v_scale(st.vel_norm, st.nearest_dist - eps);
                cur_pos = v_add(cur_pos, step);
            }

            if (response == BB_COLL_RESP_STOP) {
                break;
            }

            /* Project remaining destination onto tangent slide plane */
            BBVec3 slide_origin = st.hit_pt;
            BBVec3 slide_normal = bb_vec3_normalize(v_sub(cur_pos, st.hit_pt));
            if (v_len_sq(slide_normal) < 0.5f) slide_normal = st.hit_normal;
            float dist_to_plane = bb_vec3_dot(slide_normal, v_sub(dest, slide_origin));
            BBVec3 new_dest = v_sub(dest, v_scale(slide_normal, dist_to_plane));
            if (response == BB_COLL_RESP_SLIDE2) {
                /* Prevent sliding down gentle slopes by keeping original Y when normal points up */
                if (st.hit_normal.y > 0.7f) new_dest.y = dest.y;
            }
            cur_vel = v_sub(new_dest, slide_origin);
            cur_pos = v_add(cur_pos, v_scale(slide_normal, eps * 0.25f));
        }

        BBVec3 final_wp = { cur_pos.x * rad.x, cur_pos.y * rad.y, cur_pos.z * rad.z };
        if (isfinite(final_wp.x) && isfinite(final_wp.y) && isfinite(final_wp.z) &&
            v_len_sq(v_sub(final_wp, src->world_pos)) > 1e-10f) {
            bb_position_entity(w, si, final_wp.x, final_wp.y, final_wp.z, 1);
            bb_ent_update_world(w, si);
        }
        src->old_world_pos = src->world_pos;
    }
}

/* ---------------- Collision Query Getters ---------------- */

int32_t bb_count_collisions(const BBWorld *w, int32_t entity) {
    const BBEntity *e = bb_ent_get_const(w, entity);
    return e ? e->hit_count : 0;
}

int32_t bb_entity_collided(const BBWorld *w, int32_t entity, int32_t type) {
    const BBEntity *e = bb_ent_get_const(w, entity);
    if (!e) return 0;
    for (int32_t i = 0; i < e->hit_count; ++i) {
        if (e->hits[i].type == type) return e->hits[i].entity;
    }
    return 0;
}

static const BBCollisionHit *get_hit(const BBWorld *w, int32_t entity, int32_t idx1) {
    const BBEntity *e = bb_ent_get_const(w, entity);
    if (!e || idx1 < 1 || idx1 > e->hit_count) return NULL;
    return &e->hits[idx1 - 1];
}

int32_t bb_collision_entity(const BBWorld *w, int32_t entity, int32_t idx)   { const BBCollisionHit *h = get_hit(w, entity, idx); return h ? h->entity : 0; }
int32_t bb_collision_surface(const BBWorld *w, int32_t entity, int32_t idx)  { const BBCollisionHit *h = get_hit(w, entity, idx); return h ? h->surface : 0; }
int32_t bb_collision_triangle(const BBWorld *w, int32_t entity, int32_t idx) { const BBCollisionHit *h = get_hit(w, entity, idx); return h ? h->triangle : 0; }
float   bb_collision_x(const BBWorld *w, int32_t entity, int32_t idx)        { const BBCollisionHit *h = get_hit(w, entity, idx); return h ? h->x : 0.0f; }
float   bb_collision_y(const BBWorld *w, int32_t entity, int32_t idx)        { const BBCollisionHit *h = get_hit(w, entity, idx); return h ? h->y : 0.0f; }
float   bb_collision_z(const BBWorld *w, int32_t entity, int32_t idx)        { const BBCollisionHit *h = get_hit(w, entity, idx); return h ? h->z : 0.0f; }
float   bb_collision_nx(const BBWorld *w, int32_t entity, int32_t idx)       { const BBCollisionHit *h = get_hit(w, entity, idx); return h ? h->nx : 0.0f; }
float   bb_collision_ny(const BBWorld *w, int32_t entity, int32_t idx)       { const BBCollisionHit *h = get_hit(w, entity, idx); return h ? h->ny : 0.0f; }
float   bb_collision_nz(const BBWorld *w, int32_t entity, int32_t idx)       { const BBCollisionHit *h = get_hit(w, entity, idx); return h ? h->nz : 0.0f; }
float   bb_collision_time(const BBWorld *w, int32_t entity, int32_t idx)     { const BBCollisionHit *h = get_hit(w, entity, idx); return h ? h->time : 0.0f; }

/* ---------------- Ray / Sphere Picking ---------------- */

static bool ray_triangle_mt(BBVec3 orig, BBVec3 dir, BBVec3 v0, BBVec3 v1, BBVec3 v2,
                            float max_t, float *out_t, BBVec3 *out_n) {
    BBVec3 e1 = v_sub(v1, v0);
    BBVec3 e2 = v_sub(v2, v0);
    BBVec3 h = bb_vec3_cross(dir, e2);
    float a = bb_vec3_dot(e1, h);
    if (fabsf(a) < 1e-8f) return false;
    float f = 1.0f / a;
    BBVec3 s = v_sub(orig, v0);
    float u = f * bb_vec3_dot(s, h);
    if (u < 0.0f || u > 1.0f) return false;
    BBVec3 q = bb_vec3_cross(s, e1);
    float v = f * bb_vec3_dot(dir, q);
    if (v < 0.0f || u + v > 1.0f) return false;
    float t = f * bb_vec3_dot(e2, q);
    if (t >= 0.0f && t <= max_t) {
        *out_t = t;
        BBVec3 n = bb_vec3_normalize(bb_vec3_cross(e1, e2));
        if (bb_vec3_dot(n, dir) > 0.0f) n = v_scale(n, -1.0f);
        *out_n = n;
        return true;
    }
    return false;
}

int32_t bb_line_pick(BBWorld *w, float x, float y, float z, float dx, float dy, float dz, float radius) {
    if (!w) return 0;
    memset(&w->pick, 0, sizeof(w->pick));

    BBVec3 orig = { x, y, z };
    BBVec3 disp = { dx, dy, dz };
    float best_t = 1.0001f;
    bool hit_any = false;

    for (int32_t i = 1; i <= w->entity_hwm; ++i) {
        BBEntity *e = &w->entities[i];
        if (!e->used || !e->visible || e->pick_mode == BB_PICK_NONE) continue;
        bb_ent_update_world(w, i);

        if (e->pick_mode == BB_PICK_SPHERE) {
            float r = e->radius_x + radius;
            BBVec3 oc = v_sub(orig, e->world_pos);
            float a = v_len_sq(disp);
            float b = 2.0f * bb_vec3_dot(oc, disp);
            float c = v_len_sq(oc) - r * r;
            float rt;
            if (get_lowest_root(a, b, c, best_t, &rt)) {
                best_t = rt;
                hit_any = true;
                BBVec3 hp = v_add(orig, v_scale(disp, rt));
                BBVec3 hn = bb_vec3_normalize(v_sub(hp, e->world_pos));
                w->pick.entity = i; w->pick.surface = 0; w->pick.triangle = 0;
                w->pick.x = hp.x; w->pick.y = hp.y; w->pick.z = hp.z;
                w->pick.nx = hn.x; w->pick.ny = hn.y; w->pick.nz = hn.z;
                w->pick.time = rt;
            }
        } else if (e->pick_mode == BB_PICK_POLYGON) {
            if (e->kind == BB_ENT_MESH || e->kind == BB_ENT_SPRITE) {
                for (int32_t si = 0; si < e->surface_count; ++si) {
                    int32_t sh = e->surfaces[si];
                    const BBSurface *sf = &w->surfaces[sh];
                    if (!sf->used) continue;
                    const BBVertex *verts = &w->vertices[sf->vert_start];
                    const uint32_t *idxs = &w->indices[sf->idx_start];
                    int32_t tn = (int32_t)(sf->idx_count / 3);
                    for (int32_t t = 0; t < tn; ++t) {
                        BBVec3 a = bb_mat4_mul_point(&e->world_mat, (BBVec3){ verts[idxs[t*3+0]].x, verts[idxs[t*3+0]].y, verts[idxs[t*3+0]].z });
                        BBVec3 b = bb_mat4_mul_point(&e->world_mat, (BBVec3){ verts[idxs[t*3+1]].x, verts[idxs[t*3+1]].y, verts[idxs[t*3+1]].z });
                        BBVec3 c = bb_mat4_mul_point(&e->world_mat, (BBVec3){ verts[idxs[t*3+2]].x, verts[idxs[t*3+2]].y, verts[idxs[t*3+2]].z });
                        float rt; BBVec3 rn;
                        if (ray_triangle_mt(orig, disp, a, b, c, best_t, &rt, &rn)) {
                            best_t = rt;
                            hit_any = true;
                            BBVec3 hp = v_add(orig, v_scale(disp, rt));
                            w->pick.entity = i; w->pick.surface = sh; w->pick.triangle = t;
                            w->pick.x = hp.x; w->pick.y = hp.y; w->pick.z = hp.z;
                            w->pick.nx = rn.x; w->pick.ny = rn.y; w->pick.nz = rn.z;
                            w->pick.time = rt;
                        }
                    }
                }
            } else if (e->kind == BB_ENT_TERRAIN && e->terrain_id > 0) {
                const BBTerrainData *td = &w->terrains[e->terrain_id];
                if (td->used) {
                    BBMat4 inv_m = bb_mat4_inverse_affine(&e->world_mat);
                    BBVec3 lo = bb_mat4_mul_point(&inv_m, orig);
                    BBVec3 ld = bb_mat4_mul_vec(&inv_m, disp);
                    int stride = td->grid_size + 1;
                    float fx0 = lo.x, fx1 = lo.x + ld.x;
                    float fz0 = lo.z, fz1 = lo.z + ld.z;
                    int x0 = (int)floorf(fx0 < fx1 ? fx0 : fx1);
                    int x1 = (int)floorf(fx0 > fx1 ? fx0 : fx1);
                    int z0 = (int)floorf(fz0 < fz1 ? fz0 : fz1);
                    int z1 = (int)floorf(fz0 > fz1 ? fz0 : fz1);
                    if (x0 < 0) x0 = 0; if (x1 >= td->grid_size) x1 = td->grid_size - 1;
                    if (z0 < 0) z0 = 0; if (z1 >= td->grid_size) z1 = td->grid_size - 1;
                    for (int gz = z0; gz <= z1; ++gz) {
                        for (int gx = x0; gx <= x1; ++gx) {
                            BBVec3 p00 = bb_mat4_mul_point(&e->world_mat, (BBVec3){ (float)gx,     td->heights[gz*stride + gx],       (float)gz });
                            BBVec3 p10 = bb_mat4_mul_point(&e->world_mat, (BBVec3){ (float)(gx+1), td->heights[gz*stride + gx+1],     (float)gz });
                            BBVec3 p01 = bb_mat4_mul_point(&e->world_mat, (BBVec3){ (float)gx,     td->heights[(gz+1)*stride + gx],   (float)(gz+1) });
                            BBVec3 p11 = bb_mat4_mul_point(&e->world_mat, (BBVec3){ (float)(gx+1), td->heights[(gz+1)*stride + gx+1], (float)(gz+1) });
                            float rt; BBVec3 rn;
                            int32_t tid = (gz * td->grid_size + gx) * 2;
                            if (ray_triangle_mt(orig, disp, p00, p01, p11, best_t, &rt, &rn)) {
                                best_t = rt; hit_any = true;
                                BBVec3 hp = v_add(orig, v_scale(disp, rt));
                                w->pick.entity = i; w->pick.surface = 0; w->pick.triangle = tid;
                                w->pick.x = hp.x; w->pick.y = hp.y; w->pick.z = hp.z;
                                w->pick.nx = rn.x; w->pick.ny = rn.y; w->pick.nz = rn.z;
                                w->pick.time = rt;
                            }
                            if (ray_triangle_mt(orig, disp, p00, p11, p10, best_t, &rt, &rn)) {
                                best_t = rt; hit_any = true;
                                BBVec3 hp = v_add(orig, v_scale(disp, rt));
                                w->pick.entity = i; w->pick.surface = 0; w->pick.triangle = tid + 1;
                                w->pick.x = hp.x; w->pick.y = hp.y; w->pick.z = hp.z;
                                w->pick.nx = rn.x; w->pick.ny = rn.y; w->pick.nz = rn.z;
                                w->pick.time = rt;
                            }
                        }
                    }
                }
            }
        }
    }
    return hit_any ? w->pick.entity : 0;
}

int32_t bb_entity_pick(BBWorld *w, int32_t entity, float range) {
    BBEntity *e = bb_ent_get(w, entity);
    if (!e) return 0;
    bb_ent_update_world(w, entity);
    BBVec3 fwd = bb_vec3_normalize(bb_mat4_mul_vec(&e->world_mat, (BBVec3){0,0,1}));
    int32_t saved_pm = e->pick_mode;
    e->pick_mode = BB_PICK_NONE;
    int32_t hit = bb_line_pick(w, e->world_pos.x, e->world_pos.y, e->world_pos.z,
                               fwd.x * range, fwd.y * range, fwd.z * range, 0.0f);
    e->pick_mode = saved_pm;
    return hit;
}

int32_t bb_camera_pick(BBWorld *w, int32_t camera, float vx, float vy) {
    BBEntity *cam = bb_ent_get(w, camera);
    if (!cam) return 0;
    bb_ent_update_world(w, camera);
    float vw = (cam->cam.vp_w > 0) ? (float)cam->cam.vp_w : 800.0f;
    float vh = (cam->cam.vp_h > 0) ? (float)cam->cam.vp_h : 600.0f;
    float nx = (vx - (float)cam->cam.vp_x) / (vw * 0.5f) - 1.0f;
    float ny = 1.0f - (vy - (float)cam->cam.vp_y) / (vh * 0.5f);
    float aspect = vw / vh;
    float zoom = (cam->cam.zoom > 1e-4f) ? cam->cam.zoom : 1.0f;
    BBVec3 ldir = bb_vec3_normalize((BBVec3){ nx / zoom, (ny / aspect) / zoom, 1.0f });
    BBVec3 wdir = bb_mat4_mul_vec(&cam->world_mat, ldir);
    float rng = cam->cam.range_far > 1.0f ? cam->cam.range_far : 1000.0f;
    return bb_line_pick(w, cam->world_pos.x, cam->world_pos.y, cam->world_pos.z,
                        wdir.x * rng, wdir.y * rng, wdir.z * rng, 0.0f);
}

float   bb_picked_x(const BBWorld *w)        { return w ? w->pick.x : 0.0f; }
float   bb_picked_y(const BBWorld *w)        { return w ? w->pick.y : 0.0f; }
float   bb_picked_z(const BBWorld *w)        { return w ? w->pick.z : 0.0f; }
float   bb_picked_nx(const BBWorld *w)       { return w ? w->pick.nx : 0.0f; }
float   bb_picked_ny(const BBWorld *w)       { return w ? w->pick.ny : 0.0f; }
float   bb_picked_nz(const BBWorld *w)       { return w ? w->pick.nz : 0.0f; }
int32_t bb_picked_entity(const BBWorld *w)   { return w ? w->pick.entity : 0; }
int32_t bb_picked_surface(const BBWorld *w)  { return w ? w->pick.surface : 0; }
int32_t bb_picked_triangle(const BBWorld *w) { return w ? w->pick.triangle : 0; }
float   bb_picked_time(const BBWorld *w)     { return w ? w->pick.time : 0.0f; }
