/*
 * bb_runtime.c - BBState lifecycle and runtime initialization.
 *
 * Define BB_RUNTIME_STUBS when compiling a standalone runtime test without
 * linking recomp/src/world, recomp/src/gfx, or recomp/src/platform.
 */

#include "bb_runtime.h"

#include <stdlib.h>
#include <string.h>

int bb_state_init(BBState *s, uint32_t mem_size) {
    if (!s) return 0;
    if (mem_size == 0u) mem_size = BB_MEM_SIZE;
    if (mem_size < BB_MEM_SIZE) return 0;

    memset(s, 0, sizeof(*s));
    s->mem = (uint8_t *)calloc(1u, mem_size);
    if (!s->mem) return 0;
    s->mem_size = mem_size;

    s->esp = BB_STACK_TOP;
    s->ebp = BB_STACK_TOP;
    s->fpu_top = 0;
    s->fpu_cw  = BB_FPU_CW_DEFAULT;
    s->fpu_sw  = 0u;
    s->sim_rng_state = 0x1234u;
    s->fx_rng_state  = 0x5678u;

    bb_arenas_init(s);
    bb_obj_system_init(s);
    bb_file_system_init();
    return 1;
}

void bb_state_destroy(BBState *s) {
    if (!s) return;
    bb_file_system_shutdown();
    if (s->mem) {
        free(s->mem);
        s->mem = NULL;
    }
    s->mem_size = 0u;
}

void bb_runtime_load_data(BBState *s, const void *data, uint32_t size) {
    if (!s || !s->mem || !data) return;
    if (size > BB_DATA_SIZE) size = BB_DATA_SIZE;
    memcpy(s->mem + BB_DATA_BASE, data, size);
    s->arena.data_used = size;
}

void bb_runtime_reset(BBState *s) {
    if (!s || !s->mem) return;
    s->esp = BB_STACK_TOP;
    s->ebp = BB_STACK_TOP;
    s->fpu_top = 0;
    s->fpu_cw = BB_FPU_CW_DEFAULT;
    s->fpu_sw = 0u;
    s->sim_tick = 0u;
    s->g_sim_time_ms = s->sim_base_ms;
    s->should_quit = 0u;
    bb_arenas_init(s);
    bb_obj_system_init(s);
    bb_file_system_shutdown();
    bb_file_system_init();
}

/* -------------------------------------------------------------------------- */
/* Optional Stubs for Standalone Runtime Testing                              */
/* -------------------------------------------------------------------------- */
#ifdef BB_RUNTIME_STUBS

