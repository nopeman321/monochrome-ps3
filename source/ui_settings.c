/*
 * Monochrome PS3 - Tabbed Settings View (Phase 3 Part 1)
 * Divided via L1/R1 (shell_get_settings_tab) into 3 spacious tabs with zero overlap up to 160% font:
 * - Tab 0 (APARIENCIA): Language, Background, Accent (16 swatches), Font Size, Safe Area Scale,
 *   Overscan X, Overscan Y, Reset Safe Area
 * - Tab 1 (RED Y AUDIO): Master Volume (0-100%), Default Repeat Mode, Visualizer Preset,
 *   HTTP Timeout, HTTP Retries, HDD FLAC Cache stats + Clear, Cover Art LRU Clear
 * - Tab 2 (SISTEMA): Dynamic font-spaced net_hal Telemetry + DualShock 3 Controls Guide
 */

#include "ui_settings.h"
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
#include "ui.h"
#include "platform.h"
#include "http_client.h"
#include "audio_engine.h"
#include "cover_art.h"
#include "net_hal.h"

#define TAB0_ROW_COUNT 8
#define TAB1_ROW_COUNT 8

static int      s_sel[3] = { 0, 0, 0 };
static int      s_last_tab = 0;
static UiSpring s_sel_y_spring;
static UiSpring s_swatch_x_spring;
static UiSpring s_slider_spring;
static bool     s_set_anim_init = false;
static uint64_t s_set_last_usec = 0ULL;

static const char *net_state_label(NetHalState st)
{
    switch (st) {
        case NET_HAL_DISCONNECTED: return ui_tr(STR_TEL_NET_DISCONNECTED);
        case NET_HAL_CONNECTING:   return ui_tr(STR_TEL_NET_CONNECTING);
        case NET_HAL_IP_OBTAINED:  return ui_tr(STR_TEL_NET_IP_OBTAINED);
        case NET_HAL_ERROR:        return ui_tr(STR_TEL_NET_ERROR);
        default:                   return ui_tr(STR_TEL_NET_UNKNOWN);
    }
}

static const char *repeat_mode_str(RepeatMode m)
{
    switch (m) {
        case REPEAT_ALL: return ui_tr(STR_REPEAT_ALL);
        case REPEAT_ONE: return ui_tr(STR_REPEAT_ONE);
        case REPEAT_OFF:
        default:         return ui_tr(STR_REPEAT_OFF);
    }
}

void ui_settings_init(void)
{
    s_sel[0] = 0;
    s_sel[1] = 0;
    s_sel[2] = 0;
    s_last_tab = 0;
    s_set_anim_init = false;
    s_set_last_usec = 0ULL;
}

