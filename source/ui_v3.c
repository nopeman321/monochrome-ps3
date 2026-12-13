/*
 * Monochrome PS3 v3.0.0 - UI v3 Shell Coordinator
 * - Two-pass Shell rendering: shell_render_backdrop() -> content -> player_dock_render()
 *   -> shell_render_rail_overlay() -> ui_queue_render()
 * - Non-blocking Splash Screen: starts initial catalog fetch in background and auto-advances after 1.6s
 * - Live Volume Toast HUD: detects Right Stick Y volume changes and displays an animated pill for 1.5s
 * - 2D Grid D-Pad Left support for Home, Search & Library Album/Artist grids
 * - Clean v3.0.0 API (no legacy AppState enum)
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

#define SPLASH_AUTO_ADVANCE_US 1600000ULL
#define VOL_TOAST_HOLD_SEC     1.50f
#define VOL_TOAST_FADE_SEC     0.32f

/* ── Estado de UI v3 ─────────────────────────────────────────────── */
static bool     s_exit_requested = false;
static bool     s_initial_search_started = false;
static bool     s_session_gate_requested = false;

void ui_request_session_gate(void)
{
    s_session_gate_requested = true;
}

bool ui_consume_session_gate_request(void)
{
    if (s_session_gate_requested) {
        s_session_gate_requested = false;
        return true;
    }
    return false;
}

/* ── Estado del Toast HUD de Volumen ─────────────────────────────── */
static float    s_last_volume = -1.0f;
static float    s_vol_toast_timer = 0.0f;
static float    s_vol_bar_smooth = 0.85f;
static uint64_t s_v3_last_usec = 0ULL;

void ui_init(void)
{
    s_exit_requested = false;
    s_initial_search_started = false;
    s_last_volume = audio_engine_get_volume();
    s_vol_bar_smooth = s_last_volume;
    s_vol_toast_timer = 0.0f;
    s_v3_last_usec = 0ULL;

    ui_home_init();
    ui_search_init();
    ui_library_init();
    ui_settings_init();
    ui_queue_init();
    ui_visualizer_init();

    platform_log("[UI V3] Shell v3.0.0 inicializado (RSX GPU 2D + Overlay Rail + Toast Volumen)");
}

void ui_shutdown(void)
{
    ui_visualizer_shutdown();
    ui_components_shutdown();
}

/* ── Toast HUD de Volumen (esquina superior derecha) ─────────────── */
static void update_and_render_volume_toast(float dt)
{
    float cur_vol = audio_engine_get_volume();
    if (s_last_volume < 0.0f) {
        s_last_volume = cur_vol;
        s_vol_bar_smooth = cur_vol;
    } else if (fabsf(cur_vol - s_last_volume) > 0.004f) {
        s_last_volume = cur_vol;
        s_vol_toast_timer = VOL_TOAST_HOLD_SEC;
    }

    if (s_vol_toast_timer <= 0.0f) {
        return;
    }

    s_vol_toast_timer -= dt;
    if (s_vol_toast_timer < 0.0f) {
        s_vol_toast_timer = 0.0f;
        return;
    }

    s_vol_bar_smooth = ui_anim_exp_lerp(s_vol_bar_smooth, cur_vol, 24.0f, dt, 0.001f);

    float alpha = 1.0f;
    if (s_vol_toast_timer < VOL_TOAST_FADE_SEC) {
        alpha = ui_ease_out_cubic(s_vol_toast_timer / VOL_TOAST_FADE_SEC);
    } else if (VOL_TOAST_HOLD_SEC - s_vol_toast_timer < 0.14f) {
        alpha = ui_ease_out_cubic((VOL_TOAST_HOLD_SEC - s_vol_toast_timer) / 0.14f);
    }
    alpha = ui_clamp01(alpha);

    float pill_w = 316.0f;
    float pill_h = 54.0f;
    float pill_x = (float)VIRT_W - pill_w - 36.0f;
    float pill_y = (float)TOP_BAR_H + 16.0f - (1.0f - alpha) * 10.0f;

    gfx_draw_rect(pill_x, pill_y, pill_w, pill_h, ui_color_scale_alpha(TH_MODAL_BG, alpha));
    gfx_draw_rect_outline(pill_x, pill_y, pill_w, pill_h, ui_color_scale_alpha(TH_ACCENT_LT, alpha), 2.0f);
    gfx_draw_rect(pill_x, pill_y, 5.0f, pill_h, ui_color_scale_alpha(TH_ACCENT, alpha));

    int pct = (int)(cur_vol * 100.0f + 0.5f);
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;

    char pct_str[32];
    if (pct == 0) {
        snprintf(pct_str, sizeof(pct_str), "%s", ui_tr(STR_VOL_MUTED));
    } else {
        snprintf(pct_str, sizeof(pct_str), "%d%%", pct);
    }

    float lbl_y = pill_y + 9.0f;
    gfx_draw_text(pill_x + 18.0f, lbl_y, ui_tr(STR_VOL_TOAST_LABEL), 15.0f,
                  ui_color_scale_alpha(TH_TEXT, alpha));

    int pw = gfx_measure_text(pct_str, 15.0f);
    gfx_draw_text(pill_x + pill_w - 18.0f - (float)pw, lbl_y, pct_str, 15.0f,
                  ui_color_scale_alpha(TH_ACCENT_LT, alpha));

    float bar_x = pill_x + 18.0f;
    float bar_y = pill_y + 34.0f;
    float bar_w = pill_w - 36.0f;
    float bar_h = 8.0f;

    gfx_draw_rect(bar_x, bar_y, bar_w, bar_h, ui_color_scale_alpha(TH_SURFACE_2, alpha));
    gfx_draw_rect_outline(bar_x, bar_y, bar_w, bar_h, ui_color_scale_alpha(TH_BORDER, alpha), 1.0f);

    float fill_w = bar_w * ui_clamp01(s_vol_bar_smooth);
    if (fill_w > 0.5f) {
        gfx_draw_rect(bar_x, bar_y, fill_w, bar_h, ui_color_scale_alpha(TH_ACCENT, alpha));
    }
}

