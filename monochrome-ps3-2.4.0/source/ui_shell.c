/*
 * Monochrome PS3 - UI Shell v3 (Phase 3 & Phase 6)
 * Top Tabs + Left Nav Rail + coordinador de zonas
 * Layout virtual 1920x1080 con paleta monocroma + acento seleccionable
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "ui_anim.h"

#include "monochrome.h"
#include "ui_theme.h"
#include "gfx_engine.h"
#include "app_state.h"
#include "ui_search.h"
#include "ui_components.h"
#include "ui_i18n.h"
#include "platform.h"

/* ── Estado del shell ────────────────────────────────────────────── */
static float s_rail_target_w = (float)LEFT_RAIL_COLLAPSED_W;
static float s_rail_current_w = (float)LEFT_RAIL_COLLAPSED_W;
static bool  s_rail_init = false;
static uint64_t s_shell_last_usec = 0ULL;
static float s_shell_dt = 1.0f / 60.0f;

static float s_tab_pill_x = 0.0f;
static float s_tab_pill_w = 0.0f;
static bool  s_tab_pill_init = false;
static UiSpring s_tab_x_spring;
static UiSpring s_tab_w_spring;

static float s_rail_active_y = 0.0f;
static bool  s_rail_active_init = false;
static UiSpring s_rail_y_spring;

static UiSpring s_trans_x_spring;
static UiSpring s_trans_y_spring;
static bool     s_trans_init = false;
static MainSection  s_prev_sec = SEC_HOME;
static TopFilterTab s_prev_tab = TAB_ALL;

static const UiStringId s_nav_item_ids[NAV_ITEM_COUNT] = {
    STR_NAV_SEARCH, STR_NAV_HOME, STR_NAV_LIBRARY,
    STR_NAV_PLAYLISTS, STR_NAV_INSTANCES, STR_NAV_SETTINGS
};

static const UiStringId s_top_tab_ids[TOP_TAB_COUNT] = {
    STR_TAB_ALL, STR_TAB_ALBUMS, STR_TAB_ARTISTS,
    STR_TAB_PLAYLISTS, STR_TAB_TRACKS
};

/* ── Helper: mapear MainSection -> indice del rail ───────────────── */
static int section_to_nav_idx(MainSection sec)
{
    switch (sec) {
        case SEC_SEARCH:   return NAV_ITEM_SEARCH;
        case SEC_HOME:     return NAV_ITEM_HOME;
        case SEC_LIBRARY:  return NAV_ITEM_LIBRARY;
        case SEC_PLAYLISTS:return NAV_ITEM_PLAYLISTS;
        case SEC_INSTANCES:return NAV_ITEM_INSTANCES;
        case SEC_SETTINGS: return NAV_ITEM_SETTINGS;
        default:           return NAV_ITEM_HOME;
    }
}

/* ── Helper: mapear TopFilterTab -> indice de pestana superior ───── */
static int top_tab_to_idx(TopFilterTab tab)
{
    switch (tab) {
        case TAB_ALL:      return TOP_TAB_ALL;
        case TAB_ALBUMS:   return TOP_TAB_ALBUMS;
        case TAB_ARTISTS:  return TOP_TAB_ARTISTS;
        case TAB_PLAYLISTS:return TOP_TAB_PLAYLISTS;
        case TAB_TRACKS:   return TOP_TAB_TRACKS;
        default:           return TOP_TAB_ALL;
    }
}

/* ── Animacion del rail (expansion/colapso suave) ────────────────── */
static void rail_update_animation(float dt)
{
    s_rail_target_w = g_app_state.left_rail_expanded
        ? (float)LEFT_RAIL_EXPANDED_W
        : (float)LEFT_RAIL_COLLAPSED_W;

    static UiSpring s_rail_w_spring;
    static bool s_rail_w_init = false;
    if (!s_rail_w_init) {
        ui_spring_init(&s_rail_w_spring, s_rail_current_w, 760.0f, 0.94f);
        s_rail_w_init = true;
    }
    if (!s_rail_init) {
        s_rail_w_spring.value = s_rail_target_w;
        s_rail_w_spring.target = s_rail_target_w;
        s_rail_current_w = s_rail_target_w;
        s_rail_init = true;
    } else {
        s_rail_w_spring.target = s_rail_target_w;
        ui_spring_step(&s_rail_w_spring, dt);
        s_rail_current_w = s_rail_w_spring.value;
    }
}

