/*
 * Monochrome PS3 - Application State & Persistent Personal Library (Phase 3 Part 1)
 * - Atomic unified config.cfg (replaces screen_config.txt duplication)
 * - Atomic library.json persistence (favorites[64] + recent_tracks[40]) via cJSON
 * - Offline HDD FLAC cache scanner (/dev_hdd0/tmp/monochrome/cache/*.flac) with
 *   metadata cross-referencing + native FLAC STREAMINFO header parser fallback
 * - Independent Home featured catalog vs Search catalog
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <dirent.h>
#include <unistd.h>
#include <sys/stat.h>

#include "app_state.h"
#include "monochrome.h"
#include "http_client.h"
#include "audio_engine.h"
#include "net_hal.h"
#include "ui_i18n.h"
#include "cJSON.h"

#define CONFIG_PATH_PRIMARY   "/dev_hdd0/game/MONO00024/USRDIR/config.cfg"
#define CONFIG_PATH_FALLBACK  "/dev_hdd0/tmp/monochrome/config.cfg"
#define LEGACY_SCREEN_CONFIG  "/dev_hdd0/tmp/monochrome/screen_config.txt"

#define LIBRARY_PATH_PRIMARY  "/dev_hdd0/game/MONO00024/USRDIR/library.json"
#define LIBRARY_PATH_FALLBACK "/dev_hdd0/tmp/monochrome/library.json"

#define CACHE_DIR_PRIMARY     "/dev_hdd0/tmp/monochrome/cache"
#define CACHE_DIR_SECONDARY   "/dev_hdd0/tmp/monochrome/tracks"

typedef struct {
    const char *label;
    const char *host;
    const char *base_path;
} ApiInstancePreset;

static const ApiInstancePreset k_instances[] = {
    { "apiv2.monochrome.st/default (Principal TLS 1.2)", "apiv2.monochrome.st", "/default" },
    { "apiv2.monochrome.st/default (Mirror Global CDN)", "apiv2.monochrome.st", "/default" },
    { "tracks.monochrome.st (Legacy Redirect 308)",      "tracks.monochrome.st", "" }
};
#define INSTANCE_PRESET_COUNT ((int)(sizeof(k_instances) / sizeof(k_instances[0])))

AppContext g_app_state;

static bool track_is_empty(const AppTrack *t)
{
    return !t || t->id[0] == '\0';
}

static void track_clear(AppTrack *t)
{
    memset(t, 0, sizeof(*t));
}

static int find_recent_by_id(const char *track_id)
{
    if (!track_id || !track_id[0]) return -1;
    for (uint32_t i = 0; i < g_app_state.recent_count; i++) {
        if (strcmp(g_app_state.recent_tracks[i].id, track_id) == 0)
            return (int)i;
    }
    return -1;
}

static int find_favorite_by_id(const char *track_id)
{
    if (!track_id || !track_id[0]) return -1;
    for (uint32_t i = 0; i < g_app_state.favorite_count; i++) {
        if (strcmp(g_app_state.favorites[i].id, track_id) == 0)
            return (int)i;
    }
    return -1;
}

static int find_queue_by_id(const char *track_id)
{
    if (!track_id || !track_id[0]) return -1;
    for (uint32_t i = 0; i < g_app_state.queue_count; i++) {
        if (strcmp(g_app_state.queue[i].id, track_id) == 0)
            return (int)i;
    }
    return -1;
}

int app_state_get_instance_count(void)
{
    return INSTANCE_PRESET_COUNT;
}

const char *app_state_get_instance_label(int idx)
{
    if (idx < 0 || idx >= INSTANCE_PRESET_COUNT) idx = 0;
    return k_instances[idx].label;
}

void app_state_set_instance(int idx)
{
    if (idx < 0 || idx >= INSTANCE_PRESET_COUNT) idx = 0;
    g_app_state.instance_idx = idx;
    strncpy(g_app_state.active_api_host, k_instances[idx].host, sizeof(g_app_state.active_api_host) - 1);
    g_app_state.active_api_host[sizeof(g_app_state.active_api_host) - 1] = '\0';
    strncpy(g_app_state.active_api_base_path, k_instances[idx].base_path, sizeof(g_app_state.active_api_base_path) - 1);
    g_app_state.active_api_base_path[sizeof(g_app_state.active_api_base_path) - 1] = '\0';
}

bool app_state_has_valid_session(void)
{
    if (g_app_state.session_token[0] == '\0') {
        return false;
    }
    if (g_app_state.session_expires > 0) {
        return (net_hal_get_utc_time() < g_app_state.session_expires - 60LL);
    }
    return true;
}

void app_state_set_session(const char *token, int64_t expires)
{
    if (!token || token[0] == '\0') {
        app_state_clear_session();
        return;
    }
    strncpy(g_app_state.session_token, token, sizeof(g_app_state.session_token) - 1);
    g_app_state.session_token[sizeof(g_app_state.session_token) - 1] = '\0';
    g_app_state.session_expires = expires;
}

void app_state_clear_session(void)
{
    memset(g_app_state.session_token, 0, sizeof(g_app_state.session_token));
    g_app_state.session_expires = 0;
}

void app_state_init(void)
{
    memset(&g_app_state, 0, sizeof(g_app_state));

    g_app_state.active_section        = SEC_HOME;
    g_app_state.active_top_tab        = TAB_ALL;
    g_app_state.focus_zone            = ZONE_MAIN_CONTENT;
    g_app_state.left_rail_expanded    = false;
    g_app_state.right_drawer_open     = false;
    g_app_state.visualizer_fullscreen = false;

    g_app_state.has_current_track = false;
    track_clear(&g_app_state.current_track);

    g_app_state.language         = LANG_ES;
    g_app_state.cover_mode       = COVER_MODE_ORIGINAL;
    g_app_state.bg_theme         = BG_THEME_FRACTURE_HUD;
    g_app_state.visualizer_mode  = VIZ_SPECTRUM_BARS;
    g_app_state.repeat_mode      = REPEAT_OFF;
    g_app_state.accent_color_idx = 0;
    g_app_state.font_size_idx    = 2; /* 100% Normal */
    g_app_state.overscan_x       = 0;
    g_app_state.overscan_y       = 0;
    g_app_state.overscan_scale   = 1.0f;
    g_app_state.master_volume    = 0.85f;
    g_app_state.http_timeout_ms  = 12000;
    g_app_state.http_max_retries = 4;

    app_state_set_instance(0);
    http_set_timeout_ms((int)g_app_state.http_timeout_ms);
    http_set_max_retries((int)g_app_state.http_max_retries);
}

