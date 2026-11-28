#include "ui_visualizer.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include "monochrome.h"
#include "app_state.h"
#include "gfx_engine.h"
#include "ui_theme.h"
#include "ui_components.h"
#include "ui_i18n.h"
#include "cover_art.h"
#include "audio_engine.h"

#include <ppu-types.h>
#include "ui_frame_hud_cross_png.h"

#define VIS_SPECTRUM_BARS 32
#define PURE_WHITE        0xFFFFFFFFu

static GfxTexture s_tex_frame_cross;
static bool       s_assets_loaded = false;

static uint64_t   s_vis_last_usec = 0;
static float      s_vis_phase = 0.0f;
static float      s_smooth_vis[VIS_BANDS];
static float      s_smooth_pcm[VIS_PCM_SAMPLES];

static uint32_t lerp_rgba(uint32_t c0, uint32_t c1, float t)
{
    if (t <= 0.0f) return c0;
    if (t >= 1.0f) return c1;
    uint32_t a0 = (c0 >> 24) & 0xFFu, r0 = (c0 >> 16) & 0xFFu, g0 = (c0 >> 8) & 0xFFu, b0 = c0 & 0xFFu;
    uint32_t a1 = (c1 >> 24) & 0xFFu, r1 = (c1 >> 16) & 0xFFu, g1 = (c1 >> 8) & 0xFFu, b1 = c1 & 0xFFu;
    uint32_t a = (uint32_t)((float)a0 + ((float)a1 - (float)a0) * t);
    uint32_t r = (uint32_t)((float)r0 + ((float)r1 - (float)r0) * t);
    uint32_t g = (uint32_t)((float)g0 + ((float)g1 - (float)g0) * t);
    uint32_t b = (uint32_t)((float)b0 + ((float)b1 - (float)b0) * t);
    return (a << 24) | (r << 16) | (g << 8) | b;
}

static void load_embedded_tex(const uint8_t *png_buf, uint32_t png_size, GfxTexture *out)
{
    if (!png_buf || png_size == 0 || !out || out->uploaded) return;
    uint8_t *rgba = NULL;
    int w = 0, h = 0;
    if (gfx_decode_png_memory(png_buf, (size_t)png_size, &rgba, &w, &h) == 0 && rgba) {
        gfx_upload_rgba_texture(rgba, w, h, out);
        free(rgba);
    }
}

static void ensure_assets_loaded(void)
{
    if (s_assets_loaded) return;
    s_assets_loaded = true;
    load_embedded_tex(ui_frame_hud_cross_png, ui_frame_hud_cross_png_size, &s_tex_frame_cross);
}

void ui_visualizer_init(void)
{
    ensure_assets_loaded();
    memset(s_smooth_vis, 0, sizeof(s_smooth_vis));
    memset(s_smooth_pcm, 0, sizeof(s_smooth_pcm));
    s_vis_last_usec = 0;
}

bool ui_visualizer_is_fullscreen(void)
{
    return g_app_state.visualizer_fullscreen;
}

void ui_visualizer_set_fullscreen(bool fullscreen)
{
    g_app_state.visualizer_fullscreen = fullscreen;
    gfx_set_background_dim(fullscreen ? 0.45f : 1.0f);
}