static void render_tab0_appearance(int cx, int cy, int content_w, float dt)
{
    int row_h = 68;
    int row_gap = 12;
    int row_step = row_h + row_gap;
    int cur_sel = s_sel[0];

    float target_sel_y = (float)(cy + cur_sel * row_step);
    float target_ratio = (g_app_state.overscan_scale - 0.75f) / 0.25f;
    target_ratio = ui_clamp01(target_ratio);

    int acc_idx = g_app_state.accent_color_idx;
    if (acc_idx < 0 || acc_idx >= ACCENT_PALETTE_COUNT) acc_idx = 0;
    int sw_size = 20;
    int sw_gap = 5;
    int strip_w = ACCENT_PALETTE_COUNT * sw_size + (ACCENT_PALETTE_COUNT - 1) * sw_gap;
    int strip_x = cx + content_w - strip_w - 24;
    float target_swatch_x = (float)(strip_x + acc_idx * (sw_size + sw_gap));

    if (!s_set_anim_init) {
        ui_spring_init(&s_sel_y_spring, target_sel_y, 980.0f, 0.92f);
        ui_spring_init(&s_swatch_x_spring, target_swatch_x, 980.0f, 0.92f);
        ui_spring_init(&s_slider_spring, target_ratio, 820.0f, 0.94f);
        s_set_anim_init = true;
    } else {
        s_sel_y_spring.target = target_sel_y;
        s_swatch_x_spring.target = target_swatch_x;
        s_slider_spring.target = target_ratio;
        ui_spring_step(&s_sel_y_spring, dt);
        ui_spring_step(&s_swatch_x_spring, dt);
        ui_spring_step(&s_slider_spring, dt);
    }

    for (int r = 0; r < TAB0_ROW_COUNT; r++) {
        int ry = cy + r * row_step;
        gfx_draw_rect(cx, ry, content_w, row_h, TH_SURFACE);
        gfx_draw_rect(cx, ry + row_h - 1, content_w, 1, TH_BORDER);
    }

    if (g_app_state.focus_zone == ZONE_MAIN_CONTENT) {
        gfx_draw_rect((float)cx, s_sel_y_spring.value, (float)content_w, (float)row_h, TH_SURFACE_FOCUS);
        gfx_draw_rect_outline((float)cx, s_sel_y_spring.value, (float)content_w, (float)row_h, TH_BORDER_LT, 2.0f);
        gfx_draw_rect((float)cx, s_sel_y_spring.value, 6.0f, (float)row_h, TH_ACCENT);
    }

    float row_font = UI_FONT_BODY;
    float row_th = gfx_get_text_height(row_font);
    float ty_off = ((float)row_h - row_th) * 0.5f;
    char line[256];

    /* Row 0: Language */
    int lang_idx = (int)g_app_state.language;
    if (lang_idx < 0 || lang_idx >= LANG_COUNT) lang_idx = LANG_ES;
    snprintf(line, sizeof(line), "%s:   < %s >", ui_tr(STR_SET_LANGUAGE), ui_tr_lang_name((AppLanguage)lang_idx));
    gfx_draw_text_clipped((float)(cx + 22), (float)cy + ty_off, (float)(content_w - 44), line, row_font, (cur_sel == 0) ? TH_TEXT : TH_TEXT_DIM);
    cy += row_step;

    /* Row 1: Background Theme */
    static const UiStringId k_bg_ids[BG_THEME_COUNT] = { STR_BG_FRACTURE, STR_BG_MATTE, STR_BG_CHROME, STR_BG_BLACK };
    int theme_idx = (int)g_app_state.bg_theme;
    if (theme_idx < 0 || theme_idx >= BG_THEME_COUNT) theme_idx = 0;
    snprintf(line, sizeof(line), "%s:   < %s >", ui_tr(STR_SET_BG_THEME), ui_tr(k_bg_ids[theme_idx]));
    gfx_draw_text_clipped((float)(cx + 22), (float)cy + ty_off, (float)(content_w - 44), line, row_font, (cur_sel == 1) ? TH_TEXT : TH_TEXT_DIM);
    cy += row_step;

    /* Row 2: Highlight Accent Color */
    snprintf(line, sizeof(line), "%s:   < %s >", ui_tr(STR_SET_ACCENT_COLOR), ui_theme_accent_name(acc_idx));
    gfx_draw_text_clipped((float)(cx + 22), (float)cy + ty_off, (float)(strip_x - cx - 40), line, row_font, (cur_sel == 2) ? TH_TEXT : TH_TEXT_DIM);
    int strip_y = cy + (row_h - sw_size) / 2;
    for (int c = 0; c < ACCENT_PALETTE_COUNT; c++) {
        int sx = strip_x + c * (sw_size + sw_gap);
        gfx_draw_rect(sx, strip_y, sw_size, sw_size, ui_theme_accent_color(c));
        gfx_draw_rect_outline(sx, strip_y, sw_size, sw_size, TH_BORDER, 1.0f);
    }
    gfx_draw_rect_outline(s_swatch_x_spring.value - 3.0f, (float)(strip_y - 3), (float)(sw_size + 6), (float)(sw_size + 6), TH_TEXT, 2.0f);
    cy += row_step;

    /* Row 3: Font Size */
    int fz_idx = g_app_state.font_size_idx;
    if (fz_idx < 0 || fz_idx >= FONT_SIZE_PRESET_COUNT) fz_idx = 2;
    snprintf(line, sizeof(line), "%s:   < %s >", ui_tr(STR_SET_FONT_SIZE), ui_theme_font_label(fz_idx));
    gfx_draw_text_clipped((float)(cx + 22), (float)cy + ty_off, (float)(content_w - 44), line, row_font, (cur_sel == 3) ? TH_TEXT : TH_TEXT_DIM);
    cy += row_step;

    /* Row 4: Safe Area Scaling */
    int pct = (int)(g_app_state.overscan_scale * 100.0f + 0.5f);
    int slider_w = 240, slider_h = 12;
    int slider_x = cx + content_w - slider_w - 24;
    int slider_y = cy + (row_h - slider_h) / 2;
    snprintf(line, sizeof(line), "%s:   < %d%% (%.2fx) >", ui_tr(STR_SET_SAFE_AREA), pct, g_app_state.overscan_scale);
    gfx_draw_text_clipped((float)(cx + 22), (float)cy + ty_off, (float)(slider_x - cx - 40), line, row_font, (cur_sel == 4) ? TH_TEXT : TH_TEXT_DIM);
    gfx_draw_rect(slider_x, slider_y, slider_w, slider_h, TH_SURFACE_2);
    gfx_draw_rect_outline(slider_x, slider_y, slider_w, slider_h, TH_BORDER, 1.0f);
    int fill_w = (int)(s_slider_spring.value * (float)slider_w);
    if (fill_w > 0) gfx_draw_rect(slider_x, slider_y, fill_w, slider_h, (cur_sel == 4) ? TH_ACCENT : TH_TEXT_DIM);
    cy += row_step;

    /* Row 5: Overscan Offset X */
    snprintf(line, sizeof(line), "Offset Horizontal (Overscan X):   < %+d px >", g_app_state.overscan_x);
    gfx_draw_text_clipped((float)(cx + 22), (float)cy + ty_off, (float)(content_w - 44), line, row_font, (cur_sel == 5) ? TH_TEXT : TH_TEXT_DIM);
    cy += row_step;

    /* Row 6: Overscan Offset Y */
    snprintf(line, sizeof(line), "Offset Vertical (Overscan Y):   < %+d px >", g_app_state.overscan_y);
    gfx_draw_text_clipped((float)(cx + 22), (float)cy + ty_off, (float)(content_w - 44), line, row_font, (cur_sel == 6) ? TH_TEXT : TH_TEXT_DIM);
    cy += row_step;

    /* Row 7: Reset Safe Area */
    gfx_draw_text_clipped((float)(cx + 22), (float)cy + ty_off, (float)(content_w - 44),
                          ui_tr(STR_SET_RESET_SAFE_AREA), row_font, (cur_sel == 7) ? TH_ACCENT_LT : TH_TEXT_DIM);
}

