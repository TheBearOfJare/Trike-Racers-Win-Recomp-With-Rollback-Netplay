/*
 * bb_file.c - Blitz3D file & directory runtime routed through assets/vfs.h.
 */

#define _CRT_SECURE_NO_WARNINGS
#include "bb_file.h"
#include "bb_string.h"
#include "../assets/vfs.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

#define BB_MAX_FILES 64
#define BB_MAX_DIRS  16
#define BB_MAX_PATH  512

typedef struct BBFileSlot {
    int   used;
    FILE *fp;
} BBFileSlot;

typedef struct BBDirSlot {
    int used;
#ifdef _WIN32
    HANDLE           find;
    WIN32_FIND_DATAA data;
    int              first;
#endif
} BBDirSlot;

static BBFileSlot g_files[BB_MAX_FILES];
static BBDirSlot  g_dirs[BB_MAX_DIRS];
static char       g_cwd[BB_MAX_PATH];
static char       g_data_root[BB_MAX_PATH];

static void normalize_slashes(char *p) {
    for (; *p; ++p) {
        if (*p == '/') *p = '\\';
    }
}

void bb_file_set_data_root(const char *root_dir) {
    if (!root_dir) {
        g_data_root[0] = '\0';
        return;
    }
    strncpy(g_data_root, root_dir, sizeof(g_data_root) - 1u);
    g_data_root[sizeof(g_data_root) - 1u] = '\0';
    normalize_slashes(g_data_root);
    size_t n = strlen(g_data_root);
    while (n > 0 && g_data_root[n - 1] == '\\') g_data_root[--n] = '\0';
}

const char *bb_file_resolve_asset(const char *path, char *buf, size_t cap) {
    if (!path || !path[0] || !buf || cap < 8u) return path;
    char stripped[BB_MAX_PATH];
    vfs_strip_author_path(path, stripped, sizeof(stripped));
    if (vfs_exists(stripped)) {
        strncpy(buf, stripped, cap - 1u);
        buf[cap - 1u] = '\0';
        return buf;
    }
    if (g_cwd[0] != '\0') {
        snprintf(buf, cap, "%s\\%s", g_cwd, stripped);
        if (vfs_exists(buf)) return buf;
    }
    if (!strchr(stripped, '\\') && !strchr(stripped, '/')) {
        snprintf(buf, cap, "Gfx\\%s", stripped);
        if (vfs_exists(buf)) return buf;
        snprintf(buf, cap, "Models\\%s", stripped);
        if (vfs_exists(buf)) return buf;
        snprintf(buf, cap, "Sounds\\%s", stripped);
        if (vfs_exists(buf)) return buf;
    }
    strncpy(buf, stripped, cap - 1u);
    buf[cap - 1u] = '\0';
    return buf;
}

static void join_rel_path(const char *path, char *out, size_t cap) {
    if (!path || !path[0]) {
        strncpy(out, g_cwd, cap - 1u);
        out[cap - 1u] = '\0';
        return;
    }
    char tmp[BB_MAX_PATH];
    strncpy(tmp, path, sizeof(tmp) - 1u);
    tmp[sizeof(tmp) - 1u] = '\0';
    normalize_slashes(tmp);

    /* Strip leading .\ or / */
    const char *rel = tmp;
    if (rel[0] == '.' && rel[1] == '\\') rel += 2;
    else if (rel[0] == '\\') rel += 1;

    if (g_cwd[0] != '\0') {
        snprintf(out, cap, "%s\\%s", g_cwd, rel);
    } else {
        strncpy(out, rel, cap - 1u);
        out[cap - 1u] = '\0';
    }
}

void bb_file_system_init(void) {
    memset(g_files, 0, sizeof(g_files));
    memset(g_dirs, 0, sizeof(g_dirs));
    g_cwd[0] = '\0';
}

void bb_file_system_shutdown(void) {
    for (int i = 0; i < BB_MAX_FILES; ++i) {
        if (g_files[i].used && g_files[i].fp) {
            fclose(g_files[i].fp);
        }
        g_files[i].used = 0;
        g_files[i].fp = NULL;
    }
#ifdef _WIN32
    for (int i = 0; i < BB_MAX_DIRS; ++i) {
        if (g_dirs[i].used && g_dirs[i].find != INVALID_HANDLE_VALUE) {
            FindClose(g_dirs[i].find);
        }
        g_dirs[i].used = 0;
        g_dirs[i].find = INVALID_HANDLE_VALUE;
    }
#endif
}

static int32_t alloc_file_slot(FILE *fp) {
    if (!fp) return 0;
    for (int i = 0; i < BB_MAX_FILES; ++i) {
        if (!g_files[i].used) {
            g_files[i].used = 1;
            g_files[i].fp = fp;
            return (int32_t)(i + 1);
        }
    }
    fclose(fp);
    return 0;
}

static FILE *get_fp(int32_t handle) {
    if (handle <= 0 || handle > BB_MAX_FILES) return NULL;
    BBFileSlot *slot = &g_files[handle - 1];
    return slot->used ? slot->fp : NULL;
}

