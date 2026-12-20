#define _CRT_SECURE_NO_WARNINGS
#include "bb_world.h"
#include "bb_mesh.h"
#include "bb_collision.h"
#include "../assets/vfs.h"
#include "../runtime/bb_subsystems.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_pass = 0;
static int g_fail = 0;

static void check(bool cond, const char *label) {
    if (cond) {
        g_pass++;
    } else {
        fprintf(stderr, "[FAIL] %s\n", label);
        g_fail++;
    }
}

static bool approx(float a, float b, float eps) {
    return fabsf(a - b) <= eps;
}

static void test_hierarchy_and_tform(BBWorld *w) {
    printf("=== 1. Hierarchy & Transform Math ===\n");
    int32_t parent = bb_create_pivot(w, 0);
    int32_t child  = bb_create_pivot(w, parent);
    check(parent > 0 && child > 0, "create pivots");
    check(bb_get_parent(w, child) == parent, "child parent link");
    check(bb_count_children(w, parent) == 1 && bb_get_child(w, parent, 1) == child, "parent child link");

    bb_position_entity(w, parent, 10.0f, 2.0f, 5.0f, 0);
    bb_rotate_entity(w, parent, 0.0f, 90.0f, 0.0f, 0); /* yaw +90: +Z -> -X */
    bb_position_entity(w, child, 0.0f, 0.0f, 4.0f, 0);

    check(approx(bb_entity_x(w, child, 1), 6.0f, 1e-3f), "child world X after parent yaw +90");
    check(approx(bb_entity_y(w, child, 1), 2.0f, 1e-3f), "child world Y");
    check(approx(bb_entity_z(w, child, 1), 5.0f, 1e-3f), "child world Z");

    /* TFormPoint: child local (0,0,1) -> world (5,2,5) */
    bb_tform_point(w, 0.0f, 0.0f, 1.0f, child, 0);
    check(approx(bb_tformed_x(w), 5.0f, 1e-3f) && approx(bb_tformed_z(w), 5.0f, 1e-3f), "TFormPoint child->world");

    /* Roundtrip world -> child local */
    bb_tform_point(w, 5.0f, 2.0f, 5.0f, 0, child);
    check(approx(bb_tformed_x(w), 0.0f, 1e-3f) && approx(bb_tformed_z(w), 1.0f, 1e-3f), "TFormPoint world->child");

    /* MoveEntity moves along local forward (+Z -> -X) */
    bb_move_entity(w, parent, 0.0f, 0.0f, 3.0f);
    check(approx(bb_entity_x(w, parent, 1), 7.0f, 1e-3f), "MoveEntity local forward");

    /* EntityParent keep_global preserves world pos */
    float ox = bb_entity_x(w, child, 1), oy = bb_entity_y(w, child, 1), oz = bb_entity_z(w, child, 1);
    bb_entity_parent(w, child, 0, 1);
    check(approx(bb_entity_x(w, child, 1), ox, 1e-3f) &&
          approx(bb_entity_y(w, child, 1), oy, 1e-3f) &&
          approx(bb_entity_z(w, child, 1), oz, 1e-3f), "EntityParent keep_global");

    /* PointEntity */
    bb_position_entity(w, parent, 0.0f, 0.0f, 0.0f, 1);
    bb_position_entity(w, child,  0.0f, 0.0f, 10.0f, 1);
    bb_point_entity(w, parent, child, 0.0f);
    check(approx(bb_entity_yaw(w, parent, 1), 0.0f, 0.5f), "PointEntity +Z yaw=0");

    /* AlignToVector axis=2 must preserve existing yaw instead of snapping to +Z */
    bb_rotate_entity(w, parent, 0.0f, 90.0f, 0.0f, 1);
    bb_align_to_vector(w, parent, 0.0f, 1.0f, 0.0f, 2, 1.0f);
    check(approx(bb_entity_yaw(w, parent, 1), 90.0f, 0.5f), "AlignToVector axis=2 preserves yaw=90");
    bb_align_to_vector(w, parent, 0.0f, 0.98058f, 0.19612f, 2, 1.0f);
    check(approx(bb_entity_yaw(w, parent, 1), 90.0f, 1.5f), "AlignToVector axis=2 slope preserves yaw=90");
}