static void render_tab1_audio_net(int cx, int cy, int content_w, float dt)
{
    int row_h = 68;
    int row_gap = 10;
    int row_step = row_h + row_gap;
    int cur_sel = s_sel[1];

    float target_sel_y = (float)(cy + cur_sel * row_step);
    float vol = audio_engine_get_volume();
    if (!s_set_anim_init) {
        ui_spring_init(&s_sel_y_spring, target_sel_y, 980.0f, 0.92f);
        ui_spring_init(&s_slider_spring, vol, 820.0f, 0.94f);
        s_set_anim_init = true;
    } else {
        s_sel_y_spring.target = target_sel_y;
        s_slider_spring.target = vol;
        ui_spring_step(&s_sel_y_spring, dt);
        ui_spring_step(&s_slider_spring, dt);
    }

    for (int r = 0; r < TAB1_ROW_COUNT; r++) {
        int ry = cy + r * row_step;
        gfx_draw_rect(cx, ry, content_w, row_h, TH_SURFACE);
        gfx_draw_rect(cx, ry + row_h - 1, content_w, 1, TH_BORDER);
    }

    if (g_app_state.focus_zone == ZONE_MAIN_CONTENT) {
        gfx_draw_rect((float)cx, s_sel_y_spring.value, (float)content_w, (float)row_h, TH_SURFACE_FOCUS);
        gfx_draw_rect_outline((float)cx, s_sel_y_spring.value, (float)content_w, (float)row_h, TH_BORDER_LT, 2.0f);
        gfx_draw_rect((float)cx, s_sel_y_spring.value, 6.0f, (float)row_h, TH_ACCENT);
    }

    float row_font = UI_FONT_BODY;
    float row_th = gfx_get_text_height(row_font);
    float ty_off = ((float)row_h - row_th) * 0.5f;
    char line[256];

    /* Row 0: Master Volume */
    int vpct = (int)(vol * 100.0f + 0.5f);
    int slider_w = 240, slider_h = 12;
    int slider_x = cx + content_w - slider_w - 24;
    int slider_y = cy + (row_h - slider_h) / 2;
    snprintf(line, sizeof(line), "%s:   < %d%% >", ui_tr(STR_VOL_TOAST_LABEL), vpct);
    gfx_draw_text_clipped((float)(cx + 22), (float)cy + ty_off, (float)(slider_x - cx - 40), line, row_font, (cur_sel == 0) ? TH_TEXT : TH_TEXT_DIM);
    gfx_draw_rect(slider_x, slider_y, slider_w, slider_h, TH_SURFACE_2);
    gfx_draw_rect_outline(slider_x, slider_y, slider_w, slider_h, TH_BORDER, 1.0f);
    int fill_w = (int)(ui_clamp01(s_slider_spring.value) * (float)slider_w);
    if (fill_w > 0) gfx_draw_rect(slider_x, slider_y, fill_w, slider_h, (cur_sel == 0) ? TH_ACCENT : TH_TEXT_DIM);
    cy += row_step;

    /* Row 1: Repeat Mode */
    snprintf(line, sizeof(line), "%s:   < %s >", ui_tr(STR_QUEUE_HINT_REPEAT), repeat_mode_str(g_app_state.repeat_mode));
    gfx_draw_text_clipped((float)(cx + 22), (float)cy + ty_off, (float)(content_w - 44), line, row_font, (cur_sel == 1) ? TH_TEXT : TH_TEXT_DIM);
    cy += row_step;

    /* Row 2: Visualizer Preset */
    static const UiStringId k_viz_ids[VIZ_MODE_COUNT] = { STR_VIZ_BARS, STR_VIZ_TOPO, STR_VIZ_RADIAL, STR_VIZ_OSC };
    int viz_idx = (int)g_app_state.visualizer_mode;
    if (viz_idx < 0 || viz_idx >= VIZ_MODE_COUNT) viz_idx = 0;
    snprintf(line, sizeof(line), "%s:   < %s >", ui_tr(STR_SET_VISUALIZER), ui_tr(k_viz_ids[viz_idx]));
    gfx_draw_text_clipped((float)(cx + 22), (float)cy + ty_off, (float)(content_w - 44), line, row_font, (cur_sel == 2) ? TH_TEXT : TH_TEXT_DIM);
    cy += row_step;

    /* Row 3: HTTP Timeout */
    snprintf(line, sizeof(line), "%s:   < %u ms (%u s) >",
             ui_tr(STR_SET_HTTP_TIMEOUT), g_app_state.http_timeout_ms, g_app_state.http_timeout_ms / 1000u);
    gfx_draw_text_clipped((float)(cx + 22), (float)cy + ty_off, (float)(content_w - 44), line, row_font, (cur_sel == 3) ? TH_TEXT : TH_TEXT_DIM);
    cy += row_step;

    /* Row 4: HTTP Max Retries */
    snprintf(line, sizeof(line), "HTTP Max Retries:   < %u >", g_app_state.http_max_retries);
    gfx_draw_text_clipped((float)(cx + 22), (float)cy + ty_off, (float)(content_w - 44), line, row_font, (cur_sel == 4) ? TH_TEXT : TH_TEXT_DIM);
    cy += row_step;

    /* Row 5: HDD Offline FLAC Cache Stats + Clear Action */
    double mb = (double)g_app_state.offline_cache_bytes / (1024.0 * 1024.0);
    snprintf(line, sizeof(line), "Caché FLAC HDD: %u archivos (%.1f MB)   [ X : LIMPIAR CACHÉ FLAC ]",
             g_app_state.offline_cache_files, mb);
    gfx_draw_text_clipped((float)(cx + 22), (float)cy + ty_off, (float)(content_w - 44), line, row_font, (cur_sel == 5) ? TH_ACCENT_LT : TH_TEXT_DIM);
    cy += row_step;

    /* Row 6: Cover Art LRU Cache Clear Action */
    snprintf(line, sizeof(line), "Caché de Carátulas RAM (%d slots LRU)   [ X : LIMPIAR CARÁTULAS ]", MAX_COVER_CACHE);
    gfx_draw_text_clipped((float)(cx + 22), (float)cy + ty_off, (float)(content_w - 44), line, row_font, (cur_sel == 6) ? TH_ACCENT_LT : TH_TEXT_DIM);
    cy += row_step;

    /* Row 7: Monochrome Audio Session Pairing / Renewal */
    bool sess_ok = app_state_has_valid_session();
    snprintf(line, sizeof(line), "%s: %s   %s",
             ui_tr(STR_SET_SESSION),
             sess_ok ? ui_tr(STR_SET_SESSION_ACTIVE) : ui_tr(STR_SET_SESSION_NONE),
             ui_tr(STR_SET_SESSION_ACTION));
    gfx_draw_text_clipped((float)(cx + 22), (float)cy + ty_off, (float)(content_w - 44), line, row_font, (cur_sel == 7) ? TH_ACCENT_LT : TH_TEXT_DIM);
}

