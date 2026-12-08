#include "ui_home.h"
#include <stdio.h>
#include <string.h>
#include <ctype.h>

#include "monochrome.h"
#include "app_state.h"
#include "gfx_engine.h"
#include "ui_theme.h"
#include "ui_anim.h"
#include "ui_components.h"
#include "ui_i18n.h"
#include "ui_shell.h"
#include "ui_search.h"
#include "cover_art.h"
#include "audio_engine.h"

static int s_lane_cursor = 0;
static int s_hero_index = 0;
static TopFilterTab s_last_tab = TAB_ALL;

static UiSmoothList s_home_list;
static uint64_t     s_home_last_usec = 0ULL;
static float        s_home_elapsed   = 0.0f;
static float        s_hero_eq[16]    = {0};
static float        s_hero_eq_pk[16] = {0};
static float        s_hero_cover_a   = 0.0f;
static char         s_hero_cover_url[256] = "";

void ui_home_init(void) {
    s_lane_cursor = 0;
    s_hero_index = 0;
    s_last_tab = TAB_ALL;
    ui_smooth_list_init(&s_home_list);
    s_home_last_usec = 0ULL;
    s_home_elapsed = 0.0f;
    s_hero_cover_a = 0.0f;
    s_hero_cover_url[0] = '\0';
}

