/*
 * Monochrome PS3 v3.0.0 - Ergonomic 10-Foot TV Search View
 * - Auto-collapsible QWERTY+Symbols keyboard (- ' & . / :) expanding results to full height
 * - 2D 4-column card grid (album_card_render / artist_card_render) for Albums & Artists
 * - Real Playlist drill-down via http_fetch_playlist_async_start (%s/playlists/%s)
 * - Drill-down origin history (returns to SEC_HOME / SEC_LIBRARY / SEC_SEARCH on CIRCLE)
 * - Compact 5-hint legend safe up to 160% font scale in ES/EN/PT
 */

#include "ui_search.h"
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
#include "audio_engine.h"
#include "cover_art.h"
#include "http_client.h"
#include "platform.h"

#define SEARCH_GRID_COLS 4

static char          s_query[128] = "";
static TrackMetadata s_results[MAX_SEARCH_RESULTS];
static int           s_count = 0;
static int           s_cursor = 0;
static bool          s_busy = false;
static bool          s_focus_in_results = false;
static bool          s_error = false;

static AlbumMetadata    s_albums[MAX_SEARCH_RESULTS];
static int              s_album_count = 0;
static ArtistMetadata   s_artists[MAX_SEARCH_RESULTS];
static int              s_artist_count = 0;
static PlaylistMetadata s_playlists[MAX_SEARCH_RESULTS];
static int              s_playlist_count = 0;

static TopFilterTab s_last_tab = TAB_ALL;
static bool         s_drilldown_tracks = false;
static char         s_drilldown_title[128] = "";
static MainSection  s_drilldown_origin = SEC_SEARCH;

/* Teclado QWERTY + Símbolos (- ' & . / :) */
static const char *KB_ROWS[4] = {
    "1234567890",
    "QWERTYUIOP",
    "ASDFGHJKL-'",
    "ZXCVBNM&./:"
};
static const int KB_ROW_LENS[4] = { 10, 10, 11, 11 };
static int kb_row = 0;
static int kb_col = 0;

static int  s_last_played_idx = -1;
static bool s_result_failed[MAX_SEARCH_RESULTS];
static bool s_fallback_exhausted = false;

static UiSmoothList s_search_list;
static UiSpring     s_kb_x_spring, s_kb_y_spring, s_kb_w_spring;
static bool         s_kb_spring_init = false;
static uint64_t     s_search_last_usec = 0ULL;
static float        s_search_elapsed   = 0.0f;

static bool search_is_grid_mode(void)
{
    if (s_drilldown_tracks) return false;
    return (g_app_state.active_top_tab == TAB_ALBUMS ||
            g_app_state.active_top_tab == TAB_ARTISTS);
}

bool ui_search_is_keyboard_open(void)
{
    return !s_focus_in_results;
}

void ui_search_init(void)
{
    memset(s_results, 0, sizeof(s_results));
    memset(s_result_failed, 0, sizeof(s_result_failed));
    s_last_played_idx = -1;
    s_fallback_exhausted = false;
    s_count = 0;
    s_cursor = 0;
    s_busy = false;
    s_error = false;
    s_query[0] = '\0';
    s_focus_in_results = false;
    kb_row = 0;
    kb_col = 0;
    s_album_count = 0;
    s_artist_count = 0;
    s_playlist_count = 0;
    s_last_tab = TAB_ALL;
    s_drilldown_tracks = false;
    s_drilldown_title[0] = '\0';
    s_drilldown_origin = SEC_SEARCH;
    ui_smooth_list_init(&s_search_list);
    s_kb_spring_init = false;
    s_search_last_usec = 0ULL;
    s_search_elapsed = 0.0f;
}

void ui_search_start_initial(const char *query)
{
    if (!query || query[0] == '\0') query = "daft";
    s_busy = true;
    s_error = false;
    s_fallback_exhausted = false;
    s_drilldown_tracks = false;
    s_drilldown_title[0] = '\0';
    http_search_async_start(query);
}

static void prepare_drilldown(const char *title, MainSection origin)
{
    s_busy = true;
    s_error = false;
    s_fallback_exhausted = false;
    s_drilldown_tracks = true;
    s_drilldown_origin = origin;
    s_focus_in_results = true;
    s_count = 0;
    s_cursor = 0;
    s_last_tab = g_app_state.active_top_tab;
    s_search_list.initialized = false;
    if (title) {
        strncpy(s_drilldown_title, title, sizeof(s_drilldown_title) - 1);
        s_drilldown_title[sizeof(s_drilldown_title) - 1] = '\0';
    } else {
        s_drilldown_title[0] = '\0';
    }
}

void ui_search_open_album(const char *release_id, const char *title)
{
    if (!release_id || !release_id[0]) return;
    MainSection origin = g_app_state.active_section;
    prepare_drilldown(title, origin);
    app_state_set_section(SEC_SEARCH);
    app_state_set_focus_zone(ZONE_MAIN_CONTENT);
    http_fetch_album_async_start(release_id, title ? title : "");
}

void ui_search_open_artist(const char *artist_id, const char *name)
{
    if (!artist_id || !artist_id[0]) return;
    MainSection origin = g_app_state.active_section;
    prepare_drilldown(name, origin);
    app_state_set_section(SEC_SEARCH);
    app_state_set_focus_zone(ZONE_MAIN_CONTENT);
    http_fetch_artist_async_start(artist_id, name ? name : "");
}