static int rail_width(void)
{
    return (int)(s_rail_current_w + 0.5f);
}

/* ── Top Bar (y: 0..TOP_BAR_H) ───────────────────────────────────── */
static void render_top_bar(int sw, int sh)
{
    (void)sw;
    (void)sh;
    int virt_w = VIRT_W;
    int bar_h = TOP_BAR_H;
    float tab_font = 20.0f;
    float text_h = gfx_get_text_height(tab_font);

    /* Top bar background */
    gfx_draw_rect(0, 0, virt_w, bar_h, TH_BAR_BG);
    gfx_draw_rect(0, bar_h, virt_w, 2, TH_BORDER);

    int x = 22;
    int tab_h = 44;
    int tab_y = (bar_h - tab_h) / 2;
    int label_ty = tab_y + (int)((tab_h - text_h) * 0.5f);

    /* Indicador L1 a la izquierda */
    ui_draw_ds3_glyph(DS3_GLYPH_L1, (float)x, (float)((bar_h - 46) / 2), 46.0f, 46.0f, TH_TEXT_DIM);
    x += 56;

    /* Badge derecho: "PLAYSTATION 3 // MONOCHROME" */
    const char *badge_right = "PLAYSTATION 3  //  MONOCHROME";
    float badge_font = UI_FONT_MICRO;
    int badge_w = gfx_measure_text(badge_right, badge_font);
    char sha_label[64];
    snprintf(sha_label, sizeof(sha_label), "build %s", APP_BUILD_SHA);
    int sha_w = gfx_measure_text(sha_label, 14.0f);
    int right_block_w = (badge_w > sha_w) ? badge_w : sha_w;
    int right_limit_x = virt_w - 36 - right_block_w - 64;

    /* Calcular posiciones de pestanas superiores usando medicion real */
    int active_tab_idx = top_tab_to_idx(g_app_state.active_top_tab);
    int tab_x[TOP_TAB_COUNT];
    int tab_w[TOP_TAB_COUNT];
    int text_w_arr[TOP_TAB_COUNT];
    const char *tab_labels[TOP_TAB_COUNT];
    int total_tabs_w = 0;
    for (int t = 0; t < TOP_TAB_COUNT; t++) {
        tab_labels[t] = ui_tr(s_top_tab_ids[t]);
        text_w_arr[t] = gfx_measure_text(tab_labels[t], tab_font);
        tab_w[t] = text_w_arr[t] + 34;
        total_tabs_w += tab_w[t] + 10;
    }

    /* Ajustar padding si el zoom de fuente es muy grande para no solapar badge */
    int pad_extra = 34;
    if (x + total_tabs_w > right_limit_x && right_limit_x > x + 300) {
        int excess = (x + total_tabs_w) - right_limit_x;
        int shrink = (excess + TOP_TAB_COUNT - 1) / TOP_TAB_COUNT;
        pad_extra = 34 - shrink;
        if (pad_extra < 14) pad_extra = 14;
    }

    for (int t = 0; t < TOP_TAB_COUNT; t++) {
        tab_w[t] = text_w_arr[t] + pad_extra;
        tab_x[t] = x;
        x += tab_w[t] + 10;
    }

    /* Animar pildora activa con resorte fisico */
    float target_px = (float)tab_x[active_tab_idx];
    float target_pw = (float)tab_w[active_tab_idx];
    if (!s_tab_pill_init) {
        ui_spring_init(&s_tab_x_spring, target_px, 920.0f, 0.92f);
        ui_spring_init(&s_tab_w_spring, target_pw, 920.0f, 0.92f);
        s_tab_pill_x = target_px;
        s_tab_pill_w = target_pw;
        s_tab_pill_init = true;
    } else {
        s_tab_x_spring.target = target_px;
        s_tab_w_spring.target = target_pw;
        ui_spring_step(&s_tab_x_spring, s_shell_dt);
        ui_spring_step(&s_tab_w_spring, s_shell_dt);
        s_tab_pill_x = s_tab_x_spring.value;
        s_tab_pill_w = s_tab_w_spring.value;
    }

    /* Pass 1: fondos inactivos */
    for (int t = 0; t < TOP_TAB_COUNT; t++) {
        gfx_draw_rect(tab_x[t], tab_y, tab_w[t], tab_h, TH_SURFACE_2);
        gfx_draw_rect_outline(tab_x[t], tab_y, tab_w[t], tab_h, TH_BORDER, 1.0f);
    }

    /* Pildora activa deslizante + acento inferior */
    gfx_draw_rect(s_tab_pill_x, (float)tab_y, s_tab_pill_w, (float)tab_h, TH_ACTIVE_BG);
    gfx_draw_rect(s_tab_pill_x, (float)(tab_y + tab_h - 3), s_tab_pill_w, 3.0f, TH_ACCENT);

    /* Pass 2: etiquetas de texto */
    for (int t = 0; t < TOP_TAB_COUNT; t++) {
        bool is_active = (t == active_tab_idx);
        int tx = tab_x[t] + (tab_w[t] - text_w_arr[t]) / 2;
        gfx_draw_text(tx, label_ty, tab_labels[t], tab_font, is_active ? TH_ACTIVE_TEXT : TH_TEXT_DIM);
    }

    /* Indicador R1 a la derecha de las pestanas */
    ui_draw_ds3_glyph(DS3_GLYPH_R1, (float)(x + 4), (float)((bar_h - 46) / 2), 46.0f, 46.0f, TH_TEXT_DIM);

    /* Render badge derecho con alto contraste */
    gfx_draw_text((float)(virt_w - 36 - badge_w), (float)(tab_y + 2), badge_right, badge_font, TH_TEXT_DIM);
    gfx_draw_text((float)(virt_w - 36 - sha_w), (float)(tab_y + 24), sha_label, 14.0f, TH_TEXT_MUTED);
}

