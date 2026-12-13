#include "ui_visualizer.h"
#include "ui_anim.h"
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
static float      s_vis_elapsed = 0.0f;
static float      s_vis_open_t  = 0.0f;
static float      s_vis_prog    = 0.0f;
static float      s_vis_cover_a = 0.0f;
static char       s_vis_track_id[64] = "";
static float      s_smooth_vis[VIS_BANDS];
static float      s_smooth_pcm[VIS_PCM_SAMPLES];
static float      s_radial_env[64];
static float      s_radial_cos[64];
static float      s_radial_sin[64];
static int        s_topo_band[26 * 16];
static bool       s_luts_init = false;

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
    memset(s_radial_env, 0, sizeof(s_radial_env));
    s_vis_last_usec = 0;
    s_vis_elapsed = 0.0f;
    s_vis_open_t = 0.0f;
    s_vis_prog = 0.0f;
    s_vis_cover_a = 0.0f;
    s_vis_track_id[0] = '\0';
    if (!s_luts_init) {
        const float two_pi = 6.2831853f;
        for (int i = 0; i < 64; i++) {
            float a = ((float)i / 64.0f) * two_pi;
            s_radial_cos[i] = cosf(a);
            s_radial_sin[i] = sinf(a);
        }
        for (int r = 0; r < 16; r++) {
            for (int c = 0; c < 26; c++) {
                float gx = (float)c - 12.5f;
                float gy = (float)r - 7.5f;
                float dist = sqrtf(gx * gx + gy * gy);
                s_topo_band[r * 26 + c] = (int)(dist * 1.3f) % VIS_BANDS;
            }
        }
        s_luts_init = true;
    }
}