void ui_search_open_playlist(const char *title)
{
    if (!title || !title[0]) return;

    const char *pl_id = NULL;
    for (int i = 0; i < s_playlist_count; i++) {
        if (strcmp(s_playlists[i].title, title) == 0 && s_playlists[i].id[0]) {
            pl_id = s_playlists[i].id;
            break;
        }
    }
    if (!pl_id) {
        for (uint32_t i = 0; i < g_app_state.playlist_count; i++) {
            if (strcmp(g_app_state.playlists[i].title, title) == 0 && g_app_state.playlists[i].id[0]) {
                pl_id = g_app_state.playlists[i].id;
                break;
            }
        }
    }
    if (!pl_id) {
        for (uint32_t i = 0; i < g_app_state.featured_playlist_count; i++) {
            if (strcmp(g_app_state.featured_playlists[i].title, title) == 0 && g_app_state.featured_playlists[i].id[0]) {
                pl_id = g_app_state.featured_playlists[i].id;
                break;
            }
        }
    }

    MainSection origin = g_app_state.active_section;
    prepare_drilldown(title, origin);
    app_state_set_section(SEC_SEARCH);
    app_state_set_focus_zone(ZONE_MAIN_CONTENT);
    http_fetch_playlist_async_start(pl_id ? pl_id : "", title);
}

static void do_search(void)
{
    if (s_query[0] == '\0') return;
    s_busy = true;
    s_count = 0;
    s_cursor = 0;
    s_error = false;
    s_fallback_exhausted = false;
    s_focus_in_results = true;
    s_drilldown_tracks = false;
    s_drilldown_title[0] = '\0';
    s_drilldown_origin = SEC_SEARCH;
    s_last_played_idx = -1;
    s_search_list.initialized = false;
    memset(s_result_failed, 0, sizeof(s_result_failed));
    http_search_async_start(s_query);
}

static void play_track(TrackMetadata *t)
{
    if (g_app_state.has_current_track &&
        strcmp(g_app_state.current_track.id, t->id) == 0) {
        if (audio_engine_is_playing()) audio_engine_pause();
        else audio_engine_resume();
    } else {
        audio_engine_play_track(t->id, t->title);
        app_state_queue_play_or_push(t);
        app_state_add_recent_track(t);
        if (t->cover_url[0]) cover_art_load(t->cover_url, g_app_state.cover_mode);
    }
}

static void play_track_at_index(int idx)
{
    if (idx < 0 || idx >= s_count) return;
    s_fallback_exhausted = false;
    s_last_played_idx = idx;
    if (s_drilldown_tracks && s_count > 1) {
        g_app_state.queue_count = 0;
        for (int i = 0; i < s_count && i < MAX_QUEUE_ITEMS; i++) {
            app_state_queue_push(&s_results[i]);
        }
        g_app_state.queue_index = (uint32_t)idx;
    }
    TrackMetadata *t = &s_results[idx];
    uint32_t saved_qcount = g_app_state.queue_count;
    play_track(t);
    if (s_drilldown_tracks && s_count > 1) {
        g_app_state.queue_count = saved_qcount;
        g_app_state.queue_index = (uint32_t)idx;
    }
}

static int get_active_results_count(void)
{
    if (s_drilldown_tracks) return s_count;
    if (g_app_state.active_top_tab == TAB_ALBUMS) return s_album_count;
    if (g_app_state.active_top_tab == TAB_ARTISTS) return s_artist_count;
    if (g_app_state.active_top_tab == TAB_PLAYLISTS) return s_playlist_count;
    return s_count;
}

