#define _CRT_SECURE_NO_WARNINGS
#include "bb_world.h"
#include "bb_mesh.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static const float DEG2RAD = (float)(M_PI / 180.0);
static const float RAD2DEG = (float)(180.0 / M_PI);

/* ---------------- Math Helpers ---------------- */

BBMat4 bb_mat4_identity(void) {
    BBMat4 r;
    memset(&r, 0, sizeof(r));
    r.m[0][0] = r.m[1][1] = r.m[2][2] = r.m[3][3] = 1.0f;
    return r;
}

BBMat4 bb_mat4_mul(const BBMat4 *a, const BBMat4 *b) {
    BBMat4 r;
    for (int i = 0; i < 4; ++i) {
        for (int j = 0; j < 4; ++j) {
            r.m[i][j] = a->m[i][0] * b->m[0][j] +
                        a->m[i][1] * b->m[1][j] +
                        a->m[i][2] * b->m[2][j] +
                        a->m[i][3] * b->m[3][j];
        }
    }
    return r;
}

BBVec3 bb_vec3_normalize(BBVec3 v) {
    float len = sqrtf(v.x * v.x + v.y * v.y + v.z * v.z);
    if (len > 1e-8f) {
        float inv = 1.0f / len;
        return (BBVec3){ v.x * inv, v.y * inv, v.z * inv };
    }
    return (BBVec3){ 0.0f, 0.0f, 0.0f };
}

