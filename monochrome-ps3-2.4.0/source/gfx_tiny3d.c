/*
 * Monochrome PS3 - RSX DMA + Optimized XDR 2D Graphics Engine (PSL1GHT v2)
 * Zero invalid shaders: uses hardware RSX scanout + GCM_TRANSFER_MAIN_TO_LOCAL
 * DMA, pre-dimmed background cache, 16.16 fixed-point sprite/text blitting
 * (zero integer divisions), and FreeType2 UTF-8 glyph atlas.
 */

#include <ppu-lv2.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <malloc.h>
#include <png.h>

#include <rsx/gcm_sys.h>
#include <rsx/rsx.h>
#include <sysutil/video.h>
#include <rsxutil.h>


#include "gfx_engine.h"
#include "platform.h"
#include "monochrome.h"
#include "ui_theme.h"
#include "ui_font_atlas.h"
#include "bg_fracture_hud_png.h"
#include "bg_matte_slabs_png.h"
#include "bg_liquid_chrome_png.h"

/* ── RSX Screen Buffers & XDR Shadow Framebuffer ───────────────── */
static gcmContextData *s_context = NULL;
static void           *s_host_addr = NULL;
static rsxBuffer       s_buffers[RSX_NUM_BUFFERS];
static int             s_cur_buffer = 0;
static bool            s_flip_pending = false;
static u16             s_screen_w = 1920;
static u16             s_screen_h = 1080;

static uint32_t *s_shadow_fb        = NULL;
static uint32_t *s_baked_bg_xdr     = NULL;
static uint32_t *s_baked_bg_dim_xdr = NULL;
static float     s_baked_dim_level  = -1.0f;
static int       s_bg_theme         = BG_THEME_FRACTURE_HUD;
static float     s_bg_brightness    = 1.0f;
static bool      s_bg_dirty         = true;

/* Overscan / virtual 1920x1080 -> native */
static int   s_overscan_x = 0;
static int   s_overscan_y = 0;
static float s_overscan_scale = 1.0f;
static float s_scale_x = 1.0f;
static float s_scale_y = 1.0f;
static float s_offset_x = 0.0f;
static float s_offset_y = 0.0f;

static inline float vx(float x) { return s_offset_x + x * s_scale_x; }
static inline float vy(float y) { return s_offset_y + y * s_scale_y; }
static inline float vw(float w) { return w * s_scale_x; }
static inline float vh(float h) { return h * s_scale_y; }

static bool s_clip_active = false;
static int  s_clip_x0 = 0, s_clip_y0 = 0, s_clip_x1 = 1920, s_clip_y1 = 1080;

typedef struct { bool active; int x0, y0, x1, y1; } GfxClipEntry;
static GfxClipEntry s_clip_stack[8];
static int          s_clip_sp = 0;

void gfx_set_clip_rect(float x, float y, float w, float h)
{
    int cx0 = (int)floorf(vx(x));
    int cy0 = (int)floorf(vy(y));
    int cx1 = (int)ceilf(vx(x + w));
    int cy1 = (int)ceilf(vy(y + h));
    if (cx0 < 0) cx0 = 0;
    if (cy0 < 0) cy0 = 0;
    if (cx1 > (int)s_screen_w) cx1 = (int)s_screen_w;
    if (cy1 > (int)s_screen_h) cy1 = (int)s_screen_h;
    s_clip_x0 = cx0; s_clip_y0 = cy0;
    s_clip_x1 = cx1; s_clip_y1 = cy1;
    s_clip_active = true;
}

void gfx_clear_clip_rect(void)
{
    s_clip_active = false;
}

void gfx_push_clip_rect(float x, float y, float w, float h)
{
    if (s_clip_sp < 8) {
        s_clip_stack[s_clip_sp].active = s_clip_active;
        s_clip_stack[s_clip_sp].x0 = s_clip_x0;
        s_clip_stack[s_clip_sp].y0 = s_clip_y0;
        s_clip_stack[s_clip_sp].x1 = s_clip_x1;
        s_clip_stack[s_clip_sp].y1 = s_clip_y1;
        s_clip_sp++;
    }
    int prev_active = s_clip_active;
    int px0 = s_clip_x0, py0 = s_clip_y0, px1 = s_clip_x1, py1 = s_clip_y1;
    gfx_set_clip_rect(x, y, w, h);
    if (prev_active) {
        if (s_clip_x0 < px0) s_clip_x0 = px0;
        if (s_clip_y0 < py0) s_clip_y0 = py0;
        if (s_clip_x1 > px1) s_clip_x1 = px1;
        if (s_clip_y1 > py1) s_clip_y1 = py1;
    }
}

void gfx_pop_clip_rect(void)
{
    if (s_clip_sp > 0) {
        s_clip_sp--;
        s_clip_active = s_clip_stack[s_clip_sp].active;
        s_clip_x0 = s_clip_stack[s_clip_sp].x0;
        s_clip_y0 = s_clip_stack[s_clip_sp].y0;
        s_clip_x1 = s_clip_stack[s_clip_sp].x1;
        s_clip_y1 = s_clip_stack[s_clip_sp].y1;
    } else {
        s_clip_active = false;
    }
}

/* ── Anti-Aliased A8 Font Atlas State ──────────────────────────── */
static float s_font_scale = 1.0f;
static bool  s_font_ready = false;

static void bake_background(void);

static void init_font_atlas(void)
{
    platform_log("[GFX] Crisp 1-bit pixel font atlas active (%d glyphs, %d bytes, cap_h=%d)",
                 UI_FONT_ATLAS_GLYPHS, UI_FONT_ATLAS_ROW_COUNT * 2, UI_FONT_ATLAS_CAP_H);
    s_font_ready = true;
}

