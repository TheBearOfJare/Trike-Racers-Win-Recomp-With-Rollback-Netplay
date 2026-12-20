/*
 * bb_world_api.c - Implements every bb_world_* symbol declared in
 *                  recomp/src/runtime/bb_subsystems.h, forwarding to the
 *                  active BBWorld instance.
 */
#include "../runtime/bb_subsystems.h"
#include "bb_world.h"
#include "bb_mesh.h"
#include "bb_collision.h"

static BBWorld *g_active_world = 0;

void bb_world_set_active(BBWorld *w) { g_active_world = w; }
BBWorld *bb_world_get_active(void)   { return g_active_world; }

static BBWorld *W(void) {
    if (!g_active_world) g_active_world = bb_world_create();
    return g_active_world;
}

/* Entity & hierarchy */
void    bb_world_align_to_vector(int32_t e, float vx, float vy, float vz, int32_t axis, float rate) { bb_align_to_vector(W(), e, vx, vy, vz, axis, rate); }
void    bb_world_capture_world(void)                                                                 { bb_capture_world(W()); }
int32_t bb_world_copy_entity(int32_t e, int32_t parent)                                              { return bb_copy_entity(W(), e, parent); }
int32_t bb_world_create_pivot(int32_t parent)                                                        { return bb_create_pivot(W(), parent); }
void    bb_world_entity_alpha(int32_t e, float alpha)                                                { bb_entity_alpha(W(), e, alpha); }
void    bb_world_entity_blend(int32_t e, int32_t blend)                                              { bb_entity_blend(W(), e, blend); }
void    bb_world_entity_color(int32_t e, float r, float g, float b)                                  { bb_entity_color(W(), e, r, g, b); }
void    bb_world_entity_fx(int32_t e, int32_t fx)                                                    { bb_entity_fx(W(), e, fx); }
void    bb_world_entity_order(int32_t e, int32_t order)                                              { bb_entity_order(W(), e, order); }
void    bb_world_entity_parent(int32_t e, int32_t parent, int32_t global)                            { bb_entity_parent(W(), e, parent, global); }
float   bb_world_entity_pitch(int32_t e, int32_t global)                                             { return bb_entity_pitch(W(), e, global); }
void    bb_world_entity_radius(int32_t e, float rx, float ry)                                        { bb_entity_radius(W(), e, rx, ry); }
float   bb_world_entity_roll(int32_t e, int32_t global)                                              { return bb_entity_roll(W(), e, global); }
void    bb_world_entity_texture(int32_t e, int32_t tex, int32_t frame, int32_t idx)                  { bb_entity_texture(W(), e, tex, frame, idx); }
void    bb_world_entity_type(int32_t e, int32_t ctype, int32_t rec)                                  { bb_entity_type(W(), e, ctype, rec); }
float   bb_world_entity_x(int32_t e, int32_t global)                                                 { return bb_entity_x(W(), e, global); }
float   bb_world_entity_y(int32_t e, int32_t global)                                                 { return bb_entity_y(W(), e, global); }
float   bb_world_entity_yaw(int32_t e, int32_t global)                                               { return bb_entity_yaw(W(), e, global); }
float   bb_world_entity_z(int32_t e, int32_t global)                                                 { return bb_entity_z(W(), e, global); }
void    bb_world_free_entity(int32_t e)                                                              { bb_free_entity(W(), e); }
int32_t bb_world_get_child(int32_t e, int32_t index)                                                 { return bb_get_child(W(), e, index); }
void    bb_world_hide_entity(int32_t e)                                                              { bb_hide_entity(W(), e); }
void    bb_world_move_entity(int32_t e, float x, float y, float z)                                   { bb_move_entity(W(), e, x, y, z); }
void    bb_world_point_entity(int32_t e, int32_t target, float roll)                                 { bb_point_entity(W(), e, target, roll); }
void    bb_world_position_entity(int32_t e, float x, float y, float z, int32_t global)               { bb_position_entity(W(), e, x, y, z, global); }
void    bb_world_rotate_entity(int32_t e, float p, float y, float r, int32_t global)                 { bb_rotate_entity(W(), e, p, y, r, global); }
void    bb_world_scale_entity(int32_t e, float sx, float sy, float sz, int32_t global)               { bb_scale_entity(W(), e, sx, sy, sz, global); }
void    bb_world_set_anim_time(int32_t e, float time, int32_t seq)                                   { bb_set_anim_time(W(), e, time, seq); }
void    bb_world_show_entity(int32_t e)                                                              { bb_show_entity(W(), e); }
float   bb_world_tformed_x(void)                                                                     { return bb_tformed_x(W()); }
float   bb_world_tformed_y(void)                                                                     { return bb_tformed_y(W()); }
float   bb_world_tformed_z(void)                                                                     { return bb_tformed_z(W()); }
void    bb_world_tform_point(float x, float y, float z, int32_t src, int32_t dst)                    { bb_tform_point(W(), x, y, z, src, dst); }
void    bb_world_tform_vector(float x, float y, float z, int32_t src, int32_t dst)                   { bb_tform_vector(W(), x, y, z, src, dst); }
void    bb_world_translate_entity(int32_t e, float x, float y, float z, int32_t global)              { bb_translate_entity(W(), e, x, y, z, global); }
void    bb_world_turn_entity(int32_t e, float p, float y, float r, int32_t global)                   { bb_turn_entity(W(), e, p, y, r, global); }
void    bb_world_update_world(float elapsed)                                                         { bb_update_world(W(), elapsed); }

