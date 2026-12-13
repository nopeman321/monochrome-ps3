/*
 * Monochrome Music Player - PlayStation 3 Port (PSL1GHT v2)
 */

#ifndef MONOCHROME_PS3_H
#define MONOCHROME_PS3_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#define APP_TITLE           "Monochrome"
#define APP_VERSION         "03.00"
#define APP_DISPLAY_VERSION "v3.0.0"
#define APP_TITLEID         "MONO00024"
#define APP_USER_AGENT      "Monochrome-PS3/3.0.0 (PSL1GHT; CellOS)"

/* ── Unified upstream API endpoint (apiv2 migration) ─────────────── */
#define MONO_API_HOST       "apiv2.monochrome.st"
#define MONO_API_PORT       443
#define MONO_API_USE_TLS    true
#define MONO_API_BASE_PATH  "/default"

#ifndef APP_BUILD_SHA
#define APP_BUILD_SHA       "nogit"
#endif

#ifndef APP_BUILD_TIME
#define APP_BUILD_TIME      "unknown"
#endif

#define MAX_SEARCH_RESULTS  40
#define MAX_QUEUE_ITEMS     64
#define VIS_BANDS           16
#define VIS_PCM_SAMPLES     128

/* ── Visualizer modes ────────────────────────────────────────────── */
typedef enum {
    VIZ_SPECTRUM_BARS    = 0,
    VIZ_TOPO_MESH        = 1,
    VIZ_RADIAL_RING      = 2,
    VIZ_VIB_OSCILLOSCOPE = 3,
    VIZ_MODE_COUNT       = 4
} VisualizerMode;

/* ── Cover art render modes ──────────────────────────────────────── */
typedef enum {
    COVER_MODE_1BIT_DITHER = 0,
    COVER_MODE_ORIGINAL    = 1,
} CoverArtMode;

/* ── Background theme modes ──────────────────────────────────────── */
typedef enum {
    BG_THEME_FRACTURE_HUD  = 0,
    BG_THEME_MATTE_SLABS   = 1,
    BG_THEME_LIQUID_CHROME = 2,
    BG_THEME_PURE_BLACK    = 3,
    BG_THEME_COUNT         = 4
} BgThemeMode;

#define ACCENT_PALETTE_COUNT   16
#define FONT_SIZE_PRESET_COUNT 7

/* ── Interface languages ─────────────────────────────────────────── */
typedef enum {
    LANG_ES    = 0, /* Español */
    LANG_EN    = 1, /* English */
    LANG_PT    = 2, /* Português */
    LANG_COUNT = 3
} AppLanguage;

/* ── Focus zones (input navigation) ──────────────────────────────── */
typedef enum {
    ZONE_LEFT_RAIL,
    ZONE_TOP_TABS,
    ZONE_MAIN_CONTENT,
    ZONE_RIGHT_DRAWER,
    ZONE_PLAYER_DOCK,
    ZONE_OSK,
} FocusZone;

/* ── Main application sections ───────────────────────────────────── */
typedef enum {
    SEC_SEARCH,
    SEC_HOME,
    SEC_LIBRARY,
    SEC_PLAYLISTS,
    SEC_INSTANCES,
    SEC_SETTINGS,
} MainSection;

/* ── Top filter tabs ─────────────────────────────────────────────── */
typedef enum {
    TAB_ALL,
    TAB_ALBUMS,
    TAB_ARTISTS,
    TAB_PLAYLISTS,
    TAB_TRACKS,
} TopFilterTab;

/* ── Repeat Modes ────────────────────────────────────────────────── */
typedef enum {
    REPEAT_OFF = 0,
    REPEAT_ALL = 1,
    REPEAT_ONE = 2
} RepeatMode;

/* ── Track metadata ──────────────────────────────────────────────── */
typedef struct TrackMetadata {
    char     id[64];
    char     title[128];
    char     artist[128];
    char     album[128];
    char     cover_url[256];
    char     stream_url[512];
    uint32_t duration_sec;
    uint32_t sample_rate;      /* 44100, 48000, 88200, 96000, 176400, 192000 */
    uint8_t  bit_depth;        /* 16 or 24 */
    bool     is_hi_res;
} TrackMetadata;

/* Album / Release metadata */
typedef struct AlbumMetadata {
    char     id[64];
    char     title[128];
    char     artist[128];
    char     cover_url[256];
    char     year[16];
    char     type[32];
    uint32_t track_count;
} AlbumMetadata;

/* Artist metadata */
typedef struct ArtistMetadata {
    char id[64];
    char name[128];
    char avatar_url[256];
    char bio[128];
} ArtistMetadata;

/* Playlist metadata */
typedef struct PlaylistMetadata {
    char     id[64];
    char     title[128];
    char     curator[64];
    char     description[128];
    uint32_t track_count;
} PlaylistMetadata;

/* ── Controller Input Actions ────────────────────────────────────── */
typedef enum {
    ACT_NONE = 0,
    ACT_UP,
    ACT_DOWN,
    ACT_LEFT,
    ACT_RIGHT,
    ACT_CROSS,     /* Confirm / Play / Select */
    ACT_CIRCLE,    /* Cancel / Back */
    ACT_SQUARE,    /* Visualizer / Backspace in OSK / Remove in Queue */
    ACT_TRIANGLE,  /* Queue / Space in OSK */
    ACT_L1,        /* Previous tab / track */
    ACT_R1,        /* Next tab / track */
    ACT_L2,        /* Seek back / Repeat mode in Queue */
    ACT_R2,        /* Seek forward */
    ACT_SELECT,    /* Favorite toggle / Reopen OSK / Clear Queue */
    ACT_START      /* Search / Play-Pause toggle */
} InputAction;

#endif /* MONOCHROME_PS3_H */
