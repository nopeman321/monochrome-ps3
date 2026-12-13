/*
 * Monochrome PS3 - Platform Implementation for PSL1GHT (Phase 3 Part 1)
 * - Removed redundant screen_config.txt persistence (unified in app_state config.cfg)
 * - Syncs Right Analog Stick live volume adjustments to g_app_state.master_volume
 */

#include <ppu-lv2.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <malloc.h>
#include <string.h>
#include <unistd.h>
#include <time.h>
#include <sys/time.h>
#include <sys/stat.h>

#include <sysutil/sysutil.h>
#include <sysmodule/sysmodule.h>
#include <io/pad.h>

#include "platform.h"
#include "app_state.h"
#include "gfx_engine.h"
#include "audio_engine.h"
#include "net_hal.h"

static volatile bool s_platform_exit_requested = false;
static volatile bool s_platform_overlay_open = false;

static void sysutil_event_callback(u64 status, u64 param, void *usrdata)
{
    (void)param;
    (void)usrdata;
    switch (status) {
        case SYSUTIL_EXIT_GAME:
            platform_log("[SYSUTIL] SYSUTIL_EXIT_GAME recibido -> Salida al XMB");
            s_platform_exit_requested = true;
            s_platform_overlay_open = false;
            net_hal_set_menu_paused(false);
            break;
        case SYSUTIL_MENU_OPEN:
            platform_log("[SYSUTIL] SYSUTIL_MENU_OPEN -> Overlay XMB abierto");
            s_platform_overlay_open = true;
            net_hal_set_menu_paused(true);
            break;
        case SYSUTIL_MENU_CLOSE:
            platform_log("[SYSUTIL] SYSUTIL_MENU_CLOSE -> Overlay XMB cerrado");
            s_platform_overlay_open = false;
            net_hal_set_menu_paused(false);
            break;
        case SYSUTIL_DRAW_BEGIN:
        case SYSUTIL_DRAW_END:
            break;
        default:
            break;
    }
}

bool platform_should_exit(void)            { return s_platform_exit_requested; }
void platform_set_exit_requested(bool req) { s_platform_exit_requested = req; }
bool platform_is_overlay_open(void)        { return s_platform_overlay_open; }

void platform_log(const char *fmt, ...)
{
    if (!fmt) return;
    char buf[896];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    net_hal_log("PLAT", "%s", buf);
}

static inline uint64_t read_cell_tb(void)
{
    uint64_t tb;
    __asm__ volatile(
        "1:\n\t"
        "mftb %0\n\t"
        "cmpwi 7, %0, 0\n\t"
        "beq- 7, 1b\n\t"
        : "=r"(tb) :: "cr7"
    );
    return tb;
}

uint64_t platform_get_monotonic_usec(void)
{
    uint64_t tb = read_cell_tb();
    uint64_t sec = tb / 79800000ULL;
    uint64_t rem = tb % 79800000ULL;
    return sec * 1000000ULL + (rem * 1000000ULL) / 79800000ULL;
}

uint64_t platform_get_time_usec(void)
{
    return platform_get_monotonic_usec();
}

int platform_init(void)
{
    platform_log("=== MONOCHROME MUSIC STREAMER: INICIO (Phase 3 Unified Persistence) ===");

    mkdir("/dev_hdd0/tmp", 0777);
    mkdir("/dev_hdd0/tmp/monochrome", 0777);
    mkdir("/dev_hdd0/tmp/monochrome/cache", 0777);
    mkdir("/dev_hdd0/tmp/monochrome/tracks", 0777);

    if (gfx_init() != 0) {
        platform_log("[ERROR] gfx_init fallo");
        return -1;
    }

    int pret = ioPadInit(7);
    platform_log("[PAD] ioPadInit(7) -> %d", pret);

    int sret = sysUtilRegisterCallback(SYSUTIL_EVENT_SLOT0, sysutil_event_callback, NULL);
    platform_log("[SYSUTIL] sysUtilRegisterCallback -> %d", sret);
    return 0;
}

