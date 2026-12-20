#ifndef TR_TEX_LOADER_H
#define TR_TEX_LOADER_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct TRImage {
    uint32_t width;
    uint32_t height;
    uint8_t *rgba;    /* width * height * 4 bytes, non-premultiplied RGBA8 */
    bool is_fallback; /* true if generated as missing-asset placeholder */
} TRImage;

/* Load PNG or JPEG from a VFS-relative path via Windows WIC into RGBA8. */
bool tex_load_vfs(const char *rel_path, TRImage *out);

/* Load PNG or JPEG from an explicit OS path via Windows WIC into RGBA8. */
bool tex_load_os(const char *os_path, TRImage *out);

/* Load PNG or JPEG from an in-memory buffer via Windows WIC into RGBA8. */
bool tex_load_memory(const uint8_t *data, size_t size, TRImage *out);

/* Generate a solid-color fallback RGBA8 texture (e.g. for missing assets). */
bool tex_make_solid(uint32_t width, uint32_t height,
                    uint8_t r, uint8_t g, uint8_t b, uint8_t a,
                    TRImage *out);

/* Convenience helper returning a 16x16 magenta/black checkerboard for missing refs
 * (ButtonBackground.png, EditorPowerUp.png, CyclePaint). */
bool tex_make_missing_fallback(TRImage *out);

/* Free pixel memory inside `img` and zero the struct. */
void tex_free(TRImage *img);

/* Shutdown cached WIC factory (optional; safe to call at exit). */
void tex_shutdown(void);

#ifdef __cplusplus
}
#endif

#endif /* TR_TEX_LOADER_H */

