/*
 * Monochrome PS3 - Editable Playback Queue Drawer (Phase 2 Part 2)
 * - ACT_SQUARE: remove selected track from queue (app_state_queue_remove)
 * - ACT_SELECT: clear entire queue (app_state_queue_clear)
 * - ACT_L2: cycle repeat mode (REPEAT_OFF -> REPEAT_ALL -> REPEAT_ONE) with header pill
 * - gfx_push_clip_rect / gfx_pop_clip_rect for marquee clipping
 */

#include "ui_queue.h"
#include "ui_anim.h"
#include <stdio.h>
#include <string.h>

#include "monochrome.h"
#include "app_state.h"
#include "gfx_engine.h"
#include "ui_theme.h"
#include "ui_components.h"
#include "ui_i18n.h"
#include "cover_art.h"
#include "audio_engine.h"

static int          s_queue_cursor = 0;
static UiSmoothList s_queue_list;
static bool         s_queue_list_init = false;
static float        s_queue_elapsed = 0.0f;

void ui_queue_init(void)
{
    s_queue_cursor = 0;
    ui_smooth_list_init(&s_queue_list);
    s_queue_list_init = true;
    s_queue_elapsed = 0.0f;
}

bool ui_queue_is_open(void)
{
    return g_app_state.right_drawer_open;
}

void ui_queue_set_open(bool open)
{
    g_app_state.right_drawer_open = open;
}

static const char *repeat_mode_label(RepeatMode mode)
{
    switch (mode) {
        case REPEAT_ALL: return ui_tr(STR_REPEAT_ALL);
        case REPEAT_ONE: return ui_tr(STR_REPEAT_ONE);
        case REPEAT_OFF:
        default:         return ui_tr(STR_REPEAT_OFF);
    }
}

bool ui_queue_handle_input(Action act)
{
    if (!g_app_state.right_drawer_open) {
        if (act == ACT_TRIANGLE) {
            g_app_state.right_drawer_open = true;
            return true;
        }
        return false;
    }

    /* Modal abierto: cerrable con ACT_TRIANGLE o ACT_CIRCLE */
    if (act == ACT_TRIANGLE || act == ACT_CIRCLE) {
        g_app_state.right_drawer_open = false;
        return true;
    }

    /* ACT_L2: ciclar RepeatMode (OFF -> ALL -> ONE) */
    if (act == ACT_L2) {
        int m = ((int)g_app_state.repeat_mode + 1) % 3;
        g_app_state.repeat_mode = (RepeatMode)m;
        return true;
    }

    /* ACT_SQUARE: quitar pista seleccionada de la cola */
    if (act == ACT_SQUARE) {
        if (g_app_state.queue_count > 0 &&
            s_queue_cursor >= 0 &&
            s_queue_cursor < (int)g_app_state.queue_count) {
            app_state_queue_remove((uint32_t)s_queue_cursor);
            if (s_queue_cursor >= (int)g_app_state.queue_count && s_queue_cursor > 0) {
                s_queue_cursor = (int)g_app_state.queue_count - 1;
            }
        }
        return true;
    }

    /* ACT_SELECT: vaciar cola completa */
    if (act == ACT_SELECT) {
        if (g_app_state.queue_count > 0) {
            app_state_queue_clear();
            s_queue_cursor = 0;
        }
        return true;
    }

    /* Navegacion vertical con D-Pad Up / Down */
    if (act == ACT_UP) {
        if (s_queue_cursor > 0) {
            s_queue_cursor--;
        }
        return true;
    }

    if (act == ACT_DOWN) {
        if (s_queue_cursor + 1 < (int)g_app_state.queue_count) {
            s_queue_cursor++;
        }
        return true;
    }

    /* Reproducir pista seleccionada con ACT_CROSS */
    if (act == ACT_CROSS) {
        if (g_app_state.queue_count > 0 &&
            s_queue_cursor >= 0 &&
            s_queue_cursor < (int)g_app_state.queue_count) {
            AppTrack *t = &g_app_state.queue[s_queue_cursor];
            audio_engine_play_track(t->id, t->title);
            memcpy(&g_app_state.current_track, t, sizeof(AppTrack));
            g_app_state.has_current_track = true;
            g_app_state.queue_index = (uint32_t)s_queue_cursor;
            if (t->cover_url[0]) {
                cover_art_load(t->cover_url, g_app_state.cover_mode);
            }
        }
        return true;
    }

    return true;
}

