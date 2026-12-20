#define _CRT_SECURE_NO_WARNINGS
#include "b3d_loader.h"
#include "vfs.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

typedef struct Reader {
    const uint8_t *buf;
    size_t len;
    size_t pos;
} Reader;

static bool r_can_read(const Reader *r, size_t n) {
    return r->pos <= r->len && n <= r->len - r->pos;
}

static bool r_u32(Reader *r, uint32_t *out) {
    if (!r_can_read(r, 4)) return false;
    memcpy(out, r->buf + r->pos, 4);
    r->pos += 4;
    return true;
}

static bool r_i32(Reader *r, int32_t *out) {
    uint32_t u = 0;
    if (!r_u32(r, &u)) return false;
    memcpy(out, &u, 4);
    return true;
}

static bool r_f32(Reader *r, float *out) {
    uint32_t u = 0;
    if (!r_u32(r, &u)) return false;
    memcpy(out, &u, 4);
    return true;
}

static bool r_cstr(Reader *r, char *out, size_t cap) {
    size_t start = r->pos;
    while (r->pos < r->len && r->buf[r->pos] != 0) r->pos++;
    if (r->pos >= r->len) return false;
    size_t slen = r->pos - start;
    r->pos++; /* consume NUL */
    if (slen >= cap) slen = cap - 1;
    memcpy(out, r->buf + start, slen);
    out[slen] = '\0';
    return true;
}

static bool r_tag(Reader *r, char tag[5], uint32_t *size) {
    if (!r_can_read(r, 8)) return false;
    memcpy(tag, r->buf + r->pos, 4);
    tag[4] = '\0';
    r->pos += 4;
    return r_u32(r, size);
}

static void *grow_array(void *ptr, uint32_t new_count, size_t elem_size) {
    if (new_count == 0) return ptr;
    return realloc(ptr, (size_t)new_count * elem_size);
}

static void generate_mesh_normals(B3DMesh *mesh) {
    if (!mesh || mesh->vertex_count == 0) return;
    for (uint32_t i = 0; i < mesh->vertex_count; ++i) {
        mesh->vertices[i].nx = 0.0f;
        mesh->vertices[i].ny = 0.0f;
        mesh->vertices[i].nz = 0.0f;
    }

    for (uint32_t g = 0; g < mesh->tri_group_count; ++g) {
        const B3DTriGroup *tg = &mesh->tri_groups[g];
        for (uint32_t t = 0; t < tg->tri_count; ++t) {
            uint32_t i0 = tg->indices[t * 3 + 0];
            uint32_t i1 = tg->indices[t * 3 + 1];
            uint32_t i2 = tg->indices[t * 3 + 2];
            if (i0 >= mesh->vertex_count || i1 >= mesh->vertex_count || i2 >= mesh->vertex_count) continue;
            B3DVertex *v0 = &mesh->vertices[i0];
            B3DVertex *v1 = &mesh->vertices[i1];
            B3DVertex *v2 = &mesh->vertices[i2];

            float e1x = v1->x - v0->x, e1y = v1->y - v0->y, e1z = v1->z - v0->z;
            float e2x = v2->x - v0->x, e2y = v2->y - v0->y, e2z = v2->z - v0->z;
            /* Unnormalized cross product weights smooth normal by face area */
            float nx = e1y * e2z - e1z * e2y;
            float ny = e1z * e2x - e1x * e2z;
            float nz = e1x * e2y - e1y * e2x;

            v0->nx += nx; v0->ny += ny; v0->nz += nz;
            v1->nx += nx; v1->ny += ny; v1->nz += nz;
            v2->nx += nx; v2->ny += ny; v2->nz += nz;
        }
    }

    for (uint32_t i = 0; i < mesh->vertex_count; ++i) {
        B3DVertex *v = &mesh->vertices[i];
        float len = sqrtf(v->nx * v->nx + v->ny * v->ny + v->nz * v->nz);
        if (len > 1e-8f) {
            float inv = 1.0f / len;
            v->nx *= inv;
            v->ny *= inv;
            v->nz *= inv;
        } else {
            v->ny = 1.0f;
        }
    }
    mesh->normals_generated = true;
}