/* ── Initialization & Shutdown ─────────────────────────────────── */
int gfx_init(void)
{
    s_host_addr = memalign(1024 * 1024, HOST_SIZE);
    if (!s_host_addr) {
        platform_log("[GFX] Error: memalign failed for host_addr");
        return -1;
    }

    s_context = initScreen(s_host_addr, HOST_SIZE);
    if (!s_context) {
        platform_log("[GFX] Error: initScreen failed");
        s_host_addr = NULL;
        return -1;
    }

    if (!getResolution(&s_screen_w, &s_screen_h)) {
        s_screen_w = 1920;
        s_screen_h = 1080;
    }

    for (int i = 0; i < RSX_NUM_BUFFERS; i++) {
        if (!makeBuffer(&s_buffers[i], s_screen_w, s_screen_h, i)) {
            platform_log("[GFX] Error: makeBuffer[%d] failed", i);
            for (int j = 0; j < i; j++) freeBuffer(&s_buffers[j]);
            rsxFinish(s_context, 0);
            free(s_host_addr);
            s_host_addr = NULL;
            s_context = NULL;
            return -1;
        }
    }

    size_t fb_bytes = (size_t)s_screen_w * (size_t)s_screen_h * 4u;
    s_shadow_fb = (uint32_t *)memalign(64, fb_bytes);
    if (!s_shadow_fb) {
        gfx_shutdown();
        return -1;
    }
    memset(s_shadow_fb, 0, fb_bytes);

    gfx_set_overscan(s_overscan_x, s_overscan_y, s_overscan_scale);
    if (s_bg_dirty) {
        bake_background();
    }
    init_font_atlas();

    flip(s_context, 1);
    waitFlip();
    s_cur_buffer = 0;

    platform_log("[GFX] Backend RSX DMA inicializado (%dx%d)", s_screen_w, s_screen_h);
    return 0;
}

void gfx_shutdown(void)
{
    platform_log("[GFX] Cerrando backend RSX...");
    if (s_context) {
        if (s_flip_pending) {
            waitFlip();
            s_flip_pending = false;
        }
        waitRSXIdle(s_context);
        rsxFinish(s_context, 0);
    }
    for (int i = 0; i < RSX_NUM_BUFFERS; i++) {
        freeBuffer(&s_buffers[i]);
    }
    free(s_shadow_fb);        s_shadow_fb = NULL;
    free(s_baked_bg_xdr);     s_baked_bg_xdr = NULL;
    free(s_baked_bg_dim_xdr); s_baked_bg_dim_xdr = NULL;
    free(s_host_addr);        s_host_addr = NULL;
    s_context = NULL;
    s_bg_dirty = true;
    s_font_ready = false;
    platform_log("[GFX] Backend RSX cerrado limpiamente");
}

/* ── Frame Begin / End ─────────────────────────────────────────── */
static void update_dimmed_bg_cache(void)
{
    if (!s_baked_bg_xdr || !s_baked_bg_dim_xdr) return;
    if (fabsf(s_bg_brightness - s_baked_dim_level) < 0.004f) return;

    s_baked_dim_level = s_bg_brightness;
    int count = (int)s_screen_w * (int)s_screen_h;
    int s_int = (int)(s_bg_brightness * 256.0f + 0.5f);
    if (s_int < 0) s_int = 0;
    if (s_int > 256) s_int = 256;
    uint32_t scale = (uint32_t)s_int;

    for (int i = 0; i < count; i++) {
        uint32_t px = s_baked_bg_xdr[i];
        uint32_t r = (((px >> 16) & 0xFFu) * scale) >> 8;
        uint32_t g = (((px >> 8)  & 0xFFu) * scale) >> 8;
        uint32_t b = ((px         & 0xFFu) * scale) >> 8;
        s_baked_bg_dim_xdr[i] = 0xFF000000u | (r << 16) | (g << 8) | b;
    }
}

void gfx_begin_frame(uint32_t clear_rgba)
{
    s_clip_active = false;
    s_clip_sp = 0;
    if (!s_shadow_fb) return;

    int count = (int)s_screen_w * (int)s_screen_h;
    int count64 = count / 2;

    if (s_bg_theme == BG_THEME_PURE_BLACK || !s_baked_bg_xdr || s_bg_brightness <= 0.001f) {
        uint32_t color = 0xFF000000u | (clear_rgba & 0x00FFFFFFu);
        uint64_t color64 = ((uint64_t)color << 32) | (uint64_t)color;
        uint64_t *dst64 = (uint64_t *)s_shadow_fb;
        int i = 0;
        for (; i + 3 < count64; i += 4) {
            dst64[i] = color64; dst64[i + 1] = color64;
            dst64[i + 2] = color64; dst64[i + 3] = color64;
        }
        for (; i < count64; i++) dst64[i] = color64;
    } else if (s_bg_brightness >= 0.996f) {
        memcpy(s_shadow_fb, s_baked_bg_xdr, (size_t)count * 4u);
    } else {
        update_dimmed_bg_cache();
        memcpy(s_shadow_fb, s_baked_bg_dim_xdr, (size_t)count * 4u);
    }
}

void gfx_end_frame(void)
{
    if (!s_context) return;
    if (s_flip_pending) {
        waitFlip();
        s_flip_pending = false;
    }
    rsxBuffer *b = &s_buffers[s_cur_buffer];

    if (s_shadow_fb && b->ptr) {
        int count = b->width * b->height;
        int max_count = (int)s_screen_w * (int)s_screen_h;
        if (count > max_count) count = max_count;
        const uint64_t *src64 = (const uint64_t *)s_shadow_fb;
        uint64_t *dst64 = (uint64_t *)b->ptr;
        int count64 = count / 2;
        int i = 0;
        for (; i + 3 < count64; i += 4) {
            dst64[i]     = src64[i];
            dst64[i + 1] = src64[i + 1];
            dst64[i + 2] = src64[i + 2];
            dst64[i + 3] = src64[i + 3];
        }
        for (; i < count64; i++) {
            dst64[i] = src64[i];
        }
        if (count & 1) {
            b->ptr[count - 1] = s_shadow_fb[count - 1];
        }
    }

    if (flip(s_context, b->id)) {
        s_cur_buffer = (s_cur_buffer + 1) % RSX_NUM_BUFFERS;
        s_flip_pending = true;
    }
}

