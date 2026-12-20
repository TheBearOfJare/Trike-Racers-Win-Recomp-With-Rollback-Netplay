#ifndef TR_VFS_H
#define TR_VFS_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Initialize/re-initialize the case-insensitive VFS rooted at `root_dir` (e.g. "game_files").
 * Returns true on success (directory exists and was indexed). */
bool vfs_set_root(const char *root_dir);

/* Optional writable override directory for runtime outputs (Setup.ini, Gfx\options,
 * Tracks\<name>, .alphaguitemp). Pass NULL to disable redirection. */
bool vfs_set_save_root(const char *save_dir);

/* Free all internal VFS indexes. */
void vfs_shutdown(void);

/* Returns true if `rel_path` matches a known runtime-writable file pattern. */
bool vfs_is_writable_path(const char *rel_path);

/* Resolve a game-relative path (case-insensitive, '/' or '\' accepted) for reading.
 * If save_root is set and the file exists there (for writable paths), save_root wins.
 * Writes an OS path into `out_buf` and returns true if found. */
bool vfs_resolve_read(const char *rel_path, char *out_buf, size_t out_cap);

/* Resolve a game-relative path for writing (routed to save_root if set, else root_dir).
 * Creates parent directories if `create_dirs` is true. */
bool vfs_resolve_write(const char *rel_path, char *out_buf, size_t out_cap, bool create_dirs);

/* Returns true if the file exists via vfs_resolve_read. */
bool vfs_exists(const char *rel_path);

/* Read an entire file into a malloc'd buffer. Free with vfs_free(). */
bool vfs_read_file(const char *rel_path, uint8_t **out_data, size_t *out_size);

/* Read an entire file from an explicit OS path (bypasses VFS lookup). */
bool vfs_read_os_file(const char *os_path, uint8_t **out_data, size_t *out_size);

/* Write a buffer to a VFS path (routed via vfs_resolve_write). */
bool vfs_write_file(const char *rel_path, const void *data, size_t size);

/* Free buffer allocated by vfs_read_file / vfs_read_os_file. */
void vfs_free(void *ptr);

/* List directory entries under a VFS path (case-insensitive listing).
 * Writes NULL-terminated relative paths into out_buf array. Returns number of entries.
 * Creates parent directories for `rel_path` if `create_dirs` is true and it doesn't exist. */
size_t vfs_list_dir(const char *rel_path, char **out_buf, int max_entries, bool create_dirs);

/* Strip hardcoded author path prefixes (e.g. "D:/BlitzSource/TriCycleRacer(s)/")
 * and normalize backslashes. Writes relative path (or basename fallback) into out_buf. */
void vfs_strip_author_path(const char *raw_path, char *out_buf, size_t out_cap);

/* Return number of indexed files under the VFS root. */
size_t vfs_indexed_count(void);

#ifdef __cplusplus
}
#endif

#endif /* TR_VFS_H */