static const char *visualizer_mode_to_id(VisualizerMode m)
{
    switch (m) {
        case VIZ_TOPO_MESH:        return "topo_mesh";
        case VIZ_RADIAL_RING:      return "radial_ring";
        case VIZ_VIB_OSCILLOSCOPE: return "oscilloscope";
        case VIZ_SPECTRUM_BARS:
        default:                   return "bars";
    }
}

static VisualizerMode visualizer_mode_from_id(const char *val)
{
    if (strcmp(val, "topo_mesh") == 0 || strcmp(val, "1") == 0)    return VIZ_TOPO_MESH;
    if (strcmp(val, "radial_ring") == 0 || strcmp(val, "2") == 0)  return VIZ_RADIAL_RING;
    if (strcmp(val, "oscilloscope") == 0 || strcmp(val, "3") == 0) return VIZ_VIB_OSCILLOSCOPE;
    return VIZ_SPECTRUM_BARS;
}

bool app_state_load_config(void)
{
    /* Migrate legacy screen_config.txt once if present, then remove it */
    FILE *fl = fopen(LEGACY_SCREEN_CONFIG, "r");
    if (fl) {
        int ox = 0, oy = 0;
        float sc = 1.0f;
        if (fscanf(fl, "%d\n%d\n%f", &ox, &oy, &sc) >= 3) {
            g_app_state.overscan_x = ox;
            g_app_state.overscan_y = oy;
            if (sc >= 0.70f && sc <= 1.00f) g_app_state.overscan_scale = sc;
        }
        fclose(fl);
        remove(LEGACY_SCREEN_CONFIG);
    }

    FILE *f = fopen(CONFIG_PATH_PRIMARY, "r");
    if (!f) f = fopen(CONFIG_PATH_FALLBACK, "r");
    if (!f) return false;

    char line[768];
    while (fgets(line, sizeof(line), f)) {
        if (line[0] == '\n' || line[0] == '\r' || line[0] == '#' || line[0] == ';')
            continue;

        char key[64] = {0};
        char val[640] = {0};
        if (sscanf(line, "%63[^=]=%639[^\n\r]", key, val) != 2)
            continue;

        if (strcmp(key, "language") == 0) {
            int l = atoi(val);
            g_app_state.language = (l < 0 || l >= LANG_COUNT) ? LANG_ES : (AppLanguage)l;
        } else if (strcmp(key, "cover_mode") == 0) {
            int cm = atoi(val);
            g_app_state.cover_mode = (cm >= 0 && cm <= 1) ? (CoverArtMode)cm : COVER_MODE_ORIGINAL;
        } else if (strcmp(key, "bg_theme") == 0) {
            int t = atoi(val);
            g_app_state.bg_theme = (t < 0 || t >= BG_THEME_COUNT) ? BG_THEME_FRACTURE_HUD : (BgThemeMode)t;
        } else if (strcmp(key, "visualizer_mode") == 0) {
            g_app_state.visualizer_mode = visualizer_mode_from_id(val);
        } else if (strcmp(key, "repeat_mode") == 0) {
            int rm = atoi(val);
            g_app_state.repeat_mode = (rm >= 0 && rm <= 2) ? (RepeatMode)rm : REPEAT_OFF;
        } else if (strcmp(key, "accent_color_idx") == 0) {
            int c = atoi(val);
            g_app_state.accent_color_idx = (c < 0 || c >= ACCENT_PALETTE_COUNT) ? 0 : c;
        } else if (strcmp(key, "font_size_idx") == 0) {
            int fz = atoi(val);
            g_app_state.font_size_idx = (fz < 0 || fz >= FONT_SIZE_PRESET_COUNT) ? 2 : fz;
        } else if (strcmp(key, "overscan_x") == 0) {
            int ox = atoi(val);
            if (ox < -120) ox = -120;
            if (ox > 120)  ox = 120;
            g_app_state.overscan_x = ox;
        } else if (strcmp(key, "overscan_y") == 0) {
            int oy = atoi(val);
            if (oy < -80) oy = -80;
            if (oy > 80)  oy = 80;
            g_app_state.overscan_y = oy;
        } else if (strcmp(key, "overscan_scale") == 0) {
            g_app_state.overscan_scale = (float)atof(val);
            if (g_app_state.overscan_scale < 0.70f || g_app_state.overscan_scale > 1.00f)
                g_app_state.overscan_scale = 1.0f;
        } else if (strcmp(key, "master_volume") == 0) {
            float v = (float)atof(val);
            if (v < 0.0f) v = 0.0f;
            if (v > 1.0f) v = 1.0f;
            g_app_state.master_volume = v;
        } else if (strcmp(key, "http_timeout_ms") == 0) {
            int t = atoi(val);
            if (t < 5000) t = 12000;
            if (t > 60000) t = 60000;
            g_app_state.http_timeout_ms = (uint32_t)t;
        } else if (strcmp(key, "http_max_retries") == 0) {
            int r = atoi(val);
            if (r < 1) r = 1;
            if (r > 10) r = 10;
            g_app_state.http_max_retries = (uint32_t)r;
        } else if (strcmp(key, "instance_idx") == 0) {
            app_state_set_instance(atoi(val));
        } else if (strcmp(key, "session_token") == 0) {
            strncpy(g_app_state.session_token, val, sizeof(g_app_state.session_token) - 1);
            g_app_state.session_token[sizeof(g_app_state.session_token) - 1] = '\0';
        } else if (strcmp(key, "session_expires") == 0) {
            g_app_state.session_expires = (int64_t)strtoll(val, NULL, 10);
        }
    }

    fclose(f);
    http_set_timeout_ms((int)g_app_state.http_timeout_ms);
    http_set_max_retries((int)g_app_state.http_max_retries);
    return true;
}