bool ui_visualizer_handle_input(Action act)
{
    if (!g_app_state.visualizer_fullscreen) {
        if (act == ACT_SQUARE) {
            g_app_state.visualizer_fullscreen = true;
            gfx_set_background_dim(0.45f);
            return true;
        }
        return false;
    }

    if (act == ACT_SQUARE || act == ACT_CIRCLE) {
        g_app_state.visualizer_fullscreen = false;
        gfx_set_background_dim(1.0f);
        return true;
    }

    if (act == ACT_CROSS) {
        if (audio_engine_is_playing()) audio_engine_pause();
        else audio_engine_resume();
        return true;
    }

    if (act == ACT_L1) {
        AppTrack prev_trk;
        if (app_state_queue_prev(&prev_trk)) {
            audio_engine_play_track(prev_trk.id, prev_trk.title);
            if (prev_trk.cover_url[0]) {
                cover_art_load(prev_trk.cover_url, g_app_state.cover_mode);
            }
        }
        return true;
    }

    if (act == ACT_R1) {
        if (g_app_state.queue_count > 0 &&
            (g_app_state.queue_index + 1 < g_app_state.queue_count || g_app_state.repeat_mode == REPEAT_ALL)) {
            AppTrack next_trk;
            if (app_state_queue_next(&next_trk)) {
                audio_engine_play_track(next_trk.id, next_trk.title);
                if (next_trk.cover_url[0]) {
                    cover_art_load(next_trk.cover_url, g_app_state.cover_mode);
                }
            }
        }
        return true;
    }

    if (act == ACT_TRIANGLE) {
        g_app_state.visualizer_fullscreen = false;
        g_app_state.right_drawer_open = true;
        gfx_set_background_dim(1.0f);
        return true;
    }

    return true;
}

/* ── Visualizer 0: 32-Bar Spectrum (White base -> Accent tips) ───── */
static void render_viz_bars(float x, float y, float w, float h, const float *vis, bool playing)
{
    int num_bars = VIS_SPECTRUM_BARS;
    float pad_x = 40.0f;
    float usable_w = w - pad_x * 2.0f;
    float bar_gap = 8.0f;
    float bar_w = (usable_w - (float)(num_bars - 1) * bar_gap) / (float)num_bars;
    float base_y = y + h - 36.0f;
    float max_h = h - 72.0f;
    uint32_t accent = TH_ACCENT;

    for (int i = 0; i < num_bars; i++) {
        float t = (float)i * (float)(VIS_BANDS - 1) / (float)(num_bars - 1);
        int i0 = (int)t;
        int i1 = (i0 + 1 < VIS_BANDS) ? i0 + 1 : (VIS_BANDS - 1);
        float frac = t - (float)i0;
        float val = playing ? (vis[i0] * (1.0f - frac) + vis[i1] * frac) : 0.04f;

        float bh = val * max_h;
        if (bh < 6.0f) bh = 6.0f;
        if (bh > max_h) bh = max_h;

        float bx = x + pad_x + (float)i * (bar_w + bar_gap);
        const int segs = 6;
        float seg_h = bh / (float)segs;
        for (int s = 0; s < segs; s++) {
            float gt = (float)s / (float)(segs - 1);
            uint32_t col = lerp_rgba(PURE_WHITE, accent, gt);
            float sy = base_y - (float)(s + 1) * seg_h;
            gfx_draw_rect(bx, sy, bar_w, seg_h + 1.0f, col);
        }
    }
}

/* ── Visualizer 1: Wide 3D Topographic Wave Mesh (Pure White) ────── */
static void render_viz_topo_mesh(float x, float y, float w, float h, const float *vis, bool playing)
{
    const int cols = 26;
    const int rows = 16;
    float cx = x + w * 0.5f;
    float cy = y + h * 0.62f;
    float cell_x = (w * 0.60f) / (float)(cols + rows);
    float cell_y = cell_x * 0.44f;

    float pts_x[26 * 16];
    float pts_y[26 * 16];

    for (int r = 0; r < rows; r++) {
        for (int c = 0; c < cols; c++) {
            float gx = (float)c - (float)(cols - 1) * 0.5f;
            float gy = (float)r - (float)(rows - 1) * 0.5f;
            float dist = sqrtf(gx * gx + gy * gy);
            int band = (int)(dist * 1.3f) % VIS_BANDS;
            float amp = playing ? vis[band] : 0.06f;
            float wave = sinf(gx * 0.52f + s_vis_phase * 2.4f) * cosf(gy * 0.52f - s_vis_phase * 1.8f);
            float z = (amp * 175.0f) + (wave * (28.0f + amp * 80.0f));
            if (z < 0.0f) z = 0.0f;

            int idx = r * cols + c;
            pts_x[idx] = cx + (gx - gy) * cell_x * 1.42f;
            pts_y[idx] = cy + (gx + gy) * cell_y * 1.42f - z * 0.65f;
        }
    }

    for (int r = 0; r < rows; r++) {
        uint32_t col = (r % 3 == 0) ? PURE_WHITE : 0xFFB8B8B8u;
        for (int c = 0; c < cols; c++) {
            int idx = r * cols + c;
            if (c + 1 < cols) {
                gfx_draw_line(pts_x[idx], pts_y[idx], pts_x[idx + 1], pts_y[idx + 1], col);
            }
            if (r + 1 < rows) {
                gfx_draw_line(pts_x[idx], pts_y[idx], pts_x[idx + cols], pts_y[idx + cols], col);
            }
        }
    }
}

