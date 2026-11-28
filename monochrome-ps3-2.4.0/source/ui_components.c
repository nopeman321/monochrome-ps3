#include "ui_components.h"
#include "app_state.h"
#include "ui_i18n.h"
#include <ppu-types.h>
#include "ui_glyphs_ds3_sheet_png.h"
#include "ui_frame_hud_cross_png.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

static GfxTexture s_tex_ds3_sheet;
static bool       s_ds3_sheet_attempted = false;
static GfxTexture s_tex_cover_frame;
static bool       s_cover_frame_attempted = false;

static void ensure_ds3_sheet(void)
{
    if (s_ds3_sheet_attempted) return;
    s_ds3_sheet_attempted = true;
    if (ui_glyphs_ds3_sheet_png_size > 0) {
        uint8_t *rgba = NULL;
        int w = 0, h = 0;
        if (gfx_decode_png_memory(ui_glyphs_ds3_sheet_png, (size_t)ui_glyphs_ds3_sheet_png_size, &rgba, &w, &h) == 0 && rgba) {
            gfx_upload_rgba_texture(rgba, w, h, &s_tex_ds3_sheet);
            free(rgba);
        }
    }
}

static void ensure_cover_frame(void)
{
    if (s_cover_frame_attempted) return;
    s_cover_frame_attempted = true;
    if (ui_frame_hud_cross_png_size > 0) {
        uint8_t *rgba = NULL;
        int w = 0, h = 0;
        if (gfx_decode_png_memory(ui_frame_hud_cross_png, (size_t)ui_frame_hud_cross_png_size, &rgba, &w, &h) == 0 && rgba) {
            gfx_upload_rgba_texture(rgba, w, h, &s_tex_cover_frame);
            free(rgba);
        }
    }
}

void ui_draw_cover_frame(float cover_x, float cover_y, float cover_size, uint32_t tint)
{
    /* ui_frame_hud_cross.png inner transparent aperture is 182/256 (0.711) */
    float frame_size = cover_size / 0.711f;
    float pad = (frame_size - cover_size) * 0.5f;
    float fx = cover_x - pad;
    float fy = cover_y - pad;
    gfx_draw_rect_outline(cover_x, cover_y, cover_size, cover_size, TH_BORDER, 1.0f);
    ensure_cover_frame();
    if (s_tex_cover_frame.uploaded) {
        gfx_draw_sprite(&s_tex_cover_frame, fx, fy, frame_size, frame_size,
                        0.0f, 0.0f, 1.0f, 1.0f, tint);
    } else {
        gfx_draw_rect_outline(fx, fy, frame_size, frame_size, TH_BORDER_LT, 2.0f);
    }
}

void ui_draw_ds3_glyph(Ds3GlyphId glyph, float x, float y, float w, float h, uint32_t tint)
{
    if (glyph < 0 || glyph >= DS3_GLYPH_COUNT) return;
    ensure_ds3_sheet();
    if (!s_tex_ds3_sheet.uploaded) return;
    int col = (int)glyph % 5;
    int row = (int)glyph / 5;
    float u0 = (float)col * 0.20f;
    float v0 = (float)row * 0.25f;
    /* Preserve native 102.4x96 (16:15) cell aspect ratio inside [w, h] */
    float draw_w = w;
    float draw_h = w * 0.9375f;
    if (draw_h > h) {
        draw_h = h;
        draw_w = h * (16.0f / 15.0f);
    }
    float draw_x = x + (w - draw_w) * 0.5f;
    float draw_y = y + (h - draw_h) * 0.5f;
    gfx_draw_sprite(&s_tex_ds3_sheet, draw_x, draw_y, draw_w, draw_h, u0, v0, u0 + 0.20f, v0 + 0.25f, tint);
}

float ui_draw_glyph_hint(Ds3GlyphId glyph, float x, float y, float glyph_sz,
                         const char *label, float font_sz, uint32_t glyph_tint, uint32_t text_tint)
{
    float cur_x = x;
    ui_draw_ds3_glyph(glyph, cur_x, y, glyph_sz, glyph_sz, glyph_tint);
    cur_x += glyph_sz + 6.0f;
    if (label && label[0]) {
        float text_h = font_sz * gfx_get_font_scale();
        if (text_h < 10.0f) text_h = 10.0f;
        float ty = y + (glyph_sz - text_h) * 0.5f;
        int tw = gfx_draw_text(cur_x, ty, label, font_sz, text_tint);
        cur_x += (float)tw;
    }
    return cur_x - x;
}

/* ── 16-Color Selectable Highlight Palette (index 0 = Pure White) ── */
typedef struct {
    uint32_t    color;
    uint32_t    color_lt;
} AccentPaletteEntry;

