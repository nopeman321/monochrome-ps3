/*
 * Monochrome PS3 - UI Components (Phase 2 Part 3)
 * - Editorial square album_card_render() & framed artist_card_render()
 * - Automatic on-demand cover_art_load() for visible cards
 * - Zero fake "--:--" timestamps on Albums or Artists
 */

#include "ui_components.h"
#include "ui_anim.h"
#include "app_state.h"
#include "ui_i18n.h"
#include <ppu-types.h>
#include "ui_glyphs_ds3_sheet_png.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

static GfxTexture s_tex_ds3_sheet;
static bool       s_ds3_sheet_attempted = false;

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

void ui_components_shutdown(void)
{
    gfx_free_texture(&s_tex_ds3_sheet);
    s_ds3_sheet_attempted = false;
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
        float text_h = gfx_get_text_height(font_sz);
        float ty = y + (glyph_sz - text_h) * 0.5f;
        int tw = gfx_draw_text(cur_x, ty, label, font_sz, text_tint);
        cur_x += (float)tw;
    }
    return cur_x - x;
}

/* ── 16-Color Selectable Highlight Palette (index 0 = Pure White) ── */
typedef struct {
    uint32_t color;
    uint32_t color_lt;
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
    0.75f, 0.85f, 1.00f, 1.15f, 1.30f, 1.45f, 1.60f
};
static const char *const k_font_labels[FONT_SIZE_PRESET_COUNT] = {
    "75%", "85%", "100%", "115%", "130%", "145%", "160%"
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
    if (idx < 0 || idx >= FONT_SIZE_PRESET_COUNT) idx = 2;
    return k_font_scales[idx];
}

const char *ui_theme_font_label(int idx)
{
    if (idx < 0 || idx >= FONT_SIZE_PRESET_COUNT) idx = 2;
    return k_font_labels[idx];
}

static void extract_initials(const char *str, char out[4])
{
    out[0] = 'M';
    out[1] = 'C';
    out[2] = '\0';
    if (!str || !str[0]) return;
    out[0] = (char)toupper((unsigned char)str[0]);
    const char *space = strchr(str, ' ');
    if (space && space[1] && isalnum((unsigned char)space[1])) {
        out[1] = (char)toupper((unsigned char)space[1]);
    } else if (str[1] && isalnum((unsigned char)str[1])) {
        out[1] = (char)toupper((unsigned char)str[1]);
    } else {
        out[1] = '\0';
    }
}

static void draw_cover_placeholder(float x, float y, float size, const char *label, bool circular_hint)
{
    gfx_draw_rect(x, y, size, size, TH_SURFACE_2);
    gfx_draw_rect_outline(x, y, size, size, TH_BORDER, 1.0f);
    if (circular_hint) {
        gfx_draw_circle(x + size * 0.5f, y + size * 0.5f, size * 0.38f, TH_BORDER);
    } else {
        gfx_draw_rect_outline(x + 5.0f, y + 5.0f, size - 10.0f, size - 10.0f, TH_BORDER, 1.0f);
    }

    char initials[4];
    extract_initials(label, initials);
    float font_size = size * 0.26f;
    if (font_size < 14.0f) font_size = 14.0f;
    if (font_size > 34.0f) font_size = 34.0f;
    int iw = gfx_measure_text(initials, font_size);
    float ih = gfx_get_text_height(font_size);
    gfx_draw_text(x + (size - (float)iw) * 0.5f, y + (size - ih) * 0.5f, initials, font_size, TH_TEXT_DIM);
}