static void render_hero(int x, int y, int w, int h, const AppTrack *track, float dt) {
    gfx_draw_rect(x, y, w, h, TH_SURFACE);
    gfx_draw_rect_outline(x, y, w, h, TH_BORDER, 1.0f);
    gfx_draw_text((float)(x + 24), (float)(y + 12), ui_tr(STR_HOME_FEATURED), UI_FONT_MICRO, TH_TEXT_DIM);

    int cx = x + 24;
    int cy = y + 40;
    int csize = 178;

    const char *cur_url = (track && track->cover_url[0]) ? track->cover_url : "";
    if (strcmp(s_hero_cover_url, cur_url) != 0) {
        strncpy(s_hero_cover_url, cur_url, sizeof(s_hero_cover_url) - 1);
        s_hero_cover_url[sizeof(s_hero_cover_url) - 1] = '\0';
        s_hero_cover_a = 0.0f;
    }

    if (cur_url[0]) {
        GfxTexture tex;
        if (cover_art_get_texture(cur_url, &tex) && tex.uploaded) {
            s_hero_cover_a = ui_anim_exp_lerp(s_hero_cover_a, 1.0f, 10.0f, dt, 0.01f);
            gfx_draw_sprite(&tex, (float)cx, (float)cy, (float)csize, (float)csize,
                            0, 0, 1, 1, ui_color_scale_alpha(0xFFFFFFFFu, s_hero_cover_a));
            gfx_draw_rect_outline(cx, cy, csize, csize, TH_BORDER_LT, 1.0f);
        } else {
            s_hero_cover_a = 0.0f;
            gfx_draw_rect(cx, cy, csize, csize, TH_SURFACE_2);
            gfx_draw_rect_outline(cx, cy, csize, csize, TH_BORDER, 1.0f);
            char init[4] = {0};
            init[0] = track->title[0] ? (char)toupper((unsigned char)track->title[0]) : '?';
            int iw = gfx_measure_text(init, UI_FONT_HERO);
            float ih = gfx_get_text_height(UI_FONT_HERO);
            gfx_draw_text((float)cx + ((float)csize - (float)iw) * 0.5f,
                          (float)cy + ((float)csize - ih) * 0.5f, init, UI_FONT_HERO, TH_TEXT_DIM);
            cover_art_load(cur_url, g_app_state.cover_mode);
        }
    } else {
        s_hero_cover_a = 0.0f;
        gfx_draw_rect(cx, cy, csize, csize, TH_SURFACE_2);
        gfx_draw_rect_outline(cx, cy, csize, csize, TH_BORDER, 1.0f);
        int iw = gfx_measure_text("MC", UI_FONT_HERO);
        float ih = gfx_get_text_height(UI_FONT_HERO);
        gfx_draw_text((float)cx + ((float)csize - (float)iw) * 0.5f,
                      (float)cy + ((float)csize - ih) * 0.5f, "MC", UI_FONT_HERO, TH_TEXT_DIM);
    }

    bool is_playing = audio_engine_is_playing();
    const char *badge = is_playing ? ui_tr(STR_HOME_BADGE_PLAYING) : ui_tr(STR_HOME_BADGE_READY);
    float badge_pulse = is_playing ? (0.70f + 0.30f * ui_sin_lut(s_home_elapsed * 4.0f)) : 1.0f;
    uint32_t badge_color = is_playing ? ui_color_lerp(TH_TEXT, TH_ACCENT_LT, badge_pulse) : TH_TEXT_DIM;
    float tx = (float)(cx + csize + 28);
    float max_meta_w = (float)(x + w - 24) - tx;
    if (max_meta_w < 160.0f) max_meta_w = 160.0f;

    gfx_draw_text(tx, (float)(cy + 2), badge, UI_FONT_MICRO, badge_color);

    const char *title = (track && track->title[0]) ? track->title : "Monochrome Music";
    const char *artist = (track && track->artist[0]) ? track->artist : ui_tr(STR_HOME_DEFAULT_ARTIST);
    const char *album = (track && track->album[0]) ? track->album : ui_tr(STR_HOME_DEFAULT_ALBUM);

    float title_sz = 28.0f;
    float title_w = (float)gfx_measure_text(title, title_sz);
    if (title_w > max_meta_w) {
        float m_off = ui_marquee_offset(title_w, max_meta_w, s_home_elapsed);
        gfx_set_clip_rect(tx, (float)(cy + 26), max_meta_w, 42.0f);
        gfx_draw_text(tx - m_off, (float)(cy + 30), title, title_sz, TH_TEXT);
        gfx_clear_clip_rect();
    } else {
        gfx_draw_text(tx, (float)(cy + 30), title, title_sz, TH_TEXT);
    }

    gfx_draw_text_clipped(tx, (float)(cy + 70), max_meta_w, artist, 20.0f, TH_TEXT_DIM);
    gfx_draw_text_clipped(tx, (float)(cy + 100), max_meta_w, album, UI_FONT_MICRO, TH_TEXT_MUTED);

    /* Badges tecnicos medidos dinamicamente con gfx_measure_text */
    int bx = (int)tx;
    int by = cy + 138;
    int bh = 32;
    float badge_text_h = gfx_get_text_height(UI_FONT_MICRO);
    float badge_ty = (float)by + ((float)bh - badge_text_h) * 0.5f;

    const char *b1_txt = "FLAC 48kHz / 24-bit";
    int b1_w = gfx_measure_text(b1_txt, UI_FONT_MICRO) + 28;
    gfx_draw_rect(bx, by, b1_w, bh, TH_SURFACE_2);
    gfx_draw_rect_outline(bx, by, b1_w, bh, TH_BORDER, 1.0f);
    gfx_draw_text((float)(bx + 14), badge_ty, b1_txt, UI_FONT_MICRO, TH_TEXT);

    const char *b2_txt = "BIT-PERFECT";
    int b2_x = bx + b1_w + 14;
    int b2_w = gfx_measure_text(b2_txt, UI_FONT_MICRO) + 28;
    gfx_draw_rect(b2_x, by, b2_w, bh, TH_SURFACE_2);
    gfx_draw_rect_outline(b2_x, by, b2_w, bh, TH_BORDER, 1.0f);
    gfx_draw_text((float)(b2_x + 14), badge_ty, b2_txt, UI_FONT_MICRO, TH_TEXT_DIM);

    /* Mini barras reactivas suavizadas en el Hero */
    int spec_box_x = b2_x + b2_w + 14;
    int spec_box_w = 136;
    if (spec_box_x + spec_box_w <= x + w - 20) {
        gfx_draw_rect(spec_box_x, by, spec_box_w, bh, TH_SURFACE_2);
        gfx_draw_rect_outline(spec_box_x, by, spec_box_w, bh, TH_BORDER, 1.0f);

        float raw_vis[16] = {0.0f};
        if (is_playing) {
            audio_engine_get_vis(raw_vis, 16);
        }

        int spec_x = spec_box_x + 12;
        int spec_y = by + 5;
        int spec_max_h = 22;
        for (int b = 0; b < 16; b++) {
            float target = is_playing ? raw_vis[b] : 0.0f;
            if (target > 1.0f) target = 1.0f;
            if (target < 0.0f) target = 0.0f;

            float spd = (target > s_hero_eq[b]) ? 26.0f : 9.0f;
            s_hero_eq[b] = ui_anim_exp_lerp(s_hero_eq[b], target, spd, dt, 0.004f);
            if (s_hero_eq[b] > s_hero_eq_pk[b]) {
                s_hero_eq_pk[b] = s_hero_eq[b];
            } else {
                s_hero_eq_pk[b] -= 0.45f * dt;
                if (s_hero_eq_pk[b] < s_hero_eq[b]) s_hero_eq_pk[b] = s_hero_eq[b];
            }

            int bar_h = (int)(s_hero_eq[b] * (float)(spec_max_h - 3)) + 2;
            if (bar_h > spec_max_h) bar_h = spec_max_h;
            if (bar_h < 2) bar_h = 2;

            uint32_t bar_col = is_playing ? TH_ACCENT : TH_TEXT_MUTED;
            gfx_draw_rect(spec_x + b * 7, spec_y + (spec_max_h - bar_h), 5, bar_h, bar_col);
            if (is_playing && s_hero_eq_pk[b] > 0.04f) {
                int pky = spec_y + spec_max_h - (int)(s_hero_eq_pk[b] * (float)(spec_max_h - 3)) - 2;
                if (pky < spec_y) pky = spec_y;
                gfx_draw_rect(spec_x + b * 7, pky, 5, 2, TH_ACCENT_LT);
            }
        }
    }
}