static void render_tab2_system_controls(int cx, int cy, int content_w, int y1)
{
    NetHalTelemetry tel;
    net_hal_get_telemetry(&tel);

    float tel_font = 16.0f;
    float tel_step = gfx_get_text_height(tel_font) + 8.0f;
    int box_h = (int)(54.0f + tel_step * 7.0f);
    if (box_h > 320) box_h = 320;

    gfx_draw_rect(cx, cy, content_w, box_h, TH_SURFACE);
    gfx_draw_rect_outline(cx, cy, content_w, box_h, TH_BORDER, 1.0f);
    gfx_push_clip_rect((float)cx + 4.0f, (float)cy + 4.0f, (float)content_w - 8.0f, (float)box_h - 8.0f);

    gfx_draw_text_clipped((float)(cx + 22), (float)(cy + 14), (float)(content_w - 44),
                          ui_tr(STR_TEL_HEADER), UI_FONT_MICRO, TH_TEXT);

    float sy = (float)cy + 46.0f;
    char line[256];

    snprintf(line, sizeof(line), ui_tr(STR_TEL_BUILD_FMT), APP_BUILD_SHA, APP_BUILD_TIME);
    gfx_draw_text_clipped((float)(cx + 22), sy, (float)(content_w - 44), line, tel_font, TH_TEXT_DIM); sy += tel_step;

    snprintf(line, sizeof(line), "TITLE ID: MONO00024  (CONTENT ID: UP0001-MONO00024_00)");
    gfx_draw_text_clipped((float)(cx + 22), sy, (float)(content_w - 44), line, tel_font, TH_TEXT_DIM); sy += tel_step;

    snprintf(line, sizeof(line), "NETCTL: %s  |  IP: %s%s",
             net_state_label(tel.state),
             tel.ip_str[0] ? tel.ip_str : "0.0.0.0",
             net_hal_is_menu_paused() ? ui_tr(STR_TEL_XMB_PAUSE) : "");
    gfx_draw_text_clipped((float)(cx + 22), sy, (float)(content_w - 44), line, tel_font,
                          (tel.state == NET_HAL_IP_OBTAINED) ? TH_TEXT : TH_TEXT_DIM);
    sy += tel_step;

    snprintf(line, sizeof(line), "DNS: %s -> %s  |  h_errno: %d",
             tel.last_dns_host[0] ? tel.last_dns_host : "-",
             tel.last_dns_ip[0] ? tel.last_dns_ip : "-",
             tel.last_h_errno);
    gfx_draw_text_clipped((float)(cx + 22), sy, (float)(content_w - 44), line, tel_font, TH_TEXT_DIM); sy += tel_step;

    snprintf(line, sizeof(line), "API: HTTP %d  |  errno: %d  |  %s: %u ms",
             tel.last_http_code, tel.last_net_errno, ui_tr(STR_TEL_LATENCY), tel.last_api_latency_ms);
    gfx_draw_text_clipped((float)(cx + 22), sy, (float)(content_w - 44), line, tel_font, TH_TEXT_DIM); sy += tel_step;

    snprintf(line, sizeof(line), "STREAM: %u kbps  |  %s: %u  |  %s: %u",
             tel.stream_kbps, ui_tr(STR_TEL_RECONNECTS), tel.reconnect_count,
             ui_tr(STR_TEL_UNDERRUNS), tel.ring_underruns);
    gfx_draw_text_clipped((float)(cx + 22), sy, (float)(content_w - 44), line, tel_font, TH_TEXT_DIM); sy += tel_step;

    snprintf(line, sizeof(line), "TIMEOUT: %u ms  |  %s: %s:%d%s (TLS)",
             g_app_state.http_timeout_ms, ui_tr(STR_TEL_SERVER),
             g_app_state.active_api_host, MONO_API_PORT, g_app_state.active_api_base_path);
    gfx_draw_text_clipped((float)(cx + 22), sy, (float)(content_w - 44), line, tel_font, TH_TEXT_DIM);
    gfx_pop_clip_rect();

    cy += box_h + 18;

    /* Controls Guide with DualShock 3 Sprites + Analog Sticks */
    int guide_h = (y1 - 54) - cy;
    if (guide_h < 220) guide_h = 220;
    gfx_draw_rect(cx, cy, content_w, guide_h, TH_SURFACE);
    gfx_draw_rect_outline(cx, cy, content_w, guide_h, TH_BORDER, 1.0f);
    gfx_push_clip_rect((float)cx + 4.0f, (float)cy + 4.0f, (float)content_w - 8.0f, (float)guide_h - 8.0f);
    gfx_draw_text_clipped((float)(cx + 22), (float)(cy + 14), (float)(content_w - 44),
                          ui_tr(STR_GUIDE_HEADER), UI_FONT_MICRO, TH_TEXT);

    int col_w = (content_w - 60) / 2;
    int col_x[2] = { cx + 22, cx + 40 + col_w };
    int gy0 = cy + 48;
    int g_row_h = (guide_h - 60) / 4;
    if (g_row_h < 42) g_row_h = 42;
    int slot_h = g_row_h - 8;
    float glyph_sz = (float)(slot_h - 4);
    if (glyph_sz > 42.0f) glyph_sz = 42.0f;
    if (glyph_sz < 28.0f) glyph_sz = 28.0f;

    typedef struct { Ds3GlyphId g1; Ds3GlyphId g2; bool has_two; UiStringId label; } GuideEntry;
    static const GuideEntry k_guide[8] = {
        { DS3_GLYPH_CROSS,    DS3_GLYPH_CROSS,    false, STR_GUIDE_CROSS },
        { DS3_GLYPH_CIRCLE,   DS3_GLYPH_CIRCLE,   false, STR_GUIDE_CIRCLE },
        { DS3_GLYPH_SQUARE,   DS3_GLYPH_SQUARE,   false, STR_GUIDE_SQUARE },
        { DS3_GLYPH_TRIANGLE, DS3_GLYPH_TRIANGLE, false, STR_GUIDE_TRIANGLE },
        { DS3_GLYPH_L1,       DS3_GLYPH_R1,       true,  STR_GUIDE_L1_R1 },
        { DS3_GLYPH_L2,       DS3_GLYPH_R2,       true,  STR_GUIDE_L2_R2 },
        { DS3_GLYPH_START,    DS3_GLYPH_START,    false, STR_GUIDE_START },
        { DS3_GLYPH_L3,       DS3_GLYPH_R3,       true,  STR_GUIDE_DPAD }
    };

    float g_font = 15.0f;
    float g_th = gfx_get_text_height(g_font);
    for (int i = 0; i < 8; i++) {
        int col = i % 2;
        int row = i / 2;
        float gx = (float)col_x[col];
        float gy = (float)(gy0 + row * g_row_h);
        float slot_w = k_guide[i].has_two ? (glyph_sz * 2.0f + 16.0f) : (glyph_sz + 10.0f);
        gfx_draw_rect(gx, gy, slot_w, (float)slot_h, TH_SURFACE_2);
        gfx_draw_rect_outline(gx, gy, slot_w, (float)slot_h, TH_BORDER, 1.0f);
        float gly_y = gy + ((float)slot_h - glyph_sz) * 0.5f;
        ui_draw_ds3_glyph(k_guide[i].g1, gx + 5.0f, gly_y, glyph_sz, glyph_sz, TH_ACCENT_LT);
        if (k_guide[i].has_two) {
            ui_draw_ds3_glyph(k_guide[i].g2, gx + glyph_sz + 11.0f, gly_y, glyph_sz, glyph_sz, TH_ACCENT_LT);
        }
        float tx_off = slot_w + 14.0f;
        float ty = gy + ((float)slot_h - g_th) * 0.5f;
        gfx_draw_text_clipped(gx + tx_off, ty, (float)col_w - tx_off - 8.0f,
                              ui_tr(k_guide[i].label), g_font, TH_TEXT_DIM);
    }
    gfx_pop_clip_rect();
}