/* ── Fast Pixel Blending & 2D Primitives ───────────────────────── */
static inline void blend_pixel_xrgb(uint32_t *dst, uint32_t rgba)
{
    uint32_t a = (rgba >> 24) & 0xFFu;
    if (a == 0u) return;
    if (a == 255u) {
        *dst = 0xFF000000u | (rgba & 0x00FFFFFFu);
        return;
    }
    uint32_t inv = 255u - a;
    uint32_t d = *dst;
    uint32_t sr = (rgba >> 16) & 0xFFu, sg = (rgba >> 8) & 0xFFu, sb = rgba & 0xFFu;
    uint32_t dr = (d >> 16) & 0xFFu,    dg = (d >> 8) & 0xFFu,    db = d & 0xFFu;
    uint32_t vr = sr * a + dr * inv;
    uint32_t vg = sg * a + dg * inv;
    uint32_t vb = sb * a + db * inv;
    uint32_t r = (vr + 1u + (vr >> 8)) >> 8;
    uint32_t g = (vg + 1u + (vg >> 8)) >> 8;
    uint32_t b = (vb + 1u + (vb >> 8)) >> 8;
    *dst = 0xFF000000u | (r << 16) | (g << 8) | b;
}

static void fill_span_xrgb(uint32_t *row, int count, uint32_t rgba)
{
    uint32_t a = (rgba >> 24) & 0xFFu;
    if (a == 0u || count <= 0) return;
    if (a == 255u) {
        uint32_t opaque = 0xFF000000u | (rgba & 0x00FFFFFFu);
        uint64_t color64 = ((uint64_t)opaque << 32) | (uint64_t)opaque;
        if (((uintptr_t)row & 7u) && count > 0) { *row++ = opaque; count--; }
        int w64 = count / 2;
        uint64_t *row64 = (uint64_t *)row;
        for (int i = 0; i < w64; i++) row64[i] = color64;
        if (count & 1) row[w64 * 2] = opaque;
    } else {
        uint32_t inv = 255u - a;
        uint32_t sr_a = ((rgba >> 16) & 0xFFu) * a;
        uint32_t sg_a = ((rgba >> 8)  & 0xFFu) * a;
        uint32_t sb_a = (rgba         & 0xFFu) * a;
        for (int i = 0; i < count; i++) {
            uint32_t d = row[i];
            uint32_t vr = sr_a + ((d >> 16) & 0xFFu) * inv;
            uint32_t vg = sg_a + ((d >> 8)  & 0xFFu) * inv;
            uint32_t vb = sb_a + (d         & 0xFFu) * inv;
            uint32_t r = (vr + 1u + (vr >> 8)) >> 8;
            uint32_t g = (vg + 1u + (vg >> 8)) >> 8;
            uint32_t b = (vb + 1u + (vb >> 8)) >> 8;
            row[i] = 0xFF000000u | (r << 16) | (g << 8) | b;
        }
    }
}

void gfx_draw_rect(float x, float y, float w, float h, uint32_t rgba)
{
    if (!s_shadow_fb || w <= 0.0f || h <= 0.0f) return;
    if (((rgba >> 24) & 0xFFu) == 0u) return;

    int ix = (int)vx(x), iy = (int)vy(y);
    int iw = (int)vw(w), ih = (int)vh(h);
    if (iw < 1) iw = 1;
    if (ih < 1) ih = 1;
    int bw = (int)s_screen_w, bh = (int)s_screen_h;
    int cx0 = s_clip_active ? s_clip_x0 : 0;
    int cy0 = s_clip_active ? s_clip_y0 : 0;
    int cx1 = s_clip_active ? s_clip_x1 : bw;
    int cy1 = s_clip_active ? s_clip_y1 : bh;

    if (ix < cx0) { iw -= (cx0 - ix); ix = cx0; }
    if (iy < cy0) { ih -= (cy0 - iy); iy = cy0; }
    if (ix + iw > cx1) iw = cx1 - ix;
    if (iy + ih > cy1) ih = cy1 - iy;
    if (iw <= 0 || ih <= 0) return;

    for (int r = iy; r < iy + ih; r++) {
        fill_span_xrgb(&s_shadow_fb[(size_t)r * (size_t)bw + (size_t)ix], iw, rgba);
    }
}

void gfx_draw_rect_outline(float x, float y, float w, float h, uint32_t rgba, float thickness)
{
    if (w <= 0.0f || h <= 0.0f) return;
    float t = (thickness < 1.0f) ? 1.0f : thickness;
    gfx_draw_rect(x, y, w, t, rgba);
    gfx_draw_rect(x, y + h - t, w, t, rgba);
    if (h > t * 2.0f) {
        gfx_draw_rect(x, y + t, t, h - t * 2.0f, rgba);
        gfx_draw_rect(x + w - t, y + t, t, h - t * 2.0f, rgba);
    }
}

/* ── Textures & Fixed-Point Blitter (Zero Integer Divides) ─────── */
typedef struct { const uint8_t *data; size_t pos; size_t len; } PngMemCursor;

static void png_mem_read_cb(png_structp png_ptr, png_bytep out, png_size_t count)
{
    PngMemCursor *c = (PngMemCursor *)png_get_io_ptr(png_ptr);
    if (!c || c->pos > c->len || (size_t)count > c->len - c->pos) {
        png_error(png_ptr, "PNG EOF");
        return;
    }
    memcpy(out, c->data + c->pos, (size_t)count);
    c->pos += (size_t)count;
}