/* ── ui_render_splash (No bloqueante, auto-avance tras 1.6s) ─────── */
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
    int splash_frames = 0;

    while (1) {
        if (splash_frames < 3) {
            platform_log("[SPLASH DBG] frame=%d t_start=%llu now=%llu",
                         splash_frames, (unsigned long long)t_start,
                         (unsigned long long)platform_get_time_usec());
            splash_frames++;
        }
        sysUtilCheckCallback();
        if (platform_should_exit()) {
            platform_log("[EXIT] Salida al XMB detectada en Splash");
            s_exit_requested = true;
            break;
        }
        if (platform_is_overlay_open()) {
            platform_flip();
            continue;
        }

        if (!s_initial_search_started && net_hal_is_connected()) {
            s_initial_search_started = true;
            ui_search_start_initial("daft");
        }
        ui_search_update();
        cover_art_process_uploads();

        uint64_t now = platform_get_time_usec();
        uint64_t elapsed = now - t_start;
        float t_in = fminf(1.0f, (float)elapsed / 950000.0f);
        float ease = ui_ease_out_cubic(t_in);
        float sub_ease = ui_ease_out_cubic(ui_clamp01(((float)elapsed - 180000.0f) / 650000.0f));

        bool has_session = app_state_has_valid_session();
        if (has_session && !exiting_splash && elapsed >= SPLASH_AUTO_ADVANCE_US) {
            exiting_splash = true;
            t_exit = now;
        }

        float exit_fade = 1.0f;
        if (exiting_splash) {
            float et = (float)(now - t_exit) / 220000.0f;
            if (et >= 1.0f) break;
            exit_fade = 1.0f - ui_ease_out_cubic(et);
        }

        float fade = ease * exit_fade;
        uint8_t a = (uint8_t)(fade * 255.0f);
        uint8_t sub_a = (uint8_t)(sub_ease * exit_fade * 255.0f);
        float prompt_pulse = (elapsed > 950000ULL)
            ? (0.60f + 0.40f * ui_sin_lut((float)(elapsed - 950000ULL) / 340000.0f))
            : sub_ease;
        uint8_t prompt_a = (uint8_t)(prompt_pulse * exit_fade * 255.0f);

        gfx_set_background_dim(fade);
        platform_prepare_frame();

        float title_w = (float)gfx_measure_text(title_str, title_sz);
        float sub_w   = (float)gfx_measure_text(sub_str, sub_sz);
        float foot_w  = (float)gfx_measure_text(footer, foot_sz);

        float title_y = 408.0f + (1.0f - ease) * 18.0f;
        float sub_y   = 508.0f + (1.0f - sub_ease) * 10.0f;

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
            if (act != ACT_NONE && (has_session || elapsed >= 350000ULL)) {
                exiting_splash = true;
                t_exit = now;
            }
        }
    }

    gfx_set_background_dim(1.0f);
}

