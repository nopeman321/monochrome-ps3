/*
 * Monochrome PS3 - UI v3 Shell (Phase 3 & Phase 6)
 * Implementa include/ui.h.
 * Estructura base: Left Rail + Top Tabs + Bottom Player Dock.
 * Integracion de Fullscreen Visualizer (SQUARE) y Cola de reproduccion (TRIANGLE).
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <unistd.h>
#include <sysutil/sysutil.h>

#include "monochrome.h"
#include "ui_theme.h"
#include "ui.h"
#include "platform.h"
#include "gfx_engine.h"
#include "app_state.h"
#include "http_client.h"
#include "audio_engine.h"
#include "cover_art.h"
#include "net_hal.h"
#include "ui_shell.h"
#include "ui_anim.h"
#include "ui_player_dock.h"
#include "ui_home.h"
#include "ui_search.h"
#include "ui_settings.h"
#include "ui_library.h"
#include "ui_queue.h"
#include "ui_visualizer.h"
#include "ui_i18n.h"

/* ── Estado de UI v3 ─────────────────────────────────────────────── */
static bool s_exit_requested = false;
static bool s_initial_search_started = false;

/* ── ui_init ─────────────────────────────────────────────────────── */
void ui_init(void)
{
    s_exit_requested = false;
    s_initial_search_started = false;

    ui_home_init();
    ui_search_init();
    ui_library_init();
    ui_settings_init();
    ui_queue_init();
    ui_visualizer_init();

    platform_log("[UI V3] Shell inicializado (esperando enlace NetCtl para catalogo inicial)");
}

void ui_shutdown(void)
{
    ui_visualizer_shutdown();
    ui_components_shutdown();
}

/* ── ui_render_splash ────────────────────────────────────────────── */
void ui_render_splash(void)
{
    int sw = VIRT_W;
    uint64_t t_start = platform_get_time_usec();
    char footer[192];
    snprintf(footer, sizeof(footer), "%s  //  %s", APP_DISPLAY_VERSION, ui_tr(STR_SPLASH_PROMPT));

    float title_sz = UI_FONT_HERO;
    float sub_sz = 20.0f;
    float foot_sz = UI_FONT_CAPTION;
    const char *title_str = "MONOCHROME";
    const char *sub_str = "PS3  //  LOSSLESS FLAC";

    bool exiting_splash = false;
    uint64_t t_exit = 0ULL;

    while (1) {
        sysUtilCheckCallback();
        if (platform_should_exit()) {
            s_exit_requested = true;
            break;
        }
        if (platform_is_overlay_open()) {
            platform_flip();
            continue;
        }

        uint64_t now = platform_get_time_usec();
        uint64_t elapsed = now - t_start;
        float t_in = fminf(1.0f, (float)elapsed / 1100000.0f);
        float ease = ui_ease_out_cubic(t_in);
        float sub_ease = ui_ease_out_cubic(ui_clamp01(((float)elapsed - 220000.0f) / 750000.0f));

        float exit_fade = 1.0f;
        if (exiting_splash) {
            float et = (float)(now - t_exit) / 220000.0f;
            if (et >= 1.0f) break;
            exit_fade = 1.0f - ui_ease_out_cubic(et);
        }

        float fade = ease * exit_fade;
        uint8_t a = (uint8_t)(fade * 255.0f);
        uint8_t sub_a = (uint8_t)(sub_ease * exit_fade * 255.0f);
        float prompt_pulse = (elapsed > 1100000ULL)
            ? (0.60f + 0.40f * ui_sin_lut((float)(elapsed - 1100000ULL) / 380000.0f))
            : sub_ease;
        uint8_t prompt_a = (uint8_t)(prompt_pulse * exit_fade * 255.0f);

        gfx_set_background_dim(fade);
        platform_prepare_frame();

        float title_w = (float)gfx_measure_text(title_str, title_sz);
        float sub_w   = (float)gfx_measure_text(sub_str, sub_sz);
        float foot_w  = (float)gfx_measure_text(footer, foot_sz);

        float title_y = 408.0f + (1.0f - ease) * 18.0f;
        float sub_y   = 508.0f + (1.0f - sub_ease) * 10.0f;

        /* Boxless centered splash over the active persisted background */
        gfx_draw_text(((float)sw - title_w) * 0.5f, title_y,
                      title_str, title_sz, th_color(0xFF, 0xFF, 0xFF, a));

        float line_w = 480.0f * ease;
        gfx_draw_rect(((float)sw - line_w) * 0.5f, 482.0f, line_w, 1.0f,
                      th_color(0x90, 0x96, 0xA4, a));
        float bar_w = 88.0f * sub_ease;
        gfx_draw_rect(((float)sw - bar_w) * 0.5f, 481.0f, bar_w, 3.0f,
                      (TH_ACCENT_LT & 0x00FFFFFFu) | ((uint32_t)sub_a << 24));

        gfx_draw_text(((float)sw - sub_w) * 0.5f, sub_y,
                      sub_str, sub_sz, th_color(0xC2, 0xC6, 0xD0, sub_a));
        gfx_draw_text(((float)sw - foot_w) * 0.5f, 926.0f,
                      footer, foot_sz, th_color(0xD8, 0xDC, 0xE4, prompt_a));

        platform_flip();

        if (!exiting_splash) {
            InputAction act = platform_poll_input();
            if (act != ACT_NONE) {
                exiting_splash = true;
                t_exit = now;
            }
        }
    }

    /* Always restore full background brightness before entering main UI */
    gfx_set_background_dim(1.0f);
}