void    bb_world_align_to_vector(int32_t e, float vx, float vy, float vz, int32_t a, float r) { (void)e;(void)vx;(void)vy;(void)vz;(void)a;(void)r; }
void    bb_world_capture_world(void) {}
int32_t bb_world_copy_entity(int32_t e, int32_t p) { (void)e;(void)p; return 0; }
int32_t bb_world_create_pivot(int32_t p) { (void)p; return 0; }
void    bb_world_entity_alpha(int32_t e, float a) { (void)e;(void)a; }
void    bb_world_entity_blend(int32_t e, int32_t b) { (void)e;(void)b; }
void    bb_world_entity_color(int32_t e, float r, float g, float b) { (void)e;(void)r;(void)g;(void)b; }
void    bb_world_entity_fx(int32_t e, int32_t fx) { (void)e;(void)fx; }
void    bb_world_entity_order(int32_t e, int32_t o) { (void)e;(void)o; }
void    bb_world_entity_parent(int32_t e, int32_t p, int32_t g) { (void)e;(void)p;(void)g; }
float   bb_world_entity_pitch(int32_t e, int32_t g) { (void)e;(void)g; return 0.0f; }
void    bb_world_entity_radius(int32_t e, float rx, float ry) { (void)e;(void)rx;(void)ry; }
float   bb_world_entity_roll(int32_t e, int32_t g) { (void)e;(void)g; return 0.0f; }
void    bb_world_entity_texture(int32_t e, int32_t t, int32_t f, int32_t i) { (void)e;(void)t;(void)f;(void)i; }
void    bb_world_entity_type(int32_t e, int32_t ct, int32_t r) { (void)e;(void)ct;(void)r; }
float   bb_world_entity_x(int32_t e, int32_t g) { (void)e;(void)g; return 0.0f; }
float   bb_world_entity_y(int32_t e, int32_t g) { (void)e;(void)g; return 0.0f; }
float   bb_world_entity_yaw(int32_t e, int32_t g) { (void)e;(void)g; return 0.0f; }
float   bb_world_entity_z(int32_t e, int32_t g) { (void)e;(void)g; return 0.0f; }
void    bb_world_free_entity(int32_t e) { (void)e; }
int32_t bb_world_get_child(int32_t e, int32_t i) { (void)e;(void)i; return 0; }
void    bb_world_hide_entity(int32_t e) { (void)e; }
void    bb_world_move_entity(int32_t e, float x, float y, float z) { (void)e;(void)x;(void)y;(void)z; }
void    bb_world_point_entity(int32_t e, int32_t t, float r) { (void)e;(void)t;(void)r; }
void    bb_world_position_entity(int32_t e, float x, float y, float z, int32_t g) { (void)e;(void)x;(void)y;(void)z;(void)g; }
void    bb_world_rotate_entity(int32_t e, float p, float y, float r, int32_t g) { (void)e;(void)p;(void)y;(void)r;(void)g; }
void    bb_world_scale_entity(int32_t e, float x, float y, float z, int32_t g) { (void)e;(void)x;(void)y;(void)z;(void)g; }
void    bb_world_set_anim_time(int32_t e, float t, int32_t s) { (void)e;(void)t;(void)s; }
void    bb_world_show_entity(int32_t e) { (void)e; }
float   bb_world_tformed_x(void) { return 0.0f; }
float   bb_world_tformed_y(void) { return 0.0f; }
float   bb_world_tformed_z(void) { return 0.0f; }
void    bb_world_tform_point(float x, float y, float z, int32_t s, int32_t d) { (void)x;(void)y;(void)z;(void)s;(void)d; }
void    bb_world_tform_vector(float x, float y, float z, int32_t s, int32_t d) { (void)x;(void)y;(void)z;(void)s;(void)d; }
void    bb_world_translate_entity(int32_t e, float x, float y, float z, int32_t g) { (void)e;(void)x;(void)y;(void)z;(void)g; }
void    bb_world_turn_entity(int32_t e, float p, float y, float r, int32_t g) { (void)e;(void)p;(void)y;(void)r;(void)g; }
void    bb_world_update_world(float dt) { (void)dt; }

void    bb_world_camera_cls_color(int32_t c, float r, float g, float b) { (void)c;(void)r;(void)g;(void)b; }
void    bb_world_camera_cls_mode(int32_t c, int32_t cc, int32_t cz) { (void)c;(void)cc;(void)cz; }
void    bb_world_camera_fog_color(int32_t c, float r, float g, float b) { (void)c;(void)r;(void)g;(void)b; }
void    bb_world_camera_fog_mode(int32_t c, int32_t m) { (void)c;(void)m; }
void    bb_world_camera_fog_range(int32_t c, float n, float f) { (void)c;(void)n;(void)f; }
int32_t bb_world_camera_pick(int32_t c, float vx, float vy) { (void)c;(void)vx;(void)vy; return 0; }
void    bb_world_camera_range(int32_t c, float n, float f) { (void)c;(void)n;(void)f; }
void    bb_world_camera_viewport(int32_t c, int32_t x, int32_t y, int32_t w, int32_t h) { (void)c;(void)x;(void)y;(void)w;(void)h; }
void    bb_world_camera_zoom(int32_t c, float z) { (void)c;(void)z; }
int32_t bb_world_create_camera(int32_t p) { (void)p; return 0; }

void    bb_world_ambient_light(float r, float g, float b) { (void)r;(void)g;(void)b; }
int32_t bb_world_create_light(int32_t t, int32_t p) { (void)t;(void)p; return 0; }
void    bb_world_light_color(int32_t l, float r, float g, float b) { (void)l;(void)r;(void)g;(void)b; }
void    bb_world_light_range(int32_t l, float r) { (void)l;(void)r; }

