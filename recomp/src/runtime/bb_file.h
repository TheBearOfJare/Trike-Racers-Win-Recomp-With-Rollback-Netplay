/*
 * bb_file.h - Blitz3D file & directory runtime routed through assets/vfs.h.
 *
 * All reads resolve case-insensitively inside the VFS root (game_files/);
 * all writes route to the writable save root if configured.
 */

#ifndef BB_FILE_H
#define BB_FILE_H

#include "bb_api.h"

#ifdef __cplusplus
extern "C" {
#endif

void     bb_file_system_init(void);
void     bb_file_system_shutdown(void);
void     bb_file_set_data_root(const char *root_dir);
const char *bb_file_resolve_asset(const char *path, char *buf, size_t cap);

int32_t  bb_file_open(const char *path);
int32_t  bb_file_read_open(const char *path);
int32_t  bb_file_write_open(const char *path);
void     bb_file_close(int32_t handle);
int32_t  bb_file_eof(int32_t handle);
int32_t  bb_file_read_byte(int32_t handle);
int32_t  bb_file_read_int(int32_t handle);
float    bb_file_read_float(int32_t handle);
uint32_t bb_file_read_line(BBState *s, int32_t handle);
void     bb_file_write_byte(int32_t handle, int32_t val);
void     bb_file_write_int(int32_t handle, int32_t val);
void     bb_file_write_float(int32_t handle, float val);
void     bb_file_write_line(int32_t handle, const char *text);
void     bb_file_delete(const char *path);
int32_t  bb_file_type(const char *path);
uint32_t bb_file_current_dir(BBState *s);
void     bb_file_change_dir(const char *path);
int32_t  bb_file_read_dir(const char *path);
uint32_t bb_file_next_file(BBState *s, int32_t dir_handle);

#ifdef __cplusplus
}
#endif

#endif /* BB_FILE_H */