void ui_queue_render(void)
{
    static UiSpring s_drawer_spring;
    static bool s_drawer_spring_init = false;
    static uint64_t s_last_usec = 0ULL;

    if (!s_drawer_spring_init) {
        ui_spring_init(&s_drawer_spring, 0.0f, 780.0f, 0.95f);
        s_drawer_spring_init = true;
    }

    float dt = ui_anim_dt(&s_last_usec);
    s_queue_elapsed += dt;
    if (!s_queue_list_init) {
        ui_smooth_list_init(&s_queue_list);
        s_queue_list_init = true;
    }

    s_drawer_spring.target = g_app_state.right_drawer_open ? 1.0f : 0.0f;
    ui_spring_step(&s_drawer_spring, dt);
    float s_drawer_t = s_drawer_spring.value;

    if (!g_app_state.right_drawer_open && s_drawer_t <= 0.002f) {
        s_queue_list.initialized = false;
        return;
    }

    float panel_w = 700.0f;
    float panel_h = (float)VIRT_H;
    float panel_x = (float)VIRT_W - panel_w * s_drawer_t;

    /* Semi-transparent scrim over main area with eased alpha */
    uint8_t scrim_a = (uint8_t)(184.0f * s_drawer_t);
    if (panel_x > 0.0f && scrim_a > 0u) {
        gfx_draw_rect(0.0f, 0.0f, panel_x, panel_h, th_color(0x00, 0x00, 0x00, scrim_a));
    }

    /* Right side drawer */
    gfx_draw_rect(panel_x, 0.0f, panel_w, panel_h, TH_MODAL_BG);
    gfx_draw_rect(panel_x, 0.0f, 2.0f, panel_h, TH_BORDER);

    /* Header + Repeat Mode badge on top right */
    const char *rep_lbl = repeat_mode_label(g_app_state.repeat_mode);
    float rep_font = 15.0f;
    int rep_tw = gfx_measure_text(rep_lbl, rep_font);
    float rep_w = (float)rep_tw + 24.0f;
    float rep_h = 30.0f;
    float rep_x = panel_x + panel_w - 28.0f - rep_w;
    float rep_y = 28.0f;
    bool rep_active = (g_app_state.repeat_mode != REPEAT_OFF);

    gfx_draw_text_clipped(panel_x + 28.0f, 32.0f, rep_x - (panel_x + 40.0f),
                          ui_tr(STR_QUEUE_HEADER), UI_FONT_SUBTITLE, TH_TEXT);

    gfx_draw_rect(rep_x, rep_y, rep_w, rep_h, rep_active ? TH_SURFACE_FOCUS : TH_SURFACE_2);
    gfx_draw_rect_outline(rep_x, rep_y, rep_w, rep_h, rep_active ? TH_ACCENT_LT : TH_BORDER, 1.0f);
    float rep_th = gfx_get_text_height(rep_font);
    gfx_draw_text(rep_x + 12.0f, rep_y + (rep_h - rep_th) * 0.5f, rep_lbl, rep_font,
                  rep_active ? TH_ACCENT_LT : TH_TEXT_DIM);

    if (g_app_state.queue_count == 0) {
        gfx_draw_text(panel_x + 28.0f, 68.0f, ui_tr(STR_QUEUE_COUNT_ZERO), UI_FONT_CAPTION, TH_TEXT_DIM);
    } else {
        char cnt_str[64];
        snprintf(cnt_str, sizeof(cnt_str), ui_tr(STR_QUEUE_COUNT_FMT), (unsigned int)g_app_state.queue_count);
        gfx_draw_text(panel_x + 28.0f, 68.0f, cnt_str, UI_FONT_CAPTION, TH_TEXT_DIM);
    }

    gfx_draw_rect(panel_x + 28.0f, 98.0f, panel_w - 56.0f, 1.0f, TH_BORDER);

    float hint_h = 62.0f;
    float hint_y = (float)VIRT_H - hint_h - 14.0f;

    /* Si la cola esta vacia: recuadro estructurado */
    if (g_app_state.queue_count == 0) {
        float box_x = panel_x + 28.0f;
        float box_y = 124.0f;
        float box_w = panel_w - 56.0f;
        gfx_draw_rect(box_x, box_y, box_w, 154.0f, TH_SURFACE_2);
        gfx_draw_rect_outline(box_x, box_y, box_w, 154.0f, TH_BORDER, 1.0f);
        gfx_draw_text_clipped(box_x + 22.0f, box_y + 24.0f, box_w - 44.0f, ui_tr(STR_QUEUE_EMPTY_TITLE), 20.0f, TH_TEXT);
        gfx_draw_text_clipped(box_x + 22.0f, box_y + 64.0f, box_w - 44.0f, ui_tr(STR_QUEUE_EMPTY_SUB1), UI_FONT_CAPTION, TH_TEXT_DIM);
        gfx_draw_text_clipped(box_x + 22.0f, box_y + 96.0f, box_w - 44.0f, ui_tr(STR_QUEUE_EMPTY_SUB2), UI_FONT_CAPTION, TH_TEXT_DIM);
    } else {
        if (s_queue_cursor >= (int)g_app_state.queue_count) {
            s_queue_cursor = (int)g_app_state.queue_count - 1;
        }
        if (s_queue_cursor < 0) {
            s_queue_cursor = 0;
        }

        float row_y0 = 112.0f;
        float row_h = 68.0f;
        float view_h = hint_y - row_y0 - 12.0f;
        float rx = panel_x + 24.0f;
        float rw = panel_w - 48.0f;

        float scroll_y = 0.0f, focus_y = 0.0f;
        ui_smooth_list_step(&s_queue_list, s_queue_cursor, (int)g_app_state.queue_count,
                            row_h, view_h, dt, &scroll_y, &focus_y);

        gfx_push_clip_rect(panel_x + 2.0f, row_y0, panel_w - 4.0f, view_h);

        /* Pass 1: fondos estaticos de cada fila visible */
        for (int i = 0; i < (int)g_app_state.queue_count; i++) {
            float ry = row_y0 + (float)i * row_h - scroll_y;
            if (ry + row_h < row_y0 || ry > row_y0 + view_h) continue;
            bool is_current = (g_app_state.has_current_track && (uint32_t)i == g_app_state.queue_index);
            gfx_draw_rect(rx, ry, rw, row_h - 4.0f, TH_SURFACE);
            if (is_current) {
                gfx_draw_rect(rx, ry, 5.0f, row_h - 4.0f, TH_ACCENT);
            }
            gfx_draw_rect(rx, ry + row_h - 5.0f, rw, 1.0f, TH_BORDER);
        }

        /* Pass 2: cursor flotante suavizado */
        float fy_draw = row_y0 + focus_y;
        gfx_draw_rect(rx, fy_draw, rw, row_h - 4.0f, TH_SURFACE_FOCUS);
        gfx_draw_rect_outline(rx, fy_draw, rw, row_h - 4.0f, TH_BORDER_LT, 2.0f);
        gfx_draw_rect(rx, fy_draw, 6.0f, row_h - 4.0f, TH_ACCENT_LT);

        /* Pass 3: texto de cada fila visible */
        for (int i = 0; i < (int)g_app_state.queue_count; i++) {
            float ry = row_y0 + (float)i * row_h - scroll_y;
            if (ry + row_h < row_y0 || ry > row_y0 + view_h) continue;

            bool is_selected = (i == s_queue_cursor);
            bool is_current = (g_app_state.has_current_track && (uint32_t)i == g_app_state.queue_index);

            uint32_t title_color = is_selected ? TH_TEXT : (is_current ? TH_ACCENT_LT : TH_TEXT);
            uint32_t dim_color = TH_TEXT_DIM;
            uint32_t num_color = is_selected ? TH_ACCENT_LT : (is_current ? TH_ACCENT : TH_TEXT_DIM);

            char num_str[16];
            if (is_current) {
                snprintf(num_str, sizeof(num_str), ">%02u", (unsigned int)(i + 1));
            } else {
                snprintf(num_str, sizeof(num_str), "%02u", (unsigned int)(i + 1));
            }
            float num_h = gfx_get_text_height(UI_FONT_CAPTION);
            gfx_draw_text(rx + 14.0f, ry + (row_h - 4.0f - num_h) * 0.5f, num_str, UI_FONT_CAPTION, num_color);

            const AppTrack *trk = &g_app_state.queue[i];
            const char *title_str = trk->title[0] ? trk->title : ui_tr(STR_UNTITLED);
            const char *artist_str = trk->artist[0] ? trk->artist : ui_tr(STR_UNKNOWN_ARTIST);

            char dur_str[16] = "";
            float dur_w = 0.0f;
            if (trk->duration_sec > 0) {
                snprintf(dur_str, sizeof(dur_str), "%u:%02u",
                         (unsigned int)(trk->duration_sec / 60),
                         (unsigned int)(trk->duration_sec % 60));
                dur_w = (float)gfx_measure_text(dur_str, UI_FONT_CAPTION);
                gfx_draw_text(rx + rw - dur_w - 16.0f, ry + (row_h - 4.0f - num_h) * 0.5f, dur_str, UI_FONT_CAPTION, dim_color);
            }

            float idx_col_w = (float)gfx_measure_text(">99", UI_FONT_CAPTION);
            float text_x = rx + 22.0f + idx_col_w;
            float text_max_w = rw - (text_x - rx) - (dur_w > 0.0f ? dur_w + 32.0f : 20.0f);
            if (text_max_w < 120.0f) text_max_w = 120.0f;

            float title_w = (float)gfx_measure_text(title_str, 20.0f);
            if (is_selected && title_w > text_max_w) {
                float m_off = ui_marquee_offset(title_w, text_max_w, s_queue_elapsed);
                gfx_push_clip_rect(text_x, ry + 4.0f, text_max_w, 32.0f);
                gfx_draw_text(text_x - m_off, ry + 10.0f, title_str, 20.0f, title_color);
                gfx_pop_clip_rect();
            } else {
                gfx_draw_text_clipped(text_x, ry + 10.0f, text_max_w, title_str, 20.0f, title_color);
            }
            gfx_draw_text_clipped(text_x, ry + 37.0f, text_max_w, artist_str, 16.0f, dim_color);
        }

        gfx_pop_clip_rect();
    }

    /* Hint inferior compacto con acciones de reproduccion y edicion de cola */
    gfx_draw_rect(panel_x, hint_y, panel_w, hint_h, TH_SURFACE_2);
    gfx_draw_rect(panel_x, hint_y, panel_w, 1.0f, TH_BORDER);
    float qgsz = 28.0f;
    float qfont = 14.0f;
    float qgap = 16.0f;
    float qhx = panel_x + 20.0f;
    float qhy = hint_y + (hint_h - qgsz) * 0.5f;

    gfx_push_clip_rect(panel_x + 4.0f, hint_y, panel_w - 8.0f, hint_h);
    qhx += ui_draw_glyph_hint(DS3_GLYPH_CROSS,  qhx, qhy, qgsz, ui_tr(STR_QUEUE_HINT_PLAY),   qfont, TH_TEXT, TH_TEXT_DIM) + qgap;
    qhx += ui_draw_glyph_hint(DS3_GLYPH_SQUARE, qhx, qhy, qgsz, ui_tr(STR_QUEUE_HINT_REMOVE), qfont, TH_TEXT, TH_TEXT_DIM) + qgap;
    qhx += ui_draw_glyph_hint(DS3_GLYPH_SELECT, qhx, qhy, qgsz, ui_tr(STR_QUEUE_HINT_CLEAR),  qfont, TH_TEXT, TH_TEXT_DIM) + qgap;
    qhx += ui_draw_glyph_hint(DS3_GLYPH_L2,     qhx, qhy, qgsz, ui_tr(STR_QUEUE_HINT_REPEAT), qfont, TH_TEXT, TH_TEXT_DIM) + qgap;
    ui_draw_glyph_hint(DS3_GLYPH_CIRCLE,        qhx, qhy, qgsz, ui_tr(STR_QUEUE_HINT_CLOSE),  qfont, TH_TEXT, TH_TEXT_DIM);
    gfx_pop_clip_rect();
}