float bb_vec3_dot(BBVec3 a, BBVec3 b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

BBVec3 bb_vec3_cross(BBVec3 a, BBVec3 b) {
    return (BBVec3){
        a.y * b.z - a.z * b.y,
        a.z * b.x - a.x * b.z,
        a.x * b.y - a.y * b.x
    };
}

/* Blitz3D left-handed Y-up Z-forward Euler order: R = Ry(yaw) * Rx(pitch) * Rz(roll) */
BBMat4 bb_mat4_from_trs(BBVec3 pos, BBVec3 rot_deg, BBVec3 scale) {
    float p = rot_deg.x * DEG2RAD;
    float y = rot_deg.y * DEG2RAD;
    float r = rot_deg.z * DEG2RAD;

    float cp = cosf(p), sp = sinf(p);
    float cy = cosf(y), sy = sinf(y);
    float cr = cosf(r), sr = sinf(r);

    BBMat4 m;
    /* Column 0 (right) scaled by scale.x */
    m.m[0][0] = (cy * cr - sy * sp * sr) * scale.x;
    m.m[1][0] = (cp * sr) * scale.x;
    m.m[2][0] = (sy * cr + cy * sp * sr) * scale.x;
    m.m[3][0] = 0.0f;

    /* Column 1 (up) scaled by scale.y */
    m.m[0][1] = (-cy * sr - sy * sp * cr) * scale.y;
    m.m[1][1] = (cp * cr) * scale.y;
    m.m[2][1] = (-sy * sr + cy * sp * cr) * scale.y;
    m.m[3][1] = 0.0f;

    /* Column 2 (forward) scaled by scale.z */
    m.m[0][2] = (-sy * cp) * scale.z;
    m.m[1][2] = (-sp) * scale.z;
    m.m[2][2] = (cy * cp) * scale.z;
    m.m[3][2] = 0.0f;

    /* Column 3 (translation) */
    m.m[0][3] = pos.x;
    m.m[1][3] = pos.y;
    m.m[2][3] = pos.z;
    m.m[3][3] = 1.0f;
    return m;
}

BBMat4 bb_mat4_from_quat_trs(BBVec3 pos, BBQuat q, BBVec3 scale) {
    float n = sqrtf(q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z);
    if (n > 1e-8f) {
        float inv = 1.0f / n;
        q.w *= inv; q.x *= inv; q.y *= inv; q.z *= inv;
    } else {
        q = (BBQuat){ 1.0f, 0.0f, 0.0f, 0.0f };
    }

    float xx = q.x * q.x, yy = q.y * q.y, zz = q.z * q.z;
    float xy = q.x * q.y, xz = q.x * q.z, yz = q.y * q.z;
    float wx = q.w * q.x, wy = q.w * q.y, wz = q.w * q.z;

    BBMat4 m;
    m.m[0][0] = (1.0f - 2.0f * (yy + zz)) * scale.x;
    m.m[1][0] = (2.0f * (xy + wz)) * scale.x;
    m.m[2][0] = (2.0f * (xz - wy)) * scale.x;
    m.m[3][0] = 0.0f;

    m.m[0][1] = (2.0f * (xy - wz)) * scale.y;
    m.m[1][1] = (1.0f - 2.0f * (xx + zz)) * scale.y;
    m.m[2][1] = (2.0f * (yz + wx)) * scale.y;
    m.m[3][1] = 0.0f;

    m.m[0][2] = (2.0f * (xz + wy)) * scale.z;
    m.m[1][2] = (2.0f * (yz - wx)) * scale.z;
    m.m[2][2] = (1.0f - 2.0f * (xx + yy)) * scale.z;
    m.m[3][2] = 0.0f;

    m.m[0][3] = pos.x;
    m.m[1][3] = pos.y;
    m.m[2][3] = pos.z;
    m.m[3][3] = 1.0f;
    return m;
}

BBMat4 bb_mat4_inverse_affine(const BBMat4 *m) {
    float a00 = m->m[0][0], a01 = m->m[0][1], a02 = m->m[0][2];
    float a10 = m->m[1][0], a11 = m->m[1][1], a12 = m->m[1][2];
    float a20 = m->m[2][0], a21 = m->m[2][1], a22 = m->m[2][2];

    float det = a00 * (a11 * a22 - a12 * a21) -
                a01 * (a10 * a22 - a12 * a20) +
                a02 * (a10 * a21 - a11 * a20);
    if (fabsf(det) < 1e-12f) {
        return bb_mat4_identity();
    }
    float inv_det = 1.0f / det;

    BBMat4 r = bb_mat4_identity();
    r.m[0][0] =  (a11 * a22 - a12 * a21) * inv_det;
    r.m[0][1] = -(a01 * a22 - a02 * a21) * inv_det;
    r.m[0][2] =  (a01 * a12 - a02 * a11) * inv_det;
    r.m[1][0] = -(a10 * a22 - a12 * a20) * inv_det;
    r.m[1][1] =  (a00 * a22 - a02 * a20) * inv_det;
    r.m[1][2] = -(a00 * a12 - a02 * a10) * inv_det;
    r.m[2][0] =  (a10 * a21 - a11 * a20) * inv_det;
    r.m[2][1] = -(a00 * a21 - a01 * a20) * inv_det;
    r.m[2][2] =  (a00 * a11 - a01 * a10) * inv_det;

    float tx = m->m[0][3], ty = m->m[1][3], tz = m->m[2][3];
    r.m[0][3] = -(r.m[0][0] * tx + r.m[0][1] * ty + r.m[0][2] * tz);
    r.m[1][3] = -(r.m[1][0] * tx + r.m[1][1] * ty + r.m[1][2] * tz);
    r.m[2][3] = -(r.m[2][0] * tx + r.m[2][1] * ty + r.m[2][2] * tz);
    return r;
}

BBVec3 bb_mat4_mul_point(const BBMat4 *m, BBVec3 p) {
    return (BBVec3){
        m->m[0][0] * p.x + m->m[0][1] * p.y + m->m[0][2] * p.z + m->m[0][3],
        m->m[1][0] * p.x + m->m[1][1] * p.y + m->m[1][2] * p.z + m->m[1][3],
        m->m[2][0] * p.x + m->m[2][1] * p.y + m->m[2][2] * p.z + m->m[2][3]
    };
}

BBVec3 bb_mat4_mul_vec(const BBMat4 *m, BBVec3 v) {
    return (BBVec3){
        m->m[0][0] * v.x + m->m[0][1] * v.y + m->m[0][2] * v.z,
        m->m[1][0] * v.x + m->m[1][1] * v.y + m->m[1][2] * v.z,
        m->m[2][0] * v.x + m->m[2][1] * v.y + m->m[2][2] * v.z
    };
}

static BBVec3 mat4_extract_scale(const BBMat4 *m) {
    float sx = sqrtf(m->m[0][0] * m->m[0][0] + m->m[1][0] * m->m[1][0] + m->m[2][0] * m->m[2][0]);
    float sy = sqrtf(m->m[0][1] * m->m[0][1] + m->m[1][1] * m->m[1][1] + m->m[2][1] * m->m[2][1]);
    float sz = sqrtf(m->m[0][2] * m->m[0][2] + m->m[1][2] * m->m[1][2] + m->m[2][2] * m->m[2][2]);
    if (sx < 1e-8f) sx = 1.0f;
    if (sy < 1e-8f) sy = 1.0f;
    if (sz < 1e-8f) sz = 1.0f;
    return (BBVec3){ sx, sy, sz };
}

BBVec3 bb_mat4_to_euler_deg(const BBMat4 *m) {
    BBVec3 s = mat4_extract_scale(m);
    float c0x = m->m[0][0] / s.x, c0y = m->m[1][0] / s.x;
    float c1x = m->m[0][1] / s.y, c1y = m->m[1][1] / s.y;
    float c2x = m->m[0][2] / s.z, c2y = m->m[1][2] / s.z, c2z = m->m[2][2] / s.z;

    float sp = -c2y;
    if (sp > 1.0f) sp = 1.0f;
    if (sp < -1.0f) sp = -1.0f;
    float pitch = asinf(sp);
    float yaw, roll;
    if (fabsf(cosf(pitch)) > 1e-5f) {
        yaw = atan2f(-c2x, c2z);
        roll = atan2f(c0y, c1y);
    } else {
        yaw = atan2f(c1x, c0x);
        roll = 0.0f;
    }
    return (BBVec3){ pitch * RAD2DEG, yaw * RAD2DEG, roll * RAD2DEG };
}

BBQuat bb_quat_slerp(BBQuat a, BBQuat b, float t) {
    float dot = a.w * b.w + a.x * b.x + a.y * b.y + a.z * b.z;
    if (dot < 0.0f) {
        b.w = -b.w; b.x = -b.x; b.y = -b.y; b.z = -b.z;
        dot = -dot;
    }
    if (dot > 0.9995f) {
        BBQuat r = {
            a.w + t * (b.w - a.w),
            a.x + t * (b.x - a.x),
            a.y + t * (b.y - a.y),
            a.z + t * (b.z - a.z)
        };
        float n = sqrtf(r.w * r.w + r.x * r.x + r.y * r.y + r.z * r.z);
        if (n > 1e-8f) {
            float inv = 1.0f / n;
            r.w *= inv; r.x *= inv; r.y *= inv; r.z *= inv;
        }
        return r;
    }
    if (dot > 1.0f) dot = 1.0f;
    float theta0 = acosf(dot);
    float theta = theta0 * t;
    float s0 = cosf(theta) - dot * sinf(theta) / sinf(theta0);
    float s1 = sinf(theta) / sinf(theta0);
    return (BBQuat){
        s0 * a.w + s1 * b.w,
        s0 * a.x + s1 * b.x,
        s0 * a.y + s1 * b.y,
        s0 * a.z + s1 * b.z
    };
}

/* ---------------- Lifecycle & Snapshot API ---------------- */

BBWorld *bb_world_create(void) {
    BBWorld *w = (BBWorld *)calloc(1, sizeof(BBWorld));
    if (!w) return NULL;
    bb_world_reset(w);
    return w;
}

void bb_world_destroy(BBWorld *w) {
    free(w);
}

void bb_world_reset(BBWorld *w) {
    if (!w) return;
    BBTextureLoadFn saved_cb = w->tex_load_cb;
    void *saved_user = w->tex_load_user;
    memset(w, 0, sizeof(*w));
    w->tex_load_cb = saved_cb;
    w->tex_load_user = saved_user;
    w->ambient_r = 128.0f;
    w->ambient_g = 128.0f;
    w->ambient_b = 128.0f;
    w->global_dirty_version = 1;
}

void bb_world_set_texture_loader(BBWorld *w, BBTextureLoadFn fn, void *user) {
    if (!w) return;
    w->tex_load_cb = fn;
    w->tex_load_user = user;
}

typedef struct BBWorldSnapHeader {
    uint32_t magic;
    int32_t entity_hwm;
    int32_t brush_hwm;
    int32_t surface_hwm;
    uint32_t vert_hwm;
    uint32_t idx_hwm;
    int32_t terrain_hwm;
    int32_t coll_pair_count;
    uint32_t global_dirty_version;
    float ambient_r, ambient_g, ambient_b;
    float tformed_x, tformed_y, tformed_z;
    BBPickResult pick;
} BBWorldSnapHeader;

#define BB_WORLD_SNAP_MAGIC 0x57424254u /* "TBBW" */

size_t bb_world_snapshot_max_size(void) {
    return sizeof(BBWorldSnapHeader) +
           sizeof(((BBWorld *)0)->entities) +
           sizeof(((BBWorld *)0)->brushes) +
           sizeof(((BBWorld *)0)->surfaces) +
           sizeof(((BBWorld *)0)->vertices) +
           sizeof(((BBWorld *)0)->indices) +
           sizeof(((BBWorld *)0)->terrains) +
           sizeof(((BBWorld *)0)->coll_pairs);
}

size_t bb_world_snapshot_size(const BBWorld *w) {
    if (!w) return 0;
    return sizeof(BBWorldSnapHeader) +
           (size_t)(w->entity_hwm + 1) * sizeof(BBEntity) +
           (size_t)(w->brush_hwm + 1) * sizeof(BBBrush) +
           (size_t)(w->surface_hwm + 1) * sizeof(BBSurface) +
           (size_t)w->vert_hwm * sizeof(BBVertex) +
           (size_t)w->idx_hwm * sizeof(uint32_t) +
           (size_t)(w->terrain_hwm + 1) * sizeof(BBTerrainData) +
           (size_t)w->coll_pair_count * sizeof(BBCollisionPair);
}

size_t bb_world_save(const BBWorld *w, void *dst, size_t cap) {
    if (!w || !dst) return 0;
    size_t need = bb_world_snapshot_size(w);
    if (cap < need) return 0;

    uint8_t *p = (uint8_t *)dst;
    BBWorldSnapHeader hdr;
    memset(&hdr, 0, sizeof(hdr));
    hdr.magic = BB_WORLD_SNAP_MAGIC;
    hdr.entity_hwm = w->entity_hwm;
    hdr.brush_hwm = w->brush_hwm;
    hdr.surface_hwm = w->surface_hwm;
    hdr.vert_hwm = w->vert_hwm;
    hdr.idx_hwm = w->idx_hwm;
    hdr.terrain_hwm = w->terrain_hwm;
    hdr.coll_pair_count = w->coll_pair_count;
    hdr.global_dirty_version = w->global_dirty_version;
    hdr.ambient_r = w->ambient_r;
    hdr.ambient_g = w->ambient_g;
    hdr.ambient_b = w->ambient_b;
    hdr.tformed_x = w->tformed_x;
    hdr.tformed_y = w->tformed_y;
    hdr.tformed_z = w->tformed_z;
    hdr.pick = w->pick;

    memcpy(p, &hdr, sizeof(hdr)); p += sizeof(hdr);

    size_t n;
    n = (size_t)(w->entity_hwm + 1) * sizeof(BBEntity);
    memcpy(p, w->entities, n); p += n;

    n = (size_t)(w->brush_hwm + 1) * sizeof(BBBrush);
    memcpy(p, w->brushes, n); p += n;

    n = (size_t)(w->surface_hwm + 1) * sizeof(BBSurface);
    memcpy(p, w->surfaces, n); p += n;

    n = (size_t)w->vert_hwm * sizeof(BBVertex);
    if (n > 0) { memcpy(p, w->vertices, n); p += n; }

    n = (size_t)w->idx_hwm * sizeof(uint32_t);
    if (n > 0) { memcpy(p, w->indices, n); p += n; }

    n = (size_t)(w->terrain_hwm + 1) * sizeof(BBTerrainData);
    memcpy(p, w->terrains, n); p += n;

    n = (size_t)w->coll_pair_count * sizeof(BBCollisionPair);
    if (n > 0) { memcpy(p, w->coll_pairs, n); p += n; }

    return (size_t)(p - (uint8_t *)dst);
}

bool bb_world_load(BBWorld *w, const void *src, size_t len) {
    if (!w || !src || len < sizeof(BBWorldSnapHeader)) return false;
    const uint8_t *p = (const uint8_t *)src;
    BBWorldSnapHeader hdr;
    memcpy(&hdr, p, sizeof(hdr)); p += sizeof(hdr);
    if (hdr.magic != BB_WORLD_SNAP_MAGIC) return false;
    if (hdr.entity_hwm < 0 || hdr.entity_hwm > BB_MAX_ENTITIES) return false;
    if (hdr.brush_hwm < 0 || hdr.brush_hwm > BB_MAX_BRUSHES) return false;
    if (hdr.surface_hwm < 0 || hdr.surface_hwm > BB_MAX_SURFACES) return false;
    if (hdr.vert_hwm > BB_MAX_VERTICES || hdr.idx_hwm > BB_MAX_INDICES) return false;
    if (hdr.terrain_hwm < 0 || hdr.terrain_hwm > BB_MAX_TERRAINS) return false;
    if (hdr.coll_pair_count < 0 || hdr.coll_pair_count > BB_MAX_COLLISION_PAIRS) return false;

    size_t n_ent = (size_t)(hdr.entity_hwm + 1) * sizeof(BBEntity);
    size_t n_br  = (size_t)(hdr.brush_hwm + 1) * sizeof(BBBrush);
    size_t n_sf  = (size_t)(hdr.surface_hwm + 1) * sizeof(BBSurface);
    size_t n_v   = (size_t)hdr.vert_hwm * sizeof(BBVertex);
    size_t n_i   = (size_t)hdr.idx_hwm * sizeof(uint32_t);
    size_t n_tr  = (size_t)(hdr.terrain_hwm + 1) * sizeof(BBTerrainData);
    size_t n_cp  = (size_t)hdr.coll_pair_count * sizeof(BBCollisionPair);
    if (sizeof(hdr) + n_ent + n_br + n_sf + n_v + n_i + n_tr + n_cp > len) return false;

    /* Clear stale slots beyond incoming high-water marks */
    if (hdr.entity_hwm < w->entity_hwm) {
        memset(&w->entities[hdr.entity_hwm + 1], 0, (size_t)(w->entity_hwm - hdr.entity_hwm) * sizeof(BBEntity));
    }
    if (hdr.brush_hwm < w->brush_hwm) {
        memset(&w->brushes[hdr.brush_hwm + 1], 0, (size_t)(w->brush_hwm - hdr.brush_hwm) * sizeof(BBBrush));
    }
    if (hdr.surface_hwm < w->surface_hwm) {
        memset(&w->surfaces[hdr.surface_hwm + 1], 0, (size_t)(w->surface_hwm - hdr.surface_hwm) * sizeof(BBSurface));
    }
    if (hdr.terrain_hwm < w->terrain_hwm) {
        memset(&w->terrains[hdr.terrain_hwm + 1], 0, (size_t)(w->terrain_hwm - hdr.terrain_hwm) * sizeof(BBTerrainData));
    }
    if (hdr.coll_pair_count < w->coll_pair_count) {
        memset(&w->coll_pairs[hdr.coll_pair_count], 0, (size_t)(w->coll_pair_count - hdr.coll_pair_count) * sizeof(BBCollisionPair));
    }

    memcpy(w->entities, p, n_ent); p += n_ent;
    memcpy(w->brushes, p, n_br); p += n_br;
    memcpy(w->surfaces, p, n_sf); p += n_sf;
    if (n_v > 0) { memcpy(w->vertices, p, n_v); p += n_v; }
    if (n_i > 0) { memcpy(w->indices, p, n_i); p += n_i; }
    memcpy(w->terrains, p, n_tr); p += n_tr;
    if (n_cp > 0) { memcpy(w->coll_pairs, p, n_cp); p += n_cp; }

    w->entity_hwm = hdr.entity_hwm;
    w->brush_hwm = hdr.brush_hwm;
    w->surface_hwm = hdr.surface_hwm;
    w->vert_hwm = hdr.vert_hwm;
    w->idx_hwm = hdr.idx_hwm;
    w->terrain_hwm = hdr.terrain_hwm;
    w->coll_pair_count = hdr.coll_pair_count;
    w->global_dirty_version = hdr.global_dirty_version + 1; /* signal renderer to refresh */
    w->ambient_r = hdr.ambient_r;
    w->ambient_g = hdr.ambient_g;
    w->ambient_b = hdr.ambient_b;
    w->tformed_x = hdr.tformed_x;
    w->tformed_y = hdr.tformed_y;
    w->tformed_z = hdr.tformed_z;
    w->pick = hdr.pick;
    return true;
}

#define BB_WORLD_SNAP_FAST_MAGIC 0x54524653u /* "SRFT" */

size_t bb_world_save_fast(const BBWorld *w, void *dst, size_t cap,
                          int32_t base_br, int32_t base_sf, uint32_t base_v,
                          uint32_t base_i, int32_t base_tr) {
    if (!w || !dst) return 0;
    if (w->brush_hwm != base_br || w->surface_hwm != base_sf ||
        w->vert_hwm != base_v || w->idx_hwm != base_i || w->terrain_hwm != base_tr) {
        return bb_world_save(w, dst, cap);
    }
    size_t n_ent = (size_t)(w->entity_hwm + 1) * sizeof(BBEntity);
    size_t n_cp  = (size_t)w->coll_pair_count * sizeof(BBCollisionPair);
    size_t need  = sizeof(BBWorldSnapHeader) + n_ent + n_cp;
    if (cap < need) return 0;

    uint8_t *p = (uint8_t *)dst;
    BBWorldSnapHeader hdr;
    memset(&hdr, 0, sizeof(hdr));
    hdr.magic = BB_WORLD_SNAP_FAST_MAGIC;
    hdr.entity_hwm = w->entity_hwm;
    hdr.coll_pair_count = w->coll_pair_count;
    hdr.global_dirty_version = w->global_dirty_version;
    hdr.ambient_r = w->ambient_r;
    hdr.ambient_g = w->ambient_g;
    hdr.ambient_b = w->ambient_b;
    hdr.tformed_x = w->tformed_x;
    hdr.tformed_y = w->tformed_y;
    hdr.tformed_z = w->tformed_z;
    hdr.pick = w->pick;

    memcpy(p, &hdr, sizeof(hdr)); p += sizeof(hdr);
    memcpy(p, w->entities, n_ent); p += n_ent;
    if (n_cp > 0) { memcpy(p, w->coll_pairs, n_cp); p += n_cp; }
    return (size_t)(p - (uint8_t *)dst);
}

bool bb_world_load_fast(BBWorld *w, const void *src, size_t len) {
    if (!w || !src || len < sizeof(BBWorldSnapHeader)) return false;
    BBWorldSnapHeader hdr;
    memcpy(&hdr, src, sizeof(hdr));
    if (hdr.magic == BB_WORLD_SNAP_MAGIC) {
        return bb_world_load(w, src, len);
    }
    if (hdr.magic != BB_WORLD_SNAP_FAST_MAGIC) return false;
    if (hdr.entity_hwm < 0 || hdr.entity_hwm > BB_MAX_ENTITIES) return false;
    if (hdr.coll_pair_count < 0 || hdr.coll_pair_count > BB_MAX_COLLISION_PAIRS) return false;

    size_t n_ent = (size_t)(hdr.entity_hwm + 1) * sizeof(BBEntity);
    size_t n_cp  = (size_t)hdr.coll_pair_count * sizeof(BBCollisionPair);
    if (sizeof(hdr) + n_ent + n_cp > len) return false;

    const uint8_t *p = (const uint8_t *)src + sizeof(hdr);
    if (hdr.entity_hwm < w->entity_hwm) {
        memset(&w->entities[hdr.entity_hwm + 1], 0,
               (size_t)(w->entity_hwm - hdr.entity_hwm) * sizeof(BBEntity));
    }
    if (hdr.coll_pair_count < w->coll_pair_count) {
        memset(&w->coll_pairs[hdr.coll_pair_count], 0,
               (size_t)(w->coll_pair_count - hdr.coll_pair_count) * sizeof(BBCollisionPair));
    }
    memcpy(w->entities, p, n_ent); p += n_ent;
    if (n_cp > 0) { memcpy(w->coll_pairs, p, n_cp); p += n_cp; }

    w->entity_hwm = hdr.entity_hwm;
    w->coll_pair_count = hdr.coll_pair_count;
    w->ambient_r = hdr.ambient_r;
    w->ambient_g = hdr.ambient_g;
    w->ambient_b = hdr.ambient_b;
    w->tformed_x = hdr.tformed_x;
    w->tformed_y = hdr.tformed_y;
    w->tformed_z = hdr.tformed_z;
    w->pick = hdr.pick;
    return true;
}

static uint32_t fnv1a_update(uint32_t h, const void *data, size_t n) {
    const uint8_t *b = (const uint8_t *)data;
    for (size_t i = 0; i < n; ++i) {
        h ^= b[i];
        h *= 16777619u;
    }
    return h;
}

uint32_t bb_world_hash(const BBWorld *w) {
    if (!w) return 0;
    uint32_t h = 2166136261u;
    h = fnv1a_update(h, &w->ambient_r, 12);
    h = fnv1a_update(h, &w->tformed_x, 12);
    h = fnv1a_update(h, &w->pick, sizeof(w->pick));
    for (int32_t i = 1; i <= w->entity_hwm; ++i) {
        const BBEntity *e = &w->entities[i];
        if (!e->used) continue;
        h = fnv1a_update(h, &i, sizeof(i));
        h = fnv1a_update(h, &e->visible, sizeof(e->visible));
        h = fnv1a_update(h, &e->kind, sizeof(e->kind));
        h = fnv1a_update(h, &e->parent, sizeof(e->parent));
        h = fnv1a_update(h, &e->pos, sizeof(e->pos));
        h = fnv1a_update(h, &e->rot, sizeof(e->rot));
        h = fnv1a_update(h, &e->scale, sizeof(e->scale));
        h = fnv1a_update(h, &e->prev_pos, sizeof(e->prev_pos));
        h = fnv1a_update(h, &e->old_world_pos, sizeof(e->old_world_pos));
        h = fnv1a_update(h, &e->coll_type, sizeof(e->coll_type));
        h = fnv1a_update(h, &e->hit_count, sizeof(e->hit_count));
        if (e->hit_count > 0) {
            h = fnv1a_update(h, e->hits, (size_t)e->hit_count * sizeof(BBCollisionHit));
        }
        h = fnv1a_update(h, &e->anim_time, sizeof(e->anim_time));
        h = fnv1a_update(h, &e->anim_mode, sizeof(e->anim_mode));
    }
    for (int32_t i = 1; i <= w->surface_hwm; ++i) {
        const BBSurface *sf = &w->surfaces[i];
        if (!sf->used) continue;
        h = fnv1a_update(h, &i, sizeof(i));
        h = fnv1a_update(h, &sf->vert_count, sizeof(sf->vert_count));
        h = fnv1a_update(h, &sf->idx_count, sizeof(sf->idx_count));
        if (sf->vert_count > 0) {
            h = fnv1a_update(h, &w->vertices[sf->vert_start], (size_t)sf->vert_count * sizeof(BBVertex));
        }
        if (sf->idx_count > 0) {
            h = fnv1a_update(h, &w->indices[sf->idx_start], (size_t)sf->idx_count * sizeof(uint32_t));
        }
    }
    for (int32_t i = 1; i <= w->terrain_hwm; ++i) {
        const BBTerrainData *t = &w->terrains[i];
        if (!t->used) continue;
        h = fnv1a_update(h, &t->grid_size, sizeof(t->grid_size));
        size_t cells = (size_t)t->grid_size * (size_t)t->grid_size;
        h = fnv1a_update(h, t->heights, cells * sizeof(float));
    }
    if (w->coll_pair_count > 0) {
        h = fnv1a_update(h, w->coll_pairs, (size_t)w->coll_pair_count * sizeof(BBCollisionPair));
    }
    return h;
}

/* ---------------- Entity Hierarchy & Transforms ---------------- */

BBEntity *bb_ent_get(BBWorld *w, int32_t handle) {
    if (!w || handle <= 0 || handle > BB_MAX_ENTITIES) return NULL;
    return w->entities[handle].used ? &w->entities[handle] : NULL;
}

const BBEntity *bb_ent_get_const(const BBWorld *w, int32_t handle) {
    if (!w || handle <= 0 || handle > BB_MAX_ENTITIES) return NULL;
    return w->entities[handle].used ? &w->entities[handle] : NULL;
}

static void detach_from_parent(BBWorld *w, int32_t handle) {
    BBEntity *e = &w->entities[handle];
    if (e->parent <= 0) return;
    BBEntity *p = bb_ent_get(w, e->parent);
    if (p) {
        if (e->prev_sibling > 0) w->entities[e->prev_sibling].next_sibling = e->next_sibling;
        else p->first_child = e->next_sibling;
        if (e->next_sibling > 0) w->entities[e->next_sibling].prev_sibling = e->prev_sibling;
    }
    e->parent = 0;
    e->prev_sibling = 0;
    e->next_sibling = 0;
}

static void attach_to_parent(BBWorld *w, int32_t handle, int32_t parent) {
    BBEntity *e = &w->entities[handle];
    if (parent <= 0 || parent == handle) return;
    BBEntity *p = bb_ent_get(w, parent);
    if (!p) return;
    e->parent = parent;
    e->next_sibling = 0;
    /* Append to tail to preserve Blitz3D FIFO GetChild(parent, 1..N) ordering */
    if (p->first_child == 0) {
        e->prev_sibling = 0;
        p->first_child = handle;
    } else {
        int32_t tail = p->first_child;
        while (w->entities[tail].next_sibling > 0) {
            tail = w->entities[tail].next_sibling;
        }
        w->entities[tail].next_sibling = handle;
        e->prev_sibling = tail;
    }
}

int32_t bb_ent_alloc(BBWorld *w, int32_t kind, int32_t parent) {
    if (!w) return 0;
    int32_t slot = 0;
    for (int32_t i = 1; i <= BB_MAX_ENTITIES; ++i) {
        if (!w->entities[i].used) { slot = i; break; }
    }
    if (slot == 0) return 0;
    if (slot > w->entity_hwm) w->entity_hwm = slot;

    BBEntity *e = &w->entities[slot];
    memset(e, 0, sizeof(*e));
    e->used = true;
    e->visible = true;
    e->kind = kind;
    e->scale = (BBVec3){ 1.0f, 1.0f, 1.0f };
    e->prev_scale = e->scale;
    e->world_mat = bb_mat4_identity();
    e->world_dirty = true;
    e->aabb_dirty = true;
    e->reset_pending = true;
    e->color_r = e->color_g = e->color_b = 255.0f;
    e->alpha = 1.0f;
    e->blend = 1;
    e->radius_x = 1.0f;
    e->dirty_version = ++w->global_dirty_version;

    if (kind == BB_ENT_CAMERA) {
        e->cam.cls_color = 1;
        e->cam.cls_zbuffer = 1;
        e->cam.range_near = 1.0f;
        e->cam.range_far = 1000.0f;
        e->cam.zoom = 1.0f;
    } else if (kind == BB_ENT_LIGHT) {
        e->light.light_type = 1;
        e->light.r = e->light.g = e->light.b = 255.0f;
        e->light.range = 1000.0f;
    } else if (kind == BB_ENT_SPRITE) {
        e->sprite.view_mode = 1;
        e->sprite.scale_x = 1.0f;
        e->sprite.scale_y = 1.0f;
    }

    if (parent > 0) attach_to_parent(w, slot, parent);
    return slot;
}

void bb_ent_mark_dirty(BBWorld *w, int32_t handle) {
    BBEntity *e = bb_ent_get(w, handle);
    if (!e || e->world_dirty) return;
    e->world_dirty = true;
    for (int32_t c = e->first_child; c > 0; c = w->entities[c].next_sibling) {
        bb_ent_mark_dirty(w, c);
    }
}

void bb_ent_update_world(BBWorld *w, int32_t handle) {
    BBEntity *e = bb_ent_get(w, handle);
    if (!e) return;
    if (!e->world_dirty) return;

    BBMat4 local = bb_mat4_from_trs(e->pos, e->rot, e->scale);
    if (e->parent > 0 && bb_ent_get(w, e->parent)) {
        bb_ent_update_world(w, e->parent);
        e->world_mat = bb_mat4_mul(&w->entities[e->parent].world_mat, &local);
    } else {
        e->world_mat = local;
    }
    e->world_pos = (BBVec3){ e->world_mat.m[0][3], e->world_mat.m[1][3], e->world_mat.m[2][3] };
    e->world_dirty = false;
}

/* ---------------- Blitz3D Entity API ---------------- */

int32_t bb_create_pivot(BBWorld *w, int32_t parent) {
    return bb_ent_alloc(w, BB_ENT_PIVOT, parent);
}

int32_t bb_create_camera(BBWorld *w, int32_t parent) {
    return bb_ent_alloc(w, BB_ENT_CAMERA, parent);
}

int32_t bb_create_light(BBWorld *w, int32_t type, int32_t parent) {
    int32_t h = bb_ent_alloc(w, BB_ENT_LIGHT, parent);
    BBEntity *e = bb_ent_get(w, h);
    if (e) e->light.light_type = type;
    return h;
}

static int32_t copy_entity_recursive(BBWorld *w, int32_t src_h, int32_t new_parent) {
    const BBEntity *src = bb_ent_get_const(w, src_h);
    if (!src) return 0;

    int32_t dst_h = bb_ent_alloc(w, src->kind, new_parent);
    if (dst_h == 0) return 0;
    BBEntity *dst = &w->entities[dst_h];

    /* Copy scalar & transform fields while keeping linkage separate */
    int32_t saved_parent = dst->parent;
    int32_t saved_prev = dst->prev_sibling;
    int32_t saved_next = dst->next_sibling;
    *dst = *src;
    dst->parent = saved_parent;
    dst->prev_sibling = saved_prev;
    dst->next_sibling = saved_next;
    dst->first_child = 0;
    dst->surface_count = 0;
    dst->hit_count = 0;
    dst->world_dirty = true;
    dst->reset_pending = true;
    dst->dirty_version = ++w->global_dirty_version;

    /* Copy surfaces if mesh/sprite */
    if (src->surface_count > 0) {
        bb_copy_surfaces_to(w, src_h, dst_h);
    }

    /* Copy children */
    for (int32_t c = src->first_child; c > 0; c = w->entities[c].next_sibling) {
        copy_entity_recursive(w, c, dst_h);
    }
    return dst_h;
}

int32_t bb_copy_entity(BBWorld *w, int32_t entity, int32_t parent) {
    return copy_entity_recursive(w, entity, parent);
}

void bb_free_entity(BBWorld *w, int32_t entity) {
    BBEntity *e = bb_ent_get(w, entity);
    if (!e) return;

    /* Free children recursively */
    int32_t c = e->first_child;
    while (c > 0) {
        int32_t next = w->entities[c].next_sibling;
        bb_free_entity(w, c);
        c = next;
    }

    detach_from_parent(w, entity);

    /* Free owned surfaces */
    for (int32_t i = 0; i < e->surface_count; ++i) {
        int32_t sh = e->surfaces[i];
        if (sh > 0 && sh <= BB_MAX_SURFACES) {
            memset(&w->surfaces[sh], 0, sizeof(BBSurface));
        }
    }
    while (w->surface_hwm > 0 && !w->surfaces[w->surface_hwm].used) {
        w->surface_hwm--;
    }
    if (w->surface_hwm == 0) {
        w->vert_hwm = 0;
        w->idx_hwm = 0;
    }
    if (e->terrain_id > 0 && e->terrain_id <= BB_MAX_TERRAINS) {
        w->terrains[e->terrain_id].used = false;
    }
    memset(e, 0, sizeof(*e));
    while (w->entity_hwm > 0 && !w->entities[w->entity_hwm].used) {
        w->entity_hwm--;
    }
}

void bb_show_entity(BBWorld *w, int32_t entity) {
    BBEntity *e = bb_ent_get(w, entity);
    if (e) { e->visible = true; e->dirty_version = ++w->global_dirty_version; }
}

void bb_hide_entity(BBWorld *w, int32_t entity) {
    BBEntity *e = bb_ent_get(w, entity);
    if (e) { e->visible = false; e->dirty_version = ++w->global_dirty_version; }
}

void bb_name_entity(BBWorld *w, int32_t entity, const char *name) {
    BBEntity *e = bb_ent_get(w, entity);
    if (!e) return;
    snprintf(e->name, sizeof(e->name), "%s", name ? name : "");
}

const char *bb_entity_name(const BBWorld *w, int32_t entity) {
    const BBEntity *e = bb_ent_get_const(w, entity);
    return e ? e->name : "";
}

void bb_entity_parent(BBWorld *w, int32_t entity, int32_t parent, int32_t keep_global) {
    BBEntity *e = bb_ent_get(w, entity);
    if (!e) return;
    BBMat4 old_world = bb_mat4_identity();
    if (keep_global) {
        bb_ent_update_world(w, entity);
        old_world = e->world_mat;
    }
    detach_from_parent(w, entity);
    if (parent > 0) attach_to_parent(w, entity, parent);
    if (keep_global) {
        if (parent > 0 && bb_ent_get(w, parent)) {
            bb_ent_update_world(w, parent);
            BBMat4 inv_p = bb_mat4_inverse_affine(&w->entities[parent].world_mat);
            BBMat4 local = bb_mat4_mul(&inv_p, &old_world);
            e->pos = (BBVec3){ local.m[0][3], local.m[1][3], local.m[2][3] };
            e->scale = mat4_extract_scale(&local);
            e->rot = bb_mat4_to_euler_deg(&local);
        } else {
            e->pos = (BBVec3){ old_world.m[0][3], old_world.m[1][3], old_world.m[2][3] };
            e->scale = mat4_extract_scale(&old_world);
            e->rot = bb_mat4_to_euler_deg(&old_world);
        }
    }
    bb_ent_mark_dirty(w, entity);
}

int32_t bb_get_parent(const BBWorld *w, int32_t entity) {
    const BBEntity *e = bb_ent_get_const(w, entity);
    return e ? e->parent : 0;
}

int32_t bb_count_children(const BBWorld *w, int32_t entity) {
    const BBEntity *e = bb_ent_get_const(w, entity);
    if (!e) return 0;
    int32_t cnt = 0;
    for (int32_t c = e->first_child; c > 0; c = w->entities[c].next_sibling) cnt++;
    return cnt;
}

int32_t bb_get_child(const BBWorld *w, int32_t entity, int32_t index) {
    const BBEntity *e = bb_ent_get_const(w, entity);
    if (!e || index < 1) return 0;
    int32_t idx = 1;
    for (int32_t c = e->first_child; c > 0; c = w->entities[c].next_sibling) {
        if (idx == index) return c;
        idx++;
    }
    return 0;
}

int32_t bb_find_child(const BBWorld *w, int32_t entity, const char *name) {
    const BBEntity *e = bb_ent_get_const(w, entity);
    if (!e || !name) return 0;
    for (int32_t c = e->first_child; c > 0; c = w->entities[c].next_sibling) {
        if (_stricmp(w->entities[c].name, name) == 0) return c;
        int32_t sub = bb_find_child(w, c, name);
        if (sub > 0) return sub;
    }
    return 0;
}

void bb_position_entity(BBWorld *w, int32_t entity, float x, float y, float z, int32_t global) {
    BBEntity *e = bb_ent_get(w, entity);
    if (!e || !isfinite(x) || !isfinite(y) || !isfinite(z)) return;
    if (global && e->parent > 0 && bb_ent_get(w, e->parent)) {
        bb_ent_update_world(w, e->parent);
        BBMat4 inv_p = bb_mat4_inverse_affine(&w->entities[e->parent].world_mat);
        e->pos = bb_mat4_mul_point(&inv_p, (BBVec3){ x, y, z });
    } else {
        e->pos = (BBVec3){ x, y, z };
    }
    bb_ent_mark_dirty(w, entity);
}

void bb_translate_entity(BBWorld *w, int32_t entity, float x, float y, float z, int32_t global) {
    BBEntity *e = bb_ent_get(w, entity);
    if (!e || !isfinite(x) || !isfinite(y) || !isfinite(z)) return;
    if (global && e->parent > 0 && bb_ent_get(w, e->parent)) {
        bb_ent_update_world(w, e->parent);
        BBMat4 inv_p = bb_mat4_inverse_affine(&w->entities[e->parent].world_mat);
        BBVec3 d = bb_mat4_mul_vec(&inv_p, (BBVec3){ x, y, z });
        e->pos.x += d.x; e->pos.y += d.y; e->pos.z += d.z;
    } else {
        e->pos.x += x; e->pos.y += y; e->pos.z += z;
    }
    bb_ent_mark_dirty(w, entity);
}

void bb_move_entity(BBWorld *w, int32_t entity, float x, float y, float z) {
    BBEntity *e = bb_ent_get(w, entity);
    if (!e || !isfinite(x) || !isfinite(y) || !isfinite(z)) return;
    BBMat4 r = bb_mat4_from_trs((BBVec3){0,0,0}, e->rot, (BBVec3){1,1,1});
    BBVec3 d = bb_mat4_mul_vec(&r, (BBVec3){ x, y, z });
    e->pos.x += d.x; e->pos.y += d.y; e->pos.z += d.z;
    bb_ent_mark_dirty(w, entity);
}

void bb_rotate_entity(BBWorld *w, int32_t entity, float pitch, float yaw, float roll, int32_t global) {
    BBEntity *e = bb_ent_get(w, entity);
    if (!e || !isfinite(pitch) || !isfinite(yaw) || !isfinite(roll)) return;
    if (global && e->parent > 0 && bb_ent_get(w, e->parent)) {
        bb_ent_update_world(w, e->parent);
        BBMat4 inv_p = bb_mat4_inverse_affine(&w->entities[e->parent].world_mat);
        BBMat4 target = bb_mat4_from_trs((BBVec3){0,0,0}, (BBVec3){ pitch, yaw, roll }, (BBVec3){1,1,1});
        BBMat4 local = bb_mat4_mul(&inv_p, &target);
        e->rot = bb_mat4_to_euler_deg(&local);
    } else {
        e->rot = (BBVec3){ pitch, yaw, roll };
    }
    bb_ent_mark_dirty(w, entity);
}

void bb_turn_entity(BBWorld *w, int32_t entity, float pitch, float yaw, float roll, int32_t global) {
    BBEntity *e = bb_ent_get(w, entity);
    if (!e) return;
    if (global) {
        bb_ent_update_world(w, entity);
        BBMat4 delta = bb_mat4_from_trs((BBVec3){0,0,0}, (BBVec3){ pitch, yaw, roll }, (BBVec3){1,1,1});
        BBMat4 nw = bb_mat4_mul(&delta, &e->world_mat);
        if (e->parent > 0 && bb_ent_get(w, e->parent)) {
            bb_ent_update_world(w, e->parent);
            BBMat4 inv_p = bb_mat4_inverse_affine(&w->entities[e->parent].world_mat);
            nw = bb_mat4_mul(&inv_p, &nw);
        }
        e->rot = bb_mat4_to_euler_deg(&nw);
    } else {
        BBMat4 cur = bb_mat4_from_trs((BBVec3){0,0,0}, e->rot, (BBVec3){1,1,1});
        BBMat4 delta = bb_mat4_from_trs((BBVec3){0,0,0}, (BBVec3){ pitch, yaw, roll }, (BBVec3){1,1,1});
        BBMat4 res = bb_mat4_mul(&cur, &delta);
        e->rot = bb_mat4_to_euler_deg(&res);
    }
    bb_ent_mark_dirty(w, entity);
}

void bb_scale_entity(BBWorld *w, int32_t entity, float sx, float sy, float sz, int32_t global) {
    BBEntity *e = bb_ent_get(w, entity);
    if (!e) return;
    if (global && e->parent > 0 && bb_ent_get(w, e->parent)) {
        bb_ent_update_world(w, e->parent);
        BBVec3 ps = mat4_extract_scale(&w->entities[e->parent].world_mat);
        e->scale = (BBVec3){ sx / ps.x, sy / ps.y, sz / ps.z };
    } else {
        e->scale = (BBVec3){ sx, sy, sz };
    }
    bb_ent_mark_dirty(w, entity);
}

void bb_point_entity(BBWorld *w, int32_t entity, int32_t target, float roll) {
    BBEntity *e = bb_ent_get(w, entity);
    BBEntity *t = bb_ent_get(w, target);
    if (!e || !t) return;
    bb_ent_update_world(w, entity);
    bb_ent_update_world(w, target);
    float dx = t->world_pos.x - e->world_pos.x;
    float dy = t->world_pos.y - e->world_pos.y;
    float dz = t->world_pos.z - e->world_pos.z;
    float horiz = sqrtf(dx * dx + dz * dz);
    float yaw = atan2f(-dx, dz) * RAD2DEG;
    float pitch = -atan2f(dy, horiz) * RAD2DEG;
    bb_rotate_entity(w, entity, pitch, yaw, roll, 1);
}

void bb_align_to_vector(BBWorld *w, int32_t entity, float vx, float vy, float vz, int32_t axis, float rate) {
    BBEntity *e = bb_ent_get(w, entity);
    if (!e || !isfinite(vx) || !isfinite(vy) || !isfinite(vz) || !isfinite(rate)) return;
    BBVec3 target = bb_vec3_normalize((BBVec3){ vx, vy, vz });
    if (!(bb_vec3_dot(target, target) >= 0.5f)) return;

    bb_ent_update_world(w, entity);
    BBMat4 rmat = e->world_mat;
    BBVec3 cur;
    int col = (axis == 1) ? 0 : (axis == 2 ? 1 : 2);
    cur = bb_vec3_normalize((BBVec3){ rmat.m[0][col], rmat.m[1][col], rmat.m[2][col] });

    if (rate < 1.0f) {
        if (rate <= 0.0f) return;
        target = bb_vec3_normalize((BBVec3){
            cur.x + (target.x - cur.x) * rate,
            cur.y + (target.y - cur.y) * rate,
            cur.z + (target.z - cur.z) * rate
        });
    }

    BBVec3 right_old = bb_vec3_normalize((BBVec3){ rmat.m[0][0], rmat.m[1][0], rmat.m[2][0] });
    BBVec3 up_old    = bb_vec3_normalize((BBVec3){ rmat.m[0][1], rmat.m[1][1], rmat.m[2][1] });
    BBVec3 fwd_old   = bb_vec3_normalize((BBVec3){ rmat.m[0][2], rmat.m[1][2], rmat.m[2][2] });
    if (!(bb_vec3_dot(right_old, right_old) >= 0.5f)) right_old = (BBVec3){1,0,0};
    if (!(bb_vec3_dot(up_old, up_old) >= 0.5f))       up_old    = (BBVec3){0,1,0};
    if (!(bb_vec3_dot(fwd_old, fwd_old) >= 0.5f))     fwd_old   = (BBVec3){0,0,1};

    BBVec3 right, up, fwd;
    if (axis == 2) {
        /* Preserve entity yaw/forward when aligning up (+Y) to ground normal */
        up = target;
        right = bb_vec3_normalize(bb_vec3_cross(up, fwd_old));
        if (!(bb_vec3_dot(right, right) >= 0.5f)) {
            fwd = bb_vec3_normalize(bb_vec3_cross(right_old, up));
            if (!(bb_vec3_dot(fwd, fwd) >= 0.5f)) fwd = (BBVec3){0,0,1};
            right = bb_vec3_normalize(bb_vec3_cross(up, fwd));
        } else {
            fwd = bb_vec3_normalize(bb_vec3_cross(right, up));
        }
    } else if (axis == 1) {
        /* Preserve entity up when aligning right (+X) */
        right = target;
        fwd = bb_vec3_normalize(bb_vec3_cross(right, up_old));
        if (!(bb_vec3_dot(fwd, fwd) >= 0.5f)) {
            up = bb_vec3_normalize(bb_vec3_cross(fwd_old, right));
            if (!(bb_vec3_dot(up, up) >= 0.5f)) up = (BBVec3){0,1,0};
            fwd = bb_vec3_normalize(bb_vec3_cross(right, up));
        } else {
            up = bb_vec3_normalize(bb_vec3_cross(fwd, right));
        }
    } else {
        /* Preserve entity up/roll when aligning forward (+Z) */
        fwd = target;
        right = bb_vec3_normalize(bb_vec3_cross(up_old, fwd));
        if (!(bb_vec3_dot(right, right) >= 0.5f)) {
            up = bb_vec3_normalize(bb_vec3_cross(fwd, right_old));
            if (!(bb_vec3_dot(up, up) >= 0.5f)) up = (BBVec3){0,1,0};
            right = bb_vec3_normalize(bb_vec3_cross(up, fwd));
        } else {
            up = bb_vec3_normalize(bb_vec3_cross(fwd, right));
        }
    }

    BBMat4 nw = bb_mat4_identity();
    nw.m[0][0] = right.x; nw.m[1][0] = right.y; nw.m[2][0] = right.z;
    nw.m[0][1] = up.x;    nw.m[1][1] = up.y;    nw.m[2][1] = up.z;
    nw.m[0][2] = fwd.x;   nw.m[1][2] = fwd.y;   nw.m[2][2] = fwd.z;
    if (e->parent > 0 && bb_ent_get(w, e->parent)) {
        bb_ent_update_world(w, e->parent);
        BBMat4 inv_p = bb_mat4_inverse_affine(&w->entities[e->parent].world_mat);
        nw = bb_mat4_mul(&inv_p, &nw);
    }
    e->rot = bb_mat4_to_euler_deg(&nw);
    bb_ent_mark_dirty(w, entity);
}

float bb_entity_x(BBWorld *w, int32_t entity, int32_t global) {
    BBEntity *e = bb_ent_get(w, entity);
    if (!e) return 0.0f;
    if (!global) return e->pos.x;
    bb_ent_update_world(w, entity);
    return e->world_pos.x;
}

float bb_entity_y(BBWorld *w, int32_t entity, int32_t global) {
    BBEntity *e = bb_ent_get(w, entity);
    if (!e) return 0.0f;
    if (!global) return e->pos.y;
    bb_ent_update_world(w, entity);
    return e->world_pos.y;
}

float bb_entity_z(BBWorld *w, int32_t entity, int32_t global) {
    BBEntity *e = bb_ent_get(w, entity);
    if (!e) return 0.0f;
    if (!global) return e->pos.z;
    bb_ent_update_world(w, entity);
    return e->world_pos.z;
}

float bb_entity_pitch(BBWorld *w, int32_t entity, int32_t global) {
    BBEntity *e = bb_ent_get(w, entity);
    if (!e) return 0.0f;
    if (!global) return e->rot.x;
    bb_ent_update_world(w, entity);
    return bb_mat4_to_euler_deg(&e->world_mat).x;
}

float bb_entity_yaw(BBWorld *w, int32_t entity, int32_t global) {
    BBEntity *e = bb_ent_get(w, entity);
    if (!e) return 0.0f;
    if (!global) return e->rot.y;
    bb_ent_update_world(w, entity);
    return bb_mat4_to_euler_deg(&e->world_mat).y;
}

float bb_entity_roll(BBWorld *w, int32_t entity, int32_t global) {
    BBEntity *e = bb_ent_get(w, entity);
    if (!e) return 0.0f;
    if (!global) return e->rot.z;
    bb_ent_update_world(w, entity);
    return bb_mat4_to_euler_deg(&e->world_mat).z;
}

void bb_tform_point(BBWorld *w, float x, float y, float z, int32_t src_ent, int32_t dst_ent) {
    if (!w) return;
    BBVec3 p = { x, y, z };
    if (src_ent > 0 && bb_ent_get(w, src_ent)) {
        bb_ent_update_world(w, src_ent);
        p = bb_mat4_mul_point(&w->entities[src_ent].world_mat, p);
    }
    if (dst_ent > 0 && bb_ent_get(w, dst_ent)) {
        bb_ent_update_world(w, dst_ent);
        BBMat4 inv = bb_mat4_inverse_affine(&w->entities[dst_ent].world_mat);
        p = bb_mat4_mul_point(&inv, p);
    }
    w->tformed_x = p.x; w->tformed_y = p.y; w->tformed_z = p.z;
}

void bb_tform_vector(BBWorld *w, float x, float y, float z, int32_t src_ent, int32_t dst_ent) {
    if (!w) return;
    BBVec3 v = { x, y, z };
    if (src_ent > 0 && bb_ent_get(w, src_ent)) {
        bb_ent_update_world(w, src_ent);
        v = bb_mat4_mul_vec(&w->entities[src_ent].world_mat, v);
    }
    if (dst_ent > 0 && bb_ent_get(w, dst_ent)) {
        bb_ent_update_world(w, dst_ent);
        BBMat4 inv = bb_mat4_inverse_affine(&w->entities[dst_ent].world_mat);
        v = bb_mat4_mul_vec(&inv, v);
    }
    w->tformed_x = v.x; w->tformed_y = v.y; w->tformed_z = v.z;
}

void bb_tform_normal(BBWorld *w, float x, float y, float z, int32_t src_ent, int32_t dst_ent) {
    bb_tform_vector(w, x, y, z, src_ent, dst_ent);
    BBVec3 n = bb_vec3_normalize((BBVec3){ w->tformed_x, w->tformed_y, w->tformed_z });
    w->tformed_x = n.x; w->tformed_y = n.y; w->tformed_z = n.z;
}

float bb_tformed_x(const BBWorld *w) { return w ? w->tformed_x : 0.0f; }
float bb_tformed_y(const BBWorld *w) { return w ? w->tformed_y : 0.0f; }
float bb_tformed_z(const BBWorld *w) { return w ? w->tformed_z : 0.0f; }

void bb_entity_color(BBWorld *w, int32_t entity, float r, float g, float b) {
    BBEntity *e = bb_ent_get(w, entity);
    if (!e) return;
    e->color_r = r; e->color_g = g; e->color_b = b;
    e->dirty_version = ++w->global_dirty_version;
}

void bb_entity_alpha(BBWorld *w, int32_t entity, float alpha) {
    BBEntity *e = bb_ent_get(w, entity);
    if (!e) return;
    e->alpha = alpha;
    e->dirty_version = ++w->global_dirty_version;
}

void bb_entity_fx(BBWorld *w, int32_t entity, int32_t fx) {
    BBEntity *e = bb_ent_get(w, entity);
    if (!e) return;
    e->fx = fx;
    e->dirty_version = ++w->global_dirty_version;
}

void bb_entity_blend(BBWorld *w, int32_t entity, int32_t blend) {
    BBEntity *e = bb_ent_get(w, entity);
    if (!e) return;
    e->blend = blend;
    e->dirty_version = ++w->global_dirty_version;
}

void bb_entity_order(BBWorld *w, int32_t entity, int32_t order) {
    BBEntity *e = bb_ent_get(w, entity);
    if (e) e->order = order;
}

void bb_entity_shininess(BBWorld *w, int32_t entity, float shininess) {
    BBEntity *e = bb_ent_get(w, entity);
    if (e) e->shininess = shininess;
}

void bb_entity_auto_fade(BBWorld *w, int32_t entity, float near_d, float far_d) {
    BBEntity *e = bb_ent_get(w, entity);
    if (!e) return;
    e->auto_fade_near = near_d;
    e->auto_fade_far = far_d;
}

void bb_entity_texture(BBWorld *w, int32_t entity, int32_t tex, int32_t frame, int32_t index) {
    BBEntity *e = bb_ent_get(w, entity);
    if (!e || index < 0 || index >= BB_MAX_TEX_SLOTS) return;
    e->tex[index] = tex;
    e->tex_frame[index] = frame;
    e->dirty_version = ++w->global_dirty_version;
}

/* ---------------- Animation ---------------- */

void bb_animate(BBWorld *w, int32_t entity, int32_t mode, float speed, int32_t seq, float transition) {
    (void)transition;
    BBEntity *e = bb_ent_get(w, entity);
    if (!e) return;
    e->anim_mode = mode;
    e->anim_speed = speed;
    e->anim_seq = seq;
    if (e->skel_id > 0 && e->skel_id <= w->skel_count) {
        const BBSkeletonTemplate *sk = &w->skeletons[e->skel_id];
        e->anim_first = 1;
        e->anim_last = (int32_t)sk->anim_frames;
        if (e->anim_time < 0.0f || e->anim_time > (float)e->anim_last) e->anim_time = 0.0f;
    }
}

void bb_set_anim_time(BBWorld *w, int32_t entity, float time, int32_t seq) {
    BBEntity *e = bb_ent_get(w, entity);
    if (!e) return;
    e->anim_time = time;
    e->anim_seq = seq;
    if (e->skel_id > 0 && e->skel_id <= w->skel_count) {
        bb_world_eval_skeleton(w, entity);
    }
}

float bb_anim_time(const BBWorld *w, int32_t entity) {
    const BBEntity *e = bb_ent_get_const(w, entity);
    return e ? e->anim_time : 0.0f;
}

int32_t bb_anim_seq(const BBWorld *w, int32_t entity) {
    const BBEntity *e = bb_ent_get_const(w, entity);
    return e ? e->anim_seq : 0;
}

int32_t bb_anim_length(const BBWorld *w, int32_t entity) {
    const BBEntity *e = bb_ent_get_const(w, entity);
    if (!e || e->skel_id <= 0 || e->skel_id > w->skel_count) return 0;
    return (int32_t)w->skeletons[e->skel_id].anim_frames;
}

int32_t bb_animating(const BBWorld *w, int32_t entity) {
    const BBEntity *e = bb_ent_get_const(w, entity);
    return (e && e->anim_mode != 0) ? 1 : 0;
}

static void eval_bone_key(const BBBoneDef *b, float time, BBVec3 *out_pos, BBQuat *out_rot) {
    if (b->key_count == 0) {
        *out_pos = b->rest_pos;
        *out_rot = b->rest_rot;
        return;
    }
    if (b->key_count == 1 || time <= b->keys[0].frame) {
        *out_pos = (b->keys[0].flags & 1) ? b->keys[0].pos : b->rest_pos;
        *out_rot = (b->keys[0].flags & 4) ? b->keys[0].rot : b->rest_rot;
        return;
    }
    if (time >= b->keys[b->key_count - 1].frame) {
        const BBBoneKey *k = &b->keys[b->key_count - 1];
        *out_pos = (k->flags & 1) ? k->pos : b->rest_pos;
        *out_rot = (k->flags & 4) ? k->rot : b->rest_rot;
        return;
    }
    for (uint32_t i = 0; i + 1 < b->key_count; ++i) {
        const BBBoneKey *k0 = &b->keys[i];
        const BBBoneKey *k1 = &b->keys[i + 1];
        if (time >= k0->frame && time <= k1->frame) {
            float span = k1->frame - k0->frame;
            float t = (span > 1e-6f) ? ((time - k0->frame) / span) : 0.0f;
            BBVec3 p0 = (k0->flags & 1) ? k0->pos : b->rest_pos;
            BBVec3 p1 = (k1->flags & 1) ? k1->pos : b->rest_pos;
            BBQuat r0 = (k0->flags & 4) ? k0->rot : b->rest_rot;
            BBQuat r1 = (k1->flags & 4) ? k1->rot : b->rest_rot;
            *out_pos = (BBVec3){
                p0.x + (p1.x - p0.x) * t,
                p0.y + (p1.y - p0.y) * t,
                p0.z + (p1.z - p0.z) * t
            };
            *out_rot = bb_quat_slerp(r0, r1, t);
            return;
        }
    }
    *out_pos = b->rest_pos;
    *out_rot = b->rest_rot;
}

static void apply_bone_pose_recursive(BBWorld *w, const BBSkeletonTemplate *sk, int32_t ent_h, float time) {
    BBEntity *e = bb_ent_get(w, ent_h);
    if (!e) return;
    if (e->kind == BB_ENT_BONE && e->bone_index >= 0 && (uint32_t)e->bone_index < sk->bone_count) {
        BBVec3 bp; BBQuat bq;
        eval_bone_key(&sk->bones[e->bone_index], time, &bp, &bq);
        BBMat4 m = bb_mat4_from_quat_trs(bp, bq, sk->bones[e->bone_index].rest_scale);
        e->pos = bp;
        e->rot = bb_mat4_to_euler_deg(&m);
        e->scale = sk->bones[e->bone_index].rest_scale;
        bb_ent_mark_dirty(w, ent_h);
    }
    for (int32_t c = e->first_child; c > 0; c = w->entities[c].next_sibling) {
        apply_bone_pose_recursive(w, sk, c, time);
    }
}

void bb_world_eval_skeleton(BBWorld *w, int32_t entity) {
    BBEntity *e = bb_ent_get(w, entity);
    if (!e || e->skel_id <= 0 || e->skel_id > w->skel_count) return;
    const BBSkeletonTemplate *sk = &w->skeletons[e->skel_id];
    apply_bone_pose_recursive(w, sk, entity, e->anim_time);

    /* Linear-blend skinning onto the root mesh's first surface */
    if (sk->base_vert_count > 0 && sk->bone_count > 0 && sk->weight_count > 0 && e->surface_count > 0) {
        int32_t sh = e->surfaces[0];
        if (sh > 0 && sh <= BB_MAX_SURFACES && w->surfaces[sh].used) {
            BBSurface *sf = &w->surfaces[sh];
            uint32_t nv = sf->vert_count < sk->base_vert_count ? sf->vert_count : sk->base_vert_count;
            if (nv > 0 && nv <= BB_MAX_SKEL_VERTS) {
                BBMat4 glob[BB_MAX_BONES];
                BBMat4 skin[BB_MAX_BONES];
                bool computed[BB_MAX_BONES];
                memset(computed, 0, sizeof(computed));

                /* Compute hierarchical bone global transforms (top-down with memoization) */
                for (uint32_t pass = 0; pass < sk->bone_count; ++pass) {
                    bool progress = false;
                    for (uint32_t bi = 0; bi < sk->bone_count; ++bi) {
                        if (computed[bi]) continue;
                        int32_t par = sk->bones[bi].parent;
                        if (par >= 0 && (uint32_t)par < sk->bone_count && !computed[par]) continue;
                        BBVec3 bp; BBQuat bq;
                        eval_bone_key(&sk->bones[bi], e->anim_time, &bp, &bq);
                        BBMat4 loc = bb_mat4_from_quat_trs(bp, bq, sk->bones[bi].rest_scale);
                        if (par >= 0 && (uint32_t)par < sk->bone_count) {
                            glob[bi] = bb_mat4_mul(&glob[par], &loc);
                        } else {
                            glob[bi] = loc;
                        }
                        skin[bi] = bb_mat4_mul(&glob[bi], &sk->inv_bind[bi]);
                        computed[bi] = true;
                        progress = true;
                    }
                    if (!progress) break;
                }

                BBVec3 acc_p[BB_MAX_SKEL_VERTS];
                BBVec3 acc_n[BB_MAX_SKEL_VERTS];
                float  acc_w[BB_MAX_SKEL_VERTS];
                memset(acc_p, 0, nv * sizeof(BBVec3));
                memset(acc_n, 0, nv * sizeof(BBVec3));
                memset(acc_w, 0, nv * sizeof(float));

                for (uint32_t bi = 0; bi < sk->bone_count; ++bi) {
                    if (!computed[bi]) continue;
                    const BBBoneDef *bd = &sk->bones[bi];
                    const BBMat4 *sm = &skin[bi];
                    for (uint32_t wi = 0; wi < bd->weight_count; ++wi) {
                        const BBBoneWeight *bw = &sk->weights[bd->weight_start + wi];
                        uint32_t vid = bw->vert_id;
                        float wt = bw->weight;
                        if (vid >= nv || wt <= 0.0f) continue;
                        BBVec3 tp = bb_mat4_mul_point(sm, sk->base_pos[vid]);
                        BBVec3 tn = bb_mat4_mul_vec(sm, sk->base_norm[vid]);
                        acc_p[vid].x += tp.x * wt;
                        acc_p[vid].y += tp.y * wt;
                        acc_p[vid].z += tp.z * wt;
                        acc_n[vid].x += tn.x * wt;
                        acc_n[vid].y += tn.y * wt;
                        acc_n[vid].z += tn.z * wt;
                        acc_w[vid]   += wt;
                    }
                }

                BBVertex *verts = &w->vertices[sf->vert_start];
                for (uint32_t v = 0; v < nv; ++v) {
                    if (acc_w[v] > 1e-6f) {
                        float iw = 1.0f / acc_w[v];
                        verts[v].x = acc_p[v].x * iw;
                        verts[v].y = acc_p[v].y * iw;
                        verts[v].z = acc_p[v].z * iw;
                        BBVec3 nn = bb_vec3_normalize(acc_n[v]);
                        if (bb_vec3_dot(nn, nn) > 0.5f) {
                            verts[v].nx = nn.x;
                            verts[v].ny = nn.y;
                            verts[v].nz = nn.z;
                        }
                    } else {
                        verts[v].x = sk->base_pos[v].x;
                        verts[v].y = sk->base_pos[v].y;
                        verts[v].z = sk->base_pos[v].z;
                        verts[v].nx = sk->base_norm[v].x;
                        verts[v].ny = sk->base_norm[v].y;
                        verts[v].nz = sk->base_norm[v].z;
                    }
                }
                sf->dirty_version = ++w->global_dirty_version;
                e->aabb_dirty = true;
            }
        }
    }

    e->dirty_version = ++w->global_dirty_version;
}

/* ---------------- Camera ---------------- */

void bb_camera_cls_color(BBWorld *w, int32_t cam, float r, float g, float b) {
    BBEntity *e = bb_ent_get(w, cam);
    if (e) { e->cam.cls_r = r; e->cam.cls_g = g; e->cam.cls_b = b; }
}

void bb_camera_cls_mode(BBWorld *w, int32_t cam, int32_t cls_color, int32_t cls_zbuf) {
    BBEntity *e = bb_ent_get(w, cam);
    if (e) { e->cam.cls_color = cls_color; e->cam.cls_zbuffer = cls_zbuf; }
}

void bb_camera_fog_color(BBWorld *w, int32_t cam, float r, float g, float b) {
    BBEntity *e = bb_ent_get(w, cam);
    if (e) { e->cam.fog_r = r; e->cam.fog_g = g; e->cam.fog_b = b; }
}

void bb_camera_fog_mode(BBWorld *w, int32_t cam, int32_t mode) {
    BBEntity *e = bb_ent_get(w, cam);
    if (e) e->cam.fog_mode = mode;
}

void bb_camera_fog_range(BBWorld *w, int32_t cam, float near_d, float far_d) {
    BBEntity *e = bb_ent_get(w, cam);
    if (e) { e->cam.fog_near = near_d; e->cam.fog_far = far_d; }
}

void bb_camera_range(BBWorld *w, int32_t cam, float near_d, float far_d) {
    BBEntity *e = bb_ent_get(w, cam);
    if (e) { e->cam.range_near = near_d; e->cam.range_far = far_d; }
}

void bb_camera_viewport(BBWorld *w, int32_t cam, int32_t x, int32_t y, int32_t wd, int32_t ht) {
    BBEntity *e = bb_ent_get(w, cam);
    if (e) { e->cam.vp_x = x; e->cam.vp_y = y; e->cam.vp_w = wd; e->cam.vp_h = ht; }
}

void bb_camera_zoom(BBWorld *w, int32_t cam, float zoom) {
    BBEntity *e = bb_ent_get(w, cam);
    if (e) e->cam.zoom = zoom;
}

/* ---------------- Light ---------------- */

void bb_ambient_light(BBWorld *w, float r, float g, float b) {
    if (!w) return;
    w->ambient_r = r; w->ambient_g = g; w->ambient_b = b;
}

void bb_light_color(BBWorld *w, int32_t light, float r, float g, float b) {
    BBEntity *e = bb_ent_get(w, light);
    if (e) { e->light.r = r; e->light.g = g; e->light.b = b; }
}

void bb_light_range(BBWorld *w, int32_t light, float range) {
    BBEntity *e = bb_ent_get(w, light);
    if (e) e->light.range = range;
}