int gfx_decode_png_memory(const uint8_t *buf, size_t len, uint8_t **out_rgba, int *out_w, int *out_h)
{
    if (out_rgba) *out_rgba = NULL;
    if (out_w) *out_w = 0;
    if (out_h) *out_h = 0;
    if (!buf || len < 8u || !out_rgba || !out_w || !out_h) return -1;

    png_byte sig[8];
    memcpy(sig, buf, 8u);
    if (png_sig_cmp(sig, 0, 8) != 0) return -1;

    png_structp png_ptr = png_create_read_struct(PNG_LIBPNG_VER_STRING, NULL, NULL, NULL);
    if (!png_ptr) return -1;
    png_infop info_ptr = png_create_info_struct(png_ptr);
    if (!info_ptr) { png_destroy_read_struct(&png_ptr, NULL, NULL); return -1; }

    uint8_t * volatile rgba_buf = NULL;
    png_bytep * volatile row_ptrs = NULL;
    PngMemCursor cursor = { buf, 8u, len };

    if (setjmp(png_jmpbuf(png_ptr))) {
        free(row_ptrs);
        free(rgba_buf);
        png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
        return -1;
    }

    png_set_read_fn(png_ptr, &cursor, png_mem_read_cb);
    png_set_sig_bytes(png_ptr, 8);
    png_read_info(png_ptr, info_ptr);

    png_uint_32 w = 0, h = 0;
    int bit_depth = 0, color_type = 0;
    png_get_IHDR(png_ptr, info_ptr, &w, &h, &bit_depth, &color_type, NULL, NULL, NULL);
    if (w == 0 || h == 0 || w > 4096 || h > 4096) png_error(png_ptr, "PNG dim");

    if (bit_depth == 16) png_set_strip_16(png_ptr);
    if (color_type == PNG_COLOR_TYPE_PALETTE) png_set_palette_to_rgb(png_ptr);
    if (color_type == PNG_COLOR_TYPE_GRAY && bit_depth < 8) png_set_expand_gray_1_2_4_to_8(png_ptr);
    if (png_get_valid(png_ptr, info_ptr, PNG_INFO_tRNS)) png_set_tRNS_to_alpha(png_ptr);
    if (color_type == PNG_COLOR_TYPE_GRAY || color_type == PNG_COLOR_TYPE_GRAY_ALPHA) png_set_gray_to_rgb(png_ptr);
    if (!(color_type & PNG_COLOR_MASK_ALPHA) && !png_get_valid(png_ptr, info_ptr, PNG_INFO_tRNS)) {
        png_set_filler(png_ptr, 0xFF, PNG_FILLER_AFTER);
    }

    png_set_interlace_handling(png_ptr);
    png_read_update_info(png_ptr, info_ptr);
    png_size_t rowbytes = png_get_rowbytes(png_ptr, info_ptr);
    if (rowbytes != (png_size_t)w * 4u) png_error(png_ptr, "PNG rowbytes");

    uint8_t *rgba = (uint8_t *)memalign(16, (size_t)w * (size_t)h * 4u);
    if (!rgba) png_error(png_ptr, "PNG OOM");
    rgba_buf = rgba;

    png_bytep *rows = (png_bytep *)malloc((size_t)h * sizeof(png_bytep));
    if (!rows) png_error(png_ptr, "PNG OOM rows");
    row_ptrs = rows;

    for (png_uint_32 y = 0; y < h; y++) rows[y] = rgba + (size_t)y * (size_t)rowbytes;
    png_read_image(png_ptr, rows);
    png_read_end(png_ptr, NULL);

    free(rows);
    png_destroy_read_struct(&png_ptr, &info_ptr, NULL);
    *out_rgba = rgba;
    *out_w = (int)w;
    *out_h = (int)h;
    return 0;
}

int gfx_load_texture_png(const char *path, GfxTexture *out)
{
    if (!path || !out) return -1;
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return -1; }
    long fsize = ftell(f);
    if (fsize < 8 || fsize > 32 * 1024 * 1024 || fseek(f, 0, SEEK_SET) != 0) { fclose(f); return -1; }
    uint8_t *file_buf = (uint8_t *)malloc((size_t)fsize);
    if (!file_buf) { fclose(f); return -1; }
    size_t nread = fread(file_buf, 1u, (size_t)fsize, f);
    fclose(f);
    if (nread != (size_t)fsize) { free(file_buf); return -1; }
    uint8_t *rgba = NULL;
    int w = 0, h = 0;
    int rc = gfx_decode_png_memory(file_buf, (size_t)fsize, &rgba, &w, &h);
    free(file_buf);
    if (rc != 0 || !rgba) return -1;
    rc = gfx_upload_rgba_texture(rgba, w, h, out);
    free(rgba);
    return rc;
}

int gfx_upload_rgba_texture(const uint8_t *rgba, int w, int h, GfxTexture *out)
{
    if (!rgba || !out || w <= 0 || h <= 0) return -1;
    size_t rgba_size = (size_t)w * (size_t)h * 4u;
    uint8_t *data = (uint8_t *)memalign(16, rgba_size);
    if (!data) return -1;
    memcpy(data, rgba, rgba_size);

    gfx_free_texture(out);
    out->data = data;
    out->offset = 0;
    out->width = w;
    out->height = h;
    out->pitch = (uint32_t)w * 4u;
    out->uploaded = true;
    return 0;
}

void gfx_free_texture(GfxTexture *tex)
{
    if (!tex) return;
    if (tex->data) {
        free(tex->data);
        tex->data = NULL;
    }
    tex->offset = 0;
    tex->width = 0;
    tex->height = 0;
    tex->pitch = 0;
    tex->uploaded = false;
}

