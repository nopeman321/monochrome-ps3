/*
 * Monochrome PS3 - Personal Library, Playlists & Live Instances View (Phase 3 Part 1)
 * - SEC_LIBRARY contextual sub-tabs: FAVORITOS | RECIENTES | CACHE OFFLINE | ALBUMES
 * - 100% offline playback of cached HDD FLAC tracks
 * - SEC_INSTANCES live net_hal telemetry + interactive endpoint preset switcher
 */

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
#include "net_hal.h"

#define LIB_GRID_COLS 4

static int           s_cursor = 0;
static LibrarySubTab s_lib_subtab = LIB_TAB_FAVORITES;
static TopFilterTab  s_last_top_tab = TAB_ALL;
static MainSection   s_last_section = SEC_LIBRARY;
static UiSmoothList  s_lib_list;
static uint64_t      s_lib_last_usec = 0ULL;
static float         s_lib_elapsed   = 0.0f;

void ui_library_init(void)
{
    s_cursor = 0;
    s_lib_subtab = LIB_TAB_FAVORITES;
    s_last_top_tab = g_app_state.active_top_tab;
    s_last_section = SEC_LIBRARY;
    ui_smooth_list_init(&s_lib_list);
    s_lib_last_usec = 0ULL;
    s_lib_elapsed = 0.0f;
}

static const char *lib_subtab_label(LibrarySubTab tab)
{
    int lang = (int)g_app_state.language;
    static const char *const k_labels[LIB_TAB_COUNT][LANG_COUNT] = {
        { "FAVORITOS",     "FAVORITES",     "FAVORITOS" },
        { "RECIENTES",     "RECENT",        "RECENTES" },
        { "CACHÉ OFFLINE", "OFFLINE CACHE", "CACHE OFFLINE" },
        { "ÁLBUMES",       "ALBUMS",        "ÁLBUNS" }
    };
    if (lang < 0 || lang >= LANG_COUNT) lang = LANG_ES;
    if (tab < 0 || tab >= LIB_TAB_COUNT) tab = LIB_TAB_FAVORITES;
    return k_labels[tab][lang];
}

static const AppTrack *get_library_subtab_items(LibrarySubTab tab, int *out_count)
{
    switch (tab) {
        case LIB_TAB_FAVORITES:
            *out_count = (int)g_app_state.favorite_count;
            return g_app_state.favorites;
        case LIB_TAB_RECENT:
            *out_count = (int)g_app_state.recent_count;
            return g_app_state.recent_tracks;
        case LIB_TAB_OFFLINE:
            *out_count = (int)g_app_state.offline_count;
            return g_app_state.offline_tracks;
        case LIB_TAB_ALBUMS:
        default:
            if (g_app_state.album_count > 0) {
                *out_count = (int)g_app_state.album_count;
                return g_app_state.albums;
            }
            *out_count = (int)g_app_state.featured_album_count;
            return g_app_state.featured_albums;
    }
}

static void sync_subtab_from_top_tab(void)
{
    if (g_app_state.active_top_tab != s_last_top_tab) {
        int old_i = (int)s_last_top_tab;
        int new_i = (int)g_app_state.active_top_tab;
        int diff = new_i - old_i;
        if (diff == -(TOP_TAB_COUNT - 1)) diff = 1;
        else if (diff == (TOP_TAB_COUNT - 1)) diff = -1;
        s_last_top_tab = g_app_state.active_top_tab;
        int next = ((int)s_lib_subtab + LIB_TAB_COUNT + (diff >= 0 ? 1 : -1)) % LIB_TAB_COUNT;
        s_lib_subtab = (LibrarySubTab)next;
        s_cursor = 0;
        s_lib_list.initialized = false;
    }
}

static void render_lib_footer(int x0, int y1, bool show_fav_hint)
{
    float fy = (float)(y1 - 44);
    float fx = (float)(x0 + 28);
    float fty = fy + (36.0f - gfx_get_text_height(UI_FONT_MICRO)) * 0.5f;
    fx += (float)gfx_draw_text(fx, fty, ui_tr(STR_HINT_NAVIGATE), UI_FONT_MICRO, TH_TEXT_DIM) + 24.0f;
    fx += ui_draw_glyph_hint(DS3_GLYPH_CROSS, fx, fy, 36.0f, ui_tr(STR_HINT_OPEN_PLAY),
                             UI_FONT_MICRO, TH_TEXT, TH_TEXT_DIM) + 24.0f;
    if (show_fav_hint) {
        fx += ui_draw_glyph_hint(DS3_GLYPH_SELECT, fx, fy, 36.0f, "FAV",
                                 UI_FONT_MICRO, TH_TEXT, TH_TEXT_DIM) + 24.0f;
    }
    ui_draw_ds3_glyph(DS3_GLYPH_L1, fx, fy, 36.0f, 36.0f, TH_TEXT);
    fx += 40.0f;
    ui_draw_glyph_hint(DS3_GLYPH_R1, fx, fy, 36.0f, ui_tr(STR_HINT_TABS), UI_FONT_MICRO, TH_TEXT, TH_TEXT_DIM);
}

