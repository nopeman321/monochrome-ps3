#ifndef COVER_ART_H
#define COVER_ART_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#include "monochrome.h"
#include "gfx_engine.h"

#define MAX_COVER_CACHE 16

typedef struct {
    char       url[512];
    GfxTexture tex_og;
    bool       has_og;
    uint32_t   last_access;
    bool       ready;
    int        width;
    int        height;
} CoverCacheEntry;

void         cover_art_init(void);
void         cover_art_shutdown(void);
void         cover_art_process_uploads(void);
bool         cover_art_load(const char *url, CoverArtMode mode);
void         cover_art_set_mode(CoverArtMode mode);
CoverArtMode cover_art_get_mode(void);
bool         cover_art_get_texture(const char *url, GfxTexture *out);
void         cover_art_clear(const char *url);
void         cover_art_clear_all(void);
bool         cover_art_is_cached(const char *url);

#endif /* COVER_ART_H */
