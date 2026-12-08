#include "ui_library.h"
#include <stdio.h>
#include <string.h>

#include "monochrome.h"
#include "app_state.h"
#include "gfx_engine.h"
#include "ui_theme.h"
#include "ui_anim.h"
#include "ui_components.h"
#include "ui_i18n.h"
#include "ui_shell.h"
#include "ui_search.h"
#include "audio_engine.h"
#include "cover_art.h"

static int s_cursor = 0;
static TopFilterTab s_last_tab = TAB_ALL;
static MainSection s_last_section = SEC_LIBRARY;
static UiSmoothList s_lib_list;
static uint64_t     s_lib_last_usec = 0ULL;
static float        s_lib_elapsed   = 0.0f;

void ui_library_init(void) {
    s_cursor = 0;
    s_last_tab = TAB_ALL;
    s_last_section = SEC_LIBRARY;
    ui_smooth_list_init(&s_lib_list);
    s_lib_last_usec = 0ULL;
    s_lib_elapsed = 0.0f;
}

static void render_lib_footer(int x0, int y1, bool open_play) {
    float fy = (float)(y1 - 44);
    float fx = (float)(x0 + 28);
    float fty = fy + (36.0f - gfx_get_text_height(UI_FONT_MICRO)) * 0.5f;
    fx += (float)gfx_draw_text(fx, fty, ui_tr(STR_HINT_NAVIGATE), UI_FONT_MICRO, TH_TEXT_DIM) + 28.0f;
    fx += ui_draw_glyph_hint(DS3_GLYPH_CROSS, fx, fy, 36.0f,
                             ui_tr(open_play ? STR_HINT_OPEN_PLAY : STR_HINT_PLAY),
                             UI_FONT_MICRO, TH_TEXT, TH_TEXT_DIM) + 28.0f;
    ui_draw_ds3_glyph(DS3_GLYPH_L1, fx, fy, 36.0f, 36.0f, TH_TEXT);
    fx += 40.0f;
    ui_draw_glyph_hint(DS3_GLYPH_R1, fx, fy, 36.0f, ui_tr(STR_HINT_TABS), UI_FONT_MICRO, TH_TEXT, TH_TEXT_DIM);
}

static void render_smooth_track_list(int cx, int cy, int content_w, int view_h,
                                     const AppTrack *items, int count, float dt) {
    if (s_cursor >= count) s_cursor = count - 1;
    if (s_cursor < 0) s_cursor = 0;

    float row_h = 74.0f;
    float scroll_y = 0.0f, focus_y = 0.0f;
    ui_smooth_list_step(&s_lib_list, s_cursor, count, row_h, (float)view_h, dt, &scroll_y, &focus_y);

    gfx_set_clip_rect((float)cx, (float)cy, (float)content_w, (float)view_h);

    for (int i = 0; i < count; i++) {
        float ry = (float)cy + (float)i * row_h - scroll_y;
        if (ry + row_h < (float)cy || ry > (float)(cy + view_h)) continue;
        const AppTrack *t = &items[i];
        bool is_playing = (g_app_state.has_current_track && strcmp(t->id, g_app_state.current_track.id) == 0);
        gfx_draw_rect((float)cx, ry, (float)content_w, row_h - 4.0f, TH_SURFACE);
        if (is_playing) gfx_draw_rect((float)cx, ry, 5.0f, row_h - 4.0f, TH_ACCENT);
        gfx_draw_rect((float)cx, ry + row_h - 5.0f, (float)content_w, 1.0f, TH_BORDER);
    }

    if (g_app_state.focus_zone == ZONE_MAIN_CONTENT) {
        float fy_draw = (float)cy + focus_y;
        gfx_draw_rect((float)cx, fy_draw, (float)content_w, row_h - 4.0f, TH_SURFACE_FOCUS);
        gfx_draw_rect_outline((float)cx, fy_draw, (float)content_w, row_h - 4.0f, TH_BORDER_LT, 2.0f);
        gfx_draw_rect((float)cx, fy_draw, 6.0f, row_h - 4.0f, TH_ACCENT_LT);
    }

    for (int i = 0; i < count; i++) {
        float ry = (float)cy + (float)i * row_h - scroll_y;
        if (ry + row_h < (float)cy || ry > (float)(cy + view_h)) continue;
        const AppTrack *t = &items[i];
        UiComponentState st = UI_COMPONENT_STATE_DEFAULT;
        if (i == s_cursor && g_app_state.focus_zone == ZONE_MAIN_CONTENT) {
            st = (UiComponentState)(st | UI_COMPONENT_STATE_FOCUSED);
        }
        if (g_app_state.has_current_track && strcmp(t->id, g_app_state.current_track.id) == 0) {
            st = (UiComponentState)(st | UI_COMPONENT_STATE_PLAYING);
        }
        track_row_render_ex((float)cx, ry, (float)content_w, row_h, (uint32_t)(i + 1), t, st, false, s_lib_elapsed);
        if (t->cover_url[0] && i == s_cursor) {
            cover_art_load(t->cover_url, g_app_state.cover_mode);
        }
    }

    gfx_clear_clip_rect();
}

