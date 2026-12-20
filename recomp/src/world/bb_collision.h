#ifndef BB_COLLISION_H
#define BB_COLLISION_H

#include "bb_world.h"

#ifdef __cplusplus
extern "C" {
#endif

void    bb_collisions(BBWorld *w, int32_t src_type, int32_t dst_type, int32_t method, int32_t response);
void    bb_clear_collisions(BBWorld *w);
void    bb_entity_type(BBWorld *w, int32_t entity, int32_t coll_type, int32_t recursive);
void    bb_entity_radius(BBWorld *w, int32_t entity, float rx, float ry);
void    bb_entity_box(BBWorld *w, int32_t entity, float x, float y, float z, float wd, float ht, float dp);
void    bb_entity_pick_mode(BBWorld *w, int32_t entity, int32_t pick_geom, int32_t obscurer);
void    bb_reset_entity(BBWorld *w, int32_t entity);

void    bb_capture_world(BBWorld *w);
void    bb_update_world(BBWorld *w, float elapsed);

int32_t bb_count_collisions(const BBWorld *w, int32_t entity);
int32_t bb_entity_collided(const BBWorld *w, int32_t entity, int32_t type);
int32_t bb_collision_entity(const BBWorld *w, int32_t entity, int32_t index);
int32_t bb_collision_surface(const BBWorld *w, int32_t entity, int32_t index);
int32_t bb_collision_triangle(const BBWorld *w, int32_t entity, int32_t index);
float   bb_collision_x(const BBWorld *w, int32_t entity, int32_t index);
float   bb_collision_y(const BBWorld *w, int32_t entity, int32_t index);
float   bb_collision_z(const BBWorld *w, int32_t entity, int32_t index);
float   bb_collision_nx(const BBWorld *w, int32_t entity, int32_t index);
float   bb_collision_ny(const BBWorld *w, int32_t entity, int32_t index);
float   bb_collision_nz(const BBWorld *w, int32_t entity, int32_t index);
float   bb_collision_time(const BBWorld *w, int32_t entity, int32_t index);

int32_t bb_line_pick(BBWorld *w, float x, float y, float z, float dx, float dy, float dz, float radius);
int32_t bb_entity_pick(BBWorld *w, int32_t entity, float range);
int32_t bb_camera_pick(BBWorld *w, int32_t camera, float vx, float vy);
float   bb_picked_x(const BBWorld *w);
float   bb_picked_y(const BBWorld *w);
float   bb_picked_z(const BBWorld *w);
float   bb_picked_nx(const BBWorld *w);
float   bb_picked_ny(const BBWorld *w);
float   bb_picked_nz(const BBWorld *w);
int32_t bb_picked_entity(const BBWorld *w);
int32_t bb_picked_surface(const BBWorld *w);
int32_t bb_picked_triangle(const BBWorld *w);
float   bb_picked_time(const BBWorld *w);

#ifdef __cplusplus
}
#endif

#endif /* BB_COLLISION_H */