static void test_procedural_mesh_and_terrain(BBWorld *w) {
    printf("=== 2. Procedural Mesh, Normals & Terrain ===\n");
    int32_t m = bb_create_mesh(w, 0);
    int32_t sf = bb_create_surface(w, m, 0);
    check(m > 0 && sf > 0 && bb_count_surfaces(w, m) == 1 && bb_get_surface(w, m, 1) == sf, "CreateMesh/Surface");

    int32_t v0 = bb_add_vertex(w, sf, -5.0f, 0.0f, -5.0f, 0.0f, 0.0f, 1.0f);
    int32_t v1 = bb_add_vertex(w, sf, -5.0f, 0.0f,  5.0f, 0.0f, 1.0f, 1.0f);
    int32_t v2 = bb_add_vertex(w, sf,  5.0f, 0.0f,  5.0f, 1.0f, 1.0f, 1.0f);
    int32_t v3 = bb_add_vertex(w, sf,  5.0f, 0.0f, -5.0f, 1.0f, 0.0f, 1.0f);
    bb_add_triangle(w, sf, v0, v1, v2);
    bb_add_triangle(w, sf, v0, v2, v3);
    bb_update_normals(w, m);
    check(bb_count_vertices(w, sf) == 4 && bb_count_triangles(w, sf) == 2, "vertex/tri counts");
    check(approx(bb_vertex_ny(w, sf, 0), 1.0f, 1e-3f), "UpdateNormals +Y up");
    check(approx(bb_mesh_width(w, m), 10.0f, 1e-3f) && approx(bb_mesh_depth(w, m), 10.0f, 1e-3f), "MeshWidth/Depth");

    int32_t cube = bb_create_cube(w, 0);
    check(approx(bb_mesh_width(w, cube), 2.0f, 1e-3f) && approx(bb_mesh_height(w, cube), 2.0f, 1e-3f), "CreateCube dims");
    bb_scale_mesh(w, cube, 2.0f, 3.0f, 4.0f);
    check(approx(bb_mesh_width(w, cube), 4.0f, 1e-3f) && approx(bb_mesh_height(w, cube), 6.0f, 1e-3f), "ScaleMesh dims");

    int32_t copy = bb_copy_entity(w, cube, 0);
    check(copy > 0 && bb_count_surfaces(w, copy) == 1 && approx(bb_mesh_height(w, copy), 6.0f, 1e-3f), "CopyEntity mesh");

    /* Terrain */
    int32_t terr = bb_create_terrain(w, 16, 0);
    check(terr > 0, "CreateTerrain(16)");
    bb_modify_terrain(w, terr, 2, 2, 0.0f, 0);
    bb_modify_terrain(w, terr, 3, 2, 1.0f, 0);
    bb_modify_terrain(w, terr, 2, 3, 0.0f, 0);
    bb_modify_terrain(w, terr, 3, 3, 1.0f, 0);
    bb_scale_entity(w, terr, 1.0f, 10.0f, 1.0f, 0);
    float ty = bb_terrain_y(w, terr, 2.5f, 0.0f, 2.5f);
    check(approx(ty, 5.0f, 1e-2f), "TerrainY bilinear interpolation");
}