/* ── Editorial 1:1 Square Album Card (Monochrome Web style) ──────── */
void album_card_render(float x, float y, float w, float h,
                       const AppTrack *track,
                       UiComponentState state)
{
    bool is_focused = (state & UI_COMPONENT_STATE_FOCUSED) != 0;
    bool is_playing = (state & UI_COMPONENT_STATE_PLAYING) != 0;

    uint32_t bg = is_focused ? TH_SURFACE_FOCUS : TH_SURFACE;
    gfx_draw_rect(x, y, w, h, bg);

    if (is_focused) {
        gfx_draw_rect_outline(x, y, w, h, TH_BORDER_LT, 2.0f);
        gfx_draw_rect(x, y + h - 4.0f, w, 4.0f, TH_ACCENT_LT);
    } else if (is_playing) {
        gfx_draw_rect_outline(x, y, w, h, TH_ACCENT, 1.0f);
    } else {
        gfx_draw_rect_outline(x, y, w, h, TH_BORDER, 1.0f);
    }

    float pad = 12.0f;
    float meta_h = 62.0f;
    float max_cov_w = w - pad * 2.0f;
    float max_cov_h = h - meta_h - pad * 1.5f;
    float cov_sz = (max_cov_w < max_cov_h) ? max_cov_w : max_cov_h;
    if (cov_sz < 48.0f) cov_sz = 48.0f;

    float cx = x + (w - cov_sz) * 0.5f;
    float cy = y + pad;
    const char *title = (track && track->title[0]) ? track->title : ui_tr(STR_UNTITLED);
    const char *artist = (track && track->artist[0]) ? track->artist : ui_tr(STR_UNKNOWN_ARTIST);

    if (track && track->cover_url[0]) {
        GfxTexture tex;
        if (cover_art_get_texture(track->cover_url, &tex) && tex.uploaded) {
            gfx_draw_sprite(&tex, cx, cy, cov_sz, cov_sz, 0.0f, 0.0f, 1.0f, 1.0f, 0xFFFFFFFFu);
            gfx_draw_rect_outline(cx, cy, cov_sz, cov_sz, is_focused ? TH_ACCENT_LT : TH_BORDER, 1.0f);
        } else {
            draw_cover_placeholder(cx, cy, cov_sz, title, false);
            cover_art_load(track->cover_url, g_app_state.cover_mode);
        }
    } else {
        draw_cover_placeholder(cx, cy, cov_sz, title, false);
    }

    float text_x = x + pad;
    float text_max = w - pad * 2.0f;
    if (text_max < 40.0f) text_max = 40.0f;
    float title_y = cy + cov_sz + 10.0f;
    float sub_y   = title_y + 24.0f;

    uint32_t title_color = is_focused ? TH_TEXT : (is_playing ? TH_ACCENT_LT : TH_TEXT);
    uint32_t sub_color   = is_focused ? TH_ACCENT_LT : TH_TEXT_DIM;

    gfx_draw_text_clipped(text_x, title_y, text_max, title, 18.0f, title_color);
    gfx_draw_text_clipped(text_x, sub_y,   text_max, artist, 15.0f, sub_color);
}

/* ── Framed Artist Card (Avatar + centered artist name + tag) ────── */
void artist_card_render(float x, float y, float w, float h,
                        const AppTrack *artist,
                        UiComponentState state)
{
    bool is_focused = (state & UI_COMPONENT_STATE_FOCUSED) != 0;

    uint32_t bg = is_focused ? TH_SURFACE_FOCUS : TH_SURFACE;
    gfx_draw_rect(x, y, w, h, bg);

    if (is_focused) {
        gfx_draw_rect_outline(x, y, w, h, TH_BORDER_LT, 2.0f);
        gfx_draw_rect(x, y, w, 4.0f, TH_ACCENT_LT);
    } else {
        gfx_draw_rect_outline(x, y, w, h, TH_BORDER, 1.0f);
    }

    float pad = 12.0f;
    float meta_h = 62.0f;
    float max_av_w = w - pad * 2.0f;
    float max_av_h = h - meta_h - pad * 1.5f;
    float av_sz = (max_av_w < max_av_h) ? max_av_w : max_av_h;
    if (av_sz < 48.0f) av_sz = 48.0f;

    float cx = x + (w - av_sz) * 0.5f;
    float cy = y + pad;
    const char *name = (artist && artist->title[0]) ? artist->title : ui_tr(STR_UNKNOWN_ARTIST);
    const char *tag  = (artist && artist->artist[0]) ? artist->artist : ui_tr(STR_ARTIST_TAG);

    if (artist && artist->cover_url[0]) {
        GfxTexture tex;
        if (cover_art_get_texture(artist->cover_url, &tex) && tex.uploaded) {
            gfx_draw_sprite(&tex, cx, cy, av_sz, av_sz, 0.0f, 0.0f, 1.0f, 1.0f, 0xFFFFFFFFu);
            gfx_draw_rect_outline(cx, cy, av_sz, av_sz, is_focused ? TH_ACCENT_LT : TH_BORDER_LT, 2.0f);
        } else {
            draw_cover_placeholder(cx, cy, av_sz, name, true);
            cover_art_load(artist->cover_url, g_app_state.cover_mode);
        }
    } else {
        draw_cover_placeholder(cx, cy, av_sz, name, true);
    }

    float text_max = w - pad * 2.0f;
    if (text_max < 40.0f) text_max = 40.0f;
    float title_y = cy + av_sz + 10.0f;
    float sub_y   = title_y + 24.0f;

    int nw = gfx_measure_text(name, 18.0f);
    float nx = (nw < (int)text_max) ? (x + (w - (float)nw) * 0.5f) : (x + pad);
    gfx_draw_text_clipped(nx, title_y, text_max, name, 18.0f, TH_TEXT);

    int tw = gfx_measure_text(tag, 14.0f);
    float tx = (tw < (int)text_max) ? (x + (w - (float)tw) * 0.5f) : (x + pad);
    gfx_draw_text_clipped(tx, sub_y, text_max, tag, 14.0f, is_focused ? TH_ACCENT_LT : TH_TEXT_MUTED);
}

