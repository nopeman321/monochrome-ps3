/*
 * Monochrome PS3 - Home View (Phase 3 Part 1)
 * - Uses independent featured catalog (never overwritten when user searches in SEC_SEARCH)
 * - ACT_SELECT toggles favorite status on focused track with visual star badge
 * - 2D 4-column card grid for TAB_ALBUMS and TAB_ARTISTS
 */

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

#define HOME_GRID_COLS 4

static int          s_lane_cursor = 0;
static int          s_hero_index = 0;
static TopFilterTab s_last_tab = TAB_ALL;

static UiSmoothList s_home_list;
static uint64_t     s_home_last_usec = 0ULL;
static float        s_home_elapsed   = 0.0f;
static float        s_hero_eq[16]    = {0};
static float        s_hero_eq_pk[16] = {0};
static float        s_hero_cover_a   = 0.0f;
static char         s_hero_cover_url[256] = "";

static bool home_is_grid_tab(TopFilterTab tab)
{
    if (tab == TAB_ALBUMS || tab == TAB_ARTISTS) return true;
    uint32_t trk_cnt = g_app_state.featured_track_count ? g_app_state.featured_track_count : g_app_state.track_count;
    uint32_t alb_cnt = g_app_state.featured_album_count ? g_app_state.featured_album_count : g_app_state.album_count;
    if (tab == TAB_ALL && trk_cnt == 0 && alb_cnt > 0 && g_app_state.offline_count == 0) return true;
    return false;
}

void ui_home_init(void)
{
    s_lane_cursor = 0;
    s_hero_index = 0;
    s_last_tab = TAB_ALL;
    ui_smooth_list_init(&s_home_list);
    s_home_last_usec = 0ULL;
    s_home_elapsed = 0.0f;
    s_hero_cover_a = 0.0f;
    s_hero_cover_url[0] = '\0';
}