static void test_model_loading_and_anim(BBWorld *w) {
    printf("=== 3. Model Loading & Skeletal Animation ===\n");
    int32_t ch = bb_load_anim_mesh(w, "Models\\NewCharacter.b3d", 0);
    check(ch > 0, "LoadAnimMesh NewCharacter.b3d");
    check(bb_count_children(w, ch) == 30, "NewCharacter has 30 bone child entities");
    check(bb_anim_length(w, ch) == 40, "NewCharacter anim length == 40");

    int32_t ch_sf = bb_get_surface(w, ch, 1);
    float b_y1[30], b_p1[30];
    bb_set_anim_time(w, ch, 1.0f, 0);
    for (int bi = 0; bi < 30; ++bi) {
        int32_t bh = bb_get_child(w, ch, bi + 1);
        b_y1[bi] = bb_entity_y(w, bh, 1);
        b_p1[bi] = bb_entity_pitch(w, bh, 1);
    }
    float v1_sum = 0.0f;
    int32_t ch_nv = bb_count_vertices(w, ch_sf);
    for (int32_t vi = 0; vi < ch_nv; ++vi) {
        v1_sum += fabsf(bb_vertex_x(w, ch_sf, vi)) + fabsf(bb_vertex_y(w, ch_sf, vi)) + fabsf(bb_vertex_z(w, ch_sf, vi));
    }
    bb_set_anim_time(w, ch, 20.0f, 0);
    bool any_bone_moved = false;
    for (int bi = 0; bi < 30; ++bi) {
        int32_t bh = bb_get_child(w, ch, bi + 1);
        if (!approx(b_y1[bi], bb_entity_y(w, bh, 1), 1e-5f) ||
            !approx(b_p1[bi], bb_entity_pitch(w, bh, 1), 1e-5f)) {
            any_bone_moved = true;
            break;
        }
    }
    float v2_sum = 0.0f;
    for (int32_t vi = 0; vi < ch_nv; ++vi) {
        v2_sum += fabsf(bb_vertex_x(w, ch_sf, vi)) + fabsf(bb_vertex_y(w, ch_sf, vi)) + fabsf(bb_vertex_z(w, ch_sf, vi));
    }
    check(any_bone_moved, "SetAnimTime evaluates bone pose");
    check(!approx(v1_sum, v2_sum, 1e-3f), "SetAnimTime deforms skinned mesh vertices");

    int32_t sheep = bb_load_anim_mesh(w, "Gfx\\Weapon8.b3d", 0);
    check(sheep > 0 && bb_count_children(w, sheep) == 20 && bb_anim_length(w, sheep) == 48, "LoadAnimMesh Weapon8.b3d");

    int32_t trike = bb_load_mesh(w, "Models\\Trike0.3ds", 0);
    check(trike > 0 && bb_count_surfaces(w, trike) == 1 && bb_count_vertices(w, bb_get_surface(w, trike, 1)) == 708, "LoadMesh Trike0.3ds");
    /* Verify Blitz3D 3DS Y/Z swap + RotateMesh(90,0,0)+RotateMesh(0,0,180) keeps trike upright with depth > width */
    bb_rotate_mesh(w, trike, 90.0f, 0.0f, 0.0f);
    bb_rotate_mesh(w, trike, 0.0f, 0.0f, 180.0f);
    check(approx(bb_mesh_height(w, trike), 2.162f, 0.02f) && approx(bb_mesh_depth(w, trike), 2.854f, 0.02f),
          "Trike0.3ds Y/Z swap + RotateMesh matches Blitz3D upright bounds");

    int32_t wheel = bb_load_mesh(w, "Models\\Wheel.b3d", 0);
    check(wheel > 0 && bb_count_vertices(w, bb_get_surface(w, wheel, 1)) == 66, "LoadMesh Wheel.b3d");
}

static void test_collision_and_pick(BBWorld *w) {
    printf("=== 4. Ellipsoid-vs-Polygon Slide Collision & LinePick ===\n");
    bb_world_reset(w);
    bb_collisions(w, 2, 1, BB_COLL_METHOD_POLYGON, BB_COLL_RESP_SLIDE);

    /* Create vertical wall at z = 5 facing -Z (normal = (0,0,-1)) */
    int32_t wall = bb_create_mesh(w, 0);
    int32_t sf = bb_create_surface(w, wall, 0);
    int32_t v0 = bb_add_vertex(w, sf, -10.0f, -5.0f, 5.0f, 0, 0, 1);
    int32_t v1 = bb_add_vertex(w, sf, -10.0f,  5.0f, 5.0f, 0, 1, 1);
    int32_t v2 = bb_add_vertex(w, sf,  10.0f,  5.0f, 5.0f, 1, 1, 1);
    int32_t v3 = bb_add_vertex(w, sf,  10.0f, -5.0f, 5.0f, 1, 0, 1);
    bb_add_triangle(w, sf, v0, v1, v2);
    bb_add_triangle(w, sf, v0, v2, v3);
    bb_update_normals(w, wall);
    bb_entity_type(w, wall, 1, 0);
    bb_entity_pick_mode(w, wall, BB_PICK_POLYGON, 1);

    /* Create player sphere (radius 1.0) at (0, 0, 2) and move diagonally into wall to (3, 0, 8) */
    int32_t player = bb_create_pivot(w, 0);
    bb_entity_type(w, player, 2, 0);
    bb_entity_radius(w, player, 1.0f, 1.0f);
    bb_position_entity(w, player, 0.0f, 0.0f, 2.0f, 1);
    bb_reset_entity(w, player);

    bb_position_entity(w, player, 3.0f, 0.0f, 8.0f, 1);
    bb_update_world(w, 1.0f);

    check(bb_count_collisions(w, player) > 0, "ellipsoid hit wall");
    check(bb_entity_collided(w, player, 1) == wall, "EntityCollided returns wall");
    check(bb_entity_z(w, player, 1) < 4.5f, "player stopped before tunneling past z=4");
    check(bb_entity_x(w, player, 1) > 1.5f, "player slid along +X wall tangent");
    check(approx(bb_collision_nz(w, player, 1), -1.0f, 0.1f), "collision normal points -Z");

    /* LinePick straight at wall */
    int32_t picked = bb_line_pick(w, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 20.0f, 0.0f);
    check(picked == wall, "LinePick hits wall");
    check(approx(bb_picked_z(w), 5.0f, 1e-2f), "PickedZ == 5.0");
    check(approx(bb_picked_nz(w), -1.0f, 1e-2f), "PickedNZ == -1.0");
}

