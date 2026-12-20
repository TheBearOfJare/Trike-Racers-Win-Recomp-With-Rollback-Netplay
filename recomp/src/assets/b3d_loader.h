#ifndef TR_B3D_LOADER_H
#define TR_B3D_LOADER_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct B3DTexture {
    char raw_path[260];   /* original path stored inside TEXS (e.g. D:/BlitzSource/...) */
    char filename[260];   /* stripped game-relative path or basename */
    uint32_t flags;
    uint32_t blend;
    float x_pos, y_pos;
    float x_scale, y_scale;
    float rotation;
} B3DTexture;

typedef struct B3DBrush {
    char name[128];
    float color[4];       /* r, g, b, a */
    float shininess;
    uint32_t blend;
    uint32_t fx;
    int32_t *tex_ids;
    uint32_t tex_id_count;
} B3DBrush;

typedef struct B3DVertex {
    float x, y, z;
    float nx, ny, nz;     /* auto-generated when VRTS flags lacks normal bit */
    float r, g, b, a;     /* default (1,1,1,1) when VRTS flags lacks color bit */
    float u[2];           /* up to 2 UV sets (first coord) */
    float v[2];           /* up to 2 UV sets (second coord) */
} B3DVertex;

typedef struct B3DTriGroup {
    int32_t brush_id;
    uint32_t *indices;    /* tri_count * 3 vertex indices */
    uint32_t tri_count;
} B3DTriGroup;

typedef struct B3DMesh {
    int32_t brush_id;
    uint32_t vrts_flags;
    uint32_t tex_coord_sets;
    uint32_t tex_coord_size;
    bool normals_generated;
    B3DVertex *vertices;
    uint32_t vertex_count;
    B3DTriGroup *tri_groups;
    uint32_t tri_group_count;
} B3DMesh;

typedef struct B3DBoneWeight {
    uint32_t vertex_id;
    float weight;
} B3DBoneWeight;

typedef struct B3DKeyFrame {
    int32_t frame;
    float pos[3];
    float scale[3];
    float rot[4];         /* Blitz3D quaternion order: (w, x, y, z) */
    uint32_t flags;       /* bit 0 = pos, bit 1 = scale, bit 2 = rot */
} B3DKeyFrame;

typedef struct B3DAnim {
    uint32_t flags;
    uint32_t frames;
    float fps;
} B3DAnim;

typedef struct B3DNode {
    char name[128];
    int32_t parent_index; /* -1 for root */
    float pos[3];
    float scale[3];
    float rot[4];         /* Blitz3D quaternion order: (w, x, y, z) */

    bool has_mesh;
    B3DMesh mesh;

    bool has_bone;
    B3DBoneWeight *bone_weights;
    uint32_t bone_weight_count;

    bool has_anim;
    B3DAnim anim;

    B3DKeyFrame *keys;    /* merged across KEYS chunks for this node */
    uint32_t key_count;
    uint32_t key_flags_union;
} B3DNode;

typedef struct B3DModel {
    uint32_t version;
    B3DTexture *textures;
    uint32_t texture_count;
    B3DBrush *brushes;
    uint32_t brush_count;
    B3DNode *nodes;
    uint32_t node_count;

    /* Aggregate stats */
    uint32_t total_vertices;
    uint32_t total_triangles;
    uint32_t bone_node_count;
    uint32_t weighted_bone_count;
    uint32_t total_keyframes;
    bool is_animated;
} B3DModel;

bool b3d_load_memory(const uint8_t *data, size_t size, B3DModel *out);
bool b3d_load_vfs(const char *rel_path, B3DModel *out);
bool b3d_load_os(const char *os_path, B3DModel *out);
void b3d_free(B3DModel *model);

#ifdef __cplusplus
}
#endif

#endif /* TR_B3D_LOADER_H */