static bool parse_texs(Reader *r, size_t end, B3DModel *m) {
    while (r->pos < end) {
        B3DTexture tex;
        memset(&tex, 0, sizeof(tex));
        if (!r_cstr(r, tex.raw_path, sizeof(tex.raw_path))) return false;
        if (!r_u32(r, &tex.flags) || !r_u32(r, &tex.blend) ||
            !r_f32(r, &tex.x_pos) || !r_f32(r, &tex.y_pos) ||
            !r_f32(r, &tex.x_scale) || !r_f32(r, &tex.y_scale) ||
            !r_f32(r, &tex.rotation)) {
            return false;
        }
        vfs_strip_author_path(tex.raw_path, tex.filename, sizeof(tex.filename));
        B3DTexture *arr = (B3DTexture *)grow_array(m->textures, m->texture_count + 1, sizeof(B3DTexture));
        if (!arr) return false;
        m->textures = arr;
        m->textures[m->texture_count++] = tex;
    }
    return true;
}

static bool parse_brus(Reader *r, size_t end, B3DModel *m) {
    uint32_t n_texs = 0;
    if (!r_u32(r, &n_texs)) return false;
    while (r->pos < end) {
        B3DBrush br;
        memset(&br, 0, sizeof(br));
        if (!r_cstr(r, br.name, sizeof(br.name))) return false;
        if (!r_f32(r, &br.color[0]) || !r_f32(r, &br.color[1]) ||
            !r_f32(r, &br.color[2]) || !r_f32(r, &br.color[3]) ||
            !r_f32(r, &br.shininess) || !r_u32(r, &br.blend) ||
            !r_u32(r, &br.fx)) {
            return false;
        }
        if (n_texs > 0) {
            br.tex_ids = (int32_t *)malloc((size_t)n_texs * sizeof(int32_t));
            if (!br.tex_ids) return false;
            br.tex_id_count = n_texs;
            for (uint32_t i = 0; i < n_texs; ++i) {
                if (!r_i32(r, &br.tex_ids[i])) {
                    free(br.tex_ids);
                    return false;
                }
            }
        }
        B3DBrush *arr = (B3DBrush *)grow_array(m->brushes, m->brush_count + 1, sizeof(B3DBrush));
        if (!arr) {
            free(br.tex_ids);
            return false;
        }
        m->brushes = arr;
        m->brushes[m->brush_count++] = br;
    }
    return true;
}

static bool parse_mesh(Reader *r, size_t end, B3DMesh *mesh, B3DModel *m) {
    if (!r_i32(r, &mesh->brush_id)) return false;
    while (r->pos < end) {
        char tag[5];
        uint32_t csize = 0;
        if (!r_tag(r, tag, &csize)) return false;
        if (!r_can_read(r, csize)) return false;
        size_t cend = r->pos + csize;

        if (strcmp(tag, "VRTS") == 0) {
            if (!r_u32(r, &mesh->vrts_flags) ||
                !r_u32(r, &mesh->tex_coord_sets) ||
                !r_u32(r, &mesh->tex_coord_size)) {
                return false;
            }
            size_t vstride = 12;
            if (mesh->vrts_flags & 1) vstride += 12;
            if (mesh->vrts_flags & 2) vstride += 16;
            vstride += (size_t)mesh->tex_coord_sets * (size_t)mesh->tex_coord_size * 4u;
            if (vstride == 0) return false;

            uint32_t n_verts = (uint32_t)((cend - r->pos) / vstride);
            B3DVertex *new_v = (B3DVertex *)grow_array(mesh->vertices, mesh->vertex_count + n_verts, sizeof(B3DVertex));
            if (!new_v) return false;
            mesh->vertices = new_v;

            for (uint32_t i = 0; i < n_verts; ++i) {
                B3DVertex v;
                memset(&v, 0, sizeof(v));
                v.r = v.g = v.b = v.a = 1.0f;
                r_f32(r, &v.x); r_f32(r, &v.y); r_f32(r, &v.z);
                if (mesh->vrts_flags & 1) {
                    r_f32(r, &v.nx); r_f32(r, &v.ny); r_f32(r, &v.nz);
                }
                if (mesh->vrts_flags & 2) {
                    r_f32(r, &v.r); r_f32(r, &v.g); r_f32(r, &v.b); r_f32(r, &v.a);
                }
                for (uint32_t tc = 0; tc < mesh->tex_coord_sets; ++tc) {
                    for (uint32_t k = 0; k < mesh->tex_coord_size; ++k) {
                        float val = 0.0f;
                        r_f32(r, &val);
                        if (tc < 2) {
                            if (k == 0) v.u[tc] = val;
                            else if (k == 1) v.v[tc] = val;
                        }
                    }
                }
                mesh->vertices[mesh->vertex_count++] = v;
            }
            m->total_vertices += n_verts;
        } else if (strcmp(tag, "TRIS") == 0) {
            B3DTriGroup tg;
            memset(&tg, 0, sizeof(tg));
            if (!r_i32(r, &tg.brush_id)) return false;
            uint32_t n_tris = (uint32_t)((cend - r->pos) / 12u);
            if (n_tris > 0) {
                tg.indices = (uint32_t *)malloc((size_t)n_tris * 3u * sizeof(uint32_t));
                if (!tg.indices) return false;
                for (uint32_t t = 0; t < n_tris * 3u; ++t) {
                    r_u32(r, &tg.indices[t]);
                }
                tg.tri_count = n_tris;
            }
            B3DTriGroup *arr = (B3DTriGroup *)grow_array(mesh->tri_groups, mesh->tri_group_count + 1, sizeof(B3DTriGroup));
            if (!arr) {
                free(tg.indices);
                return false;
            }
            mesh->tri_groups = arr;
            mesh->tri_groups[mesh->tri_group_count++] = tg;
            m->total_triangles += n_tris;
        }

        r->pos = cend;
    }

    if (!(mesh->vrts_flags & 1)) {
        generate_mesh_normals(mesh);
    }
    return true;
}

