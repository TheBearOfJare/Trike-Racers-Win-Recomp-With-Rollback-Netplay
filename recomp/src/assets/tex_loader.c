#define _CRT_SECURE_NO_WARNINGS
#define COBJMACROS
#include "tex_loader.h"
#include "vfs.h"

#include <stdlib.h>
#include <string.h>

#ifndef WIN32_LEAN_AND_MEAN
#  define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <objbase.h>
#include <wincodec.h>

static IWICImagingFactory *g_wic_factory = NULL;
static bool g_com_owned = false;

static bool ensure_wic(void) {
    if (g_wic_factory) return true;

    HRESULT hr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    if (hr == S_OK || hr == S_FALSE) {
        g_com_owned = true;
    } else if (hr != RPC_E_CHANGED_MODE) {
        return false;
    }

    hr = CoCreateInstance(&CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER,
                          &IID_IWICImagingFactory, (LPVOID *)&g_wic_factory);
    if (FAILED(hr) || !g_wic_factory) {
        g_wic_factory = NULL;
        return false;
    }
    return true;
}

static bool decode_with_wic_decoder(IWICBitmapDecoder *decoder, TRImage *out) {
    IWICBitmapFrameDecode *frame = NULL;
    IWICFormatConverter *conv = NULL;
    bool ok = false;

    HRESULT hr = IWICBitmapDecoder_GetFrame(decoder, 0, &frame);
    if (FAILED(hr) || !frame) goto cleanup;

    UINT w = 0, h = 0;
    hr = IWICBitmapFrameDecode_GetSize(frame, &w, &h);
    if (FAILED(hr) || w == 0 || h == 0) goto cleanup;

    hr = IWICImagingFactory_CreateFormatConverter(g_wic_factory, &conv);
    if (FAILED(hr) || !conv) goto cleanup;

    hr = IWICFormatConverter_Initialize(
        conv,
        (IWICBitmapSource *)frame,
        &GUID_WICPixelFormat32bppRGBA,
        WICBitmapDitherTypeNone,
        NULL,
        0.0,
        WICBitmapPaletteTypeCustom);
    if (FAILED(hr)) goto cleanup;

    uint64_t stride64 = (uint64_t)w * 4u;
    uint64_t total64 = stride64 * (uint64_t)h;
    if (total64 == 0 || stride64 > 0xFFFFFFFFull || total64 > 0x7FFFFFFFull) goto cleanup;

    uint8_t *pixels = (uint8_t *)malloc((size_t)total64);
    if (!pixels) goto cleanup;

    hr = IWICFormatConverter_CopyPixels(conv, NULL, (UINT)stride64, (UINT)total64, pixels);
    if (FAILED(hr)) {
        free(pixels);
        goto cleanup;
    }

    out->width = (uint32_t)w;
    out->height = (uint32_t)h;
    out->rgba = pixels;
    out->is_fallback = false;
    ok = true;

cleanup:
    if (conv) IWICFormatConverter_Release(conv);
    if (frame) IWICBitmapFrameDecode_Release(frame);
    return ok;
}

bool tex_load_memory(const uint8_t *data, size_t size, TRImage *out) {
    if (!data || size == 0 || size > 0xFFFFFFFFull || !out) return false;
    memset(out, 0, sizeof(*out));
    if (!ensure_wic()) return false;

    IWICStream *stream = NULL;
    IWICBitmapDecoder *decoder = NULL;
    bool ok = false;

    HRESULT hr = IWICImagingFactory_CreateStream(g_wic_factory, &stream);
    if (FAILED(hr) || !stream) goto cleanup;

    hr = IWICStream_InitializeFromMemory(stream, (WICInProcPointer)data, (DWORD)size);
    if (FAILED(hr)) goto cleanup;

    hr = IWICImagingFactory_CreateDecoderFromStream(
        g_wic_factory,
        (IStream *)stream,
        NULL,
        WICDecodeMetadataCacheOnDemand,
        &decoder);
    if (FAILED(hr) || !decoder) goto cleanup;

    ok = decode_with_wic_decoder(decoder, out);

cleanup:
    if (decoder) IWICBitmapDecoder_Release(decoder);
    if (stream) IWICStream_Release(stream);
    return ok;
}

bool tex_load_os(const char *os_path, TRImage *out) {
    uint8_t *data = NULL;
    size_t size = 0;
    if (!vfs_read_os_file(os_path, &data, &size)) return false;
    bool ok = tex_load_memory(data, size, out);
    vfs_free(data);
    return ok;
}

bool tex_load_vfs(const char *rel_path, TRImage *out) {
    uint8_t *data = NULL;
    size_t size = 0;
    if (!vfs_read_file(rel_path, &data, &size)) return false;
    bool ok = tex_load_memory(data, size, out);
    vfs_free(data);
    return ok;
}

bool tex_make_solid(uint32_t width, uint32_t height,
                    uint8_t r, uint8_t g, uint8_t b, uint8_t a,
                    TRImage *out) {
    if (!out || width == 0 || height == 0) return false;
    memset(out, 0, sizeof(*out));
    size_t count = (size_t)width * (size_t)height;
    uint8_t *px = (uint8_t *)malloc(count * 4u);
    if (!px) return false;
    for (size_t i = 0; i < count; ++i) {
        px[i * 4 + 0] = r;
        px[i * 4 + 1] = g;
        px[i * 4 + 2] = b;
        px[i * 4 + 3] = a;
    }
    out->width = width;
    out->height = height;
    out->rgba = px;
    out->is_fallback = true;
    return true;
}

bool tex_make_missing_fallback(TRImage *out) {
    if (!out) return false;
    const uint32_t sz = 16;
    if (!tex_make_solid(sz, sz, 255, 0, 255, 255, out)) return false;
    for (uint32_t y = 0; y < sz; ++y) {
        for (uint32_t x = 0; x < sz; ++x) {
            if (((x / 4) + (y / 4)) & 1) {
                uint8_t *p = &out->rgba[(y * sz + x) * 4];
                p[0] = 0; p[1] = 0; p[2] = 0; p[3] = 255;
            }
        }
    }
    out->is_fallback = true;
    return true;
}

void tex_free(TRImage *img) {
    if (!img) return;
    free(img->rgba);
    memset(img, 0, sizeof(*img));
}

void tex_shutdown(void) {
    if (g_wic_factory) {
        IWICImagingFactory_Release(g_wic_factory);
        g_wic_factory = NULL;
    }
    if (g_com_owned) {
        CoUninitialize();
        g_com_owned = false;
    }
}

