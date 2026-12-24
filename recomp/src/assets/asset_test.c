#define _CRT_SECURE_NO_WARNINGS
#include "vfs.h"
#include "tex_loader.h"
#include "b3d_loader.h"
#include "mesh3ds_loader.h"
#include "wav_loader.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef WIN32_LEAN_AND_MEAN
#  define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

typedef struct Stats {
    int png_ok, png_fail;
    int jpg_ok, jpg_fail;
    int b3d_ok, b3d_fail;
    int m3ds_ok, m3ds_fail;
    int wav_ok, wav_fail;
    int vfs_ok, vfs_fail;
    int normal_checks_fail;
    int path_strip_fail;
    int fallback_ok, fallback_fail;
} Stats;

static bool ends_with_ci(const char *s, const char *suffix) {
    size_t sl = strlen(s), xl = strlen(suffix);
    if (sl < xl) return false;
    return _stricmp(s + sl - xl, suffix) == 0;
}

static bool check_unit_normal(float nx, float ny, float nz) {
    float len = sqrtf(nx * nx + ny * ny + nz * nz);
    return isfinite(len) && len > 0.9f && len < 1.1f;
}

static void walk_and_test(const char *root, const char *rel_prefix, Stats *st) {
    char search[1024];
    if (rel_prefix[0] == '\0') snprintf(search, sizeof(search), "%s\\*", root);
    else snprintf(search, sizeof(search), "%s\\%s\\*", root, rel_prefix);

    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(search, &fd);
    if (h == INVALID_HANDLE_VALUE) return;

    do {
        if (strcmp(fd.cFileName, ".") == 0 || strcmp(fd.cFileName, "..") == 0) continue;
        char rel[1024];
        if (rel_prefix[0] == '\0') snprintf(rel, sizeof(rel), "%s", fd.cFileName);
        else snprintf(rel, sizeof(rel), "%s\\%s", rel_prefix, fd.cFileName);

        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            walk_and_test(root, rel, st);
            continue;
        }

        if (ends_with_ci(rel, ".png")) {
            TRImage img;
            if (tex_load_vfs(rel, &img) && img.width > 0 && img.height > 0 && img.rgba && !img.is_fallback) {
                st->png_ok++;
            } else {
                fprintf(stderr, "[FAIL PNG] %s\n", rel);
                st->png_fail++;
            }
            tex_free(&img);
        } else if (ends_with_ci(rel, ".jpg") || ends_with_ci(rel, ".jpeg")) {
            TRImage img;
            if (tex_load_vfs(rel, &img) && img.width > 0 && img.height > 0 && img.rgba && !img.is_fallback) {
                st->jpg_ok++;
            } else {
                fprintf(stderr, "[FAIL JPG] %s\n", rel);
                st->jpg_fail++;
            }
            tex_free(&img);
        } else if (ends_with_ci(rel, ".b3d")) {
            B3DModel m;
            if (b3d_load_vfs(rel, &m) && m.version == 1 && m.total_vertices > 0 && m.total_triangles > 0) {
                int bad_n = 0;
                for (uint32_t i = 0; i < m.node_count; ++i) {
                    if (!m.nodes[i].has_mesh) continue;
                    for (uint32_t v = 0; v < m.nodes[i].mesh.vertex_count; ++v) {
                        const B3DVertex *vt = &m.nodes[i].mesh.vertices[v];
                        if (!check_unit_normal(vt->nx, vt->ny, vt->nz)) bad_n++;
                    }
                }
                if (bad_n > 0) {
                    fprintf(stderr, "[FAIL B3D NORMALS] %s (%d bad)\n", rel, bad_n);
                    st->normal_checks_fail++;
                }
                for (uint32_t t = 0; t < m.texture_count; ++t) {
                    if (strstr(m.textures[t].filename, "BlitzSource") != NULL ||
                        strstr(m.textures[t].filename, "D:") != NULL ||
                        strstr(m.textures[t].filename, "d:") != NULL) {
                        fprintf(stderr, "[FAIL STRIP] %s -> %s\n", rel, m.textures[t].filename);
                        st->path_strip_fail++;
                    }
                }
                printf("  [B3D] %-26s v=%4u t=%4u nodes=%2u bones=%2u(w=%2u) keys=%3u anim=%d tex=%s\n",
                       rel, m.total_vertices, m.total_triangles, m.node_count,
                       m.bone_node_count, m.weighted_bone_count, m.total_keyframes,
                       m.is_animated ? 1 : 0,
                       m.texture_count > 0 ? m.textures[0].filename : "(none)");
                /* Sanity checks for specific known models */
                bool sane = true;
                if (ends_with_ci(rel, "NewCharacter.b3d")) {
                    sane = (m.weighted_bone_count == 30 && m.is_animated && m.total_keyframes == 300);
                } else if (ends_with_ci(rel, "Weapon8.b3d")) {
                    sane = (m.weighted_bone_count == 20 && m.is_animated && m.total_keyframes == 240);
                } else if (ends_with_ci(rel, "Trophy.b3d")) {
                    sane = (m.bone_node_count == 30 && m.weighted_bone_count == 0 && !m.is_animated);
                } else if (ends_with_ci(rel, "Winner.b3d")) {
                    sane = (m.weighted_bone_count == 30 && !m.is_animated && m.total_keyframes == 60);
                }
                if (sane) st->b3d_ok++;
                else {
                    fprintf(stderr, "[FAIL B3D ASSERT] %s\n", rel);
                    st->b3d_fail++;
                }
            } else {
                fprintf(stderr, "[FAIL B3D] %s\n", rel);
                st->b3d_fail++;
            }
            b3d_free(&m);
        } else if (ends_with_ci(rel, ".3ds")) {
            M3DSModel m;
            if (mesh3ds_load_vfs(rel, &m) && m.total_vertices > 0 && m.total_triangles > 0 && !m.has_kfdata) {
                int bad_n = 0;
                for (uint32_t o = 0; o < m.object_count; ++o) {
                    for (uint32_t v = 0; v < m.objects[o].vertex_count; ++v) {
                        const M3DSVertex *vt = &m.objects[o].vertices[v];
                        if (!check_unit_normal(vt->nx, vt->ny, vt->nz)) bad_n++;
                    }
                }
                if (bad_n > 0) {
                    fprintf(stderr, "[FAIL 3DS NORMALS] %s (%d bad)\n", rel, bad_n);
                    st->normal_checks_fail++;
                }
                printf("  [3DS] %-26s v=%4u t=%4u objs=%u mats=%u\n",
                       rel, m.total_vertices, m.total_triangles, m.object_count, m.material_count);
                st->m3ds_ok++;
            } else {
                fprintf(stderr, "[FAIL 3DS] %s\n", rel);
                st->m3ds_fail++;
            }
            mesh3ds_free(&m);
        } else if (ends_with_ci(rel, ".wav")) {
            TRWav w;
            if (wav_load_vfs(rel, &w) && w.frame_count > 0 && w.sample_rate > 0 && w.samples && w.duration_sec > 0.1) {
                bool range_ok = true;
                size_t total = (size_t)w.frame_count * (size_t)w.channels;
                for (size_t i = 0; i < total; ++i) {
                    if (!isfinite(w.samples[i]) || w.samples[i] < -1.01f || w.samples[i] > 1.01f) {
                        range_ok = false;
                        break;
                    }
                }
                printf("  [WAV] %-26s %uch %2u-bit %5u Hz %5u frames %.3fs\n",
                       rel, w.channels, w.bits_per_sample, w.sample_rate, w.frame_count, w.duration_sec);
                if (range_ok) st->wav_ok++;
                else {
                    fprintf(stderr, "[FAIL WAV RANGE] %s\n", rel);
                    st->wav_fail++;
                }
            } else {
                fprintf(stderr, "[FAIL WAV] %s\n", rel);
                st->wav_fail++;
            }
            wav_free(&w);
        }
    } while (FindNextFileA(h, &fd));

    FindClose(h);
}