void ui_search_update(void)
{
    if (s_busy) {
        int http_code = 0, net_err = 0;
        SearchStatus st = http_search_async_poll(s_results, &s_count, MAX_SEARCH_RESULTS, &http_code, &net_err);
        if (st == SEARCH_STATUS_OK) {
            s_busy = false;
            s_cursor = 0;
            s_search_list.initialized = false;

            if (!s_drilldown_tracks) {
                s_album_count = http_search_get_albums(s_albums, MAX_SEARCH_RESULTS);
                s_artist_count = http_search_get_artists(s_artists, MAX_SEARCH_RESULTS);
                s_playlist_count = http_search_get_playlists(s_playlists, MAX_SEARCH_RESULTS);

                int sync_tracks = (s_count > MAX_SEARCH_RESULTS) ? MAX_SEARCH_RESULTS : (s_count < 0 ? 0 : s_count);
                g_app_state.track_count = (uint32_t)sync_tracks;
                for (int i = 0; i < sync_tracks; i++) {
                    g_app_state.tracks[i] = s_results[i];
                }

                int sync_albums = (s_album_count > MAX_SEARCH_RESULTS) ? MAX_SEARCH_RESULTS : (s_album_count < 0 ? 0 : s_album_count);
                g_app_state.album_count = (uint32_t)sync_albums;
                for (int i = 0; i < sync_albums; i++) {
                    memset(&g_app_state.albums[i], 0, sizeof(AppTrack));
                    strncpy(g_app_state.albums[i].id, s_albums[i].id, sizeof(g_app_state.albums[i].id) - 1);
                    strncpy(g_app_state.albums[i].title, s_albums[i].title, sizeof(g_app_state.albums[i].title) - 1);
                    if (s_albums[i].year[0]) {
                        snprintf(g_app_state.albums[i].artist, sizeof(g_app_state.albums[i].artist),
                                 "%.110s (%s)", s_albums[i].artist, s_albums[i].year);
                    } else {
                        strncpy(g_app_state.albums[i].artist, s_albums[i].artist, sizeof(g_app_state.albums[i].artist) - 1);
                    }
                    strncpy(g_app_state.albums[i].cover_url, s_albums[i].cover_url, sizeof(g_app_state.albums[i].cover_url) - 1);
                }

                int sync_artists = (s_artist_count > MAX_SEARCH_RESULTS) ? MAX_SEARCH_RESULTS : (s_artist_count < 0 ? 0 : s_artist_count);
                g_app_state.artist_count = (uint32_t)sync_artists;
                for (int i = 0; i < sync_artists; i++) {
                    memset(&g_app_state.artists[i], 0, sizeof(AppTrack));
                    strncpy(g_app_state.artists[i].id, s_artists[i].id, sizeof(g_app_state.artists[i].id) - 1);
                    strncpy(g_app_state.artists[i].title, s_artists[i].name, sizeof(g_app_state.artists[i].title) - 1);
                    strncpy(g_app_state.artists[i].artist, ui_tr(STR_ARTIST_TAG), sizeof(g_app_state.artists[i].artist) - 1);
                    strncpy(g_app_state.artists[i].album, s_artists[i].bio, sizeof(g_app_state.artists[i].album) - 1);
                    strncpy(g_app_state.artists[i].cover_url, s_artists[i].avatar_url, sizeof(g_app_state.artists[i].cover_url) - 1);
                }

                int sync_playlists = (s_playlist_count > MAX_SEARCH_RESULTS) ? MAX_SEARCH_RESULTS : (s_playlist_count < 0 ? 0 : s_playlist_count);
                g_app_state.playlist_count = (uint32_t)sync_playlists;
                for (int i = 0; i < sync_playlists; i++) {
                    memset(&g_app_state.playlists[i], 0, sizeof(AppTrack));
                    strncpy(g_app_state.playlists[i].id, s_playlists[i].id, sizeof(g_app_state.playlists[i].id) - 1);
                    strncpy(g_app_state.playlists[i].title, s_playlists[i].title, sizeof(g_app_state.playlists[i].title) - 1);
                    strncpy(g_app_state.playlists[i].artist, s_playlists[i].curator, sizeof(g_app_state.playlists[i].artist) - 1);
                    strncpy(g_app_state.playlists[i].album, s_playlists[i].description, sizeof(g_app_state.playlists[i].album) - 1);
                }

                app_state_capture_featured_if_empty();
            }
        } else if (st == SEARCH_STATUS_NO_RESULTS || st == SEARCH_STATUS_ERROR) {
            s_busy = false;
            s_count = 0;
            s_error = (st == SEARCH_STATUS_ERROR);
        }
    }

    if (s_last_played_idx >= 0 && s_last_played_idx < s_count &&
        audio_engine_has_error() && audio_engine_get_last_error() == 404) {
        s_result_failed[s_last_played_idx] = true;
        const char *failed_title = s_results[s_last_played_idx].title;
        const char *failed_artist = s_results[s_last_played_idx].artist;

        int fallback_idx = -1;
        for (int i = 0; i < s_count; i++) {
            if (i != s_last_played_idx && !s_result_failed[i]) {
                if (strcasecmp(s_results[i].title, failed_title) == 0 &&
                    strcasecmp(s_results[i].artist, failed_artist) == 0) {
                    fallback_idx = i;
                    break;
                }
            }
        }
        if (fallback_idx < 0) {
            for (int i = 0; i < s_count; i++) {
                if (i != s_last_played_idx && !s_result_failed[i]) {
                    if (strcasecmp(s_results[i].title, failed_title) == 0) {
                        fallback_idx = i;
                        break;
                    }
                }
            }
        }

        if (fallback_idx >= 0) {
            s_cursor = fallback_idx;
            play_track_at_index(fallback_idx);
        } else {
            s_last_played_idx = -1;
            audio_engine_clear_error();
            g_app_state.search_error = false;
            s_fallback_exhausted = true;
        }
    }
}

static void render_track_results_list(int cx, int res_y, int content_w, int res_h, float dt)
{
    float row_h = 74.0f;
    float scroll_y = 0.0f, focus_y = 0.0f;
    ui_smooth_list_step(&s_search_list, s_cursor, s_count, row_h, (float)res_h, dt, &scroll_y, &focus_y);
    gfx_push_clip_rect((float)cx, (float)res_y, (float)content_w, (float)res_h);

    for (int i = 0; i < s_count; i++) {
        float ry = (float)res_y + (float)i * row_h - scroll_y;
        if (ry + row_h < (float)res_y || ry > (float)(res_y + res_h)) continue;
        bool is_playing = (g_app_state.has_current_track && strcmp(s_results[i].id, g_app_state.current_track.id) == 0);
        gfx_draw_rect((float)cx, ry, (float)content_w, row_h - 4.0f, TH_SURFACE);
        if (is_playing) gfx_draw_rect((float)cx, ry, 5.0f, row_h - 4.0f, TH_ACCENT);
        gfx_draw_rect((float)cx, ry + row_h - 5.0f, (float)content_w, 1.0f, TH_BORDER);
    }
    if (s_focus_in_results && g_app_state.focus_zone == ZONE_MAIN_CONTENT) {
        float fy_draw = (float)res_y + focus_y;
        gfx_draw_rect((float)cx, fy_draw, (float)content_w, row_h - 4.0f, TH_SURFACE_FOCUS);
        gfx_draw_rect_outline((float)cx, fy_draw, (float)content_w, row_h - 4.0f, TH_BORDER_LT, 2.0f);
        gfx_draw_rect((float)cx, fy_draw, 6.0f, row_h - 4.0f, TH_ACCENT_LT);
    }
    for (int i = 0; i < s_count; i++) {
        float ry = (float)res_y + (float)i * row_h - scroll_y;
        if (ry + row_h < (float)res_y || ry > (float)(res_y + res_h)) continue;
        TrackMetadata *t = &s_results[i];
        UiComponentState st = UI_COMPONENT_STATE_DEFAULT;
        if (s_focus_in_results && i == s_cursor) st = (UiComponentState)(st | UI_COMPONENT_STATE_FOCUSED);
        if (g_app_state.has_current_track && strcmp(t->id, g_app_state.current_track.id) == 0) {
            st = (UiComponentState)(st | UI_COMPONENT_STATE_PLAYING);
        }

        AppTrack at = *t;
        if (s_result_failed[i]) {
            snprintf(at.title, sizeof(at.title), "%.118s [404]", t->title);
        }
        track_row_render_ex((float)cx, ry, (float)content_w, row_h, (uint32_t)(i + 1), &at, st, false, s_search_elapsed);
        if (t->cover_url[0] && i == s_cursor) {
            cover_art_load(t->cover_url, g_app_state.cover_mode);
        }
    }
    gfx_pop_clip_rect();
}