void ui_visualizer_shutdown(void)
{
    gfx_free_texture(&s_tex_frame_cross);
    s_assets_loaded = false;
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

    if (act == ACT_LEFT || act == ACT_RIGHT || act == ACT_SELECT) {
        int dir = (act == ACT_LEFT) ? -1 : 1;
        int m = (int)g_app_state.visualizer_mode;
        m = (m + VIZ_MODE_COUNT + dir) % VIZ_MODE_COUNT;
        g_app_state.visualizer_mode = (VisualizerMode)m;
        app_state_save_config();
        return true;
    }

    if (act == ACT_CROSS || act == ACT_START) {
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
static void render_viz_bars(float x, float y, float w, float h, const float *vis, bool playing, float dt)
{
    int num_bars = VIS_SPECTRUM_BARS;
    float pad_x = 40.0f;
    float usable_w = w - pad_x * 2.0f;
    float bar_gap = 8.0f;
    float bar_w = (usable_w - (float)(num_bars - 1) * bar_gap) / (float)num_bars;
    float base_y = y + h - 36.0f;
    float max_h = h - 72.0f;
    uint32_t accent = TH_ACCENT;
    static float s_bar_env[VIS_SPECTRUM_BARS] = {0};
    static float s_bar_peak[VIS_SPECTRUM_BARS] = {0};
    static float s_bar_peak_vel[VIS_SPECTRUM_BARS] = {0};

    for (int i = 0; i < num_bars; i++) {
        float t = (float)i * (float)(VIS_BANDS - 1) / (float)(num_bars - 1);
        int i0 = (int)t;
        int i1 = (i0 + 1 < VIS_BANDS) ? i0 + 1 : (VIS_BANDS - 1);
        float frac = t - (float)i0;
        float target = playing ? (vis[i0] * (1.0f - frac) + vis[i1] * frac) : 0.02f;

        float spd = (target > s_bar_env[i]) ? 28.0f : 9.0f;
        s_bar_env[i] = ui_anim_exp_lerp(s_bar_env[i], target, spd, dt, 0.002f);
        if (s_bar_env[i] > s_bar_peak[i]) {
            s_bar_peak[i] = s_bar_env[i];
            s_bar_peak_vel[i] = 0.0f;
        } else {
            s_bar_peak_vel[i] += 1.5f * dt;
            s_bar_peak[i] -= s_bar_peak_vel[i] * dt;
            if (s_bar_peak[i] < s_bar_env[i]) s_bar_peak[i] = s_bar_env[i];
        }
        float val = s_bar_env[i];

        float bh = val * max_h;
        if (bh < 4.0f) bh = 4.0f;
        if (bh > max_h) bh = max_h;

        float bx = x + pad_x + (float)i * (bar_w + bar_gap);
        const int segs = 6;
        float seg_h = bh / (float)segs;
        for (int s = 0; s < segs; s++) {
            float gt = (float)s / (float)(segs - 1);
            uint32_t col = ui_color_lerp(PURE_WHITE, accent, gt);
            float sy = base_y - (float)(s + 1) * seg_h;
            gfx_draw_rect(bx, sy, bar_w, seg_h + 1.0f, col);
        }
        if (s_bar_peak[i] > 0.03f) {
            float py = base_y - s_bar_peak[i] * max_h - 3.0f;
            if (py < y) py = y;
            gfx_draw_rect(bx, py, bar_w, 3.0f, PURE_WHITE);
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
            int idx = r * cols + c;
            int band = s_topo_band[idx];
            float amp = playing ? vis[band] : 0.06f;
            float wave = ui_sin_lut(gx * 0.52f + s_vis_phase * 2.4f) * ui_cos_lut(gy * 0.52f - s_vis_phase * 1.8f);
            float z = (amp * 175.0f) + (wave * (28.0f + amp * 80.0f));
            if (z < 0.0f) z = 0.0f;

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

/* ── Visualizer 2: Radial Frequency Ring (Pure White + Accent Sweep) ─ */
static void render_viz_radial_ring(float x, float y, float w, float h, const float *vis, bool playing, float dt)
{
    float cx = x + w * 0.5f;
    float cy = y + h * 0.5f;
    float bass = playing ? (vis[0] + vis[1] + vis[2]) * 0.333f : 0.0f;
    float base_r = (h < w ? h : w) * (0.25f + bass * 0.03f);

    gfx_draw_circle(cx, cy, base_r * 0.42f, 0xFF787878u);
    gfx_draw_circle(cx, cy, base_r * 0.72f, 0xFFA0A0A0u);
    gfx_draw_circle(cx, cy, base_r, PURE_WHITE);

    const int spikes = 64;
    float prev_ox = 0.0f, prev_oy = 0.0f;

    for (int i = 0; i <= spikes; i++) {
        int si = i % spikes;
        int band = (si * VIS_BANDS) / spikes;
        float target = playing ? vis[band] : 0.04f;
        if (i < spikes) {
            float spd = (target > s_radial_env[si]) ? 26.0f : 10.0f;
            s_radial_env[si] = ui_anim_exp_lerp(s_radial_env[si], target, spd, dt, 0.002f);
        }
        float energy = s_radial_env[si];
        float outer_r = base_r + 10.0f + energy * (base_r * 0.78f);

        float cs = s_radial_cos[si];
        float sn = s_radial_sin[si];
        float ix = cx + cs * base_r;
        float iy = cy + sn * base_r;
        float ox = cx + cs * outer_r;
        float oy = cy + sn * outer_r;

        if (i < spikes) {
            uint32_t col = ui_color_lerp(PURE_WHITE, TH_ACCENT_LT, ui_clamp01(energy * 1.4f));
            gfx_draw_line(ix, iy, ox, oy, col);
        }
        if (i > 0) {
            gfx_draw_line(prev_ox, prev_oy, ox, oy, 0xFFD0D0D0u);
        }
        prev_ox = ox;
        prev_oy = oy;
    }

    float sweep_a = s_vis_phase * 1.6f;
    gfx_draw_line(cx, cy, cx + ui_cos_lut(sweep_a) * base_r, cy + ui_sin_lut(sweep_a) * base_r, TH_ACCENT_LT);
    gfx_draw_line(cx, cy, cx + ui_cos_lut(sweep_a - 0.14f) * (base_r * 0.85f),
                  cy + ui_sin_lut(sweep_a - 0.14f) * (base_r * 0.85f), 0x80FFFFFFu);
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

    /* Zero-crossing trigger for stable waveform */
    int trig = 0;
    if (playing) {
        int max_search = VIS_PCM_SAMPLES / 2;
        for (int i = 1; i < max_search; i++) {
            if (pcm[i - 1] < 0.0f && pcm[i] >= 0.0f) {
                trig = i;
                break;
            }
        }
    }
    int draw_samples = VIS_PCM_SAMPLES - trig;
    if (draw_samples < 2) draw_samples = 2;

    float prev_x = x + pad_x;
    float prev_y = mid_y;
    for (int i = 0; i < draw_samples; i++) {
        float t = (float)i / (float)(draw_samples - 1);
        float px = x + pad_x + t * span_w;
        float s = playing ? pcm[trig + i] : 0.0f;
        if (s > 1.0f) s = 1.0f;
        if (s < -1.0f) s = -1.0f;
        float py = mid_y - s * amp_h;

        if (i > 0) {
            float mag = fabsf(s) * 2.2f;
            if (mag > 1.0f) mag = 1.0f;
            uint32_t col = ui_color_lerp(PURE_WHITE, accent, mag);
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
        s_vis_open_t = 0.0f;
        return;
    }

    ensure_assets_loaded();

    float dt = ui_anim_dt(&s_vis_last_usec);
    s_vis_elapsed += dt;
    s_vis_open_t = ui_anim_exp_lerp(s_vis_open_t, 1.0f, 12.0f, dt, 0.005f);
    float ease_open = ui_ease_out_cubic(s_vis_open_t);
    gfx_set_background_dim(1.0f - 0.55f * ease_open);

    bool playing = audio_engine_is_playing();
    if (playing) {
        s_vis_phase += dt * 1.8f;
    }

    if (g_app_state.has_current_track && strcmp(s_vis_track_id, g_app_state.current_track.id) != 0) {
        strncpy(s_vis_track_id, g_app_state.current_track.id, sizeof(s_vis_track_id) - 1);
        s_vis_track_id[sizeof(s_vis_track_id) - 1] = '\0';
        s_vis_cover_a = 0.0f;
        s_vis_elapsed = 0.0f;
        s_vis_prog = 0.0f;
    }

    float raw_vis[VIS_BANDS] = {0.0f};
    float raw_pcm[VIS_PCM_SAMPLES] = {0.0f};
    if (playing) {
        audio_engine_get_vis(raw_vis, VIS_BANDS);
        audio_engine_get_pcm(raw_pcm, VIS_PCM_SAMPLES);
    }

    /* ── Responsive Split Layout Geometry (VIRT_W x VIRT_H) ──────── */
    const float margin = 56.0f;
    const float gap = 36.0f;
    const float left_x = margin;
    const float left_w = ((float)VIRT_W - margin * 2.0f - gap) * 0.36f;
    const float right_x = left_x + left_w + gap;
    const float right_w = ((float)VIRT_W - margin * 2.0f - gap) * 0.64f;
    float enter_dy = (1.0f - ease_open) * 20.0f;

    /* ── LEFT PANE: Brand + Framed Cover Art + Track Metadata ────── */
    gfx_draw_text_clipped(left_x + 24.0f, 44.0f + enter_dy, left_w - 48.0f, "MONOCHROME", UI_FONT_TITLE,
                          ui_color_scale_alpha(TH_TEXT, ease_open));

    float frame_size = left_w - 80.0f;
    if (frame_size > 480.0f) frame_size = 480.0f;
    float frame_x = left_x + (left_w - frame_size) * 0.5f;
    float frame_y = 112.0f + enter_dy;
    float cover_pad = frame_size * 0.088f;
    float cover_size = frame_size - cover_pad * 2.0f;
    float cover_x = frame_x + cover_pad;
    float cover_y = frame_y + cover_pad;

    bool cover_drawn = false;
    if (g_app_state.has_current_track && g_app_state.current_track.cover_url[0]) {
        GfxTexture tex;
        if (cover_art_get_texture(g_app_state.current_track.cover_url, &tex) && tex.uploaded) {
            s_vis_cover_a = ui_anim_exp_lerp(s_vis_cover_a, 1.0f, 10.0f, dt, 0.01f);
            gfx_draw_sprite(&tex, cover_x, cover_y, cover_size, cover_size,
                            0.0f, 0.0f, 1.0f, 1.0f, ui_color_scale_alpha(0xFFFFFFFFu, s_vis_cover_a * ease_open));
            cover_drawn = true;
        }
    }
    if (!cover_drawn) {
        if (g_app_state.has_current_track && g_app_state.current_track.cover_url[0]) {
            cover_art_load(g_app_state.current_track.cover_url, g_app_state.cover_mode);
        }
        s_vis_cover_a = 0.0f;
        gfx_draw_rect(cover_x, cover_y, cover_size, cover_size, TH_SURFACE_2);
        int mc_w = gfx_measure_text("MC", UI_FONT_HERO);
        float mc_h = gfx_get_text_height(UI_FONT_HERO);
        gfx_draw_text(cover_x + (cover_size - (float)mc_w) * 0.5f,
                      cover_y + (cover_size - mc_h) * 0.5f, "MC", UI_FONT_HERO, TH_TEXT_DIM);
    }

    if (s_tex_frame_cross.uploaded) {
        gfx_draw_sprite(&s_tex_frame_cross, frame_x, frame_y, frame_size, frame_size,
                        0.0f, 0.0f, 1.0f, 1.0f, ui_color_scale_alpha(TH_TEXT, ease_open));
    } else {
        gfx_draw_rect_outline(frame_x, frame_y, frame_size, frame_size, TH_BORDER_LT, 2.0f);
    }

    const char *title = (g_app_state.has_current_track && g_app_state.current_track.title[0])
                        ? g_app_state.current_track.title : ui_tr(STR_VIZ_NO_PLAYBACK);
    const char *artist = (g_app_state.has_current_track && g_app_state.current_track.artist[0])
                         ? g_app_state.current_track.artist : "Monochrome PS3";

    float meta_y = frame_y + frame_size + 26.0f;
    float meta_max_w = left_w - 48.0f;
    float title_w = (float)gfx_measure_text(title, 28.0f);
    if (title_w > meta_max_w) {
        float m_off = ui_marquee_offset(title_w, meta_max_w, s_vis_elapsed);
        gfx_push_clip_rect(left_x + 24.0f, meta_y - 6.0f, meta_max_w, 44.0f);
        gfx_draw_text(left_x + 24.0f - m_off, meta_y, title, 28.0f, TH_TEXT);
        gfx_pop_clip_rect();
    } else {
        gfx_draw_text(left_x + 24.0f, meta_y, title, 28.0f, TH_TEXT);
    }
    gfx_draw_text_clipped(left_x + 24.0f, meta_y + 42.0f, meta_max_w, artist, 20.0f, TH_TEXT_DIM);

    /* ── RIGHT PANE: Telemetry + Procedural Visualizer Canvas ────── */
    uint32_t trk_idx = g_app_state.queue_count > 0 ? (g_app_state.queue_index + 1) : 1;
    uint32_t trk_tot = g_app_state.queue_count > 0 ? g_app_state.queue_count : 1;
    float raw_prog = audio_engine_get_progress();
    if (raw_prog < 0.0f) raw_prog = 0.0f;
    if (raw_prog > 1.0f) raw_prog = 1.0f;
    s_vis_prog = ui_anim_exp_lerp(s_vis_prog, raw_prog, 16.0f, dt, 0.0005f);

    uint32_t real_dur = audio_engine_get_duration_sec();
    uint32_t dur_total = (real_dur > 0) ? real_dur
                       : (g_app_state.has_current_track ? g_app_state.current_track.duration_sec : 0);
    uint32_t dur_cur = (uint32_t)((float)dur_total * raw_prog);

    char track_str[64];
    char time_str[64];
    snprintf(track_str, sizeof(track_str), ui_tr(STR_VIZ_TRACK_FMT), (unsigned int)trk_idx, (unsigned int)trk_tot);
    snprintf(time_str, sizeof(time_str), ui_tr(STR_VIZ_TIME_FMT),
             (unsigned int)(dur_cur / 60), (unsigned int)(dur_cur % 60),
             (unsigned int)(dur_total / 60), (unsigned int)(dur_total % 60));

    gfx_draw_text_clipped(right_x, 42.0f + enter_dy, right_w, track_str, 20.0f, TH_TEXT);
    gfx_draw_text_clipped(right_x, 72.0f + enter_dy, right_w, time_str, UI_FONT_CAPTION, TH_TEXT_DIM);

    float canvas_x = right_x;
    float canvas_y = 112.0f + enter_dy;
    float canvas_w = right_w;
    float canvas_h = 704.0f;

    gfx_draw_rect(canvas_x, canvas_y, canvas_w, canvas_h, TH_SURFACE);
    gfx_draw_rect_outline(canvas_x, canvas_y, canvas_w, canvas_h, TH_BORDER, 1.0f);

    gfx_draw_line(canvas_x + canvas_w * 0.5f, canvas_y + 18.0f,
                  canvas_x + canvas_w * 0.5f, canvas_y + canvas_h - 18.0f, TH_SURFACE_2);
    gfx_draw_line(canvas_x + 18.0f, canvas_y + canvas_h * 0.5f,
                  canvas_x + canvas_w - 18.0f, canvas_y + canvas_h * 0.5f, TH_SURFACE_2);

    VisualizerMode mode = g_app_state.visualizer_mode;
    if (mode < 0 || mode >= VIZ_MODE_COUNT) mode = VIZ_SPECTRUM_BARS;

    switch (mode) {
        case VIZ_TOPO_MESH:
            render_viz_topo_mesh(canvas_x, canvas_y, canvas_w, canvas_h, raw_vis, playing);
            break;
        case VIZ_RADIAL_RING:
            render_viz_radial_ring(canvas_x, canvas_y, canvas_w, canvas_h, raw_vis, playing, dt);
            break;
        case VIZ_VIB_OSCILLOSCOPE:
            render_viz_oscilloscope(canvas_x, canvas_y, canvas_w, canvas_h, raw_pcm, playing);
            break;
        case VIZ_SPECTRUM_BARS:
        default:
            render_viz_bars(canvas_x, canvas_y, canvas_w, canvas_h, raw_vis, playing, dt);
            break;
    }

    /* ── BOTTOM TRANSPORT & SCRUB BAR ────────────────────────────── */
    float bar_x = margin;
    float bar_y = 868.0f + enter_dy;
    float bar_w = (float)VIRT_W - margin * 2.0f;
    float bar_h = 132.0f;

    gfx_draw_rect(bar_x, bar_y, bar_w, bar_h, TH_BAR_BG);
    gfx_draw_rect_outline(bar_x, bar_y, bar_w, bar_h, TH_BORDER_LT, 2.0f);

    float prog_x = bar_x + 36.0f;
    float prog_w = bar_w - 164.0f;
    float prog_h = 14.0f;
    float prog_y = bar_y + 34.0f;

    gfx_draw_rect(prog_x, prog_y, prog_w, prog_h, TH_SURFACE_2);
    gfx_draw_rect_outline(prog_x, prog_y, prog_w, prog_h, TH_BORDER, 1.0f);
    if (s_vis_prog > 0.0f) {
        gfx_draw_rect(prog_x, prog_y, prog_w * s_vis_prog, prog_h, TH_ACCENT);
    }
    float scrub_x = prog_x + prog_w * s_vis_prog - 5.0f;
    if (scrub_x < prog_x) scrub_x = prog_x;
    if (scrub_x > prog_x + prog_w - 10.0f) scrub_x = prog_x + prog_w - 10.0f;
    gfx_draw_rect(scrub_x, prog_y - 4.0f, 10.0f, prog_h + 8.0f, TH_ACCENT_LT);

    float ctrl_x = prog_x + prog_w + 28.0f;
    ui_draw_ds3_glyph(playing ? DS3_GLYPH_PAUSE : DS3_GLYPH_PLAY, ctrl_x, bar_y + 13.0f, 56.0f, 56.0f, TH_TEXT);

    /* Controls strip measured dynamically */
    float c_gsz = 28.0f;
    float c_gap = 24.0f;
    float c_font = UI_FONT_MICRO;
    const char *lbl_pn    = ui_tr(STR_VIZ_CTRL_PREV_NEXT);
    const char *lbl_seek  = ui_tr(STR_VIZ_CTRL_SEEK);
    const char *lbl_play  = ui_tr(STR_VIZ_CTRL_PLAY);
    const char *lbl_queue = ui_tr(STR_VIZ_CTRL_QUEUE);
    const char *lbl_close = ui_tr(STR_VIZ_CTRL_CLOSE);

    float w_pn    = c_gsz * 2.0f + 10.0f + (float)gfx_measure_text(lbl_pn, c_font);
    float w_seek  = c_gsz * 2.0f + 10.0f + (float)gfx_measure_text(lbl_seek, c_font);
    float w_play  = c_gsz + 6.0f + (float)gfx_measure_text(lbl_play, c_font);
    float w_queue = c_gsz + 6.0f + (float)gfx_measure_text(lbl_queue, c_font);
    float w_close = c_gsz + 6.0f + (float)gfx_measure_text(lbl_close, c_font);
    float total_cw = w_pn + w_seek + w_play + w_queue + w_close + c_gap * 4.0f;

    float cy_ctrl = bar_y + 84.0f;
    float cx_ctrl = bar_x + bar_w - 36.0f - total_cw;
    if (cx_ctrl < prog_x) cx_ctrl = prog_x;

    ui_draw_ds3_glyph(DS3_GLYPH_L1, cx_ctrl, cy_ctrl, c_gsz, c_gsz, TH_TEXT);
    cx_ctrl += c_gsz + 4.0f;
    cx_ctrl += ui_draw_glyph_hint(DS3_GLYPH_R1, cx_ctrl, cy_ctrl, c_gsz, lbl_pn, c_font, TH_TEXT, TH_TEXT_DIM) + c_gap;

    ui_draw_ds3_glyph(DS3_GLYPH_L2, cx_ctrl, cy_ctrl, c_gsz, c_gsz, TH_TEXT);
    cx_ctrl += c_gsz + 4.0f;
    cx_ctrl += ui_draw_glyph_hint(DS3_GLYPH_R2, cx_ctrl, cy_ctrl, c_gsz, lbl_seek, c_font, TH_TEXT, TH_TEXT_DIM) + c_gap;

    cx_ctrl += ui_draw_glyph_hint(DS3_GLYPH_CROSS, cx_ctrl, cy_ctrl, c_gsz, lbl_play, c_font, TH_TEXT, TH_TEXT_DIM) + c_gap;
    cx_ctrl += ui_draw_glyph_hint(DS3_GLYPH_TRIANGLE, cx_ctrl, cy_ctrl, c_gsz, lbl_queue, c_font, TH_TEXT, TH_TEXT_DIM) + c_gap;
    ui_draw_glyph_hint(DS3_GLYPH_CIRCLE, cx_ctrl, cy_ctrl, c_gsz, lbl_close, c_font, TH_TEXT, TH_TEXT_DIM);
}