static void step_sim(BBWorld *w, int32_t mover, float vx, float vz) {
    bb_capture_world(w);
    bb_translate_entity(w, mover, vx, 0.0f, vz, 1);
    bb_update_world(w, 1.0f);
}

static void test_rollback_determinism(BBWorld *w) {
    printf("=== 5. Rollback Snapshot & Replay Determinism ===\n");
    bb_world_reset(w);
    bb_collisions(w, 2, 1, BB_COLL_METHOD_POLYGON, BB_COLL_RESP_SLIDE);

    int32_t wall = bb_create_cube(w, 0);
    bb_scale_entity(w, wall, 5.0f, 2.0f, 0.5f, 0);
    bb_position_entity(w, wall, 0.0f, 0.0f, 6.0f, 1);
    bb_entity_type(w, wall, 1, 0);

    int32_t mover = bb_create_pivot(w, 0);
    bb_entity_type(w, mover, 2, 0);
    bb_entity_radius(w, mover, 0.8f, 0.8f);
    bb_position_entity(w, mover, -1.0f, 0.0f, 0.0f, 1);
    bb_reset_entity(w, mover);

    size_t max_sz = bb_world_snapshot_max_size();
    void *snap = malloc(max_sz);
    check(snap != NULL, "alloc snapshot buffer");
    size_t snap_sz = bb_world_save(w, snap, max_sz);
    printf("  Active snapshot size: %zu bytes (max %.2f MB)\n", snap_sz, (double)max_sz / (1024.0 * 1024.0));
    check(snap_sz > 0 && snap_sz < max_sz, "bb_world_save succeeded");

    uint32_t h0 = bb_world_hash(w);
    for (int f = 0; f < 12; ++f) step_sim(w, mover, 0.25f, 0.8f);
    uint32_t h_true = bb_world_hash(w);

    /* Restore and diverge */
    check(bb_world_load(w, snap, snap_sz), "bb_world_load succeeded");
    check(bb_world_hash(w) == h0, "restored hash equals initial hash");
    for (int f = 0; f < 12; ++f) step_sim(w, mover, -0.4f, 0.3f);
    uint32_t h_div = bb_world_hash(w);
    check(h_div != h_true, "diverged run produces different hash");

    /* Restore and replay ground-truth inputs -> must match bit-for-bit */
    check(bb_world_load(w, snap, snap_sz), "second bb_world_load succeeded");
    for (int f = 0; f < 12; ++f) step_sim(w, mover, 0.25f, 0.8f);
    uint32_t h_replay = bb_world_hash(w);
    check(h_replay == h_true, "replay hash matches ground truth BIT-EXACTLY");

    free(snap);
}

static void test_subsystems_api_links(BBWorld *w) {
    printf("=== 6. bb_subsystems.h Global Binding Smoke Test ===\n");
    bb_world_set_active(w);
    bb_world_reset(w);
    int32_t cam = bb_world_create_camera(0);
    int32_t lgt = bb_world_create_light(1, 0);
    int32_t cube = bb_world_create_cube(0);
    int32_t br = bb_world_create_brush(255.0f, 0.0f, 0.0f);
    bb_world_brush_fx(br, 1);
    bb_world_camera_range(cam, 0.5f, 500.0f);
    bb_world_light_color(lgt, 200.0f, 200.0f, 200.0f);
    bb_world_paint_surface(bb_world_get_surface(cube, 1), br);
    check(cam > 0 && lgt > 0 && cube > 0 && br > 0, "bb_world_* subsystem wrappers work");
}