/* ── ui_handle_input ─────────────────────────────────────────────── */
AppState ui_handle_input(AppState current, InputAction act)
{
    if (act == ACT_NONE) return current;

    /* Global L2/R2 scrubbing across all screens (guarded against OSK) */
    if ((act == ACT_L2 || act == ACT_R2) && g_app_state.has_current_track &&
        !(g_app_state.active_section == SEC_SEARCH && ui_search_is_keyboard_open())) {
        float p = audio_engine_get_progress();
        p += (act == ACT_R2) ? 0.03f : -0.03f;
        if (p < 0.0f) p = 0.0f;
        if (p > 1.0f) p = 1.0f;
        audio_engine_seek(p);
        return current;
    }

    /* Si visualizador fullscreen activo, delegar todo a ui_visualizer */
    if (g_app_state.visualizer_fullscreen) {
        ui_visualizer_handle_input(act);
        return current;
    }

    /* Si cola abierta, priorizar su input */
    if (g_app_state.right_drawer_open) {
        ui_queue_handle_input(act);
        return current;
    }

    /* En la pantalla de búsqueda con foco en contenido principal:
       delegar prioritariamente a ui_search (START = buscar, CUADRADO = borrar,
       TRIÁNGULO = espacio, SELECT = limpiar, etc.) antes de interceptores globales,
       pero permitir que L1/R1 roten las pestañas superiores en shell_handle_input */
    if (g_app_state.active_section == SEC_SEARCH && g_app_state.focus_zone == ZONE_MAIN_CONTENT &&
        act != ACT_L1 && act != ACT_R1) {
        ui_search_handle_input(act);
        return current;
    }

    /* START: en ningún contexto sale al XMB; si hay pista, conmuta reproducción/pausa */
    if (act == ACT_START) {
        if (g_app_state.has_current_track) {
            if (audio_engine_is_playing()) audio_engine_pause();
            else audio_engine_resume();
        }
        return current;
    }

    /* ACT_TRIANGLE: abrir/cerrar cola de reproduccion */
    if (act == ACT_TRIANGLE) {
        ui_queue_handle_input(act);
        return current;
    }

    /* ACT_SQUARE: toggle visualizador fullscreen */
    if (act == ACT_SQUARE) {
        ui_visualizer_handle_input(act);
        return current;
    }

    /* Delegar navegacion por zonas al shell; si la consumió, no reenviar al contenido en el mismo frame */
    if (shell_handle_input(act)) {
        return current;
    }

    /* Delegar input a las vistas de contenido solo con foco en MAIN_CONTENT */
    if (g_app_state.focus_zone == ZONE_MAIN_CONTENT) {
        if (g_app_state.active_section == SEC_HOME) ui_home_handle_input(act);
        else if (g_app_state.active_section == SEC_SEARCH) ui_search_handle_input(act);
        else if (g_app_state.active_section == SEC_SETTINGS) ui_settings_handle_input(act);
        else if (g_app_state.active_section == SEC_LIBRARY || g_app_state.active_section == SEC_PLAYLISTS || g_app_state.active_section == SEC_INSTANCES) ui_library_handle_input(act);
    }

    return current;
}

/* ── Render del área central según sección activa ────────────────── */
static void render_main_content(int sw, int sh, long frame)
{
    (void)sw;
    (void)sh;
    (void)frame;
    int x0, y0, x1, y1;
    shell_get_main_area(&x0, &y0, &x1, &y1);
    int mw = x1 - x0;
    int mh = y1 - y0;
    (void)mw;
    (void)mh;
    int cx = x0 + 30;
    int cy = y0 + 20;

    switch (g_app_state.active_section) {
        case SEC_HOME:
            ui_home_render();
            break;
        case SEC_LIBRARY:
        case SEC_PLAYLISTS:
        case SEC_INSTANCES:
            ui_library_render();
            break;
        case SEC_SEARCH: {
            ui_search_render();
            break;
        }
        case SEC_SETTINGS:
            ui_settings_render();
            break;
        default:
            gfx_draw_text(cx, cy, ui_tr(STR_SCREEN_UNAVAILABLE), 12.0f, TH_TEXT_DIM);
            break;
    }
}