/* ── Left Nav Rail (x: 0..rail_w) ────────────────────────────────── */
static void render_left_rail(int sw, int sh)
{
    (void)sw;
    (void)sh;
    int rw = rail_width();
    int bar_h = TOP_BAR_H;

    /* Rail background */
    gfx_draw_rect(0, bar_h, rw, VIRT_H - bar_h - BOTTOM_DOCK_H, TH_BAR_BG);
    gfx_draw_rect(rw, bar_h, 2, VIRT_H - bar_h - BOTTOM_DOCK_H, TH_BORDER);

    int item_y0 = bar_h + 22;
    int item_h = 52;
    int item_step = item_h + 10;
    int active_nav_idx = section_to_nav_idx(g_app_state.active_section);
    if (active_nav_idx < 0 || active_nav_idx >= NAV_ITEM_COUNT) {
        active_nav_idx = NAV_ITEM_HOME;
    }

    float target_ay = (float)(item_y0 + active_nav_idx * item_step);
    if (!s_rail_active_init) {
        ui_spring_init(&s_rail_y_spring, target_ay, 960.0f, 0.92f);
        s_rail_active_y = target_ay;
        s_rail_active_init = true;
    } else {
        s_rail_y_spring.target = target_ay;
        ui_spring_step(&s_rail_y_spring, s_shell_dt);
        s_rail_active_y = s_rail_y_spring.value;
    }

    bool show_labels = (rw >= 180);
    bool is_focused = (g_app_state.focus_zone == ZONE_LEFT_RAIL);
    float text_h = gfx_get_text_height(UI_FONT_BODY);
    int ty_off = (int)(((float)item_h - text_h) * 0.5f);

    /* Fondo de items inactivos con foco en rail */
    for (int i = 0; i < NAV_ITEM_COUNT; i++) {
        if (i != active_nav_idx && is_focused) {
            int iy = item_y0 + i * item_step;
            gfx_draw_rect(6, iy, rw - 12, item_h, TH_SURFACE_2);
            gfx_draw_rect_outline(6, iy, rw - 12, item_h, TH_BORDER, 1.0f);
        }
    }

    /* Pildora activa deslizante en rail */
    gfx_draw_rect(6.0f, s_rail_active_y, (float)(rw - 12), (float)item_h, TH_ACTIVE_BG);
    gfx_draw_rect(6.0f, s_rail_active_y, 5.0f, (float)item_h, TH_ACCENT);
    if (show_labels) {
        gfx_draw_rect((float)(rw - 12), s_rail_active_y + 8.0f, 4.0f, (float)(item_h - 16), TH_ACTIVE_TEXT);
    }

    /* Etiquetas e iconos con fundido progresivo */
    float lbl_alpha = (s_rail_current_w - 130.0f) / 90.0f;
    if (lbl_alpha < 0.0f) lbl_alpha = 0.0f;
    if (lbl_alpha > 1.0f) lbl_alpha = 1.0f;
    uint8_t lbl_a = (uint8_t)(lbl_alpha * 255.0f);

    for (int i = 0; i < NAV_ITEM_COUNT; i++) {
        int iy = item_y0 + i * item_step;
        bool is_active = (i == active_nav_idx);
        uint32_t col = is_active ? TH_ACTIVE_TEXT : (is_focused ? TH_TEXT : TH_TEXT_DIM);
        const char *nav_lbl = ui_tr(s_nav_item_ids[i]);

        if (lbl_a > 12) {
            uint32_t col_fade = (col & 0x00FFFFFFu) | ((uint32_t)lbl_a << 24);
            float slide_x = is_active ? 28.0f : 22.0f;
            gfx_draw_text_clipped(slide_x, (float)(iy + ty_off), (float)(rw - 42), nav_lbl, UI_FONT_BODY, col_fade);
        } else {
            char icon[2] = { nav_lbl[0], '\0' };
            int iw = gfx_measure_text(icon, UI_FONT_BODY);
            gfx_draw_text((float)((rw - iw) / 2), (float)(iy + ty_off), icon, UI_FONT_BODY, col);
        }
    }

    /* Indicador de ayuda al fondo del rail */
    if (lbl_a <= 12) {
        int aw = gfx_measure_text(">", UI_FONT_BODY);
        gfx_draw_text((float)((rw - aw) / 2), (float)(VIRT_H - BOTTOM_DOCK_H - 44), ">", UI_FONT_BODY, TH_TEXT_DIM);
    } else {
        uint32_t hint_col = (TH_TEXT_DIM & 0x00FFFFFFu) | ((uint32_t)lbl_a << 24);
        gfx_draw_text_clipped(22.0f, (float)(VIRT_H - BOTTOM_DOCK_H - 42), (float)(rw - 32), ui_tr(STR_RAIL_CLOSE_HINT), UI_FONT_MICRO, hint_col);
    }
}