void platform_shutdown(void)
{
    platform_log("[CLEANUP] Cerrando subsistemas de plataforma...");
    sysUtilUnregisterCallback(SYSUTIL_EVENT_SLOT0);
    ioPadEnd();
    gfx_shutdown();
    platform_log("[CLEANUP] Recursos listos para retorno inmediato al XMB");
}

void platform_prepare_frame(void) { gfx_begin_frame(0x00000000); }
void platform_flip(void)          { gfx_end_frame(); }

/* ── Multi-Pad + Analog Stick Input ────────────────────────────── */

static uint16_t s_old_buttons = 0;
static uint16_t s_hold_mask = 0;
static uint64_t s_hold_start_us = 0;
static uint64_t s_hold_last_rep_us = 0;
static uint64_t s_vol_last_us = 0;

#define INPUT_DAS_US       210000ULL
#define INPUT_ARR_US        55000ULL
#define STICK_LOW_THRESH       72
#define STICK_HIGH_THRESH     184

InputAction platform_poll_input(void)
{
    static InputAction s_act_queue[16];
    static int s_act_q_head = 0;
    static int s_act_q_tail = 0;

    if (s_platform_overlay_open) {
        s_old_buttons = 0;
        s_hold_mask = 0;
        s_act_q_head = 0;
        s_act_q_tail = 0;
        return ACT_NONE;
    }

    if (s_act_q_head != s_act_q_tail) {
        InputAction a = s_act_queue[s_act_q_head];
        s_act_q_head = (s_act_q_head + 1) & 15;
        return a;
    }

    padInfo padinfo;
    memset(&padinfo, 0, sizeof(padinfo));
    if (ioPadGetInfo(&padinfo) != 0) {
        return ACT_NONE;
    }

    uint64_t now = platform_get_time_usec();
    bool any_connected = false;
    bool any_report = false;
    uint16_t cur = 0;

    for (int i = 0; i < MAX_PADS; i++) {
        if (!padinfo.status[i]) continue;
        any_connected = true;

        padData pd;
        memset(&pd, 0, sizeof(pd));
        if (ioPadGetData(i, &pd) != 0 || pd.len == 0) continue;
        any_report = true;

        if (pd.BTN_LEFT     || pd.ANA_L_H < STICK_LOW_THRESH)  cur |= (1 << 0);
        if (pd.BTN_RIGHT    || pd.ANA_L_H > STICK_HIGH_THRESH) cur |= (1 << 1);
        if (pd.BTN_UP       || pd.ANA_L_V < STICK_LOW_THRESH)  cur |= (1 << 2);
        if (pd.BTN_DOWN     || pd.ANA_L_V > STICK_HIGH_THRESH) cur |= (1 << 3);
        if (pd.BTN_CROSS)    cur |= (1 << 4);
        if (pd.BTN_CIRCLE)   cur |= (1 << 5);
        if (pd.BTN_SQUARE)   cur |= (1 << 6);
        if (pd.BTN_TRIANGLE) cur |= (1 << 7);
        if (pd.BTN_START)    cur |= (1 << 8);
        if (pd.BTN_SELECT)   cur |= (1 << 9);
        if (pd.BTN_L1)       cur |= (1 << 10);
        if (pd.BTN_R1)       cur |= (1 << 11);
        if (pd.BTN_L2)       cur |= (1 << 12);
        if (pd.BTN_R2)       cur |= (1 << 13);

        /* Right Analog Stick Y -> Smooth live audio volume control */
        if (pd.ANA_R_V < STICK_LOW_THRESH || pd.ANA_R_V > STICK_HIGH_THRESH) {
            if (now >= s_vol_last_us && (now - s_vol_last_us) >= 45000ULL) {
                s_vol_last_us = now;
                float vol = audio_engine_get_volume();
                vol += (pd.ANA_R_V < STICK_LOW_THRESH) ? 0.03f : -0.03f;
                audio_engine_set_volume(vol);
                g_app_state.master_volume = audio_engine_get_volume();
            }
        }
    }

    if (!any_connected) {
        s_old_buttons = 0;
        s_hold_mask = 0;
        return ACT_NONE;
    }
    if (!any_report) {
        return ACT_NONE;
    }

    uint16_t pressed = cur & ~s_old_buttons;
    s_old_buttons = cur;

    if (pressed != 0) {
        static const struct { uint16_t bit; InputAction act; bool rep; } k_map[] = {
            { (1 << 2),  ACT_UP,       true  },
            { (1 << 3),  ACT_DOWN,     true  },
            { (1 << 0),  ACT_LEFT,     true  },
            { (1 << 1),  ACT_RIGHT,    true  },
            { (1 << 4),  ACT_CROSS,    false },
            { (1 << 5),  ACT_CIRCLE,   false },
            { (1 << 6),  ACT_SQUARE,   false },
            { (1 << 7),  ACT_TRIANGLE, false },
            { (1 << 10), ACT_L1,       false },
            { (1 << 11), ACT_R1,       false },
            { (1 << 12), ACT_L2,       true  },
            { (1 << 13), ACT_R2,       true  },
            { (1 << 9),  ACT_SELECT,   false },
            { (1 << 8),  ACT_START,    false },
        };
        for (size_t k = 0; k < sizeof(k_map) / sizeof(k_map[0]); k++) {
            if (pressed & k_map[k].bit) {
                if (k_map[k].rep) {
                    s_hold_mask = k_map[k].bit;
                    s_hold_start_us = now;
                    s_hold_last_rep_us = now;
                }
                int next_tail = (s_act_q_tail + 1) & 15;
                if (next_tail != s_act_q_head) {
                    s_act_queue[s_act_q_tail] = k_map[k].act;
                    s_act_q_tail = next_tail;
                }
            }
        }
        if (s_act_q_head != s_act_q_tail) {
            InputAction a = s_act_queue[s_act_q_head];
            s_act_q_head = (s_act_q_head + 1) & 15;
            return a;
        }
    }

    uint16_t rep_bits = cur & ((1 << 0) | (1 << 1) | (1 << 2) | (1 << 3) | (1 << 12) | (1 << 13));
    if (rep_bits & s_hold_mask) {
        if (now >= s_hold_start_us && now >= s_hold_last_rep_us &&
            (now - s_hold_start_us) >= INPUT_DAS_US &&
            (now - s_hold_last_rep_us) >= INPUT_ARR_US) {
            s_hold_last_rep_us = now;
            if (s_hold_mask & (1 << 2))  return ACT_UP;
            if (s_hold_mask & (1 << 3))  return ACT_DOWN;
            if (s_hold_mask & (1 << 0))  return ACT_LEFT;
            if (s_hold_mask & (1 << 1))  return ACT_RIGHT;
            if (s_hold_mask & (1 << 12)) return ACT_L2;
            if (s_hold_mask & (1 << 13)) return ACT_R2;
        }
    } else {
        s_hold_mask = 0;
    }

    return ACT_NONE;
}