static void render_hero(int x, int y, int w, int h, const AppTrack *track, float dt)
{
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

    int bw_top = gfx_draw_text(tx, (float)(cy + 2), badge, UI_FONT_MICRO, badge_color);
    if (track && app_state_is_favorite(track->id)) {
        gfx_draw_text(tx + (float)bw_top + 16.0f, (float)(cy + 2), "[ * FAV ]", UI_FONT_MICRO, TH_ACCENT_LT);
    }

    const char *title = (track && track->title[0]) ? track->title : "Monochrome Music";
    const char *artist = (track && track->artist[0]) ? track->artist : ui_tr(STR_HOME_DEFAULT_ARTIST);
    const char *album = (track && track->album[0]) ? track->album : ui_tr(STR_HOME_DEFAULT_ALBUM);

    float title_sz = 28.0f;
    float title_w = (float)gfx_measure_text(title, title_sz);
    if (title_w > max_meta_w) {
        float m_off = ui_marquee_offset(title_w, max_meta_w, s_home_elapsed);
        gfx_push_clip_rect(tx, (float)(cy + 26), max_meta_w, 42.0f);
        gfx_draw_text(tx - m_off, (float)(cy + 30), title, title_sz, TH_TEXT);
        gfx_pop_clip_rect();
    } else {
        gfx_draw_text(tx, (float)(cy + 30), title, title_sz, TH_TEXT);
    }

    gfx_draw_text_clipped(tx, (float)(cy + 70), max_meta_w, artist, 20.0f, TH_TEXT_DIM);
    gfx_draw_text_clipped(tx, (float)(cy + 100), max_meta_w, album, UI_FONT_MICRO, TH_TEXT_MUTED);

    int bx = (int)tx;
    int by = cy + 138;
    int bh = 32;
    float badge_text_h = gfx_get_text_height(UI_FONT_MICRO);
    float badge_ty = (float)by + ((float)bh - badge_text_h) * 0.5f;

    char b1_buf[48];
    char b2_buf[40];
    uint32_t real_sr = audio_engine_get_sample_rate();
    uint8_t  real_bd = audio_engine_get_bit_depth();
    if (real_sr > 0 && real_bd > 0) {
        if (real_sr % 1000 == 0) snprintf(b1_buf, sizeof(b1_buf), "FLAC %u kHz / %u-bit", real_sr / 1000, real_bd);
        else snprintf(b1_buf, sizeof(b1_buf), "FLAC %u.%u kHz / %u-bit", real_sr / 1000, (real_sr % 1000) / 100, real_bd);
        snprintf(b2_buf, sizeof(b2_buf), (real_sr == 48000) ? "BIT-EXACT 48kHz" : "LANCZOS-16 -> 48kHz");
    } else {
        snprintf(b1_buf, sizeof(b1_buf), "FLAC LOSSLESS");
        snprintf(b2_buf, sizeof(b2_buf), "LPCM 48kHz OUT");
    }
    int b1_w = gfx_measure_text(b1_buf, UI_FONT_MICRO) + 28;
    gfx_draw_rect(bx, by, b1_w, bh, TH_SURFACE_2);
    gfx_draw_rect_outline(bx, by, b1_w, bh, TH_BORDER, 1.0f);
    gfx_draw_text((float)(bx + 14), badge_ty, b1_buf, UI_FONT_MICRO, TH_TEXT);

    int b2_x = bx + b1_w + 14;
    int b2_w = gfx_measure_text(b2_buf, UI_FONT_MICRO) + 28;
    gfx_draw_rect(b2_x, by, b2_w, bh, TH_SURFACE_2);
    gfx_draw_rect_outline(b2_x, by, b2_w, bh, TH_BORDER, 1.0f);
    gfx_draw_text((float)(b2_x + 14), badge_ty, b2_buf, UI_FONT_MICRO, TH_TEXT_DIM);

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

static void render_lanes(int x, int y, int w, int h, float dt)
{
    int count = 0;
    const char *heading = NULL;
    TopFilterTab tab = g_app_state.active_top_tab;
    const AppTrack *items = app_state_get_tab_items(tab, &count, &heading);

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

    if (home_is_grid_tab(tab)) {
        float gap_x = 18.0f;
        float gap_y = 18.0f;
        float card_w = ((float)w - gap_x * (float)(HOME_GRID_COLS - 1)) / (float)HOME_GRID_COLS;
        float card_h = 248.0f;
        float row_step = card_h + gap_y;
        float view_h = (float)h;
        if (view_h < card_h) view_h = card_h;

        int total_rows = (count + HOME_GRID_COLS - 1) / HOME_GRID_COLS;
        int cursor_row = s_lane_cursor / HOME_GRID_COLS;
        float scroll_y = 0.0f, focus_y = 0.0f;
        ui_smooth_list_step(&s_home_list, cursor_row, total_rows, row_step, view_h, dt, &scroll_y, &focus_y);

        gfx_push_clip_rect((float)x, (float)y, (float)w, view_h);
        for (int i = 0; i < count; i++) {
            int r = i / HOME_GRID_COLS;
            int c = i % HOME_GRID_COLS;
            float cx_card = (float)x + (float)c * (card_w + gap_x);
            float cy_card = (float)y + (float)r * row_step - scroll_y;
            if (cy_card + card_h < (float)y || cy_card > (float)y + view_h) continue;

            UiComponentState st = UI_COMPONENT_STATE_DEFAULT;
            if (i == s_lane_cursor && g_app_state.focus_zone == ZONE_MAIN_CONTENT) {
                st = (UiComponentState)(st | UI_COMPONENT_STATE_FOCUSED);
            }
            if (tab == TAB_ARTISTS) {
                artist_card_render(cx_card, cy_card, card_w, card_h, &items[i], st);
            } else {
                album_card_render(cx_card, cy_card, card_w, card_h, &items[i], st);
            }
        }
        gfx_pop_clip_rect();
        return;
    }

    float row_h = 74.0f;
    float view_h = (float)h;
    if (view_h < row_h) view_h = row_h;

    float scroll_y = 0.0f, focus_y = 0.0f;
    ui_smooth_list_step(&s_home_list, s_lane_cursor, count, row_h, view_h, dt, &scroll_y, &focus_y);

    gfx_push_clip_rect((float)x, (float)y, (float)w, view_h);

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

    if (g_app_state.focus_zone == ZONE_MAIN_CONTENT) {
        float fy_draw = (float)y + focus_y;
        gfx_draw_rect((float)x, fy_draw, (float)w, row_h - 4.0f, TH_SURFACE_FOCUS);
        gfx_draw_rect_outline((float)x, fy_draw, (float)w, row_h - 4.0f, TH_BORDER_LT, 2.0f);
        gfx_draw_rect((float)x, fy_draw, 6.0f, row_h - 4.0f, TH_ACCENT_LT);
    }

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
        if (t && app_state_is_favorite(t->id)) {
            gfx_draw_rect((float)(x + w - 6), ry + 12.0f, 4.0f, row_h - 28.0f, TH_ACCENT_LT);
        }

        if (t && t->cover_url[0] && i == s_lane_cursor) {
            cover_art_load(t->cover_url, g_app_state.cover_mode);
        }
    }

    gfx_pop_clip_rect();
}