static void merge_key(B3DNode *node, int32_t frame, uint32_t flags,
                      const float pos[3], const float scl[3], const float rot[4]) {
    node->key_flags_union |= flags;
    for (uint32_t i = 0; i < node->key_count; ++i) {
        if (node->keys[i].frame == frame) {
            if (flags & 1) memcpy(node->keys[i].pos, pos, 12);
            if (flags & 2) memcpy(node->keys[i].scale, scl, 12);
            if (flags & 4) memcpy(node->keys[i].rot, rot, 16);
            node->keys[i].flags |= flags;
            return;
        }
    }
    B3DKeyFrame *arr = (B3DKeyFrame *)grow_array(node->keys, node->key_count + 1, sizeof(B3DKeyFrame));
    if (!arr) return;
    node->keys = arr;
    B3DKeyFrame *kf = &node->keys[node->key_count++];
    memset(kf, 0, sizeof(*kf));
    kf->frame = frame;
    kf->scale[0] = kf->scale[1] = kf->scale[2] = 1.0f;
    kf->rot[0] = 1.0f;
    kf->flags = flags;
    if (flags & 1) memcpy(kf->pos, pos, 12);
    if (flags & 2) memcpy(kf->scale, scl, 12);
    if (flags & 4) memcpy(kf->rot, rot, 16);
}

static bool parse_node(Reader *r, size_t end, int32_t parent_index, B3DModel *m) {
    int32_t my_index = (int32_t)m->node_count;
    B3DNode *arr = (B3DNode *)grow_array(m->nodes, m->node_count + 1, sizeof(B3DNode));
    if (!arr) return false;
    m->nodes = arr;
    B3DNode *node = &m->nodes[m->node_count++];
    memset(node, 0, sizeof(*node));
    node->parent_index = parent_index;

    if (!r_cstr(r, node->name, sizeof(node->name))) return false;
    if (!r_f32(r, &node->pos[0]) || !r_f32(r, &node->pos[1]) || !r_f32(r, &node->pos[2]) ||
        !r_f32(r, &node->scale[0]) || !r_f32(r, &node->scale[1]) || !r_f32(r, &node->scale[2]) ||
        !r_f32(r, &node->rot[0]) || !r_f32(r, &node->rot[1]) ||
        !r_f32(r, &node->rot[2]) || !r_f32(r, &node->rot[3])) {
        return false;
    }

    while (r->pos < end) {
        /* Re-fetch pointer after recursive child parses might realloc m->nodes */
        node = &m->nodes[my_index];
        char tag[5];
        uint32_t csize = 0;
        if (!r_tag(r, tag, &csize)) return false;
        if (!r_can_read(r, csize)) return false;
        size_t cend = r->pos + csize;

        if (strcmp(tag, "MESH") == 0) {
            node->has_mesh = true;
            if (!parse_mesh(r, cend, &node->mesh, m)) return false;
        } else if (strcmp(tag, "BONE") == 0) {
            node->has_bone = true;
            m->bone_node_count++;
            uint32_t n_w = (uint32_t)((cend - r->pos) / 8u);
            if (n_w > 0) {
                node->bone_weights = (B3DBoneWeight *)malloc((size_t)n_w * sizeof(B3DBoneWeight));
                if (!node->bone_weights) return false;
                for (uint32_t i = 0; i < n_w; ++i) {
                    r_u32(r, &node->bone_weights[i].vertex_id);
                    r_f32(r, &node->bone_weights[i].weight);
                }
                node->bone_weight_count = n_w;
                m->weighted_bone_count++;
            }
        } else if (strcmp(tag, "ANIM") == 0) {
            node->has_anim = true;
            r_u32(r, &node->anim.flags);
            r_u32(r, &node->anim.frames);
            r_f32(r, &node->anim.fps);
        } else if (strcmp(tag, "KEYS") == 0) {
            uint32_t kflags = 0;
            if (!r_u32(r, &kflags)) return false;
            size_t kstride = 4u + ((kflags & 1) ? 12u : 0u) + ((kflags & 2) ? 12u : 0u) + ((kflags & 4) ? 16u : 0u);
            while (r->pos + kstride <= cend) {
                int32_t frame = 0;
                float pos[3] = {0, 0, 0};
                float scl[3] = {1, 1, 1};
                float rot[4] = {1, 0, 0, 0};
                r_i32(r, &frame);
                if (kflags & 1) { r_f32(r, &pos[0]); r_f32(r, &pos[1]); r_f32(r, &pos[2]); }
                if (kflags & 2) { r_f32(r, &scl[0]); r_f32(r, &scl[1]); r_f32(r, &scl[2]); }
                if (kflags & 4) { r_f32(r, &rot[0]); r_f32(r, &rot[1]); r_f32(r, &rot[2]); r_f32(r, &rot[3]); }
                merge_key(node, frame, kflags, pos, scl, rot);
                m->total_keyframes++;
            }
        } else if (strcmp(tag, "NODE") == 0) {
            if (!parse_node(r, cend, my_index, m)) return false;
        }

        r->pos = cend;
    }

    return true;
}