static const AccentPaletteEntry k_accent_palette[ACCENT_PALETTE_COUNT] = {
    { 0xFFFFFFFFu, 0xFFD0D0D0u },
    { 0xFFCBD5E1u, 0xFFE2E8F0u },
    { 0xFFF87171u, 0xFFFCA5A5u },
    { 0xFFFB7185u, 0xFFFDA4AFu },
    { 0xFFFB923Cu, 0xFFFDBA74u },
    { 0xFFFBBF24u, 0xFFFDE68Au },
    { 0xFFD9F99Du, 0xFFECFCCBu },
    { 0xFF4ADE80u, 0xFF86EFACu },
    { 0xFF34D399u, 0xFF6EE7B7u },
    { 0xFF2DD4BFu, 0xFF5EEAD4u },
    { 0xFF00E5FFu, 0xFF80F2FFu },
    { 0xFF60A5FAu, 0xFF93C5FDu },
    { 0xFF818CF8u, 0xFFA5B4FCu },
    { 0xFF6B21A8u, 0xFFA855F7u },
    { 0xFFC084FCu, 0xFFD8B4FEu },
    { 0xFFF472B6u, 0xFFF9A8D4u }
};

static const float k_font_scales[FONT_SIZE_PRESET_COUNT] = {
    0.85f, 1.00f, 1.15f, 1.30f
};

static int clamp_accent_idx(int idx)
{
    return (idx < 0 || idx >= ACCENT_PALETTE_COUNT) ? 0 : idx;
}

uint32_t ui_theme_accent(void)
{
    return k_accent_palette[clamp_accent_idx(g_app_state.accent_color_idx)].color;
}

uint32_t ui_theme_accent_lt(void)
{
    return k_accent_palette[clamp_accent_idx(g_app_state.accent_color_idx)].color_lt;
}

const char *ui_theme_accent_name(int idx)
{
    int c = clamp_accent_idx(idx);
    return ui_tr((UiStringId)(STR_ACCENT_0 + c));
}

uint32_t ui_theme_accent_color(int idx)
{
    return k_accent_palette[clamp_accent_idx(idx)].color;
}

float ui_theme_font_scale(int idx)
{
    if (idx < 0 || idx >= FONT_SIZE_PRESET_COUNT) idx = 1;
    return k_font_scales[idx];
}

const char *ui_theme_font_label(int idx)
{
    if (idx < 0 || idx >= FONT_SIZE_PRESET_COUNT) idx = 1;
    return ui_tr((UiStringId)(STR_FONT_SMALL + idx));
}

static void draw_cover_placeholder(float x, float y, float size, const AppTrack *track) {
    /* Recuadro monocromatico de alta precision con grid Y2K */
    gfx_draw_rect(x, y, size, size, TH_SURFACE_2);
    gfx_draw_rect_outline(x, y, size, size, TH_BORDER, 1.0f);
    /* Reticula interior sutil */
    gfx_draw_rect_outline(x + 4.0f, y + 4.0f, size - 8.0f, size - 8.0f, TH_BORDER, 1.0f);

    char initials[8] = {0};
    if (track && track->title[0]) {
        initials[0] = (char)toupper((unsigned char)track->title[0]);
        if (track->title[1]) initials[1] = (char)toupper((unsigned char)track->title[1]);
    } else {
        initials[0] = 'M';
        initials[1] = 'C';
    }
    float font_size = size * 0.30f;
    if (font_size < 12.0f) font_size = 12.0f;
    gfx_draw_text(x + size * 0.28f, y + size * 0.34f, initials, font_size, TH_TEXT_DIM);
}

void album_card_render(float x, float y, float w, float h,
                       const AppTrack *track,
                       UiComponentState state) {
    bool is_focused = (state == UI_COMPONENT_STATE_FOCUSED);
    bool is_playing = (state == UI_COMPONENT_STATE_PLAYING);

    /* Fondo de la tarjeta */
    uint32_t bg = is_focused ? TH_SURFACE_2 : TH_SURFACE;
    gfx_draw_rect(x, y, w, h, bg);

    /* Borde segun estado */
    if (is_focused) {
        gfx_draw_rect_outline(x, y, w, h, TH_BORDER_LT, 2.0f);
    } else if (is_playing) {
        gfx_draw_rect_outline(x, y, w, h, TH_ACCENT, 1.0f);
    } else {
        gfx_draw_rect_outline(x, y, w, h, TH_BORDER, 1.0f);
    }

    /* Carátula (lado izquierdo cuadrado o centrada) */
    float cover_size = h - 16.0f;
    float cx = x + 8.0f;
    float cy = y + 8.0f;
    if (track && track->cover_url[0]) {
        GfxTexture tex;
        if (cover_art_get_texture(track->cover_url, &tex) && tex.uploaded) {
            gfx_draw_sprite(&tex, cx, cy, cover_size, cover_size, 0,0,1,1, 0xFFFFFFFF);
            gfx_draw_rect_outline(cx, cy, cover_size, cover_size, TH_BORDER, 1.0f);
        } else {
            draw_cover_placeholder(cx, cy, cover_size, track);
        }
    } else {
        draw_cover_placeholder(cx, cy, cover_size, track);
    }

    /* Texto: título y artista */
    float text_x = cx + cover_size + 14.0f;
    float text_max = x + w - text_x - 12.0f;
    if (text_max < 60.0f) text_max = 60.0f;

    uint32_t title_color = is_focused ? TH_TEXT : (is_playing ? TH_ACCENT_LT : TH_TEXT);
    uint32_t sub_color = is_focused ? TH_TEXT_DIM : TH_TEXT_DIM;

    const char *title = (track && track->title[0]) ? track->title : ui_tr(STR_UNTITLED);
    const char *artist = (track && track->artist[0]) ? track->artist : ui_tr(STR_UNKNOWN_ARTIST);

    gfx_draw_text_clipped(text_x, y + 14.0f, text_max, title, 16.0f, title_color);
    gfx_draw_text_clipped(text_x, y + 36.0f, text_max, artist, 13.0f, sub_color);
}

