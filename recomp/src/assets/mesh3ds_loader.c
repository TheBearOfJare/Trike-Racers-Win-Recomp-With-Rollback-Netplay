#define _CRT_SECURE_NO_WARNINGS
#include "mesh3ds_loader.h"
#include "vfs.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint16_t rd_u16(const uint8_t *p) {
    uint16_t v = 0;
    memcpy(&v, p, 2);
    return v;
}

static uint32_t rd_u32(const uint8_t *p) {
    uint32_t v = 0;
    memcpy(&v, p, 4);
    return v;
}

static float rd_f32(const uint8_t *p) {
    float v = 0.0f;
    memcpy(&v, p, 4);
    return v;
}

static size_t rd_cstr(const uint8_t *buf, size_t pos, size_t end, char *out, size_t cap) {
    size_t start = pos;
    while (pos < end && buf[pos] != 0) pos++;
    size_t slen = pos - start;
    if (slen >= cap) slen = cap - 1;
    if (cap > 0) {
        memcpy(out, buf + start, slen);
        out[slen] = '\0';
    }
    return (pos < end) ? (pos + 1) : end;
}

static void generate_obj_normals(M3DSObject *obj) {
    if (!obj || obj->vertex_count == 0) return;
    for (uint32_t i = 0; i < obj->vertex_count; ++i) {
        obj->vertices[i].nx = 0.0f;
        obj->vertices[i].ny = 0.0f;
        obj->vertices[i].nz = 0.0f;
    }

    for (uint32_t t = 0; t < obj->tri_count; ++t) {
        uint32_t i0 = obj->indices[t * 3 + 0];
        uint32_t i1 = obj->indices[t * 3 + 1];
        uint32_t i2 = obj->indices[t * 3 + 2];
        if (i0 >= obj->vertex_count || i1 >= obj->vertex_count || i2 >= obj->vertex_count) continue;
        M3DSVertex *v0 = &obj->vertices[i0];
        M3DSVertex *v1 = &obj->vertices[i1];
        M3DSVertex *v2 = &obj->vertices[i2];

        float e1x = v1->x - v0->x, e1y = v1->y - v0->y, e1z = v1->z - v0->z;
        float e2x = v2->x - v0->x, e2y = v2->y - v0->y, e2z = v2->z - v0->z;
        float nx = e1y * e2z - e1z * e2y;
        float ny = e1z * e2x - e1x * e2z;
        float nz = e1x * e2y - e1y * e2x;

        v0->nx += nx; v0->ny += ny; v0->nz += nz;
        v1->nx += nx; v1->ny += ny; v1->nz += nz;
        v2->nx += nx; v2->ny += ny; v2->nz += nz;
    }

    for (uint32_t i = 0; i < obj->vertex_count; ++i) {
        M3DSVertex *v = &obj->vertices[i];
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
}

static bool parse_color_chunk(const uint8_t *buf, size_t pos, size_t end, float rgb[3]) {
    while (pos + 6 <= end) {
        uint16_t cid = rd_u16(buf + pos);
        uint32_t clen = rd_u32(buf + pos + 2);
        if (clen < 6 || pos + clen > end) break;
        size_t cs = pos + 6;
        if ((cid == 0x0010 || cid == 0x0013) && cs + 12 <= pos + clen) {
            rgb[0] = rd_f32(buf + cs + 0);
            rgb[1] = rd_f32(buf + cs + 4);
            rgb[2] = rd_f32(buf + cs + 8);
            return true;
        } else if ((cid == 0x0011 || cid == 0x0012) && cs + 3 <= pos + clen) {
            rgb[0] = (float)buf[cs + 0] / 255.0f;
            rgb[1] = (float)buf[cs + 1] / 255.0f;
            rgb[2] = (float)buf[cs + 2] / 255.0f;
            return true;
        }
        pos += clen;
    }
    return false;
}

static void parse_material(const uint8_t *buf, size_t pos, size_t end, M3DSMaterial *mat) {
    while (pos + 6 <= end) {
        uint16_t cid = rd_u16(buf + pos);
        uint32_t clen = rd_u32(buf + pos + 2);
        if (clen < 6 || pos + clen > end) break;
        size_t cs = pos + 6;
        size_t ce = pos + clen;

        if (cid == 0xA000) {
            rd_cstr(buf, cs, ce, mat->name, sizeof(mat->name));
        } else if (cid == 0xA020) {
            if (parse_color_chunk(buf, cs, ce, mat->diffuse)) {
                mat->has_diffuse = true;
            }
        } else if (cid == 0xA200) {
            size_t sp = cs;
            while (sp + 6 <= ce) {
                uint16_t scid = rd_u16(buf + sp);
                uint32_t sclen = rd_u32(buf + sp + 2);
                if (sclen < 6 || sp + sclen > ce) break;
                if (scid == 0xA300) {
                    rd_cstr(buf, sp + 6, sp + sclen, mat->texture_name, sizeof(mat->texture_name));
                }
                sp += sclen;
            }
        }
        pos = ce;
    }
}

static void parse_trimesh(const uint8_t *buf, size_t pos, size_t end, M3DSObject *obj, M3DSModel *m) {
    float *uv_tmp = NULL;
    uint16_t uv_count = 0;

    while (pos + 6 <= end) {
        uint16_t cid = rd_u16(buf + pos);
        uint32_t clen = rd_u32(buf + pos + 2);
        if (clen < 6 || pos + clen > end) break;
        size_t cs = pos + 6;
        size_t ce = pos + clen;

        if (cid == 0x4110 && cs + 2 <= ce) {
            uint16_t nv = rd_u16(buf + cs);
            size_t need = (size_t)nv * 12u;
            if (cs + 2 + need <= ce) {
                free(obj->vertices);
                obj->vertices = (M3DSVertex *)calloc(nv > 0 ? nv : 1, sizeof(M3DSVertex));
                if (obj->vertices) {
                    for (uint16_t i = 0; i < nv; ++i) {
                        size_t vp = cs + 2 + (size_t)i * 12u;
                        obj->vertices[i].x = rd_f32(buf + vp + 0);
                        obj->vertices[i].y = rd_f32(buf + vp + 4);
                        obj->vertices[i].z = rd_f32(buf + vp + 8);
                    }
                    obj->vertex_count = nv;
                    m->total_vertices += nv;
                }
            }
        } else if (cid == 0x4140 && cs + 2 <= ce) {
            uint16_t nuv = rd_u16(buf + cs);
            if (cs + 2 + (size_t)nuv * 8u <= ce) {
                free(uv_tmp);
                uv_tmp = (float *)malloc((size_t)(nuv > 0 ? nuv : 1) * 2u * sizeof(float));
                if (uv_tmp) {
                    for (uint16_t i = 0; i < nuv; ++i) {
                        size_t up = cs + 2 + (size_t)i * 8u;
                        uv_tmp[i * 2 + 0] = rd_f32(buf + up + 0);
                        uv_tmp[i * 2 + 1] = rd_f32(buf + up + 4);
                    }
                    uv_count = nuv;
                }
            }
        } else if (cid == 0x4120 && cs + 2 <= ce) {
            uint16_t nt = rd_u16(buf + cs);
            size_t fbytes = (size_t)nt * 8u;
            if (cs + 2 + fbytes <= ce) {
                free(obj->indices);
                free(obj->face_flags);
                obj->indices = (uint32_t *)malloc((size_t)(nt > 0 ? nt : 1) * 3u * sizeof(uint32_t));
                obj->face_flags = (uint16_t *)malloc((size_t)(nt > 0 ? nt : 1) * sizeof(uint16_t));
                if (obj->indices && obj->face_flags) {
                    for (uint16_t t = 0; t < nt; ++t) {
                        size_t fp = cs + 2 + (size_t)t * 8u;
                        obj->indices[t * 3 + 0] = rd_u16(buf + fp + 0);
                        obj->indices[t * 3 + 1] = rd_u16(buf + fp + 2);
                        obj->indices[t * 3 + 2] = rd_u16(buf + fp + 4);
                        obj->face_flags[t] = rd_u16(buf + fp + 6);
                    }
                    obj->tri_count = nt;
                    m->total_triangles += nt;
                }

                /* Parse subchunks of 0x4120 (e.g. 0x4130 material group) */
                size_t sp = cs + 2 + fbytes;
                while (sp + 6 <= ce) {
                    uint16_t scid = rd_u16(buf + sp);
                    uint32_t sclen = rd_u32(buf + sp + 2);
                    if (sclen < 6 || sp + sclen > ce) break;
                    if (scid == 0x4130) {
                        M3DSMatGroup mg;
                        memset(&mg, 0, sizeof(mg));
                        size_t mp = rd_cstr(buf, sp + 6, sp + sclen, mg.material_name, sizeof(mg.material_name));
                        if (mp + 2 <= sp + sclen) {
                            uint16_t nf = rd_u16(buf + mp);
                            mp += 2;
                            if (mp + (size_t)nf * 2u <= sp + sclen && nf > 0) {
                                mg.face_indices = (uint16_t *)malloc((size_t)nf * sizeof(uint16_t));
                                if (mg.face_indices) {
                                    for (uint16_t k = 0; k < nf; ++k) {
                                        mg.face_indices[k] = rd_u16(buf + mp + (size_t)k * 2u);
                                    }
                                    mg.face_count = nf;
                                }
                            }
                        }
                        M3DSMatGroup *arr = (M3DSMatGroup *)realloc(
                            obj->mat_groups, (size_t)(obj->mat_group_count + 1) * sizeof(M3DSMatGroup));
                        if (arr) {
                            obj->mat_groups = arr;
                            obj->mat_groups[obj->mat_group_count++] = mg;
                        } else {
                            free(mg.face_indices);
                        }
                    }
                    sp += sclen;
                }
            }
        } else if (cid == 0x4160 && cs + 48 <= ce) {
            for (int k = 0; k < 12; ++k) {
                obj->local_matrix[k] = rd_f32(buf + cs + (size_t)k * 4u);
            }
            obj->has_local_matrix = true;
        }
        pos = ce;
    }

    if (uv_tmp && obj->vertices) {
        uint32_t copy_n = (uv_count < obj->vertex_count) ? uv_count : obj->vertex_count;
        for (uint32_t i = 0; i < copy_n; ++i) {
            obj->vertices[i].u = uv_tmp[i * 2 + 0];
            obj->vertices[i].v = uv_tmp[i * 2 + 1];
        }
    }
    free(uv_tmp);

    generate_obj_normals(obj);
}

static void parse_chunks(const uint8_t *buf, size_t pos, size_t end, M3DSModel *m) {
    while (pos + 6 <= end) {
        uint16_t cid = rd_u16(buf + pos);
        uint32_t clen = rd_u32(buf + pos + 2);
        if (clen < 6 || pos + clen > end) break;
        size_t cs = pos + 6;
        size_t ce = pos + clen;

        if (cid == 0x4D4D || cid == 0x3D3D) {
            parse_chunks(buf, cs, ce, m);
        } else if (cid == 0xAFFF) {
            M3DSMaterial mat;
            memset(&mat, 0, sizeof(mat));
            parse_material(buf, cs, ce, &mat);
            M3DSMaterial *arr = (M3DSMaterial *)realloc(
                m->materials, (size_t)(m->material_count + 1) * sizeof(M3DSMaterial));
            if (arr) {
                m->materials = arr;
                m->materials[m->material_count++] = mat;
            }
        } else if (cid == 0x4000) {
            char name[128] = {0};
            size_t sp = rd_cstr(buf, cs, ce, name, sizeof(name));
            while (sp + 6 <= ce) {
                uint16_t scid = rd_u16(buf + sp);
                uint32_t sclen = rd_u32(buf + sp + 2);
                if (sclen < 6 || sp + sclen > ce) break;
                if (scid == 0x4100) {
                    M3DSObject obj;
                    memset(&obj, 0, sizeof(obj));
                    snprintf(obj.name, sizeof(obj.name), "%s", name);
                    parse_trimesh(buf, sp + 6, sp + sclen, &obj, m);
                    M3DSObject *arr = (M3DSObject *)realloc(
                        m->objects, (size_t)(m->object_count + 1) * sizeof(M3DSObject));
                    if (arr) {
                        m->objects = arr;
                        m->objects[m->object_count++] = obj;
                    } else {
                        free(obj.vertices);
                        free(obj.indices);
                        free(obj.face_flags);
                        for (uint32_t g = 0; g < obj.mat_group_count; ++g) {
                            free(obj.mat_groups[g].face_indices);
                        }
                        free(obj.mat_groups);
                    }
                }
                sp += sclen;
            }
        } else if (cid == 0xB000) {
            m->has_kfdata = true;
        }
        pos = ce;
    }
}

bool mesh3ds_load_memory(const uint8_t *data, size_t size, M3DSModel *out) {
    if (!data || size < 6 || !out) return false;
    memset(out, 0, sizeof(*out));
    if (rd_u16(data) != 0x4D4D) return false;
    parse_chunks(data, 0, size, out);
    return out->object_count > 0;
}

bool mesh3ds_load_vfs(const char *rel_path, M3DSModel *out) {
    uint8_t *data = NULL;
    size_t size = 0;
    if (!vfs_read_file(rel_path, &data, &size)) return false;
    bool ok = mesh3ds_load_memory(data, size, out);
    vfs_free(data);
    return ok;
}

bool mesh3ds_load_os(const char *os_path, M3DSModel *out) {
    uint8_t *data = NULL;
    size_t size = 0;
    if (!vfs_read_os_file(os_path, &data, &size)) return false;
    bool ok = mesh3ds_load_memory(data, size, out);
    vfs_free(data);
    return ok;
}

void mesh3ds_free(M3DSModel *m) {
    if (!m) return;
    for (uint32_t i = 0; i < m->object_count; ++i) {
        M3DSObject *o = &m->objects[i];
        free(o->vertices);
        free(o->indices);
        free(o->face_flags);
        for (uint32_t g = 0; g < o->mat_group_count; ++g) {
            free(o->mat_groups[g].face_indices);
        }
        free(o->mat_groups);
    }
    free(m->objects);
    free(m->materials);
    memset(m, 0, sizeof(*m));
}