static void render_lanes(int x, int y, int w, int h, float dt) {
    int count = 0;
    const char *heading = NULL;
    const AppTrack *items = app_state_get_tab_items(g_app_state.active_top_tab, &count, &heading);

    if (count <= 0) {
        gfx_draw_rect(x, y, w, 132, TH_SURFACE);
        gfx_draw_rect_outline(x, y, w, 132, TH_BORDER, 1.0f);
        gfx_draw_text((float)(x + 24), (float)(y + 24), ui_tr(STR_HOME_EMPTY_TITLE), UI_FONT_BODY, TH_TEXT);
        float hx = (float)(x + 24);
        float gy = (float)(y + 68);
        float ty = gy + (36.0f - gfx_get_text_height(UI_FONT_CAPTION)) * 0.5f;
        hx += (float)gfx_draw_text(hx, ty, ui_tr(STR_HOME_EMPTY_SUB_PREFIX), UI_FONT_CAPTION, TH_TEXT_DIM) + 10.0f;
        ui_draw_ds3_glyph(DS3_GLYPH_L1, hx, gy, 36.0f, 36.0f, TH_TEXT);
        hx += 40.0f;
        ui_draw_ds3_glyph(DS3_GLYPH_R1, hx, gy, 36.0f, 36.0f, TH_TEXT);
        hx += 48.0f;
        gfx_draw_text(hx, ty, ui_tr(STR_HOME_EMPTY_SUB_MID), UI_FONT_CAPTION, TH_TEXT_DIM);
        return;
    }

    if (s_lane_cursor >= count) s_lane_cursor = count - 1;
    if (s_lane_cursor < 0) s_lane_cursor = 0;

    gfx_draw_text((float)x, (float)(y - 34), heading ? heading : ui_tr(STR_HEADING_TRACKS), UI_FONT_SUBTITLE, TH_TEXT);

    float row_h = 74.0f;
    float view_h = (float)h;
    if (view_h < row_h) view_h = row_h;

    float scroll_y = 0.0f, focus_y = 0.0f;
    ui_smooth_list_step(&s_home_list, s_lane_cursor, count, row_h, view_h, dt, &scroll_y, &focus_y);

    gfx_set_clip_rect((float)x, (float)y, (float)w, view_h);

    /* Pass 1: fondos estaticos de cada fila visible */
    for (int i = 0; i < count; i++) {
        float ry = (float)y + (float)i * row_h - scroll_y;
        if (ry + row_h < (float)y || ry > (float)y + view_h) continue;
        const AppTrack *t = &items[i];
        bool is_playing = (g_app_state.has_current_track && t && strcmp(t->id, g_app_state.current_track.id) == 0);
        gfx_draw_rect((float)x, ry, (float)w, row_h - 4.0f, TH_SURFACE);
        if (is_playing) {
            gfx_draw_rect((float)x, ry, 5.0f, row_h - 4.0f, TH_ACCENT);
        }
        gfx_draw_rect((float)x, ry + row_h - 5.0f, (float)w, 1.0f, TH_BORDER);
    }

    /* Pass 2: cursor flotante suavizado (cuando el foco esta en contenido) */
    if (g_app_state.focus_zone == ZONE_MAIN_CONTENT) {
        float fy_draw = (float)y + focus_y;
        gfx_draw_rect((float)x, fy_draw, (float)w, row_h - 4.0f, TH_SURFACE_FOCUS);
        gfx_draw_rect_outline((float)x, fy_draw, (float)w, row_h - 4.0f, TH_BORDER_LT, 2.0f);
        gfx_draw_rect((float)x, fy_draw, 6.0f, row_h - 4.0f, TH_ACCENT_LT);
    }

    /* Pass 3: texto de filas visibles */
    for (int i = 0; i < count; i++) {
        float ry = (float)y + (float)i * row_h - scroll_y;
        if (ry + row_h < (float)y || ry > (float)y + view_h) continue;
        const AppTrack *t = &items[i];

        UiComponentState st = UI_COMPONENT_STATE_DEFAULT;
        if (i == s_lane_cursor && g_app_state.focus_zone == ZONE_MAIN_CONTENT) {
            st = (UiComponentState)(st | UI_COMPONENT_STATE_FOCUSED);
        }
        if (g_app_state.has_current_track && t && strcmp(t->id, g_app_state.current_track.id) == 0) {
            st = (UiComponentState)(st | UI_COMPONENT_STATE_PLAYING);
        }

        track_row_render_ex((float)x, ry, (float)w, row_h, (uint32_t)(i + 1), t, st, false, s_home_elapsed);

        if (t && t->cover_url[0] && i == s_lane_cursor) {
            cover_art_load(t->cover_url, g_app_state.cover_mode);
        }
    }

    gfx_clear_clip_rect();
}

