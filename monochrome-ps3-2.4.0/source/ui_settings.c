#include "ui_settings.h"
#include <stdio.h>
#include <string.h>

#include "monochrome.h"
#include "app_state.h"
#include "gfx_engine.h"
#include "ui_theme.h"
#include "ui_components.h"
#include "ui_i18n.h"
#include "ui_shell.h"
#include "platform.h"
#include "http_client.h"
#include "net_hal.h"

#define SETTINGS_ROW_COUNT 8

static int s_sel = 0;

static void draw_setting_row_bg(int cx, int cy, int content_w, int row_h, bool foc) {
    gfx_draw_rect(cx, cy, content_w, row_h, foc ? TH_SURFACE_2 : TH_SURFACE);
    if (foc) {
        gfx_draw_rect_outline(cx, cy, content_w, row_h, TH_BORDER_LT, 1.0f);
        gfx_draw_rect(cx, cy, 4, row_h, TH_ACCENT);
    } else {
        gfx_draw_rect(cx, cy + row_h - 1, content_w, 1, TH_BORDER);
    }
}

static const char *net_state_label(NetHalState st) {
    switch (st) {
        case NET_HAL_DISCONNECTED: return ui_tr(STR_TEL_NET_DISCONNECTED);
        case NET_HAL_CONNECTING:   return ui_tr(STR_TEL_NET_CONNECTING);
        case NET_HAL_IP_OBTAINED:  return ui_tr(STR_TEL_NET_IP_OBTAINED);
        case NET_HAL_ERROR:        return ui_tr(STR_TEL_NET_ERROR);
        default:                   return ui_tr(STR_TEL_NET_UNKNOWN);
    }
}

void ui_settings_init(void) {
    s_sel = 0;
}