static void blit_rgba_fast(uint32_t *dst_buf, int dst_w, int dst_h,
                           int dx, int dy, int dw, int dh,
                           const uint8_t *src, int sw, int sh, int src_stride_px,
                           uint32_t tint_rgba)
{
    if (!dst_buf || !src || dst_w <= 0 || dst_h <= 0 ||
        dw <= 0 || dh <= 0 || sw <= 0 || sh <= 0 || src_stride_px <= 0) return;

    uint32_t t_a = (tint_rgba >> 24) & 0xFFu;
    if (t_a == 0u) return;

    int cx0 = (s_clip_active && dst_buf == s_shadow_fb) ? s_clip_x0 : 0;
    int cy0 = (s_clip_active && dst_buf == s_shadow_fb) ? s_clip_y0 : 0;
    int cx1 = (s_clip_active && dst_buf == s_shadow_fb) ? s_clip_x1 : dst_w;
    int cy1 = (s_clip_active && dst_buf == s_shadow_fb) ? s_clip_y1 : dst_h;

    int x0 = (dx > cx0) ? dx : cx0;
    int y0 = (dy > cy0) ? dy : cy0;
    int x1 = (dx + dw < cx1) ? (dx + dw) : cx1;
    int y1 = (dy + dh < cy1) ? (dy + dh) : cy1;
    if (x0 >= x1 || y0 >= y1) return;

    uint32_t step_x = ((uint32_t)sw << 16) / (uint32_t)dw;
    uint32_t step_y = ((uint32_t)sh << 16) / (uint32_t)dh;
    uint32_t start_sx_fp = (uint32_t)(x0 - dx) * step_x;
    uint32_t sy_fp = (uint32_t)(y0 - dy) * step_y;

    bool no_tint = (tint_rgba == 0xFFFFFFFFu);
    uint32_t t_r = (tint_rgba >> 16) & 0xFFu;
    uint32_t t_g = (tint_rgba >> 8)  & 0xFFu;
    uint32_t t_b =  tint_rgba        & 0xFFu;

    for (int y = y0; y < y1; y++) {
        int sy = (int)(sy_fp >> 16);
        if (sy >= sh) sy = sh - 1;
        const uint8_t *src_scanline = &src[(size_t)sy * (size_t)src_stride_px * 4u];
        uint32_t *dst_row = &dst_buf[(size_t)y * (size_t)dst_w];
        uint32_t sx_fp = start_sx_fp;

        if (no_tint) {
            for (int x = x0; x < x1; x++) {
                int sx = (int)(sx_fp >> 16);
                if (sx >= sw) sx = sw - 1;
                const uint8_t *p = &src_scanline[(size_t)sx * 4u];
                uint32_t a = p[3];
                if (a == 255u) {
                    dst_row[x] = 0xFF000000u | ((uint32_t)p[0] << 16) | ((uint32_t)p[1] << 8) | (uint32_t)p[2];
                } else if (a > 0u) {
                    blend_pixel_xrgb(&dst_row[x], (a << 24) | ((uint32_t)p[0] << 16) | ((uint32_t)p[1] << 8) | (uint32_t)p[2]);
                }
                sx_fp += step_x;
            }
        } else {
            for (int x = x0; x < x1; x++) {
                int sx = (int)(sx_fp >> 16);
                if (sx >= sw) sx = sw - 1;
                const uint8_t *p = &src_scanline[(size_t)sx * 4u];
                uint32_t va = (uint32_t)p[3] * t_a;
                uint32_t eff_a = (va + 1u + (va >> 8)) >> 8;
                if (eff_a > 0u) {
                    uint32_t vr = (uint32_t)p[0] * t_r, vg = (uint32_t)p[1] * t_g, vb = (uint32_t)p[2] * t_b;
                    uint32_t r = (vr + 1u + (vr >> 8)) >> 8;
                    uint32_t g = (vg + 1u + (vg >> 8)) >> 8;
                    uint32_t b = (vb + 1u + (vb >> 8)) >> 8;
                    blend_pixel_xrgb(&dst_row[x], (eff_a << 24) | (r << 16) | (g << 8) | b);
                }
                sx_fp += step_x;
            }
        }
        sy_fp += step_y;
    }
}

void gfx_draw_sprite(const GfxTexture *tex, float x, float y, float w, float h,
                     float u0, float v0, float u1, float v1, uint32_t tint_rgba)
{
    if (!s_shadow_fb || !tex || !tex->data || !tex->uploaded) return;
    if (tex->width <= 0 || tex->height <= 0) return;

    int dx = (int)vx(x), dy = (int)vy(y);
    int dw = (int)vw(w), dh = (int)vh(h);
    int src_x0 = (int)(u0 * (float)tex->width);
    int src_y0 = (int)(v0 * (float)tex->height);
    int src_x1 = (int)(u1 * (float)tex->width);
    int src_y1 = (int)(v1 * (float)tex->height);
    if (src_x0 < 0) src_x0 = 0;
    if (src_y0 < 0) src_y0 = 0;
    if (src_x1 > tex->width) src_x1 = tex->width;
    if (src_y1 > tex->height) src_y1 = tex->height;
    int sw = src_x1 - src_x0, sh = src_y1 - src_y0;
    if (sw <= 0) { src_x0 = 0; sw = tex->width; }
    if (sh <= 0) { src_y0 = 0; sh = tex->height; }

    const uint8_t *src = (const uint8_t *)tex->data +
                         (size_t)src_y0 * tex->pitch + (size_t)src_x0 * 4u;
    blit_rgba_fast(s_shadow_fb, (int)s_screen_w, (int)s_screen_h,
                   dx, dy, dw, dh, src, sw, sh, tex->width, tint_rgba);
}