int32_t bb_file_open(const char *path) {
    char rel[BB_MAX_PATH], os[BB_MAX_PATH];
    join_rel_path(path, rel, sizeof(rel));
    if (!vfs_resolve_read(rel, os, sizeof(os))) {
        if (!vfs_resolve_write(rel, os, sizeof(os), true)) return 0;
    }
    FILE *fp = fopen(os, "r+b");
    if (!fp) fp = fopen(os, "rb");
    return alloc_file_slot(fp);
}

int32_t bb_file_read_open(const char *path) {
    char rel[BB_MAX_PATH], os[BB_MAX_PATH];
    join_rel_path(path, rel, sizeof(rel));
    if (!vfs_resolve_read(rel, os, sizeof(os))) return 0;
    return alloc_file_slot(fopen(os, "rb"));
}

int32_t bb_file_write_open(const char *path) {
    char rel[BB_MAX_PATH], os[BB_MAX_PATH];
    join_rel_path(path, rel, sizeof(rel));
    if (!vfs_resolve_write(rel, os, sizeof(os), true)) return 0;
    return alloc_file_slot(fopen(os, "wb"));
}

void bb_file_close(int32_t handle) {
    if (handle <= 0 || handle > BB_MAX_FILES) return;
    BBFileSlot *slot = &g_files[handle - 1];
    if (slot->used) {
        if (slot->fp) fclose(slot->fp);
        slot->fp = NULL;
        slot->used = 0;
    }
}

int32_t bb_file_eof(int32_t handle) {
    FILE *fp = get_fp(handle);
    if (!fp) return 1;
    if (feof(fp)) return 1;
    int c = fgetc(fp);
    if (c == EOF) return 1;
    ungetc(c, fp);
    return 0;
}

int32_t bb_file_read_byte(int32_t handle) {
    FILE *fp = get_fp(handle);
    if (!fp) return 0;
    int c = fgetc(fp);
    return (c == EOF) ? 0 : (int32_t)(uint8_t)c;
}

int32_t bb_file_read_int(int32_t handle) {
    FILE *fp = get_fp(handle);
    if (!fp) return 0;
    int32_t v = 0;
    if (fread(&v, 4, 1, fp) != 1) return 0;
    return v;
}

float bb_file_read_float(int32_t handle) {
    FILE *fp = get_fp(handle);
    if (!fp) return 0.0f;
    float v = 0.0f;
    if (fread(&v, 4, 1, fp) != 1) return 0.0f;
    return v;
}

uint32_t bb_file_read_line(BBState *s, int32_t handle) {
    FILE *fp = get_fp(handle);
    if (!fp) return bb_str_new_len(s, "", 0u);
    size_t cap = 256u, len = 0u;
    char *buf = (char *)malloc(cap);
    if (!buf) return bb_str_new_len(s, "", 0u);
    int c;
    while ((c = fgetc(fp)) != EOF) {
        if (c == '\n') break;
        if (c == '\r') {
            int nxt = fgetc(fp);
            if (nxt != '\n' && nxt != EOF) ungetc(nxt, fp);
            break;
        }
        if (len + 1u >= cap) {
            cap *= 2u;
            char *nb = (char *)realloc(buf, cap);
            if (!nb) break;
            buf = nb;
        }
        buf[len++] = (char)c;
    }
    uint32_t out = bb_str_new_len(s, buf, (uint32_t)len);
    free(buf);
    return out;
}

void bb_file_write_byte(int32_t handle, int32_t val) {
    FILE *fp = get_fp(handle);
    if (!fp) return;
    uint8_t b = (uint8_t)(val & 0xFF);
    fwrite(&b, 1, 1, fp);
}

void bb_file_write_int(int32_t handle, int32_t val) {
    FILE *fp = get_fp(handle);
    if (!fp) return;
    fwrite(&val, 4, 1, fp);
}

void bb_file_write_float(int32_t handle, float val) {
    FILE *fp = get_fp(handle);
    if (!fp) return;
    fwrite(&val, 4, 1, fp);
}

void bb_file_write_line(int32_t handle, const char *text) {
    FILE *fp = get_fp(handle);
    if (!fp) return;
    if (text && text[0]) fputs(text, fp);
    fputs("\r\n", fp);
}

void bb_file_delete(const char *path) {
    char rel[BB_MAX_PATH], os[BB_MAX_PATH];
    join_rel_path(path, rel, sizeof(rel));
    if (vfs_resolve_write(rel, os, sizeof(os), false)) {
        remove(os);
    }
}

int32_t bb_file_type(const char *path) {
    char rel[BB_MAX_PATH], os[BB_MAX_PATH];
    join_rel_path(path, rel, sizeof(rel));
    if (vfs_resolve_read(rel, os, sizeof(os))) {
#ifdef _WIN32
        DWORD attr = GetFileAttributesA(os);
        if (attr != INVALID_FILE_ATTRIBUTES) {
            return (attr & FILE_ATTRIBUTE_DIRECTORY) ? 2 : 1;
        }
#else
        return 1;
#endif
    }
    /* Check if rel is a directory via write resolution path (no dir creation). */
    if (vfs_resolve_write(rel, os, sizeof(os), false)) {
#ifdef _WIN32
        DWORD attr = GetFileAttributesA(os);
        if (attr != INVALID_FILE_ATTRIBUTES) {
            return (attr & FILE_ATTRIBUTE_DIRECTORY) ? 2 : 1;
        }
#endif
    }
    return 0;
}

