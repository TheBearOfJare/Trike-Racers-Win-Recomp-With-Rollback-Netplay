/*
 * bb_subsystems.h - Frozen C11 interface between bb_dispatch.c (runtime)
 *                   and the external subsystems:
 *                     - bb_world_* : recomp/src/world/    (@asset-re)
 *                     - bb_gfx_*   : recomp/src/gfx/      (@gfx-d3d11)
 *                     - bb_plat_*  : recomp/src/platform/ (@platform-io)
 *                     - bb_audio_* : recomp/src/platform/ (@platform-io)
 *
 * All signatures use plain C11 types (int32_t, float, const char *, void)
 * with integer handles (0 = null/invalid). bb_dispatch.c handles guest
 * stack decoding, BBStr* lifetime/release, x87 st(0) return push, and
 * __stdcall stack cleanup.
 */

#ifndef BB_SUBSYSTEMS_H
#define BB_SUBSYSTEMS_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ========================================================================== */
/* World / Scene Graph / Mesh / Collision / Camera / Light (recomp/src/world) */
/* ========================================================================== */

/* Entity & hierarchy (36 symbols; RenderWorld is in bb_gfx_*) */
void    bb_world_align_to_vector(int32_t entity, float vx, float vy, float vz, int32_t axis, float rate);
void    bb_world_capture_world(void);
int32_t bb_world_copy_entity(int32_t entity, int32_t parent);
int32_t bb_world_create_pivot(int32_t parent);
void    bb_world_entity_alpha(int32_t entity, float alpha);
void    bb_world_entity_blend(int32_t entity, int32_t blend);
void    bb_world_entity_color(int32_t entity, float r, float g, float b);
void    bb_world_entity_fx(int32_t entity, int32_t fx);
void    bb_world_entity_order(int32_t entity, int32_t order);
void    bb_world_entity_parent(int32_t entity, int32_t parent, int32_t global);
float   bb_world_entity_pitch(int32_t entity, int32_t global);
void    bb_world_entity_radius(int32_t entity, float rx, float ry);
float   bb_world_entity_roll(int32_t entity, int32_t global);
void    bb_world_entity_texture(int32_t entity, int32_t texture, int32_t frame, int32_t index);
void    bb_world_entity_type(int32_t entity, int32_t col_type, int32_t recursive);
float   bb_world_entity_x(int32_t entity, int32_t global);
float   bb_world_entity_y(int32_t entity, int32_t global);
float   bb_world_entity_yaw(int32_t entity, int32_t global);
float   bb_world_entity_z(int32_t entity, int32_t global);
void    bb_world_free_entity(int32_t entity);
int32_t bb_world_get_child(int32_t entity, int32_t index);
void    bb_world_hide_entity(int32_t entity);
void    bb_world_move_entity(int32_t entity, float x, float y, float z);
void    bb_world_point_entity(int32_t entity, int32_t target, float roll);
void    bb_world_position_entity(int32_t entity, float x, float y, float z, int32_t global);
void    bb_world_rotate_entity(int32_t entity, float pitch, float yaw, float roll, int32_t global);
void    bb_world_scale_entity(int32_t entity, float sx, float sy, float sz, int32_t global);
void    bb_world_set_anim_time(int32_t entity, float time, int32_t anim_seq);
void    bb_world_show_entity(int32_t entity);
float   bb_world_tformed_x(void);
float   bb_world_tformed_y(void);
float   bb_world_tformed_z(void);
void    bb_world_tform_point(float x, float y, float z, int32_t src_entity, int32_t dst_entity);
void    bb_world_tform_vector(float x, float y, float z, int32_t src_entity, int32_t dst_entity);
void    bb_world_translate_entity(int32_t entity, float x, float y, float z, int32_t global);
void    bb_world_turn_entity(int32_t entity, float pitch, float yaw, float roll, int32_t global);
void    bb_world_update_world(float elapsed_time);

/* Camera (10 symbols) */
void    bb_world_camera_cls_color(int32_t camera, float r, float g, float b);
void    bb_world_camera_cls_mode(int32_t camera, int32_t cls_color, int32_t cls_zbuffer);
void    bb_world_camera_fog_color(int32_t camera, float r, float g, float b);
void    bb_world_camera_fog_mode(int32_t camera, int32_t mode);
void    bb_world_camera_fog_range(int32_t camera, float near_dist, float far_dist);
int32_t bb_world_camera_pick(int32_t camera, float vx, float vy);
void    bb_world_camera_range(int32_t camera, float near_dist, float far_dist);
void    bb_world_camera_viewport(int32_t camera, int32_t x, int32_t y, int32_t w, int32_t h);
void    bb_world_camera_zoom(int32_t camera, float zoom);
int32_t bb_world_create_camera(int32_t parent);