void gfx_draw_9slice(const GfxTexture *tex, float x, float y, float w, float h,
                     float border_px, uint32_t tint_rgba)
{
    if (!s_shadow_fb || !tex || !tex->data || !tex->uploaded) return;
    int dx = (int)vx(x), dy = (int)vy(y);
    int dw = (int)vw(w), dh = (int)vh(h);
    int tw = tex->width, th = tex->height;
    if (dw <= 0 || dh <= 0 || tw <= 0 || th <= 0) return;

    int b = (int)(border_px * s_scale_x);
    if (b < 1) b = 1;
    int sb = (int)((float)b / (float)dw * (float)tw);
    if (sb < 1) sb = 1;
    if (sb * 2 >= tw) sb = tw / 2;
    if (sb * 2 >= th) sb = th / 2;
    if (sb < 1) sb = 1;

    int cx0 = dx, cx1 = dx + b, cx2 = dx + dw - b, cx3 = dx + dw;
    int cy0 = dy, cy1 = dy + b, cy2 = dy + dh - b, cy3 = dy + dh;
    const uint8_t *src = (const uint8_t *)tex->data;

    struct { int sx0, sy0, sx1, sy1, dx0, dy0, dx1, dy1; } regions[9] = {
        { 0, 0, sb, sb, cx0, cy0, cx1, cy1 },
        { sb, 0, tw - sb, sb, cx1, cy0, cx2, cy1 },
        { tw - sb, 0, tw, sb, cx2, cy0, cx3, cy1 },
        { 0, sb, sb, th - sb, cx0, cy1, cx1, cy2 },
        { sb, sb, tw - sb, th - sb, cx1, cy1, cx2, cy2 },
        { tw - sb, sb, tw, th - sb, cx2, cy1, cx3, cy2 },
        { 0, th - sb, sb, th, cx0, cy2, cx1, cy3 },
        { sb, th - sb, tw - sb, th, cx1, cy2, cx2, cy3 },
        { tw - sb, th - sb, tw, th, cx2, cy2, cx3, cy3 },
    };

    for (int i = 0; i < 9; i++) {
        int rw = regions[i].dx1 - regions[i].dx0;
        int rh = regions[i].dy1 - regions[i].dy0;
        int rsw = regions[i].sx1 - regions[i].sx0;
        int rsh = regions[i].sy1 - regions[i].sy0;
        if (rw <= 0 || rh <= 0 || rsw <= 0 || rsh <= 0) continue;
        const uint8_t *rsrc = src + (size_t)regions[i].sy0 * (size_t)tw * 4u + (size_t)regions[i].sx0 * 4u;
        blit_rgba_fast(s_shadow_fb, (int)s_screen_w, (int)s_screen_h,
                       regions[i].dx0, regions[i].dy0, rw, rh, rsrc, rsw, rsh, tw, tint_rgba);
    }
}

/* ── UTF-8 Text Rendering (Anti-Aliased A8 Atlas, Fixed-Point Bilinear) ── */
static uint32_t next_utf8_cp(const char **p)
{
    const unsigned char *s = (const unsigned char *)*p;
    if (*s < 0x80u) { (*p)++; return *s; }
    if ((s[0] & 0xE0u) == 0xC0u && (s[1] & 0xC0u) == 0x80u) {
        (*p) += 2;
        return ((uint32_t)(s[0] & 0x1Fu) << 6) | (uint32_t)(s[1] & 0x3Fu);
    }
    if ((s[0] & 0xF0u) == 0xE0u && (s[1] & 0xC0u) == 0x80u && (s[2] & 0xC0u) == 0x80u) {
        (*p) += 3;
        return ((uint32_t)(s[0] & 0x0Fu) << 12) | ((uint32_t)(s[1] & 0x3Fu) << 6) | (uint32_t)(s[2] & 0x3Fu);
    }
    if ((s[0] & 0xF8u) == 0xF0u && (s[1] & 0xC0u) == 0x80u && (s[2] & 0xC0u) == 0x80u && (s[3] & 0xC0u) == 0x80u) {
        (*p) += 4;
        return '?';
    }
    (*p)++;
    return '?';
}

void gfx_set_font_scale(float scale)
{
    if (scale < 0.50f) scale = 0.50f;
    if (scale > 2.00f) scale = 2.00f;
    s_font_scale = scale;
}

float gfx_get_font_scale(void) { return s_font_scale; }

static float clamp_scaled_font_px(float size_px)
{
    float scaled = size_px * s_font_scale;
    float min_virt = (s_scale_y > 0.1f) ? (12.0f / s_scale_y) : 12.0f;
    if (scaled < min_virt) scaled = min_virt;
    if (scaled > 96.0f) scaled = 96.0f;
    return scaled;
}

static int calc_font_px_scale(float size_px)
{
    float scaled = clamp_scaled_font_px(size_px);
    int px_scale = (int)floorf((scaled * s_scale_y) / (float)UI_FONT_ATLAS_CAP_H + 0.5f);
    if (px_scale < 1) px_scale = 1;
    return px_scale;
}

float gfx_get_text_height(float size_px)
{
    int px_scale = calc_font_px_scale(size_px);
    float inv_sy = (s_scale_y > 0.01f) ? (1.0f / s_scale_y) : 1.0f;
    return (float)(UI_FONT_ATLAS_CAP_H * px_scale) * inv_sy;
}

static void blit_glyph_1bit_span(int gx, int gy, int px_scale,
                                 const UiFontGlyph *g, uint32_t rgba)
{
    if (!s_shadow_fb || !g || g->w == 0 || g->h == 0) return;

    int cx0 = s_clip_active ? s_clip_x0 : 0;
    int cy0 = s_clip_active ? s_clip_y0 : 0;
    int cx1 = s_clip_active ? s_clip_x1 : (int)s_screen_w;
    int cy1 = s_clip_active ? s_clip_y1 : (int)s_screen_h;

    const uint16_t *rows = &k_ui_font_rows[g->offset];
    int gw = (int)g->w;
    int gh = (int)g->h;

    for (int r = 0; r < gh; r++) {
        uint16_t row = rows[r];
        if (!row) continue;
        int span_y = gy + r * px_scale;
        int y_end = span_y + px_scale;
        if (y_end <= cy0 || span_y >= cy1) continue;
        if (span_y < cy0) span_y = cy0;
        if (y_end > cy1) y_end = cy1;

        int c = 0;
        while (c < gw) {
            if (!(row & (1u << c))) {
                c++;
                continue;
            }
            int c0 = c;
            while (c < gw && (row & (1u << c))) c++;
            int span_x = gx + c0 * px_scale;
            int span_w = (c - c0) * px_scale;
            if (span_x < cx0) { span_w -= (cx0 - span_x); span_x = cx0; }
            if (span_x + span_w > cx1) span_w = cx1 - span_x;
            if (span_w <= 0) continue;
            for (int py = span_y; py < y_end; py++) {
                fill_span_xrgb(&s_shadow_fb[(size_t)py * (size_t)s_screen_w + (size_t)span_x], span_w, rgba);
            }
        }
    }
}

