#!/usr/bin/env python3
"""Generate recomp/src/runtime/bb_dispatch.c covering all 250 symbols in bb_signatures.json."""

from __future__ import annotations

import json
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SIG_JSON = ROOT / "recomp" / "src" / "runtime" / "bb_signatures.json"
OUT_C = ROOT / "recomp" / "src" / "runtime" / "bb_dispatch.c"

# Direct symbol -> C call expression (arguments read from a0..aN)
# Special handling for symbols that take/return guest BBStr*, BBState*, or custom helpers.
DIRECT_MAP: dict[str, tuple[str, str]] = {
    # Array / Data / System
    "__bbDimArray":       ("void", "bb_dim_array(s, a0)"),
    "__bbUndimArray":     ("void", "bb_undim_array(s, a0)"),
    "__bbLoadLibs":       ("void", "(void)a0"),
    "__bbRestore":        ("void", "bb_restore(s, a0)"),
    "__bbReadInt":        ("int",  "bb_read_int(s)"),
    "__bbReadFloat":      ("float","bb_read_float(s)"),
    "__bbIntType":        ("void", ""),
    "__bbFltType":        ("void", ""),
    "__bbStrType":        ("void", ""),
    "_fend":              ("void", "s->should_quit = 1u"),
    "_fapptitle":         ("void", "bb_plat_app_title(c0, c1)"),

    # Math / RNG / Time
    "__bbFAbs":           ("float","bb_fabs_f(f0)"),
    "__bbFPow":           ("float","bb_fpow_f(f0, f1)"),
    "__bbFSgn":           ("float","bb_fsgn_f(f0)"),
    "__bbMod":            ("int",  "bb_mod_i((int32_t)a0, (int32_t)a1)"),
    "_fsin":              ("float","bb_sin(f0)"),
    "_fcos":              ("float","bb_cos(f0)"),
    "_fatan2":            ("float","bb_atan2(f0, f1)"),
    "_fsqr":              ("float","bb_sqr(f0)"),
    "_frnd":              ("float","bb_math_rnd(s, f0, f1)"),
    "_frand":             ("int",  "bb_math_rand(s, (int32_t)a0, (int32_t)a1)"),
    "_fseedrnd":          ("void", "bb_math_seed_rnd(s, (int32_t)a0)"),
    "_fmillisecs":        ("int",  "bb_millisecs(s)"),

    # Strings (__bbStr* and _f* builtins; note BBStr* release handled in callee!)
    "__bbStrConst":       ("raw_int", "bb_str_const(s, a0)"),
    "__bbStrLoad":        ("raw_int", "bb_str_load(s, a0)"),
    "__bbStrStore":       ("void",    "bb_str_store(s, a0, a1)"),
    "__bbStrRelease":     ("void",    "bb_str_release(s, a0)"),
    "__bbStrConcat":      ("raw_int", "bb_str_concat(s, a0, a1)"),
    "__bbStrCompare":     ("int",     "bb_str_compare(s, a0, a1)"),
    "__bbStrToInt":       ("int",     "bb_str_to_int(s, a0)"),
    "__bbStrToFloat":     ("float",   "bb_str_to_float(s, a0)"),
    "__bbStrFromInt":     ("raw_int", "bb_str_from_int(s, (int32_t)a0)"),
    "__bbStrFromFloat":   ("raw_int", "bb_str_from_float(s, f0)"),
    "_fasc":              ("int",     "bb_fn_asc(s, a0)"),
    "_fchr":              ("raw_int", "bb_fn_chr(s, (int32_t)a0)"),
    "_finstr":            ("int",     "bb_fn_instr(s, a0, a1, (int32_t)a2)"),
    "_fleft":             ("raw_int", "bb_fn_left(s, a0, (int32_t)a1)"),
    "_flen":              ("int",     "bb_fn_len(s, a0)"),
    "_flower":            ("raw_int", "bb_fn_lower(s, a0)"),
    "_fmid":              ("raw_int", "bb_fn_mid(s, a0, (int32_t)a1, (int32_t)a2)"),
    "_fright":            ("raw_int", "bb_fn_right(s, a0, (int32_t)a1)"),
    "_fupper":            ("raw_int", "bb_fn_upper(s, a0)"),

    # Objects
    "__bbObjNew":         ("raw_int", "bb_obj_new(s, a0)"),
    "__bbObjDelete":      ("void",    "bb_obj_delete(s, a0)"),
    "__bbObjDeleteEach":  ("void",    "bb_obj_delete_each(s, a0)"),
    "__bbObjStore":       ("void",    "bb_obj_store(s, a0, a1)"),
    "__bbObjRelease":     ("void",    "bb_obj_release(s, a0)"),
    "__bbObjCompare":     ("int",     "bb_obj_compare(s, a0, a1)"),
    "__bbObjEachFirst":   ("int",     "bb_obj_each_first(s, a0, a1)"),
    "__bbObjEachNext":    ("int",     "bb_obj_each_next(s, a0)"),
    "__bbObjFirst":       ("raw_int", "bb_obj_first(s, a0)"),
    "__bbObjLast":        ("raw_int", "bb_obj_last(s, a0)"),
    "__bbObjNext":        ("raw_int", "bb_obj_next(s, a0)"),
    "__bbObjPrev":        ("raw_int", "bb_obj_prev(s, a0)"),
    "__bbObjInsAfter":    ("void",    "bb_obj_ins_after(s, a0, a1)"),
    "__bbObjToHandle":    ("int",     "bb_obj_to_handle(s, a0)"),
    "__bbObjFromHandle":  ("raw_int", "bb_obj_from_handle(s, (int32_t)a0, a1)"),

    # File / Dir (routed through VFS)
    "_fopenfile":         ("int",     "bb_file_open(c0)"),
    "_freadfile":         ("int",     "bb_file_read_open(c0)"),
    "_fwritefile":        ("int",     "bb_file_write_open(c0)"),
    "_fclosefile":        ("void",    "bb_file_close((int32_t)a0)"),
    "_feof":              ("int",     "bb_file_eof((int32_t)a0)"),
    "_freadbyte":         ("int",     "bb_file_read_byte((int32_t)a0)"),
    "_freadint":          ("int",     "bb_file_read_int((int32_t)a0)"),
    "_freadfloat":        ("float",   "bb_file_read_float((int32_t)a0)"),
    "_freadline":         ("raw_int", "bb_file_read_line(s, (int32_t)a0)"),
    "_fwritebyte":        ("void",    "bb_file_write_byte((int32_t)a0, (int32_t)a1)"),
    "_fwriteint":         ("void",    "bb_file_write_int((int32_t)a0, (int32_t)a1)"),
    "_fwritefloat":       ("void",    "bb_file_write_float((int32_t)a0, f1)"),
    "_fwriteline":        ("void",    "bb_file_write_line((int32_t)a0, c1)"),
    "_fdeletefile":       ("void",    "bb_file_delete(c0)"),
    "_ffiletype":         ("int",     "bb_file_type(c0)"),
    "_fcurrentdir":       ("raw_int", "bb_file_current_dir(s)"),
    "_fchangedir":        ("void",    "bb_file_change_dir(c0)"),
    "_freaddir":          ("int",     "bb_file_read_dir(c0)"),
    "_fnextfile":         ("raw_int", "bb_file_next_file(s, (int32_t)a0)"),

    # Subsystem mappings: World (entity, camera, light, collision, mesh, brush)
    "_faligntovector":    ("void",  "bb_world_align_to_vector((int32_t)a0, f1, f2, f3, (int32_t)a4, f5)"),
    "_fcaptureworld":     ("void",  "bb_world_capture_world()"),
    "_fcopyentity":       ("int",   "bb_world_copy_entity((int32_t)a0, (int32_t)a1)"),
    "_fcreatepivot":      ("int",   "bb_world_create_pivot((int32_t)a0)"),
    "_fentityalpha":      ("void",  "bb_world_entity_alpha((int32_t)a0, f1)"),
    "_fentityblend":      ("void",  "bb_world_entity_blend((int32_t)a0, (int32_t)a1)"),
    "_fentitycolor":      ("void",  "bb_world_entity_color((int32_t)a0, f1, f2, f3)"),
    "_fentityfx":         ("void",  "bb_world_entity_fx((int32_t)a0, (int32_t)a1)"),
    "_fentityorder":      ("void",  "bb_world_entity_order((int32_t)a0, (int32_t)a1)"),
    "_fentityparent":     ("void",  "bb_world_entity_parent((int32_t)a0, (int32_t)a1, (int32_t)a2)"),
    "_fentitypitch":      ("float", "bb_world_entity_pitch((int32_t)a0, (int32_t)a1)"),
    "_fentityradius":     ("void",  "bb_world_entity_radius((int32_t)a0, f1, f2)"),
    "_fentityroll":       ("float", "bb_world_entity_roll((int32_t)a0, (int32_t)a1)"),
    "_fentitytexture":    ("void",  "bb_world_entity_texture((int32_t)a0, (int32_t)a1, (int32_t)a2, (int32_t)a3)"),
    "_fentitytype":       ("void",  "bb_world_entity_type((int32_t)a0, (int32_t)a1, (int32_t)a2)"),
    "_fentityx":          ("float", "bb_world_entity_x((int32_t)a0, (int32_t)a1)"),
    "_fentityy":          ("float", "bb_world_entity_y((int32_t)a0, (int32_t)a1)"),
    "_fentityyaw":        ("float", "bb_world_entity_yaw((int32_t)a0, (int32_t)a1)"),
    "_fentityz":          ("float", "bb_world_entity_z((int32_t)a0, (int32_t)a1)"),
    "_ffreeentity":       ("void",  "bb_world_free_entity((int32_t)a0)"),
    "_fgetchild":         ("int",   "bb_world_get_child((int32_t)a0, (int32_t)a1)"),
    "_fhideentity":       ("void",  "bb_world_hide_entity((int32_t)a0)"),
    "_fmoveentity":       ("void",  "bb_world_move_entity((int32_t)a0, f1, f2, f3)"),
    "_fpointentity":      ("void",  "bb_world_point_entity((int32_t)a0, (int32_t)a1, f2)"),
    "_fpositionentity":   ("void",  "bb_world_position_entity((int32_t)a0, f1, f2, f3, (int32_t)a4)"),
    "_frotateentity":     ("void",  "bb_world_rotate_entity((int32_t)a0, f1, f2, f3, (int32_t)a4)"),
    "_fscaleentity":      ("void",  "bb_world_scale_entity((int32_t)a0, f1, f2, f3, (int32_t)a4)"),
    "_fsetanimtime":      ("void",  "bb_world_set_anim_time((int32_t)a0, f1, (int32_t)a2)"),
    "_fshowentity":       ("void",  "bb_world_show_entity((int32_t)a0)"),
    "_ftformedx":         ("float", "bb_world_tformed_x()"),
    "_ftformedy":         ("float", "bb_world_tformed_y()"),
    "_ftformedz":         ("float", "bb_world_tformed_z()"),
    "_ftformpoint":       ("void",  "bb_world_tform_point(f0, f1, f2, (int32_t)a3, (int32_t)a4)"),
    "_ftformvector":      ("void",  "bb_world_tform_vector(f0, f1, f2, (int32_t)a3, (int32_t)a4)"),
    "_ftranslateentity":  ("void",  "bb_world_translate_entity((int32_t)a0, f1, f2, f3, (int32_t)a4)"),
    "_fturnentity":       ("void",  "bb_world_turn_entity((int32_t)a0, f1, f2, f3, (int32_t)a4)"),
    "_fupdateworld":      ("void",  "bb_world_update_world(f0)"),

    "_fcameraclscolor":   ("void",  "bb_world_camera_cls_color((int32_t)a0, f1, f2, f3)"),
    "_fcameraclsmode":    ("void",  "bb_world_camera_cls_mode((int32_t)a0, (int32_t)a1, (int32_t)a2)"),
    "_fcamerafogcolor":   ("void",  "bb_world_camera_fog_color((int32_t)a0, f1, f2, f3)"),
    "_fcamerafogmode":    ("void",  "bb_world_camera_fog_mode((int32_t)a0, (int32_t)a1)"),
    "_fcamerafogrange":   ("void",  "bb_world_camera_fog_range((int32_t)a0, f1, f2)"),
    "_fcamerapick":       ("int",   "bb_world_camera_pick((int32_t)a0, f1, f2)"),
    "_fcamerarange":      ("void",  "bb_world_camera_range((int32_t)a0, f1, f2)"),
    "_fcameraviewport":   ("void",  "bb_world_camera_viewport((int32_t)a0, (int32_t)a1, (int32_t)a2, (int32_t)a3, (int32_t)a4)"),
    "_fcamerazoom":       ("void",  "bb_world_camera_zoom((int32_t)a0, f1)"),
    "_fcreatecamera":     ("int",   "bb_world_create_camera((int32_t)a0)"),

    "_fambientlight":     ("void",  "bb_world_ambient_light(f0, f1, f2)"),
    "_fcreatelight":      ("int",   "bb_world_create_light((int32_t)a0, (int32_t)a1)"),
    "_flightcolor":       ("void",  "bb_world_light_color((int32_t)a0, f1, f2, f3)"),
    "_flightrange":       ("void",  "bb_world_light_range((int32_t)a0, f1)"),

    "_fcollisionentity":  ("int",   "bb_world_collision_entity((int32_t)a0, (int32_t)a1)"),
    "_fcollisionnx":      ("float", "bb_world_collision_nx((int32_t)a0, (int32_t)a1)"),
    "_fcollisionny":      ("float", "bb_world_collision_ny((int32_t)a0, (int32_t)a1)"),
    "_fcollisionnz":      ("float", "bb_world_collision_nz((int32_t)a0, (int32_t)a1)"),
    "_fcollisions":       ("void",  "bb_world_collisions((int32_t)a0, (int32_t)a1, (int32_t)a2, (int32_t)a3)"),
    "_fcountcollisions":  ("int",   "bb_world_count_collisions((int32_t)a0)"),
    "_fentitycollided":   ("int",   "bb_world_entity_collided((int32_t)a0, (int32_t)a1)"),
    "_fentitypick":       ("int",   "bb_world_entity_pick((int32_t)a0, f1)"),
    "_fentitypickmode":   ("void",  "bb_world_entity_pick_mode((int32_t)a0, (int32_t)a1, (int32_t)a2)"),
    "_flinepick":         ("int",   "bb_world_line_pick(f0, f1, f2, f3, f4, f5, f6)"),
    "_fpickednx":         ("float", "bb_world_picked_nx()"),
    "_fpickedny":         ("float", "bb_world_picked_ny()"),
    "_fpickednz":         ("float", "bb_world_picked_nz()"),
    "_fpickedx":          ("float", "bb_world_picked_x()"),
    "_fpickedy":          ("float", "bb_world_picked_y()"),
    "_fpickedz":          ("float", "bb_world_picked_z()"),

    "_faddmesh":          ("void",  "bb_world_add_mesh((int32_t)a0, (int32_t)a1)"),
    "_faddtriangle":      ("int",   "bb_world_add_triangle((int32_t)a0, (int32_t)a1, (int32_t)a2, (int32_t)a3)"),
    "_faddvertex":        ("int",   "bb_world_add_vertex((int32_t)a0, f1, f2, f3, f4, f5, f6)"),
    "_fclearsurface":     ("void",  "bb_world_clear_surface((int32_t)a0, (int32_t)a1, (int32_t)a2)"),
    "_fcopymesh":         ("int",   "bb_world_copy_mesh((int32_t)a0, (int32_t)a1)"),
    "_fcountsurfaces":    ("int",   "bb_world_count_surfaces((int32_t)a0)"),
    "_fcountvertices":    ("int",   "bb_world_count_vertices((int32_t)a0)"),
    "_fcreatecube":       ("int",   "bb_world_create_cube((int32_t)a0)"),
    "_fcreatecylinder":   ("int",   "bb_world_create_cylinder((int32_t)a0, (int32_t)a1, (int32_t)a2)"),
    "_fcreatemesh":       ("int",   "bb_world_create_mesh((int32_t)a0)"),
    "_fcreateplane":      ("int",   "bb_world_create_plane((int32_t)a0, (int32_t)a1)"),
    "_fcreatesphere":     ("int",   "bb_world_create_sphere((int32_t)a0, (int32_t)a1)"),
    "_fcreatesprite":     ("int",   "bb_world_create_sprite((int32_t)a0)"),
    "_fcreatesurface":    ("int",   "bb_world_create_surface((int32_t)a0, (int32_t)a1)"),
    "_fcreateterrain":    ("int",   "bb_world_create_terrain((int32_t)a0, (int32_t)a1)"),
    "_fflipmesh":         ("void",  "bb_world_flip_mesh((int32_t)a0)"),
    "_fgetsurface":       ("int",   "bb_world_get_surface((int32_t)a0, (int32_t)a1)"),
    "_floadanimmesh":     ("int",   "bb_world_load_anim_mesh(bb_file_resolve_asset(c0, _abuf, sizeof(_abuf)), (int32_t)a1)"),
    "_floadmesh":         ("int",   "bb_world_load_mesh(bb_file_resolve_asset(c0, _abuf, sizeof(_abuf)), (int32_t)a1)"),
    "_floadsprite":       ("int",   "bb_world_load_sprite(bb_file_resolve_asset(c0, _abuf, sizeof(_abuf)), (int32_t)a1, (int32_t)a2)"),
    "_fmeshheight":       ("float", "bb_world_mesh_height((int32_t)a0)"),
    "_fmeshwidth":        ("float", "bb_world_mesh_width((int32_t)a0)"),
    "_fmodifyterrain":    ("void",  "bb_world_modify_terrain((int32_t)a0, (int32_t)a1, (int32_t)a2, f3, (int32_t)a4)"),
    "_fpaintsurface":     ("void",  "bb_world_paint_surface((int32_t)a0, (int32_t)a1)"),
    "_fpositionmesh":     ("void",  "bb_world_position_mesh((int32_t)a0, f1, f2, f3)"),
    "_frotatemesh":       ("void",  "bb_world_rotate_mesh((int32_t)a0, f1, f2, f3)"),
    "_frotatesprite":     ("void",  "bb_world_rotate_sprite((int32_t)a0, f1)"),
    "_fscalemesh":        ("void",  "bb_world_scale_mesh((int32_t)a0, f1, f2, f3)"),
    "_fscalesprite":      ("void",  "bb_world_scale_sprite((int32_t)a0, f1, f2)"),
    "_fspriteviewmode":   ("void",  "bb_world_sprite_view_mode((int32_t)a0, (int32_t)a1)"),
    "_fterraindetail":    ("void",  "bb_world_terrain_detail((int32_t)a0, (int32_t)a1, (int32_t)a2)"),
    "_fterrainheight":    ("float", "bb_world_terrain_height((int32_t)a0, (int32_t)a1, (int32_t)a2)"),
    "_fterrainshading":   ("void",  "bb_world_terrain_shading((int32_t)a0, (int32_t)a1)"),
    "_fterrainy":         ("float", "bb_world_terrain_y((int32_t)a0, f1, f2, f3)"),
    "_fupdatenormals":    ("void",  "bb_world_update_normals((int32_t)a0)"),
    "_fvertexblue":       ("float", "bb_world_vertex_blue((int32_t)a0, (int32_t)a1)"),
    "_fvertexcolor":      ("void",  "bb_world_vertex_color((int32_t)a0, (int32_t)a1, f2, f3, f4, f5)"),
    "_fvertexcoords":     ("void",  "bb_world_vertex_coords((int32_t)a0, (int32_t)a1, f2, f3, f4)"),
    "_fvertexgreen":      ("float", "bb_world_vertex_green((int32_t)a0, (int32_t)a1)"),
    "_fvertexnx":         ("float", "bb_world_vertex_nx((int32_t)a0, (int32_t)a1)"),
    "_fvertexny":         ("float", "bb_world_vertex_ny((int32_t)a0, (int32_t)a1)"),
    "_fvertexnz":         ("float", "bb_world_vertex_nz((int32_t)a0, (int32_t)a1)"),
    "_fvertexred":        ("float", "bb_world_vertex_red((int32_t)a0, (int32_t)a1)"),
    "_fvertexx":          ("float", "bb_world_vertex_x((int32_t)a0, (int32_t)a1)"),
    "_fvertexy":          ("float", "bb_world_vertex_y((int32_t)a0, (int32_t)a1)"),
    "_fvertexz":          ("float", "bb_world_vertex_z((int32_t)a0, (int32_t)a1)"),

    "_fbrushfx":          ("void",  "bb_world_brush_fx((int32_t)a0, (int32_t)a1)"),
    "_fbrushtexture":     ("void",  "bb_world_brush_texture((int32_t)a0, (int32_t)a1, (int32_t)a2, (int32_t)a3)"),
    "_fcreatebrush":      ("int",   "bb_world_create_brush(f0, f1, f2)"),
    "_ffreebrush":        ("void",  "bb_world_free_brush((int32_t)a0)"),
    "_fgetbrushtexture":  ("int",   "bb_world_get_brush_texture((int32_t)a0, (int32_t)a1)"),
    "_floadbrush":        ("int",   "bb_world_load_brush(bb_file_resolve_asset(c0, _abuf, sizeof(_abuf)), (int32_t)a1, f2, f3)"),

    # GFX2D / Texture / RenderWorld
    "_fbackbuffer":           ("int",  "bb_gfx_back_buffer()"),
    "_fclscolor":             ("void", "bb_gfx_cls_color((int32_t)a0, (int32_t)a1, (int32_t)a2)"),
    "_fcolor":                ("void", "bb_gfx_color((int32_t)a0, (int32_t)a1, (int32_t)a2)"),
    "_fcopyrect":             ("void", "bb_gfx_copy_rect((int32_t)a0, (int32_t)a1, (int32_t)a2, (int32_t)a3, (int32_t)a4, (int32_t)a5, (int32_t)a6, (int32_t)a7)"),
    "_fcountgfxmodes":        ("int",  "bb_gfx_count_gfx_modes()"),
    "_fdrawimage":            ("void", "bb_gfx_draw_image((int32_t)a0, (int32_t)a1, (int32_t)a2, (int32_t)a3)"),
    "_fflip":                 ("void", "bb_gfx_flip((int32_t)a0); if (s->cb.on_frame_flip) s->cb.on_frame_flip(s, (int32_t)a0)"),
    "_ffreeimage":            ("void", "bb_gfx_free_image((int32_t)a0)"),
    "_fgfxmodedepth":         ("int",  "bb_gfx_mode_depth((int32_t)a0)"),
    "_fgfxmodeheight":        ("int",  "bb_gfx_mode_height((int32_t)a0)"),
    "_fgfxmodewidth":         ("int",  "bb_gfx_mode_width((int32_t)a0)"),
    "_fgraphics3d":           ("void", "bb_gfx_graphics3d((int32_t)a0, (int32_t)a1, (int32_t)a2, (int32_t)a3)"),
    "_fgraphicsheight":       ("int",  "bb_gfx_graphics_height()"),
    "_fgraphicswidth":        ("int",  "bb_gfx_graphics_width()"),
    "_fimageheight":          ("int",  "bb_gfx_image_height((int32_t)a0)"),
    "_fimagewidth":           ("int",  "bb_gfx_image_width((int32_t)a0)"),
    "_floadimage":            ("int",  "bb_gfx_load_image(bb_file_resolve_asset(c0, _abuf, sizeof(_abuf)))"),
    "_fmidhandle":            ("void", "bb_gfx_mid_handle((int32_t)a0)"),
    "_frect":                 ("void", "bb_gfx_rect((int32_t)a0, (int32_t)a1, (int32_t)a2, (int32_t)a3, (int32_t)a4)"),
    "_fsetbuffer":            ("void", "bb_gfx_set_buffer((int32_t)a0)"),
    "_fvwait":                ("void", "bb_gfx_vwait((int32_t)a0)"),
    "_frenderworld":          ("void", "bb_gfx_render_world(f0)"),
    "_fcleartexturefilters":  ("void", "bb_gfx_clear_texture_filters()"),
    "_fcreatetexture":        ("int",  "bb_gfx_create_texture((int32_t)a0, (int32_t)a1, (int32_t)a2, (int32_t)a3)"),
    "_ffreetexture":          ("void", "bb_gfx_free_texture((int32_t)a0)"),
    "_floadanimtexture":      ("int",  "bb_gfx_load_anim_texture(bb_file_resolve_asset(c0, _abuf, sizeof(_abuf)), (int32_t)a1, (int32_t)a2, (int32_t)a3, (int32_t)a4, (int32_t)a5)"),
    "_floadtexture":          ("int",  "bb_gfx_load_texture(bb_file_resolve_asset(c0, _abuf, sizeof(_abuf)), (int32_t)a1)"),
    "_fpositiontexture":      ("void", "bb_gfx_position_texture((int32_t)a0, f1, f2)"),
    "_frotatetexture":        ("void", "bb_gfx_rotate_texture((int32_t)a0, f1)"),
    "_fscaletexture":         ("void", "bb_gfx_scale_texture((int32_t)a0, f1, f2)"),
    "_ftexturebuffer":        ("int",  "bb_gfx_texture_buffer((int32_t)a0, (int32_t)a1)"),

    # Input
    "_fflushjoy":             ("void", "bb_plat_flush_joy()"),
    "_fflushkeys":            ("void", "bb_plat_flush_keys()"),
    "_fflushmouse":           ("void", "bb_plat_flush_mouse()"),
    "_fgetkey":               ("int",  "bb_plat_get_key()"),
    "_fhidepointer":          ("void", "bb_plat_hide_pointer()"),
    "_fjoydown":              ("int",  "bb_plat_joy_down((int32_t)a0, (int32_t)a1)"),
    "_fjoyhit":               ("int",  "bb_plat_joy_hit((int32_t)a0, (int32_t)a1)"),
    "_fjoytype":              ("int",  "bb_plat_joy_type((int32_t)a0)"),
    "_fjoyxdir":              ("int",  "bb_plat_joy_x_dir((int32_t)a0)"),
    "_fjoyydir":              ("int",  "bb_plat_joy_y_dir((int32_t)a0)"),
    "_fkeydown":              ("int",  "bb_plat_key_down((int32_t)a0)"),
    "_fkeyhit":               ("int",  "bb_plat_key_hit((int32_t)a0)"),
    "_fmousedown":            ("int",  "bb_plat_mouse_down((int32_t)a0)"),
    "_fmousehit":             ("int",  "bb_plat_mouse_hit((int32_t)a0)"),
    "_fmousex":               ("int",  "bb_plat_mouse_x()"),
    "_fmousexspeed":          ("int",  "bb_plat_mouse_x_speed()"),
    "_fmousey":               ("int",  "bb_plat_mouse_y()"),
    "_fmouseyspeed":          ("int",  "bb_plat_mouse_y_speed()"),
    "_fmousez":               ("int",  "bb_plat_mouse_z()"),
    "_fmovemouse":            ("void", "bb_plat_move_mouse((int32_t)a0, (int32_t)a1)"),

    # Audio
    "_fcreatelistener":       ("int",  "bb_audio_create_listener((int32_t)a0, f1, f2, f3)"),
    "_femitsound":            ("int",  "bb_audio_emit_sound((int32_t)a0, (int32_t)a1)"),
    "_ffreesound":            ("void", "bb_audio_free_sound((int32_t)a0)"),
    "_fload3dsound":          ("int",  "bb_audio_load_3d_sound(c0)"),
}


