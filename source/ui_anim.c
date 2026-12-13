#include "ui_anim.h"
#include <math.h>
#include <stdbool.h>

#define UI_LUT_SIZE 256
#define UI_TWO_PI   6.28318530718f

static float s_sin_lut[UI_LUT_SIZE];
static float s_cos_lut[UI_LUT_SIZE];
static bool  s_lut_ready = false;

void ui_anim_init_lut(void)
{
    if (s_lut_ready) return;
    for (int i = 0; i < UI_LUT_SIZE; i++) {
        float ang = (UI_TWO_PI * (float)i) / (float)UI_LUT_SIZE;
        s_sin_lut[i] = sinf(ang);
        s_cos_lut[i] = cosf(ang);
    }
    s_lut_ready = true;
}

static inline int lut_index(float rad)
{
    if (!s_lut_ready) ui_anim_init_lut();
    float norm = rad * ((float)UI_LUT_SIZE / UI_TWO_PI);
    int idx = (int)floorf(norm);
    return idx & (UI_LUT_SIZE - 1);
}

float ui_sin_lut(float rad)
{
    return s_sin_lut[lut_index(rad)];
}

float ui_cos_lut(float rad)
{
    return s_cos_lut[lut_index(rad)];
}

void ui_spring_init(UiSpring *s, float initial, float stiffness, float damping_ratio)
{
    if (!s) return;
    s->value = initial;
    s->velocity = 0.0f;
    s->target = initial;
    s->stiffness = (stiffness > 1.0f) ? stiffness : 260.0f;
    float crit = 2.0f * sqrtf(s->stiffness);
    s->damping = crit * ((damping_ratio > 0.1f) ? damping_ratio : 1.0f);
}

void ui_spring_step(UiSpring *s, float dt)
{
    if (!s) return;
    if (dt <= 0.0f) return;
    if (dt > 0.10f) dt = 0.10f;

    int steps = (dt > 0.018f) ? 4 : 2;
    float h = dt / (float)steps;
    for (int step = 0; step < steps; step++) {
        float disp = s->value - s->target;
        float accel = -s->stiffness * disp - s->damping * s->velocity;
        s->velocity += accel * h;
        s->value += s->velocity * h;
    }

    if (fabsf(s->value - s->target) < 0.0005f && fabsf(s->velocity) < 0.0005f) {
        s->value = s->target;
        s->velocity = 0.0f;
    }
}

void ui_smooth_list_init(UiSmoothList *list)
{
    if (!list) return;
    ui_spring_init(&list->scroll_y, 0.0f, 760.0f, 0.96f);
    ui_spring_init(&list->focus_y, 0.0f, 980.0f, 0.92f);
    list->target_scroll = 0.0f;
    list->initialized = false;
}

void ui_smooth_list_step(UiSmoothList *list, int cursor, int count,
                          float row_h, float view_h, float dt,
                          float *out_scroll_y, float *out_focus_y)
{
    if (!list) return;
    if (count <= 0 || row_h <= 0.0f) {
        if (out_scroll_y) *out_scroll_y = 0.0f;
        if (out_focus_y) *out_focus_y = 0.0f;
        return;
    }
    if (cursor < 0) cursor = 0;
    if (cursor >= count) cursor = count - 1;

    float total_h = (float)count * row_h;
    float max_scroll = total_h - view_h;
    if (max_scroll < 0.0f) max_scroll = 0.0f;

    float item_top = (float)cursor * row_h;
    float item_bot = item_top + row_h;

    if (item_top < list->target_scroll) {
        list->target_scroll = item_top;
    } else if (item_bot > list->target_scroll + view_h) {
        list->target_scroll = item_bot - view_h;
    }
    if (list->target_scroll < 0.0f) list->target_scroll = 0.0f;
    if (list->target_scroll > max_scroll) list->target_scroll = max_scroll;

    if (!list->initialized) {
        list->scroll_y.value = list->target_scroll;
        list->scroll_y.target = list->target_scroll;
        list->focus_y.value = item_top;
        list->focus_y.target = item_top;
        list->initialized = true;
    } else {
        list->scroll_y.target = list->target_scroll;
        list->focus_y.target = item_top;
        ui_spring_step(&list->scroll_y, dt);
        ui_spring_step(&list->focus_y, dt);
    }

    if (out_scroll_y) *out_scroll_y = list->scroll_y.value;
    if (out_focus_y) *out_focus_y = list->focus_y.value - list->scroll_y.value;
}