/* Camera */
void    bb_world_camera_cls_color(int32_t c, float r, float g, float b)              { bb_camera_cls_color(W(), c, r, g, b); }
void    bb_world_camera_cls_mode(int32_t c, int32_t cc, int32_t cz)                  { bb_camera_cls_mode(W(), c, cc, cz); }
void    bb_world_camera_fog_color(int32_t c, float r, float g, float b)              { bb_camera_fog_color(W(), c, r, g, b); }
void    bb_world_camera_fog_mode(int32_t c, int32_t mode)                            { bb_camera_fog_mode(W(), c, mode); }
void    bb_world_camera_fog_range(int32_t c, float n, float f)                       { bb_camera_fog_range(W(), c, n, f); }
int32_t bb_world_camera_pick(int32_t c, float vx, float vy)                          { return bb_camera_pick(W(), c, vx, vy); }
void    bb_world_camera_range(int32_t c, float n, float f)                           { bb_camera_range(W(), c, n, f); }
void    bb_world_camera_viewport(int32_t c, int32_t x, int32_t y, int32_t w, int32_t h) { bb_camera_viewport(W(), c, x, y, w, h); }
void    bb_world_camera_zoom(int32_t c, float zoom)                                  { bb_camera_zoom(W(), c, zoom); }
int32_t bb_world_create_camera(int32_t parent)                                       { return bb_create_camera(W(), parent); }

/* Light */
void    bb_world_ambient_light(float r, float g, float b)                            { bb_ambient_light(W(), r, g, b); }
int32_t bb_world_create_light(int32_t type, int32_t parent)                          { return bb_create_light(W(), type, parent); }
void    bb_world_light_color(int32_t l, float r, float g, float b)                   { bb_light_color(W(), l, r, g, b); }
void    bb_world_light_range(int32_t l, float range)                                 { bb_light_range(W(), l, range); }