static bool write_config_atomic(const char *path)
{
    char tmp_path[300];
    snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", path);
    FILE *f = fopen(tmp_path, "w");
    if (!f) return false;

    fprintf(f, "# Monochrome PS3 - Configuracion persistente unificada\n");
    fprintf(f, "language=%d\n", (int)g_app_state.language);
    fprintf(f, "cover_mode=%d\n", (int)g_app_state.cover_mode);
    fprintf(f, "bg_theme=%d\n", (int)g_app_state.bg_theme);
    fprintf(f, "visualizer_mode=%s\n", visualizer_mode_to_id(g_app_state.visualizer_mode));
    fprintf(f, "repeat_mode=%d\n", (int)g_app_state.repeat_mode);
    fprintf(f, "accent_color_idx=%d\n", g_app_state.accent_color_idx);
    fprintf(f, "font_size_idx=%d\n", g_app_state.font_size_idx);
    fprintf(f, "overscan_x=%d\n", g_app_state.overscan_x);
    fprintf(f, "overscan_y=%d\n", g_app_state.overscan_y);
    fprintf(f, "overscan_scale=%.3f\n", g_app_state.overscan_scale);
    fprintf(f, "master_volume=%.3f\n", g_app_state.master_volume);
    fprintf(f, "http_timeout_ms=%u\n", g_app_state.http_timeout_ms);
    fprintf(f, "http_max_retries=%u\n", g_app_state.http_max_retries);
    fprintf(f, "instance_idx=%d\n", g_app_state.instance_idx);
    if (g_app_state.session_token[0] != '\0') {
        fprintf(f, "session_token=%s\n", g_app_state.session_token);
        fprintf(f, "session_expires=%lld\n", (long long)g_app_state.session_expires);
    }

    fflush(f);
    fclose(f);
    remove(path);
    return (rename(tmp_path, path) == 0);
}