def main() -> int:
    data = json.loads(SIG_JSON.read_text(encoding="utf-8"))
    syms = data["symbols"]
    missing = [s["symbol"] for s in syms if s["symbol"] not in DIRECT_MAP]
    if missing:
        print("ERROR: unmapped symbols:", missing)
        return 1
    extra = sorted(set(DIRECT_MAP) - {s["symbol"] for s in syms})
    if extra:
        print("ERROR: extra symbols in DIRECT_MAP:", extra)
        return 1

    lines = [
        "/* AUTO-GENERATED by recomp/tools/gen_dispatch.py from bb_signatures.json. */",
        "/* Dispatches all 250 Blitz3D v1.90 imported symbols with exact __stdcall cleanup. */",
        "",
        '#include "bb_runtime.h"',
        "",
        "void bb_rt_call(BBState *s, int sym_id) {",
        "    if (s->cb.on_rt_call) {",
        "        s->cb.on_rt_call(s, sym_id);",
        "        return;",
        "    }",
        "    uint32_t esp0 = s->esp;",
        "    char _abuf[512];",
        "    (void)_abuf;",
        "    switch (sym_id) {",
    ]

    for s in syms:
        sym = s["symbol"]
        sid = s["id"]
        sb = s["stack_bytes"]
        args = s["args"]
        rk, expr = DIRECT_MAP[sym]

        lines.append(f"    case {sid}: {{ /* {sym} */")
        # Read integer/float/cstr args as needed (skip for __bb* helpers that manage BBStr* directly)
        uses_cstr = []
        for i, a in enumerate(args):
            off = i * 4
            if f"a{i}" in expr:
                lines.append(f"        uint32_t a{i} = bb_r32(s, esp0 + {off}u);")
            if f"f{i}" in expr:
                lines.append(f"        float f{i} = bb_rf32(s, esp0 + {off}u);")
            if f"c{i}" in expr:
                lines.append(f"        uint32_t sa{i} = bb_r32(s, esp0 + {off}u);")
                lines.append(f"        const char *c{i} = bb_str_cstr(s, sa{i});")
                uses_cstr.append(i)

        # Pop args BEFORE releasing strings or returning (matches __stdcall callee cleanup)
        if sb:
            lines.append(f"        s->esp = esp0 + {sb}u;")

        if expr:
            if rk == "void":
                lines.append(f"        {expr};")
            elif rk in ("int", "raw_int"):
                lines.append(f"        s->eax = (uint32_t)({expr});")
            elif rk == "float":
                lines.append(f"        bb_fpu_push(s, bb_f24((double)({expr})));")

        for i in uses_cstr:
            lines.append(f"        bb_str_release(s, sa{i});")

        lines.append("        break;")
        lines.append("    }")

    lines += [
        "    default:",
        "        if (s->cb.on_runtime_error) {",
        '            s->cb.on_runtime_error(s, "Unhandled Blitz3D runtime symbol ID");',
        "        }",
        "        break;",
        "    }",
        "}",
        "",
    ]

    OUT_C.write_text("\n".join(lines), encoding="utf-8")
    print(f"Generated {OUT_C} ({len(syms)} symbols, 0 missing, 0 extra)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