static void test_brush_copy_by_value(BBWorld *w) {
    printf("=== 7. Brush Copy-by-Value & FreeBrush Survival ===\n");
    bb_world_reset(w);
    int32_t br = bb_create_brush(w, 128.0f, 64.0f, 255.0f);
    bb_brush_alpha(w, br, 0.75f);
    bb_brush_fx(w, br, 17);
    bb_brush_blend(w, br, 2);
    bb_brush_texture(w, br, 42, 3, 0);

    int32_t m1 = bb_create_mesh(w, 0);
    int32_t s1 = bb_create_surface(w, m1, br);
    int32_t m2 = bb_create_mesh(w, 0);
    int32_t s2 = bb_create_surface(w, m2, 0);
    bb_paint_surface(w, s2, br);
    bb_free_brush(w, br);

    const BBSurface *sf1 = &w->surfaces[s1];
    const BBSurface *sf2 = &w->surfaces[s2];
    check(sf1->has_brush && approx(sf1->brush_r, 128.0f, 1e-3f) && approx(sf1->brush_g, 64.0f, 1e-3f) &&
          approx(sf1->brush_b, 255.0f, 1e-3f) && approx(sf1->brush_alpha, 0.75f, 1e-3f) &&
          sf1->brush_fx == 17 && sf1->brush_blend == 2 && sf1->brush_tex[0] == 42 && sf1->brush_tex_frame[0] == 3,
          "CreateSurface brush survives FreeBrush");
    check(sf2->has_brush && sf2->brush_fx == 17 && sf2->brush_blend == 2 && sf2->brush_tex[0] == 42,
          "PaintSurface brush survives FreeBrush");

    int32_t m3 = bb_copy_mesh(w, m2, 0);
    const BBSurface *sf3 = &w->surfaces[bb_get_surface(w, m3, 1)];
    check(sf3->has_brush && approx(sf3->brush_alpha, 0.75f, 1e-3f) && sf3->brush_tex[0] == 42 && sf3->brush_fx == 17,
          "CopyMesh preserves copied brush state after FreeBrush");
}

static void test_arena_compaction_and_reclaim(BBWorld *w) {
    printf("=== 8. Vertex/Index Arena Compaction & Reclamation ===\n");
    bb_world_reset(w);

    /* Persistent survivor mesh whose geometry must remain bit-identical across compactions */
    int32_t survivor = bb_create_cube(w, 0);
    int32_t ssf = bb_get_surface(w, survivor, 1);
    float sx0 = bb_vertex_x(w, ssf, 0), sy0 = bb_vertex_y(w, ssf, 0), sz0 = bb_vertex_z(w, ssf, 0);
    int32_t snv = bb_count_vertices(w, ssf);
    int32_t snt = bb_count_triangles(w, ssf);

    /* Verify sprites don't waste 64 verts each */
    int32_t sp = bb_create_sprite(w, 0);
    uint32_t sp_cap = w->surfaces[bb_get_surface(w, sp, 1)].vert_cap;
    check(sp_cap <= 8, "sprite initial vert_cap <= 8 (no 64-vert waste)");
    bb_free_entity(w, sp);

    /* Cycle allocate+free > BB_MAX_VERTICES (262,144) total vertices to force compaction */
    uint32_t total_alloc_verts = 0;
    bool all_ok = true;
    for (int round = 0; round < 10; ++round) {
        int32_t tmp[4];
        for (int k = 0; k < 4; ++k) {
            tmp[k] = bb_create_mesh(w, 0);
            int32_t tsf = bb_create_surface(w, tmp[k], 0);
            for (int v = 0; v < 8000; ++v) {
                int32_t idx = bb_add_vertex(w, tsf, (float)v, (float)round, (float)k, 0.0f, 0.0f, 1.0f);
                if (idx < 0) all_ok = false;
            }
            for (int t = 0; t < 2000; ++t) {
                if (bb_add_triangle(w, tsf, t * 3, t * 3 + 1, t * 3 + 2) < 0) all_ok = false;
            }
            total_alloc_verts += 8000;
        }
        /* Free first 3 to create fragmented holes, keep 4th briefly then free next round */
        for (int k = 0; k < 4; ++k) bb_free_entity(w, tmp[k]);
    }
    check(total_alloc_verts > BB_MAX_VERTICES, "stress cycle exceeded BB_MAX_VERTICES");
    check(all_ok, "no vertex/index allocation failed during >BB_MAX_VERTICES churn");

    /* Allocate one more large mesh right after compaction */
    int32_t after = bb_create_mesh(w, 0);
    int32_t asf = bb_create_surface(w, after, 0);
    for (int v = 0; v < 10000; ++v) bb_add_vertex(w, asf, (float)v, 1.0f, 2.0f, 0.0f, 0.0f, 1.0f);
    check(bb_count_vertices(w, asf) == 10000, "post-compaction mesh gets full 10000 verts");

    /* Survivor mesh must be intact */
    check(bb_count_vertices(w, ssf) == snv && bb_count_triangles(w, ssf) == snt &&
          approx(bb_vertex_x(w, ssf, 0), sx0, 1e-6f) &&
          approx(bb_vertex_y(w, ssf, 0), sy0, 1e-6f) &&
          approx(bb_vertex_z(w, ssf, 0), sz0, 1e-6f),
          "survivor mesh intact across arena compaction");

    /* Freeing all entities resets high-water marks to 0 */
    bb_free_entity(w, after);
    bb_free_entity(w, survivor);
    check(w->surface_hwm == 0 && w->vert_hwm == 0 && w->idx_hwm == 0,
          "freeing last entity resets surface/vert/idx high-water marks to 0");
}

