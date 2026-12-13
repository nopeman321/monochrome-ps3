#ifndef UI_COMPONENTS_H
#define UI_COMPONENTS_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#include "monochrome.h"
#include "app_state.h"
#include "gfx_engine.h"
#include "ui_theme.h"
#include "cover_art.h"

/* ── Component visual states ─────────────────────────────────────── */
typedef enum {
    UI_COMPONENT_STATE_DEFAULT = 0,
    UI_COMPONENT_STATE_FOCUSED = (1 << 0),
    UI_COMPONENT_STATE_PLAYING = (1 << 1),
} UiComponentState;

/* ── DualShock 3 / Transport Sprite Sheet (5x4 grid) ────────────── */
typedef enum {
    DS3_GLYPH_CROSS = 0,  /* (0, 0) */
    DS3_GLYPH_CIRCLE,     /* (1, 0) */
    DS3_GLYPH_TRIANGLE,   /* (2, 0) */
    DS3_GLYPH_SQUARE,     /* (3, 0) */
    DS3_GLYPH_L1,         /* (4, 0) */
    DS3_GLYPH_R1,         /* (0, 1) */
    DS3_GLYPH_L2,         /* (1, 1) */
    DS3_GLYPH_R2,         /* (2, 1) */
    DS3_GLYPH_L3,         /* (3, 1) */
    DS3_GLYPH_R3,         /* (4, 1) */
    DS3_GLYPH_START,      /* (0, 2) */
    DS3_GLYPH_SELECT,     /* (1, 2) */
    DS3_GLYPH_PLAY,       /* (2, 2) */
    DS3_GLYPH_PAUSE,      /* (3, 2) */
    DS3_GLYPH_STOP,       /* (4, 2) */
    DS3_GLYPH_PREV,       /* (0, 3) */
    DS3_GLYPH_NEXT,       /* (1, 3) */
    DS3_GLYPH_SHUFFLE,    /* (2, 3) */
    DS3_GLYPH_REPEAT,     /* (3, 3) */
    DS3_GLYPH_COUNT
} Ds3GlyphId;

void ui_draw_ds3_glyph(Ds3GlyphId glyph, float x, float y, float w, float h, uint32_t tint);
void ui_components_shutdown(void);
float ui_draw_glyph_hint(Ds3GlyphId glyph, float x, float y, float glyph_sz,
                         const char *label, float font_sz, uint32_t glyph_tint, uint32_t text_tint);

/* ── album_card_render (Tarjeta editorial 1:1 estilo Monochrome Web) */
void album_card_render(float x, float y, float w, float h,
                       const AppTrack *track,
                       UiComponentState state);

/* ── artist_card_render (Tarjeta de artista con avatar enmarcado) ─── */
void artist_card_render(float x, float y, float w, float h,
                        const AppTrack *artist,
                        UiComponentState state);

/* ── track_row_render ────────────────────────────────────────────── */
void track_row_render(float x, float y, float w, float h,
                      uint32_t index, const AppTrack *track,
                      UiComponentState state);
void track_row_render_ex(float x, float y, float w, float h,
                         uint32_t index, const AppTrack *track,
                         UiComponentState state, bool draw_bg, float elapsed_sec);

#endif /* UI_COMPONENTS_H */
