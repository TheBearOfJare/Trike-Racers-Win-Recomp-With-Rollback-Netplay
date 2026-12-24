/*
 * file_test.c - Unit tests for bb_file_change_dir and bb_file_resolve_asset edge cases.
 */

#define _CRT_SECURE_NO_WARNINGS
#include "bb_file.h"
#include "bb_string.h"
#include "bb_arenas.h"
#include "../assets/vfs.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_pass = 0;
static int g_fail = 0;

static void check(int cond, const char *name) {
    if (cond) {
        g_pass++;
    } else {
        g_fail++;
        printf("FAIL: %s\n", name);
    }
}

int main(int argc, char **argv) {
    const char *root = (argc > 1) ? argv[1] : "game_files";
    if (!vfs_set_root(root)) {
        fprintf(stderr, "FATAL: vfs_set_root('%s') failed\n", root);
        return 1;
    }

    bb_file_set_data_root(root);
    bb_file_system_init();

    BBState s;
    memset(&s, 0, sizeof(s));
    s.mem_size = BB_MEM_SIZE;
    s.mem = (uint8_t *)calloc(1, s.mem_size);
    if (!s.mem) return 1;
    bb_arenas_init(&s);

    /* 1. ChangeDir onto a regular file is a no-op */
    bb_file_change_dir("");
    uint32_t h0 = bb_file_current_dir(&s);
    const char *cwd0 = bb_str_cstr(&s, h0);
    check(strcmp(cwd0, ".\\") == 0, "Initial cwd is .\\");

    bb_file_change_dir("Setup.ini");
    check(strcmp(bb_str_cstr(&s, bb_file_current_dir(&s)), ".\\") == 0,
          "ChangeDir('Setup.ini') is a no-op");

    /* 2. ChangeDir with wrong case, trailing slashes, and mixed separators */
    bb_file_change_dir("gfx\\");
    check(strcmp(bb_str_cstr(&s, bb_file_current_dir(&s)), "gfx\\") == 0,
          "ChangeDir('gfx\\') succeeds case-insensitively");

    bb_file_change_dir("MainBack.gui");
    check(strcmp(bb_str_cstr(&s, bb_file_current_dir(&s)), "gfx\\") == 0,
          "ChangeDir onto file inside subdir is a no-op");

    /* 3. ChangeDir with .. */
    bb_file_change_dir("..");
    check(strcmp(bb_str_cstr(&s, bb_file_current_dir(&s)), ".\\") == 0,
          "ChangeDir('..') returns to root");

    bb_file_change_dir("Gfx/");
    check(strcmp(bb_str_cstr(&s, bb_file_current_dir(&s)), "Gfx\\") == 0,
          "ChangeDir('Gfx/') normalizes forward slash");

    bb_file_change_dir(".");
    check(strcmp(bb_str_cstr(&s, bb_file_current_dir(&s)), ".\\") == 0,
          "ChangeDir('.') resets to root");

    /* 4. ReadDir('Tracks\\') lists shipped tracks */
    int32_t dh = bb_file_read_dir("Tracks\\");
    check(dh > 0, "ReadDir('Tracks\\') returns valid handle");
    int track_entries = 0;
    if (dh > 0) {
        for (;;) {
            uint32_t fh = bb_file_next_file(&s, dh);
            const char *name = bb_str_cstr(&s, fh);
            if (!name || !name[0]) break;
            track_entries++;
        }
    }
    check(track_entries > 0, "ReadDir('Tracks\\') enumerates >= 1 shipped track");

    /* 5. bb_file_resolve_asset edge cases */
    char buf[512];
    const char *r_empty = bb_file_resolve_asset("", buf, sizeof(buf));
    check(r_empty && r_empty[0] == '\0', "resolve_asset('') returns empty string");

    const char *r_author = bb_file_resolve_asset(
        "D:/BlitzSource/TriCycleRacer/Gfx/Font.png", buf, sizeof(buf));
    check(r_author && vfs_exists(r_author),
          "resolve_asset strips author prefix for Font.png");

    const char *r_bare = bb_file_resolve_asset("Font.png", buf, sizeof(buf));
    check(r_bare && vfs_exists(r_bare),
          "resolve_asset finds bare Font.png in Gfx\\");

    const char *r_miss = bb_file_resolve_asset("DoesNotExist_12345.png", buf, sizeof(buf));
    check(r_miss && !vfs_exists(r_miss),
          "resolve_asset returns non-existent path without crashing");

    bb_file_system_shutdown();
    vfs_shutdown();
    free(s.mem);

    printf("=== file_test: %d pass, %d fail ===\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