/* ── Visualizer 2: Radial Frequency Ring (Pure White) ────────────── */
static void render_viz_radial_ring(float x, float y, float w, float h, const float *vis, bool playing)
{
    float cx = x + w * 0.5f;
    float cy = y + h * 0.5f;
    float base_r = (h < w ? h : w) * 0.26f;

    gfx_draw_circle(cx, cy, base_r * 0.42f, 0xFF787878u);
    gfx_draw_circle(cx, cy, base_r * 0.72f, 0xFFA0A0A0u);
    gfx_draw_circle(cx, cy, base_r, PURE_WHITE);

    const int spikes = 64;
    const float two_pi = 6.2831853f;
    float prev_ox = 0.0f, prev_oy = 0.0f;

    for (int i = 0; i <= spikes; i++) {
        int si = i % spikes;
        float angle = ((float)si / (float)spikes) * two_pi + s_vis_phase * 0.35f;
        int band = (si * VIS_BANDS) / spikes;
        float energy = playing ? vis[band] : 0.05f;
        float outer_r = base_r + 10.0f + energy * (base_r * 0.78f);

        float ix = cx + cosf(angle) * base_r;
        float iy = cy + sinf(angle) * base_r;
        float ox = cx + cosf(angle) * outer_r;
        float oy = cy + sinf(angle) * outer_r;

        if (i < spikes) {
            gfx_draw_line(ix, iy, ox, oy, PURE_WHITE);
        }
        if (i > 0) {
            gfx_draw_line(prev_ox, prev_oy, ox, oy, 0xFFD0D0D0u);
        }
        prev_ox = ox;
        prev_oy = oy;
    }

    float sweep_a = s_vis_phase * 1.6f;
    gfx_draw_line(cx, cy, cx + cosf(sweep_a) * base_r, cy + sinf(sweep_a) * base_r, PURE_WHITE);
}

/* ── Visualizer 3: Vib-Ribbon Oscilloscope (White -> Accent peaks) ─ */
static void render_viz_oscilloscope(float x, float y, float w, float h, const float *pcm, bool playing)
{
    float mid_y = y + h * 0.5f;
    float pad_x = 36.0f;
    float span_w = w - pad_x * 2.0f;
    float amp_h = h * 0.40f;
    uint32_t accent = TH_ACCENT;

    gfx_draw_line(x + pad_x, mid_y, x + pad_x + span_w, mid_y, 0xFF404040u);

    float prev_x = x + pad_x;
    float prev_y = mid_y;
    for (int i = 0; i < VIS_PCM_SAMPLES; i++) {
        float t = (float)i / (float)(VIS_PCM_SAMPLES - 1);
        float px = x + pad_x + t * span_w;
        float s = playing ? pcm[i] : 0.0f;
        if (s > 1.0f) s = 1.0f;
        if (s < -1.0f) s = -1.0f;
        float py = mid_y - s * amp_h;

        if (i > 0) {
            float mag = fabsf(s) * 2.2f;
            if (mag > 1.0f) mag = 1.0f;
            uint32_t col = lerp_rgba(PURE_WHITE, accent, mag);
            gfx_draw_line(prev_x, prev_y, px, py, col);
            gfx_draw_line(prev_x, prev_y + 2.0f, px, py + 2.0f, col);
        }
        prev_x = px;
        prev_y = py;
    }
}

