#ifndef BB_WORLD_H
#define BB_WORLD_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- Pool Capacities (fixed integer handles, zero raw pointers in state) ---- */
#define BB_MAX_ENTITIES          4096
#define BB_MAX_BRUSHES           512
#define BB_MAX_SURFACES          4096
#define BB_MAX_VERTICES          262144
#define BB_MAX_INDICES           786432
#define BB_MAX_TERRAINS          8
#define BB_MAX_TERRAIN_GRID      257
#define BB_MAX_TERRAIN_CELLS     (BB_MAX_TERRAIN_GRID * BB_MAX_TERRAIN_GRID)
#define BB_MAX_TEX_SLOTS         8
#define BB_MAX_COLLISION_PAIRS   64
#define BB_MAX_ENTITY_COLLISIONS 16
#define BB_MAX_SKELETONS         16
#define BB_MAX_BONES             64
#define BB_MAX_BONE_KEYS         16
#define BB_MAX_BONE_WEIGHTS      1024
#define BB_MAX_SKEL_VERTS        1024
#define BB_MAX_ANIM_SEQS         8
#define BB_MAX_NAME_LEN          64
#define BB_MAX_SURF_PER_MESH     16

/* Entity kinds */
enum {
    BB_ENT_NONE    = 0,
    BB_ENT_PIVOT   = 1,
    BB_ENT_MESH    = 2,
    BB_ENT_CAMERA  = 3,
    BB_ENT_LIGHT   = 4,
    BB_ENT_SPRITE  = 5,
    BB_ENT_TERRAIN = 6,
    BB_ENT_BONE    = 7
};

/* Collision methods/responses (Blitz3D constants) */
enum {
    BB_COLL_METHOD_SPHERE  = 1,
    BB_COLL_METHOD_POLYGON = 2,
    BB_COLL_METHOD_BOX     = 3,

    BB_COLL_RESP_STOP      = 1,
    BB_COLL_RESP_SLIDE     = 2,
    BB_COLL_RESP_SLIDE2    = 3
};

/* Pick modes */
enum {
    BB_PICK_NONE    = 0,
    BB_PICK_SPHERE  = 1,
    BB_PICK_POLYGON = 2,
    BB_PICK_BOX     = 3
};

/* Basic math types */
typedef struct BBVec3 {
    float x, y, z;
} BBVec3;

typedef struct BBQuat {
    float w, x, y, z; /* Blitz3D order: scalar w first */
} BBQuat;

/* Row-major 4x4 matrix with translation in m[3][0..2] (row-vector v * M) or
 * column-vector M * v — we standardize on column-vector M * v, translation in m[0..2][3]. */
typedef struct BBMat4 {
    float m[4][4];
} BBMat4;

typedef struct BBAABB {
    BBVec3 min;
    BBVec3 max;
    bool valid;
} BBAABB;

/* Procedural geometry types */
typedef struct BBVertex {
    float x, y, z;
    float nx, ny, nz;
    float r, g, b, a; /* 0..255 in Blitz3D VertexColor convention */
    float u[2];
    float v[2];
    float w[2];
} BBVertex;

typedef struct BBBrush {
    bool used;
    float r, g, b;     /* 0..255 */
    float alpha;       /* 0..1 */
    float shininess;
    int32_t blend;
    int32_t fx;
    int32_t tex[BB_MAX_TEX_SLOTS];
    int32_t tex_frame[BB_MAX_TEX_SLOTS];
    uint32_t dirty_version;
} BBBrush;

typedef struct BBSurface {
    bool used;
    int32_t entity;     /* owning entity handle */
    int32_t brush;      /* optional brush handle (0 = none; may be freed afterward) */
    /* Copied-by-value brush state (Blitz3D surfaces survive FreeBrush!) */
    bool has_brush;
    float brush_r, brush_g, brush_b; /* 0..255 */
    float brush_alpha;               /* 0..1 */
    float brush_shininess;
    int32_t brush_blend;
    int32_t brush_fx;
    int32_t brush_tex[BB_MAX_TEX_SLOTS];
    int32_t brush_tex_frame[BB_MAX_TEX_SLOTS];
    uint32_t vert_start;
    uint32_t vert_count;
    uint32_t vert_cap;
    uint32_t idx_start;
    uint32_t idx_count; /* multiple of 3 */
    uint32_t idx_cap;
    BBAABB local_aabb;
    uint32_t dirty_version;
} BBSurface;