static void render_smooth_track_list(int cx, int cy, int content_w, int view_h,
                                     const AppTrack *items, int count, float dt)
{
    if (s_cursor >= count) s_cursor = count - 1;
    if (s_cursor < 0) s_cursor = 0;

    float row_h = 74.0f;
    float scroll_y = 0.0f, focus_y = 0.0f;
    ui_smooth_list_step(&s_lib_list, s_cursor, count, row_h, (float)view_h, dt, &scroll_y, &focus_y);

    gfx_push_clip_rect((float)cx, (float)cy, (float)content_w, (float)view_h);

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
        if (app_state_is_favorite(t->id)) {
            gfx_draw_rect((float)(cx + content_w - 6), ry + 12.0f, 4.0f, row_h - 28.0f, TH_ACCENT_LT);
        }
        if (t->cover_url[0] && i == s_cursor) {
            cover_art_load(t->cover_url, g_app_state.cover_mode);
        }
    }

    gfx_pop_clip_rect();
}

void ui_library_render(void)
{
    float dt = ui_anim_dt(&s_lib_last_usec);
    s_lib_elapsed += dt;

    if (g_app_state.active_section != s_last_section) {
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
        sync_subtab_from_top_tab();

        /* Render 4 Library Contextual Sub-Tab Pills: FAVORITOS | RECIENTES | CACHE OFFLINE | ALBUMES */
        int px = cx;
        int pill_h = 38;
        float pfont = 16.0f;
        float pth = gfx_get_text_height(pfont);

        for (int t = 0; t < LIB_TAB_COUNT; t++) {
            int sub_cnt = 0;
            get_library_subtab_items((LibrarySubTab)t, &sub_cnt);
            char lbl[64];
            snprintf(lbl, sizeof(lbl), "%s (%d)", lib_subtab_label((LibrarySubTab)t), sub_cnt);
            int pw = gfx_measure_text(lbl, pfont) + 32;
            bool active = ((int)s_lib_subtab == t);

            gfx_draw_rect(px, cy, pw, pill_h, active ? TH_ACTIVE_BG : TH_SURFACE_2);
            gfx_draw_rect_outline(px, cy, pw, pill_h, active ? TH_ACCENT_LT : TH_BORDER, 1.0f);
            if (active) {
                gfx_draw_rect(px, cy + pill_h - 3, pw, 3, TH_ACCENT);
            }
            gfx_draw_text((float)(px + 16), (float)cy + ((float)pill_h - pth) * 0.5f,
                          lbl, pfont, active ? TH_ACTIVE_TEXT : TH_TEXT_DIM);
            px += pw + 12;
        }
        cy += pill_h + 16;

        int count = 0;
        const AppTrack *items = get_library_subtab_items(s_lib_subtab, &count);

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
            render_lib_footer(x0, y1, false);
            return;
        }

        if (s_lib_subtab == LIB_TAB_ALBUMS) {
            if (s_cursor >= count) s_cursor = count - 1;
            if (s_cursor < 0) s_cursor = 0;
            float gap_x = 18.0f, gap_y = 18.0f;
            float card_w = ((float)content_w - gap_x * (float)(LIB_GRID_COLS - 1)) / (float)LIB_GRID_COLS;
            float card_h = 248.0f;
            float row_step = card_h + gap_y;
            float view_h = (float)(list_bot - cy);
            int total_rows = (count + LIB_GRID_COLS - 1) / LIB_GRID_COLS;
            int cursor_row = s_cursor / LIB_GRID_COLS;
            float scroll_y = 0.0f, focus_y = 0.0f;
            ui_smooth_list_step(&s_lib_list, cursor_row, total_rows, row_step, view_h, dt, &scroll_y, &focus_y);

            gfx_push_clip_rect((float)cx, (float)cy, (float)content_w, view_h);
            for (int i = 0; i < count; i++) {
                int r = i / LIB_GRID_COLS;
                int c = i % LIB_GRID_COLS;
                float cx_card = (float)cx + (float)c * (card_w + gap_x);
                float cy_card = (float)cy + (float)r * row_step - scroll_y;
                if (cy_card + card_h < (float)cy || cy_card > (float)cy + view_h) continue;
                UiComponentState st = (i == s_cursor && g_app_state.focus_zone == ZONE_MAIN_CONTENT)
                                    ? UI_COMPONENT_STATE_FOCUSED : UI_COMPONENT_STATE_DEFAULT;
                album_card_render(cx_card, cy_card, card_w, card_h, &items[i], st);
            }
            gfx_pop_clip_rect();
            render_lib_footer(x0, y1, false);
        } else {
            render_smooth_track_list(cx, cy, content_w, list_bot - cy, items, count, dt);
            render_lib_footer(x0, y1, true);
        }
    } else if (g_app_state.active_section == SEC_PLAYLISTS) {
        gfx_draw_text((float)cx, (float)cy, ui_tr(STR_PLAYLISTS_HEADER), UI_FONT_SUBTITLE, TH_TEXT);
        cy += 38;

        int count = (int)g_app_state.playlist_count;
        const AppTrack *pl = g_app_state.playlists;
        if (count <= 0 && g_app_state.featured_playlist_count > 0) {
            count = (int)g_app_state.featured_playlist_count;
            pl = g_app_state.featured_playlists;
        }
        if (count <= 0) {
            gfx_draw_rect(cx, cy, content_w, 126, TH_SURFACE);
            gfx_draw_rect_outline(cx, cy, content_w, 126, TH_BORDER, 1.0f);
            gfx_draw_text((float)(cx + 24), (float)(cy + 28), ui_tr(STR_PLAYLISTS_EMPTY_TITLE), UI_FONT_BODY, TH_TEXT);
            gfx_draw_text((float)(cx + 24), (float)(cy + 68), ui_tr(STR_PLAYLISTS_EMPTY_SUB), UI_FONT_CAPTION, TH_TEXT_DIM);
            return;
        }

        render_smooth_track_list(cx, cy, content_w, list_bot - cy, pl, count, dt);
        render_lib_footer(x0, y1, false);
    } else if (g_app_state.active_section == SEC_INSTANCES) {
        gfx_draw_text((float)cx, (float)cy, ui_tr(STR_INSTANCES_HEADER), UI_FONT_SUBTITLE, TH_TEXT);
        cy += 38;

        NetHalTelemetry tel;
        net_hal_get_telemetry(&tel);

        /* Live Network & Stream Status Panel */
        gfx_draw_rect(cx, cy, content_w, 124, TH_SURFACE);
        gfx_draw_rect_outline(cx, cy, content_w, 124, TH_BORDER, 1.0f);
        float pulse = 0.55f + 0.45f * ui_sin_lut(s_lib_elapsed * 3.5f);
        gfx_draw_rect((float)(cx + 24), (float)(cy + 28), 10.0f, 10.0f,
                      net_hal_is_connected() ? ui_color_lerp(TH_TEXT_DIM, TH_ACCENT_LT, pulse) : 0xFFFF5555u);
        gfx_draw_text((float)(cx + 44), (float)(cy + 22), ui_tr(STR_INSTANCES_ACTIVE), UI_FONT_BODY, TH_TEXT);

        char info1[256], info2[256];
        snprintf(info1, sizeof(info1), "ENDPOINT: https://%s%s  |  LINK: %s  |  IP: %s",
                 g_app_state.active_api_host, g_app_state.active_api_base_path,
                 net_hal_is_connected() ? "ONLINE" : "OFFLINE",
                 tel.ip_str[0] ? tel.ip_str : "0.0.0.0");
        snprintf(info2, sizeof(info2), "DNS: %s -> %s  |  HTTP: %d  |  %s: %u ms  |  STREAM: %u kbps",
                 tel.last_dns_host[0] ? tel.last_dns_host : "-",
                 tel.last_dns_ip[0] ? tel.last_dns_ip : "-",
                 tel.last_http_code, ui_tr(STR_TEL_LATENCY), tel.last_api_latency_ms, tel.stream_kbps);
        gfx_draw_text_clipped((float)(cx + 44), (float)(cy + 58), (float)(content_w - 68), info1, 16.0f, TH_TEXT_DIM);
        gfx_draw_text_clipped((float)(cx + 44), (float)(cy + 86), (float)(content_w - 68), info2, 16.0f, TH_TEXT_MUTED);
        cy += 144;

        /* Configurable Instance Presets List */
        int inst_cnt = app_state_get_instance_count();
        if (s_cursor >= inst_cnt) s_cursor = inst_cnt - 1;
        if (s_cursor < 0) s_cursor = 0;

        float row_h = 64.0f;
        for (int i = 0; i < inst_cnt; i++) {
            float ry = (float)cy + (float)i * (row_h + 8.0f);
            bool is_sel = (i == s_cursor && g_app_state.focus_zone == ZONE_MAIN_CONTENT);
            bool is_act = (i == g_app_state.instance_idx);

            gfx_draw_rect((float)cx, ry, (float)content_w, row_h, is_sel ? TH_SURFACE_FOCUS : TH_SURFACE);
            gfx_draw_rect_outline((float)cx, ry, (float)content_w, row_h, is_sel ? TH_BORDER_LT : TH_BORDER, is_sel ? 2.0f : 1.0f);
            if (is_act) {
                gfx_draw_rect((float)cx, ry, 6.0f, row_h, TH_ACCENT);
            }

            char row_lbl[192];
            snprintf(row_lbl, sizeof(row_lbl), "%s %s",
                     is_act ? "[ACTIVO]" : "[      ]",
                     app_state_get_instance_label(i));
            float th = gfx_get_text_height(UI_FONT_BODY);
            gfx_draw_text_clipped((float)(cx + 22), ry + (row_h - th) * 0.5f, (float)(content_w - 44),
                                  row_lbl, UI_FONT_BODY, is_act ? TH_ACCENT_LT : (is_sel ? TH_TEXT : TH_TEXT_DIM));
        }
    }
}