bool b3d_load_memory(const uint8_t *data, size_t size, B3DModel *out) {
    if (!data || size < 12 || !out) return false;
    memset(out, 0, sizeof(*out));

    Reader r = { data, size, 0 };
    char tag[5];
    uint32_t root_size = 0;
    if (!r_tag(&r, tag, &root_size) || strcmp(tag, "BB3D") != 0) return false;
    if (!r_can_read(&r, root_size)) return false;
    size_t root_end = r.pos + root_size;

    if (!r_u32(&r, &out->version)) return false;

    while (r.pos < root_end) {
        uint32_t csize = 0;
        if (!r_tag(&r, tag, &csize)) {
            b3d_free(out);
            return false;
        }
        if (!r_can_read(&r, csize)) {
            b3d_free(out);
            return false;
        }
        size_t cend = r.pos + csize;

        bool ok = true;
        if (strcmp(tag, "TEXS") == 0) ok = parse_texs(&r, cend, out);
        else if (strcmp(tag, "BRUS") == 0) ok = parse_brus(&r, cend, out);
        else if (strcmp(tag, "NODE") == 0) ok = parse_node(&r, cend, -1, out);

        if (!ok) {
            b3d_free(out);
            return false;
        }
        r.pos = cend;
    }

    /* Mark animated if any node has more than 1 unique keyframe */
    for (uint32_t i = 0; i < out->node_count; ++i) {
        if (out->nodes[i].key_count > 1) {
            out->is_animated = true;
            break;
        }
    }
    return true;
}

bool b3d_load_vfs(const char *rel_path, B3DModel *out) {
    uint8_t *data = NULL;
    size_t size = 0;
    if (!vfs_read_file(rel_path, &data, &size)) return false;
    bool ok = b3d_load_memory(data, size, out);
    vfs_free(data);
    return ok;
}

bool b3d_load_os(const char *os_path, B3DModel *out) {
    uint8_t *data = NULL;
    size_t size = 0;
    if (!vfs_read_os_file(os_path, &data, &size)) return false;
    bool ok = b3d_load_memory(data, size, out);
    vfs_free(data);
    return ok;
}

void b3d_free(B3DModel *m) {
    if (!m) return;
    free(m->textures);
    for (uint32_t i = 0; i < m->brush_count; ++i) {
        free(m->brushes[i].tex_ids);
    }
    free(m->brushes);
    for (uint32_t i = 0; i < m->node_count; ++i) {
        B3DNode *n = &m->nodes[i];
        if (n->has_mesh) {
            free(n->mesh.vertices);
            for (uint32_t g = 0; g < n->mesh.tri_group_count; ++g) {
                free(n->mesh.tri_groups[g].indices);
            }
            free(n->mesh.tri_groups);
        }
        free(n->bone_weights);
        free(n->keys);
    }
    free(m->nodes);
    memset(m, 0, sizeof(*m));
}