typedef struct BBTerrainData {
    bool used;
    int32_t entity;
    int32_t grid_size;  /* e.g. 256 -> (grid_size + 1)^2 vertices or grid_size^2 cells */
    int32_t detail;
    int32_t morph;
    int32_t shading;
    float heights[BB_MAX_TERRAIN_CELLS]; /* row-major z * stride + x, normalized [0,1] */
    uint32_t dirty_version;
} BBTerrainData;

/* Collision record stored per entity after UpdateWorld */
typedef struct BBCollisionHit {
    int32_t entity;     /* collider entity handle */
    int32_t surface;    /* collider surface handle */
    int32_t triangle;   /* triangle index */
    int32_t type;       /* collider entity_type */
    float x, y, z;
    float nx, ny, nz;
    float time;
} BBCollisionHit;

typedef struct BBCollisionPair {
    bool used;
    int32_t src_type;
    int32_t dst_type;
    int32_t method;
    int32_t response;
} BBCollisionPair;

/* Camera / Light / Sprite properties */
typedef struct BBCameraProps {
    float cls_r, cls_g, cls_b;
    int32_t cls_color, cls_zbuffer;
    float fog_r, fog_g, fog_b;
    int32_t fog_mode;
    float fog_near, fog_far;
    float range_near, range_far;
    int32_t vp_x, vp_y, vp_w, vp_h;
    float zoom;
} BBCameraProps;

typedef struct BBLightProps {
    int32_t light_type; /* 1=dir, 2=point, 3=spot */
    float r, g, b;
    float range;
} BBLightProps;

typedef struct BBSpriteProps {
    int32_t view_mode;  /* 1..4 */
    float angle;
    float scale_x, scale_y;
    float handle_x, handle_y;
} BBSpriteProps;

/* Entity record — flat, fixed-size, zero host pointers */
typedef struct BBEntity {
    bool used;
    bool visible;
    int32_t kind;
    char name[BB_MAX_NAME_LEN];

    /* Hierarchy (1-based handle, 0 = none) */
    int32_t parent;
    int32_t first_child;
    int32_t next_sibling;
    int32_t prev_sibling;

    /* Local transform */
    BBVec3 pos;
    BBVec3 rot;        /* pitch(x), yaw(y), roll(z) in degrees */
    BBVec3 scale;

    /* Previous/captured local transform (for CaptureWorld + RenderWorld tween) */
    BBVec3 prev_pos;
    BBVec3 prev_rot;
    BBVec3 prev_scale;

    /* World-space transform cache */
    BBMat4 world_mat;
    BBVec3 world_pos;
    bool world_dirty;

    /* Previous world position (for swept ellipsoid collision delta) */
    BBVec3 old_world_pos;
    bool reset_pending;

    /* Appearance */
    float color_r, color_g, color_b; /* 0..255 */
    float alpha;
    float shininess;
    int32_t blend;
    int32_t fx;
    int32_t order;
    int32_t tex[BB_MAX_TEX_SLOTS];
    int32_t tex_frame[BB_MAX_TEX_SLOTS];
    float auto_fade_near, auto_fade_far;

    /* Mesh / Terrain payload */
    int32_t surfaces[BB_MAX_SURF_PER_MESH];
    int32_t surface_count;
    int32_t terrain_id;     /* 1-based index into terrains[], 0 = none */
    BBAABB local_aabb;
    bool aabb_dirty;
    uint32_t dirty_version;

    /* Animation state */
    int32_t skel_id;        /* 1-based immutable skeleton template ID */
    int32_t bone_index;     /* if kind == BB_ENT_BONE */
    int32_t anim_mode;      /* 0=stop, 1=loop, 2=pingpong, 3=oneshot */
    int32_t anim_seq;
    float anim_time;
    float anim_speed;
    int32_t anim_first;
    int32_t anim_last;

    /* Collision / picking */
    int32_t coll_type;
    float radius_x, radius_y;
    float box_x, box_y, box_z, box_w, box_h, box_d;
    int32_t pick_mode;
    int32_t pick_obscurer;
    BBCollisionHit hits[BB_MAX_ENTITY_COLLISIONS];
    int32_t hit_count;

    /* Type-specific properties */
    BBCameraProps cam;
    BBLightProps light;
    BBSpriteProps sprite;
} BBEntity;