bool app_state_save_config(void)
{
    if (write_config_atomic(CONFIG_PATH_PRIMARY)) {
        return true;
    }
    mkdir("/dev_hdd0/tmp", 0777);
    mkdir("/dev_hdd0/tmp/monochrome", 0777);
    return write_config_atomic(CONFIG_PATH_FALLBACK);
}

/* ── Atomic JSON Personal Library Persistence (library.json) ────── */

static void json_array_to_tracks(const cJSON *arr, AppTrack *out, uint32_t max_items, uint32_t *out_count)
{
    *out_count = 0;
    if (!arr || !cJSON_IsArray(arr)) return;
    int n = cJSON_GetArraySize(arr);
    uint32_t cnt = 0;
    for (int i = 0; i < n && cnt < max_items; i++) {
        const cJSON *it = cJSON_GetArrayItem(arr, i);
        if (!it || !cJSON_IsObject(it)) continue;
        const cJSON *jid = cJSON_GetObjectItemCaseSensitive(it, "id");
        if (!jid || !cJSON_IsString(jid) || !jid->valuestring || !jid->valuestring[0]) continue;

        AppTrack *t = &out[cnt];
        track_clear(t);
        strncpy(t->id, jid->valuestring, sizeof(t->id) - 1);

        const cJSON *jtitle = cJSON_GetObjectItemCaseSensitive(it, "title");
        if (jtitle && cJSON_IsString(jtitle) && jtitle->valuestring)
            strncpy(t->title, jtitle->valuestring, sizeof(t->title) - 1);

        const cJSON *jartist = cJSON_GetObjectItemCaseSensitive(it, "artist");
        if (jartist && cJSON_IsString(jartist) && jartist->valuestring)
            strncpy(t->artist, jartist->valuestring, sizeof(t->artist) - 1);

        const cJSON *jalbum = cJSON_GetObjectItemCaseSensitive(it, "album");
        if (jalbum && cJSON_IsString(jalbum) && jalbum->valuestring)
            strncpy(t->album, jalbum->valuestring, sizeof(t->album) - 1);

        const cJSON *jcov = cJSON_GetObjectItemCaseSensitive(it, "cover_url");
        if (jcov && cJSON_IsString(jcov) && jcov->valuestring)
            strncpy(t->cover_url, jcov->valuestring, sizeof(t->cover_url) - 1);

        const cJSON *jdur = cJSON_GetObjectItemCaseSensitive(it, "duration_sec");
        if (jdur && cJSON_IsNumber(jdur) && jdur->valueint > 0)
            t->duration_sec = (uint32_t)jdur->valueint;

        cnt++;
    }
    *out_count = cnt;
}

static cJSON *tracks_to_json_array(const AppTrack *items, uint32_t count)
{
    cJSON *arr = cJSON_CreateArray();
    if (!arr) return NULL;
    for (uint32_t i = 0; i < count; i++) {
        if (track_is_empty(&items[i])) continue;
        cJSON *obj = cJSON_CreateObject();
        if (!obj) continue;
        cJSON_AddStringToObject(obj, "id", items[i].id);
        cJSON_AddStringToObject(obj, "title", items[i].title);
        cJSON_AddStringToObject(obj, "artist", items[i].artist);
        cJSON_AddStringToObject(obj, "album", items[i].album);
        cJSON_AddStringToObject(obj, "cover_url", items[i].cover_url);
        cJSON_AddNumberToObject(obj, "duration_sec", (double)items[i].duration_sec);
        cJSON_AddItemToArray(arr, obj);
    }
    return arr;
}

bool app_state_load_library(void)
{
    FILE *f = fopen(LIBRARY_PATH_PRIMARY, "rb");
    if (!f) f = fopen(LIBRARY_PATH_FALLBACK, "rb");
    if (!f) return false;

    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return false; }
    long fsize = ftell(f);
    if (fsize <= 2 || fsize > 1024 * 1024 || fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        return false;
    }

    char *buf = (char *)malloc((size_t)fsize + 1u);
    if (!buf) { fclose(f); return false; }
    size_t nread = fread(buf, 1u, (size_t)fsize, f);
    fclose(f);
    buf[nread] = '\0';

    cJSON *root = cJSON_Parse(buf);
    free(buf);
    if (!root) return false;

    json_array_to_tracks(cJSON_GetObjectItemCaseSensitive(root, "favorites"),
                         g_app_state.favorites, MAX_QUEUE_ITEMS, &g_app_state.favorite_count);
    json_array_to_tracks(cJSON_GetObjectItemCaseSensitive(root, "recent_tracks"),
                         g_app_state.recent_tracks, MAX_SEARCH_RESULTS, &g_app_state.recent_count);

    cJSON_Delete(root);
    return true;
}