/* Collision & Picking */
int32_t bb_world_collision_entity(int32_t e, int32_t i)                              { return bb_collision_entity(W(), e, i); }
float   bb_world_collision_nx(int32_t e, int32_t i)                                  { return bb_collision_nx(W(), e, i); }
float   bb_world_collision_ny(int32_t e, int32_t i)                                  { return bb_collision_ny(W(), e, i); }
float   bb_world_collision_nz(int32_t e, int32_t i)                                  { return bb_collision_nz(W(), e, i); }
void    bb_world_collisions(int32_t s, int32_t d, int32_t m, int32_t r)              { bb_collisions(W(), s, d, m, r); }
int32_t bb_world_count_collisions(int32_t e)                                         { return bb_count_collisions(W(), e); }
int32_t bb_world_entity_collided(int32_t e, int32_t t)                               { return bb_entity_collided(W(), e, t); }
int32_t bb_world_entity_pick(int32_t e, float range)                                 { return bb_entity_pick(W(), e, range); }
void    bb_world_entity_pick_mode(int32_t e, int32_t g, int32_t obs)                 { bb_entity_pick_mode(W(), e, g, obs); }
int32_t bb_world_line_pick(float x, float y, float z, float dx, float dy, float dz, float r) { return bb_line_pick(W(), x, y, z, dx, dy, dz, r); }
float   bb_world_picked_nx(void)                                                     { return bb_picked_nx(W()); }
float   bb_world_picked_ny(void)                                                     { return bb_picked_ny(W()); }
float   bb_world_picked_nz(void)                                                     { return bb_picked_nz(W()); }
float   bb_world_picked_x(void)                                                      { return bb_picked_x(W()); }
float   bb_world_picked_y(void)                                                      { return bb_picked_y(W()); }
float   bb_world_picked_z(void)                                                      { return bb_picked_z(W()); }