void ui_search_render(void)
{
    float dt = ui_anim_dt(&s_search_last_usec);
    s_search_elapsed += dt;

    int x0, y0, x1, y1;
    shell_get_main_area(&x0, &y0, &x1, &y1);
    float tox = 0.0f, toy = 0.0f;
    shell_get_transition_offset(&tox, &toy);

    int mw = x1 - x0;
    int cx = x0 + 28 + (int)tox;
    int cy = y0 + 12 + (int)toy;
    int content_w = mw - 56;

    if (g_app_state.active_top_tab != s_last_tab) {
        s_last_tab = g_app_state.active_top_tab;
        s_cursor = 0;
        s_drilldown_tracks = false;
        s_drilldown_title[0] = '\0';
        s_search_list.initialized = false;
    }

    int hdr_w = gfx_draw_text((float)cx, (float)cy, ui_tr(STR_SEARCH_HEADER), UI_FONT_SUBTITLE, TH_TEXT);
    if (s_fallback_exhausted) {
        gfx_draw_text_clipped((float)(cx + hdr_w + 24), (float)(cy + 4),
                              (float)(content_w - hdr_w - 24), ui_tr(STR_SEARCH_404_HINT), UI_FONT_MICRO, TH_TEXT_DIM);
    }
    cy += 32;

    bool kb_open = !s_focus_in_results;
    uint32_t border = kb_open ? TH_BORDER_LT : TH_BORDER;
    int bar_h = 44;
    gfx_draw_rect(cx, cy, content_w, bar_h, TH_SURFACE_2);
    gfx_draw_rect_outline(cx, cy, content_w, bar_h, border, kb_open ? 2.0f : 1.0f);

    float right_hint_w = 0.0f;
    if (!kb_open) {
        float gsz = 26.0f;
        const char *reopen_lbl = ui_tr(STR_SEARCH_LEG_TYPE);
        float lw = (float)gfx_measure_text(reopen_lbl, 14.0f);
        right_hint_w = gsz + 8.0f + lw + 24.0f;
        float hx = (float)(cx + content_w) - right_hint_w;
        float hy = (float)cy + ((float)bar_h - gsz) * 0.5f;
        ui_draw_glyph_hint(DS3_GLYPH_SELECT, hx, hy, gsz, reopen_lbl, 14.0f, TH_ACCENT_LT, TH_TEXT_DIM);
    }

    char qbuf[256];
    bool blink_on = (((int)(s_search_elapsed * 2.0f)) & 1) == 0;
    if (s_query[0]) {
        snprintf(qbuf, sizeof(qbuf), "> %s%s", s_query, (kb_open && blink_on) ? "_" : "");
    } else {
        snprintf(qbuf, sizeof(qbuf), "%s", ui_tr(STR_SEARCH_PLACEHOLDER));
    }
    uint32_t qcolor = s_query[0] ? TH_TEXT : TH_TEXT_DIM;
    float q_ty = (float)cy + ((float)bar_h - gfx_get_text_height(UI_FONT_BODY)) * 0.5f;
    gfx_draw_text_clipped((float)(cx + 18), q_ty, (float)(content_w - 36) - right_hint_w, qbuf, UI_FONT_BODY, qcolor);
    cy += bar_h + 10;

    int res_y = cy;

    if (kb_open) {
        int key_w = 86, key_h = 34, gap = 8;
        int kb_total_w = 11 * key_w + 10 * gap;
        int kb_x = cx + (content_w - kb_total_w) / 2;
        if (kb_x < cx) kb_x = cx;
        int kb_y = cy;

        int row_offsets[4];
        for (int r = 0; r < 4; r++) {
            int rw = KB_ROW_LENS[r] * key_w + (KB_ROW_LENS[r] - 1) * gap;
            row_offsets[r] = (kb_total_w - rw) / 2;
        }

        int by = kb_y + 4 * (key_h + 5) + 4;
        int btn_gap = 12;
        int bw = (kb_total_w - 3 * btn_gap) / 4;
        int bh = 40;

        float tgt_kx = (float)kb_x, tgt_ky = (float)kb_y, tgt_kw = (float)key_w;
        if (kb_row < 4) {
            tgt_kx = (float)(kb_x + row_offsets[kb_row] + kb_col * (key_w + gap));
            tgt_ky = (float)(kb_y + kb_row * (key_h + 5));
            tgt_kw = (float)key_w;
        } else {
            tgt_kx = (float)(kb_x + kb_col * (bw + btn_gap));
            tgt_ky = (float)by;
            tgt_kw = (float)bw;
        }
        if (!s_kb_spring_init) {
            ui_spring_init(&s_kb_x_spring, tgt_kx, 1050.0f, 0.92f);
            ui_spring_init(&s_kb_y_spring, tgt_ky, 1050.0f, 0.92f);
            ui_spring_init(&s_kb_w_spring, tgt_kw, 1050.0f, 0.92f);
            s_kb_spring_init = true;
        } else {
            s_kb_x_spring.target = tgt_kx;
            s_kb_y_spring.target = tgt_ky;
            s_kb_w_spring.target = tgt_kw;
            ui_spring_step(&s_kb_x_spring, dt);
            ui_spring_step(&s_kb_y_spring, dt);
            ui_spring_step(&s_kb_w_spring, dt);
        }

        for (int r = 0; r < 4; r++) {
            int rowlen = KB_ROW_LENS[r];
            int rx = kb_x + row_offsets[r];
            for (int c = 0; c < rowlen; c++) {
                int kx = rx + c * (key_w + gap);
                int ky = kb_y + r * (key_h + 5);
                gfx_draw_rect(kx, ky, key_w, key_h, TH_SURFACE_2);
                gfx_draw_rect_outline(kx, ky, key_w, key_h, TH_BORDER, 1.0f);
            }
        }
        for (int i = 0; i < 4; i++) {
            int bx = kb_x + i * (bw + btn_gap);
            gfx_draw_rect(bx, by, bw, bh, TH_SURFACE_2);
            gfx_draw_rect_outline(bx, by, bw, bh, TH_BORDER, 1.0f);
        }

        if (g_app_state.focus_zone == ZONE_MAIN_CONTENT) {
            float cur_h = (kb_row < 4) ? (float)key_h : (float)bh;
            gfx_draw_rect(s_kb_x_spring.value, s_kb_y_spring.value, s_kb_w_spring.value, cur_h, TH_ACTIVE_BG);
            gfx_draw_rect_outline(s_kb_x_spring.value, s_kb_y_spring.value, s_kb_w_spring.value, cur_h, TH_ACCENT_LT, 2.0f);
        }

        float key_font = 20.0f;
        float key_th = gfx_get_text_height(key_font);
        for (int r = 0; r < 4; r++) {
            const char *row = KB_ROWS[r];
            int rowlen = KB_ROW_LENS[r];
            int rx = kb_x + row_offsets[r];
            for (int c = 0; c < rowlen; c++) {
                char ch[2] = { row[c], '\0' };
                int kx = rx + c * (key_w + gap);
                int ky = kb_y + r * (key_h + 5);
                bool focused = (g_app_state.focus_zone == ZONE_MAIN_CONTENT && kb_row == r && kb_col == c);
                uint32_t fg = focused ? TH_ACTIVE_TEXT : TH_TEXT;
                int cw = gfx_measure_text(ch, key_font);
                gfx_draw_text((float)kx + ((float)key_w - (float)cw) * 0.5f,
                              (float)ky + ((float)key_h - key_th) * 0.5f, ch, key_font, fg);
            }
        }

        const char *btns[4] = {
            ui_tr(STR_SEARCH_BTN_SPACE),
            ui_tr(STR_SEARCH_BTN_DEL),
            ui_tr(STR_SEARCH_BTN_CLEAR),
            ui_tr(STR_SEARCH_BTN_SEARCH)
        };
        const Ds3GlyphId btn_glyphs[4] = {
            DS3_GLYPH_TRIANGLE,
            DS3_GLYPH_SQUARE,
            DS3_GLYPH_SELECT,
            DS3_GLYPH_START
        };
        for (int i = 0; i < 4; i++) {
            int bx = kb_x + i * (bw + btn_gap);
            bool focused = (g_app_state.focus_zone == ZONE_MAIN_CONTENT && kb_row == 4 && kb_col == i);
            uint32_t fg = focused ? TH_ACTIVE_TEXT : TH_TEXT;
            float btn_text_w = (float)gfx_measure_text(btns[i], UI_FONT_MICRO);
            float glyph_sz = 28.0f;
            float total_w = glyph_sz + 6.0f + btn_text_w;
            float gx = (float)bx + ((float)bw - total_w) * 0.5f;
            if (gx < (float)bx + 8.0f) gx = (float)bx + 8.0f;
            gfx_push_clip_rect((float)bx + 2.0f, (float)by, (float)bw - 4.0f, (float)bh);
            ui_draw_glyph_hint(btn_glyphs[i], gx, (float)by + ((float)bh - glyph_sz) * 0.5f,
                               glyph_sz, btns[i], UI_FONT_MICRO, fg, fg);
            gfx_pop_clip_rect();
        }

        int leg_y = by + bh + 6;
        float leg_font = 14.0f;
        float leg_gsz = 26.0f;
        float leg_gap = 22.0f;
        float est_leg_w =
            (leg_gsz + 6.0f + (float)gfx_measure_text(ui_tr(STR_SEARCH_LEG_TYPE), leg_font)) + leg_gap +
            (leg_gsz + 6.0f + (float)gfx_measure_text(ui_tr(STR_SEARCH_LEG_SEARCH), leg_font)) + leg_gap +
            (leg_gsz + 6.0f + (float)gfx_measure_text(ui_tr(STR_SEARCH_LEG_DEL), leg_font)) + leg_gap +
            (leg_gsz + 6.0f + (float)gfx_measure_text(ui_tr(STR_SEARCH_LEG_SPACE), leg_font)) + leg_gap +
            (leg_gsz + 6.0f + (float)gfx_measure_text(ui_tr(STR_SEARCH_LEG_MENU), leg_font));
        float lx = (est_leg_w < (float)content_w) ? ((float)cx + ((float)content_w - est_leg_w) * 0.5f) : (float)cx;
        gfx_push_clip_rect((float)cx, (float)leg_y, (float)content_w, leg_gsz + 4.0f);
        lx += ui_draw_glyph_hint(DS3_GLYPH_CROSS,    lx, (float)leg_y, leg_gsz, ui_tr(STR_SEARCH_LEG_TYPE),   leg_font, TH_TEXT, TH_TEXT_DIM) + leg_gap;
        lx += ui_draw_glyph_hint(DS3_GLYPH_START,    lx, (float)leg_y, leg_gsz, ui_tr(STR_SEARCH_LEG_SEARCH), leg_font, TH_TEXT, TH_TEXT_DIM) + leg_gap;
        lx += ui_draw_glyph_hint(DS3_GLYPH_SQUARE,   lx, (float)leg_y, leg_gsz, ui_tr(STR_SEARCH_LEG_DEL),    leg_font, TH_TEXT, TH_TEXT_DIM) + leg_gap;
        lx += ui_draw_glyph_hint(DS3_GLYPH_TRIANGLE, lx, (float)leg_y, leg_gsz, ui_tr(STR_SEARCH_LEG_SPACE),  leg_font, TH_TEXT, TH_TEXT_DIM) + leg_gap;
        ui_draw_glyph_hint(DS3_GLYPH_CIRCLE,         lx, (float)leg_y, leg_gsz, ui_tr(STR_SEARCH_LEG_MENU),   leg_font, TH_TEXT, TH_TEXT_DIM);
        gfx_pop_clip_rect();

        int div_y = leg_y + (int)leg_gsz + 6;
        gfx_draw_rect(cx, div_y, content_w, 1, TH_BORDER);
        res_y = div_y + 10;
    }

    int res_h = (y1 - 12) - res_y;
    if (res_h < 80) res_h = 80;

    if (s_busy) {
        gfx_draw_rect(cx, res_y, content_w, 84, TH_SURFACE);
        gfx_draw_rect_outline(cx, res_y, content_w, 84, TH_BORDER, 1.0f);
        float pulse = 0.55f + 0.45f * ui_sin_lut(s_search_elapsed * 5.0f);
        gfx_draw_text((float)(cx + 24), (float)(res_y + 30), ui_tr(STR_SEARCH_BUSY), UI_FONT_BODY,
                      ui_color_lerp(TH_TEXT_DIM, TH_TEXT, pulse));
        return;
    }

    if (s_error) {
        gfx_draw_rect(cx, res_y, content_w, 96, TH_SURFACE);
        gfx_draw_rect_outline(cx, res_y, content_w, 96, TH_BORDER, 1.0f);
        gfx_draw_text((float)(cx + 24), (float)(res_y + 20), ui_tr(STR_SEARCH_ERR_TITLE), UI_FONT_BODY, TH_TEXT);
        gfx_draw_text((float)(cx + 24), (float)(res_y + 54), ui_tr(STR_SEARCH_ERR_SUB), UI_FONT_CAPTION, TH_TEXT_DIM);
        return;
    }

    if (s_drilldown_tracks) {
        char sub[256];
        snprintf(sub, sizeof(sub), ui_tr(STR_SEARCH_ALBUM_HDR_FMT), s_drilldown_title);
        ui_draw_ds3_glyph(DS3_GLYPH_CIRCLE, (float)cx, (float)res_y, 32.0f, 32.0f, TH_TEXT);
        gfx_draw_text_clipped((float)(cx + 40), (float)res_y + (32.0f - gfx_get_text_height(UI_FONT_CAPTION)) * 0.5f,
                              (float)(content_w - 48), sub, UI_FONT_CAPTION, TH_TEXT);
        res_y += 38;
        res_h -= 38;

        if (s_count == 0) {
            gfx_draw_rect(cx, res_y, content_w, 72, TH_SURFACE);
            gfx_draw_rect_outline(cx, res_y, content_w, 72, TH_BORDER, 1.0f);
            gfx_draw_text((float)(cx + 24), (float)(res_y + 24), ui_tr(STR_SEARCH_NO_ALBUM_TRACKS), UI_FONT_CAPTION, TH_TEXT_DIM);
        } else {
            render_track_results_list(cx, res_y, content_w, res_h, dt);
        }
        return;
    }

    if (g_app_state.active_top_tab == TAB_ALBUMS || g_app_state.active_top_tab == TAB_ARTISTS) {
        bool is_artists = (g_app_state.active_top_tab == TAB_ARTISTS);
        int list_count = is_artists ? s_artist_count : s_album_count;
        UiStringId empty_id = is_artists ? STR_SEARCH_NO_ARTISTS : STR_SEARCH_NO_ALBUMS;

        if (list_count == 0) {
            gfx_draw_rect(cx, res_y, content_w, 72, TH_SURFACE);
            gfx_draw_rect_outline(cx, res_y, content_w, 72, TH_BORDER, 1.0f);
            gfx_draw_text((float)(cx + 24), (float)(res_y + 24), ui_tr(empty_id), UI_FONT_CAPTION, TH_TEXT_DIM);
        } else {
            float gap_x = 18.0f;
            float gap_y = 18.0f;
            float card_w = ((float)content_w - gap_x * (float)(SEARCH_GRID_COLS - 1)) / (float)SEARCH_GRID_COLS;
            float card_h = 248.0f;
            float row_step = card_h + gap_y;

            int total_rows = (list_count + SEARCH_GRID_COLS - 1) / SEARCH_GRID_COLS;
            int cursor_row = s_cursor / SEARCH_GRID_COLS;
            float scroll_y = 0.0f, focus_y = 0.0f;
            ui_smooth_list_step(&s_search_list, cursor_row, total_rows, row_step, (float)res_h, dt, &scroll_y, &focus_y);

            gfx_push_clip_rect((float)cx, (float)res_y, (float)content_w, (float)res_h);
            for (int i = 0; i < list_count; i++) {
                int r = i / SEARCH_GRID_COLS;
                int c = i % SEARCH_GRID_COLS;
                float cx_card = (float)cx + (float)c * (card_w + gap_x);
                float cy_card = (float)res_y + (float)r * row_step - scroll_y;
                if (cy_card + card_h < (float)res_y || cy_card > (float)(res_y + res_h)) continue;

                UiComponentState st = UI_COMPONENT_STATE_DEFAULT;
                if (s_focus_in_results && i == s_cursor && g_app_state.focus_zone == ZONE_MAIN_CONTENT) {
                    st = (UiComponentState)(st | UI_COMPONENT_STATE_FOCUSED);
                }

                AppTrack card_item;
                memset(&card_item, 0, sizeof(card_item));
                if (is_artists) {
                    strncpy(card_item.id, s_artists[i].id, sizeof(card_item.id) - 1);
                    strncpy(card_item.title, s_artists[i].name, sizeof(card_item.title) - 1);
                    strncpy(card_item.artist, ui_tr(STR_ARTIST_TAG), sizeof(card_item.artist) - 1);
                    strncpy(card_item.cover_url, s_artists[i].avatar_url, sizeof(card_item.cover_url) - 1);
                    artist_card_render(cx_card, cy_card, card_w, card_h, &card_item, st);
                } else {
                    strncpy(card_item.id, s_albums[i].id, sizeof(card_item.id) - 1);
                    strncpy(card_item.title, s_albums[i].title, sizeof(card_item.title) - 1);
                    if (s_albums[i].year[0]) {
                        snprintf(card_item.artist, sizeof(card_item.artist), "%.110s (%s)",
                                 s_albums[i].artist, s_albums[i].year);
                    } else {
                        strncpy(card_item.artist, s_albums[i].artist, sizeof(card_item.artist) - 1);
                    }
                    strncpy(card_item.cover_url, s_albums[i].cover_url, sizeof(card_item.cover_url) - 1);
                    album_card_render(cx_card, cy_card, card_w, card_h, &card_item, st);
                }
            }
            gfx_pop_clip_rect();
        }
        return;
    }

    if (g_app_state.active_top_tab == TAB_PLAYLISTS) {
        if (s_playlist_count == 0) {
            gfx_draw_rect(cx, res_y, content_w, 72, TH_SURFACE);
            gfx_draw_rect_outline(cx, res_y, content_w, 72, TH_BORDER, 1.0f);
            gfx_draw_text((float)(cx + 24), (float)(res_y + 24), ui_tr(STR_SEARCH_NO_PLAYLISTS), UI_FONT_CAPTION, TH_TEXT_DIM);
        } else {
            float row_h = 56.0f;
            float scroll_y = 0.0f, focus_y = 0.0f;
            ui_smooth_list_step(&s_search_list, s_cursor, s_playlist_count, row_h, (float)res_h, dt, &scroll_y, &focus_y);
            gfx_push_clip_rect((float)cx, (float)res_y, (float)content_w, (float)res_h);

            for (int i = 0; i < s_playlist_count; i++) {
                float ry = (float)res_y + (float)i * row_h - scroll_y;
                if (ry + row_h < (float)res_y || ry > (float)(res_y + res_h)) continue;
                gfx_draw_rect((float)cx, ry, (float)content_w, row_h - 4.0f, TH_SURFACE);
                gfx_draw_rect((float)cx, ry + row_h - 5.0f, (float)content_w, 1.0f, TH_BORDER);
            }
            if (s_focus_in_results && g_app_state.focus_zone == ZONE_MAIN_CONTENT) {
                float fy_draw = (float)res_y + focus_y;
                gfx_draw_rect((float)cx, fy_draw, (float)content_w, row_h - 4.0f, TH_SURFACE_FOCUS);
                gfx_draw_rect_outline((float)cx, fy_draw, (float)content_w, row_h - 4.0f, TH_BORDER_LT, 2.0f);
                gfx_draw_rect((float)cx, fy_draw, 6.0f, row_h - 4.0f, TH_ACCENT_LT);
            }
            float line_th = gfx_get_text_height(UI_FONT_CAPTION);
            for (int i = 0; i < s_playlist_count; i++) {
                float ry = (float)res_y + (float)i * row_h - scroll_y;
                if (ry + row_h < (float)res_y || ry > (float)(res_y + res_h)) continue;
                bool is_foc = (s_focus_in_results && i == s_cursor);
                PlaylistMetadata *p = &s_playlists[i];
                char line[320];
                snprintf(line, sizeof(line), ui_tr(STR_SEARCH_PLAYLIST_TRACKS_FMT), p->title, p->track_count);
                gfx_draw_text_clipped((float)(cx + 20), ry + (row_h - 4.0f - line_th) * 0.5f,
                                      (float)(content_w - 40), line, UI_FONT_CAPTION, is_foc ? TH_TEXT : TH_TEXT_DIM);
            }
            gfx_pop_clip_rect();
        }
        return;
    }

    if (s_count == 0) {
        gfx_draw_rect(cx, res_y, content_w, 90, TH_SURFACE);
        gfx_draw_rect_outline(cx, res_y, content_w, 90, TH_BORDER, 1.0f);
        char no_res[256];
        if (s_query[0]) snprintf(no_res, sizeof(no_res), ui_tr(STR_SEARCH_NO_RESULTS_FMT), s_query);
        else snprintf(no_res, sizeof(no_res), "%s", ui_tr(STR_SEARCH_PROMPT_START));
        gfx_draw_text_clipped((float)(cx + 24), (float)(res_y + 18), (float)(content_w - 48), no_res, UI_FONT_BODY, TH_TEXT);
        gfx_draw_text((float)(cx + 24), (float)(res_y + 52), ui_tr(STR_SEARCH_SUB_EXPLORE), UI_FONT_MICRO, TH_TEXT_DIM);
    } else {
        render_track_results_list(cx, res_y, content_w, res_h, dt);
    }
}

