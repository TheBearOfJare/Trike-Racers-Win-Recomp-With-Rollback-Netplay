#define _CRT_SECURE_NO_WARNINGS
#include "vfs.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>
#  include <direct.h>
#  define TR_SEP '\\'
#else
#  include <dirent.h>
#  include <sys/stat.h>
#  define TR_SEP '/'
#endif

typedef struct VfsEntry {
    char *key_lower;   /* normalized lowercase relative path with '/' */
    char *rel_actual;  /* actual on-disk relative path with OS separator */
    struct VfsEntry *next;
} VfsEntry;

#define VFS_BUCKET_COUNT 1024

static char g_root[1024];
static char g_save_root[1024];
static bool g_has_save_root = false;
static VfsEntry *g_buckets[VFS_BUCKET_COUNT];
static size_t g_entry_count = 0;

static uint32_t fnv1a_lower(const char *s) {
    uint32_t h = 2166136261u;
    for (; *s; ++s) {
        h ^= (uint8_t)tolower((unsigned char)*s);
        h *= 16777619u;
    }
    return h;
}

static char *tr_strdup(const char *s) {
    size_t n = strlen(s) + 1;
    char *p = (char *)malloc(n);
    if (p) memcpy(p, s, n);
    return p;
}

static void normalize_key(const char *in, char *out, size_t out_cap) {
    size_t j = 0;
    bool prev_slash = false;
    const char *p = in;

    /* Skip leading "./" or ".\ " or slashes */
    while (*p == '/' || *p == '\\' || (p[0] == '.' && (p[1] == '/' || p[1] == '\\'))) {
        if (*p == '.') p += 2;
        else ++p;
    }

    for (; *p && j + 1 < out_cap; ++p) {
        char c = *p;
        if (c == '\\' || c == '/') {
            if (!prev_slash) {
                out[j++] = '/';
                prev_slash = true;
            }
        } else {
            out[j++] = (char)tolower((unsigned char)c);
            prev_slash = false;
        }
    }
    while (j > 0 && out[j - 1] == '/') --j;
    out[j] = '\0';
}

static void trim_trailing_sep(char *path) {
    size_t n = strlen(path);
    while (n > 0 && (path[n - 1] == '\\' || path[n - 1] == '/')) {
        /* Preserve drive root like "C:\" */
        if (n == 3 && path[1] == ':') break;
        path[--n] = '\0';
    }
}

static void join_path(const char *base, const char *rel, char *out, size_t out_cap) {
    size_t blen = strlen(base);
    bool need_sep = (blen > 0 && base[blen - 1] != '\\' && base[blen - 1] != '/');
    snprintf(out, out_cap, "%s%s%s", base, need_sep ? "\\" : "", rel);
    for (char *p = out; *p; ++p) {
        if (*p == '/' || *p == '\\') *p = TR_SEP;
    }
}

static void vfs_clear_index(void) {
    for (size_t i = 0; i < VFS_BUCKET_COUNT; ++i) {
        VfsEntry *e = g_buckets[i];
        while (e) {
            VfsEntry *next = e->next;
            free(e->key_lower);
            free(e->rel_actual);
            free(e);
            e = next;
        }
        g_buckets[i] = NULL;
    }
    g_entry_count = 0;
}

static void vfs_insert(const char *rel_actual) {
    char key[1024];
    normalize_key(rel_actual, key, sizeof(key));
    if (key[0] == '\0') return;

    uint32_t b = fnv1a_lower(key) % VFS_BUCKET_COUNT;
    for (VfsEntry *e = g_buckets[b]; e; e = e->next) {
        if (strcmp(e->key_lower, key) == 0) return;
    }

    VfsEntry *e = (VfsEntry *)malloc(sizeof(VfsEntry));
    if (!e) return;
    e->key_lower = tr_strdup(key);
    e->rel_actual = tr_strdup(rel_actual);
    e->next = g_buckets[b];
    g_buckets[b] = e;
    g_entry_count++;
}