/* Immutable skeletal animation template loaded from .b3d (not in rollback snapshot) */
typedef struct BBBoneKey {
    float frame;
    BBVec3 pos;
    BBQuat rot;
    uint32_t flags;
} BBBoneKey;

typedef struct BBBoneWeight {
    uint32_t vert_id;
    float weight;
} BBBoneWeight;

typedef struct BBBoneDef {
    char name[BB_MAX_NAME_LEN];
    int32_t parent;
    BBVec3 rest_pos;
    BBVec3 rest_scale;
    BBQuat rest_rot;
    BBBoneKey keys[BB_MAX_BONE_KEYS];
    uint32_t key_count;
    uint32_t weight_start;
    uint32_t weight_count;
} BBBoneDef;

typedef struct BBSkeletonTemplate {
    bool used;
    char path[260];
    uint32_t anim_frames;
    float anim_fps;
    uint32_t bone_count;
    BBBoneDef bones[BB_MAX_BONES];
    BBMat4 inv_bind[BB_MAX_BONES];
    uint32_t weight_count;
    BBBoneWeight weights[BB_MAX_BONE_WEIGHTS];
    /* Base bind-pose vertices cached for CPU linear-blend skinning */
    uint32_t base_vert_count;
    BBVec3 base_pos[BB_MAX_SKEL_VERTS];
    BBVec3 base_norm[BB_MAX_SKEL_VERTS];
} BBSkeletonTemplate;

/* Pick & TForm global state */
typedef struct BBPickResult {
    int32_t entity;
    int32_t surface;
    int32_t triangle;
    float x, y, z;
    float nx, ny, nz;
    float time;
} BBPickResult;

/* Optional texture-load callback so world can bind LoadSprite/LoadAnimMesh textures
 * through gfx-d3d11 without hard-linking it. */
typedef int32_t (*BBTextureLoadFn)(void *user, const char *path, int32_t flags);

/* Main world container — flat integer handles, zero raw pointers inside serialized state */
typedef struct BBWorld {
    /* High-water marks (1-based indexing for entities/brushes/surfaces/terrains) */
    int32_t entity_hwm;
    int32_t brush_hwm;
    int32_t surface_hwm;
    uint32_t vert_hwm;
    uint32_t idx_hwm;
    int32_t terrain_hwm;
    int32_t coll_pair_count;
    int32_t skel_count;

    uint32_t global_dirty_version;

    /* Ambient lighting */
    float ambient_r, ambient_g, ambient_b;

    /* TForm result registers */
    float tformed_x, tformed_y, tformed_z;

    /* Last LinePick / EntityPick / CameraPick result */
    BBPickResult pick;

    /* Simulation-owned pools (included in rollback snapshot!) */
    BBEntity entities[BB_MAX_ENTITIES + 1];
    BBBrush brushes[BB_MAX_BRUSHES + 1];
    BBSurface surfaces[BB_MAX_SURFACES + 1];
    BBVertex vertices[BB_MAX_VERTICES];
    uint32_t indices[BB_MAX_INDICES];
    BBTerrainData terrains[BB_MAX_TERRAINS + 1];
    BBCollisionPair coll_pairs[BB_MAX_COLLISION_PAIRS];

    /* Immutable loaded skeleton templates (outside rollback snapshot) */
    BBSkeletonTemplate skeletons[BB_MAX_SKELETONS + 1];

    /* Host callbacks (outside rollback snapshot) */
    BBTextureLoadFn tex_load_cb;
    void *tex_load_user;
} BBWorld;