static bool write_library_atomic(const char *path, const char *json_str, size_t len)
{
    char tmp_path[300];
    snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", path);
    FILE *f = fopen(tmp_path, "wb");
    if (!f) return false;
    size_t w = fwrite(json_str, 1u, len, f);
    fflush(f);
    fclose(f);
    if (w != len) {
        remove(tmp_path);
        return false;
    }
    remove(path);
    return (rename(tmp_path, path) == 0);
}

bool app_state_save_library(void)
{
    cJSON *root = cJSON_CreateObject();
    if (!root) return false;

    cJSON *fav_arr = tracks_to_json_array(g_app_state.favorites, g_app_state.favorite_count);
    cJSON *rec_arr = tracks_to_json_array(g_app_state.recent_tracks, g_app_state.recent_count);
    if (fav_arr) cJSON_AddItemToObject(root, "favorites", fav_arr);
    if (rec_arr) cJSON_AddItemToObject(root, "recent_tracks", rec_arr);

    char *json_str = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!json_str) return false;

    size_t len = strlen(json_str);
    bool ok = write_library_atomic(LIBRARY_PATH_PRIMARY, json_str, len);
    if (!ok) {
        mkdir("/dev_hdd0/tmp", 0777);
        mkdir("/dev_hdd0/tmp/monochrome", 0777);
        ok = write_library_atomic(LIBRARY_PATH_FALLBACK, json_str, len);
    }
    free(json_str);
    return ok;
}

bool app_state_is_favorite(const char *track_id)
{
    return (find_favorite_by_id(track_id) >= 0);
}

bool app_state_toggle_favorite(const AppTrack *track)
{
    if (track_is_empty(track)) return false;
    int idx = find_favorite_by_id(track->id);
    bool now_fav = false;

    if (idx >= 0) {
        if ((uint32_t)(idx + 1) < g_app_state.favorite_count) {
            memmove(&g_app_state.favorites[idx], &g_app_state.favorites[idx + 1],
                    (size_t)(g_app_state.favorite_count - (uint32_t)idx - 1u) * sizeof(AppTrack));
        }
        g_app_state.favorite_count--;
        now_fav = false;
    } else {
        if (g_app_state.favorite_count >= MAX_QUEUE_ITEMS) {
            g_app_state.favorite_count = MAX_QUEUE_ITEMS - 1;
        }
        if (g_app_state.favorite_count > 0) {
            memmove(&g_app_state.favorites[1], &g_app_state.favorites[0],
                    (size_t)g_app_state.favorite_count * sizeof(AppTrack));
        }
        g_app_state.favorites[0] = *track;
        g_app_state.favorite_count++;
        now_fav = true;
    }

    app_state_save_library();
    return now_fav;
}

/* ── Offline HDD FLAC Cache Scanner & STREAMINFO Parser ─────────── */

static bool lookup_known_track_metadata(const char *id, AppTrack *out)
{
    int fi = find_favorite_by_id(id);
    if (fi >= 0) { *out = g_app_state.favorites[fi]; return true; }

    int ri = find_recent_by_id(id);
    if (ri >= 0) { *out = g_app_state.recent_tracks[ri]; return true; }

    for (uint32_t i = 0; i < g_app_state.track_count; i++) {
        if (strcmp(g_app_state.tracks[i].id, id) == 0) {
            *out = g_app_state.tracks[i];
            return true;
        }
    }
    for (uint32_t i = 0; i < g_app_state.featured_track_count; i++) {
        if (strcmp(g_app_state.featured_tracks[i].id, id) == 0) {
            *out = g_app_state.featured_tracks[i];
            return true;
        }
    }
    int qi = find_queue_by_id(id);
    if (qi >= 0) { *out = g_app_state.queue[qi]; return true; }

    return false;
}