void track_row_render_ex(float x, float y, float w, float h,
                         uint32_t index, const AppTrack *track,
                         UiComponentState state, bool draw_bg, float elapsed_sec)
{
    bool is_focused = (state & UI_COMPONENT_STATE_FOCUSED) != 0;
    bool is_playing = (state & UI_COMPONENT_STATE_PLAYING) != 0;

    if (draw_bg) {
        if (is_focused) {
            gfx_draw_rect(x, y, w, h - 4.0f, TH_SURFACE_FOCUS);
            gfx_draw_rect_outline(x, y, w, h - 4.0f, TH_BORDER_LT, 2.0f);
            gfx_draw_rect(x, y, 6.0f, h - 4.0f, TH_ACCENT_LT);
        } else if (is_playing) {
            gfx_draw_rect(x, y, w, h - 4.0f, TH_SURFACE);
            gfx_draw_rect(x, y, 5.0f, h - 4.0f, TH_ACCENT);
            gfx_draw_rect(x, y + h - 5.0f, w, 1.0f, TH_BORDER);
        } else {
            gfx_draw_rect(x, y, w, h - 4.0f, TH_SURFACE);
            gfx_draw_rect(x, y + h - 5.0f, w, 1.0f, TH_BORDER);
        }
    }

    uint32_t idx_color   = is_focused ? TH_ACCENT_LT : (is_playing ? TH_ACCENT : TH_TEXT_DIM);
    uint32_t title_color = is_focused ? TH_TEXT : (is_playing ? TH_ACCENT_LT : TH_TEXT);
    uint32_t sub_color   = is_focused ? TH_TEXT_DIM : TH_TEXT_MUTED;
    uint32_t dur_color   = is_focused ? TH_TEXT : TH_TEXT_DIM;

    char idxbuf[16];
    if (is_playing) {
        snprintf(idxbuf, sizeof(idxbuf), ">%02u", index);
    } else {
        snprintf(idxbuf, sizeof(idxbuf), "%02u", index);
    }
    float idx_h = gfx_get_text_height(UI_FONT_CAPTION);
    gfx_draw_text(x + 16.0f, y + (h - 4.0f - idx_h) * 0.5f, idxbuf, UI_FONT_CAPTION, idx_color);

    float idx_col_w = (float)gfx_measure_text(">99", UI_FONT_CAPTION);
    float col_x = x + 28.0f + idx_col_w;

    char dur[32];
    if (track && track->duration_sec > 0) {
        uint32_t s = track->duration_sec;
        snprintf(dur, sizeof(dur), "%u:%02u", s / 60, s % 60);
    } else {
        snprintf(dur, sizeof(dur), "--:--");
    }
    float dur_w = (float)gfx_measure_text(dur, UI_FONT_CAPTION);
    gfx_draw_text(x + w - dur_w - 18.0f, y + (h - 4.0f - idx_h) * 0.5f, dur, UI_FONT_CAPTION, dur_color);

    float avail_w = (x + w - dur_w - 36.0f) - col_x;
    if (avail_w < 120.0f) avail_w = 120.0f;

    const char *title = (track && track->title[0]) ? track->title : ui_tr(STR_UNTITLED);
    float title_w = (float)gfx_measure_text(title, UI_FONT_BODY);
    if (is_focused && elapsed_sec > 0.0f && title_w > avail_w) {
        float m_off = ui_marquee_offset(title_w, avail_w, elapsed_sec);
        gfx_push_clip_rect(col_x, y, avail_w, h - 4.0f);
        gfx_draw_text(col_x - m_off, y + 10.0f, title, UI_FONT_BODY, title_color);
        gfx_pop_clip_rect();
    } else {
        gfx_draw_text_clipped(col_x, y + 10.0f, avail_w, title, UI_FONT_BODY, title_color);
    }

    char sub[320];
    if (track && (track->artist[0] || track->album[0])) {
        if (track->artist[0] && track->album[0]) {
            snprintf(sub, sizeof(sub), "%s  -  %s", track->artist, track->album);
        } else if (track->artist[0]) {
            snprintf(sub, sizeof(sub), "%s", track->artist);
        } else {
            snprintf(sub, sizeof(sub), "%s", track->album);
        }
    } else {
        sub[0] = '\0';
    }
    gfx_draw_text_clipped(col_x, y + 43.0f, avail_w, sub, UI_FONT_MICRO, sub_color);
}

void track_row_render(float x, float y, float w, float h,
                      uint32_t index, const AppTrack *track,
                      UiComponentState state)
{
    track_row_render_ex(x, y, w, h, index, track, state, true, 0.0f);
}