void shell_get_transition_offset(float *ox, float *oy)
{
    if (ox) *ox = s_trans_init ? s_trans_x_spring.value : 0.0f;
    if (oy) *oy = s_trans_init ? s_trans_y_spring.value : 0.0f;
}

int shell_get_rail_width(void)
{
    return rail_width();
}

/* ── Area central (recorte segun zonas) ──────────────────────────── */
void shell_get_main_area(int *x0, int *y0, int *x1, int *y1)
{
    *x0 = rail_width() + 2;
    *y0 = MAIN_AREA_Y0;
    *x1 = VIRT_W;
    *y1 = MAIN_AREA_Y1;
}

/* ── Coordinador de zonas ────────────────────────────────────────── */
bool shell_handle_input(InputAction act)
{
    if (act == ACT_NONE) return false;

    /* L1/R1: rotar pestanas superiores desde cualquier pantalla (excepto OSK) */
    if (act == ACT_L1) {
        int idx = top_tab_to_idx(g_app_state.active_top_tab);
        idx = (idx - 1 + TOP_TAB_COUNT) % TOP_TAB_COUNT;
        switch (idx) {
            case TOP_TAB_ALL:      app_state_set_top_tab(TAB_ALL); break;
            case TOP_TAB_ALBUMS:   app_state_set_top_tab(TAB_ALBUMS); break;
            case TOP_TAB_ARTISTS:  app_state_set_top_tab(TAB_ARTISTS); break;
            case TOP_TAB_PLAYLISTS:app_state_set_top_tab(TAB_PLAYLISTS); break;
            case TOP_TAB_TRACKS:   app_state_set_top_tab(TAB_TRACKS); break;
        }
        return true;
    }
    if (act == ACT_R1) {
        int idx = top_tab_to_idx(g_app_state.active_top_tab);
        idx = (idx + 1) % TOP_TAB_COUNT;
        switch (idx) {
            case TOP_TAB_ALL:      app_state_set_top_tab(TAB_ALL); break;
            case TOP_TAB_ALBUMS:   app_state_set_top_tab(TAB_ALBUMS); break;
            case TOP_TAB_ARTISTS:  app_state_set_top_tab(TAB_ARTISTS); break;
            case TOP_TAB_PLAYLISTS:app_state_set_top_tab(TAB_PLAYLISTS); break;
            case TOP_TAB_TRACKS:   app_state_set_top_tab(TAB_TRACKS); break;
        }
        return true;
    }

    /* D-Pad Left desde borde izquierdo -> foco al Left Rail (excepto teclado de busqueda o ajustes) */
    if (act == ACT_LEFT && g_app_state.focus_zone == ZONE_MAIN_CONTENT &&
        !(g_app_state.active_section == SEC_SEARCH && ui_search_is_keyboard_open()) &&
        !(g_app_state.active_section == SEC_SETTINGS)) {
        app_state_set_focus_zone(ZONE_LEFT_RAIL);
        g_app_state.left_rail_expanded = true;
        return true;
    }

    /* Circulo desde Main Content -> volver al Left Rail */
    if (act == ACT_CIRCLE && g_app_state.focus_zone == ZONE_MAIN_CONTENT &&
        !(g_app_state.active_section == SEC_SEARCH && ui_search_is_keyboard_open())) {
        app_state_set_focus_zone(ZONE_LEFT_RAIL);
        g_app_state.left_rail_expanded = true;
        return true;
    }

    /* D-Pad Up/Down en el rail -> cambiar seccion activa */
    if (g_app_state.focus_zone == ZONE_LEFT_RAIL && (act == ACT_UP || act == ACT_DOWN)) {
        int nav_idx = section_to_nav_idx(g_app_state.active_section);
        if (nav_idx < 0 || nav_idx >= NAV_ITEM_COUNT) nav_idx = NAV_ITEM_HOME;
        if (act == ACT_UP) nav_idx = (nav_idx - 1 + NAV_ITEM_COUNT) % NAV_ITEM_COUNT;
        else nav_idx = (nav_idx + 1) % NAV_ITEM_COUNT;
        MainSection new_sec = SEC_HOME;
        switch (nav_idx) {
            case NAV_ITEM_SEARCH:    new_sec = SEC_SEARCH; break;
            case NAV_ITEM_HOME:      new_sec = SEC_HOME; break;
            case NAV_ITEM_LIBRARY:   new_sec = SEC_LIBRARY; break;
            case NAV_ITEM_PLAYLISTS: new_sec = SEC_PLAYLISTS; break;
            case NAV_ITEM_INSTANCES: new_sec = SEC_INSTANCES; break;
            case NAV_ITEM_SETTINGS:  new_sec = SEC_SETTINGS; break;
        }
        app_state_set_section(new_sec);
        return true;
    }

    /* D-Pad Right o X o O en el rail -> volver a Main Content */
    if ((act == ACT_RIGHT || act == ACT_CROSS || act == ACT_CIRCLE) &&
        g_app_state.focus_zone == ZONE_LEFT_RAIL) {
        app_state_set_focus_zone(ZONE_MAIN_CONTENT);
        g_app_state.left_rail_expanded = false;
        return true;
    }

    return false;
}