/* ── ui_handle_input ─────────────────────────────────────────────── */
void ui_handle_input(InputAction act)
{
    if (act == ACT_NONE) return;

    /* Si cola abierta, priorizar su input (incluyendo ACT_L2 para modo Repeat) */
    if (g_app_state.right_drawer_open) {
        ui_queue_handle_input(act);
        return;
    }

    /* Global L2/R2 scrubbing across all screens (guarded against OSK & Queue) */
    if ((act == ACT_L2 || act == ACT_R2) && g_app_state.has_current_track &&
        !(g_app_state.active_section == SEC_SEARCH && ui_search_is_keyboard_open())) {
        float p = audio_engine_get_progress();
        p += (act == ACT_R2) ? 0.03f : -0.03f;
        if (p < 0.0f) p = 0.0f;
        if (p > 1.0f) p = 1.0f;
        audio_engine_seek(p);
        return;
    }

    /* Si visualizador fullscreen activo, delegar todo a ui_visualizer */
    if (g_app_state.visualizer_fullscreen) {
        ui_visualizer_handle_input(act);
        return;
    }

    /* En SEC_SEARCH con foco en contenido principal:
     * Solo absorber SQUARE/TRIANGLE/START cuando el teclado virtual está abierto */
    if (g_app_state.active_section == SEC_SEARCH && g_app_state.focus_zone == ZONE_MAIN_CONTENT &&
        act != ACT_L1 && act != ACT_R1 &&
        (ui_search_is_keyboard_open() ||
         (act != ACT_SQUARE && act != ACT_TRIANGLE && act != ACT_START))) {
        ui_search_handle_input(act);
        return;
    }

    /* En SEC_HOME o SEC_LIBRARY con foco en contenido principal, delegar ACT_LEFT a la vista
     * para soportar movimiento horizontal en cuadrículas 2D antes de abrir el Left Rail en col 0 */
    if (g_app_state.focus_zone == ZONE_MAIN_CONTENT && act == ACT_LEFT) {
        if (g_app_state.active_section == SEC_HOME) {
            ui_home_handle_input(act);
            return;
        }
        if (g_app_state.active_section == SEC_LIBRARY) {
            ui_library_handle_input(act);
            return;
        }
    }

    /* START: conmuta reproducción/pausa */
    if (act == ACT_START) {
        if (g_app_state.has_current_track) {
            if (audio_engine_is_playing()) audio_engine_pause();
            else audio_engine_resume();
        }
        return;
    }

    /* ACT_TRIANGLE: abrir/cerrar cola de reproduccion */
    if (act == ACT_TRIANGLE) {
        ui_queue_handle_input(act);
        return;
    }

    /* ACT_SQUARE: toggle visualizador fullscreen */
    if (act == ACT_SQUARE) {
        ui_visualizer_handle_input(act);
        return;
    }

    /* Delegar navegacion por zonas al shell */
    if (shell_handle_input(act)) {
        return;
    }

    /* Delegar input a las vistas de contenido solo con foco en MAIN_CONTENT */
    if (g_app_state.focus_zone == ZONE_MAIN_CONTENT) {
        if (g_app_state.active_section == SEC_HOME) ui_home_handle_input(act);
        else if (g_app_state.active_section == SEC_SEARCH) ui_search_handle_input(act);
        else if (g_app_state.active_section == SEC_SETTINGS) ui_settings_handle_input(act);
        else if (g_app_state.active_section == SEC_LIBRARY ||
                 g_app_state.active_section == SEC_PLAYLISTS ||
                 g_app_state.active_section == SEC_INSTANCES) {
            ui_library_handle_input(act);
        }
    }
}

/* ── Render del área central según sección activa ────────────────── */
static void render_main_content(int sw, int sh, long frame)
{
    (void)sw; (void)sh; (void)frame;
    int x0, y0, x1, y1;
    shell_get_main_area(&x0, &y0, &x1, &y1);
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
        case SEC_SEARCH:
            ui_search_render();
            break;
        case SEC_SETTINGS:
            ui_settings_render();
            break;
        default:
            gfx_draw_text((float)cx, (float)cy, ui_tr(STR_SCREEN_UNAVAILABLE), 16.0f, TH_TEXT_DIM);
            break;
    }
}