static void test_vfs_cases(Stats *st) {
    static const char *case_paths[] = {
        "Gfx\\pointer.png",
        "gfx/EDITORGROUND.png",
        "Gfx\\objectshadow.png",
        "Gfx\\weapon10.png",
        "Gfx\\stand1.png",
        "Gfx\\winnerground.png",
        "Models\\wheel.b3d",
        "Models\\pedals.3ds",
        "models/stand.3ds",
        "Gfx\\back.png",
        "Gfx\\gamename.png",
        "Gfx\\heads.png",
        "Gfx\\line.png",
        "Language\\0",
        "Language\\powernames",
        "Gfx\\options",
        "Setup.ini",
        "Gfx\\Fnames",
    };

    printf("=== VFS Case-Insensitive Resolution Tests ===\n");
    for (size_t i = 0; i < sizeof(case_paths) / sizeof(case_paths[0]); ++i) {
        char resolved[1024];
        if (vfs_resolve_read(case_paths[i], resolved, sizeof(resolved))) {
            st->vfs_ok++;
        } else {
            fprintf(stderr, "[FAIL VFS] %s\n", case_paths[i]);
            st->vfs_fail++;
        }
    }

    /* Missing files must return false */
    if (!vfs_exists("Gfx\\ButtonBackground.png") && !vfs_exists("Gfx\\EditorPowerUp.png") && !vfs_exists("Gfx\\CyclePaint")) {
        st->vfs_ok++;
    } else {
        fprintf(stderr, "[FAIL VFS] expected missing refs to return false\n");
        st->vfs_fail++;
    }

    /* Writable classification checks */
    if (vfs_is_writable_path("Setup.ini") &&
        vfs_is_writable_path("gfx/options") &&
        vfs_is_writable_path("Tracks\\MyTrack") &&
        vfs_is_writable_path(".alphaguitemp") &&
        !vfs_is_writable_path("Models\\NewCharacter.b3d")) {
        st->vfs_ok++;
    } else {
        fprintf(stderr, "[FAIL VFS] writable classification mismatch\n");
        st->vfs_fail++;
    }

    /* Author path stripping test */
    char stripped[260];
    vfs_strip_author_path("D:/BlitzSource/TriCycleRacers/Gfx/Weapon10.png", stripped, sizeof(stripped));
    if (_stricmp(stripped, "Gfx/Weapon10.png") == 0) st->vfs_ok++;
    else { fprintf(stderr, "[FAIL STRIP] got '%s'\n", stripped); st->path_strip_fail++; }

    vfs_strip_author_path("D:/BlitzSource/TriCycleRacer/New/Body_uv.png", stripped, sizeof(stripped));
    if (_stricmp(stripped, "Body_uv.png") == 0) st->vfs_ok++;
    else { fprintf(stderr, "[FAIL STRIP] got '%s'\n", stripped); st->path_strip_fail++; }
}