static float measure_text_virt_f(const char *utf8, float size_px)
{
    if (!utf8 || !*utf8) return 0.0f;
    int px_scale = calc_font_px_scale(size_px);
    float inv_sx = (s_scale_x > 0.01f) ? (1.0f / s_scale_x) : 1.0f;
    int total_px = 0;
    const char *p = utf8;
    while (*p) {
        uint32_t cp = next_utf8_cp(&p);
        int idx = ui_font_glyph_index(cp);
        total_px += (int)k_ui_font_glyphs[idx].adv_x * px_scale;
    }
    return (float)total_px * inv_sx;
}

static void draw_glyph_run(float x, float y, const char *utf8, float size_px,
                           uint32_t rgba, float max_virt_x, bool draw_ellipsis,
                           bool shadow)
{
    int px_scale = calc_font_px_scale(size_px);
    float inv_sx = (s_scale_x > 0.01f) ? (1.0f / s_scale_x) : 1.0f;

    float cur_x = x;
    int base_py = (int)floorf(vy(y) + 0.5f);

    uint32_t sa = (rgba >> 24) & 0xFFu;
    uint32_t sr = (rgba >> 16) & 0xFFu;
    uint32_t sg = (rgba >> 8)  & 0xFFu;
    uint32_t sb =  rgba        & 0xFFu;
    bool use_shadow = shadow && ((sr + sg + sb) > 240u) && (sa > 64u);
    uint32_t sh_rgba = (((sa * 145u) >> 8) << 24);
    int sh_off = (px_scale >= 2) ? 2 : 1;

    const char *p = utf8;
    while (*p) {
        uint32_t cp = next_utf8_cp(&p);
        int idx = ui_font_glyph_index(cp);
        const UiFontGlyph *g = &k_ui_font_glyphs[idx];
        float adv_virt = (float)((int)g->adv_x * px_scale) * inv_sx;

        if (cur_x + adv_virt > max_virt_x) {
            if (draw_ellipsis) {
                const char *ell = "...";
                while (*ell) {
                    int eidx = ui_font_glyph_index((uint32_t)(unsigned char)*ell++);
                    const UiFontGlyph *eg = &k_ui_font_glyphs[eidx];
                    float eadv = (float)((int)eg->adv_x * px_scale) * inv_sx;
                    if (eg->w > 0 && eg->h > 0) {
                        int gx = (int)floorf(vx(cur_x) + 0.5f) + (int)eg->bear_x * px_scale;
                        int gy = base_py + (int)eg->bear_y * px_scale;
                        if (use_shadow) blit_glyph_1bit_span(gx + sh_off, gy + sh_off, px_scale, eg, sh_rgba);
                        blit_glyph_1bit_span(gx, gy, px_scale, eg, rgba);
                    }
                    cur_x += eadv;
                }
            }
            break;
        }

        if (g->w > 0 && g->h > 0) {
            int gx = (int)floorf(vx(cur_x) + 0.5f) + (int)g->bear_x * px_scale;
            int gy = base_py + (int)g->bear_y * px_scale;
            if (use_shadow) blit_glyph_1bit_span(gx + sh_off, gy + sh_off, px_scale, g, sh_rgba);
            blit_glyph_1bit_span(gx, gy, px_scale, g, rgba);
        }
        cur_x += adv_virt;
    }
}

static int draw_text_internal(float x, float y, float max_w, const char *utf8, float size_px, uint32_t rgba)
{
    if (!s_shadow_fb || !s_font_ready || !utf8 || !*utf8) return 0;
    if (((rgba >> 24) & 0xFFu) == 0u) return 0;

    if (max_w <= 0.0f) {
        draw_glyph_run(x, y, utf8, size_px, rgba, 1e9f, false, true);
        return (int)ceilf(measure_text_virt_f(utf8, size_px));
    }

    float full_w = measure_text_virt_f(utf8, size_px);
    if (full_w <= max_w + 0.5f) {
        draw_glyph_run(x, y, utf8, size_px, rgba, 1e9f, false, true);
        return (int)ceilf(full_w);
    }

    float ell_w = measure_text_virt_f("...", size_px);
    if (max_w <= ell_w) {
        draw_glyph_run(x, y, utf8, size_px, rgba, x + max_w, false, true);
        return (int)ceilf(max_w);
    }

    draw_glyph_run(x, y, utf8, size_px, rgba, x + max_w - ell_w, true, true);
    return (int)ceilf(max_w);
}

int gfx_measure_text(const char *utf8, float size_px)
{
    if (!utf8 || !*utf8) return 0;
    return (int)ceilf(measure_text_virt_f(utf8, size_px));
}

int gfx_draw_text(float x, float y, const char *utf8, float size_px, uint32_t rgba)
{
    return draw_text_internal(x, y, 0.0f, utf8, size_px, rgba);
}

int gfx_draw_text_clipped(float x, float y, float max_w, const char *utf8, float size_px, uint32_t rgba)
{
    if (max_w <= 0.0f) return 0;
    return draw_text_internal(x, y, max_w, utf8, size_px, rgba);
}