void track_row_render(float x, float y, float w, float h,
                      uint32_t index, const AppTrack *track,
                      UiComponentState state) {
    bool is_focused = (state == UI_COMPONENT_STATE_FOCUSED);
    bool is_playing = (state == UI_COMPONENT_STATE_PLAYING);

    /* Fondo del renglon */
    if (is_focused) {
        gfx_draw_rect(x, y, w, h - 2.0f, TH_SURFACE_2);
        gfx_draw_rect_outline(x, y, w, h - 2.0f, TH_BORDER_LT, 1.0f);
        /* Left 4px accent bar */
        gfx_draw_rect(x, y, 4.0f, h - 2.0f, TH_TEXT);
    } else if (is_playing) {
        gfx_draw_rect(x, y, w, h - 2.0f, TH_SURFACE);
        /* Barra de acento tenue izquierda */
        gfx_draw_rect(x, y, 4.0f, h - 2.0f, TH_ACCENT);
        gfx_draw_rect(x, y + h - 2.0f, w, 1.0f, TH_BORDER);
    } else {
        gfx_draw_rect(x, y, w, h - 2.0f, TH_SURFACE);
        gfx_draw_rect(x, y + h - 2.0f, w, 1.0f, TH_BORDER);
    }

    /* Colores del texto con alto contraste garantizado */
    uint32_t idx_color = is_focused ? TH_TEXT : (is_playing ? TH_ACCENT : TH_TEXT_DIM);
    uint32_t title_color = is_focused ? TH_TEXT : (is_playing ? TH_ACCENT_LT : TH_TEXT);
    uint32_t sub_color = is_focused ? TH_TEXT_DIM : TH_TEXT_DIM;
    uint32_t dur_color = is_focused ? TH_TEXT : TH_TEXT_DIM;

    /* Indice numerico o glifo de reproduccion */
    char idxbuf[16];
    if (is_playing) {
        snprintf(idxbuf, sizeof(idxbuf), ">%02u", index);
    } else {
        snprintf(idxbuf, sizeof(idxbuf), "%02u", index);
    }
    gfx_draw_text(x + 12.0f, y + (h - 16.0f) * 0.5f, idxbuf, 14.0f, idx_color);

    float fscale = gfx_get_font_scale();
    float col_x = x + 12.0f + (46.0f * fscale);
    float max_title_w = (w - (col_x - x) - 120.0f) * 0.52f;
    float max_sub_w = (w - (col_x - x) - 120.0f) * 0.44f;
    if (max_title_w < 120.0f) max_title_w = 120.0f;
    if (max_sub_w < 100.0f) max_sub_w = 100.0f;

    /* Titulo */
    const char *title = (track && track->title[0]) ? track->title : ui_tr(STR_UNTITLED);
    gfx_draw_text_clipped(col_x, y + 5.0f, max_title_w, title, 15.0f, title_color);

    /* Artista - Album */
    char sub[320];
    if (track && (track->artist[0] || track->album[0])) {
        if (track->artist[0] && track->album[0]) {
            snprintf(sub, sizeof(sub), "%s - %s", track->artist, track->album);
        } else if (track->artist[0]) {
            snprintf(sub, sizeof(sub), "%s", track->artist);
        } else {
            snprintf(sub, sizeof(sub), "%s", track->album);
        }
    } else {
        sub[0] = '\0';
    }
    gfx_draw_text_clipped(col_x, y + 26.0f, max_sub_w, sub, 12.0f, sub_color);

    /* Duracion (derecha con margen seguro) */
    char dur[32];
    if (track && track->duration_sec > 0) {
        uint32_t s = track->duration_sec;
        snprintf(dur, sizeof(dur), "%u:%02u", s / 60, s % 60);
    } else {
        snprintf(dur, sizeof(dur), "--:--");
    }
    float dur_w = (float)strlen(dur) * 14.0f * gfx_get_font_scale();
    gfx_draw_text(x + w - dur_w - 16.0f, y + (h - 16.0f) * 0.5f, dur, 14.0f, dur_color);
}