static void test_fallbacks(Stats *st) {
    TRImage a, b;
    if (tex_make_missing_fallback(&a) && a.width == 16 && a.height == 16 && a.is_fallback && a.rgba) st->fallback_ok++;
    else st->fallback_fail++;
    tex_free(&a);

    if (tex_make_solid(8, 8, 255, 255, 255, 255, &b) && b.width == 8 && b.height == 8 && b.is_fallback && b.rgba) st->fallback_ok++;
    else st->fallback_fail++;
    tex_free(&b);
}

static void test_vfs_list_dir(Stats *st) {
    char *entries[128];
    size_t n = vfs_list_dir("Tracks\\", entries, 128, false);
    if (n > 0) st->vfs_ok++;
    else {
        printf("FAIL: vfs_list_dir('Tracks\\') returned 0 entries\n");
        st->vfs_fail++;
    }
    for (size_t i = 0; i < n; ++i) {
        vfs_free(entries[i]);
    }
}

int main(int argc, char **argv) {
    const char *root = (argc > 1) ? argv[1] : "c:\\Users\\darkp\\Documents\\Trike-Racers_Win_EN_CD\\game_files";
    printf("Asset root: %s\n", root);

    if (!vfs_set_root(root)) {
        fprintf(stderr, "FATAL: vfs_set_root failed for %s\n", root);
        return 1;
    }
    printf("Indexed files: %zu\n\n", vfs_indexed_count());

    Stats st;
    memset(&st, 0, sizeof(st));

    test_vfs_cases(&st);
    test_vfs_list_dir(&st);
    test_fallbacks(&st);
    printf("\n=== Full Asset Load Sweep ===\n");
    walk_and_test(root, "", &st);

    tex_shutdown();
    vfs_shutdown();

    printf("\n=== SUMMARY ===\n");
    printf("  VFS tests : %d pass, %d fail\n", st.vfs_ok, st.vfs_fail);
    printf("  Fallbacks : %d pass, %d fail\n", st.fallback_ok, st.fallback_fail);
    printf("  PNG       : %d pass, %d fail\n", st.png_ok, st.png_fail);
    printf("  JPG       : %d pass, %d fail\n", st.jpg_ok, st.jpg_fail);
    printf("  B3D       : %d pass, %d fail\n", st.b3d_ok, st.b3d_fail);
    printf("  3DS       : %d pass, %d fail\n", st.m3ds_ok, st.m3ds_fail);
    printf("  WAV       : %d pass, %d fail\n", st.wav_ok, st.wav_fail);
    printf("  Normals   : %d fail\n", st.normal_checks_fail);
    printf("  PathStrip : %d fail\n", st.path_strip_fail);

    int total_fail = st.vfs_fail + st.fallback_fail + st.png_fail + st.jpg_fail +
                     st.b3d_fail + st.m3ds_fail + st.wav_fail +
                     st.normal_checks_fail + st.path_strip_fail;
    int total_pass = st.vfs_ok + st.fallback_ok + st.png_ok + st.jpg_ok +
                     st.b3d_ok + st.m3ds_ok + st.wav_ok;
    printf("  TOTAL     : %d pass, %d fail\n", total_pass, total_fail);
    return total_fail == 0 ? 0 : 1;
}