/* ── ui_render ───────────────────────────────────────────────────── */
void ui_render(long frame)
{
    int sw = VIRT_W;
    int sh = VIRT_H;
    float dt = ui_anim_dt(&s_v3_last_usec);

    if (!s_initial_search_started && net_hal_is_connected()) {
        s_initial_search_started = true;
        ui_search_start_initial("daft");
    }

    /* Auto-advance queue when current track finishes */
    if (audio_engine_consume_finished() && g_app_state.queue_count > 0 &&
        (g_app_state.queue_index + 1 < g_app_state.queue_count ||
         g_app_state.repeat_mode == REPEAT_ALL ||
         g_app_state.repeat_mode == REPEAT_ONE)) {
        AppTrack next_trk;
        if (app_state_queue_next(&next_trk)) {
            audio_engine_play_track(next_trk.id, next_trk.title);
            if (next_trk.cover_url[0]) {
                cover_art_load(next_trk.cover_url, g_app_state.cover_mode);
            }
        }
    }

    if (g_app_state.visualizer_fullscreen) {
        ui_visualizer_render();
        update_and_render_volume_toast(dt);

        if (s_exit_requested) {
            const char *exit_msg = ui_tr(STR_EXITING_XMB);
            float ew = (float)gfx_measure_text(exit_msg, UI_FONT_SUBTITLE);
            float eh = gfx_get_text_height(UI_FONT_SUBTITLE);
            gfx_draw_rect(0, sh / 2 - 60, sw, 120, TH_ACTIVE_BG);
            gfx_draw_rect_outline(0, sh / 2 - 60, sw, 120, TH_BORDER_LT, 3.0f);
            gfx_draw_text(((float)sw - ew) * 0.5f, (float)sh * 0.5f - eh * 0.5f,
                          exit_msg, UI_FONT_SUBTITLE, TH_ACTIVE_TEXT);
        }
        return;
    }

    ui_search_update();

    /* 1. Shell Backdrop (Top Bar + Left Rail colapsado) */
    shell_render_backdrop(sw, sh, frame);

    /* 2. Área central fija (x0 = 82 px, cero reflow) */
    render_main_content(sw, sh, frame);

    /* 3. Bottom Player Dock */
    player_dock_render(sw, sh, frame);

    /* 4. Left Rail Overlay (scrim + rail expandido flotando sobre el contenido) */
    shell_render_rail_overlay(sw, sh, frame);

    /* 5. Cola de reproducción lateral derecha */
    ui_queue_render();

    /* 6. Toast HUD de Volumen en vivo */
    update_and_render_volume_toast(dt);

    /* 7. Overlay de salida al XMB */
    if (s_exit_requested) {
        const char *exit_msg = ui_tr(STR_EXITING_XMB);
        float ew = (float)gfx_measure_text(exit_msg, UI_FONT_SUBTITLE);
        float eh = gfx_get_text_height(UI_FONT_SUBTITLE);
        gfx_draw_rect(0, sh / 2 - 60, sw, 120, TH_ACTIVE_BG);
        gfx_draw_rect_outline(0, sh / 2 - 60, sw, 120, TH_BORDER_LT, 3.0f);
        gfx_draw_text(((float)sw - ew) * 0.5f, (float)sh * 0.5f - eh * 0.5f,
                      exit_msg, UI_FONT_SUBTITLE, TH_ACTIVE_TEXT);
    }
}

const char *ui_get_active_section_name(void)
{
    if (g_app_state.visualizer_fullscreen) return "VISUALIZER_FULLSCREEN";
    switch (g_app_state.active_section) {
        case SEC_SEARCH:    return "SEC_SEARCH";
        case SEC_HOME:      return "SEC_HOME";
        case SEC_LIBRARY:   return "SEC_LIBRARY";
        case SEC_PLAYLISTS: return "SEC_PLAYLISTS";
        case SEC_INSTANCES: return "SEC_INSTANCES";
        case SEC_SETTINGS:  return "SEC_SETTINGS";
        default:            return "SEC_UNKNOWN";
    }
}

bool ui_should_exit(void)
{
    return s_exit_requested;
}