/* ---- Lifecycle & Rollback Snapshot API ---- */
BBWorld *bb_world_create(void);
void bb_world_destroy(BBWorld *w);
void bb_world_reset(BBWorld *w);
void bb_world_set_active(BBWorld *w);
BBWorld *bb_world_get_active(void);
void bb_world_set_texture_loader(BBWorld *w, BBTextureLoadFn fn, void *user);

/* Exact serialized size of current high-water snapshot (always <= bb_world_snapshot_max_size). */
size_t bb_world_snapshot_max_size(void);
size_t bb_world_snapshot_size(const BBWorld *w);
size_t bb_world_save(const BBWorld *w, void *dst, size_t cap);
bool bb_world_load(BBWorld *w, const void *src, size_t len);
/* Fast dynamic-only snapshot (entities + collision pairs + pick) when the 5
 * static geometry HWMs match the baseline; otherwise writes full snapshot. */
size_t bb_world_save_fast(const BBWorld *w, void *dst, size_t cap,
                          int32_t base_br, int32_t base_sf, uint32_t base_v,
                          uint32_t base_i, int32_t base_tr);
bool bb_world_load_fast(BBWorld *w, const void *src, size_t len);
uint32_t bb_world_hash(const BBWorld *w);

/* ---- Math Helpers (Blitz3D Left-Handed Y-up Z-forward) ---- */
BBMat4 bb_mat4_identity(void);
BBMat4 bb_mat4_mul(const BBMat4 *a, const BBMat4 *b);
BBMat4 bb_mat4_from_trs(BBVec3 pos, BBVec3 rot_deg, BBVec3 scale);
BBMat4 bb_mat4_from_quat_trs(BBVec3 pos, BBQuat q, BBVec3 scale);
BBMat4 bb_mat4_inverse_affine(const BBMat4 *m);
BBVec3 bb_mat4_mul_point(const BBMat4 *m, BBVec3 p);
BBVec3 bb_mat4_mul_vec(const BBMat4 *m, BBVec3 v);
BBVec3 bb_mat4_to_euler_deg(const BBMat4 *m);
BBQuat bb_quat_slerp(BBQuat a, BBQuat b, float t);
BBVec3 bb_vec3_normalize(BBVec3 v);
float bb_vec3_dot(BBVec3 a, BBVec3 b);
BBVec3 bb_vec3_cross(BBVec3 a, BBVec3 b);

/* ---- Entity Allocation & Transform Helpers ---- */
int32_t bb_ent_alloc(BBWorld *w, int32_t kind, int32_t parent);
BBEntity *bb_ent_get(BBWorld *w, int32_t handle);
const BBEntity *bb_ent_get_const(const BBWorld *w, int32_t handle);
void bb_ent_update_world(BBWorld *w, int32_t handle);
void bb_ent_mark_dirty(BBWorld *w, int32_t handle);

/* ---- Blitz3D Entity / Camera / Light / Anim API ---- */
int32_t bb_create_pivot(BBWorld *w, int32_t parent);
int32_t bb_create_camera(BBWorld *w, int32_t parent);
int32_t bb_create_light(BBWorld *w, int32_t type, int32_t parent);
int32_t bb_copy_entity(BBWorld *w, int32_t entity, int32_t parent);
void bb_free_entity(BBWorld *w, int32_t entity);

void bb_show_entity(BBWorld *w, int32_t entity);
void bb_hide_entity(BBWorld *w, int32_t entity);
void bb_name_entity(BBWorld *w, int32_t entity, const char *name);
const char *bb_entity_name(const BBWorld *w, int32_t entity);

void bb_entity_parent(BBWorld *w, int32_t entity, int32_t parent, int32_t keep_global);
int32_t bb_get_parent(const BBWorld *w, int32_t entity);
int32_t bb_count_children(const BBWorld *w, int32_t entity);
int32_t bb_get_child(const BBWorld *w, int32_t entity, int32_t index);
int32_t bb_find_child(const BBWorld *w, int32_t entity, const char *name);