static void parse_flac_streaminfo_header(const char *filepath, AppTrack *t)
{
    FILE *f = fopen(filepath, "rb");
    if (!f) return;
    uint8_t hdr[42];
    size_t n = fread(hdr, 1u, sizeof(hdr), f);
    fclose(f);
    if (n < 42 || memcmp(hdr, "fLaC", 4) != 0 || (hdr[4] & 0x7Fu) != 0u) return;

    /* STREAMINFO payload starts at byte 8 (18 bytes after block header):
     * bytes 18..25 contain sampleRate (20b), channels-1 (3b), bps-1 (5b), totalSamples (36b) */
    const uint8_t *si = hdr + 8;
    uint32_t srate = ((uint32_t)si[10] << 12) | ((uint32_t)si[11] << 4) | ((uint32_t)si[12] >> 4);
    uint8_t  bps   = (uint8_t)((((si[12] & 0x01u) << 4) | (si[13] >> 4)) + 1u);
    uint64_t total_samples = ((uint64_t)(si[13] & 0x0Fu) << 32) |
                             ((uint64_t)si[14] << 24) |
                             ((uint64_t)si[15] << 16) |
                             ((uint64_t)si[16] << 8)  |
                             (uint64_t)si[17];
    if (srate > 0) {
        t->sample_rate = srate;
        t->bit_depth = bps;
        t->is_hi_res = (srate > 48000 || bps > 16);
        if (t->duration_sec == 0 && total_samples > 0) {
            t->duration_sec = (uint32_t)(total_samples / (uint64_t)srate);
        }
    }
}