void ui_settings_render(void) {
    int x0, y0, x1, y1;
    shell_get_main_area(&x0, &y0, &x1, &y1);
    int mw = x1 - x0;
    int mh = y1 - y0;
    (void)mh;
    int cx = x0 + 24;
    int cy = y0 + 14;
    int content_w = mw - 48;

    gfx_draw_text(cx, cy, ui_tr(STR_SET_HEADER), 15.0f, TH_TEXT);
    cy += 32;

    int row_h = 36;
    int row_gap = 6;
    char line[256];

    /* Row 0: Language */
    int lang_idx = (int)g_app_state.language;
    if (lang_idx < 0 || lang_idx >= LANG_COUNT) lang_idx = LANG_ES;
    bool foc0 = (s_sel == 0);
    draw_setting_row_bg(cx, cy, content_w, row_h, foc0);
    snprintf(line, sizeof(line), "%s: < %s >", ui_tr(STR_SET_LANGUAGE), ui_tr_lang_name((AppLanguage)lang_idx));
    gfx_draw_text_clipped(cx + 16, cy + 11, (float)(content_w - 32), line, 14.0f, foc0 ? TH_TEXT : TH_TEXT_DIM);
    cy += row_h + row_gap;

    /* Row 1: Interface Background Theme */
    static const UiStringId k_bg_theme_ids[BG_THEME_COUNT] = {
        STR_BG_FRACTURE,
        STR_BG_MATTE,
        STR_BG_CHROME,
        STR_BG_BLACK
    };
    int theme_idx = (int)g_app_state.bg_theme;
    if (theme_idx < 0 || theme_idx >= BG_THEME_COUNT) theme_idx = 0;
    bool foc1 = (s_sel == 1);
    draw_setting_row_bg(cx, cy, content_w, row_h, foc1);
    snprintf(line, sizeof(line), "%s: < %s >", ui_tr(STR_SET_BG_THEME), ui_tr(k_bg_theme_ids[theme_idx]));
    gfx_draw_text_clipped(cx + 16, cy + 11, (float)(content_w - 32), line, 14.0f, foc1 ? TH_TEXT : TH_TEXT_DIM);
    cy += row_h + row_gap;

    /* Row 2: Highlight Accent Color (16-Color Palette) */
    bool foc2 = (s_sel == 2);
    draw_setting_row_bg(cx, cy, content_w, row_h, foc2);
    int acc_idx = g_app_state.accent_color_idx;
    if (acc_idx < 0 || acc_idx >= ACCENT_PALETTE_COUNT) acc_idx = 0;
    snprintf(line, sizeof(line), "%s: < %s >", ui_tr(STR_SET_ACCENT_COLOR), ui_theme_accent_name(acc_idx));
    gfx_draw_text_clipped(cx + 16, cy + 11, (float)(content_w - 330), line, 14.0f, foc2 ? TH_TEXT : TH_TEXT_DIM);

    /* Right-side 16-color swatch strip */
    int sw_size = 14;
    int sw_gap = 4;
    int strip_w = ACCENT_PALETTE_COUNT * sw_size + (ACCENT_PALETTE_COUNT - 1) * sw_gap;
    int strip_x = cx + content_w - strip_w - 20;
    int strip_y = cy + (row_h - sw_size) / 2;
    for (int c = 0; c < ACCENT_PALETTE_COUNT; c++) {
        int sx = strip_x + c * (sw_size + sw_gap);
        gfx_draw_rect(sx, strip_y, sw_size, sw_size, ui_theme_accent_color(c));
        if (c == acc_idx) {
            gfx_draw_rect_outline(sx - 1, strip_y - 1, sw_size + 2, sw_size + 2, TH_BG, 1.0f);
            gfx_draw_rect_outline(sx - 3, strip_y - 3, sw_size + 6, sw_size + 6, TH_TEXT, 2.0f);
        } else {
            gfx_draw_rect_outline(sx, strip_y, sw_size, sw_size, TH_BORDER, 1.0f);
        }
    }
    cy += row_h + row_gap;

    /* Row 3: Font Size */
    bool foc3 = (s_sel == 3);
    draw_setting_row_bg(cx, cy, content_w, row_h, foc3);
    int fz_idx = g_app_state.font_size_idx;
    if (fz_idx < 0 || fz_idx >= FONT_SIZE_PRESET_COUNT) fz_idx = 1;
    snprintf(line, sizeof(line), "%s: < %s >", ui_tr(STR_SET_FONT_SIZE), ui_theme_font_label(fz_idx));
    gfx_draw_text_clipped(cx + 16, cy + 11, (float)(content_w - 32), line, 14.0f, foc3 ? TH_TEXT : TH_TEXT_DIM);
    cy += row_h + row_gap;

    /* Row 4: Safe Area Scaling */
    bool foc4 = (s_sel == 4);
    draw_setting_row_bg(cx, cy, content_w, row_h, foc4);
    int pct = (int)(g_app_state.overscan_scale * 100.0f + 0.5f);
    snprintf(line, sizeof(line), "%s: < %d%% (%.2fx) >", ui_tr(STR_SET_SAFE_AREA), pct, g_app_state.overscan_scale);
    gfx_draw_text_clipped(cx + 16, cy + 11, (float)(content_w - 220), line, 14.0f, foc4 ? TH_TEXT : TH_TEXT_DIM);

    /* Right-side visual slider bar */
    int slider_w = 180;
    int slider_h = 8;
    int slider_x = cx + content_w - slider_w - 20;
    int slider_y = cy + (row_h - slider_h) / 2;
    gfx_draw_rect(slider_x, slider_y, slider_w, slider_h, TH_SURFACE);
    gfx_draw_rect_outline(slider_x, slider_y, slider_w, slider_h, TH_BORDER, 1.0f);
    float ratio = (g_app_state.overscan_scale - 0.75f) / 0.25f;
    if (ratio < 0.0f) ratio = 0.0f;
    if (ratio > 1.0f) ratio = 1.0f;
    int fill_w = (int)(ratio * (float)slider_w);
    if (fill_w > 0) {
        gfx_draw_rect(slider_x, slider_y, fill_w, slider_h, foc4 ? TH_ACCENT : TH_TEXT_DIM);
    }
    cy += row_h + row_gap;

    /* Row 5: Network HTTP Timeout */
    bool foc5 = (s_sel == 5);
    draw_setting_row_bg(cx, cy, content_w, row_h, foc5);
    snprintf(line, sizeof(line), "%s: < %u ms (%u s) >",
             ui_tr(STR_SET_HTTP_TIMEOUT), g_app_state.http_timeout_ms, g_app_state.http_timeout_ms / 1000u);
    gfx_draw_text_clipped(cx + 16, cy + 11, (float)(content_w - 32), line, 14.0f, foc5 ? TH_TEXT : TH_TEXT_DIM);
    cy += row_h + row_gap;

    /* Row 6: Reset Safe Area */
    bool foc6 = (s_sel == 6);
    draw_setting_row_bg(cx, cy, content_w, row_h, foc6);
    gfx_draw_text_clipped(cx + 16, cy + 11, (float)(content_w - 32),
                          ui_tr(STR_SET_RESET_SAFE_AREA), 14.0f, foc6 ? TH_TEXT : TH_TEXT_DIM);
    cy += row_h + row_gap;

    /* Row 7: Visualizer Preset */
    static const UiStringId k_viz_ids[VIZ_MODE_COUNT] = {
        STR_VIZ_BARS,
        STR_VIZ_TOPO,
        STR_VIZ_RADIAL,
        STR_VIZ_OSC
    };
    int viz_idx = (int)g_app_state.visualizer_mode;
    if (viz_idx < 0 || viz_idx >= VIZ_MODE_COUNT) viz_idx = 0;
    bool foc7 = (s_sel == 7);
    draw_setting_row_bg(cx, cy, content_w, row_h, foc7);
    snprintf(line, sizeof(line), "%s: < %s >", ui_tr(STR_SET_VISUALIZER), ui_tr(k_viz_ids[viz_idx]));
    gfx_draw_text_clipped(cx + 16, cy + 11, (float)(content_w - 32), line, 14.0f, foc7 ? TH_TEXT : TH_TEXT_DIM);
    cy += row_h + 10;

    /* System info + live telemetry (structured box) */
    NetHalTelemetry tel;
    net_hal_get_telemetry(&tel);

    int box_h = 198;
    gfx_draw_rect(cx, cy, content_w, box_h, TH_SURFACE);
    gfx_draw_rect_outline(cx, cy, content_w, box_h, TH_BORDER, 1.0f);

    gfx_draw_text(cx + 20, cy + 12, ui_tr(STR_TEL_HEADER), 13.0f, TH_TEXT);

    int sy = cy + 36;
    snprintf(line, sizeof(line), ui_tr(STR_TEL_BUILD_FMT), APP_BUILD_SHA, APP_BUILD_TIME);
    gfx_draw_text_clipped(cx + 20, sy, (float)(content_w - 40), line, 12.0f, TH_TEXT_DIM); sy += 21;

    snprintf(line, sizeof(line), "TITLE ID:       MONO00024 (CONTENT ID: UP0001-MONO00024_00)");
    gfx_draw_text_clipped(cx + 20, sy, (float)(content_w - 40), line, 12.0f, TH_TEXT_DIM); sy += 21;

    snprintf(line, sizeof(line), "NETCTL:         %s  |  IP: %s%s",
             net_state_label(tel.state),
             tel.ip_str[0] ? tel.ip_str : "0.0.0.0",
             net_hal_is_menu_paused() ? ui_tr(STR_TEL_XMB_PAUSE) : "");
    gfx_draw_text_clipped(cx + 20, sy, (float)(content_w - 40), line, 12.0f,
                          (tel.state == NET_HAL_IP_OBTAINED) ? TH_TEXT : TH_TEXT_DIM);
    sy += 21;

    snprintf(line, sizeof(line), "DNS:            %s -> %s  |  h_errno: %d",
             tel.last_dns_host[0] ? tel.last_dns_host : "-",
             tel.last_dns_ip[0] ? tel.last_dns_ip : "-",
             tel.last_h_errno);
    gfx_draw_text_clipped(cx + 20, sy, (float)(content_w - 40), line, 12.0f, TH_TEXT_DIM); sy += 21;

    snprintf(line, sizeof(line), "API:            HTTP %d  |  errno: %d  |  %s: %u ms",
             tel.last_http_code, tel.last_net_errno, ui_tr(STR_TEL_LATENCY), tel.last_api_latency_ms);
    gfx_draw_text_clipped(cx + 20, sy, (float)(content_w - 40), line, 12.0f, TH_TEXT_DIM); sy += 21;

    snprintf(line, sizeof(line), "STREAM:         %u kbps  |  %s: %u  |  %s: %u",
             tel.stream_kbps, ui_tr(STR_TEL_RECONNECTS), tel.reconnect_count,
             ui_tr(STR_TEL_UNDERRUNS), tel.ring_underruns);
    gfx_draw_text_clipped(cx + 20, sy, (float)(content_w - 40), line, 12.0f, TH_TEXT_DIM); sy += 21;

    snprintf(line, sizeof(line), "HTTP TIMEOUT:   %u ms  |  %s: tracks.monochrome.st:80",
             g_app_state.http_timeout_ms, ui_tr(STR_TEL_SERVER));
    gfx_draw_text_clipped(cx + 20, sy, (float)(content_w - 40), line, 12.0f, TH_TEXT_DIM);
    cy += box_h + 10;

    /* Controls Guide with DualShock 3 Sprites */
    int guide_h = (y1 - 48) - cy;
    if (guide_h < 200) guide_h = 200;
    gfx_draw_rect(cx, cy, content_w, guide_h, TH_SURFACE);
    gfx_draw_rect_outline(cx, cy, content_w, guide_h, TH_BORDER, 1.0f);
    gfx_draw_text(cx + 20, cy + 10, ui_tr(STR_GUIDE_HEADER), 13.0f, TH_TEXT);

    int col_w = (content_w - 60) / 2;
    int col_x[2] = { cx + 20, cx + 40 + col_w };
    int gy0 = cy + 36;
    int g_row_h = (guide_h - 44) / 4;
    if (g_row_h < 42) g_row_h = 42;
    int slot_h = g_row_h - 6;
    float glyph_sz = (float)(slot_h - 6);
    if (glyph_sz > 48.0f) glyph_sz = 48.0f;
    if (glyph_sz < 32.0f) glyph_sz = 32.0f;
    float fscale = gfx_get_font_scale();

    typedef struct {
        Ds3GlyphId g1;
        Ds3GlyphId g2;
        bool       has_two;
        UiStringId label;
    } GuideEntry;

    static const GuideEntry k_guide[7] = {
        { DS3_GLYPH_CROSS,    DS3_GLYPH_CROSS, false, STR_GUIDE_CROSS },
        { DS3_GLYPH_CIRCLE,   DS3_GLYPH_CIRCLE,false, STR_GUIDE_CIRCLE },
        { DS3_GLYPH_SQUARE,   DS3_GLYPH_SQUARE,false, STR_GUIDE_SQUARE },
        { DS3_GLYPH_TRIANGLE, DS3_GLYPH_TRIANGLE,false, STR_GUIDE_TRIANGLE },
        { DS3_GLYPH_L1,       DS3_GLYPH_R1,    true,  STR_GUIDE_L1_R1 },
        { DS3_GLYPH_L2,       DS3_GLYPH_R2,    true,  STR_GUIDE_L2_R2 },
        { DS3_GLYPH_START,    DS3_GLYPH_START, false, STR_GUIDE_START }
    };

    for (int i = 0; i < 7; i++) {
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
        float ty = gy + ((float)slot_h - 12.0f * fscale) * 0.5f;
        gfx_draw_text_clipped(gx + tx_off, ty, (float)col_w - tx_off - 8.0f,
                              ui_tr(k_guide[i].label), 12.0f, TH_TEXT_DIM);
    }
    /* Slot 8: D-PAD box + label aligned with the other slots */
    {
        float gx = (float)col_x[1];
        float gy = (float)(gy0 + 3 * g_row_h);
        float slot_w = glyph_sz * 2.0f + 16.0f;
        gfx_draw_rect(gx, gy, slot_w, (float)slot_h, TH_SURFACE_2);
        gfx_draw_rect_outline(gx, gy, slot_w, (float)slot_h, TH_BORDER, 1.0f);
        float dpad_tw = 5.0f * 12.0f * fscale;
        float dpad_tx = gx + (slot_w - dpad_tw) * 0.5f;
        if (dpad_tx < gx + 4.0f) dpad_tx = gx + 4.0f;
        float ty = gy + ((float)slot_h - 12.0f * fscale) * 0.5f;
        gfx_draw_text_clipped(dpad_tx, ty, slot_w - 8.0f, "D-PAD", 12.0f, TH_ACCENT_LT);
        float tx_off = slot_w + 14.0f;
        gfx_draw_text_clipped(gx + tx_off, ty, (float)col_w - tx_off - 8.0f,
                              ui_tr(STR_GUIDE_DPAD), 12.0f, TH_TEXT_DIM);
    }

    /* Footer hint bar with 1.5x DS3 sprites (36px) */
    float fy = (float)(y1 - 42);
    float fx = (float)cx;
    float hint_text_y = fy + (36.0f - 12.0f * fscale) * 0.5f;
    fx += (float)gfx_draw_text(fx, hint_text_y, ui_tr(STR_SET_HINT_ADJUST), 12.0f, TH_TEXT_DIM) + 26.0f;
    fx += ui_draw_glyph_hint(DS3_GLYPH_CROSS, fx, fy, 36.0f, ui_tr(STR_SET_HINT_PRESETS), 12.0f, TH_TEXT, TH_TEXT_DIM) + 26.0f;
    fx += ui_draw_glyph_hint(DS3_GLYPH_CIRCLE, fx, fy, 36.0f, ui_tr(STR_SET_HINT_MENU), 12.0f, TH_TEXT, TH_TEXT_DIM) + 26.0f;
    ui_draw_ds3_glyph(DS3_GLYPH_L1, fx, fy, 36.0f, 36.0f, TH_TEXT);
    fx += 40.0f;
    ui_draw_glyph_hint(DS3_GLYPH_R1, fx, fy, 36.0f, ui_tr(STR_SET_HINT_TABS), 12.0f, TH_TEXT, TH_TEXT_DIM);
}