int32_t bb_world_collision_entity(int32_t e, int32_t i) { (void)e;(void)i; return 0; }
float   bb_world_collision_nx(int32_t e, int32_t i) { (void)e;(void)i; return 0.0f; }
float   bb_world_collision_ny(int32_t e, int32_t i) { (void)e;(void)i; return 0.0f; }
float   bb_world_collision_nz(int32_t e, int32_t i) { (void)e;(void)i; return 0.0f; }
void    bb_world_collisions(int32_t s, int32_t d, int32_t m, int32_t r) { (void)s;(void)d;(void)m;(void)r; }
int32_t bb_world_count_collisions(int32_t e) { (void)e; return 0; }
int32_t bb_world_entity_collided(int32_t e, int32_t t) { (void)e;(void)t; return 0; }
int32_t bb_world_entity_pick(int32_t e, float r) { (void)e;(void)r; return 0; }
void    bb_world_entity_pick_mode(int32_t e, int32_t g, int32_t o) { (void)e;(void)g;(void)o; }
int32_t bb_world_line_pick(float x, float y, float z, float dx, float dy, float dz, float r) { (void)x;(void)y;(void)z;(void)dx;(void)dy;(void)dz;(void)r; return 0; }
float   bb_world_picked_nx(void) { return 0.0f; }
float   bb_world_picked_ny(void) { return 0.0f; }
float   bb_world_picked_nz(void) { return 0.0f; }
float   bb_world_picked_x(void) { return 0.0f; }
float   bb_world_picked_y(void) { return 0.0f; }
float   bb_world_picked_z(void) { return 0.0f; }

void    bb_world_add_mesh(int32_t s, int32_t d) { (void)s;(void)d; }
int32_t bb_world_add_triangle(int32_t s, int32_t v0, int32_t v1, int32_t v2) { (void)s;(void)v0;(void)v1;(void)v2; return 0; }
int32_t bb_world_add_vertex(int32_t s, float x, float y, float z, float u, float v, float w) { (void)s;(void)x;(void)y;(void)z;(void)u;(void)v;(void)w; return 0; }
void    bb_world_clear_surface(int32_t s, int32_t cv, int32_t ct) { (void)s;(void)cv;(void)ct; }
int32_t bb_world_copy_mesh(int32_t m, int32_t p) { (void)m;(void)p; return 0; }
int32_t bb_world_count_surfaces(int32_t m) { (void)m; return 0; }
int32_t bb_world_count_vertices(int32_t s) { (void)s; return 0; }
int32_t bb_world_create_cube(int32_t p) { (void)p; return 0; }
int32_t bb_world_create_cylinder(int32_t s, int32_t sol, int32_t p) { (void)s;(void)sol;(void)p; return 0; }
int32_t bb_world_create_mesh(int32_t p) { (void)p; return 0; }
int32_t bb_world_create_plane(int32_t s, int32_t p) { (void)s;(void)p; return 0; }
int32_t bb_world_create_sphere(int32_t s, int32_t p) { (void)s;(void)p; return 0; }
int32_t bb_world_create_sprite(int32_t p) { (void)p; return 0; }
int32_t bb_world_create_surface(int32_t m, int32_t b) { (void)m;(void)b; return 0; }
int32_t bb_world_create_terrain(int32_t g, int32_t p) { (void)g;(void)p; return 0; }
void    bb_world_flip_mesh(int32_t m) { (void)m; }
int32_t bb_world_get_surface(int32_t m, int32_t i) { (void)m;(void)i; return 0; }
int32_t bb_world_load_anim_mesh(const char *f, int32_t p) { (void)f;(void)p; return 0; }
int32_t bb_world_load_mesh(const char *f, int32_t p) { (void)f;(void)p; return 0; }
int32_t bb_world_load_sprite(const char *f, int32_t tf, int32_t p) { (void)f;(void)tf;(void)p; return 0; }
float   bb_world_mesh_height(int32_t m) { (void)m; return 0.0f; }
float   bb_world_mesh_width(int32_t m) { (void)m; return 0.0f; }
void    bb_world_modify_terrain(int32_t t, int32_t x, int32_t z, float h, int32_t rt) { (void)t;(void)x;(void)z;(void)h;(void)rt; }
void    bb_world_paint_surface(int32_t s, int32_t b) { (void)s;(void)b; }
void    bb_world_position_mesh(int32_t m, float x, float y, float z) { (void)m;(void)x;(void)y;(void)z; }
void    bb_world_rotate_mesh(int32_t m, float p, float y, float r) { (void)m;(void)p;(void)y;(void)r; }
void    bb_world_rotate_sprite(int32_t s, float a) { (void)s;(void)a; }
void    bb_world_scale_mesh(int32_t m, float x, float y, float z) { (void)m;(void)x;(void)y;(void)z; }
void    bb_world_scale_sprite(int32_t s, float x, float y) { (void)s;(void)x;(void)y; }
void    bb_world_sprite_view_mode(int32_t s, int32_t vm) { (void)s;(void)vm; }
void    bb_world_terrain_detail(int32_t t, int32_t d, int32_t m) { (void)t;(void)d;(void)m; }
float   bb_world_terrain_height(int32_t t, int32_t x, int32_t z) { (void)t;(void)x;(void)z; return 0.0f; }
void    bb_world_terrain_shading(int32_t t, int32_t e) { (void)t;(void)e; }
float   bb_world_terrain_y(int32_t t, float x, float y, float z) { (void)t;(void)x;(void)y;(void)z; return 0.0f; }
void    bb_world_update_normals(int32_t m) { (void)m; }
float   bb_world_vertex_blue(int32_t s, int32_t i) { (void)s;(void)i; return 0.0f; }
void    bb_world_vertex_color(int32_t s, int32_t i, float r, float g, float b, float a) { (void)s;(void)i;(void)r;(void)g;(void)b;(void)a; }
void    bb_world_vertex_coords(int32_t s, int32_t i, float x, float y, float z) { (void)s;(void)i;(void)x;(void)y;(void)z; }
float   bb_world_vertex_green(int32_t s, int32_t i) { (void)s;(void)i; return 0.0f; }
float   bb_world_vertex_nx(int32_t s, int32_t i) { (void)s;(void)i; return 0.0f; }
float   bb_world_vertex_ny(int32_t s, int32_t i) { (void)s;(void)i; return 0.0f; }
float   bb_world_vertex_nz(int32_t s, int32_t i) { (void)s;(void)i; return 0.0f; }
float   bb_world_vertex_red(int32_t s, int32_t i) { (void)s;(void)i; return 0.0f; }
float   bb_world_vertex_x(int32_t s, int32_t i) { (void)s;(void)i; return 0.0f; }
float   bb_world_vertex_y(int32_t s, int32_t i) { (void)s;(void)i; return 0.0f; }
float   bb_world_vertex_z(int32_t s, int32_t i) { (void)s;(void)i; return 0.0f; }