uint32_t bb_file_current_dir(BBState *s) {
    char out[BB_MAX_PATH];
    if (g_cwd[0]) snprintf(out, sizeof(out), "%s\\", g_cwd);
    else          strncpy(out, ".\\", sizeof(out));
    return bb_str_new_cstr(s, out);
}

static int os_is_dir(const char *os_path) {
#ifdef _WIN32
    DWORD attr = GetFileAttributesA(os_path);
    return (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY)) ? 1 : 0;
#else
    (void)os_path;
    return 0;
#endif
}

static int resolve_dir_os(const char *rel, char *out, size_t cap) {
    char cand[BB_MAX_PATH];
    if (g_data_root[0] != '\0') {
        if (rel && rel[0]) snprintf(cand, sizeof(cand), "%s\\%s", g_data_root, rel);
        else               snprintf(cand, sizeof(cand), "%s", g_data_root);
        size_t n = strlen(cand);
        while (n > 0 && cand[n - 1] == '\\') cand[--n] = '\0';
        if (os_is_dir(cand)) {
            strncpy(out, cand, cap - 1u);
            out[cap - 1u] = '\0';
            return 1;
        }
    }
    if (vfs_resolve_write(rel, cand, sizeof(cand), false)) {
        size_t n = strlen(cand);
        while (n > 0 && cand[n - 1] == '\\') cand[--n] = '\0';
        if (os_is_dir(cand)) {
            strncpy(out, cand, cap - 1u);
            out[cap - 1u] = '\0';
            return 1;
        }
    }
    return 0;
}

void bb_file_change_dir(const char *path) {
    if (!path || !path[0]) {
        g_cwd[0] = '\0';
        return;
    }
    char tmp[BB_MAX_PATH];
    strncpy(tmp, path, sizeof(tmp) - 1u);
    tmp[sizeof(tmp) - 1u] = '\0';
    normalize_slashes(tmp);

    /* Trim trailing backslashes */
    size_t n = strlen(tmp);
    while (n > 0 && tmp[n - 1] == '\\') tmp[--n] = '\0';

    if (strcmp(tmp, ".") == 0 || strcmp(tmp, "\\") == 0) {
        g_cwd[0] = '\0';
    } else if (strcmp(tmp, "..") == 0) {
        char *slash = strrchr(g_cwd, '\\');
        if (slash) *slash = '\0';
        else g_cwd[0] = '\0';
    } else {
        char rel[BB_MAX_PATH], os[BB_MAX_PATH];
        if (strncmp(tmp, ".\\", 2) == 0) {
            strncpy(rel, tmp + 2, sizeof(rel) - 1u);
            rel[sizeof(rel) - 1u] = '\0';
        } else {
            join_rel_path(tmp, rel, sizeof(rel));
        }
        /* Match Blitz3D/Win32 SetCurrentDirectoryA: ignore non-directories! */
        if (resolve_dir_os(rel, os, sizeof(os))) {
            strncpy(g_cwd, rel, sizeof(g_cwd) - 1u);
            g_cwd[sizeof(g_cwd) - 1u] = '\0';
        }
    }
}

int32_t bb_file_read_dir(const char *path) {
#ifdef _WIN32
    char rel[BB_MAX_PATH], os[BB_MAX_PATH], pat[BB_MAX_PATH];
    join_rel_path(path, rel, sizeof(rel));
    if (!resolve_dir_os(rel, os, sizeof(os))) return 0;
    snprintf(pat, sizeof(pat), "%s\\*", os);

    for (int i = 0; i < BB_MAX_DIRS; ++i) {
        if (!g_dirs[i].used) {
            HANDLE h = FindFirstFileA(pat, &g_dirs[i].data);
            if (h == INVALID_HANDLE_VALUE) return 0;
            g_dirs[i].used = 1;
            g_dirs[i].find = h;
            g_dirs[i].first = 1;
            return (int32_t)(i + 1);
        }
    }
#else
    (void)path;
#endif
    return 0;
}

uint32_t bb_file_next_file(BBState *s, int32_t dir_handle) {
#ifdef _WIN32
    if (dir_handle <= 0 || dir_handle > BB_MAX_DIRS) return bb_str_new_len(s, "", 0u);
    BBDirSlot *slot = &g_dirs[dir_handle - 1];
    if (!slot->used || slot->find == INVALID_HANDLE_VALUE) return bb_str_new_len(s, "", 0u);
    if (slot->first) {
        slot->first = 0;
        return bb_str_new_cstr(s, slot->data.cFileName);
    }
    if (FindNextFileA(slot->find, &slot->data)) {
        return bb_str_new_cstr(s, slot->data.cFileName);
    }
    FindClose(slot->find);
    slot->find = INVALID_HANDLE_VALUE;
    slot->used = 0;
#else
    (void)dir_handle;
#endif
    return bb_str_new_len(s, "", 0u);
}