static bool os_file_exists(const char *os_path) {
#ifdef _WIN32
    DWORD attr = GetFileAttributesA(os_path);
    return (attr != INVALID_FILE_ATTRIBUTES) && !(attr & FILE_ATTRIBUTE_DIRECTORY);
#else
    struct stat st;
    return stat(os_path, &st) == 0 && !S_ISDIR(st.st_mode);
#endif
}

static bool os_dir_exists(const char *os_path) {
#ifdef _WIN32
    DWORD attr = GetFileAttributesA(os_path);
    return (attr != INVALID_FILE_ATTRIBUTES) && (attr & FILE_ATTRIBUTE_DIRECTORY);
#else
    struct stat st;
    return stat(os_path, &st) == 0 && S_ISDIR(st.st_mode);
#endif
}

static void create_parent_dirs(const char *os_path) {
    char tmp[1024];
    snprintf(tmp, sizeof(tmp), "%s", os_path);
    for (char *p = tmp + 1; *p; ++p) {
        if (*p == '\\' || *p == '/') {
            if (p - tmp == 2 && tmp[1] == ':') continue;
            char saved = *p;
            *p = '\0';
#ifdef _WIN32
            CreateDirectoryA(tmp, NULL);
#else
            mkdir(tmp, 0755);
#endif
            *p = saved;
        }
    }
}

#ifdef _WIN32
static void index_dir_recursive(const char *base_dir, const char *rel_prefix) {
    char search[1024];
    if (rel_prefix[0] == '\0') {
        snprintf(search, sizeof(search), "%s\\*", base_dir);
    } else {
        snprintf(search, sizeof(search), "%s\\%s\\*", base_dir, rel_prefix);
    }

    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(search, &fd);
    if (h == INVALID_HANDLE_VALUE) return;

    do {
        if (strcmp(fd.cFileName, ".") == 0 || strcmp(fd.cFileName, "..") == 0) continue;
        char rel[1024];
        if (rel_prefix[0] == '\0') {
            snprintf(rel, sizeof(rel), "%s", fd.cFileName);
        } else {
            snprintf(rel, sizeof(rel), "%s\\%s", rel_prefix, fd.cFileName);
        }

        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            index_dir_recursive(base_dir, rel);
        } else {
            vfs_insert(rel);
        }
    } while (FindNextFileA(h, &fd));

    FindClose(h);
}
#else
static void index_dir_recursive(const char *base_dir, const char *rel_prefix) {
    char full[1024];
    if (rel_prefix[0] == '\0') snprintf(full, sizeof(full), "%s", base_dir);
    else snprintf(full, sizeof(full), "%s/%s", base_dir, rel_prefix);
    DIR *d = opendir(full);
    if (!d) return;
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) continue;
        char rel[1024], os[1024];
        if (rel_prefix[0] == '\0') snprintf(rel, sizeof(rel), "%s", ent->d_name);
        else snprintf(rel, sizeof(rel), "%s/%s", rel_prefix, ent->d_name);
        snprintf(os, sizeof(os), "%s/%s", base_dir, rel);
        if (os_dir_exists(os)) index_dir_recursive(base_dir, rel);
        else vfs_insert(rel);
    }
    closedir(d);
}
#endif

bool vfs_set_root(const char *root_dir) {
    if (!root_dir || !root_dir[0]) return false;
    vfs_clear_index();
    snprintf(g_root, sizeof(g_root), "%s", root_dir);
    trim_trailing_sep(g_root);
    if (!os_dir_exists(g_root)) {
        g_root[0] = '\0';
        return false;
    }
    index_dir_recursive(g_root, "");
    return true;
}

bool vfs_set_save_root(const char *save_dir) {
    if (!save_dir || !save_dir[0]) {
        g_save_root[0] = '\0';
        g_has_save_root = false;
        return true;
    }
    snprintf(g_save_root, sizeof(g_save_root), "%s", save_dir);
    trim_trailing_sep(g_save_root);
    g_has_save_root = true;
    return true;
}

void vfs_shutdown(void) {
    vfs_clear_index();
    g_root[0] = '\0';
    g_save_root[0] = '\0';
    g_has_save_root = false;
}