void ui_settings_render(void)
{
    float dt = ui_anim_dt(&s_set_last_usec);
    int tab = shell_get_settings_tab();
    if (tab != s_last_tab) {
        s_last_tab = tab;
        s_set_anim_init = false;
        if (tab == 1) app_state_scan_offline_cache();
    }

    int x0, y0, x1, y1;
    shell_get_main_area(&x0, &y0, &x1, &y1);
    float tox = 0.0f, toy = 0.0f;
    shell_get_transition_offset(&tox, &toy);

    int mw = x1 - x0;
    int cx = x0 + 28 + (int)tox;
    int cy = y0 + 18 + (int)toy;
    int content_w = mw - 56;

    static const UiStringId k_tab_hdrs[3] = {
        STR_SET_TAB_APPEARANCE, STR_SET_TAB_NET_AUDIO, STR_SET_TAB_SYSTEM
    };
    char hdr[128];
    snprintf(hdr, sizeof(hdr), "%s %s", ui_tr(STR_SET_HEADER), ui_tr(k_tab_hdrs[tab]));
    gfx_draw_text((float)cx, (float)cy, hdr, UI_FONT_SUBTITLE, TH_TEXT);
    cy += 44;

    if (tab == 0) {
        render_tab0_appearance(cx, cy, content_w, dt);
    } else if (tab == 1) {
        render_tab1_audio_net(cx, cy, content_w, dt);
    } else {
        render_tab2_system_controls(cx, cy, content_w, y1);
    }

    float fy = (float)(y1 - 44);
    float fx = (float)(x0 + 28);
    float hint_text_y = fy + (36.0f - gfx_get_text_height(UI_FONT_MICRO)) * 0.5f;
    fx += (float)gfx_draw_text(fx, hint_text_y, ui_tr(STR_SET_HINT_ADJUST), UI_FONT_MICRO, TH_TEXT_DIM) + 28.0f;
    fx += ui_draw_glyph_hint(DS3_GLYPH_CROSS, fx, fy, 36.0f, ui_tr(STR_SET_HINT_PRESETS), UI_FONT_MICRO, TH_TEXT, TH_TEXT_DIM) + 28.0f;
    fx += ui_draw_glyph_hint(DS3_GLYPH_CIRCLE, fx, fy, 36.0f, ui_tr(STR_SET_HINT_MENU), UI_FONT_MICRO, TH_TEXT, TH_TEXT_DIM) + 28.0f;
    ui_draw_ds3_glyph(DS3_GLYPH_L1, fx, fy, 36.0f, 36.0f, TH_TEXT);
    fx += 40.0f;
    ui_draw_glyph_hint(DS3_GLYPH_R1, fx, fy, 36.0f, ui_tr(STR_SET_HINT_TABS), UI_FONT_MICRO, TH_TEXT, TH_TEXT_DIM);
}

