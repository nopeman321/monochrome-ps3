#include "ui_library.h"
#include <stdio.h>
#include <string.h>

#include "monochrome.h"
#include "app_state.h"
#include "gfx_engine.h"
#include "ui_theme.h"
#include "ui_components.h"
#include "ui_i18n.h"
#include "ui_shell.h"
#include "ui_search.h"
#include "audio_engine.h"
#include "cover_art.h"

static int s_cursor = 0;
static TopFilterTab s_last_tab = TAB_ALL;
static MainSection s_last_section = SEC_LIBRARY;

void ui_library_init(void) {
    s_cursor = 0;
    s_last_tab = TAB_ALL;
    s_last_section = SEC_LIBRARY;
}

void ui_library_render(void) {
    if (g_app_state.active_top_tab != s_last_tab || g_app_state.active_section != s_last_section) {
        s_last_tab = g_app_state.active_top_tab;
        s_last_section = g_app_state.active_section;
        s_cursor = 0;
    }

    int x0, y0, x1, y1;
    shell_get_main_area(&x0, &y0, &x1, &y1);
    int mw = x1 - x0;
    int mh = y1 - y0;
    (void)mh;
    int cx = x0 + 24;
    int cy = y0 + 16;
    int content_w = mw - 48;

    if (g_app_state.active_section == SEC_LIBRARY) {
        int count = 0;
        const char *heading = NULL;
        const AppTrack *items = app_state_get_tab_items(g_app_state.active_top_tab, &count, &heading);

        char sec_title[96];
        snprintf(sec_title, sizeof(sec_title), "%s %s", ui_tr(STR_LIB_HEADER_PREFIX), heading ? heading : "");
        gfx_draw_text(cx, cy, sec_title, 15.0f, TH_TEXT);
        cy += 28;

        if (count <= 0) {
            gfx_draw_rect(cx, cy, content_w, 116, TH_SURFACE);
            gfx_draw_rect_outline(cx, cy, content_w, 116, TH_BORDER, 1.0f);
            gfx_draw_text(cx + 24, cy + 28, ui_tr(STR_LIB_EMPTY_TITLE), 15.0f, TH_TEXT);
            float hx = (float)(cx + 24);
            float gy = (float)(cy + 56);
            float ty = gy + (36.0f - 13.0f * gfx_get_font_scale()) * 0.5f;
            hx += (float)gfx_draw_text(hx, ty, ui_tr(STR_LIB_EMPTY_SUB), 13.0f, TH_TEXT_DIM) + 10.0f;
            ui_draw_ds3_glyph(DS3_GLYPH_L1, hx, gy, 36.0f, 36.0f, TH_TEXT);
            ui_draw_ds3_glyph(DS3_GLYPH_R1, hx + 40.0f, gy, 36.0f, 36.0f, TH_TEXT);

            float fy = (float)(y1 - 42);
            float fx = (float)cx;
            float fty = fy + (36.0f - 12.0f * gfx_get_font_scale()) * 0.5f;
            fx += (float)gfx_draw_text(fx, fty, ui_tr(STR_HINT_NAVIGATE), 12.0f, TH_TEXT_DIM) + 26.0f;
            fx += ui_draw_glyph_hint(DS3_GLYPH_CROSS, fx, fy, 36.0f, ui_tr(STR_HINT_OPEN_PLAY), 12.0f, TH_TEXT, TH_TEXT_DIM) + 26.0f;
            ui_draw_ds3_glyph(DS3_GLYPH_L1, fx, fy, 36.0f, 36.0f, TH_TEXT);
            fx += 40.0f;
            ui_draw_glyph_hint(DS3_GLYPH_R1, fx, fy, 36.0f, ui_tr(STR_HINT_TABS), 12.0f, TH_TEXT, TH_TEXT_DIM);
            return;
        }

        if (s_cursor >= count) s_cursor = count - 1;
        if (s_cursor < 0) s_cursor = 0;

        int row_h = 50;
        int visible = 10;
        int start = 0;
        if (s_cursor >= visible) start = s_cursor - visible + 1;
        if (start + visible > count) start = count - visible;
        if (start < 0) start = 0;

        for (int i = 0; i < visible && (start + i) < count; i++) {
            int idx = start + i;
            const AppTrack *t = &items[idx];
            UiComponentState st = UI_COMPONENT_STATE_DEFAULT;
            if (idx == s_cursor) st = UI_COMPONENT_STATE_FOCUSED;
            if (g_app_state.has_current_track && strcmp(t->id, g_app_state.current_track.id) == 0) {
                st = UI_COMPONENT_STATE_PLAYING;
            }
            track_row_render((float)cx, (float)(cy + i * row_h), (float)content_w, (float)row_h, (uint32_t)(idx + 1), t, st);
            if (t->cover_url[0] && idx == s_cursor) {
                cover_art_load(t->cover_url, g_app_state.cover_mode);
            }
        }

        float fy = (float)(y1 - 42);
        float fx = (float)cx;
        float fty = fy + (36.0f - 12.0f * gfx_get_font_scale()) * 0.5f;
        fx += (float)gfx_draw_text(fx, fty, ui_tr(STR_HINT_NAVIGATE), 12.0f, TH_TEXT_DIM) + 26.0f;
        fx += ui_draw_glyph_hint(DS3_GLYPH_CROSS, fx, fy, 36.0f, ui_tr(STR_HINT_OPEN_PLAY), 12.0f, TH_TEXT, TH_TEXT_DIM) + 26.0f;
        ui_draw_ds3_glyph(DS3_GLYPH_L1, fx, fy, 36.0f, 36.0f, TH_TEXT);
        fx += 40.0f;
        ui_draw_glyph_hint(DS3_GLYPH_R1, fx, fy, 36.0f, ui_tr(STR_HINT_TABS), 12.0f, TH_TEXT, TH_TEXT_DIM);
    } else if (g_app_state.active_section == SEC_PLAYLISTS) {
        gfx_draw_text(cx, cy, ui_tr(STR_PLAYLISTS_HEADER), 15.0f, TH_TEXT);
        cy += 28;

        int count = (int)g_app_state.playlist_count;
        if (count <= 0) {
            gfx_draw_rect(cx, cy, content_w, 110, TH_SURFACE);
            gfx_draw_rect_outline(cx, cy, content_w, 110, TH_BORDER, 1.0f);
            gfx_draw_text(cx + 24, cy + 34, ui_tr(STR_PLAYLISTS_EMPTY_TITLE), 15.0f, TH_TEXT);
            gfx_draw_text(cx + 24, cy + 62, ui_tr(STR_PLAYLISTS_EMPTY_SUB), 13.0f, TH_TEXT_DIM);
            return;
        }

        int row_h = 50;
        int visible = 10;
        int start = 0;
        if (s_cursor >= visible) start = s_cursor - visible + 1;
        if (start + visible > count) start = count - visible;
        if (start < 0) start = 0;

        for (int i = 0; i < visible && (start + i) < count; i++) {
            int idx = start + i;
            AppTrack *t = &g_app_state.playlists[idx];
            UiComponentState st = UI_COMPONENT_STATE_DEFAULT;
            if (idx == s_cursor) st = UI_COMPONENT_STATE_FOCUSED;
            if (g_app_state.has_current_track && strcmp(t->id, g_app_state.current_track.id) == 0) {
                st = UI_COMPONENT_STATE_PLAYING;
            }
            track_row_render((float)cx, (float)(cy + i * row_h), (float)content_w, (float)row_h, (uint32_t)(idx + 1), t, st);
            if (t->cover_url[0] && idx == s_cursor) {
                cover_art_load(t->cover_url, g_app_state.cover_mode);
            }
        }

        float fy = (float)(y1 - 42);
        float fx = (float)cx;
        float fty = fy + (36.0f - 12.0f * gfx_get_font_scale()) * 0.5f;
        fx += (float)gfx_draw_text(fx, fty, ui_tr(STR_HINT_NAVIGATE), 12.0f, TH_TEXT_DIM) + 26.0f;
        fx += ui_draw_glyph_hint(DS3_GLYPH_CROSS, fx, fy, 36.0f, ui_tr(STR_HINT_PLAY), 12.0f, TH_TEXT, TH_TEXT_DIM) + 26.0f;
        ui_draw_ds3_glyph(DS3_GLYPH_L1, fx, fy, 36.0f, 36.0f, TH_TEXT);
        fx += 40.0f;
        ui_draw_glyph_hint(DS3_GLYPH_R1, fx, fy, 36.0f, ui_tr(STR_HINT_TABS), 12.0f, TH_TEXT, TH_TEXT_DIM);
    } else if (g_app_state.active_section == SEC_INSTANCES) {
        gfx_draw_text(cx, cy, ui_tr(STR_INSTANCES_HEADER), 15.0f, TH_TEXT);
        cy += 28;
        gfx_draw_rect(cx, cy, content_w, 110, TH_SURFACE);
        gfx_draw_rect_outline(cx, cy, content_w, 110, TH_BORDER, 1.0f);
        gfx_draw_text(cx + 24, cy + 34, ui_tr(STR_INSTANCES_ACTIVE), 15.0f, TH_TEXT);
        gfx_draw_text(cx + 24, cy + 62, ui_tr(STR_INSTANCES_NODE_DESC), 13.0f, TH_TEXT);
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