void ui_home_render(void) {
    float dt = ui_anim_dt(&s_home_last_usec);
    s_home_elapsed += dt;

    if (g_app_state.active_top_tab != s_last_tab) {
        s_last_tab = g_app_state.active_top_tab;
        s_lane_cursor = 0;
        s_home_list.initialized = false;
    }

    int x0, y0, x1, y1;
    shell_get_main_area(&x0, &y0, &x1, &y1);
    float tox = 0.0f, toy = 0.0f;
    shell_get_transition_offset(&tox, &toy);

    int mw = x1 - x0;
    int cx = x0 + 28 + (int)tox;
    int cy = y0 + 16 + (int)toy;
    int content_w = mw - 56;

    const AppTrack *hero = NULL;
    if (g_app_state.has_current_track) {
        hero = &g_app_state.current_track;
    } else if (g_app_state.track_count > 0) {
        hero = &g_app_state.tracks[s_hero_index % g_app_state.track_count];
    } else if (g_app_state.album_count > 0) {
        hero = &g_app_state.albums[s_hero_index % g_app_state.album_count];
    }

    int hero_h = 242;
    render_hero(cx, cy, content_w, hero_h, hero, dt);

    int lanes_y = cy + hero_h + 44;
    int lanes_h = (y1 - 54) - lanes_y;
    render_lanes(cx, lanes_y, content_w, lanes_h, dt);

    float hy = (float)(y1 - 44);
    float hx = (float)(x0 + 28);
    hx += ui_draw_glyph_hint(DS3_GLYPH_CROSS, hx, hy, 36.0f, ui_tr(STR_HOME_HINT_PLAY), UI_FONT_MICRO, TH_TEXT, TH_TEXT_DIM) + 28.0f;
    ui_draw_ds3_glyph(DS3_GLYPH_L1, hx, hy, 36.0f, 36.0f, TH_TEXT);
    hx += 40.0f;
    hx += ui_draw_glyph_hint(DS3_GLYPH_R1, hx, hy, 36.0f, ui_tr(STR_HOME_HINT_TABS), UI_FONT_MICRO, TH_TEXT, TH_TEXT_DIM) + 28.0f;
    hx += ui_draw_glyph_hint(DS3_GLYPH_SQUARE, hx, hy, 36.0f, ui_tr(STR_HOME_HINT_VIZ), UI_FONT_MICRO, TH_TEXT, TH_TEXT_DIM) + 28.0f;
    ui_draw_glyph_hint(DS3_GLYPH_TRIANGLE, hx, hy, 36.0f, ui_tr(STR_HOME_HINT_QUEUE), UI_FONT_MICRO, TH_TEXT, TH_TEXT_DIM);
}

