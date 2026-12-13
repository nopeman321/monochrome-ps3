#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include "monochrome.h"
#include "ui_theme.h"
#include "ui_anim.h"
#include "ui_i18n.h"
#include "gfx_engine.h"
#include "app_state.h"
#include "audio_engine.h"
#include "cover_art.h"
#include "platform.h"

static uint64_t s_dock_last_usec = 0ULL;
static float    s_dock_elapsed   = 0.0f;
static float    s_dock_prog      = 0.0f;
static float    s_dock_eq[16]    = {0};
static float    s_dock_eq_pk[16] = {0};
static float    s_dock_cover_a   = 0.0f;
static char     s_dock_track_id[64] = "";

void player_dock_render(int sw, int sh, long frame)
{
    (void)sw; (void)sh; (void)frame;

    float dt = ui_anim_dt(&s_dock_last_usec);
    s_dock_elapsed += dt;

    int virt_w = VIRT_W;
    int virt_h = VIRT_H;
    int dock_y = virt_h - BOTTOM_DOCK_H;
    int dock_h = BOTTOM_DOCK_H;

    gfx_draw_rect(0, dock_y, virt_w, dock_h, TH_BAR_BG);
    gfx_draw_rect(0, dock_y, virt_w, 2, TH_BORDER);

    bool has_track    = g_app_state.has_current_track;
    bool is_playing   = has_track && audio_engine_is_playing();
    bool is_buffering = has_track && audio_engine_is_buffering();

    if (has_track && strcmp(s_dock_track_id, g_app_state.current_track.id) != 0) {
        strncpy(s_dock_track_id, g_app_state.current_track.id, sizeof(s_dock_track_id) - 1);
        s_dock_track_id[sizeof(s_dock_track_id) - 1] = '\0';
        s_dock_cover_a = 0.0f;
        s_dock_prog = 0.0f;
        s_dock_elapsed = 0.0f;
    }

    int cover_size = 84;
    int cover_x = 22;
    int cover_y = dock_y + (dock_h - cover_size) / 2;

    float pulse = is_playing ? (0.60f + 0.40f * ui_sin_lut(s_dock_elapsed * 3.5f)) : 0.35f;
    uint32_t frame_col = is_playing ? ui_color_lerp(TH_BORDER_LT, TH_ACCENT_LT, pulse) : TH_BORDER;
    gfx_draw_rect_outline((float)(cover_x - 3), (float)(cover_y - 3),
                          (float)(cover_size + 6), (float)(cover_size + 6), frame_col, 2.0f);
    gfx_draw_rect(cover_x, cover_y, cover_size, cover_size, TH_SURFACE_2);

    GfxTexture tex;
    if (has_track && g_app_state.current_track.cover_url[0] != '\0' &&
        cover_art_get_texture(g_app_state.current_track.cover_url, &tex) && tex.uploaded) {
        s_dock_cover_a = ui_anim_exp_lerp(s_dock_cover_a, 1.0f, 10.0f, dt, 0.01f);
        gfx_draw_sprite(&tex, (float)cover_x, (float)cover_y, (float)cover_size, (float)cover_size,
                        0.0f, 0.0f, 1.0f, 1.0f, ui_color_scale_alpha(0xFFFFFFFFu, s_dock_cover_a));
    } else {
        s_dock_cover_a = 0.0f;
        gfx_draw_rect(cover_x + 8, cover_y + 8, cover_size - 16, cover_size - 16, TH_BORDER);
        int mc_w = gfx_measure_text("MC", 22.0f);
        float mc_h = gfx_get_text_height(22.0f);
        gfx_draw_text((float)cover_x + ((float)cover_size - (float)mc_w) * 0.5f,
                      (float)cover_y + ((float)cover_size - mc_h) * 0.5f,
                      "MC", 22.0f, TH_TEXT_DIM);
    }

    int info_x = cover_x + cover_size + 26;
    int content_max_x = virt_w - 40;

    if (has_track) {
        int row1_y = dock_y + 18;
        int row2_y = dock_y + 62;

        int bar_count = 16, bar_w = 5, bar_gap = 3;
        int total_vis_w = bar_count * bar_w + (bar_count - 1) * bar_gap;
        int vis_x = content_max_x - total_vis_w;
        int vis_y = row1_y - 2;
        int vis_h = 26;

        float vis_bands[VIS_BANDS] = {0};
        if (is_playing && !is_buffering) {
            audio_engine_get_vis(vis_bands, VIS_BANDS);
        }

        for (int b = 0; b < bar_count; b++) {
            float target = (is_playing && !is_buffering && b < VIS_BANDS) ? vis_bands[b] : 0.0f;
            if (target > 1.0f) target = 1.0f;
            if (target < 0.0f) target = 0.0f;

            float spd = (target > s_dock_eq[b]) ? 26.0f : 9.0f;
            s_dock_eq[b] = ui_anim_exp_lerp(s_dock_eq[b], target, spd, dt, 0.004f);
            if (s_dock_eq[b] > s_dock_eq_pk[b]) {
                s_dock_eq_pk[b] = s_dock_eq[b];
            } else {
                s_dock_eq_pk[b] -= 0.45f * dt;
                if (s_dock_eq_pk[b] < s_dock_eq[b]) s_dock_eq_pk[b] = s_dock_eq[b];
            }

            int bh = (int)(s_dock_eq[b] * (float)(vis_h - 3)) + 2;
            if (bh > vis_h) bh = vis_h;
            if (bh < 2) bh = 2;

            int bx = vis_x + b * (bar_w + bar_gap);
            int by = vis_y + (vis_h - bh);
            gfx_draw_rect(bx, by, bar_w, bh, (is_playing && !is_buffering) ? TH_ACCENT : TH_TEXT_MUTED);
            if (is_playing && !is_buffering && s_dock_eq_pk[b] > 0.04f) {
                int pky = vis_y + vis_h - (int)(s_dock_eq_pk[b] * (float)(vis_h - 3)) - 3;
                if (pky < vis_y) pky = vis_y;
                gfx_draw_rect(bx, pky, bar_w, 2, TH_ACCENT_LT);
            }
        }

        /* Real codec pill to the left of the EQ bars when stream is decoded */
        int meta_right_x = vis_x - 20;
        uint32_t sr = audio_engine_get_sample_rate();
        uint8_t  bd = audio_engine_get_bit_depth();
        if (sr > 0 && bd > 0) {
            char codec_pill[40];
            if (sr % 1000 == 0) snprintf(codec_pill, sizeof(codec_pill), "FLAC %ukHz/%ub", sr / 1000, bd);
            else snprintf(codec_pill, sizeof(codec_pill), "FLAC %u.%ukHz/%ub", sr / 1000, (sr % 1000) / 100, bd);
            int cw = gfx_measure_text(codec_pill, 14.0f) + 18;
            int cx_pill = meta_right_x - cw;
            if (cx_pill > info_x + 260) {
                gfx_draw_rect(cx_pill, row1_y - 2, cw, 26, TH_SURFACE_2);
                gfx_draw_rect_outline(cx_pill, row1_y - 2, cw, 26, TH_BORDER, 1.0f);
                gfx_draw_text((float)(cx_pill + 9), (float)(row1_y + 4), codec_pill, 14.0f, TH_ACCENT_LT);
                meta_right_x = cx_pill - 18;
            }
        }

        char line1[512];
        snprintf(line1, sizeof(line1), "%s  -  %s",
                 g_app_state.current_track.artist,
                 g_app_state.current_track.title);
        int max_title_w = meta_right_x - info_x;
        if (max_title_w < 120) max_title_w = 120;
        float line1_w = (float)gfx_measure_text(line1, UI_FONT_BODY);
        if (line1_w > (float)max_title_w) {
            float m_off = ui_marquee_offset(line1_w, (float)max_title_w, s_dock_elapsed);
            gfx_set_clip_rect((float)info_x, (float)(row1_y - 6), (float)max_title_w, 38.0f);
            gfx_draw_text((float)info_x - m_off, (float)row1_y, line1, UI_FONT_BODY, TH_TEXT);
            gfx_clear_clip_rect();
        } else {
            gfx_draw_text((float)info_x, (float)row1_y, line1, UI_FONT_BODY, TH_TEXT);
        }

        if (audio_engine_has_error()) {
            const char *msg = audio_engine_get_status_message();
            char err_str[256];
            snprintf(err_str, sizeof(err_str), "[!] %s", msg);
            gfx_draw_text_clipped((float)info_x, (float)row2_y, (float)(content_max_x - info_x),
                                  err_str, UI_FONT_CAPTION, 0xFFFF5555u);
        } else if (is_buffering) {
            const char *msg = audio_engine_get_status_message();
            float bpulse = 0.55f + 0.45f * ui_sin_lut(s_dock_elapsed * 5.0f);
            char buf_str[192];
            snprintf(buf_str, sizeof(buf_str), "[...] %s", (msg && msg[0]) ? msg : ui_tr(STR_AUDIO_CONNECTING));
            gfx_draw_text_clipped((float)info_x, (float)row2_y, (float)(content_max_x - info_x),
                                  buf_str, UI_FONT_CAPTION, ui_color_lerp(TH_TEXT_DIM, TH_ACCENT_LT, bpulse));
        } else {
            float raw_prog = audio_engine_get_progress();
            if (raw_prog < 0.0f) raw_prog = 0.0f;
            if (raw_prog > 1.0f) raw_prog = 1.0f;
            s_dock_prog = ui_anim_exp_lerp(s_dock_prog, raw_prog, 16.0f, dt, 0.0005f);

            float buf_prog = audio_engine_get_buffered_progress();
            if (buf_prog < 0.0f) buf_prog = 0.0f;
            if (buf_prog > 1.0f) buf_prog = 1.0f;

            uint32_t real_dur  = audio_engine_get_duration_sec();
            uint32_t dur_total = (real_dur > 0) ? real_dur : g_app_state.current_track.duration_sec;
            uint32_t dur_cur   = (uint32_t)((float)dur_total * raw_prog);

            char cur_time_str[16];
            char tot_time_str[16];
            if (dur_total > 0) {
                snprintf(cur_time_str, sizeof(cur_time_str), "%u:%02u",
                         (unsigned int)(dur_cur / 60), (unsigned int)(dur_cur % 60));
                snprintf(tot_time_str, sizeof(tot_time_str), "%u:%02u",
                         (unsigned int)(dur_total / 60), (unsigned int)(dur_total % 60));
            } else {
                snprintf(cur_time_str, sizeof(cur_time_str), "0:00");
                snprintf(tot_time_str, sizeof(tot_time_str), "--:--");
            }

            int time_cur_w = gfx_draw_text((float)info_x, (float)row2_y, cur_time_str, UI_FONT_CAPTION, TH_ACCENT_LT);
            int time_tot_w = gfx_measure_text(tot_time_str, UI_FONT_CAPTION);
            int time_tot_x = content_max_x - time_tot_w;
            gfx_draw_text((float)time_tot_x, (float)row2_y, tot_time_str, UI_FONT_CAPTION, TH_TEXT_DIM);

            int bar_x = info_x + (time_cur_w > 0 ? time_cur_w : 58) + 20;
            int bar_end_x = time_tot_x - 20;
            int prog_bar_w = bar_end_x - bar_x;
            int bar_h = 8;
            float text_h = gfx_get_text_height(UI_FONT_CAPTION);
            int bar_y = row2_y + (int)((text_h - (float)bar_h) * 0.5f);

            if (prog_bar_w > 50) {
                gfx_draw_rect(bar_x, bar_y, prog_bar_w, bar_h, TH_SURFACE_2);
                int buf_w = (int)(buf_prog * (float)prog_bar_w);
                if (buf_w > 0) {
                    gfx_draw_rect(bar_x, bar_y, buf_w, bar_h, th_color(0x52, 0x58, 0x68, 0xFF));
                }
                gfx_draw_rect_outline(bar_x, bar_y, prog_bar_w, bar_h, TH_BORDER, 1.0f);

                int fill_w = (int)(s_dock_prog * (float)prog_bar_w);
                if (fill_w > 0) {
                    gfx_draw_rect(bar_x, bar_y, fill_w, bar_h, TH_ACCENT);
                }

                int pip_x = bar_x + fill_w - 4;
                if (pip_x < bar_x) pip_x = bar_x;
                if (pip_x > bar_x + prog_bar_w - 8) pip_x = bar_x + prog_bar_w - 8;
                gfx_draw_rect(pip_x, bar_y - 4, 8, bar_h + 8, TH_ACCENT);
                gfx_draw_rect(pip_x + 2, bar_y - 2, 4, bar_h + 4, TH_ACCENT_LT);
            }
        }
    } else {
        gfx_draw_text((float)info_x, (float)(dock_y + 24), ui_tr(STR_DOCK_NONE_SELECTED), UI_FONT_BODY, TH_TEXT);
        gfx_draw_text((float)info_x, (float)(dock_y + 60), ui_tr(STR_DOCK_PRESS_TO_PLAY), UI_FONT_CAPTION, TH_TEXT_DIM);
    }
}