/* Mesh / Surface / Sprite / Terrain */
void    bb_world_add_mesh(int32_t s, int32_t d)                                      { bb_add_mesh(W(), s, d); }
int32_t bb_world_add_triangle(int32_t s, int32_t v0, int32_t v1, int32_t v2)         { return bb_add_triangle(W(), s, v0, v1, v2); }
int32_t bb_world_add_vertex(int32_t s, float x, float y, float z, float u, float v, float w) { return bb_add_vertex(W(), s, x, y, z, u, v, w); }
void    bb_world_clear_surface(int32_t s, int32_t cv, int32_t ct)                    { bb_clear_surface(W(), s, cv, ct); }
int32_t bb_world_copy_mesh(int32_t m, int32_t p)                                     { return bb_copy_mesh(W(), m, p); }
int32_t bb_world_count_surfaces(int32_t m)                                           { return bb_count_surfaces(W(), m); }
int32_t bb_world_count_vertices(int32_t s)                                           { return bb_count_vertices(W(), s); }
int32_t bb_world_create_cube(int32_t p)                                              { return bb_create_cube(W(), p); }
int32_t bb_world_create_cylinder(int32_t segs, int32_t solid, int32_t p)             { return bb_create_cylinder(W(), segs, solid, p); }
int32_t bb_world_create_mesh(int32_t p)                                              { return bb_create_mesh(W(), p); }
int32_t bb_world_create_plane(int32_t segs, int32_t p)                               { return bb_create_plane(W(), segs, p); }
int32_t bb_world_create_sphere(int32_t segs, int32_t p)                              { return bb_create_sphere(W(), segs, p); }
int32_t bb_world_create_sprite(int32_t p)                                            { return bb_create_sprite(W(), p); }
int32_t bb_world_create_surface(int32_t m, int32_t br)                               { return bb_create_surface(W(), m, br); }
int32_t bb_world_create_terrain(int32_t gs, int32_t p)                               { return bb_create_terrain(W(), gs, p); }
void    bb_world_flip_mesh(int32_t m)                                                { bb_flip_mesh(W(), m); }
int32_t bb_world_get_surface(int32_t m, int32_t idx)                                 { return bb_get_surface(W(), m, idx); }
int32_t bb_world_load_anim_mesh(const char *f, int32_t p)                            { return bb_load_anim_mesh(W(), f, p); }
int32_t bb_world_load_mesh(const char *f, int32_t p)                                 { return bb_load_mesh(W(), f, p); }
int32_t bb_world_load_sprite(const char *f, int32_t fl, int32_t p)                   { return bb_load_sprite(W(), f, fl, p); }
float   bb_world_mesh_height(int32_t m)                                              { return bb_mesh_height(W(), m); }
float   bb_world_mesh_width(int32_t m)                                               { return bb_mesh_width(W(), m); }
void    bb_world_modify_terrain(int32_t t, int32_t tx, int32_t tz, float h, int32_t rt) { bb_modify_terrain(W(), t, tx, tz, h, rt); }
void    bb_world_paint_surface(int32_t s, int32_t br)                                { bb_paint_surface(W(), s, br); }
void    bb_world_position_mesh(int32_t m, float x, float y, float z)                 { bb_position_mesh(W(), m, x, y, z); }
void    bb_world_rotate_mesh(int32_t m, float p, float y, float r)                   { bb_rotate_mesh(W(), m, p, y, r); }
void    bb_world_rotate_sprite(int32_t s, float a)                                   { bb_rotate_sprite(W(), s, a); }
void    bb_world_scale_mesh(int32_t m, float sx, float sy, float sz)                 { bb_scale_mesh(W(), m, sx, sy, sz); }
void    bb_world_scale_sprite(int32_t s, float sx, float sy)                         { bb_scale_sprite(W(), s, sx, sy); }
void    bb_world_sprite_view_mode(int32_t s, int32_t mode)                           { bb_sprite_view_mode(W(), s, mode); }
void    bb_world_terrain_detail(int32_t t, int32_t d, int32_t morph)                 { bb_terrain_detail(W(), t, d, morph); }
float   bb_world_terrain_height(int32_t t, int32_t tx, int32_t tz)                   { return bb_terrain_height(W(), t, tx, tz); }
void    bb_world_terrain_shading(int32_t t, int32_t en)                              { bb_terrain_shading(W(), t, en); }
float   bb_world_terrain_y(int32_t t, float wx, float wy, float wz)                  { return bb_terrain_y(W(), t, wx, wy, wz); }
void    bb_world_update_normals(int32_t m)                                           { bb_update_normals(W(), m); }
float   bb_world_vertex_blue(int32_t s, int32_t i)                                   { return bb_vertex_blue(W(), s, i); }
void    bb_world_vertex_color(int32_t s, int32_t i, float r, float g, float b, float a) { bb_vertex_color(W(), s, i, r, g, b, a); }
void    bb_world_vertex_coords(int32_t s, int32_t i, float x, float y, float z)      { bb_vertex_coords(W(), s, i, x, y, z); }
float   bb_world_vertex_green(int32_t s, int32_t i)                                  { return bb_vertex_green(W(), s, i); }
float   bb_world_vertex_nx(int32_t s, int32_t i)                                     { return bb_vertex_nx(W(), s, i); }
float   bb_world_vertex_ny(int32_t s, int32_t i)                                     { return bb_vertex_ny(W(), s, i); }
float   bb_world_vertex_nz(int32_t s, int32_t i)                                     { return bb_vertex_nz(W(), s, i); }
float   bb_world_vertex_red(int32_t s, int32_t i)                                    { return bb_vertex_red(W(), s, i); }
float   bb_world_vertex_x(int32_t s, int32_t i)                                      { return bb_vertex_x(W(), s, i); }
float   bb_world_vertex_y(int32_t s, int32_t i)                                      { return bb_vertex_y(W(), s, i); }
float   bb_world_vertex_z(int32_t s, int32_t i)                                      { return bb_vertex_z(W(), s, i); }

/* Brush */
void    bb_world_brush_fx(int32_t br, int32_t fx)                                    { bb_brush_fx(W(), br, fx); }
void    bb_world_brush_texture(int32_t br, int32_t tex, int32_t frame, int32_t idx)  { bb_brush_texture(W(), br, tex, frame, idx); }
int32_t bb_world_create_brush(float r, float g, float b)                             { return bb_create_brush(W(), r, g, b); }
void    bb_world_free_brush(int32_t br)                                              { bb_free_brush(W(), br); }
int32_t bb_world_get_brush_texture(int32_t br, int32_t idx)                          { return bb_get_brush_texture(W(), br, idx); }
int32_t bb_world_load_brush(const char *f, int32_t fl, float u, float v)             { return bb_load_brush(W(), f, fl, u, v); }