static void settings_adjust_tab0(int row, int dir, bool is_cross)
{
    if (row == 0) {
        int l = ((int)g_app_state.language + LANG_COUNT + dir) % LANG_COUNT;
        g_app_state.language = (AppLanguage)l;
        app_state_save_config();
    } else if (row == 1) {
        int t = ((int)g_app_state.bg_theme + BG_THEME_COUNT + dir) % BG_THEME_COUNT;
        g_app_state.bg_theme = (BgThemeMode)t;
        gfx_set_background_theme(t);
        app_state_save_config();
    } else if (row == 2) {
        int c = (g_app_state.accent_color_idx + ACCENT_PALETTE_COUNT + dir) % ACCENT_PALETTE_COUNT;
        g_app_state.accent_color_idx = c;
        app_state_save_config();
    } else if (row == 3) {
        int fz = (g_app_state.font_size_idx + FONT_SIZE_PRESET_COUNT + dir) % FONT_SIZE_PRESET_COUNT;
        g_app_state.font_size_idx = fz;
        gfx_set_font_scale(ui_theme_font_scale(fz));
        app_state_save_config();
    } else if (row == 4) {
        if (is_cross) {
            int pct = (int)(g_app_state.overscan_scale * 100.0f + 0.5f);
            pct = (pct >= 98) ? 95 : (pct >= 93) ? 90 : (pct >= 88) ? 85 : (pct >= 83) ? 80 : 100;
            g_app_state.overscan_scale = (float)pct / 100.0f;
        } else {
            float sc = g_app_state.overscan_scale + (float)dir * 0.01f;
            if (sc < 0.75f) sc = 0.75f;
            if (sc > 1.00f) sc = 1.00f;
            g_app_state.overscan_scale = (float)((int)(sc * 100.0f + 0.5f)) / 100.0f;
        }
        platform_set_screen_adjust(g_app_state.overscan_x, g_app_state.overscan_y, g_app_state.overscan_scale);
        app_state_save_config();
    } else if (row == 5) {
        int ox = is_cross ? 0 : (g_app_state.overscan_x + dir * 2);
        if (ox < -120) ox = -120;
        if (ox > 120)  ox = 120;
        g_app_state.overscan_x = ox;
        platform_set_screen_adjust(g_app_state.overscan_x, g_app_state.overscan_y, g_app_state.overscan_scale);
        app_state_save_config();
    } else if (row == 6) {
        int oy = is_cross ? 0 : (g_app_state.overscan_y + dir * 2);
        if (oy < -80) oy = -80;
        if (oy > 80)  oy = 80;
        g_app_state.overscan_y = oy;
        platform_set_screen_adjust(g_app_state.overscan_x, g_app_state.overscan_y, g_app_state.overscan_scale);
        app_state_save_config();
    } else if (row == 7 && is_cross) {
        g_app_state.overscan_scale = 1.0f;
        g_app_state.overscan_x = 0;
        g_app_state.overscan_y = 0;
        platform_set_screen_adjust(0, 0, 1.0f);
        app_state_save_config();
    }
}