static void scan_one_cache_dir(const char *dir_path)
{
    DIR *dir = opendir(dir_path);
    if (!dir) return;

    struct dirent *ent;
    while ((ent = readdir(dir)) != NULL) {
        if (ent->d_name[0] == '.') continue;
        size_t nlen = strlen(ent->d_name);
        if (nlen <= 5 || strcasecmp(ent->d_name + nlen - 5, ".flac") != 0) continue;

        char full_path[512];
        snprintf(full_path, sizeof(full_path), "%s/%s", dir_path, ent->d_name);
        struct stat st;
        if (stat(full_path, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size <= 1024) continue;

        g_app_state.offline_cache_files++;
        g_app_state.offline_cache_bytes += (uint64_t)st.st_size;

        if (g_app_state.offline_count >= MAX_SEARCH_RESULTS) continue;

        char id[64];
        size_t id_len = nlen - 5;
        if (id_len >= sizeof(id)) id_len = sizeof(id) - 1;
        memcpy(id, ent->d_name, id_len);
        id[id_len] = '\0';

        /* Avoid duplicates if present in both cache and tracks dirs */
        bool dup = false;
        for (uint32_t i = 0; i < g_app_state.offline_count; i++) {
            if (strcmp(g_app_state.offline_tracks[i].id, id) == 0) { dup = true; break; }
        }
        if (dup) continue;

        AppTrack *dst = &g_app_state.offline_tracks[g_app_state.offline_count];
        if (!lookup_known_track_metadata(id, dst)) {
            track_clear(dst);
            strncpy(dst->id, id, sizeof(dst->id) - 1);
            snprintf(dst->title, sizeof(dst->title), "FLAC Offline #%s", id);
            snprintf(dst->artist, sizeof(dst->artist), "Monochrome HDD Cache (%.1f MB)",
                     (double)st.st_size / (1024.0 * 1024.0));
            strncpy(dst->album, "Offline Lossless", sizeof(dst->album) - 1);
        }
        parse_flac_streaminfo_header(full_path, dst);
        g_app_state.offline_count++;
    }
    closedir(dir);
}

void app_state_scan_offline_cache(void)
{
    g_app_state.offline_count = 0;
    g_app_state.offline_cache_files = 0;
    g_app_state.offline_cache_bytes = 0;
    scan_one_cache_dir(CACHE_DIR_PRIMARY);
    scan_one_cache_dir(CACHE_DIR_SECONDARY);
}

void app_state_clear_offline_cache(void)
{
    DIR *dir = opendir(CACHE_DIR_PRIMARY);
    if (dir) {
        struct dirent *ent;
        while ((ent = readdir(dir)) != NULL) {
            if (ent->d_name[0] == '.') continue;
            char fpath[512];
            snprintf(fpath, sizeof(fpath), "%s/%s", CACHE_DIR_PRIMARY, ent->d_name);
            unlink(fpath);
        }
        closedir(dir);
    }
    app_state_scan_offline_cache();
}

void app_state_capture_featured_if_empty(void)
{
    if (g_app_state.featured_track_count == 0 && g_app_state.track_count > 0) {
        g_app_state.featured_track_count = g_app_state.track_count;
        memcpy(g_app_state.featured_tracks, g_app_state.tracks,
               (size_t)g_app_state.track_count * sizeof(AppTrack));
    }
    if (g_app_state.featured_album_count == 0 && g_app_state.album_count > 0) {
        g_app_state.featured_album_count = g_app_state.album_count;
        memcpy(g_app_state.featured_albums, g_app_state.albums,
               (size_t)g_app_state.album_count * sizeof(AppTrack));
    }
    if (g_app_state.featured_artist_count == 0 && g_app_state.artist_count > 0) {
        g_app_state.featured_artist_count = g_app_state.artist_count;
        memcpy(g_app_state.featured_artists, g_app_state.artists,
               (size_t)g_app_state.artist_count * sizeof(AppTrack));
    }
    if (g_app_state.featured_playlist_count == 0 && g_app_state.playlist_count > 0) {
        g_app_state.featured_playlist_count = g_app_state.playlist_count;
        memcpy(g_app_state.featured_playlists, g_app_state.playlists,
               (size_t)g_app_state.playlist_count * sizeof(AppTrack));
    }
}

/* ── Recent Tracks & Playback Queue ─────────────────────────────── */

void app_state_add_recent_track(const AppTrack *track)
{
    if (track_is_empty(track)) return;

    int idx = find_recent_by_id(track->id);
    if (idx >= 0) {
        AppTrack updated = *track;
        if (idx > 0) {
            memmove(&g_app_state.recent_tracks[1], &g_app_state.recent_tracks[0],
                    (size_t)idx * sizeof(AppTrack));
        }
        g_app_state.recent_tracks[0] = updated;
        app_state_save_library();
        return;
    }

    if (g_app_state.recent_count >= MAX_SEARCH_RESULTS) {
        g_app_state.recent_count = MAX_SEARCH_RESULTS - 1;
    }
    if (g_app_state.recent_count > 0) {
        memmove(&g_app_state.recent_tracks[1], &g_app_state.recent_tracks[0],
                g_app_state.recent_count * sizeof(AppTrack));
    }
    g_app_state.recent_tracks[0] = *track;
    g_app_state.recent_count++;
    app_state_save_library();
}

void app_state_add_recent(const char *track_id, const char *title)
{
    if (!track_id || !title) return;
    AppTrack tmp;
    track_clear(&tmp);
    strncpy(tmp.id, track_id, sizeof(tmp.id) - 1);
    strncpy(tmp.title, title, sizeof(tmp.title) - 1);
    app_state_add_recent_track(&tmp);
}

bool app_state_queue_push(const AppTrack *track)
{
    if (track_is_empty(track)) return false;
    if (g_app_state.queue_count >= MAX_QUEUE_ITEMS) return false;
    g_app_state.queue[g_app_state.queue_count] = *track;
    g_app_state.queue_count++;
    return true;
}

bool app_state_queue_play_or_push(const AppTrack *track)
{
    if (track_is_empty(track)) return false;

    int existing = find_queue_by_id(track->id);
    if (existing >= 0) {
        g_app_state.queue[existing] = *track;
        g_app_state.queue_index = (uint32_t)existing;
    } else {
        if (g_app_state.queue_count >= MAX_QUEUE_ITEMS) {
            memmove(&g_app_state.queue[0], &g_app_state.queue[1],
                    (MAX_QUEUE_ITEMS - 1) * sizeof(AppTrack));
            g_app_state.queue_count = MAX_QUEUE_ITEMS - 1;
        }
        g_app_state.queue[g_app_state.queue_count] = *track;
        g_app_state.queue_index = g_app_state.queue_count;
        g_app_state.queue_count++;
    }

    g_app_state.current_track = *track;
    g_app_state.has_current_track = true;
    return true;
}

void app_state_queue_remove(uint32_t index)
{
    if (index >= g_app_state.queue_count) return;
    if (index + 1 < g_app_state.queue_count) {
        memmove(&g_app_state.queue[index], &g_app_state.queue[index + 1],
                (size_t)(g_app_state.queue_count - index - 1) * sizeof(AppTrack));
    }
    g_app_state.queue_count--;
    if (g_app_state.queue_count == 0) {
        g_app_state.queue_index = 0;
    } else if (g_app_state.queue_index >= g_app_state.queue_count) {
        g_app_state.queue_index = g_app_state.queue_count - 1;
    } else if (index < g_app_state.queue_index) {
        g_app_state.queue_index--;
    }
}

void app_state_queue_clear(void)
{
    g_app_state.queue_count = 0;
    g_app_state.queue_index = 0;
}

bool app_state_queue_next(AppTrack *out)
{
    if (!out || g_app_state.queue_count == 0) return false;

    if (g_app_state.repeat_mode != REPEAT_ONE) {
        g_app_state.queue_index++;
        if (g_app_state.queue_index >= g_app_state.queue_count) {
            if (g_app_state.repeat_mode == REPEAT_ALL) {
                g_app_state.queue_index = 0;
            } else {
                g_app_state.queue_index = g_app_state.queue_count - 1;
                return false;
            }
        }
    }

    if (g_app_state.queue_index >= g_app_state.queue_count) return false;

    *out = g_app_state.queue[g_app_state.queue_index];
    g_app_state.current_track = *out;
    g_app_state.has_current_track = true;
    return true;
}

bool app_state_queue_prev(AppTrack *out)
{
    if (!out || g_app_state.queue_count == 0) return false;

    if (g_app_state.queue_index == 0) {
        if (g_app_state.repeat_mode == REPEAT_ALL)
            g_app_state.queue_index = g_app_state.queue_count - 1;
        else
            return false;
    } else {
        g_app_state.queue_index--;
    }

    *out = g_app_state.queue[g_app_state.queue_index];
    g_app_state.current_track = *out;
    g_app_state.has_current_track = true;
    return true;
}

void app_state_set_section(MainSection section)
{
    if (section == SEC_LIBRARY && g_app_state.active_section != SEC_LIBRARY) {
        app_state_scan_offline_cache();
    }
    g_app_state.active_section = section;
}

void app_state_set_top_tab(TopFilterTab tab)
{
    g_app_state.active_top_tab = tab;
}

void app_state_set_focus_zone(FocusZone zone)
{
    g_app_state.focus_zone = zone;
}

const AppTrack *app_state_get_tab_items(TopFilterTab tab, int *out_count, const char **out_heading)
{
    /* Ensure featured catalog is captured as soon as first search completes */
    app_state_capture_featured_if_empty();

    bool use_featured = (g_app_state.active_section == SEC_HOME && g_app_state.featured_track_count > 0);
    const AppTrack *trk_src = use_featured ? g_app_state.featured_tracks    : g_app_state.tracks;
    int             trk_cnt = use_featured ? (int)g_app_state.featured_track_count : (int)g_app_state.track_count;
    const AppTrack *alb_src = (g_app_state.active_section == SEC_HOME && g_app_state.featured_album_count > 0)
                            ? g_app_state.featured_albums : g_app_state.albums;
    int             alb_cnt = (g_app_state.active_section == SEC_HOME && g_app_state.featured_album_count > 0)
                            ? (int)g_app_state.featured_album_count : (int)g_app_state.album_count;
    const AppTrack *art_src = (g_app_state.active_section == SEC_HOME && g_app_state.featured_artist_count > 0)
                            ? g_app_state.featured_artists : g_app_state.artists;
    int             art_cnt = (g_app_state.active_section == SEC_HOME && g_app_state.featured_artist_count > 0)
                            ? (int)g_app_state.featured_artist_count : (int)g_app_state.artist_count;
    const AppTrack *pl_src  = (g_app_state.active_section == SEC_HOME && g_app_state.featured_playlist_count > 0)
                            ? g_app_state.featured_playlists : g_app_state.playlists;
    int             pl_cnt  = (g_app_state.active_section == SEC_HOME && g_app_state.featured_playlist_count > 0)
                            ? (int)g_app_state.featured_playlist_count : (int)g_app_state.playlist_count;

    const AppTrack *items = trk_src;
    int count = trk_cnt;
    const char *heading = ui_tr(STR_HEADING_TRACKS);

    switch (tab) {
        case TAB_ALBUMS:
            items = alb_src;
            count = alb_cnt;
            heading = ui_tr(STR_HEADING_ALBUMS);
            break;
        case TAB_ARTISTS:
            items = art_src;
            count = art_cnt;
            heading = ui_tr(STR_HEADING_ARTISTS);
            break;
        case TAB_PLAYLISTS:
            items = pl_src;
            count = pl_cnt;
            heading = ui_tr(STR_HEADING_PLAYLISTS);
            break;
        case TAB_TRACKS:
            items = trk_src;
            count = trk_cnt;
            heading = ui_tr(STR_HEADING_TRACKS);
            break;
        case TAB_ALL:
        default:
            if (trk_cnt > 0) {
                items = trk_src;
                count = trk_cnt;
            } else if (g_app_state.offline_count > 0) {
                items = g_app_state.offline_tracks;
                count = (int)g_app_state.offline_count;
            } else {
                items = alb_src;
                count = alb_cnt;
            }
            heading = ui_tr(STR_HEADING_TRACKS);
            break;
    }

    if (out_count)   *out_count = count;
    if (out_heading) *out_heading = heading;
    return items;
}
