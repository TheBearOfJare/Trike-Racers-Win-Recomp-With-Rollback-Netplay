#ifndef TR_MESH3DS_LOADER_H
#define TR_MESH3DS_LOADER_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct M3DSVertex {
    float x, y, z;
    float nx, ny, nz;     /* auto-generated smooth vertex normals */
    float u, v;
} M3DSVertex;

typedef struct M3DSMaterial {
    char name[128];
    char texture_name[260];
    float diffuse[3];     /* 0..1 RGB */
    bool has_diffuse;
} M3DSMaterial;

typedef struct M3DSMatGroup {
    char material_name[128];
    uint16_t *face_indices;
    uint32_t face_count;
} M3DSMatGroup;

typedef struct M3DSObject {
    char name[128];
    M3DSVertex *vertices;
    uint32_t vertex_count;
    uint32_t *indices;    /* tri_count * 3 */
    uint32_t tri_count;
    uint16_t *face_flags; /* optional per-face 3DS flags */
    M3DSMatGroup *mat_groups;
    uint32_t mat_group_count;
    float local_matrix[12]; /* 4x3 row-major from chunk 0x4160 if present */
    bool has_local_matrix;
} M3DSObject;

typedef struct M3DSModel {
    M3DSObject *objects;
    uint32_t object_count;
    M3DSMaterial *materials;
    uint32_t material_count;
    uint32_t total_vertices;
    uint32_t total_triangles;
    bool has_kfdata;
} M3DSModel;

bool mesh3ds_load_memory(const uint8_t *data, size_t size, M3DSModel *out);
bool mesh3ds_load_vfs(const char *rel_path, M3DSModel *out);
bool mesh3ds_load_os(const char *os_path, M3DSModel *out);
void mesh3ds_free(M3DSModel *model);

#ifdef __cplusplus
}
#endif

#endif /* TR_MESH3DS_LOADER_H */