void ui_home_handle_input(InputAction act) {
    if (g_app_state.active_top_tab != s_last_tab) {
        s_last_tab = g_app_state.active_top_tab;
        s_lane_cursor = 0;
    }

    int count = 0;
    const AppTrack *items = app_state_get_tab_items(g_app_state.active_top_tab, &count, NULL);

    switch (act) {
        case ACT_UP:
            if (s_lane_cursor > 0) s_lane_cursor--;
            break;
        case ACT_DOWN:
            if (count > 0 && s_lane_cursor + 1 < count) s_lane_cursor++;
            break;
        case ACT_L2:
            if (s_lane_cursor >= 5) s_lane_cursor -= 5;
            else s_lane_cursor = 0;
            break;
        case ACT_R2:
            if (count > 0) {
                if (s_lane_cursor + 5 < count) s_lane_cursor += 5;
                else s_lane_cursor = count - 1;
            }
            break;
        case ACT_CROSS: {
            if (count > 0 && s_lane_cursor >= 0 && s_lane_cursor < count) {
                const AppTrack *t = &items[s_lane_cursor];
                TopFilterTab tab = g_app_state.active_top_tab;
                if (tab == TAB_ALBUMS || (tab == TAB_ALL && g_app_state.track_count == 0)) {
                    ui_search_open_album(t->id, t->title);
                } else if (tab == TAB_ARTISTS) {
                    ui_search_open_artist(t->id, t->title);
                } else if (tab == TAB_PLAYLISTS) {
                    ui_search_open_playlist(t->title);
                } else {
                    if (g_app_state.has_current_track && strcmp(g_app_state.current_track.id, t->id) == 0) {
                        if (audio_engine_is_playing()) audio_engine_pause();
                        else audio_engine_resume();
                    } else {
                        audio_engine_play_track(t->id, t->title);
                        memcpy(&g_app_state.current_track, t, sizeof(AppTrack));
                        g_app_state.has_current_track = true;
                        app_state_add_recent(t->id, t->title);
                        app_state_queue_push(t);
                        if (t->cover_url[0]) cover_art_load(t->cover_url, g_app_state.cover_mode);
                    }
                }
            }
            break;
        }
        default: break;
    }
}