/* Light (4 symbols) */
void    bb_world_ambient_light(float r, float g, float b);
int32_t bb_world_create_light(int32_t type, int32_t parent);
void    bb_world_light_color(int32_t light, float r, float g, float b);
void    bb_world_light_range(int32_t light, float range);

/* Collision & Picking (16 symbols) */
int32_t bb_world_collision_entity(int32_t entity, int32_t index);
float   bb_world_collision_nx(int32_t entity, int32_t index);
float   bb_world_collision_ny(int32_t entity, int32_t index);
float   bb_world_collision_nz(int32_t entity, int32_t index);
void    bb_world_collisions(int32_t src_type, int32_t dst_type, int32_t method, int32_t response);
int32_t bb_world_count_collisions(int32_t entity);
int32_t bb_world_entity_collided(int32_t entity, int32_t type);
int32_t bb_world_entity_pick(int32_t entity, float range);
void    bb_world_entity_pick_mode(int32_t entity, int32_t pick_geom, int32_t obscurer);
int32_t bb_world_line_pick(float x, float y, float z, float dx, float dy, float dz, float radius);
float   bb_world_picked_nx(void);
float   bb_world_picked_ny(void);
float   bb_world_picked_nz(void);
float   bb_world_picked_x(void);
float   bb_world_picked_y(void);
float   bb_world_picked_z(void);

/* Mesh / Surface / Sprite / Terrain (46 symbols) */
void    bb_world_add_mesh(int32_t src_mesh, int32_t dst_mesh);
int32_t bb_world_add_triangle(int32_t surface, int32_t v0, int32_t v1, int32_t v2);
int32_t bb_world_add_vertex(int32_t surface, float x, float y, float z, float u, float v, float w);
void    bb_world_clear_surface(int32_t surface, int32_t clear_verts, int32_t clear_tris);
int32_t bb_world_copy_mesh(int32_t mesh, int32_t parent);
int32_t bb_world_count_surfaces(int32_t mesh);
int32_t bb_world_count_vertices(int32_t surface);
int32_t bb_world_create_cube(int32_t parent);
int32_t bb_world_create_cylinder(int32_t segments, int32_t solid, int32_t parent);
int32_t bb_world_create_mesh(int32_t parent);
int32_t bb_world_create_plane(int32_t segments, int32_t parent);
int32_t bb_world_create_sphere(int32_t segments, int32_t parent);
int32_t bb_world_create_sprite(int32_t parent);
int32_t bb_world_create_surface(int32_t mesh, int32_t brush);
int32_t bb_world_create_terrain(int32_t grid_size, int32_t parent);
void    bb_world_flip_mesh(int32_t mesh);
int32_t bb_world_get_surface(int32_t mesh, int32_t surface_index);
int32_t bb_world_load_anim_mesh(const char *file, int32_t parent);
int32_t bb_world_load_mesh(const char *file, int32_t parent);
int32_t bb_world_load_sprite(const char *file, int32_t tex_flags, int32_t parent);
float   bb_world_mesh_height(int32_t mesh);
float   bb_world_mesh_width(int32_t mesh);
void    bb_world_modify_terrain(int32_t terrain, int32_t tx, int32_t tz, float height, int32_t realtime);
void    bb_world_paint_surface(int32_t surface, int32_t brush);
void    bb_world_position_mesh(int32_t mesh, float x, float y, float z);
void    bb_world_rotate_mesh(int32_t mesh, float pitch, float yaw, float roll);
void    bb_world_rotate_sprite(int32_t sprite, float angle);
void    bb_world_scale_mesh(int32_t mesh, float sx, float sy, float sz);
void    bb_world_scale_sprite(int32_t sprite, float sx, float sy);
void    bb_world_sprite_view_mode(int32_t sprite, int32_t view_mode);
void    bb_world_terrain_detail(int32_t terrain, int32_t detail_level, int32_t morph);
float   bb_world_terrain_height(int32_t terrain, int32_t tx, int32_t tz);
void    bb_world_terrain_shading(int32_t terrain, int32_t enable);
float   bb_world_terrain_y(int32_t terrain, float wx, float wy, float wz);
void    bb_world_update_normals(int32_t mesh);
float   bb_world_vertex_blue(int32_t surface, int32_t index);
void    bb_world_vertex_color(int32_t surface, int32_t index, float r, float g, float b, float a);
void    bb_world_vertex_coords(int32_t surface, int32_t index, float x, float y, float z);
float   bb_world_vertex_green(int32_t surface, int32_t index);
float   bb_world_vertex_nx(int32_t surface, int32_t index);
float   bb_world_vertex_ny(int32_t surface, int32_t index);
float   bb_world_vertex_nz(int32_t surface, int32_t index);
float   bb_world_vertex_red(int32_t surface, int32_t index);
float   bb_world_vertex_x(int32_t surface, int32_t index);
float   bb_world_vertex_y(int32_t surface, int32_t index);
float   bb_world_vertex_z(int32_t surface, int32_t index);