bool vfs_is_writable_path(const char *rel_path) {
    if (!rel_path) return false;
    char key[1024];
    normalize_key(rel_path, key, sizeof(key));
    if (strcmp(key, "setup.ini") == 0) return true;
    if (strcmp(key, "gfx/options") == 0) return true;
    if (strcmp(key, ".alphaguitemp") == 0) return true;
    if (strncmp(key, "tracks/", 7) == 0) return true;
    return false;
}

bool vfs_resolve_read(const char *rel_path, char *out_buf, size_t out_cap) {
    if (!rel_path || !out_buf || out_cap == 0) return false;

    char key[1024];
    normalize_key(rel_path, key, sizeof(key));
    if (key[0] == '\0') return false;

    /* Check writable override root first */
    if (g_has_save_root && vfs_is_writable_path(key)) {
        char cand[1024];
        join_path(g_save_root, key, cand, sizeof(cand));
        if (os_file_exists(cand)) {
            snprintf(out_buf, out_cap, "%s", cand);
            return true;
        }
    }

    if (g_root[0] == '\0') return false;

    /* Fast case-insensitive index lookup */
    uint32_t b = fnv1a_lower(key) % VFS_BUCKET_COUNT;
    for (VfsEntry *e = g_buckets[b]; e; e = e->next) {
        if (strcmp(e->key_lower, key) == 0) {
            join_path(g_root, e->rel_actual, out_buf, out_cap);
            return true;
        }
    }

    /* Fallback: direct OS check in case a file was added after vfs_set_root */
    char direct[1024];
    join_path(g_root, key, direct, sizeof(direct));
    if (os_file_exists(direct)) {
        snprintf(out_buf, out_cap, "%s", direct);
        return true;
    }

    return false;
}

bool vfs_resolve_write(const char *rel_path, char *out_buf, size_t out_cap, bool create_dirs) {
    if (!rel_path || !out_buf || out_cap == 0) return false;
    const char *base = g_has_save_root ? g_save_root : g_root;
    if (base[0] == '\0') return false;

    char key[1024];
    normalize_key(rel_path, key, sizeof(key));
    if (key[0] == '\0') return false;

    join_path(base, key, out_buf, out_cap);
    if (create_dirs) {
        create_parent_dirs(out_buf);
    }
    return true;
}

bool vfs_exists(const char *rel_path) {
    char buf[1024];
    return vfs_resolve_read(rel_path, buf, sizeof(buf));
}

bool vfs_read_os_file(const char *os_path, uint8_t **out_data, size_t *out_size) {
    if (!os_path || !out_data || !out_size) return false;
    *out_data = NULL;
    *out_size = 0;

    FILE *f = fopen(os_path, "rb");
    if (!f) return false;

    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    if (sz < 0) {
        fclose(f);
        return false;
    }
    fseek(f, 0, SEEK_SET);

    uint8_t *buf = (uint8_t *)malloc((size_t)sz + 1);
    if (!buf) {
        fclose(f);
        return false;
    }

    size_t got = (sz > 0) ? fread(buf, 1, (size_t)sz, f) : 0;
    fclose(f);
    if (got != (size_t)sz) {
        free(buf);
        return false;
    }
    buf[sz] = 0;
    *out_data = buf;
    *out_size = (size_t)sz;
    return true;
}

bool vfs_read_file(const char *rel_path, uint8_t **out_data, size_t *out_size) {
    char os_path[1024];
    if (!vfs_resolve_read(rel_path, os_path, sizeof(os_path))) return false;
    return vfs_read_os_file(os_path, out_data, out_size);
}

bool vfs_write_file(const char *rel_path, const void *data, size_t size) {
    char os_path[1024];
    if (!vfs_resolve_write(rel_path, os_path, sizeof(os_path), true)) return false;

    FILE *f = fopen(os_path, "wb");
    if (!f) return false;
    size_t wrote = (size > 0 && data) ? fwrite(data, 1, size, f) : 0;
    fclose(f);
    return wrote == size;
}

void vfs_free(void *ptr) {
    free(ptr);
}