/* ── Software Lines & Circles ──────────────────────────────────── */
static void draw_line_sw(uint32_t *dst_buf, int dst_w, int dst_h, int x0, int y0, int x1, int y1, uint32_t color)
{
    if (!dst_buf || dst_w <= 0 || dst_h <= 0) return;
    if (((color >> 24) & 0xFFu) == 0u) return;
    int dx = abs(x1 - x0), dy = abs(y1 - y0);
    int sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1;
    int err = dx - dy;

    while (true) {
        if (x0 >= 0 && x0 < dst_w && y0 >= 0 && y0 < dst_h) {
            blend_pixel_xrgb(&dst_buf[(size_t)y0 * (size_t)dst_w + (size_t)x0], color);
        }
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 > -dy) { err -= dy; x0 += sx; }
        if (e2 < dx) { err += dx; y0 += sy; }
    }
}

void gfx_draw_line(float x0, float y0, float x1, float y1, uint32_t rgba)
{
    if (!s_shadow_fb) return;
    draw_line_sw(s_shadow_fb, (int)s_screen_w, (int)s_screen_h,
                 (int)vx(x0), (int)vy(y0), (int)vx(x1), (int)vy(y1), rgba);
}

void gfx_draw_circle(float cx, float cy, float r, uint32_t rgba)
{
    if (!s_shadow_fb || r <= 0.5f) return;
    const int segs = 48;
    const float step = 6.2831853f / (float)segs;
    float prev_x = cx + r, prev_y = cy;
    for (int i = 1; i <= segs; i++) {
        float a = (float)i * step;
        float nx = cx + cosf(a) * r, ny = cy + sinf(a) * r;
        draw_line_sw(s_shadow_fb, (int)s_screen_w, (int)s_screen_h,
                     (int)vx(prev_x), (int)vy(prev_y), (int)vx(nx), (int)vy(ny), rgba);
        prev_x = nx; prev_y = ny;
    }
}

void gfx_draw_wireframe_mesh(float cx, float cy, float scale, const float *vis_bands, int num_bands, float phase, uint32_t rgba)
{
    (void)cx; (void)cy; (void)scale; (void)vis_bands; (void)num_bands; (void)phase; (void)rgba;
}

/* ── Background Pre-Baking ─────────────────────────────────────── */
static void bake_background(void)
{
    if (!s_shadow_fb) { s_bg_dirty = true; return; }
    if (s_bg_theme == BG_THEME_PURE_BLACK) {
        free(s_baked_bg_xdr);     s_baked_bg_xdr = NULL;
        free(s_baked_bg_dim_xdr); s_baked_bg_dim_xdr = NULL;
        s_baked_dim_level = -1.0f;
        s_bg_dirty = false;
        return;
    }

    const uint8_t *png_data = bg_fracture_hud_png;
    size_t png_size = (size_t)bg_fracture_hud_png_size;
    if (s_bg_theme == BG_THEME_MATTE_SLABS) {
        png_data = bg_matte_slabs_png; png_size = (size_t)bg_matte_slabs_png_size;
    } else if (s_bg_theme == BG_THEME_LIQUID_CHROME) {
        png_data = bg_liquid_chrome_png; png_size = (size_t)bg_liquid_chrome_png_size;
    }

    uint8_t *decoded = NULL;
    int sw = 0, sh = 0;
    if (gfx_decode_png_memory(png_data, png_size, &decoded, &sw, &sh) != 0 || !decoded) {
        free(decoded);
        return;
    }

    size_t fb_bytes = (size_t)s_screen_w * (size_t)s_screen_h * 4u;
    if (!s_baked_bg_xdr) s_baked_bg_xdr = (uint32_t *)memalign(64, fb_bytes);
    if (!s_baked_bg_dim_xdr) s_baked_bg_dim_xdr = (uint32_t *)memalign(64, fb_bytes);
    if (!s_baked_bg_xdr || !s_baked_bg_dim_xdr) { free(decoded); return; }

    int dw = (int)s_screen_w, dh = (int)s_screen_h;
    for (int i = 0; i < dw * dh; i++) s_baked_bg_xdr[i] = 0xFF000000u;

    int dx = (int)vx(0.0f), dy = (int)vy(0.0f);
    int dw_s = (int)vw((float)VIRT_W), dh_s = (int)vh((float)VIRT_H);
    blit_rgba_fast(s_baked_bg_xdr, dw, dh, dx, dy, dw_s, dh_s, decoded, sw, sh, sw, 0xFFFFFFFFu);

    free(decoded);
    s_baked_dim_level = -1.0f;
    s_bg_dirty = false;
}

int gfx_set_background_theme(int theme_id)
{
    if (theme_id < 0 || theme_id >= BG_THEME_COUNT) theme_id = BG_THEME_FRACTURE_HUD;
    if (theme_id != s_bg_theme || s_bg_dirty) {
        s_bg_theme = theme_id;
        s_bg_dirty = true;
        bake_background();
    }
    return s_bg_theme;
}

void gfx_set_background_dim(float brightness)
{
    if (!(brightness > 0.0f)) brightness = 0.0f;
    else if (brightness > 1.0f) brightness = 1.0f;
    s_bg_brightness = brightness;
}

int gfx_get_width(void)  { return s_screen_w; }
int gfx_get_height(void) { return s_screen_h; }

void gfx_set_overscan(int offset_x, int offset_y, float scale)
{
    if (scale < 0.70f) scale = 0.70f;
    if (scale > 1.00f) scale = 1.00f;
    bool changed = (offset_x != s_overscan_x || offset_y != s_overscan_y || fabsf(scale - s_overscan_scale) > 0.0001f);
    s_overscan_x = offset_x;
    s_overscan_y = offset_y;
    s_overscan_scale = scale;
    float base_scale = fminf((float)s_screen_w / 1920.0f, (float)s_screen_h / 1080.0f);
    float uni_scale = scale * base_scale;
    s_scale_x = uni_scale;
    s_scale_y = uni_scale;
    s_offset_x = (float)offset_x + ((float)s_screen_w - 1920.0f * uni_scale) * 0.5f;
    s_offset_y = (float)offset_y + ((float)s_screen_h - 1080.0f * uni_scale) * 0.5f;
    if ((changed || s_bg_dirty) && s_shadow_fb != NULL) {
        bake_background();
    }
}
