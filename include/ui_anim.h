#ifndef UI_ANIM_H
#define UI_ANIM_H

#include <stdint.h>
#include <stdbool.h>

typedef struct {
    float value;
    float velocity;
    float target;
    float stiffness;
    float damping;
} UiSpring;

typedef struct {
    UiSpring scroll_y;
    UiSpring focus_y;
    float    target_scroll;
    bool     initialized;
} UiSmoothList;

void  ui_spring_init(UiSpring *s, float initial, float stiffness, float damping_ratio);
void  ui_spring_step(UiSpring *s, float dt);

void  ui_smooth_list_init(UiSmoothList *list);
void  ui_smooth_list_step(UiSmoothList *list, int cursor, int count,
                          float row_h, float view_h, float dt,
                          float *out_scroll_y, float *out_focus_y);

void  ui_anim_init_lut(void);
float ui_sin_lut(float rad);
float ui_cos_lut(float rad);

float    ui_clamp01(float t);
float    ui_ease_out_cubic(float t);
float    ui_ease_in_out_cubic(float t);
float    ui_ease_out_back(float t);
uint32_t ui_color_lerp(uint32_t c0, uint32_t c1, float t);
uint32_t ui_color_scale_alpha(uint32_t rgba, float alpha_mul);
float    ui_marquee_offset(float text_w, float max_w, float elapsed_sec);

#endif /* UI_ANIM_H */