void vfs_strip_author_path(const char *raw_path, char *out_buf, size_t out_cap) {
    if (!raw_path || !out_buf || out_cap == 0) return;

    char norm[1024];
    size_t len = strlen(raw_path);
    if (len >= sizeof(norm)) len = sizeof(norm) - 1;
    for (size_t i = 0; i < len; ++i) {
        norm[i] = (raw_path[i] == '\\') ? '/' : raw_path[i];
    }
    norm[len] = '\0';

    /* Case-insensitive match against known author source prefixes */
    static const char *prefixes[] = {
        "d:/blitzsource/tricycleracers/",
        "d:/blitzsource/tricycleracer/",
        "d:/blitzsource/"
    };

    char low[1024];
    for (size_t i = 0; i <= len; ++i) {
        low[i] = (char)tolower((unsigned char)norm[i]);
    }

    const char *result = norm;
    for (size_t i = 0; i < sizeof(prefixes) / sizeof(prefixes[0]); ++i) {
        size_t plen = strlen(prefixes[i]);
        if (strncmp(low, prefixes[i], plen) == 0) {
            result = norm + plen;
            /* Collapse leading "New/" subfolder used by author's rig exports */
            if (_strnicmp(result, "New/", 4) == 0) {
                result += 4;
            }
            break;
        }
    }

    /* If still absolute (drive letter), fall back to basename */
    if (isalpha((unsigned char)result[0]) && result[1] == ':') {
        const char *slash = strrchr(result, '/');
        if (slash) result = slash + 1;
    }

    snprintf(out_buf, out_cap, "%s", result);
}

static void list_dir_from_base(const char *base_dir, const char *key,
                               char **out_buf, int max_entries, size_t *count) {
    if (!base_dir || !base_dir[0] || (int)*count >= max_entries) return;

    char dir_os[1024];
    if (key[0] == '\0') {
        snprintf(dir_os, sizeof(dir_os), "%s", base_dir);
    } else {
        join_path(base_dir, key, dir_os, sizeof(dir_os));
    }
    trim_trailing_sep(dir_os);
    if (!os_dir_exists(dir_os)) return;

#ifdef _WIN32
    char search[1024];
    snprintf(search, sizeof(search), "%s\\*", dir_os);
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(search, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (strcmp(fd.cFileName, ".") == 0 || strcmp(fd.cFileName, "..") == 0) continue;
        bool dup = false;
        for (size_t i = 0; i < *count; ++i) {
            if (_stricmp(out_buf[i], fd.cFileName) == 0) {
                dup = true;
                break;
            }
        }
        if (!dup && (int)*count < max_entries) {
            out_buf[*count] = tr_strdup(fd.cFileName);
            if (out_buf[*count]) (*count)++;
        }
    } while (FindNextFileA(h, &fd) && (int)*count < max_entries);
    FindClose(h);
#else
    DIR *d = opendir(dir_os);
    if (!d) return;
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL && (int)*count < max_entries) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) continue;
        bool dup = false;
        for (size_t i = 0; i < *count; ++i) {
            if (strcasecmp(out_buf[i], ent->d_name) == 0) {
                dup = true;
                break;
            }
        }
        if (!dup) {
            out_buf[*count] = tr_strdup(ent->d_name);
            if (out_buf[*count]) (*count)++;
        }
    }
    closedir(d);
#endif
}

size_t vfs_list_dir(const char *rel_path, char **out_buf, int max_entries, bool create_dirs) {
    if (!out_buf || max_entries <= 0) return 0;
    char key[1024];
    normalize_key(rel_path ? rel_path : "", key, sizeof(key));

    if (create_dirs && g_has_save_root) {
        char target[1024];
        if (key[0] == '\0') snprintf(target, sizeof(target), "%s\\.", g_save_root);
        else snprintf(target, sizeof(target), "%s\\%s\\.", g_save_root, key);
        create_parent_dirs(target);
    }

    size_t count = 0;
    /* List data_root first, then merge/deduplicate save_root (case-insensitive) */
    list_dir_from_base(g_root, key, out_buf, max_entries, &count);
    if (g_has_save_root && strcmp(g_save_root, g_root) != 0) {
        list_dir_from_base(g_save_root, key, out_buf, max_entries, &count);
    }
    if ((int)count < max_entries) {
        out_buf[count] = NULL;
    }
    return count;
}

size_t vfs_indexed_count(void) {
    return g_entry_count;
}