void ui_library_handle_input(InputAction act)
{
    if (g_app_state.active_section != s_last_section) {
        s_last_section = g_app_state.active_section;
        s_cursor = 0;
    }

    if (g_app_state.active_section == SEC_INSTANCES) {
        int inst_cnt = app_state_get_instance_count();
        if (act == ACT_UP && s_cursor > 0) s_cursor--;
        else if (act == ACT_DOWN && s_cursor + 1 < inst_cnt) s_cursor++;
        else if (act == ACT_CROSS && s_cursor >= 0 && s_cursor < inst_cnt) {
            app_state_set_instance(s_cursor);
            app_state_save_config();
        }
        return;
    }

    int count = 0;
    const AppTrack *items = NULL;
    bool is_grid = false;

    if (g_app_state.active_section == SEC_LIBRARY) {
        sync_subtab_from_top_tab();
        items = get_library_subtab_items(s_lib_subtab, &count);
        is_grid = (s_lib_subtab == LIB_TAB_ALBUMS);
    } else if (g_app_state.active_section == SEC_PLAYLISTS) {
        items = (g_app_state.playlist_count > 0) ? g_app_state.playlists : g_app_state.featured_playlists;
        count = (g_app_state.playlist_count > 0) ? (int)g_app_state.playlist_count : (int)g_app_state.featured_playlist_count;
    }

    switch (act) {
        case ACT_UP:
            if (is_grid) {
                if (s_cursor >= LIB_GRID_COLS) s_cursor -= LIB_GRID_COLS;
            } else if (s_cursor > 0) {
                s_cursor--;
            }
            break;

        case ACT_DOWN:
            if (count > 0) {
                if (is_grid) {
                    if (s_cursor + LIB_GRID_COLS < count) s_cursor += LIB_GRID_COLS;
                    else if ((s_cursor / LIB_GRID_COLS) < ((count - 1) / LIB_GRID_COLS)) s_cursor = count - 1;
                } else if (s_cursor + 1 < count) {
                    s_cursor++;
                }
            }
            break;

        case ACT_LEFT:
            if (is_grid && (s_cursor % LIB_GRID_COLS) > 0) {
                s_cursor--;
            } else {
                app_state_set_focus_zone(ZONE_LEFT_RAIL);
                g_app_state.left_rail_expanded = true;
            }
            break;

        case ACT_RIGHT:
            if (is_grid && count > 0 &&
                (s_cursor % LIB_GRID_COLS) < (LIB_GRID_COLS - 1) &&
                s_cursor + 1 < count) {
                s_cursor++;
            }
            break;

        case ACT_SELECT:
            if (g_app_state.active_section == SEC_LIBRARY && !is_grid &&
                items && count > 0 && s_cursor >= 0 && s_cursor < count) {
                AppTrack copy = items[s_cursor];
                app_state_toggle_favorite(&copy);
                if (s_lib_subtab == LIB_TAB_FAVORITES && s_cursor >= (int)g_app_state.favorite_count && s_cursor > 0) {
                    s_cursor = (int)g_app_state.favorite_count - 1;
                }
            }
            break;

        case ACT_CROSS: {
            if (items && count > 0 && s_cursor >= 0 && s_cursor < count) {
                const AppTrack *t = &items[s_cursor];
                if (g_app_state.active_section == SEC_PLAYLISTS) {
                    ui_search_open_playlist(t->title);
                } else if (is_grid) {
                    ui_search_open_album(t->id, t->title);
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
