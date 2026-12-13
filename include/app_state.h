#ifndef APP_STATE_H
#define APP_STATE_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#include "monochrome.h"

/* Unified Track struct (eliminates manual field-by-field duplication) */
typedef TrackMetadata AppTrack;

/* ── Library contextual sub-tabs ─────────────────────────────────── */
typedef enum {
    LIB_TAB_FAVORITES = 0,
    LIB_TAB_RECENT    = 1,
    LIB_TAB_OFFLINE   = 2,
    LIB_TAB_ALBUMS    = 3,
    LIB_TAB_COUNT     = 4
} LibrarySubTab;

/* ── Application context: pure state, no graphics calls ──────────── */
typedef struct {
    /* Navigation */
    MainSection      active_section;
    TopFilterTab     active_top_tab;
    FocusZone        focus_zone;
    bool             left_rail_expanded;
    bool             right_drawer_open;
    bool             visualizer_fullscreen;

    /* Active search results catalog (SEC_SEARCH) */
    AppTrack         tracks[MAX_SEARCH_RESULTS];
    uint32_t         track_count;
    AppTrack         albums[MAX_SEARCH_RESULTS];
    uint32_t         album_count;
    AppTrack         artists[MAX_SEARCH_RESULTS];
    uint32_t         artist_count;
    AppTrack         playlists[MAX_SEARCH_RESULTS];
    uint32_t         playlist_count;

    /* Independent Home featured catalog (preserved across searches) */
    AppTrack         featured_tracks[MAX_SEARCH_RESULTS];
    uint32_t         featured_track_count;
    AppTrack         featured_albums[MAX_SEARCH_RESULTS];
    uint32_t         featured_album_count;
    AppTrack         featured_artists[MAX_SEARCH_RESULTS];
    uint32_t         featured_artist_count;
    AppTrack         featured_playlists[MAX_SEARCH_RESULTS];
    uint32_t         featured_playlist_count;

    /* Persistent Personal Library (library.json + HDD FLAC cache) */
    AppTrack         favorites[MAX_QUEUE_ITEMS];
    uint32_t         favorite_count;
    AppTrack         recent_tracks[MAX_SEARCH_RESULTS];
    uint32_t         recent_count;
    AppTrack         offline_tracks[MAX_SEARCH_RESULTS];
    uint32_t         offline_count;
    uint32_t         offline_cache_files;
    uint64_t         offline_cache_bytes;

    /* Playback queue (64 slots) */
    AppTrack         queue[MAX_QUEUE_ITEMS];
    uint32_t         queue_count;
    uint32_t         queue_index;

    /* Current track & playback */
    AppTrack         current_track;
    bool             has_current_track;
    RepeatMode       repeat_mode;
    bool             shuffle;

    /* Search */
    char             search_query[128];
    bool             search_active;
    bool             search_error;

    /* Unified persistent configuration (config.cfg) */
    AppLanguage      language;
    CoverArtMode     cover_mode;
    BgThemeMode      bg_theme;
    VisualizerMode   visualizer_mode;
    int              accent_color_idx;
    int              font_size_idx;
    int              overscan_x;
    int              overscan_y;
    float            overscan_scale;
    float            master_volume;
    uint32_t         http_timeout_ms;
    uint32_t         http_max_retries;
    int              instance_idx;
    char             active_api_host[128];
    char             active_api_base_path[64];
    char             session_token[512];
    int64_t          session_expires; /* Unix epoch seconds (0 = unknown/trust until 401) */
} AppContext;

/* ── Public API ──────────────────────────────────────────────────── */
extern AppContext g_app_state;

void app_state_init(void);
bool app_state_load_config(void);
bool app_state_save_config(void);

/* Persistent Personal Library (JSON) & Offline HDD Cache */
bool app_state_load_library(void);
bool app_state_save_library(void);
bool app_state_is_favorite(const char *track_id);
bool app_state_toggle_favorite(const AppTrack *track);
void app_state_scan_offline_cache(void);
void app_state_clear_offline_cache(void);
void app_state_capture_featured_if_empty(void);

/* Configurable API Instances */
int         app_state_get_instance_count(void);
const char *app_state_get_instance_label(int idx);
void        app_state_set_instance(int idx);

/* Playback session token */
bool        app_state_has_valid_session(void);
void        app_state_set_session(const char *token, int64_t expires);
void        app_state_clear_session(void);

/* Recent tracks & playback queue */
void app_state_add_recent(const char *track_id, const char *title);
void app_state_add_recent_track(const AppTrack *track);
bool app_state_queue_push(const AppTrack *track);
bool app_state_queue_play_or_push(const AppTrack *track);
void app_state_queue_remove(uint32_t index);
void app_state_queue_clear(void);
bool app_state_queue_next(AppTrack *out);
bool app_state_queue_prev(AppTrack *out);

/* Navigation & section-aware catalog accessors */
void app_state_set_section(MainSection section);
void app_state_set_top_tab(TopFilterTab tab);
void app_state_set_focus_zone(FocusZone zone);
const AppTrack *app_state_get_tab_items(TopFilterTab tab, int *out_count, const char **out_heading);

#endif /* APP_STATE_H */