/* ── ui_render ───────────────────────────────────────────────────── */
void ui_render(AppState state, long frame)
{
    (void)state;
    (void)frame;
    int sw = VIRT_W;
    int sh = VIRT_H;

    /* Disparar busqueda inicial de catalogo de forma no bloqueante cuando NetCtl obtenga IP */
    if (!s_initial_search_started && net_hal_is_connected()) {
        s_initial_search_started = true;
        ui_search_start_initial("daft");
    }

    /* Auto-advance queue when current track finishes */
    if (audio_engine_consume_finished() && g_app_state.queue_count > 0 &&
        (g_app_state.queue_index + 1 < g_app_state.queue_count || g_app_state.repeat_mode == REPEAT_ALL)) {
        AppTrack next_trk;
        if (app_state_queue_next(&next_trk)) {
            audio_engine_play_track(next_trk.id, next_trk.title);
            if (next_trk.cover_url[0]) {
                cover_art_load(next_trk.cover_url, g_app_state.cover_mode);
            }
        }
    }

    /* Si visualizador fullscreen activo, renderizar exclusivamente visualizador */
    if (g_app_state.visualizer_fullscreen) {
        ui_visualizer_render();

        /* Overlay de salida */
        if (s_exit_requested) {
            const char *exit_msg = ui_tr(STR_EXITING_XMB);
            float ew = (float)gfx_measure_text(exit_msg, UI_FONT_SUBTITLE);
            float eh = gfx_get_text_height(UI_FONT_SUBTITLE);
            gfx_draw_rect(0, sh / 2 - 60, sw, 120, TH_ACTIVE_BG);
            gfx_draw_rect_outline(0, sh / 2 - 60, sw, 120, TH_BORDER_LT, 3);
            gfx_draw_text(((float)sw - ew) * 0.5f, (float)sh * 0.5f - eh * 0.5f, exit_msg, UI_FONT_SUBTITLE, TH_ACTIVE_TEXT);
        }
        return;
    }

    /* Actualizar catálogo / búsqueda asíncrona en cada frame */
    ui_search_update();

    /* Render shell (fondo + top bar + left rail + area central limpia) */
    shell_render(sw, sh, frame);

    /* Render area central (contenido de la seccion activa) */
    render_main_content(sw, sh, frame);

    /* Render Bottom Player Dock */
    player_dock_render(sw, sh, frame);

    /* Render cola de reproduccion overlay (incluye animacion de cierre) */
    ui_queue_render();

    /* Overlay de salida */
    if (s_exit_requested) {
        const char *exit_msg = ui_tr(STR_EXITING_XMB);
        float ew = (float)gfx_measure_text(exit_msg, UI_FONT_SUBTITLE);
        float eh = gfx_get_text_height(UI_FONT_SUBTITLE);
        gfx_draw_rect(0, sh / 2 - 60, sw, 120, TH_ACTIVE_BG);
        gfx_draw_rect_outline(0, sh / 2 - 60, sw, 120, TH_BORDER_LT, 3);
        gfx_draw_text(((float)sw - ew) * 0.5f, (float)sh * 0.5f - eh * 0.5f, exit_msg, UI_FONT_SUBTITLE, TH_ACTIVE_TEXT);
    }
}

/* ── ui_get_state_name ───────────────────────────────────────────── */
const char *ui_get_state_name(AppState state)
{
    switch (state) {
        case STATE_HOME:        return "STATE_HOME (Home)";
        case STATE_SEARCH:      return "STATE_SEARCH (Search)";
        case STATE_LIBRARY:     return "STATE_LIBRARY (Library)";
        case STATE_RECENT:      return "STATE_RECENT (Recent)";
        case STATE_UNRELEASED:  return "STATE_UNRELEASED (Unreleased)";
        case STATE_SETTINGS:    return "STATE_SETTINGS (Settings)";
        case STATE_ABOUT:       return "STATE_ABOUT (About)";
        case STATE_DONATE:      return "STATE_DONATE (Donate)";
        case STATE_PLAYING:     return "STATE_PLAYING (Reproduciendo)";
        case STATE_QUEUE:       return "STATE_QUEUE (Cola de Reproduccion)";
        default:                return "STATE_UNKNOWN";
    }
}

/* ── ui_should_exit ──────────────────────────────────────────────── */
bool ui_should_exit(void)
{
    return s_exit_requested;
}