void ui_library_render(void) {
    float dt = ui_anim_dt(&s_lib_last_usec);
    s_lib_elapsed += dt;

    if (g_app_state.active_top_tab != s_last_tab || g_app_state.active_section != s_last_section) {
        s_last_tab = g_app_state.active_top_tab;
        s_last_section = g_app_state.active_section;
        s_cursor = 0;
        s_lib_list.initialized = false;
    }

    int x0, y0, x1, y1;
    shell_get_main_area(&x0, &y0, &x1, &y1);
    float tox = 0.0f, toy = 0.0f;
    shell_get_transition_offset(&tox, &toy);

    int mw = x1 - x0;
    int cx = x0 + 28 + (int)tox;
    int cy = y0 + 18 + (int)toy;
    int content_w = mw - 56;
    int list_bot = y1 - 54;

    if (g_app_state.active_section == SEC_LIBRARY) {
        int count = 0;
        const char *heading = NULL;
        const AppTrack *items = app_state_get_tab_items(g_app_state.active_top_tab, &count, &heading);

        char sec_title[96];
        snprintf(sec_title, sizeof(sec_title), "%s %s", ui_tr(STR_LIB_HEADER_PREFIX), heading ? heading : "");
        gfx_draw_text((float)cx, (float)cy, sec_title, UI_FONT_SUBTITLE, TH_TEXT);
        cy += 38;

        if (count <= 0) {
            gfx_draw_rect(cx, cy, content_w, 132, TH_SURFACE);
            gfx_draw_rect_outline(cx, cy, content_w, 132, TH_BORDER, 1.0f);
            gfx_draw_text((float)(cx + 24), (float)(cy + 24), ui_tr(STR_LIB_EMPTY_TITLE), UI_FONT_BODY, TH_TEXT);
            float hx = (float)(cx + 24);
            float gy = (float)(cy + 68);
            float ty = gy + (36.0f - gfx_get_text_height(UI_FONT_CAPTION)) * 0.5f;
            hx += (float)gfx_draw_text(hx, ty, ui_tr(STR_LIB_EMPTY_SUB), UI_FONT_CAPTION, TH_TEXT_DIM) + 12.0f;
            ui_draw_ds3_glyph(DS3_GLYPH_L1, hx, gy, 36.0f, 36.0f, TH_TEXT);
            ui_draw_ds3_glyph(DS3_GLYPH_R1, hx + 40.0f, gy, 36.0f, 36.0f, TH_TEXT);
            render_lib_footer(x0, y1, true);
            return;
        }

        render_smooth_track_list(cx, cy, content_w, list_bot - cy, items, count, dt);
        render_lib_footer(x0, y1, true);
    } else if (g_app_state.active_section == SEC_PLAYLISTS) {
        gfx_draw_text((float)cx, (float)cy, ui_tr(STR_PLAYLISTS_HEADER), UI_FONT_SUBTITLE, TH_TEXT);
        cy += 38;

        int count = (int)g_app_state.playlist_count;
        if (count <= 0) {
            gfx_draw_rect(cx, cy, content_w, 126, TH_SURFACE);
            gfx_draw_rect_outline(cx, cy, content_w, 126, TH_BORDER, 1.0f);
            gfx_draw_text((float)(cx + 24), (float)(cy + 28), ui_tr(STR_PLAYLISTS_EMPTY_TITLE), UI_FONT_BODY, TH_TEXT);
            gfx_draw_text((float)(cx + 24), (float)(cy + 68), ui_tr(STR_PLAYLISTS_EMPTY_SUB), UI_FONT_CAPTION, TH_TEXT_DIM);
            return;
        }

        render_smooth_track_list(cx, cy, content_w, list_bot - cy, g_app_state.playlists, count, dt);
        render_lib_footer(x0, y1, false);
    } else if (g_app_state.active_section == SEC_INSTANCES) {
        gfx_draw_text((float)cx, (float)cy, ui_tr(STR_INSTANCES_HEADER), UI_FONT_SUBTITLE, TH_TEXT);
        cy += 38;
        gfx_draw_rect(cx, cy, content_w, 126, TH_SURFACE);
        gfx_draw_rect_outline(cx, cy, content_w, 126, TH_BORDER, 1.0f);
        float pulse = 0.55f + 0.45f * ui_sin_lut(s_lib_elapsed * 3.5f);
        gfx_draw_rect((float)(cx + 24), (float)(cy + 34), 10.0f, 10.0f,
                      ui_color_lerp(TH_TEXT_DIM, TH_ACCENT_LT, pulse));
        gfx_draw_text((float)(cx + 44), (float)(cy + 28), ui_tr(STR_INSTANCES_ACTIVE), UI_FONT_BODY, TH_TEXT);
        gfx_draw_text((float)(cx + 44), (float)(cy + 68), ui_tr(STR_INSTANCES_NODE_DESC), UI_FONT_CAPTION, TH_TEXT_DIM);
    }
}

void ui_library_handle_input(InputAction act) {
    if (g_app_state.active_top_tab != s_last_tab || g_app_state.active_section != s_last_section) {
        s_last_tab = g_app_state.active_top_tab;
        s_last_section = g_app_state.active_section;
        s_cursor = 0;
    }

    int count = 0;
    const AppTrack *items = NULL;
    if (g_app_state.active_section == SEC_LIBRARY) {
        items = app_state_get_tab_items(g_app_state.active_top_tab, &count, NULL);
    } else if (g_app_state.active_section == SEC_PLAYLISTS) {
        items = g_app_state.playlists;
        count = (int)g_app_state.playlist_count;
    }

    switch (act) {
        case ACT_UP:
            if (s_cursor > 0) s_cursor--;
            break;
        case ACT_DOWN:
            if (count > 0 && s_cursor + 1 < count) s_cursor++;
            break;
        case ACT_CROSS: {
            if (items && count > 0 && s_cursor >= 0 && s_cursor < count) {
                const AppTrack *t = &items[s_cursor];
                if (g_app_state.active_section == SEC_PLAYLISTS) {
                    ui_search_open_playlist(t->title);
                } else {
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
            }
            break;
        }
        default: break;
    }
}