void bb_position_entity(BBWorld *w, int32_t entity, float x, float y, float z, int32_t global);
void bb_translate_entity(BBWorld *w, int32_t entity, float x, float y, float z, int32_t global);
void bb_move_entity(BBWorld *w, int32_t entity, float x, float y, float z);
void bb_rotate_entity(BBWorld *w, int32_t entity, float pitch, float yaw, float roll, int32_t global);
void bb_turn_entity(BBWorld *w, int32_t entity, float pitch, float yaw, float roll, int32_t global);
void bb_scale_entity(BBWorld *w, int32_t entity, float sx, float sy, float sz, int32_t global);
void bb_point_entity(BBWorld *w, int32_t entity, int32_t target, float roll);
void bb_align_to_vector(BBWorld *w, int32_t entity, float vx, float vy, float vz, int32_t axis, float rate);

float bb_entity_x(BBWorld *w, int32_t entity, int32_t global);
float bb_entity_y(BBWorld *w, int32_t entity, int32_t global);
float bb_entity_z(BBWorld *w, int32_t entity, int32_t global);
float bb_entity_pitch(BBWorld *w, int32_t entity, int32_t global);
float bb_entity_yaw(BBWorld *w, int32_t entity, int32_t global);
float bb_entity_roll(BBWorld *w, int32_t entity, int32_t global);

void bb_tform_point(BBWorld *w, float x, float y, float z, int32_t src_ent, int32_t dst_ent);
void bb_tform_vector(BBWorld *w, float x, float y, float z, int32_t src_ent, int32_t dst_ent);
void bb_tform_normal(BBWorld *w, float x, float y, float z, int32_t src_ent, int32_t dst_ent);
float bb_tformed_x(const BBWorld *w);
float bb_tformed_y(const BBWorld *w);
float bb_tformed_z(const BBWorld *w);

void bb_entity_color(BBWorld *w, int32_t entity, float r, float g, float b);
void bb_entity_alpha(BBWorld *w, int32_t entity, float alpha);
void bb_entity_fx(BBWorld *w, int32_t entity, int32_t fx);
void bb_entity_blend(BBWorld *w, int32_t entity, int32_t blend);
void bb_entity_order(BBWorld *w, int32_t entity, int32_t order);
void bb_entity_shininess(BBWorld *w, int32_t entity, float shininess);
void bb_entity_auto_fade(BBWorld *w, int32_t entity, float near_d, float far_d);
void bb_entity_texture(BBWorld *w, int32_t entity, int32_t tex, int32_t frame, int32_t index);

/* Animation */
void bb_animate(BBWorld *w, int32_t entity, int32_t mode, float speed, int32_t seq, float transition);
void bb_set_anim_time(BBWorld *w, int32_t entity, float time, int32_t seq);
float bb_anim_time(const BBWorld *w, int32_t entity);
int32_t bb_anim_seq(const BBWorld *w, int32_t entity);
int32_t bb_anim_length(const BBWorld *w, int32_t entity);
int32_t bb_animating(const BBWorld *w, int32_t entity);
void bb_world_eval_skeleton(BBWorld *w, int32_t entity);

/* Camera */
void bb_camera_cls_color(BBWorld *w, int32_t cam, float r, float g, float b);
void bb_camera_cls_mode(BBWorld *w, int32_t cam, int32_t cls_color, int32_t cls_zbuf);
void bb_camera_fog_color(BBWorld *w, int32_t cam, float r, float g, float b);
void bb_camera_fog_mode(BBWorld *w, int32_t cam, int32_t mode);
void bb_camera_fog_range(BBWorld *w, int32_t cam, float near_d, float far_d);
void bb_camera_range(BBWorld *w, int32_t cam, float near_d, float far_d);
void bb_camera_viewport(BBWorld *w, int32_t cam, int32_t x, int32_t y, int32_t wd, int32_t ht);
void bb_camera_zoom(BBWorld *w, int32_t cam, float zoom);

/* Light */
void bb_ambient_light(BBWorld *w, float r, float g, float b);
void bb_light_color(BBWorld *w, int32_t light, float r, float g, float b);
void bb_light_range(BBWorld *w, int32_t light, float range);

#ifdef __cplusplus
}
#endif

#endif /* BB_WORLD_H */