void ui_visualizer_render(void)
{
    if (!g_app_state.visualizer_fullscreen) {
        s_vis_last_usec = 0;
        return;
    }

    ensure_assets_loaded();
    gfx_set_background_dim(0.45f);

    float dt = ui_anim_dt(&s_vis_last_usec);
    bool playing = audio_engine_is_playing();
    if (playing) {
        s_vis_phase += dt * 1.8f;
    }

    float raw_vis[VIS_BANDS] = {0.0f};
    float raw_pcm[VIS_PCM_SAMPLES] = {0.0f};
    if (playing) {
        audio_engine_get_vis(raw_vis, VIS_BANDS);
        audio_engine_get_pcm(raw_pcm, VIS_PCM_SAMPLES);
    }

    float alpha = 1.0f - expf(-dt * 24.0f);
    if (alpha < 0.1f) alpha = 0.1f;
    if (alpha > 1.0f) alpha = 1.0f;
    for (int i = 0; i < VIS_BANDS; i++) {
        s_smooth_vis[i] += (raw_vis[i] - s_smooth_vis[i]) * alpha;
    }
    for (int i = 0; i < VIS_PCM_SAMPLES; i++) {
        s_smooth_pcm[i] += (raw_pcm[i] - s_smooth_pcm[i]) * alpha;
    }

    /* ── Responsive Split Layout Geometry (VIRT_W x VIRT_H) ──────── */
    const float margin = 56.0f;
    const float gap = 36.0f;
    const float left_x = margin;
    const float left_w = ((float)VIRT_W - margin * 2.0f - gap) * 0.36f;
    const float right_x = left_x + left_w + gap;
    const float right_w = ((float)VIRT_W - margin * 2.0f - gap) * 0.64f;

    /* ── LEFT PANE: Brand + Framed Cover Art + Track Metadata ────── */
    gfx_draw_text_clipped(left_x + 24.0f, 52.0f, left_w - 48.0f, "MONOCHROME", 26.0f, TH_TEXT);

    float frame_size = left_w - 80.0f;
    if (frame_size > 480.0f) frame_size = 480.0f;
    float frame_x = left_x + (left_w - frame_size) * 0.5f;
    float frame_y = 116.0f;
    float cover_pad = frame_size * 0.088f;
    float cover_size = frame_size - cover_pad * 2.0f;
    float cover_x = frame_x + cover_pad;
    float cover_y = frame_y + cover_pad;

    bool cover_drawn = false;
    if (g_app_state.has_current_track && g_app_state.current_track.cover_url[0]) {
        GfxTexture tex;
        if (cover_art_get_texture(g_app_state.current_track.cover_url, &tex) && tex.uploaded) {
            gfx_draw_sprite(&tex, cover_x, cover_y, cover_size, cover_size,
                            0.0f, 0.0f, 1.0f, 1.0f, 0xFFFFFFFF);
            cover_drawn = true;
        }
    }
    if (!cover_drawn) {
        gfx_draw_rect(cover_x, cover_y, cover_size, cover_size, TH_SURFACE_2);
        gfx_draw_text(cover_x + cover_size * 0.42f, cover_y + cover_size * 0.42f, "MC", 40.0f, TH_TEXT_DIM);
    }

    if (s_tex_frame_cross.uploaded) {
        gfx_draw_sprite(&s_tex_frame_cross, frame_x, frame_y, frame_size, frame_size,
                        0.0f, 0.0f, 1.0f, 1.0f, TH_TEXT);
    } else {
        gfx_draw_rect_outline(frame_x, frame_y, frame_size, frame_size, TH_BORDER_LT, 2.0f);
    }

    const char *title = (g_app_state.has_current_track && g_app_state.current_track.title[0])
                        ? g_app_state.current_track.title : ui_tr(STR_VIZ_NO_PLAYBACK);
    const char *artist = (g_app_state.has_current_track && g_app_state.current_track.artist[0])
                         ? g_app_state.current_track.artist : "Monochrome PS3";

    float meta_y = frame_y + frame_size + 28.0f;
    gfx_draw_text_clipped(left_x + 24.0f, meta_y, left_w - 48.0f, title, 22.0f, TH_TEXT);
    gfx_draw_text_clipped(left_x + 24.0f, meta_y + 38.0f, left_w - 48.0f, artist, 15.0f, TH_TEXT_DIM);

    /* ── RIGHT PANE: Telemetry + Procedural Visualizer Canvas ────── */
    uint32_t trk_idx = g_app_state.queue_count > 0 ? (g_app_state.queue_index + 1) : 1;
    uint32_t trk_tot = g_app_state.queue_count > 0 ? g_app_state.queue_count : 1;
    float progress = audio_engine_get_progress();
    if (progress < 0.0f) progress = 0.0f;
    if (progress > 1.0f) progress = 1.0f;

    uint32_t dur_total = g_app_state.has_current_track ? g_app_state.current_track.duration_sec : 0;
    uint32_t dur_cur = (uint32_t)((float)dur_total * progress);

    char track_str[64];
    char time_str[64];
    snprintf(track_str, sizeof(track_str), ui_tr(STR_VIZ_TRACK_FMT), (unsigned int)trk_idx, (unsigned int)trk_tot);
    snprintf(time_str, sizeof(time_str), ui_tr(STR_VIZ_TIME_FMT),
             (unsigned int)(dur_cur / 60), (unsigned int)(dur_cur % 60),
             (unsigned int)(dur_total / 60), (unsigned int)(dur_total % 60));

    gfx_draw_text_clipped(right_x, 52.0f, right_w, track_str, 15.0f, TH_TEXT);
    gfx_draw_text_clipped(right_x, 78.0f, right_w, time_str, 14.0f, TH_TEXT_DIM);

    float canvas_x = right_x;
    float canvas_y = 116.0f;
    float canvas_w = right_w;
    float canvas_h = 700.0f;

    gfx_draw_rect(canvas_x, canvas_y, canvas_w, canvas_h, TH_SURFACE);

    gfx_draw_line(canvas_x + canvas_w * 0.5f, canvas_y + 18.0f,
                  canvas_x + canvas_w * 0.5f, canvas_y + canvas_h - 18.0f, TH_SURFACE_2);
    gfx_draw_line(canvas_x + 18.0f, canvas_y + canvas_h * 0.5f,
                  canvas_x + canvas_w - 18.0f, canvas_y + canvas_h * 0.5f, TH_SURFACE_2);

    VisualizerMode mode = g_app_state.visualizer_mode;
    if (mode < 0 || mode >= VIZ_MODE_COUNT) mode = VIZ_SPECTRUM_BARS;

    switch (mode) {
        case VIZ_TOPO_MESH:
            render_viz_topo_mesh(canvas_x, canvas_y, canvas_w, canvas_h, s_smooth_vis, playing);
            break;
        case VIZ_RADIAL_RING:
            render_viz_radial_ring(canvas_x, canvas_y, canvas_w, canvas_h, s_smooth_vis, playing);
            break;
        case VIZ_VIB_OSCILLOSCOPE:
            render_viz_oscilloscope(canvas_x, canvas_y, canvas_w, canvas_h, s_smooth_pcm, playing);
            break;
        case VIZ_SPECTRUM_BARS:
        default:
            render_viz_bars(canvas_x, canvas_y, canvas_w, canvas_h, s_smooth_vis, playing);
            break;
    }

    /* ── BOTTOM TRANSPORT & SCRUB BAR ────────────────────────────── */
    float bar_x = margin;
    float bar_y = 870.0f;
    float bar_w = (float)VIRT_W - margin * 2.0f;
    float bar_h = 128.0f;

    gfx_draw_rect(bar_x, bar_y, bar_w, bar_h, TH_BAR_BG);
    gfx_draw_rect_outline(bar_x, bar_y, bar_w, bar_h, TH_BORDER_LT, 2.0f);

    float prog_x = bar_x + 36.0f;
    float prog_w = bar_w - 164.0f;
    float prog_h = 14.0f;
    float prog_y = bar_y + 34.0f;

    gfx_draw_rect(prog_x, prog_y, prog_w, prog_h, TH_SURFACE_2);
    gfx_draw_rect_outline(prog_x, prog_y, prog_w, prog_h, TH_BORDER, 1.0f);
    if (progress > 0.0f) {
        gfx_draw_rect(prog_x, prog_y, prog_w * progress, prog_h, TH_ACCENT);
    }
    float scrub_x = prog_x + prog_w * progress - 5.0f;
    if (scrub_x < prog_x) scrub_x = prog_x;
    if (scrub_x > prog_x + prog_w - 10.0f) scrub_x = prog_x + prog_w - 10.0f;
    gfx_draw_rect(scrub_x, prog_y - 4.0f, 10.0f, prog_h + 8.0f, TH_ACCENT_LT);

    /* Right-side playback state icon */
    float ctrl_x = prog_x + prog_w + 28.0f;
    ui_draw_ds3_glyph(playing ? DS3_GLYPH_PAUSE : DS3_GLYPH_PLAY, ctrl_x, bar_y + 13.0f, 56.0f, 56.0f, TH_ACCENT_LT);

    /* Brief controls strip below Play / transport row */
    float fscale = gfx_get_font_scale();
    float c_gsz = 26.0f;
    float c_gap = 20.0f;
    float c_cw = 11.0f * fscale;
    const char *lbl_pn    = ui_tr(STR_VIZ_CTRL_PREV_NEXT);
    const char *lbl_seek  = ui_tr(STR_VIZ_CTRL_SEEK);
    const char *lbl_play  = ui_tr(STR_VIZ_CTRL_PLAY);
    const char *lbl_queue = ui_tr(STR_VIZ_CTRL_QUEUE);
    const char *lbl_close = ui_tr(STR_VIZ_CTRL_CLOSE);

    float w_pn    = c_gsz * 2.0f + 10.0f + (float)ui_utf8_char_count(lbl_pn) * c_cw;
    float w_seek  = c_gsz * 2.0f + 10.0f + (float)ui_utf8_char_count(lbl_seek) * c_cw;
    float w_play  = c_gsz + 6.0f + (float)ui_utf8_char_count(lbl_play) * c_cw;
    float w_queue = c_gsz + 6.0f + (float)ui_utf8_char_count(lbl_queue) * c_cw;
    float w_close = c_gsz + 6.0f + (float)ui_utf8_char_count(lbl_close) * c_cw;
    float total_cw = w_pn + w_seek + w_play + w_queue + w_close + c_gap * 4.0f;

    float cy_ctrl = bar_y + 84.0f;
    float cx_ctrl = bar_x + bar_w - 36.0f - total_cw;
    if (cx_ctrl < prog_x) cx_ctrl = prog_x;

    ui_draw_ds3_glyph(DS3_GLYPH_L1, cx_ctrl, cy_ctrl, c_gsz, c_gsz, TH_TEXT);
    cx_ctrl += c_gsz + 4.0f;
    cx_ctrl += ui_draw_glyph_hint(DS3_GLYPH_R1, cx_ctrl, cy_ctrl, c_gsz, lbl_pn, 11.0f, TH_TEXT, TH_TEXT_DIM) + c_gap;

    ui_draw_ds3_glyph(DS3_GLYPH_L2, cx_ctrl, cy_ctrl, c_gsz, c_gsz, TH_TEXT);
    cx_ctrl += c_gsz + 4.0f;
    cx_ctrl += ui_draw_glyph_hint(DS3_GLYPH_R2, cx_ctrl, cy_ctrl, c_gsz, lbl_seek, 11.0f, TH_TEXT, TH_TEXT_DIM) + c_gap;

    cx_ctrl += ui_draw_glyph_hint(DS3_GLYPH_CROSS, cx_ctrl, cy_ctrl, c_gsz, lbl_play, 11.0f, TH_TEXT, TH_TEXT_DIM) + c_gap;
    cx_ctrl += ui_draw_glyph_hint(DS3_GLYPH_TRIANGLE, cx_ctrl, cy_ctrl, c_gsz, lbl_queue, 11.0f, TH_TEXT, TH_TEXT_DIM) + c_gap;
    ui_draw_glyph_hint(DS3_GLYPH_CIRCLE, cx_ctrl, cy_ctrl, c_gsz, lbl_close, 11.0f, TH_TEXT, TH_TEXT_DIM);
}