void ui_home_render(void)
{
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

    app_state_capture_featured_if_empty();

    const AppTrack *hero = NULL;
    if (g_app_state.has_current_track) {
        hero = &g_app_state.current_track;
    } else if (g_app_state.recent_count > 0) {
        hero = &g_app_state.recent_tracks[0];
    } else if (g_app_state.featured_track_count > 0) {
        hero = &g_app_state.featured_tracks[s_hero_index % g_app_state.featured_track_count];
    } else if (g_app_state.track_count > 0) {
        hero = &g_app_state.tracks[s_hero_index % g_app_state.track_count];
    } else if (g_app_state.offline_count > 0) {
        hero = &g_app_state.offline_tracks[0];
    }

    int hero_h = 242;
    render_hero(cx, cy, content_w, hero_h, hero, dt);

    int lanes_y = cy + hero_h + 44;
    int lanes_h = (y1 - 54) - lanes_y;
    render_lanes(cx, lanes_y, content_w, lanes_h, dt);

    float hy = (float)(y1 - 44);
    float hx = (float)(x0 + 28);
    hx += ui_draw_glyph_hint(DS3_GLYPH_CROSS, hx, hy, 36.0f, ui_tr(STR_HOME_HINT_PLAY), UI_FONT_MICRO, TH_TEXT, TH_TEXT_DIM) + 24.0f;
    hx += ui_draw_glyph_hint(DS3_GLYPH_SELECT, hx, hy, 36.0f, "FAV", UI_FONT_MICRO, TH_TEXT, TH_TEXT_DIM) + 24.0f;
    ui_draw_ds3_glyph(DS3_GLYPH_L1, hx, hy, 36.0f, 36.0f, TH_TEXT);
    hx += 40.0f;
    hx += ui_draw_glyph_hint(DS3_GLYPH_R1, hx, hy, 36.0f, ui_tr(STR_HOME_HINT_TABS), UI_FONT_MICRO, TH_TEXT, TH_TEXT_DIM) + 24.0f;
    hx += ui_draw_glyph_hint(DS3_GLYPH_SQUARE, hx, hy, 36.0f, ui_tr(STR_HOME_HINT_VIZ), UI_FONT_MICRO, TH_TEXT, TH_TEXT_DIM) + 24.0f;
    ui_draw_glyph_hint(DS3_GLYPH_TRIANGLE, hx, hy, 36.0f, ui_tr(STR_HOME_HINT_QUEUE), UI_FONT_MICRO, TH_TEXT, TH_TEXT_DIM);
}

void ui_home_handle_input(InputAction act)
{
    if (g_app_state.active_top_tab != s_last_tab) {
        s_last_tab = g_app_state.active_top_tab;
        s_lane_cursor = 0;
    }

    TopFilterTab tab = g_app_state.active_top_tab;
    int count = 0;
    const AppTrack *items = app_state_get_tab_items(tab, &count, NULL);
    bool is_grid = home_is_grid_tab(tab);

    switch (act) {
        case ACT_UP:
            if (is_grid) {
                if (s_lane_cursor >= HOME_GRID_COLS) s_lane_cursor -= HOME_GRID_COLS;
            } else if (s_lane_cursor > 0) {
                s_lane_cursor--;
            }
            break;

        case ACT_DOWN:
            if (count > 0) {
                if (is_grid) {
                    if (s_lane_cursor + HOME_GRID_COLS < count) {
                        s_lane_cursor += HOME_GRID_COLS;
                    } else if ((s_lane_cursor / HOME_GRID_COLS) < ((count - 1) / HOME_GRID_COLS)) {
                        s_lane_cursor = count - 1;
                    }
                } else if (s_lane_cursor + 1 < count) {
                    s_lane_cursor++;
                }
            }
            break;

        case ACT_LEFT:
            if (is_grid && (s_lane_cursor % HOME_GRID_COLS) > 0) {
                s_lane_cursor--;
            } else {
                app_state_set_focus_zone(ZONE_LEFT_RAIL);
                g_app_state.left_rail_expanded = true;
            }
            break;

        case ACT_RIGHT:
            if (is_grid && count > 0 &&
                (s_lane_cursor % HOME_GRID_COLS) < (HOME_GRID_COLS - 1) &&
                s_lane_cursor + 1 < count) {
                s_lane_cursor++;
            }
            break;

        case ACT_SELECT:
            if (!is_grid && tab != TAB_PLAYLISTS && count > 0 &&
                s_lane_cursor >= 0 && s_lane_cursor < count) {
                app_state_toggle_favorite(&items[s_lane_cursor]);
            }
            break;

        case ACT_CROSS: {
            if (count > 0 && s_lane_cursor >= 0 && s_lane_cursor < count) {
                const AppTrack *t = &items[s_lane_cursor];
                if (tab == TAB_ALBUMS || (is_grid && tab == TAB_ALL)) {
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
                        app_state_queue_play_or_push(t);
                        app_state_add_recent_track(t);
                        if (t->cover_url[0]) cover_art_load(t->cover_url, g_app_state.cover_mode);
                    }
                }
            }
            break;
        }
        default:
            break;
    }
}