/* ── Render completo del shell (fondo + top bar + left rail) ─────── */
void shell_render(int sw, int sh, long frame)
{
    (void)sw;
    (void)sh;
    (void)frame;
    gfx_set_background_dim(1.0f);
    s_shell_dt = ui_anim_dt(&s_shell_last_usec);
    rail_update_animation(s_shell_dt);

    if (!s_trans_init) {
        ui_spring_init(&s_trans_x_spring, 0.0f, 820.0f, 0.94f);
        ui_spring_init(&s_trans_y_spring, 0.0f, 820.0f, 0.94f);
        s_prev_sec = g_app_state.active_section;
        s_prev_tab = g_app_state.active_top_tab;
        s_trans_init = true;
    } else {
        if (g_app_state.active_section != s_prev_sec) {
            s_prev_sec = g_app_state.active_section;
            s_trans_y_spring.value = 24.0f;
            s_trans_y_spring.velocity = 0.0f;
        }
        if (g_app_state.active_top_tab != s_prev_tab) {
            int old_i = top_tab_to_idx(s_prev_tab);
            int new_i = top_tab_to_idx(g_app_state.active_top_tab);
            int diff = new_i - old_i;
            if (diff == -(TOP_TAB_COUNT - 1)) diff = 1;
            else if (diff == (TOP_TAB_COUNT - 1)) diff = -1;
            s_prev_tab = g_app_state.active_top_tab;
            s_trans_x_spring.value = (diff >= 0) ? 28.0f : -28.0f;
            s_trans_x_spring.velocity = 0.0f;
        }
        ui_spring_step(&s_trans_x_spring, s_shell_dt);
        ui_spring_step(&s_trans_y_spring, s_shell_dt);
    }

    /* Top Bar */
    render_top_bar(VIRT_W, VIRT_H);

    /* Left Nav Rail */
    render_left_rail(VIRT_W, VIRT_H);
}