void    bb_world_brush_fx(int32_t b, int32_t fx) { (void)b;(void)fx; }
void    bb_world_brush_texture(int32_t b, int32_t t, int32_t f, int32_t i) { (void)b;(void)t;(void)f;(void)i; }
int32_t bb_world_create_brush(float r, float g, float b) { (void)r;(void)g;(void)b; return 0; }
void    bb_world_free_brush(int32_t b) { (void)b; }
int32_t bb_world_get_brush_texture(int32_t b, int32_t i) { (void)b;(void)i; return 0; }
int32_t bb_world_load_brush(const char *f, int32_t tf, float u, float v) { (void)f;(void)tf;(void)u;(void)v; return 0; }

int32_t bb_gfx_back_buffer(void) { return 1; }
void    bb_gfx_cls_color(int32_t r, int32_t g, int32_t b) { (void)r;(void)g;(void)b; }
void    bb_gfx_color(int32_t r, int32_t g, int32_t b) { (void)r;(void)g;(void)b; }
void    bb_gfx_copy_rect(int32_t sx, int32_t sy, int32_t w, int32_t h, int32_t dx, int32_t dy, int32_t sb, int32_t db) { (void)sx;(void)sy;(void)w;(void)h;(void)dx;(void)dy;(void)sb;(void)db; }
int32_t bb_gfx_count_gfx_modes(void) { return 1; }
void    bb_gfx_draw_image(int32_t i, int32_t x, int32_t y, int32_t f) { (void)i;(void)x;(void)y;(void)f; }
void    bb_gfx_flip(int32_t v) { (void)v; }
void    bb_gfx_free_image(int32_t i) { (void)i; }
int32_t bb_gfx_mode_depth(int32_t m) { (void)m; return 32; }
int32_t bb_gfx_mode_height(int32_t m) { (void)m; return 600; }
int32_t bb_gfx_mode_width(int32_t m) { (void)m; return 800; }
void    bb_gfx_graphics3d(int32_t w, int32_t h, int32_t d, int32_t m) { (void)w;(void)h;(void)d;(void)m; }
int32_t bb_gfx_graphics_height(void) { return 600; }
int32_t bb_gfx_graphics_width(void) { return 800; }
int32_t bb_gfx_image_height(int32_t i) { (void)i; return 0; }
int32_t bb_gfx_image_width(int32_t i) { (void)i; return 0; }
int32_t bb_gfx_load_image(const char *f) { (void)f; return 0; }
void    bb_gfx_mid_handle(int32_t i) { (void)i; }
void    bb_gfx_rect(int32_t x, int32_t y, int32_t w, int32_t h, int32_t sol) { (void)x;(void)y;(void)w;(void)h;(void)sol; }
void    bb_gfx_set_buffer(int32_t b) { (void)b; }
void    bb_gfx_vwait(int32_t f) { (void)f; }
void    bb_gfx_render_world(float t) { (void)t; }

