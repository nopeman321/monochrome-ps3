/*
 * Monochrome PS3 v3.0.0 - Main Entrypoint (PSL1GHT v2)
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <time.h>
#include <sys/process.h>
#include <sysutil/sysutil.h>

#include "monochrome.h"

SYS_PROCESS_PARAM(1001, 0x100000);
#include "platform.h"
#include "ui.h"
#include "app_state.h"
#include "http_client.h"
#include "audio_engine.h"
#include "cover_art.h"
#include "net_hal.h"
#include "gfx_engine.h"
#include "ui_theme.h"
#include "session_pairing.h"

int main(int argc, const char *argv[])
{
    (void)argc;
    (void)argv;

    app_state_init();
    app_state_load_config();
    app_state_load_library();
    app_state_scan_offline_cache();

    if (platform_init() != 0) {
        platform_log("[FATAL] platform_init fallo; abortando");
        return -1;
    }

    platform_log("[BUILD] Monochrome PS3 %s | SHA: %s | Built: %s",
                 APP_DISPLAY_VERSION, APP_BUILD_SHA, APP_BUILD_TIME);

    if (net_hal_init() != 0) {
        platform_log("[WARN] net_hal_init fallo; continuando en modo offline");
    }
    http_net_init();

    platform_set_screen_adjust(g_app_state.overscan_x, g_app_state.overscan_y, g_app_state.overscan_scale);
    gfx_set_background_theme((int)g_app_state.bg_theme);
    gfx_set_font_scale(ui_theme_font_scale(g_app_state.font_size_idx));

    cover_art_init();

    if (audio_engine_init() != 0) {
        platform_log("[WARN] audio_engine_init fallo; continuando");
    }
    audio_engine_set_volume(g_app_state.master_volume);

    ui_init();
    ui_render_splash();

    if (!platform_should_exit() && !ui_should_exit() && !app_state_has_valid_session()) {
        ui_render_session_gate(false);
    }

    long frame = 0;
    uint64_t total_render_time_usec = 0;
    uint64_t sample_frames = 0;
    uint64_t sample_time_usec = 0;

    while (1) {
        uint64_t t0 = platform_get_time_usec();

        sysUtilCheckCallback();
        if (platform_should_exit() || ui_should_exit()) {
            platform_log("[EXIT] Salida detectada -> Retorno inmediato al XMB");
            break;
        }

        if (platform_is_overlay_open()) {
            platform_flip();
            continue;
        }

        InputAction act = platform_poll_input();
        ui_handle_input(act);

        if (ui_should_exit()) {
            break;
        }

        if (ui_consume_session_gate_request()) {
            ui_render_session_gate(true);
            continue;
        }

        cover_art_process_uploads();
        platform_prepare_frame();
        ui_render(frame);
        platform_flip();

        uint64_t t1 = platform_get_time_usec();
        uint64_t frame_dt = (t1 > t0) ? (t1 - t0) : 0;
        total_render_time_usec += frame_dt;
        sample_time_usec += frame_dt;
        sample_frames++;

        if (sample_frames >= 300) {
            float avg_ms = (float)sample_time_usec / (float)sample_frames / 1000.0f;
            float fps = (avg_ms > 0.0f) ? (1000.0f / avg_ms) : 60.0f;
            platform_log("[PERF] Frame %ld | Seccion: %s | Frame time: %.2f ms (%.1f FPS)",
                         frame, ui_get_active_section_name(), avg_ms, fps);
            sample_frames = 0;
            sample_time_usec = 0;
        }

        frame++;
    }

    app_state_save_config();
    app_state_save_library();

    float overall_avg_ms = (frame > 0) ? ((float)total_render_time_usec / (float)frame / 1000.0f) : 0.0f;
    platform_log("[PERF] Resumen total: %ld frames presentados, media: %.2f ms", frame, overall_avg_ms);

    audio_engine_shutdown();
    cover_art_shutdown();
    http_net_shutdown();
    ui_shutdown();
    platform_shutdown();
    net_hal_shutdown();
    sysProcessExit(0);
    return 0;
}
