#ifndef BB_MESH_H
#define BB_MESH_H

#include "bb_world.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- Brush Pool ---- */
int32_t bb_create_brush(BBWorld *w, float r, float g, float b);
int32_t bb_load_brush(BBWorld *w, const char *file, int32_t tex_flags, float u_scale, float v_scale);
void    bb_free_brush(BBWorld *w, int32_t brush);
void    bb_brush_color(BBWorld *w, int32_t brush, float r, float g, float b);
void    bb_brush_alpha(BBWorld *w, int32_t brush, float alpha);
void    bb_brush_fx(BBWorld *w, int32_t brush, int32_t fx);
void    bb_brush_blend(BBWorld *w, int32_t brush, int32_t blend);
void    bb_brush_texture(BBWorld *w, int32_t brush, int32_t tex, int32_t frame, int32_t index);
int32_t bb_get_brush_texture(const BBWorld *w, int32_t brush, int32_t index);

/* ---- Surface Pool ---- */
int32_t bb_create_surface(BBWorld *w, int32_t mesh, int32_t brush);
int32_t bb_count_surfaces(const BBWorld *w, int32_t mesh);
int32_t bb_get_surface(const BBWorld *w, int32_t mesh, int32_t surface_index);
void    bb_clear_surface(BBWorld *w, int32_t surface, int32_t clear_verts, int32_t clear_tris);
void    bb_paint_surface(BBWorld *w, int32_t surface, int32_t brush);
void    bb_copy_surfaces_to(BBWorld *w, int32_t src_mesh, int32_t dst_mesh);

int32_t bb_add_vertex(BBWorld *w, int32_t surface, float x, float y, float z, float u, float v, float w_coord);
int32_t bb_add_triangle(BBWorld *w, int32_t surface, int32_t v0, int32_t v1, int32_t v2);
int32_t bb_count_vertices(const BBWorld *w, int32_t surface);
int32_t bb_count_triangles(const BBWorld *w, int32_t surface);
int32_t bb_triangle_vertex(const BBWorld *w, int32_t surface, int32_t tri_idx, int32_t corner);

void    bb_vertex_coords(BBWorld *w, int32_t surface, int32_t index, float x, float y, float z);
void    bb_vertex_normal(BBWorld *w, int32_t surface, int32_t index, float nx, float ny, float nz);
void    bb_vertex_color(BBWorld *w, int32_t surface, int32_t index, float r, float g, float b, float a);
void    bb_vertex_tex_coords(BBWorld *w, int32_t surface, int32_t index, float u, float v, float w_coord, int32_t set);

float   bb_vertex_x(const BBWorld *w, int32_t surface, int32_t index);
float   bb_vertex_y(const BBWorld *w, int32_t surface, int32_t index);
float   bb_vertex_z(const BBWorld *w, int32_t surface, int32_t index);
float   bb_vertex_nx(const BBWorld *w, int32_t surface, int32_t index);
float   bb_vertex_ny(const BBWorld *w, int32_t surface, int32_t index);
float   bb_vertex_nz(const BBWorld *w, int32_t surface, int32_t index);
float   bb_vertex_red(const BBWorld *w, int32_t surface, int32_t index);
float   bb_vertex_green(const BBWorld *w, int32_t surface, int32_t index);
float   bb_vertex_blue(const BBWorld *w, int32_t surface, int32_t index);
float   bb_vertex_u(const BBWorld *w, int32_t surface, int32_t index, int32_t set);
float   bb_vertex_v(const BBWorld *w, int32_t surface, int32_t index, int32_t set);

/* ---- Mesh Primitives & Transforms ---- */
int32_t bb_create_mesh(BBWorld *w, int32_t parent);
int32_t bb_copy_mesh(BBWorld *w, int32_t mesh, int32_t parent);
int32_t bb_create_cube(BBWorld *w, int32_t parent);
int32_t bb_create_sphere(BBWorld *w, int32_t segments, int32_t parent);
int32_t bb_create_cylinder(BBWorld *w, int32_t segments, int32_t solid, int32_t parent);
int32_t bb_create_cone(BBWorld *w, int32_t segments, int32_t solid, int32_t parent);
int32_t bb_create_plane(BBWorld *w, int32_t segments, int32_t parent);
int32_t bb_create_sprite(BBWorld *w, int32_t parent);

void    bb_update_normals(BBWorld *w, int32_t mesh);
void    bb_flip_mesh(BBWorld *w, int32_t mesh);
void    bb_scale_mesh(BBWorld *w, int32_t mesh, float sx, float sy, float sz);
void    bb_rotate_mesh(BBWorld *w, int32_t mesh, float pitch, float yaw, float roll);
void    bb_position_mesh(BBWorld *w, int32_t mesh, float x, float y, float z);
void    bb_add_mesh(BBWorld *w, int32_t src_mesh, int32_t dst_mesh);
void    bb_recompute_aabb(BBWorld *w, int32_t mesh);

float   bb_mesh_width(BBWorld *w, int32_t mesh);
float   bb_mesh_height(BBWorld *w, int32_t mesh);
float   bb_mesh_depth(BBWorld *w, int32_t mesh);

/* ---- Sprites ---- */
int32_t bb_load_sprite(BBWorld *w, const char *file, int32_t tex_flags, int32_t parent);
void    bb_sprite_view_mode(BBWorld *w, int32_t sprite, int32_t mode);
void    bb_rotate_sprite(BBWorld *w, int32_t sprite, float angle);
void    bb_scale_sprite(BBWorld *w, int32_t sprite, float sx, float sy);
void    bb_handle_sprite(BBWorld *w, int32_t sprite, float hx, float hy);

/* ---- Terrain ---- */
int32_t bb_create_terrain(BBWorld *w, int32_t grid_size, int32_t parent);
void    bb_modify_terrain(BBWorld *w, int32_t terrain, int32_t tx, int32_t tz, float height, int32_t realtime);
float   bb_terrain_height(const BBWorld *w, int32_t terrain, int32_t tx, int32_t tz);
float   bb_terrain_y(BBWorld *w, int32_t terrain, float wx, float wy, float wz);
void    bb_terrain_detail(BBWorld *w, int32_t terrain, int32_t detail, int32_t morph);
void    bb_terrain_shading(BBWorld *w, int32_t terrain, int32_t enable);

/* ---- Model Loading (VFS + b3d_loader + mesh3ds_loader) ---- */
int32_t bb_load_mesh(BBWorld *w, const char *file, int32_t parent);
int32_t bb_load_anim_mesh(BBWorld *w, const char *file, int32_t parent);

#ifdef __cplusplus
}
#endif

#endif /* BB_MESH_H */