/* ── Unified Screen Geometry Accessors (backed by g_app_state) ──── */

int platform_get_width(void)  { return gfx_get_width(); }
int platform_get_height(void) { return gfx_get_height(); }

static int   s_screen_offset_x = 0;
static int   s_screen_offset_y = 0;
static float s_screen_scale = 1.0f;
static float s_font_scale = 1.0f;

void platform_set_screen_adjust(int offset_x, int offset_y, float scale)
{
    s_screen_offset_x = offset_x;
    s_screen_offset_y = offset_y;
    s_screen_scale = scale;
    gfx_set_overscan(offset_x, offset_y, scale);
}

void platform_get_screen_adjust(int *offset_x, int *offset_y, float *scale)
{
    if (offset_x) *offset_x = s_screen_offset_x;
    if (offset_y) *offset_y = s_screen_offset_y;
    if (scale)    *scale    = s_screen_scale;
}

float platform_get_font_scale(void)        { return s_font_scale; }
void  platform_set_font_scale(float scale) { s_font_scale = scale; }

int platform_save_screen_config(void)
{
    return app_state_save_config() ? 0 : -1;
}

int platform_load_screen_config(void)
{
    s_screen_offset_x = g_app_state.overscan_x;
    s_screen_offset_y = g_app_state.overscan_y;
    s_screen_scale    = g_app_state.overscan_scale;
    gfx_set_overscan(s_screen_offset_x, s_screen_offset_y, s_screen_scale);
    return 0;
}