void ui_search_handle_input(InputAction act)
{
    int active_count = get_active_results_count();

    if (!s_focus_in_results) {
        if (act == ACT_START) { do_search(); return; }
        if (act == ACT_SQUARE) {
            int len = (int)strlen(s_query);
            if (len > 0) s_query[len - 1] = '\0';
            return;
        }
        if (act == ACT_TRIANGLE) {
            int len = (int)strlen(s_query);
            if (len < 127) { s_query[len] = ' '; s_query[len + 1] = '\0'; }
            return;
        }
        if (act == ACT_SELECT) { s_query[0] = '\0'; return; }

        switch (act) {
            case ACT_UP:
                if (kb_row > 0) kb_row--;
                else kb_row = 4;
                if (kb_row < 4 && kb_col >= KB_ROW_LENS[kb_row]) kb_col = KB_ROW_LENS[kb_row] - 1;
                if (kb_row == 4 && kb_col >= 4) kb_col = 3;
                break;

            case ACT_DOWN:
                if (kb_row < 4) {
                    kb_row++;
                    if (kb_row < 4 && kb_col >= KB_ROW_LENS[kb_row]) kb_col = KB_ROW_LENS[kb_row] - 1;
                    if (kb_row == 4 && kb_col >= 4) kb_col = 3;
                } else {
                    if (active_count > 0) {
                        s_focus_in_results = true;
                        s_cursor = 0;
                    } else {
                        kb_row = 0;
                    }
                }
                break;

            case ACT_LEFT:
                if (kb_col > 0) {
                    kb_col--;
                } else {
                    app_state_set_focus_zone(ZONE_LEFT_RAIL);
                    g_app_state.left_rail_expanded = true;
                }
                break;

            case ACT_RIGHT:
                if (kb_row < 4) {
                    if (kb_col + 1 < KB_ROW_LENS[kb_row]) kb_col++;
                    else kb_col = 0;
                } else {
                    if (kb_col + 1 < 4) kb_col++;
                    else kb_col = 0;
                }
                break;

            case ACT_CROSS: {
                if (kb_row < 4) {
                    char ch = KB_ROWS[kb_row][kb_col];
                    int len = (int)strlen(s_query);
                    if (len < 127) {
                        s_query[len] = (char)tolower((unsigned char)ch);
                        s_query[len + 1] = '\0';
                    }
                } else {
                    if (kb_col == 0) {
                        int len = (int)strlen(s_query);
                        if (len < 127) { s_query[len] = ' '; s_query[len + 1] = '\0'; }
                    } else if (kb_col == 1) {
                        int len = (int)strlen(s_query);
                        if (len > 0) s_query[len - 1] = '\0';
                    } else if (kb_col == 2) {
                        s_query[0] = '\0';
                    } else if (kb_col == 3) {
                        do_search();
                    }
                }
                break;
            }

            case ACT_CIRCLE:
                app_state_set_focus_zone(ZONE_LEFT_RAIL);
                g_app_state.left_rail_expanded = true;
                break;

            default:
                break;
        }
    } else {
        bool is_grid = search_is_grid_mode();

        if (act == ACT_SELECT) {
            s_focus_in_results = false;
            kb_row = 4;
            return;
        }

        switch (act) {
            case ACT_UP:
                if (is_grid) {
                    if (s_cursor >= SEARCH_GRID_COLS) {
                        s_cursor -= SEARCH_GRID_COLS;
                    } else {
                        s_focus_in_results = false;
                        kb_row = 4;
                    }
                } else {
                    if (s_cursor > 0) {
                        s_cursor--;
                    } else {
                        s_focus_in_results = false;
                        kb_row = 4;
                    }
                }
                break;

            case ACT_DOWN:
                if (active_count > 0) {
                    if (is_grid) {
                        if (s_cursor + SEARCH_GRID_COLS < active_count) {
                            s_cursor += SEARCH_GRID_COLS;
                        } else if ((s_cursor / SEARCH_GRID_COLS) < ((active_count - 1) / SEARCH_GRID_COLS)) {
                            s_cursor = active_count - 1;
                        }
                    } else if (s_cursor + 1 < active_count) {
                        s_cursor++;
                    }
                }
                break;

            case ACT_LEFT:
                if (is_grid && (s_cursor % SEARCH_GRID_COLS) > 0) {
                    s_cursor--;
                } else {
                    app_state_set_focus_zone(ZONE_LEFT_RAIL);
                    g_app_state.left_rail_expanded = true;
                }
                break;

            case ACT_RIGHT:
                if (is_grid && active_count > 0 &&
                    (s_cursor % SEARCH_GRID_COLS) < (SEARCH_GRID_COLS - 1) &&
                    s_cursor + 1 < active_count) {
                    s_cursor++;
                }
                break;

            case ACT_CIRCLE:
                if (s_drilldown_tracks) {
                    MainSection ret_sec = s_drilldown_origin;
                    s_drilldown_tracks = false;
                    s_drilldown_title[0] = '\0';
                    s_drilldown_origin = SEC_SEARCH;
                    s_cursor = 0;
                    s_search_list.initialized = false;
                    if (ret_sec != SEC_SEARCH) {
                        app_state_set_section(ret_sec);
                    }
                } else {
                    s_focus_in_results = false;
                    kb_row = 4;
                }
                break;

            case ACT_CROSS: {
                if (s_drilldown_tracks) {
                    if (s_count > 0 && s_cursor >= 0 && s_cursor < s_count) {
                        play_track_at_index(s_cursor);
                    }
                    break;
                }
                if (g_app_state.active_top_tab == TAB_ALBUMS) {
                    if (s_album_count > 0 && s_cursor >= 0 && s_cursor < s_album_count) {
                        AlbumMetadata *a = &s_albums[s_cursor];
                        ui_search_open_album(a->id, a->title);
                    }
                } else if (g_app_state.active_top_tab == TAB_ARTISTS) {
                    if (s_artist_count > 0 && s_cursor >= 0 && s_cursor < s_artist_count) {
                        ArtistMetadata *a = &s_artists[s_cursor];
                        ui_search_open_artist(a->id, a->name);
                    }
                } else if (g_app_state.active_top_tab == TAB_PLAYLISTS) {
                    if (s_playlist_count > 0 && s_cursor >= 0 && s_cursor < s_playlist_count) {
                        PlaylistMetadata *p = &s_playlists[s_cursor];
                        ui_search_open_playlist(p->title);
                    }
                } else {
                    if (s_count > 0 && s_cursor >= 0 && s_cursor < s_count) {
                        play_track_at_index(s_cursor);
                    }
                }
                break;
            }

            default:
                break;
        }
    }
}