static void settings_adjust_tab1(int row, int dir, bool is_cross)
{
    if (row == 0) {
        float v = audio_engine_get_volume();
        if (is_cross) {
            v = (v >= 0.98f) ? 0.50f : (v >= 0.48f) ? 0.85f : 1.00f;
        } else {
            v += (float)dir * 0.05f;
        }
        if (v < 0.0f) v = 0.0f;
        if (v > 1.0f) v = 1.0f;
        audio_engine_set_volume(v);
        g_app_state.master_volume = v;
        app_state_save_config();
    } else if (row == 1) {
        int rm = ((int)g_app_state.repeat_mode + 3 + dir) % 3;
        g_app_state.repeat_mode = (RepeatMode)rm;
        app_state_save_config();
    } else if (row == 2) {
        int v = ((int)g_app_state.visualizer_mode + VIZ_MODE_COUNT + dir) % VIZ_MODE_COUNT;
        g_app_state.visualizer_mode = (VisualizerMode)v;
        app_state_save_config();
    } else if (row == 3) {
        uint32_t t = g_app_state.http_timeout_ms;
        if (is_cross) {
            t = (t < 10000u) ? 12000u : (t < 20000u) ? 20000u : 8000u;
        } else if (dir < 0) {
            t = (t > 6000u) ? (t - 1000u) : 5000u;
        } else {
            t = (t < 29000u) ? (t + 1000u) : 30000u;
        }
        g_app_state.http_timeout_ms = t;
        http_set_timeout_ms((int)t);
        app_state_save_config();
    } else if (row == 4) {
        int r = (int)g_app_state.http_max_retries + dir;
        if (is_cross && r > 8) r = 4;
        if (r < 1) r = 1;
        if (r > 10) r = 10;
        g_app_state.http_max_retries = (uint32_t)r;
        http_set_max_retries(r);
        app_state_save_config();
    } else if (row == 5 && is_cross) {
        app_state_clear_offline_cache();
    } else if (row == 6 && is_cross) {
        cover_art_clear_all();
    } else if (row == 7 && is_cross) {
        ui_request_session_gate();
    }
}

void ui_settings_handle_input(InputAction act)
{
    int tab = shell_get_settings_tab();
    if (tab == 2) {
        if (act == ACT_LEFT) {
            app_state_set_focus_zone(ZONE_LEFT_RAIL);
            g_app_state.left_rail_expanded = true;
        }
        return;
    }

    int max_rows = (tab == 0) ? TAB0_ROW_COUNT : TAB1_ROW_COUNT;
    switch (act) {
        case ACT_UP:
            if (s_sel[tab] > 0) s_sel[tab]--;
            break;
        case ACT_DOWN:
            if (s_sel[tab] + 1 < max_rows) s_sel[tab]++;
            break;
        case ACT_LEFT:
            if (tab == 0) settings_adjust_tab0(s_sel[0], -1, false);
            else          settings_adjust_tab1(s_sel[1], -1, false);
            break;
        case ACT_RIGHT:
            if (tab == 0) settings_adjust_tab0(s_sel[0], 1, false);
            else          settings_adjust_tab1(s_sel[1], 1, false);
            break;
        case ACT_CROSS:
            if (tab == 0) settings_adjust_tab0(s_sel[0], 1, true);
            else          settings_adjust_tab1(s_sel[1], 1, true);
            break;
        default:
            break;
    }
}