float ui_clamp01(float t)
{
    if (t < 0.0f) return 0.0f;
    if (t > 1.0f) return 1.0f;
    return t;
}

float ui_ease_out_cubic(float t)
{
    t = ui_clamp01(t);
    float inv = 1.0f - t;
    return 1.0f - inv * inv * inv;
}

float ui_ease_in_out_cubic(float t)
{
    t = ui_clamp01(t);
    if (t < 0.5f) return 4.0f * t * t * t;
    float f = -2.0f * t + 2.0f;
    return 1.0f - (f * f * f) * 0.5f;
}

float ui_ease_out_back(float t)
{
    t = ui_clamp01(t);
    const float c1 = 1.70158f;
    const float c3 = c1 + 1.0f;
    float u = t - 1.0f;
    return 1.0f + c3 * u * u * u + c1 * u * u;
}

uint32_t ui_color_lerp(uint32_t c0, uint32_t c1, float t)
{
    if (t <= 0.0f) return c0;
    if (t >= 1.0f) return c1;
    uint32_t a0 = (c0 >> 24) & 0xFFu, r0 = (c0 >> 16) & 0xFFu, g0 = (c0 >> 8) & 0xFFu, b0 = c0 & 0xFFu;
    uint32_t a1 = (c1 >> 24) & 0xFFu, r1 = (c1 >> 16) & 0xFFu, g1 = (c1 >> 8) & 0xFFu, b1 = c1 & 0xFFu;
    uint32_t a = (uint32_t)((float)a0 + ((float)a1 - (float)a0) * t);
    uint32_t r = (uint32_t)((float)r0 + ((float)r1 - (float)r0) * t);
    uint32_t g = (uint32_t)((float)g0 + ((float)g1 - (float)g0) * t);
    uint32_t b = (uint32_t)((float)b0 + ((float)b1 - (float)b0) * t);
    return (a << 24) | (r << 16) | (g << 8) | b;
}

uint32_t ui_color_scale_alpha(uint32_t rgba, float alpha_mul)
{
    if (alpha_mul <= 0.0f) return rgba & 0x00FFFFFFu;
    if (alpha_mul >= 1.0f) return rgba;
    uint32_t a = (rgba >> 24) & 0xFFu;
    uint32_t na = (uint32_t)((float)a * alpha_mul + 0.5f);
    if (na > 255u) na = 255u;
    return (rgba & 0x00FFFFFFu) | (na << 24);
}

float ui_marquee_offset(float text_w, float max_w, float elapsed_sec)
{
    float overflow = text_w - max_w;
    if (overflow <= 2.0f) return 0.0f;

    const float hold_start = 1.4f;
    const float hold_end   = 1.1f;
    const float speed      = 42.0f;
    float travel = overflow / speed;
    if (travel < 0.4f) travel = 0.4f;
    float period = hold_start + travel + hold_end + travel;
    float t = fmodf(elapsed_sec, period);
    if (t < 0.0f) t += period;

    if (t < hold_start) return 0.0f;
    t -= hold_start;
    if (t < travel) return overflow * ui_ease_in_out_cubic(t / travel);
    t -= travel;
    if (t < hold_end) return overflow;
    t -= hold_end;
    return overflow * (1.0f - ui_ease_in_out_cubic(t / travel));
}