/* Brush (6 symbols; textures live in bb_gfx_*) */
void    bb_world_brush_fx(int32_t brush, int32_t fx);
void    bb_world_brush_texture(int32_t brush, int32_t texture, int32_t frame, int32_t index);
int32_t bb_world_create_brush(float r, float g, float b);
void    bb_world_free_brush(int32_t brush);
int32_t bb_world_get_brush_texture(int32_t brush, int32_t index);
int32_t bb_world_load_brush(const char *file, int32_t tex_flags, float u_scale, float v_scale);

/* ========================================================================== */
/* Graphics 2D, Textures & RenderWorld (recomp/src/gfx)                       */
/* ========================================================================== */

int32_t bb_gfx_back_buffer(void);
void    bb_gfx_cls_color(int32_t r, int32_t g, int32_t b);
void    bb_gfx_color(int32_t r, int32_t g, int32_t b);
void    bb_gfx_copy_rect(int32_t sx, int32_t sy, int32_t w, int32_t h, int32_t dx, int32_t dy, int32_t src_buf, int32_t dst_buf);
int32_t bb_gfx_count_gfx_modes(void);
void    bb_gfx_draw_image(int32_t image, int32_t x, int32_t y, int32_t frame);
void    bb_gfx_flip(int32_t vwait);
void    bb_gfx_free_image(int32_t image);
int32_t bb_gfx_mode_depth(int32_t mode);
int32_t bb_gfx_mode_height(int32_t mode);
int32_t bb_gfx_mode_width(int32_t mode);
void    bb_gfx_graphics3d(int32_t width, int32_t height, int32_t depth, int32_t mode);
int32_t bb_gfx_graphics_height(void);
int32_t bb_gfx_graphics_width(void);
int32_t bb_gfx_image_height(int32_t image);
int32_t bb_gfx_image_width(int32_t image);
int32_t bb_gfx_load_image(const char *file);
void    bb_gfx_mid_handle(int32_t image);
void    bb_gfx_rect(int32_t x, int32_t y, int32_t w, int32_t h, int32_t solid);
void    bb_gfx_set_buffer(int32_t buffer);
void    bb_gfx_vwait(int32_t frames);
void    bb_gfx_render_world(float tween);

/* Textures (9 symbols) */
void    bb_gfx_clear_texture_filters(void);
int32_t bb_gfx_create_texture(int32_t width, int32_t height, int32_t flags, int32_t frames);
void    bb_gfx_free_texture(int32_t texture);
int32_t bb_gfx_load_anim_texture(const char *file, int32_t flags, int32_t w, int32_t h, int32_t first, int32_t count);
int32_t bb_gfx_load_texture(const char *file, int32_t flags);
void    bb_gfx_position_texture(int32_t texture, float u_off, float v_off);
void    bb_gfx_rotate_texture(int32_t texture, float angle);
void    bb_gfx_scale_texture(int32_t texture, float u_scale, float v_scale);
int32_t bb_gfx_texture_buffer(int32_t texture, int32_t frame);

/* ========================================================================== */
/* Platform / Input / Window (recomp/src/platform)                            */
/* ========================================================================== */

void    bb_plat_flush_joy(void);
void    bb_plat_flush_keys(void);
void    bb_plat_flush_mouse(void);
int32_t bb_plat_get_key(void);
void    bb_plat_hide_pointer(void);
int32_t bb_plat_joy_down(int32_t button, int32_t port);
int32_t bb_plat_joy_hit(int32_t button, int32_t port);
int32_t bb_plat_joy_type(int32_t port);
int32_t bb_plat_joy_x_dir(int32_t port);
int32_t bb_plat_joy_y_dir(int32_t port);
int32_t bb_plat_key_down(int32_t key);
int32_t bb_plat_key_hit(int32_t key);
int32_t bb_plat_mouse_down(int32_t button);
int32_t bb_plat_mouse_hit(int32_t button);
int32_t bb_plat_mouse_x(void);
int32_t bb_plat_mouse_x_speed(void);
int32_t bb_plat_mouse_y(void);
int32_t bb_plat_mouse_y_speed(void);
int32_t bb_plat_mouse_z(void);
void    bb_plat_move_mouse(int32_t x, int32_t y);
void    bb_plat_app_title(const char *title, const char *close_prompt);
uint32_t bb_plat_monotonic_ms(void);

/* ========================================================================== */
/* Audio (recomp/src/platform)                                                */
/* ========================================================================== */

int32_t bb_audio_create_listener(int32_t parent, float rolloff, float doppler, float dist_scale);
int32_t bb_audio_emit_sound(int32_t sound, int32_t entity);
void    bb_audio_free_sound(int32_t sound);
int32_t bb_audio_load_3d_sound(const char *file);

#ifdef __cplusplus
}
#endif

#endif /* BB_SUBSYSTEMS_H */