static void settings_adjust(int row, int dir, bool is_cross) {
    if (row == 0) {
        int l = (int)g_app_state.language;
        if (l < 0 || l >= LANG_COUNT) l = LANG_ES;
        l = (l + LANG_COUNT + dir) % LANG_COUNT;
        g_app_state.language = (AppLanguage)l;
        app_state_save_config();
    } else if (row == 1) {
        int t = (int)g_app_state.bg_theme;
        if (t < 0 || t >= BG_THEME_COUNT) t = 0;
        t = (t + BG_THEME_COUNT + dir) % BG_THEME_COUNT;
        g_app_state.bg_theme = (BgThemeMode)t;
        gfx_set_background_theme(t);
        app_state_save_config();
    } else if (row == 2) {
        int c = g_app_state.accent_color_idx;
        if (c < 0 || c >= ACCENT_PALETTE_COUNT) c = 0;
        c = (c + ACCENT_PALETTE_COUNT + dir) % ACCENT_PALETTE_COUNT;
        g_app_state.accent_color_idx = c;
        app_state_save_config();
    } else if (row == 3) {
        int fz = g_app_state.font_size_idx;
        if (fz < 0 || fz >= FONT_SIZE_PRESET_COUNT) fz = 1;
        fz = (fz + FONT_SIZE_PRESET_COUNT + dir) % FONT_SIZE_PRESET_COUNT;
        g_app_state.font_size_idx = fz;
        gfx_set_font_scale(ui_theme_font_scale(fz));
        app_state_save_config();
    } else if (row == 4) {
        if (is_cross) {
            int pct = (int)(g_app_state.overscan_scale * 100.0f + 0.5f);
            if (pct >= 98) pct = 95;
            else if (pct >= 93) pct = 90;
            else if (pct >= 88) pct = 85;
            else if (pct >= 83) pct = 80;
            else pct = 100;
            g_app_state.overscan_scale = (float)pct / 100.0f;
        } else {
            float sc = g_app_state.overscan_scale + (float)dir * 0.01f;
            if (sc < 0.75f) sc = 0.75f;
            if (sc > 1.00f) sc = 1.00f;
            g_app_state.overscan_scale = (float)((int)(sc * 100.0f + 0.5f)) / 100.0f;
        }
        platform_set_screen_adjust(g_app_state.overscan_x, g_app_state.overscan_y, g_app_state.overscan_scale);
        app_state_save_config();
        platform_save_screen_config();
    } else if (row == 5) {
        uint32_t t = g_app_state.http_timeout_ms;
        if (is_cross) {
            if (t < 5000u) t = 5000u;
            else if (t < 10000u) t = 10000u;
            else if (t < 15000u) t = 15000u;
            else if (t < 20000u) t = 20000u;
            else if (t < 30000u) t = 30000u;
            else t = 5000u;
        } else if (dir < 0) {
            t = (t > 1000u) ? (t - 1000u) : 5000u;
            if (t < 5000u) t = 5000u;
        } else {
            t = t + 1000u;
            if (t > 30000u) t = 30000u;
        }
        g_app_state.http_timeout_ms = t;
        http_set_timeout_ms((int)t);
        app_state_save_config();
    } else if (row == 6 && is_cross) {
        g_app_state.overscan_scale = 1.0f;
        g_app_state.overscan_x = 0;
        g_app_state.overscan_y = 0;
        platform_set_screen_adjust(0, 0, 1.0f);
        app_state_save_config();
        platform_save_screen_config();
    } else if (row == 7) {
        int v = (int)g_app_state.visualizer_mode;
        if (v < 0 || v >= VIZ_MODE_COUNT) v = 0;
        v = (v + VIZ_MODE_COUNT + dir) % VIZ_MODE_COUNT;
        g_app_state.visualizer_mode = (VisualizerMode)v;
        app_state_save_config();
    }
}

void ui_settings_handle_input(InputAction act) {
    switch (act) {
        case ACT_UP:
            if (s_sel > 0) s_sel--;
            break;
        case ACT_DOWN:
            if (s_sel < SETTINGS_ROW_COUNT - 1) s_sel++;
            break;
        case ACT_LEFT:
            settings_adjust(s_sel, -1, false);
            break;
        case ACT_RIGHT:
            settings_adjust(s_sel, 1, false);
            break;
        case ACT_CROSS:
            settings_adjust(s_sel, 1, true);
            break;
        default: break;
    }
}