void    bb_gfx_clear_texture_filters(void) {}
int32_t bb_gfx_create_texture(int32_t w, int32_t h, int32_t fl, int32_t fr) { (void)w;(void)h;(void)fl;(void)fr; return 0; }
void    bb_gfx_free_texture(int32_t t) { (void)t; }
int32_t bb_gfx_load_anim_texture(const char *f, int32_t fl, int32_t w, int32_t h, int32_t first, int32_t cnt) { (void)f;(void)fl;(void)w;(void)h;(void)first;(void)cnt; return 0; }
int32_t bb_gfx_load_texture(const char *f, int32_t fl) { (void)f;(void)fl; return 0; }
void    bb_gfx_position_texture(int32_t t, float u, float v) { (void)t;(void)u;(void)v; }
void    bb_gfx_rotate_texture(int32_t t, float a) { (void)t;(void)a; }
void    bb_gfx_scale_texture(int32_t t, float u, float v) { (void)t;(void)u;(void)v; }
int32_t bb_gfx_texture_buffer(int32_t t, int32_t f) { (void)t;(void)f; return 0; }

void    bb_plat_flush_joy(void) {}
void    bb_plat_flush_keys(void) {}
void    bb_plat_flush_mouse(void) {}
int32_t bb_plat_get_key(void) { return 0; }
void    bb_plat_hide_pointer(void) {}
int32_t bb_plat_joy_down(int32_t b, int32_t p) { (void)b;(void)p; return 0; }
int32_t bb_plat_joy_hit(int32_t b, int32_t p) { (void)b;(void)p; return 0; }
int32_t bb_plat_joy_type(int32_t p) { (void)p; return 0; }
int32_t bb_plat_joy_x_dir(int32_t p) { (void)p; return 0; }
int32_t bb_plat_joy_y_dir(int32_t p) { (void)p; return 0; }
int32_t bb_plat_key_down(int32_t k) { (void)k; return 0; }
int32_t bb_plat_key_hit(int32_t k) { (void)k; return 0; }
int32_t bb_plat_mouse_down(int32_t b) { (void)b; return 0; }
int32_t bb_plat_mouse_hit(int32_t b) { (void)b; return 0; }
int32_t bb_plat_mouse_x(void) { return 0; }
int32_t bb_plat_mouse_x_speed(void) { return 0; }
int32_t bb_plat_mouse_y(void) { return 0; }
int32_t bb_plat_mouse_y_speed(void) { return 0; }
int32_t bb_plat_mouse_z(void) { return 0; }
void    bb_plat_move_mouse(int32_t x, int32_t y) { (void)x;(void)y; }
void    bb_plat_app_title(const char *t, const char *c) { (void)t;(void)c; }
uint32_t bb_plat_monotonic_ms(void) { return 0u; }

int32_t bb_audio_create_listener(int32_t p, float r, float d, float ds) { (void)p;(void)r;(void)d;(void)ds; return 0; }
int32_t bb_audio_emit_sound(int32_t s, int32_t e) { (void)s;(void)e; return 0; }
void    bb_audio_free_sound(int32_t s) { (void)s; }
int32_t bb_audio_load_3d_sound(const char *f) { (void)f; return 0; }

#endif /* BB_RUNTIME_STUBS */