static void test_hidden_pivot_floor_and_teleport(BBWorld *w) {
    printf("=== 9. Hidden Pivot Floor Collision & EntityType Teleport Reset ===\n");
    bb_world_reset(w);
    bb_collisions(w, 2, 1, BB_COLL_METHOD_POLYGON, BB_COLL_RESP_SLIDE);

    int32_t floor = bb_create_plane(w, 4, 0);
    bb_position_entity(w, floor, 0.0f, 1.0f, 0.0f, 1);
    bb_entity_type(w, floor, 1, 0);

    int32_t racer = bb_create_pivot(w, 0);
    bb_hide_entity(w, racer); /* matches Blitz3D hidden collision pivots */
    bb_entity_type(w, racer, 2, 0);
    bb_entity_radius(w, racer, 0.2f, 0.2f);
    bb_position_entity(w, racer, 0.0f, 2.0f, 0.0f, 1);
    bb_reset_entity(w, racer);

    bool ever_hit = false;
    for (int f = 0; f < 30; ++f) {
        bb_translate_entity(w, racer, 0.0f, -0.25f, 0.0f, 1);
        bb_update_world(w, 1.0f);
        if (bb_count_collisions(w, racer) > 0) ever_hit = true;
    }
    check(ever_hit && bb_entity_y(w, racer, 1) >= 1.18f,
          "hidden collision pivot stops on floor instead of falling through");

    /* Teleport pattern: EntityType(0) -> PositionEntity -> EntityType(2) must reset old_world_pos */
    bb_entity_type(w, racer, 0, 0);
    bb_position_entity(w, racer, 0.0f, 0.2f, 0.0f, 1);
    bb_entity_type(w, racer, 2, 0);
    bb_update_world(w, 1.0f);
    check(bb_count_collisions(w, racer) == 0 && approx(bb_entity_y(w, racer, 1), 0.2f, 1e-3f),
          "EntityType 0->2 resets old_world_pos for teleports");
}

int main(void) {
    const char *root = "c:\\Users\\darkp\\Documents\\Trike-Racers_Win_EN_CD\\game_files";
    if (!vfs_set_root(root)) {
        fprintf(stderr, "FATAL: vfs_set_root failed\n");
        return 1;
    }

    BBWorld *w = bb_world_create();
    check(w != NULL, "bb_world_create");

    test_hierarchy_and_tform(w);
    test_procedural_mesh_and_terrain(w);
    test_model_loading_and_anim(w);
    test_collision_and_pick(w);
    test_rollback_determinism(w);
    test_subsystems_api_links(w);
    test_brush_copy_by_value(w);
    test_arena_compaction_and_reclaim(w);
    test_hidden_pivot_floor_and_teleport(w);

    bb_world_destroy(w);
    vfs_shutdown();

    printf("\n=== WORLD TEST SUMMARY ===\n");
    printf("  TOTAL: %d pass, %d fail\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}

