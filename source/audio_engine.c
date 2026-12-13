/*
 * Monochrome PS3 - Real-Time Lossless FLAC Streaming Audio Engine (Phase 3 Part 2)
 * - Instant in-memory ring-window seeking (<10 ms) within 24 MB XDR window
 * - Real HTTP Range seeking (>24 MB Hi-Res or forward unbuffered jumps in <1s)
 *   with FLAC frame sync-code + CRC-8 header verification
 * - 16-tap x 128-phase Lanczos-Sinc polyphase resampler (8..192 kHz -> 48 kHz)
 * - Full HTTP/1.1 + 301/302/303/307/308 redirect following & chunked transfer decoding
 */

#include <ppu-lv2.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <malloc.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <unistd.h>
#include <math.h>
#include <time.h>
#include <sys/time.h>
#include <sys/stat.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>

#include <audio/audio.h>
#include <sys/thread.h>
#include <sys/mutex.h>
#include <sys/cond.h>
#include <sys/event_queue.h>

#include <sysmodule/sysmodule.h>
#include <net/net.h>
#include <net/netdb.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>

#define DR_FLAC_IMPLEMENTATION
#include "dr_flac.h"
#include "ui_i18n.h"

#include "audio_engine.h"
#include "app_state.h"
#include "platform.h"
#include "http_client.h"
#include "monochrome.h"
#include "net_hal.h"

#define SAMPLE_RATE               48000
#define NUM_CHANNELS              2

#define STREAM_BUFFER_CAPACITY    (24 * 1024 * 1024) /* 24 MB XDR buffer */
#define STREAM_RING_WRITE_GUARD   (128 * 1024)       /* 128 KB safety margin */
#define PREBUFFER_THRESHOLD       (384 * 1024)       /* 384 KB initial prebuffer */
#define RANGE_SEEK_PREBUFFER      (128 * 1024)       /* 128 KB fast Range seek prebuffer */
#define STREAM_MAX_REDIRECTS      5
#define STREAM_HEADER_BUF_SZ      8192

#define CACHE_DIR_PATH            "/dev_hdd0/tmp/monochrome/cache"
#define CACHE_MAX_FILES           25
#define CACHE_MAX_BYTES           (512ULL * 1024ULL * 1024ULL)
#define MAX_STREAM_RESUME_RETRIES 5

#define RING_BUFFER_FRAMES        576000  /* 12.0s at 48 kHz stereo float = 4.5 MB */
#define RING_PREFILL_FRAMES       24000   /* 0.5s initial PCM priming */
#define RING_REBUFFER_FRAMES      48000   /* 1.0s rebuffer hysteresis after real underrun */
#define CHUNK_OUT_FRAMES          1280    /* 26.67 ms at 48 kHz */

/* 16-tap x 128-phase Lanczos-8 polyphase resampler */
#define RESAMP_TAPS               16
#define RESAMP_HALF               7
#define RESAMP_PHASES             128
#define RESAMP_IN_CAP             2048

typedef enum {
    STREAM_PHASE_IDLE = 0,
    STREAM_PHASE_CONNECTING,
    STREAM_PHASE_BUFFERING,
    STREAM_PHASE_STREAMING,
    STREAM_PHASE_COMPLETE,
    STREAM_PHASE_ERROR
} StreamPhase;

typedef enum {
    CK_SIZE = 0,
    CK_EXT,
    CK_DATA,
    CK_DATA_CR,
    CK_DATA_LF,
    CK_DONE,
    CK_ERROR
} ChunkState;

typedef struct {
    bool       active;
    ChunkState state;
    size_t     remaining;
    bool       has_hex;
} ChunkDecoder;

/* ── Context for Progressive FLAC Streaming & HTTP Range Seeking ── */
typedef struct {
    uint8_t *data;
    size_t   capacity;
    volatile uint64_t base_offset;
    volatile uint64_t received;
    volatile uint64_t cursor;
    volatile uint64_t content_length;
    volatile uint64_t last_rx_ms;
    volatile bool     download_complete;
    volatile bool     range_seek_req;
    volatile uint64_t range_seek_offset;
    volatile bool     abort;
    volatile uint32_t seq;
    volatile StreamPhase phase;
    char     track_id[64];
    char     title[128];
    char     cache_path[256];
    char     content_type[64];
    bool     has_resolved_url;
    char     resolved_host[256];
    uint16_t resolved_port;
    bool     resolved_tls;
    char     resolved_path[2048];
    bool     is_cached;
    int      sock;
} StreamContext;

static sys_mutex_t s_stream_mutex;
static bool        s_stream_mutex_inited = false;
static sys_cond_t  s_stream_cond;
static bool        s_stream_cond_inited = false;

static uint64_t get_time_usec(void)
{
    return platform_get_monotonic_usec();
}

/* ── Hardware Audio State ── */
static u32               s_port_num = 0;
static audioPortConfig   s_config;
static sys_event_queue_t s_snd_queue;
static sys_ipc_key_t     s_snd_key = 0;
static sys_ppu_thread_t  s_hw_thread_id;
static sys_ppu_thread_t  s_stream_thread_id;
static sys_ppu_thread_t  s_download_thread_id;
static bool              s_hw_thread_created = false;
static bool              s_stream_thread_created = false;
static bool              s_download_thread_created = false;
static volatile uint32_t s_track_sequence = 0;

static bool s_audio_inited = false;
static bool s_audio_port_opened = false;
static bool s_audio_port_started = false;

static volatile bool     s_engine_running = false;
static volatile bool     s_dec_active = false;
static volatile bool     s_dec_opening = false;
static volatile uint64_t s_first_frame_pos = 0;
static volatile bool     s_track_finished = false;
static volatile bool     s_is_playing = false;
static volatile bool     s_ring_primed = false;
static volatile float    s_volume = 0.85f;
static volatile uint32_t s_hw_underruns = 0;
static volatile uint32_t s_ring_underruns = 0;
static u32               s_write_block = 0;
static uint32_t          s_played_rem_48k = 0;

static float        s_vis_bands[VIS_BANDS];
static float        s_vis_pcm[2][VIS_PCM_SAMPLES];
static volatile int s_vis_pcm_write_buf = 0;

static volatile bool     s_seek_pending = false;
static volatile float    s_seek_target_progress = 0.0f;
static volatile uint64_t s_seek_last_req_ms = 0;

static char          s_status_message[128] = "Listo";
static char          s_status_snapshot[128] = "Listo";
static volatile bool s_has_error = false;
static volatile int  s_last_error_code = 0;

static void set_status_message(const char *fmt, ...)
{
    char buf[128];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    buf[sizeof(buf) - 1] = '\0';

    if (s_stream_mutex_inited) sysMutexLock(s_stream_mutex, 0);
    memcpy(s_status_message, buf, sizeof(s_status_message));
    if (s_stream_mutex_inited) sysMutexUnlock(s_stream_mutex);
}

const char *audio_engine_get_status_message(void)
{
    if (s_stream_mutex_inited) sysMutexLock(s_stream_mutex, 0);
    memcpy(s_status_snapshot, s_status_message, sizeof(s_status_snapshot));
    s_status_snapshot[sizeof(s_status_snapshot) - 1] = '\0';
    if (s_stream_mutex_inited) sysMutexUnlock(s_stream_mutex);
    return s_status_snapshot;
}

bool audio_engine_has_error(void)      { return s_has_error; }
int  audio_engine_get_last_error(void) { return s_last_error_code; }

void audio_engine_clear_error(void)
{
    if (s_stream_mutex_inited) sysMutexLock(s_stream_mutex, 0);
    s_has_error = false;
    s_last_error_code = 0;
    if (s_stream_mutex_inited) sysMutexUnlock(s_stream_mutex);
}

/* ── Lock-Free SPSC PCM Ring Buffer ── */
static float           s_ring_buffer[RING_BUFFER_FRAMES * 2];
static volatile size_t s_ring_write_pos = 0;
static volatile size_t s_ring_read_pos = 0;
static volatile bool   s_ring_flush_req = false;

static inline size_t ring_frames_available(void)
{
    size_t w = s_ring_write_pos;
    __asm__ volatile("lwsync" ::: "memory");
    size_t r = s_ring_read_pos;
    if (w >= r) return w - r;
    return RING_BUFFER_FRAMES - (r - w);
}

static inline size_t ring_space_available(void)
{
    size_t w = s_ring_write_pos;
    size_t r = s_ring_read_pos;
    __asm__ volatile("lwsync" ::: "memory");
    size_t occupied = (w >= r) ? (w - r) : (RING_BUFFER_FRAMES - (r - w));
    if (occupied >= RING_BUFFER_FRAMES - 1) return 0;
    return (RING_BUFFER_FRAMES - 1) - occupied;
}

static void ring_write_frames(const float *src, size_t count)
{
    if (count == 0) return;
    size_t w = s_ring_write_pos;
    size_t first = RING_BUFFER_FRAMES - w;
    if (first > count) first = count;
    memcpy(&s_ring_buffer[w * 2], src, first * 2 * sizeof(float));
    if (count > first) {
        memcpy(&s_ring_buffer[0], src + first * 2, (count - first) * 2 * sizeof(float));
    }
    w = (w + count) % RING_BUFFER_FRAMES;
    __asm__ volatile("lwsync" ::: "memory");
    s_ring_write_pos = w;
}

static void ring_read_frames(float *dst, size_t count)
{
    if (count == 0) return;
    size_t r = s_ring_read_pos;
    __asm__ volatile("lwsync" ::: "memory");
    size_t first = RING_BUFFER_FRAMES - r;
    if (first > count) first = count;
    memcpy(dst, &s_ring_buffer[r * 2], first * 2 * sizeof(float));
    if (count > first) {
        memcpy(dst + first * 2, &s_ring_buffer[0], (count - first) * 2 * sizeof(float));
    }
    r = (r + count) % RING_BUFFER_FRAMES;
    __asm__ volatile("lwsync" ::: "memory");
    s_ring_read_pos = r;
}

static volatile bool s_dec_eof = false;
static uint8_t      *s_stream_media_buffer = NULL;
static StreamContext s_stream_ctx;

static char s_pending_track_id[64] = "";
static char s_pending_track_title[128] = "";

static volatile uint64_t s_total_pcm_frames = 0;
static volatile uint64_t s_current_pcm_frame = 0;
static volatile uint64_t s_played_pcm_frames = 0;
static volatile uint32_t s_stream_sample_rate = 0;
static volatile uint8_t  s_stream_bit_depth = 0;

/* ── 16-tap x 128-phase Lanczos-Sinc Resampler LUT ── */
static float    s_sinc_lut[RESAMP_PHASES][RESAMP_TAPS];
static uint32_t s_sinc_lut_srate = 0;

static double sinc_norm(double x)
{
    if (fabs(x) < 1e-9) return 1.0;
    double pix = 3.14159265358979323846 * x;
    return sin(pix) / pix;
}

static void build_resampler_lut(uint32_t srate)
{
    if (srate == 0 || srate == s_sinc_lut_srate) return;
    double cutoff = (srate > SAMPLE_RATE)
        ? ((double)SAMPLE_RATE / (double)srate) * 0.94
        : 0.96;

    for (int p = 0; p < RESAMP_PHASES; p++) {
        double frac = (double)p / (double)RESAMP_PHASES;
        double sum = 0.0;
        double w[RESAMP_TAPS];
        for (int k = 0; k < RESAMP_TAPS; k++) {
            double x = (double)(k - RESAMP_HALF) - frac;
            if (fabs(x) >= 8.0) w[k] = 0.0;
            else w[k] = sinc_norm(x * cutoff) * sinc_norm(x / 8.0);
            sum += w[k];
        }
        double inv = (fabs(sum) > 1e-9) ? (1.0 / sum) : 1.0;
        for (int k = 0; k < RESAMP_TAPS; k++) {
            s_sinc_lut[p][k] = (float)(w[k] * inv);
        }
    }
    s_sinc_lut_srate = srate;
}

static void close_stream_sock_net_only(int sock)
{
    if (sock < 0) return;
    if (s_stream_mutex_inited) sysMutexLock(s_stream_mutex, 0);
    if (s_stream_ctx.sock == sock) {
        s_stream_ctx.sock = -1;
    }
    if (s_stream_mutex_inited) sysMutexUnlock(s_stream_mutex);
    net_hal_close(sock);
}

static inline uint64_t stream_window_min_valid(const StreamContext *ctx)
{
    uint64_t safe_win = (ctx->capacity > STREAM_RING_WRITE_GUARD)
                      ? (uint64_t)(ctx->capacity - STREAM_RING_WRITE_GUARD)
                      : 0ULL;
    uint64_t min_v = ctx->base_offset;
    if (ctx->received > ctx->base_offset + safe_win) {
        min_v = ctx->received - safe_win;
    }
    return min_v;
}

static bool wait_ring_space_for_net(uint32_t seq, size_t needed)
{
    while (s_engine_running && seq == s_track_sequence && !s_stream_ctx.abort && !s_stream_ctx.range_seek_req) {
        uint64_t cur = s_stream_ctx.cursor;
        __asm__ volatile("lwsync" ::: "memory");
        uint64_t rec = s_stream_ctx.received;
        uint64_t ahead = (rec >= cur) ? (rec - cur) : 0;
        if (ahead + needed <= (uint64_t)(s_stream_ctx.capacity - STREAM_RING_WRITE_GUARD)) {
            return true;
        }
        usleep(10000);
    }
    return false;
}

static void stream_ring_write(const uint8_t *src, size_t len)
{
    if (!src || len == 0 || !s_stream_ctx.data || s_stream_ctx.capacity == 0) return;
    size_t cap = s_stream_ctx.capacity;
    size_t off = (size_t)(s_stream_ctx.received % cap);
    size_t contig = cap - off;
    if (len <= contig) {
        memcpy(s_stream_ctx.data + off, src, len);
    } else {
        memcpy(s_stream_ctx.data + off, src, contig);
        memcpy(s_stream_ctx.data, src + contig, len - contig);
    }
    __asm__ volatile("lwsync" ::: "memory");
    s_stream_ctx.received += len;
    s_stream_ctx.last_rx_ms = net_hal_time_ms();
    if (s_stream_ctx.phase == STREAM_PHASE_BUFFERING &&
        (s_stream_ctx.received - s_stream_ctx.base_offset) >= RANGE_SEEK_PREBUFFER) {
        s_stream_ctx.phase = STREAM_PHASE_STREAMING;
    }
    if (s_stream_mutex_inited && s_stream_cond_inited) {
        sysMutexLock(s_stream_mutex, 0);
        sysCondBroadcast(s_stream_cond);
        sysMutexUnlock(s_stream_mutex);
    }
}

static bool stream_feed_body_bytes(ChunkDecoder *ck, uint32_t seq, const uint8_t *src, size_t len)
{
    if (!ck || !ck->active) {
        size_t pos = 0;
        while (pos < len) {
            if (s_stream_ctx.range_seek_req) return false;
            size_t chunk = len - pos;
            if (chunk > 65536u) chunk = 65536u;
            if (!wait_ring_space_for_net(seq, chunk)) return false;
            stream_ring_write(src + pos, chunk);
            pos += chunk;
        }
        return true;
    }

    size_t i = 0;
    while (i < len && ck->state != CK_DONE && ck->state != CK_ERROR) {
        if (s_stream_ctx.range_seek_req) return false;
        if (ck->state == CK_DATA) {
            size_t avail = len - i;
            size_t take = (avail < ck->remaining) ? avail : ck->remaining;
            if (take > 65536u) take = 65536u;
            if (!wait_ring_space_for_net(seq, take)) return false;
            stream_ring_write(src + i, take);
            i += take;
            ck->remaining -= take;
            if (ck->remaining == 0) ck->state = CK_DATA_CR;
            continue;
        }

        uint8_t c = src[i++];
        switch (ck->state) {
            case CK_SIZE:
                if (isxdigit(c)) {
                    size_t d = (c >= '0' && c <= '9') ? (size_t)(c - '0')
                             : (c >= 'a' && c <= 'f') ? (size_t)(c - 'a' + 10)
                             : (size_t)(c - 'A' + 10);
                    ck->remaining = (ck->remaining << 4) | d;
                    ck->has_hex = true;
                } else if (c == ';') {
                    ck->state = CK_EXT;
                } else if (c == '\r') {
                } else if (c == '\n') {
                    if (!ck->has_hex) ck->state = CK_ERROR;
                    else if (ck->remaining == 0) ck->state = CK_DONE;
                    else ck->state = CK_DATA;
                } else if (c != ' ' && c != '\t') {
                    ck->state = CK_ERROR;
                }
                break;
            case CK_EXT:
                if (c == '\n') {
                    if (!ck->has_hex) ck->state = CK_ERROR;
                    else if (ck->remaining == 0) ck->state = CK_DONE;
                    else ck->state = CK_DATA;
                }
                break;
            case CK_DATA_CR:
                if (c == '\r') ck->state = CK_DATA_LF;
                else if (c == '\n') { ck->state = CK_SIZE; ck->remaining = 0; ck->has_hex = false; }
                else ck->state = CK_ERROR;
                break;
            case CK_DATA_LF:
                if (c == '\n') { ck->state = CK_SIZE; ck->remaining = 0; ck->has_hex = false; }
                else ck->state = CK_ERROR;
                break;
            default:
                break;
        }
    }
    return (ck->state != CK_ERROR);
}

/* ── dr_flac Progressive In-Memory Ring Stream Callbacks ── */
static size_t flac_stream_read(void *pUserData, void *pBufferOut, size_t bytesToRead)
{
    StreamContext *ctx = (StreamContext *)pUserData;
    uint64_t wait_start = net_hal_time_ms();

    if (s_stream_mutex_inited) sysMutexLock(s_stream_mutex, 0);
    while (ctx->cursor >= ctx->received) {
        if (ctx->download_complete || ctx->abort || ctx->range_seek_req || s_has_error ||
            ctx->phase == STREAM_PHASE_ERROR || !s_engine_running ||
            ctx->seq != s_track_sequence) {
            if (s_stream_mutex_inited) sysMutexUnlock(s_stream_mutex);
            return 0;
        }
        uint64_t ref_ms = (ctx->last_rx_ms > wait_start) ? ctx->last_rx_ms : wait_start;
        if (ctx->phase != STREAM_PHASE_CONNECTING && (net_hal_time_ms() - ref_ms) > 20000ULL) {
            if (s_stream_mutex_inited) sysMutexUnlock(s_stream_mutex);
            net_hal_log("AUDIO", "[STREAM TIMEOUT] 20s sin nuevos datos en flac_stream_read");
            return 0;
        }
        if (s_stream_cond_inited) {
            sysCondWait(s_stream_cond, 20000);
        } else {
            sysMutexUnlock(s_stream_mutex);
            usleep(10000);
            sysMutexLock(s_stream_mutex, 0);
        }
    }

    uint64_t min_valid = stream_window_min_valid(ctx);
    if (ctx->cursor < min_valid) {
        if (s_stream_mutex_inited) sysMutexUnlock(s_stream_mutex);
        return 0;
    }
    if (s_stream_mutex_inited) sysMutexUnlock(s_stream_mutex);

    uint64_t rec = ctx->received;
    __asm__ volatile("lwsync" ::: "memory");
    if (ctx->cursor >= rec) return 0;

    uint64_t avail = rec - ctx->cursor;
    size_t to_copy = (avail < (uint64_t)bytesToRead) ? (size_t)avail : bytesToRead;
    size_t cap = ctx->capacity;
    size_t off = (size_t)(ctx->cursor % cap);
    size_t contig = cap - off;

    if (to_copy <= contig) {
        memcpy(pBufferOut, ctx->data + off, to_copy);
    } else {
        memcpy(pBufferOut, ctx->data + off, contig);
        memcpy((uint8_t *)pBufferOut + contig, ctx->data, to_copy - contig);
    }

    __asm__ volatile("lwsync" ::: "memory");
    ctx->cursor += to_copy;
    return to_copy;
}

static drflac_bool32 flac_stream_seek(void *pUserData, int offset, drflac_seek_origin origin)
{
    StreamContext *ctx = (StreamContext *)pUserData;
    uint64_t new_pos = 0;
    if (origin == DRFLAC_SEEK_SET) {
        if (offset < 0) return DRFLAC_FALSE;
        new_pos = (uint64_t)offset;
    } else if (origin == DRFLAC_SEEK_CUR) {
        if (offset < 0 && (uint64_t)(-offset) > ctx->cursor) return DRFLAC_FALSE;
        new_pos = (offset < 0) ? (ctx->cursor - (uint64_t)(-offset)) : (ctx->cursor + (uint64_t)offset);
    } else {
        return DRFLAC_FALSE;
    }

    if (s_stream_mutex_inited) sysMutexLock(s_stream_mutex, 0);

    /* Allow intermediate step 1 of drflac__seek_to_byte(SEEK_SET to firstFLACFramePosInBytes) */
    uint64_t min_valid = stream_window_min_valid(ctx);
    bool is_intermediate_base = (!s_dec_opening && s_first_frame_pos > 0 && new_pos == s_first_frame_pos);
    if (!is_intermediate_base && new_pos < min_valid) {
        if (s_stream_mutex_inited) sysMutexUnlock(s_stream_mutex);
        return DRFLAC_FALSE;
    }

    if (new_pos > ctx->received) {
        if (!s_dec_opening || (new_pos - ctx->cursor) > (512ULL * 1024ULL)) {
            if (s_stream_mutex_inited) sysMutexUnlock(s_stream_mutex);
            return DRFLAC_FALSE;
        }
        uint64_t wait_start = net_hal_time_ms();
        while (new_pos > ctx->received) {
            if (ctx->download_complete || ctx->abort || ctx->range_seek_req || s_has_error ||
                ctx->phase == STREAM_PHASE_ERROR || !s_engine_running ||
                ctx->seq != s_track_sequence) {
                if (s_stream_mutex_inited) sysMutexUnlock(s_stream_mutex);
                return DRFLAC_FALSE;
            }
            if ((net_hal_time_ms() - wait_start) > 15000ULL) {
                if (s_stream_mutex_inited) sysMutexUnlock(s_stream_mutex);
                return DRFLAC_FALSE;
            }
            if (s_stream_cond_inited) {
                sysCondWait(s_stream_cond, 20000);
            } else {
                sysMutexUnlock(s_stream_mutex);
                usleep(10000);
                sysMutexLock(s_stream_mutex, 0);
            }
        }
    }

    min_valid = stream_window_min_valid(ctx);
    if (!is_intermediate_base && new_pos < min_valid) {
        if (s_stream_mutex_inited) sysMutexUnlock(s_stream_mutex);
        return DRFLAC_FALSE;
    }

    __asm__ volatile("lwsync" ::: "memory");
    ctx->cursor = new_pos;
    if (s_stream_mutex_inited) sysMutexUnlock(s_stream_mutex);
    return DRFLAC_TRUE;
}

static drflac_bool32 flac_stream_tell(void *pUserData, drflac_int64 *pCursor)
{
    StreamContext *ctx = (StreamContext *)pUserData;
    if (!ctx || !pCursor) return DRFLAC_FALSE;
    *pCursor = (drflac_int64)ctx->cursor;
    return DRFLAC_TRUE;
}

/* ── FLAC Frame Sync-Code & CRC-8 Header Scanner for Range Seeks ── */
static uint8_t flac_crc8(const uint8_t *data, size_t len)
{
    uint8_t crc = 0;
    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (int b = 0; b < 8; b++) {
            crc = (crc & 0x80u) ? (uint8_t)((crc << 1) ^ 0x07u) : (uint8_t)(crc << 1);
        }
    }
    return crc;
}

static inline uint8_t ring_byte_at(const StreamContext *ctx, uint64_t pos)
{
    return ctx->data[(size_t)(pos % ctx->capacity)];
}

/* Scans buffered ring data from start_byte to find a valid CRC-8 verified FLAC frame header */
static bool flac_find_valid_frame_offset(const StreamContext *ctx, uint64_t start_byte,
                                         uint64_t max_scan, uint64_t *out_sync_byte)
{
    uint64_t rec = ctx->received;
    if (start_byte + 16ULL >= rec) return false;
    uint64_t limit = rec - 16ULL;
    if (limit - start_byte > max_scan) limit = start_byte + max_scan;

    for (uint64_t p = start_byte; p < limit; p++) {
        if (ring_byte_at(ctx, p) != 0xFFu) continue;
        uint8_t b1 = ring_byte_at(ctx, p + 1);
        if ((b1 & 0xFEu) != 0xF8u) continue;

        uint8_t b2 = ring_byte_at(ctx, p + 2);
        uint8_t bs_code = b2 >> 4;
        uint8_t sr_code = b2 & 0x0Fu;
        if (bs_code == 0u || sr_code == 0x0Fu) continue;

        uint8_t b3 = ring_byte_at(ctx, p + 3);
        if ((b3 >> 4) >= 11u || ((b3 >> 1) & 0x07u) == 3u || (b3 & 0x01u) != 0u) continue;

        /* Copy 16 candidate header bytes to verify UTF-8 frame/sample number & CRC-8 */
        uint8_t hdr[16];
        for (int k = 0; k < 16; k++) hdr[k] = ring_byte_at(ctx, p + (uint64_t)k);

        size_t idx = 4;
        uint8_t u0 = hdr[idx++];
        int utf8_extra = 0;
        if ((u0 & 0x80u) == 0u)         utf8_extra = 0;
        else if ((u0 & 0xE0u) == 0xC0u) utf8_extra = 1;
        else if ((u0 & 0xF0u) == 0xE0u) utf8_extra = 2;
        else if ((u0 & 0xF8u) == 0xF0u) utf8_extra = 3;
        else if ((u0 & 0xFCu) == 0xF8u) utf8_extra = 4;
        else if ((u0 & 0xFEu) == 0xFCu) utf8_extra = 5;
        else if (u0 == 0xFEu)           utf8_extra = 6;
        else continue;

        bool utf8_ok = true;
        for (int u = 0; u < utf8_extra; u++) {
            if ((hdr[idx++] & 0xC0u) != 0x80u) { utf8_ok = false; break; }
        }
        if (!utf8_ok) continue;

        if (bs_code == 6u) idx += 1;
        else if (bs_code == 7u) idx += 2;

        if (sr_code == 12u) idx += 1;
        else if (sr_code == 13u || sr_code == 14u) idx += 2;

        if (idx >= 16u) continue;
        if (flac_crc8(hdr, idx) == hdr[idx]) {
            *out_sync_byte = p;
            return true;
        }
    }
    return false;
}

/* Repositions dr_flac directly to a validated FLAC frame offset without synthetic binary search */
static bool flac_seek_to_synced_byte(drflac *pFlac, uint64_t sync_byte, uint64_t target_frame,
                                     uint64_t *out_resolved_frame)
{
    if (!pFlac) return false;
    uint64_t first_pos = (uint64_t)pFlac->firstFLACFramePosInBytes;
    if (first_pos == 0) first_pos = 4;
    if (sync_byte < first_pos) sync_byte = first_pos;

    if (!drflac__seek_to_byte(&pFlac->bs, (drflac_uint64)sync_byte)) {
        return false;
    }

    DRFLAC_ZERO_MEMORY(&pFlac->currentFLACFrame, sizeof(pFlac->currentFLACFrame));
    if (!drflac__read_and_decode_next_flac_frame(pFlac)) {
        return false;
    }

    drflac_uint64 first_pcm = 0;
    drflac__get_pcm_frame_range_of_current_flac_frame(pFlac, &first_pcm, NULL);
    pFlac->currentPCMFrame = first_pcm;

    if (target_frame > (uint64_t)first_pcm) {
        drflac_uint64 delta = (drflac_uint64)target_frame - first_pcm;
        if (delta < (drflac_uint64)pFlac->currentFLACFrame.pcmFramesRemaining) {
            drflac__seek_forward_by_pcm_frames(pFlac, delta);
        }
    }

    if (out_resolved_frame) {
        *out_resolved_frame = (uint64_t)pFlac->currentPCMFrame;
    }
    return true;
}

static bool flac_seek_near_byte(drflac *pFlac, const StreamContext *ctx, uint64_t start_byte,
                                uint64_t max_scan, uint64_t target_frame,
                                uint64_t *out_sync_byte, uint64_t *out_resolved_frame)
{
    uint64_t scan_pos = start_byte;
    uint64_t scan_end = start_byte + max_scan;
    for (int attempt = 0; attempt < 4 && scan_pos < scan_end; attempt++) {
        uint64_t sync_byte = scan_pos;
        if (!flac_find_valid_frame_offset(ctx, scan_pos, scan_end - scan_pos, &sync_byte)) {
            break;
        }
        if (flac_seek_to_synced_byte(pFlac, sync_byte, target_frame, out_resolved_frame)) {
            if (out_sync_byte) *out_sync_byte = sync_byte;
            return true;
        }
        scan_pos = sync_byte + 1ULL;
    }
    return false;
}

/* ── Hardware Audio Consumer Thread (Priority 100, STRICTLY LOCK-FREE!) ── */
static void audio_hw_thread_func(void *arg)
{
    (void)arg;
    float temp_block[AUDIO_BLOCK_SAMPLES * 2];

    while (s_engine_running) {
        sys_event_t event;
        int ret = sysEventQueueReceive(s_snd_queue, &event, 25 * 1000);
        if (ret != 0) {
            s_hw_underruns++;
            usleep(1000);
            continue;
        }

        u32 nblocks = (u32)s_config.numBlocks;
        if (nblocks == 0 || nblocks > 32) nblocks = 8;
        if (s_config.readIndex != 0 && (s_config.readIndex & 7u) == 0) {
            u64 dma_read = *(volatile u64 *)(uintptr_t)s_config.readIndex;
            s_write_block = (u32)((dma_read + 2ULL) % (u64)nblocks);
        } else {
            s_write_block = (s_write_block + 1) % nblocks;
        }
        u32 write_block = s_write_block;
        float *dest = (float *)((u64)s_config.audioDataStart) + (NUM_CHANNELS * AUDIO_BLOCK_SAMPLES * write_block);

        if (s_ring_flush_req) {
            s_ring_read_pos = s_ring_write_pos;
            s_ring_flush_req = false;
            __asm__ volatile("lwsync" ::: "memory");
        }

        if (!s_is_playing || !s_ring_primed) {
            memset(dest, 0, AUDIO_BLOCK_SAMPLES * NUM_CHANNELS * sizeof(float));
            continue;
        }

        size_t avail = ring_frames_available();
        if (avail < AUDIO_BLOCK_SAMPLES) {
            if (s_dec_eof && avail > 0) {
                memset(temp_block, 0, sizeof(temp_block));
                ring_read_frames(temp_block, avail);
                for (size_t i = 0; i < avail; i++) {
                    dest[i * 2 + 0] = temp_block[i * 2 + 0] * s_volume;
                    dest[i * 2 + 1] = temp_block[i * 2 + 1] * s_volume;
                }
                memset(dest + avail * 2, 0, (AUDIO_BLOCK_SAMPLES - avail) * NUM_CHANNELS * sizeof(float));
                s_ring_primed = false;
                continue;
            }
            s_ring_primed = false;
            s_ring_underruns++;
            memset(dest, 0, AUDIO_BLOCK_SAMPLES * NUM_CHANNELS * sizeof(float));
            continue;
        }

        ring_read_frames(temp_block, AUDIO_BLOCK_SAMPLES);

        uint32_t sr = s_stream_sample_rate;
        if (sr == 0) sr = 44100;
        uint64_t num = (uint64_t)AUDIO_BLOCK_SAMPLES * (uint64_t)sr + (uint64_t)s_played_rem_48k;
        s_played_pcm_frames += num / 48000ULL;
        s_played_rem_48k = (uint32_t)(num % 48000ULL);

        for (int i = 0; i < AUDIO_BLOCK_SAMPLES; i++) {
            float l = temp_block[i * 2 + 0] * s_volume;
            float r = temp_block[i * 2 + 1] * s_volume;
            if (l > 1.0f)  l = 1.0f;
            if (l < -1.0f) l = -1.0f;
            if (r > 1.0f)  r = 1.0f;
            if (r < -1.0f) r = -1.0f;
            dest[i * 2 + 0] = l;
            dest[i * 2 + 1] = r;
        }

        int wb = s_vis_pcm_write_buf ^ 1;
        for (int s = 0; s < VIS_PCM_SAMPLES; s++) {
            int i0 = (s * 2) % AUDIO_BLOCK_SAMPLES;
            int i1 = (s * 2 + 1) % AUDIO_BLOCK_SAMPLES;
            float m0 = 0.5f * (dest[i0 * 2 + 0] + dest[i0 * 2 + 1]);
            float m1 = 0.5f * (dest[i1 * 2 + 0] + dest[i1 * 2 + 1]);
            s_vis_pcm[wb][s] = 0.5f * (m0 + m1);
        }
        __asm__ volatile("lwsync" ::: "memory");
        s_vis_pcm_write_buf = wb;
    }

    sysThreadExit(0);
}

/* ── Disk Cache Quota Eviction ── */
static void enforce_cache_quota(uint64_t incoming_bytes)
{
    for (int pass = 0; pass < 64; pass++) {
        DIR *dir = opendir(CACHE_DIR_PATH);
        if (!dir) return;

        int file_count = 0;
        uint64_t total_bytes = 0;
        time_t oldest_mtime = 0;
        char oldest_path[1088] = "";

        struct dirent *ent;
        while ((ent = readdir(dir)) != NULL) {
            if (ent->d_name[0] == '.') continue;
            char fpath[1088];
            snprintf(fpath, sizeof(fpath), "%s/%s", CACHE_DIR_PATH, ent->d_name);
            struct stat st;
            if (stat(fpath, &st) == 0 && S_ISREG(st.st_mode)) {
                file_count++;
                total_bytes += (uint64_t)st.st_size;
                if (oldest_path[0] == '\0' || st.st_mtime < oldest_mtime) {
                    oldest_mtime = st.st_mtime;
                    strncpy(oldest_path, fpath, sizeof(oldest_path) - 1);
                    oldest_path[sizeof(oldest_path) - 1] = '\0';
                }
            }
        }
        closedir(dir);

        if ((file_count < CACHE_MAX_FILES && (total_bytes + incoming_bytes) <= CACHE_MAX_BYTES) ||
            oldest_path[0] == '\0') {
            break;
        }
        if (unlink(oldest_path) != 0) break;
    }
}

/* ── HTTP/1.1 Connection Helper (Redirects, Range & Chunked) ── */
static bool is_monochrome_protected_host(const char *host)
{
    if (!host || !host[0]) return false;
    const char *suffix = "monochrome.st";
    size_t hlen = strlen(host);
    size_t slen = strlen(suffix);
    if (hlen < slen) return false;
    if (strcasecmp(host + (hlen - slen), suffix) != 0) return false;
    return (hlen == slen || host[hlen - slen - 1] == '.');
}

static void append_session_query_if_needed(const char *host, char *path, size_t path_sz)
{
    if (!host || !path || path_sz == 0 || g_app_state.session_token[0] == '\0') return;
    if (!is_monochrome_protected_host(host)) return;
    if (strstr(path, "?s=") != NULL || strstr(path, "&s=") != NULL) return;

    char enc[768];
    if (net_hal_url_encode(g_app_state.session_token, enc, sizeof(enc)) == 0) return;

    size_t plen = strlen(path);
    const char *sep = (strchr(path, '?') != NULL) ? "&s=" : "?s=";
    size_t needed = strlen(sep) + strlen(enc);
    if (plen + needed < path_sz) {
        snprintf(path + plen, path_sz - plen, "%s%s", sep, enc);
    }
}

static int stream_connect_http(const char *track_id, uint32_t seq, uint64_t offset,
                               uint64_t *out_content_length, char *out_content_type, size_t ct_size,
                               ChunkDecoder *out_chunked)
{
    if (out_content_length) *out_content_length = 0;
    if (out_content_type && ct_size > 0) out_content_type[0] = '\0';
    if (out_chunked) memset(out_chunked, 0, sizeof(*out_chunked));

    if (!net_hal_validate_id(track_id)) return -400;

    int max_retries = http_get_max_retries();
    if (max_retries < 1) max_retries = 3;
    if (max_retries > 5) max_retries = 5;

    int timeout_ms = http_get_timeout_ms();
    if (timeout_ms < 4000) timeout_ms = 10000;

    static char req[3072];
    static char head_buf[STREAM_HEADER_BUF_SZ];

    const char *api_host = g_app_state.active_api_host[0] ? g_app_state.active_api_host : MONO_API_HOST;
    const char *api_base = g_app_state.active_api_host[0] ? g_app_state.active_api_base_path : MONO_API_BASE_PATH;

    for (int attempt = 0; attempt < max_retries && s_engine_running && seq == s_track_sequence && !s_stream_ctx.abort; attempt++) {
        if (!net_hal_is_connected()) return -1;

        if (attempt > 0) {
            int delay_ms = 500 * (1 << (attempt - 1));
            if (delay_ms > 4000) delay_ms = 4000;
            uint64_t w_start = net_hal_time_ms();
            while (s_engine_running && seq == s_track_sequence && !s_stream_ctx.abort &&
                   (net_hal_time_ms() - w_start) < (uint64_t)delay_ms) {
                if (!net_hal_is_connected()) return -1;
                usleep(20000);
            }
            if (seq != s_track_sequence || !s_engine_running || s_stream_ctx.abort) return -1;
        }

        char cur_host[256];
        uint16_t cur_port = MONO_API_PORT;
        bool cur_tls = MONO_API_USE_TLS;
        char cur_path[2048];

        if (offset > 0 && s_stream_ctx.has_resolved_url) {
            strncpy(cur_host, s_stream_ctx.resolved_host, sizeof(cur_host) - 1);
            cur_host[sizeof(cur_host) - 1] = '\0';
            cur_port = s_stream_ctx.resolved_port;
            cur_tls = s_stream_ctx.resolved_tls;
            strncpy(cur_path, s_stream_ctx.resolved_path, sizeof(cur_path) - 1);
            cur_path[sizeof(cur_path) - 1] = '\0';
        } else {
            strncpy(cur_host, api_host, sizeof(cur_host) - 1);
            cur_host[sizeof(cur_host) - 1] = '\0';
            snprintf(cur_path, sizeof(cur_path), "%s/track/%s", api_base, track_id);
            append_session_query_if_needed(cur_host, cur_path, sizeof(cur_path));
        }

        bool retry_attempt = false;

        for (int hop = 0; hop <= STREAM_MAX_REDIRECTS && s_engine_running && seq == s_track_sequence && !s_stream_ctx.abort; hop++) {
            int sock = -1;
            int net_err = 0;
            int conn_rc = cur_tls
                ? net_hal_connect_tls(cur_host, cur_port, timeout_ms, &s_stream_ctx.abort, &sock, &net_err)
                : net_hal_connect(cur_host, cur_port, timeout_ms, &s_stream_ctx.abort, &sock, &net_err);
            if (conn_rc != 0 || sock < 0) {
                net_hal_log("AUDIO", "[ERROR] net_hal_connect a %s:%u (tls=%d) fallo (errno: %d)",
                            cur_host, (unsigned)cur_port, cur_tls ? 1 : 0, net_err);
                retry_attempt = true;
                break;
            }

            int rcvbuf = 64 * 1024;
            setsockopt(sock, SOL_SOCKET, SO_RCVBUF, &rcvbuf, sizeof(rcvbuf));

            if (s_stream_mutex_inited) sysMutexLock(s_stream_mutex, 0);
            if (!s_engine_running || seq != s_track_sequence || s_stream_ctx.abort) {
                if (s_stream_mutex_inited) sysMutexUnlock(s_stream_mutex);
                net_hal_close(sock);
                return -1;
            }
            s_stream_ctx.sock = sock;
            if (s_stream_mutex_inited) sysMutexUnlock(s_stream_mutex);

            int req_len;
            if (offset > 0) {
                req_len = snprintf(req, sizeof(req),
                                   "GET %s HTTP/1.1\r\n"
                                   "Host: %s\r\n"
                                   "Range: bytes=%llu-\r\n"
                                   "User-Agent: %s\r\n"
                                   "Accept: audio/flac, application/octet-stream, */*\r\n"
                                   "Accept-Encoding: identity\r\n"
                                   "Connection: close\r\n\r\n",
                                   cur_path, cur_host, (unsigned long long)offset, APP_USER_AGENT);
            } else {
                req_len = snprintf(req, sizeof(req),
                                   "GET %s HTTP/1.1\r\n"
                                   "Host: %s\r\n"
                                   "User-Agent: %s\r\n"
                                   "Accept: audio/flac, application/octet-stream, */*\r\n"
                                   "Accept-Encoding: identity\r\n"
                                   "Connection: close\r\n\r\n",
                                   cur_path, cur_host, APP_USER_AGENT);
            }
            if (req_len <= 0 || (size_t)req_len >= sizeof(req)) {
                close_stream_sock_net_only(sock);
                return -1;
            }

            if (net_hal_send_all(sock, req, (size_t)req_len, timeout_ms, &s_stream_ctx.abort, &net_err) != 0) {
                close_stream_sock_net_only(sock);
                retry_attempt = true;
                break;
            }

            size_t head_len = 0;
            char *hdr_end = NULL;
            size_t sep_len = 0;

            while (s_engine_running && seq == s_track_sequence && !s_stream_ctx.abort &&
                   head_len < sizeof(head_buf) - 1) {
                int n = net_hal_recv_some(sock, head_buf + head_len, sizeof(head_buf) - head_len - 1,
                                          timeout_ms, &s_stream_ctx.abort, &net_err);
                if (n <= 0) break;
                head_len += (size_t)n;
                head_buf[head_len] = '\0';
                char *sep = strstr(head_buf, "\r\n\r\n");
                if (sep) { hdr_end = sep; sep_len = 4; break; }
                sep = strstr(head_buf, "\n\n");
                if (sep) { hdr_end = sep; sep_len = 2; break; }
            }

            if (!hdr_end) {
                net_hal_log("AUDIO", "[ERROR] Cabecera HTTP incompleta o timeout (errno: %d)", net_err);
                close_stream_sock_net_only(sock);
                retry_attempt = true;
                break;
            }

            net_hal_sync_clock_from_headers(head_buf, hdr_end);

            int http_code = 0;
            sscanf(head_buf, "HTTP/%*s %d", &http_code);

            if (http_code == 301 || http_code == 302 || http_code == 303 ||
                http_code == 307 || http_code == 308) {
                char next_host[256];
                uint16_t next_port = cur_port;
                bool next_tls = cur_tls;
                char next_path[2048];
                bool ok_loc = net_hal_parse_redirect_location(head_buf, hdr_end,
                                                              cur_host, cur_port, cur_tls,
                                                              next_host, sizeof(next_host),
                                                              &next_port, &next_tls,
                                                              next_path, sizeof(next_path));
                close_stream_sock_net_only(sock);
                if (!ok_loc || hop == STREAM_MAX_REDIRECTS) return -1;
                strncpy(cur_host, next_host, sizeof(cur_host) - 1);
                cur_host[sizeof(cur_host) - 1] = '\0';
                cur_port = next_port;
                cur_tls = next_tls;
                strncpy(cur_path, next_path, sizeof(cur_path) - 1);
                cur_path[sizeof(cur_path) - 1] = '\0';
                append_session_query_if_needed(cur_host, cur_path, sizeof(cur_path));
                net_hal_log("AUDIO", "[STREAM REDIRECT] HTTP %d -> %s://%s:%u (hop %d)",
                            http_code, cur_tls ? "https" : "http", cur_host, (unsigned)cur_port, hop + 1);
                continue;
            }

            if (http_code == 429 || (http_code >= 500 && http_code <= 599)) {
                close_stream_sock_net_only(sock);
                retry_attempt = true;
                break;
            }

            if (offset > 0 && s_stream_ctx.has_resolved_url &&
                (http_code == 401 || http_code == 403 || http_code == 410)) {
                s_stream_ctx.has_resolved_url = false;
                close_stream_sock_net_only(sock);
                retry_attempt = true;
                break;
            }

            if (http_code == 401) {
                net_hal_log("AUDIO", "[STREAM HTTP] 401 SESSION_REQUIRED para pista %s", track_id);
                s_last_error_code = 401;
                close_stream_sock_net_only(sock);
                return -401;
            }

            if (http_code == 404 || http_code == 403 || http_code == 410) {
                net_hal_log("AUDIO", "[STREAM HTTP] Error permanente HTTP %d para pista %s", http_code, track_id);
                s_last_error_code = http_code;
                close_stream_sock_net_only(sock);
                return -http_code;
            }

            if (http_code != 200 && http_code != 206) {
                close_stream_sock_net_only(sock);
                retry_attempt = true;
                break;
            }

            if (offset > 0 && http_code == 200) {
                close_stream_sock_net_only(sock);
                return -200;
            }

            strncpy(s_stream_ctx.resolved_host, cur_host, sizeof(s_stream_ctx.resolved_host) - 1);
            s_stream_ctx.resolved_host[sizeof(s_stream_ctx.resolved_host) - 1] = '\0';
            s_stream_ctx.resolved_port = cur_port;
            s_stream_ctx.resolved_tls = cur_tls;
            strncpy(s_stream_ctx.resolved_path, cur_path, sizeof(s_stream_ctx.resolved_path) - 1);
            s_stream_ctx.resolved_path[sizeof(s_stream_ctx.resolved_path) - 1] = '\0';
            s_stream_ctx.has_resolved_url = true;

            uint64_t clen = 0;
            const char *cl_val = net_hal_find_header_ci(head_buf, hdr_end, "Content-Length");
            if (cl_val) {
                unsigned long long cl_tmp = 0;
                if (sscanf(cl_val, "%llu", &cl_tmp) == 1) clen = (uint64_t)cl_tmp;
            }
            if (http_code == 206) {
                const char *cr_val = net_hal_find_header_ci(head_buf, hdr_end, "Content-Range");
                if (cr_val) {
                    const char *slash = strchr(cr_val, '/');
                    if (slash && slash < hdr_end) {
                        unsigned long long total_tmp = 0;
                        if (sscanf(slash + 1, "%llu", &total_tmp) == 1 && total_tmp > 0) {
                            clen = (uint64_t)total_tmp;
                        }
                    }
                }
            }
            if (out_content_length) *out_content_length = clen;

            if (out_content_type && ct_size > 0) {
                const char *ct_val = net_hal_find_header_ci(head_buf, hdr_end, "Content-Type");
                if (ct_val) {
                    size_t ci = 0;
                    while (ct_val + ci < hdr_end && ci + 1 < ct_size &&
                           ct_val[ci] != '\r' && ct_val[ci] != '\n' && ct_val[ci] != ';') {
                        out_content_type[ci] = ct_val[ci];
                        ci++;
                    }
                    out_content_type[ci] = '\0';
                }
            }

            bool is_chunked = false;
            const char *te_val = net_hal_find_header_ci(head_buf, hdr_end, "Transfer-Encoding");
            if (te_val) {
                char te_tmp[64];
                size_t ti = 0;
                while (te_val + ti < hdr_end && ti + 1 < sizeof(te_tmp) &&
                       te_val[ti] != '\r' && te_val[ti] != '\n') {
                    te_tmp[ti] = (char)tolower((unsigned char)te_val[ti]);
                    ti++;
                }
                te_tmp[ti] = '\0';
                if (strstr(te_tmp, "chunked") != NULL) is_chunked = true;
            }
            if (out_chunked) {
                out_chunked->active = is_chunked;
                out_chunked->state = CK_SIZE;
                out_chunked->remaining = 0;
                out_chunked->has_hex = false;
            }

            if (offset == 0) {
                net_hal_log("AUDIO", "[STREAM HTTP] Conectado (%s:%u): HTTP %d | CL: %llu B | CT: %s",
                            cur_host, (unsigned)cur_port, http_code, (unsigned long long)clen,
                            (out_content_type && out_content_type[0]) ? out_content_type : "?");
            }
            if (clen > 0 && s_stream_ctx.content_length == 0) {
                s_stream_ctx.content_length = clen;
            }
            s_stream_ctx.phase = STREAM_PHASE_BUFFERING;
            s_stream_ctx.last_rx_ms = net_hal_time_ms();
            if (s_stream_mutex_inited && s_stream_cond_inited) {
                sysMutexLock(s_stream_mutex, 0);
                sysCondBroadcast(s_stream_cond);
                sysMutexUnlock(s_stream_mutex);
            }

            const char *body_start = hdr_end + sep_len;
            size_t header_consumed = (size_t)(body_start - head_buf);
            size_t initial_body_bytes = (head_len > header_consumed) ? (head_len - header_consumed) : 0;
            if (initial_body_bytes > 0) {
                if (!stream_feed_body_bytes(out_chunked, seq, (const uint8_t *)body_start, initial_body_bytes)) {
                    close_stream_sock_net_only(sock);
                    return -1;
                }
            }

            return sock;
        }

        if (!retry_attempt) break;
    }

    return -1;
}

/* ── Dedicated HTTP Streaming Download Worker Thread (PPU prio 750) ── */
static void stream_download_worker_func(void *arg)
{
    (void)arg;
    static uint8_t s_net_rx_chunk[65536];
    uint32_t current_seq = 0;
    uint32_t total_reconnects = 0;

    while (s_engine_running) {
        if (s_stream_mutex_inited) sysMutexLock(s_stream_mutex, 0);
        while (s_engine_running && (current_seq == s_track_sequence || s_dec_active)) {
            if (s_stream_cond_inited) {
                sysCondWait(s_stream_cond, 250000);
            } else {
                sysMutexUnlock(s_stream_mutex);
                usleep(10000);
                sysMutexLock(s_stream_mutex, 0);
            }
        }
        if (!s_engine_running) {
            if (s_stream_mutex_inited) sysMutexUnlock(s_stream_mutex);
            break;
        }

        current_seq = s_track_sequence;

        s_stream_ctx.base_offset = 0;
        s_stream_ctx.received = 0;
        s_stream_ctx.cursor = 0;
        s_stream_ctx.content_length = 0;
        s_stream_ctx.last_rx_ms = net_hal_time_ms();
        s_stream_ctx.download_complete = false;
        s_stream_ctx.range_seek_req = false;
        s_stream_ctx.range_seek_offset = 0;
        s_stream_ctx.abort = false;
        s_stream_ctx.seq = 0;
        s_stream_ctx.phase = STREAM_PHASE_CONNECTING;
        s_stream_ctx.is_cached = false;
        s_stream_ctx.has_resolved_url = false;
        s_stream_ctx.sock = -1;
        s_stream_ctx.data = s_stream_media_buffer;
        s_stream_ctx.capacity = STREAM_BUFFER_CAPACITY;
        s_stream_ctx.content_type[0] = '\0';
        memset(s_stream_ctx.track_id, 0, sizeof(s_stream_ctx.track_id));
        memset(s_stream_ctx.title, 0, sizeof(s_stream_ctx.title));
        memset(s_stream_ctx.cache_path, 0, sizeof(s_stream_ctx.cache_path));
        strncpy(s_stream_ctx.track_id, s_pending_track_id, sizeof(s_stream_ctx.track_id) - 1);
        strncpy(s_stream_ctx.title, s_pending_track_title, sizeof(s_stream_ctx.title) - 1);
        if (s_stream_mutex_inited) sysMutexUnlock(s_stream_mutex);

        if (!net_hal_validate_id(s_stream_ctx.track_id)) {
            if (s_stream_mutex_inited) sysMutexLock(s_stream_mutex, 0);
            s_last_error_code = 400;
            s_has_error = true;
            s_is_playing = false;
            s_stream_ctx.phase = STREAM_PHASE_ERROR;
            s_stream_ctx.abort = true;
            snprintf(s_status_message, sizeof(s_status_message), "%s", ui_tr(STR_AUDIO_INVALID_ID));
            if (s_stream_cond_inited) sysCondBroadcast(s_stream_cond);
            if (s_stream_mutex_inited) sysMutexUnlock(s_stream_mutex);
            continue;
        }

        /* 1. Check local HDD cache first (supports 100% offline playback!) */
        char c_path[256];
        snprintf(c_path, sizeof(c_path), "%s/%s.flac", CACHE_DIR_PATH, s_stream_ctx.track_id);
        strncpy(s_stream_ctx.cache_path, c_path, sizeof(s_stream_ctx.cache_path) - 1);

        FILE *f_cache = fopen(c_path, "rb");
        if (!f_cache) {
            char t_path[256];
            snprintf(t_path, sizeof(t_path), "/dev_hdd0/tmp/monochrome/tracks/%s.flac", s_stream_ctx.track_id);
            f_cache = fopen(t_path, "rb");
            if (f_cache) strncpy(s_stream_ctx.cache_path, t_path, sizeof(s_stream_ctx.cache_path) - 1);
        }

        if (f_cache) {
            bool cache_loaded = false;
            fseek(f_cache, 0, SEEK_END);
            long fsize = ftell(f_cache);
            fseek(f_cache, 0, SEEK_SET);

            if (fsize > 1024 && (size_t)fsize <= STREAM_BUFFER_CAPACITY) {
                size_t read_bytes = 0;
                while (read_bytes < (size_t)fsize && s_engine_running && !s_stream_ctx.abort && current_seq == s_track_sequence) {
                    size_t chunk = (size_t)fsize - read_bytes;
                    if (chunk > 65536u) chunk = 65536u;
                    size_t n = fread(s_stream_ctx.data + read_bytes, 1, chunk, f_cache);
                    if (n == 0) break;
                    read_bytes += n;
                }
                if (read_bytes == (size_t)fsize && s_engine_running && !s_stream_ctx.abort) {
                    if (s_stream_mutex_inited) sysMutexLock(s_stream_mutex, 0);
                    s_stream_ctx.received = read_bytes;
                    s_stream_ctx.content_length = (uint64_t)read_bytes;
                    s_stream_ctx.download_complete = true;
                    s_stream_ctx.is_cached = true;
                    s_stream_ctx.phase = STREAM_PHASE_COMPLETE;
                    __asm__ volatile("lwsync" ::: "memory");
                    s_stream_ctx.seq = current_seq;
                    snprintf(s_status_message, sizeof(s_status_message), "Cache local (%ld KB)", fsize / 1024);
                    if (s_stream_cond_inited) sysCondBroadcast(s_stream_cond);
                    if (s_stream_mutex_inited) sysMutexUnlock(s_stream_mutex);
                    cache_loaded = true;
                }
            }
            fclose(f_cache);
            if (cache_loaded) continue;
        }

        /* 2. Connect to HTTP API and stream (supporting mid-track Range seeks) */
        uint64_t content_length = 0;
        ChunkDecoder ck;
        memset(&ck, 0, sizeof(ck));

        if (s_stream_mutex_inited) sysMutexLock(s_stream_mutex, 0);
        s_stream_ctx.phase = STREAM_PHASE_CONNECTING;
        s_stream_ctx.seq = current_seq;
        __asm__ volatile("lwsync" ::: "memory");
        if (s_stream_cond_inited) sysCondBroadcast(s_stream_cond);
        if (s_stream_mutex_inited) sysMutexUnlock(s_stream_mutex);

        int sock = stream_connect_http(s_stream_ctx.track_id, current_seq, 0, &content_length,
                                       s_stream_ctx.content_type, sizeof(s_stream_ctx.content_type), &ck);
        if (sock < 0) {
            if (current_seq == s_track_sequence && s_engine_running) {
                if (s_stream_mutex_inited) sysMutexLock(s_stream_mutex, 0);
                if (sock == -401) {
                    snprintf(s_status_message, sizeof(s_status_message), "%s", ui_tr(STR_AUDIO_ERR_401));
                    s_last_error_code = 401;
                    app_state_clear_session();
                }
                else if (sock == -404) { snprintf(s_status_message, sizeof(s_status_message), "%s", ui_tr(STR_AUDIO_ERR_404)); s_last_error_code = 404; }
                else if (sock == -403) { snprintf(s_status_message, sizeof(s_status_message), "%s", ui_tr(STR_AUDIO_ERR_403)); s_last_error_code = 403; }
                else if (sock == -410) { snprintf(s_status_message, sizeof(s_status_message), "%s", ui_tr(STR_AUDIO_ERR_410)); s_last_error_code = 410; }
                else if (!net_hal_is_connected()) { snprintf(s_status_message, sizeof(s_status_message), "%s", ui_tr(STR_AUDIO_NO_NET)); s_last_error_code = 0; }
                else { snprintf(s_status_message, sizeof(s_status_message), "%s", ui_tr(STR_AUDIO_CONN_ERR)); s_last_error_code = 500; }
                s_has_error = true;
                s_is_playing = false;
                s_stream_ctx.phase = STREAM_PHASE_ERROR;
                s_stream_ctx.abort = true;
                if (s_stream_cond_inited) sysCondBroadcast(s_stream_cond);
                if (s_stream_mutex_inited) sysMutexUnlock(s_stream_mutex);
            }
            continue;
        }

        uint64_t last_log_time = get_time_usec();
        uint64_t last_logged_bytes = s_stream_ctx.received;
        uint32_t last_kbps = 0;
        int resume_attempts = 0;

        set_status_message("Buffering FLAC...");

        while (s_engine_running && current_seq == s_track_sequence && !s_stream_ctx.abort) {

            /* Handle real HTTP Range seek request from mono_dec */
            if (s_stream_ctx.range_seek_req) {
                if (sock >= 0) {
                    close_stream_sock_net_only(sock);
                    sock = -1;
                }
                if (s_stream_mutex_inited) sysMutexLock(s_stream_mutex, 0);
                uint64_t target_off = s_stream_ctx.range_seek_offset;
                s_stream_ctx.base_offset = target_off;
                s_stream_ctx.received = target_off;
                s_stream_ctx.cursor = target_off;
                s_stream_ctx.download_complete = false;
                s_stream_ctx.range_seek_req = false;
                s_stream_ctx.phase = STREAM_PHASE_CONNECTING;
                s_stream_ctx.last_rx_ms = net_hal_time_ms();
                __asm__ volatile("lwsync" ::: "memory");
                if (s_stream_cond_inited) sysCondBroadcast(s_stream_cond);
                if (s_stream_mutex_inited) sysMutexUnlock(s_stream_mutex);

                net_hal_log("AUDIO", "[RANGE SEEK NET] Reconectando con HTTP Range en offset %llu B...",
                            (unsigned long long)target_off);
                memset(&ck, 0, sizeof(ck));
                sock = stream_connect_http(s_stream_ctx.track_id, current_seq, target_off,
                                           NULL, NULL, 0, &ck);
                resume_attempts = 0;
                last_logged_bytes = s_stream_ctx.received;
                last_log_time = get_time_usec();
                if (sock < 0) continue;
            }

            /* If download finished, remain parked while mono_dec plays so >24MB backward Range seeks work! */
            if (s_stream_ctx.download_complete) {
                if (s_stream_mutex_inited) sysMutexLock(s_stream_mutex, 0);
                while (s_engine_running && current_seq == s_track_sequence &&
                       !s_stream_ctx.abort && s_stream_ctx.download_complete &&
                       !s_stream_ctx.range_seek_req && s_dec_active) {
                    if (s_stream_cond_inited) {
                        sysCondWait(s_stream_cond, 100000);
                    } else {
                        sysMutexUnlock(s_stream_mutex);
                        usleep(20000);
                        sysMutexLock(s_stream_mutex, 0);
                    }
                }
                bool keep_going = (s_engine_running && current_seq == s_track_sequence &&
                                   !s_stream_ctx.abort && s_stream_ctx.range_seek_req);
                if (s_stream_mutex_inited) sysMutexUnlock(s_stream_mutex);
                if (keep_going) continue;
                break;
            }

            if (ck.active && ck.state == CK_DONE) {
                close_stream_sock_net_only(sock);
                sock = -1;
                if (s_stream_mutex_inited) sysMutexLock(s_stream_mutex, 0);
                s_stream_ctx.content_length = s_stream_ctx.received;
                s_stream_ctx.download_complete = true;
                s_stream_ctx.phase = STREAM_PHASE_COMPLETE;
                if (s_stream_cond_inited) sysCondBroadcast(s_stream_cond);
                if (s_stream_mutex_inited) sysMutexUnlock(s_stream_mutex);
                continue;
            }

            if (!wait_ring_space_for_net(current_seq, 65536u)) {
                if (s_stream_ctx.range_seek_req) continue;
                break;
            }

            if (sock < 0) {
                if (!net_hal_is_connected()) {
                    set_status_message("Sin red - esperando reconexion...");
                    while (s_engine_running && current_seq == s_track_sequence &&
                           !s_stream_ctx.abort && !s_stream_ctx.range_seek_req && !net_hal_is_connected()) {
                        usleep(250000);
                    }
                    if (!s_engine_running || current_seq != s_track_sequence || s_stream_ctx.abort) break;
                    if (s_stream_ctx.range_seek_req) continue;
                    resume_attempts = 0;
                }

                if (content_length > 0 && s_stream_ctx.received < content_length) {
                    resume_attempts++;
                    if (resume_attempts > MAX_STREAM_RESUME_RETRIES) {
                        if (s_stream_mutex_inited) sysMutexLock(s_stream_mutex, 0);
                        snprintf(s_status_message, sizeof(s_status_message), "%s", ui_tr(STR_AUDIO_CONN_LOST));
                        s_last_error_code = 503;
                        s_has_error = true;
                        s_is_playing = false;
                        s_stream_ctx.phase = STREAM_PHASE_ERROR;
                        s_stream_ctx.abort = true;
                        if (s_stream_cond_inited) sysCondBroadcast(s_stream_cond);
                        if (s_stream_mutex_inited) sysMutexUnlock(s_stream_mutex);
                        break;
                    }

                    memset(&ck, 0, sizeof(ck));
                    sock = stream_connect_http(s_stream_ctx.track_id, current_seq, s_stream_ctx.received,
                                               NULL, NULL, 0, &ck);
                    if (sock < 0) {
                        usleep(300000);
                        continue;
                    }
                    resume_attempts = 0;
                    total_reconnects++;
                    net_hal_record_stream_telemetry(last_kbps, total_reconnects, s_ring_underruns);
                    set_status_message("Stream FLAC activo");
                } else {
                    break;
                }
            }

            int timeout_ms = http_get_timeout_ms();
            if (timeout_ms < 4000) timeout_ms = 10000;
            int net_err = 0;
            int n = net_hal_recv_some(sock, s_net_rx_chunk, sizeof(s_net_rx_chunk),
                                      timeout_ms, &s_stream_ctx.abort, &net_err);
            if (s_stream_ctx.range_seek_req) {
                close_stream_sock_net_only(sock);
                sock = -1;
                continue;
            }
            if (n > 0) {
                resume_attempts = 0;
                if (!stream_feed_body_bytes(&ck, current_seq, s_net_rx_chunk, (size_t)n)) {
                    close_stream_sock_net_only(sock);
                    sock = -1;
                    if (s_stream_ctx.range_seek_req) continue;
                    break;
                }

                uint64_t now = get_time_usec();
                double dt_s = (double)(now - last_log_time) / 1000000.0;
                if (dt_s >= 1.5 || s_stream_ctx.received >= last_logged_bytes + 1048576ULL) {
                    double kb = (double)(s_stream_ctx.received - last_logged_bytes) / 1024.0;
                    double speed_kb_s = (dt_s > 0.0) ? (kb / dt_s) : 0.0;
                    last_kbps = (uint32_t)(speed_kb_s * 8.0);
                    net_hal_record_stream_telemetry(last_kbps, total_reconnects, s_ring_underruns);
                    last_logged_bytes = s_stream_ctx.received;
                    last_log_time = now;
                }

                if ((content_length > 0 && s_stream_ctx.received >= content_length) ||
                    (ck.active && ck.state == CK_DONE)) {
                    close_stream_sock_net_only(sock);
                    sock = -1;

                    if (s_stream_mutex_inited) sysMutexLock(s_stream_mutex, 0);
                    if (s_stream_ctx.content_length == 0) {
                        s_stream_ctx.content_length = s_stream_ctx.received;
                    }
                    s_stream_ctx.download_complete = true;
                    s_stream_ctx.phase = STREAM_PHASE_COMPLETE;
                    if (s_stream_cond_inited) sysCondBroadcast(s_stream_cond);
                    if (s_stream_mutex_inited) sysMutexUnlock(s_stream_mutex);

                    /* Save to HDD cache only if downloaded continuously from offset 0 within 24 MB */
                    if (s_stream_ctx.base_offset == 0 && s_stream_ctx.received <= s_stream_ctx.capacity) {
                        enforce_cache_quota(s_stream_ctx.received);
                        FILE *fc = fopen(s_stream_ctx.cache_path, "wb");
                        if (fc) {
                            size_t total = (size_t)s_stream_ctx.received;
                            size_t written = 0;
                            while (written < total && s_engine_running && !s_stream_ctx.abort &&
                                   !s_stream_ctx.range_seek_req && current_seq == s_track_sequence) {
                                size_t chunk = total - written;
                                if (chunk > 65536u) chunk = 65536u;
                                size_t w = fwrite(s_stream_ctx.data + written, 1, chunk, fc);
                                if (w == 0) break;
                                written += w;
                            }
                            fclose(fc);
                            if (written != total || !s_engine_running || s_stream_ctx.abort) {
                                unlink(s_stream_ctx.cache_path);
                            }
                        }
                    }
                    continue;
                }
            } else if (n == 0) {
                close_stream_sock_net_only(sock);
                sock = -1;
                if (content_length > 0 && s_stream_ctx.received < content_length) {
                    continue;
                } else {
                    if (s_stream_mutex_inited) sysMutexLock(s_stream_mutex, 0);
                    s_stream_ctx.content_length = s_stream_ctx.received;
                    s_stream_ctx.download_complete = true;
                    s_stream_ctx.phase = STREAM_PHASE_COMPLETE;
                    if (s_stream_cond_inited) sysCondBroadcast(s_stream_cond);
                    if (s_stream_mutex_inited) sysMutexUnlock(s_stream_mutex);
                    continue;
                }
            } else {
                close_stream_sock_net_only(sock);
                sock = -1;
                if (!s_engine_running || current_seq != s_track_sequence || s_stream_ctx.abort) break;
                usleep(100000);
            }
        }

        if (sock >= 0) {
            close_stream_sock_net_only(sock);
            sock = -1;
        }
    }

    sysThreadExit(0);
}

static size_t read_flac_stereo_f32(drflac *pFlac, uint32_t chans, float *dst_stereo, size_t max_frames)
{
    if (chans == 2) {
        return (size_t)drflac_read_pcm_frames_f32(pFlac, max_frames, dst_stereo);
    }
    if (chans == 1) {
        size_t got = (size_t)drflac_read_pcm_frames_f32(pFlac, max_frames, dst_stereo);
        for (int i = (int)got - 1; i >= 0; i--) {
            float m = dst_stereo[i];
            dst_stereo[i * 2 + 0] = m;
            dst_stereo[i * 2 + 1] = m;
        }
        return got;
    }
    static float s_mc_tmp[256 * 8];
    size_t total = 0;
    while (total < max_frames) {
        size_t req = max_frames - total;
        if (req > 256u) req = 256u;
        size_t got = (size_t)drflac_read_pcm_frames_f32(pFlac, req, s_mc_tmp);
        if (got == 0) break;
        for (size_t i = 0; i < got; i++) {
            float l = s_mc_tmp[i * chans + 0];
            float r = s_mc_tmp[i * chans + 1];
            if (chans >= 3) {
                float c = s_mc_tmp[i * chans + 2] * 0.707f;
                l = (l + c) * 0.707f;
                r = (r + c) * 0.707f;
            }
            dst_stereo[(total + i) * 2 + 0] = l;
            dst_stereo[(total + i) * 2 + 1] = r;
        }
        total += got;
        if (got < req) break;
    }
    return total;
}

/* ── Progressive FLAC Decoder, Range Seek Coordinator & Resampler Thread (PPU prio 700) ── */
static void stream_decode_worker_func(void *arg)
{
    (void)arg;
    static float resamp_in[RESAMP_IN_CAP * 2];
    static float out_chunk_48k[CHUNK_OUT_FRAMES * 2];
    uint32_t current_seq = 0;

    while (s_engine_running) {
        if (s_stream_mutex_inited) sysMutexLock(s_stream_mutex, 0);
        while (s_engine_running && current_seq == s_track_sequence) {
            if (s_stream_cond_inited) {
                sysCondWait(s_stream_cond, 250000);
            } else {
                sysMutexUnlock(s_stream_mutex);
                usleep(10000);
                sysMutexLock(s_stream_mutex, 0);
            }
        }
        if (s_stream_mutex_inited) sysMutexUnlock(s_stream_mutex);
        if (!s_engine_running) break;

        current_seq = s_track_sequence;

        s_ring_flush_req = true;
        __asm__ volatile("lwsync" ::: "memory");
        s_total_pcm_frames = 0;
        s_current_pcm_frame = 0;
        s_played_pcm_frames = 0;
        s_stream_sample_rate = 0;
        s_stream_bit_depth = 0;
        s_first_frame_pos = 0;

        if (s_stream_mutex_inited) sysMutexLock(s_stream_mutex, 0);
        while (s_engine_running && current_seq == s_track_sequence && s_stream_ctx.seq != current_seq) {
            if (s_stream_cond_inited) sysCondWait(s_stream_cond, 20000);
            else { sysMutexUnlock(s_stream_mutex); usleep(2000); sysMutexLock(s_stream_mutex, 0); }
        }
        if (s_stream_mutex_inited) sysMutexUnlock(s_stream_mutex);
        if (current_seq != s_track_sequence || !s_engine_running) continue;

        if (s_stream_mutex_inited) sysMutexLock(s_stream_mutex, 0);
        while (s_engine_running && current_seq == s_track_sequence) {
            if (s_stream_ctx.download_complete || s_stream_ctx.received >= PREBUFFER_THRESHOLD) break;
            if (s_stream_ctx.abort || s_has_error || s_stream_ctx.phase == STREAM_PHASE_ERROR) break;
            if (s_stream_ctx.phase != STREAM_PHASE_CONNECTING) {
                uint64_t stall_ms = net_hal_time_ms() - s_stream_ctx.last_rx_ms;
                if (stall_ms > 20000ULL) break;
            }
            if (s_stream_cond_inited) sysCondWait(s_stream_cond, 20000);
            else { sysMutexUnlock(s_stream_mutex); usleep(5000); sysMutexLock(s_stream_mutex, 0); }
        }
        if (s_stream_mutex_inited) sysMutexUnlock(s_stream_mutex);
        if (current_seq != s_track_sequence || !s_engine_running) continue;

        if (s_stream_ctx.abort || s_has_error || s_stream_ctx.phase == STREAM_PHASE_ERROR) {
            s_is_playing = false;
            continue;
        }

        bool magic_ok = (s_stream_ctx.received >= 4 &&
                         (memcmp(s_stream_ctx.data, "fLaC", 4) == 0 ||
                          memcmp(s_stream_ctx.data, "OggS", 4) == 0 ||
                          memcmp(s_stream_ctx.data, "ID3",  3) == 0));
        if (!magic_ok) {
            if (s_stream_mutex_inited) sysMutexLock(s_stream_mutex, 0);
            snprintf(s_status_message, sizeof(s_status_message), "%s", ui_tr(STR_AUDIO_INVALID_FLAC));
            s_last_error_code = 415;
            s_has_error = true;
            s_is_playing = false;
            s_stream_ctx.phase = STREAM_PHASE_ERROR;
            s_stream_ctx.abort = true;
            if (s_stream_mutex_inited) sysMutexUnlock(s_stream_mutex);
            continue;
        }

        s_dec_eof = false;
        if (s_stream_mutex_inited) sysMutexLock(s_stream_mutex, 0);
        s_dec_active = true;
        s_dec_opening = true;
        s_stream_ctx.cursor = 0;
        if (s_stream_mutex_inited) sysMutexUnlock(s_stream_mutex);

        drflac *pFlac = drflac_open(flac_stream_read, flac_stream_seek, flac_stream_tell,
                                    &s_stream_ctx, NULL);
        if (!pFlac) {
            if (s_stream_mutex_inited) sysMutexLock(s_stream_mutex, 0);
            s_stream_ctx.cursor = 0;
            if (s_stream_mutex_inited) sysMutexUnlock(s_stream_mutex);
            pFlac = drflac_open_relaxed(flac_stream_read, flac_stream_seek, flac_stream_tell,
                                        drflac_container_native, &s_stream_ctx, NULL);
        }
        s_dec_opening = false;

        if (!pFlac) {
            if (s_stream_mutex_inited) sysMutexLock(s_stream_mutex, 0);
            snprintf(s_status_message, sizeof(s_status_message), "%s", ui_tr(STR_AUDIO_INVALID_FLAC));
            s_last_error_code = 415;
            s_dec_active = false;
            s_has_error = true;
            s_is_playing = false;
            s_stream_ctx.phase = STREAM_PHASE_ERROR;
            s_stream_ctx.abort = true;
            if (s_stream_ctx.sock >= 0) shutdown(s_stream_ctx.sock, SHUT_RDWR);
            if (s_stream_cond_inited) sysCondBroadcast(s_stream_cond);
            if (s_stream_mutex_inited) sysMutexUnlock(s_stream_mutex);
            continue;
        }

        s_first_frame_pos    = (uint64_t)pFlac->firstFLACFramePosInBytes;
        s_total_pcm_frames   = pFlac->totalPCMFrameCount;
        uint32_t srate       = pFlac->sampleRate;
        uint32_t chans       = pFlac->channels;
        uint32_t bps         = pFlac->bitsPerSample;
        s_stream_sample_rate = srate ? srate : 44100;
        s_stream_bit_depth   = (uint8_t)bps;
        s_played_pcm_frames  = 0;

        if (chans == 0 || chans > 8 || srate < 8000 || srate > 192000) {
            if (s_stream_mutex_inited) sysMutexLock(s_stream_mutex, 0);
            snprintf(s_status_message, sizeof(s_status_message), ui_tr(STR_AUDIO_UNSUP_FMT), srate, chans);
            s_last_error_code = 415;
            s_dec_active = false;
            s_has_error = true;
            s_is_playing = false;
            s_stream_ctx.phase = STREAM_PHASE_ERROR;
            s_stream_ctx.abort = true;
            if (s_stream_cond_inited) sysCondBroadcast(s_stream_cond);
            if (s_stream_mutex_inited) sysMutexUnlock(s_stream_mutex);
            drflac_close(pFlac);
            continue;
        }

        if (srate != SAMPLE_RATE) {
            build_resampler_lut(srate);
            set_status_message("FLAC %u.%ukHz / %ubit -> 48kHz", srate / 1000, (srate % 1000) / 100, bps);
        } else {
            set_status_message("FLAC 48kHz / %ubit Bit-Exact", bps);
        }

        memset(resamp_in, 0, RESAMP_HALF * 2 * sizeof(float));
        int      resamp_count  = RESAMP_HALF;
        uint64_t resamp_pos_fp = (uint64_t)RESAMP_HALF << 32;
        const uint64_t step_fp = ((uint64_t)srate << 32) / (uint64_t)SAMPLE_RATE;
        bool     decoder_eof   = false;
        bool     had_primed    = false;

        while (s_engine_running && current_seq == s_track_sequence && !s_stream_ctx.abort) {

            /* ── Dual-Path Seek: Instant RAM (<10 ms) or Real HTTP Range (<1 s) ── */
            if (s_seek_pending && (net_hal_time_ms() - s_seek_last_req_ms) >= 180ULL) {
                float target_p = s_seek_target_progress;
                s_seek_pending = false;
                if (s_total_pcm_frames > 0) {
                    uint64_t target_frame = (uint64_t)((double)target_p * (double)s_total_pcm_frames);
                    if (target_frame >= s_total_pcm_frames) {
                        target_frame = (s_total_pcm_frames > 1) ? (s_total_pcm_frames - 1) : 0;
                    }

                    /* Determine target byte offset via SEEKTABLE or proportional estimation */
                    uint64_t target_byte = s_first_frame_pos;
                    bool has_seekpoint = false;
                    if (pFlac->pSeekpoints != NULL && pFlac->seekpointCount > 0) {
                        drflac_uint32 best = 0;
                        bool found_sp = false;
                        for (drflac_uint32 sp = 0; sp < pFlac->seekpointCount; sp++) {
                            if (pFlac->pSeekpoints[sp].pcmFrameCount == 0 ||
                                pFlac->pSeekpoints[sp].firstPCMFrame == 0xFFFFFFFFFFFFFFFFULL) {
                                continue;
                            }
                            if (pFlac->pSeekpoints[sp].firstPCMFrame <= target_frame) {
                                best = sp;
                                found_sp = true;
                            } else {
                                break;
                            }
                        }
                        if (found_sp) {
                            target_byte = s_first_frame_pos + (uint64_t)pFlac->pSeekpoints[best].flacFrameOffset;
                            has_seekpoint = true;
                        }
                    }
                    if (!has_seekpoint && s_stream_ctx.content_length > s_first_frame_pos) {
                        uint64_t audio_bytes = s_stream_ctx.content_length - s_first_frame_pos;
                        target_byte = s_first_frame_pos + (uint64_t)((double)target_p * (double)audio_bytes);
                        if (target_byte + 65536ULL >= s_stream_ctx.content_length &&
                            s_stream_ctx.content_length > s_first_frame_pos + 65536ULL) {
                            target_byte = s_stream_ctx.content_length - 65536ULL;
                        }
                    }

                    uint64_t min_valid = stream_window_min_valid(&s_stream_ctx);
                    bool in_ram_window = (target_byte >= min_valid) &&
                                         ((target_byte + 65536ULL <= s_stream_ctx.received) ||
                                          (s_stream_ctx.download_complete && target_byte < s_stream_ctx.received));

                    s_ring_primed = false;
                    s_ring_flush_req = true;
                    __asm__ volatile("lwsync" ::: "memory");

                    bool seek_ok = false;
                    uint64_t resolved_frame = target_frame;
                    if (in_ram_window) {
                        /* Fast in-memory seek (<10 ms) */
                        if ((has_seekpoint || min_valid == 0) &&
                            drflac_seek_to_pcm_frame(pFlac, (drflac_uint64)target_frame)) {
                            seek_ok = true;
                            resolved_frame = (uint64_t)pFlac->currentPCMFrame;
                        } else {
                            uint64_t sync_byte = target_byte;
                            seek_ok = flac_seek_near_byte(pFlac, &s_stream_ctx, target_byte,
                                                          131072ULL, target_frame,
                                                          &sync_byte, &resolved_frame);
                        }
                        net_hal_log("AUDIO", "[SEEK RAM] %s a frame %llu (%.1f%%, byte %llu)",
                                    seek_ok ? "Instantaneo" : "FALLO",
                                    (unsigned long long)resolved_frame, target_p * 100.0f,
                                    (unsigned long long)target_byte);
                    } else if (!s_stream_ctx.is_cached && s_stream_ctx.content_length > s_first_frame_pos) {
                        /* Out-of-window or forward unbuffered seek -> Real HTTP Range reconnect! */
                        if (s_stream_mutex_inited) sysMutexLock(s_stream_mutex, 0);
                        s_stream_ctx.range_seek_offset = target_byte;
                        s_stream_ctx.range_seek_req = true;
                        if (s_stream_ctx.sock >= 0) {
                            shutdown(s_stream_ctx.sock, SHUT_RDWR);
                        }
                        if (s_stream_cond_inited) sysCondBroadcast(s_stream_cond);

                        bool range_ready = false;
                        uint64_t wait_t0 = net_hal_time_ms();
                        while (s_engine_running && current_seq == s_track_sequence && !s_stream_ctx.abort) {
                            if (!s_stream_ctx.range_seek_req &&
                                s_stream_ctx.base_offset == target_byte &&
                                ((s_stream_ctx.received - s_stream_ctx.base_offset) >= RANGE_SEEK_PREBUFFER ||
                                 s_stream_ctx.download_complete)) {
                                range_ready = true;
                                break;
                            }
                            if ((net_hal_time_ms() - wait_t0) > 8000ULL) break;
                            if (s_stream_cond_inited) sysCondWait(s_stream_cond, 20000);
                            else { sysMutexUnlock(s_stream_mutex); usleep(5000); sysMutexLock(s_stream_mutex, 0); }
                        }
                        if (!range_ready && s_stream_ctx.range_seek_req) {
                            s_stream_ctx.range_seek_req = false;
                        }
                        if (s_stream_mutex_inited) sysMutexUnlock(s_stream_mutex);

                        uint64_t sync_byte = target_byte;
                        if (range_ready) {
                            seek_ok = flac_seek_near_byte(pFlac, &s_stream_ctx, target_byte,
                                                          RANGE_SEEK_PREBUFFER, target_frame,
                                                          &sync_byte, &resolved_frame);
                        }
                        net_hal_log("AUDIO", "[SEEK RANGE HTTP] %s a frame %llu (%.1f%%, offset %llu -> sync %llu)",
                                    seek_ok ? "OK" : "FALLO",
                                    (unsigned long long)resolved_frame, target_p * 100.0f,
                                    (unsigned long long)target_byte, (unsigned long long)sync_byte);
                    }

                    if (seek_ok) {
                        if (resolved_frame >= s_total_pcm_frames) {
                            resolved_frame = (s_total_pcm_frames > 1) ? (s_total_pcm_frames - 1) : 0;
                        }
                        s_current_pcm_frame = resolved_frame;
                        s_played_pcm_frames = resolved_frame;
                        memset(resamp_in, 0, RESAMP_HALF * 2 * sizeof(float));
                        resamp_count = RESAMP_HALF;
                        resamp_pos_fp = (uint64_t)RESAMP_HALF << 32;
                        decoder_eof = false;
                    }
                }
            }

            if (!s_is_playing) {
                usleep(10000);
                continue;
            }

            if (ring_space_available() < CHUNK_OUT_FRAMES) {
                usleep(4000);
                continue;
            }

            if (srate == SAMPLE_RATE) {
                size_t got = read_flac_stereo_f32(pFlac, chans, out_chunk_48k, CHUNK_OUT_FRAMES);
                if (got == 0) {
                    if (s_seek_pending) continue;
                    if (s_stream_ctx.download_complete || s_stream_ctx.abort || s_has_error) break;
                    usleep(5000);
                    continue;
                }
                s_current_pcm_frame += got;
                ring_write_frames(out_chunk_48k, got);
            } else {
                if (!decoder_eof && resamp_count < RESAMP_IN_CAP) {
                    size_t need = (size_t)(RESAMP_IN_CAP - resamp_count);
                    size_t got = read_flac_stereo_f32(pFlac, chans, &resamp_in[resamp_count * 2], need);
                    if (got > 0) {
                        s_current_pcm_frame += got;
                        resamp_count += (int)got;
                    } else if (s_seek_pending) {
                        continue;
                    } else if (s_stream_ctx.download_complete || s_stream_ctx.abort || s_has_error) {
                        int pad = RESAMP_TAPS - RESAMP_HALF;
                        if (resamp_count + pad > RESAMP_IN_CAP) pad = RESAMP_IN_CAP - resamp_count;
                        if (pad > 0) {
                            memset(&resamp_in[resamp_count * 2], 0, (size_t)pad * 2 * sizeof(float));
                            resamp_count += pad;
                        }
                        decoder_eof = true;
                    } else {
                        usleep(5000);
                        continue;
                    }
                }

                size_t k = 0;
                int limit = resamp_count - (RESAMP_TAPS - RESAMP_HALF);
                while (k < CHUNK_OUT_FRAMES) {
                    int idx = (int)(resamp_pos_fp >> 32);
                    if (idx >= limit) break;
                    uint32_t phase = (uint32_t)((resamp_pos_fp >> 25) & (RESAMP_PHASES - 1));
                    const float *coeffs = s_sinc_lut[phase];
                    const float *src = &resamp_in[(idx - RESAMP_HALF) * 2];

                    float acc_l = 0.0f, acc_r = 0.0f;
                    for (int t = 0; t < RESAMP_TAPS; t++) {
                        float w = coeffs[t];
                        acc_l += src[t * 2 + 0] * w;
                        acc_r += src[t * 2 + 1] * w;
                    }
                    out_chunk_48k[k * 2 + 0] = acc_l;
                    out_chunk_48k[k * 2 + 1] = acc_r;
                    resamp_pos_fp += step_fp;
                    k++;
                }

                int cur_idx = (int)(resamp_pos_fp >> 32);
                int drop = cur_idx - RESAMP_HALF;
                if (drop > 0) {
                    if (drop > resamp_count) drop = resamp_count;
                    int remain = resamp_count - drop;
                    if (remain > 0) {
                        memmove(resamp_in, &resamp_in[drop * 2], (size_t)remain * 2 * sizeof(float));
                    }
                    resamp_count = remain;
                    resamp_pos_fp -= ((uint64_t)drop << 32);
                }

                if (k > 0) {
                    ring_write_frames(out_chunk_48k, k);
                } else if (decoder_eof) {
                    break;
                }
            }

            if (!s_ring_primed) {
                size_t thresh = had_primed ? RING_REBUFFER_FRAMES : RING_PREFILL_FRAMES;
                if ((s_stream_ctx.download_complete && s_total_pcm_frames > 0 &&
                     s_current_pcm_frame >= s_total_pcm_frames) ||
                    ring_frames_available() >= thresh) {
                    s_ring_primed = true;
                    had_primed = true;
                }
            }
        }

        if (ring_frames_available() > 0) s_ring_primed = true;
        s_dec_eof = true;
        __asm__ volatile("lwsync" ::: "memory");
        while (s_engine_running && current_seq == s_track_sequence &&
               !s_stream_ctx.abort && ring_frames_available() > 0) {
            usleep(10000);
        }

        if (s_engine_running && current_seq == s_track_sequence && !s_stream_ctx.abort) {
            s_is_playing = false;
            s_ring_primed = false;
            s_track_finished = true;
        }

        drflac_close(pFlac);
        if (s_stream_mutex_inited) sysMutexLock(s_stream_mutex, 0);
        s_dec_active = false;
        if (s_stream_cond_inited) sysCondBroadcast(s_stream_cond);
        if (s_stream_mutex_inited) sysMutexUnlock(s_stream_mutex);
    }

    sysThreadExit(0);
}

/* ── Public API Implementation ── */

int audio_engine_init(void)
{
    sys_mutex_attr_t mattr;
    sysMutexAttrInitialize(mattr);
    mattr.attr_protocol = SYS_MUTEX_PROTOCOL_FIFO;
    mattr.attr_recursive = SYS_MUTEX_ATTR_NOT_RECURSIVE;
    if (sysMutexCreate(&s_stream_mutex, &mattr) == 0) {
        s_stream_mutex_inited = true;
    }

    if (s_stream_mutex_inited) {
        sys_cond_attr_t cattr;
        sysCondAttrInitialize(cattr);
        if (sysCondCreate(&s_stream_cond, s_stream_mutex, &cattr) == 0) {
            s_stream_cond_inited = true;
        }
    }

    memset(&s_stream_ctx, 0, sizeof(s_stream_ctx));
    s_stream_ctx.sock = -1;
    s_stream_ctx.phase = STREAM_PHASE_IDLE;

    s_stream_media_buffer = (uint8_t *)memalign(1024 * 1024, STREAM_BUFFER_CAPACITY);
    if (!s_stream_media_buffer) return -1;

    int ret = audioInit();
    if (ret != 0) { audio_engine_shutdown(); return -1; }
    s_audio_inited = true;

    audioPortParam params;
    memset(&params, 0, sizeof(params));
    params.numChannels = AUDIO_PORT_2CH;
    params.numBlocks = AUDIO_BLOCK_8;
    params.attrib = AUDIO_PORT_INITLEVEL;
    params.level = 1.0f;

    ret = audioPortOpen(&params, &s_port_num);
    if (ret != 0) { audio_engine_shutdown(); return -1; }
    s_audio_port_opened = true;

    ret = audioGetPortConfig(s_port_num, &s_config);
    if (ret != 0 || s_config.audioDataStart == 0) { audio_engine_shutdown(); return -1; }

    ret = audioCreateNotifyEventQueue(&s_snd_queue, &s_snd_key);
    if (ret != 0) { audio_engine_shutdown(); return -1; }

    ret = audioSetNotifyEventQueue(s_snd_key);
    if (ret != 0) { audio_engine_shutdown(); return -1; }
    sysEventQueueDrain(s_snd_queue);

    ret = audioPortStart(s_port_num);
    if (ret != 0) { audio_engine_shutdown(); return -1; }
    s_audio_port_started = true;

    s_engine_running = true;

    ret = sysThreadCreate(&s_hw_thread_id, audio_hw_thread_func, NULL, 100,
                          0x10000, THREAD_JOINABLE, "mono_hw");
    if (ret != 0) { audio_engine_shutdown(); return -1; }
    s_hw_thread_created = true;

    ret = sysThreadCreate(&s_stream_thread_id, stream_decode_worker_func, NULL, 700,
                          0x20000, THREAD_JOINABLE, "mono_dec");
    if (ret != 0) { audio_engine_shutdown(); return -1; }
    s_stream_thread_created = true;

    ret = sysThreadCreate(&s_download_thread_id, stream_download_worker_func, NULL, 750,
                          0x20000, THREAD_JOINABLE, "mono_net");
    if (ret != 0) { audio_engine_shutdown(); return -1; }
    s_download_thread_created = true;

    return 0;
}

void audio_engine_shutdown(void)
{
    if (s_stream_mutex_inited) sysMutexLock(s_stream_mutex, 0);
    s_engine_running = false;
    s_is_playing = false;
    s_ring_primed = false;
    s_stream_ctx.abort = true;
    __asm__ volatile("lwsync" ::: "memory");
    if (s_stream_ctx.sock >= 0) shutdown(s_stream_ctx.sock, SHUT_RDWR);
    if (s_stream_cond_inited) sysCondBroadcast(s_stream_cond);
    if (s_stream_mutex_inited) sysMutexUnlock(s_stream_mutex);

    if (s_audio_port_started) { audioPortStop(s_port_num); s_audio_port_started = false; }

    uint64_t exit_val = 0;
    if (s_download_thread_created) { sysThreadJoin(s_download_thread_id, &exit_val); s_download_thread_created = false; }
    if (s_stream_thread_created)   { sysThreadJoin(s_stream_thread_id, &exit_val);   s_stream_thread_created = false; }
    if (s_hw_thread_created)       { sysThreadJoin(s_hw_thread_id, &exit_val);       s_hw_thread_created = false; }

    if (s_snd_key) {
        audioRemoveNotifyEventQueue(s_snd_key);
        sysEventQueueDestroy(s_snd_queue, 0);
        s_snd_key = 0;
    }
    if (s_audio_port_opened) { audioPortClose(s_port_num); s_audio_port_opened = false; }
    if (s_audio_inited)      { audioQuit(); s_audio_inited = false; }

    if (s_stream_media_buffer) {
        free(s_stream_media_buffer);
        s_stream_media_buffer = NULL;
        s_stream_ctx.data = NULL;
    }
    if (s_stream_cond_inited)  { sysCondDestroy(s_stream_cond);   s_stream_cond_inited = false; }
    if (s_stream_mutex_inited) { sysMutexDestroy(s_stream_mutex); s_stream_mutex_inited = false; }
}

void audio_engine_play_track(const char *track_id, const char *title)
{
    if (!track_id || !net_hal_validate_id(track_id)) {
        if (s_stream_mutex_inited) sysMutexLock(s_stream_mutex, 0);
        s_has_error = true;
        s_last_error_code = 400;
        snprintf(s_status_message, sizeof(s_status_message), "%s", ui_tr(STR_AUDIO_INVALID_ID));
        if (s_stream_mutex_inited) sysMutexUnlock(s_stream_mutex);
        return;
    }

    if (s_stream_mutex_inited) sysMutexLock(s_stream_mutex, 0);

    s_stream_ctx.abort = true;
    if (s_stream_ctx.sock >= 0) shutdown(s_stream_ctx.sock, SHUT_RDWR);

    s_has_error = false;
    s_last_error_code = 0;
    snprintf(s_status_message, sizeof(s_status_message), "%s", ui_tr(STR_AUDIO_CONNECTING));

    memset(s_pending_track_id, 0, sizeof(s_pending_track_id));
    strncpy(s_pending_track_id, track_id, sizeof(s_pending_track_id) - 1);
    memset(s_pending_track_title, 0, sizeof(s_pending_track_title));
    strncpy(s_pending_track_title, title ? title : "", sizeof(s_pending_track_title) - 1);

    s_ring_primed = false;
    s_ring_underruns = 0;
    s_played_pcm_frames = 0;
    s_played_rem_48k = 0;
    s_total_pcm_frames = 0;
    s_stream_sample_rate = 0;
    s_stream_bit_depth = 0;
    s_track_finished = false;
    s_seek_pending = false;
    __asm__ volatile("lwsync" ::: "memory");

    s_is_playing = true;
    s_track_sequence++;
    if (s_stream_cond_inited) sysCondBroadcast(s_stream_cond);
    if (s_stream_mutex_inited) sysMutexUnlock(s_stream_mutex);
}

void audio_engine_play(int track_index) { (void)track_index; audio_engine_resume(); }
void audio_engine_pause(void)           { s_is_playing = false; }

void audio_engine_resume(void)
{
    if (s_track_finished || s_has_error || !s_dec_active) return;
    s_is_playing = true;
}

bool audio_engine_is_playing(void)   { return s_is_playing && !s_has_error; }
bool audio_engine_is_buffering(void) { return (!s_has_error && s_is_playing && !s_ring_primed && !s_track_finished); }

bool audio_engine_consume_finished(void)
{
    if (s_track_finished) {
        s_track_finished = false;
        return true;
    }
    return false;
}

void  audio_engine_set_volume(float vol) { s_volume = (vol < 0.0f) ? 0.0f : (vol > 1.0f) ? 1.0f : vol; }
float audio_engine_get_volume(void)      { return s_volume; }

float audio_engine_get_progress(void)
{
    if (s_seek_pending) return s_seek_target_progress;
    uint64_t total = s_total_pcm_frames;
    if (total > 0) {
        float p = (float)((double)s_played_pcm_frames / (double)total);
        return (p < 0.0f) ? 0.0f : (p > 1.0f) ? 1.0f : p;
    }
    return 0.0f;
}

float audio_engine_get_buffered_progress(void)
{
    if (s_stream_ctx.download_complete) return 1.0f;
    uint64_t cl = s_stream_ctx.content_length;
    if (cl > 0) {
        float p = (float)((double)s_stream_ctx.received / (double)cl);
        return (p < 0.0f) ? 0.0f : (p > 1.0f) ? 1.0f : p;
    }
    return 0.0f;
}

uint32_t audio_engine_get_sample_rate(void) { return s_stream_sample_rate; }
uint8_t  audio_engine_get_bit_depth(void)   { return s_stream_bit_depth; }

uint32_t audio_engine_get_duration_sec(void)
{
    uint32_t sr = s_stream_sample_rate;
    uint64_t total = s_total_pcm_frames;
    return (sr > 0 && total > 0) ? (uint32_t)(total / (uint64_t)sr) : 0;
}

void audio_engine_seek(float progress_0_to_1)
{
    if (progress_0_to_1 < 0.0f) progress_0_to_1 = 0.0f;
    if (progress_0_to_1 > 1.0f) progress_0_to_1 = 1.0f;
    s_seek_target_progress = progress_0_to_1;
    s_seek_last_req_ms = net_hal_time_ms();
    __asm__ volatile("lwsync" ::: "memory");
    s_seek_pending = true;
}

void audio_engine_get_vis(float *bands, int num_bands)
{
    if (!bands || num_bands <= 0) return;
    int count = (num_bands < VIS_BANDS) ? num_bands : VIS_BANDS;

    if (!s_is_playing || !s_ring_primed) {
        for (int i = 0; i < count; i++) {
            s_vis_bands[i] *= 0.85f;
            bands[i] = s_vis_bands[i];
        }
        return;
    }

    enum { FFT_N = 128 };
    static float s_hann[FFT_N];
    static bool s_hann_init = false;
    if (!s_hann_init) {
        for (int i = 0; i < FFT_N; i++) {
            s_hann[i] = 0.5f * (1.0f - cosf((6.2831853f * (float)i) / (float)(FFT_N - 1)));
        }
        s_hann_init = true;
    }

    float pcm[FFT_N];
    audio_engine_get_pcm(pcm, FFT_N);

    float re[FFT_N], im[FFT_N];
    for (int i = 0; i < FFT_N; i++) {
        re[i] = pcm[i] * s_hann[i];
        im[i] = 0.0f;
    }

    for (int i = 1, j = 0; i < FFT_N; i++) {
        int bit = FFT_N >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) { float tr = re[i]; re[i] = re[j]; re[j] = tr; }
    }

    for (int len = 2; len <= FFT_N; len <<= 1) {
        float ang = -6.2831853f / (float)len;
        float wlen_r = cosf(ang), wlen_i = sinf(ang);
        for (int i = 0; i < FFT_N; i += len) {
            float wr = 1.0f, wi = 0.0f;
            int half = len >> 1;
            for (int j = 0; j < half; j++) {
                float ur = re[i + j], ui = im[i + j];
                float vr = re[i + j + half] * wr - im[i + j + half] * wi;
                float vi = re[i + j + half] * wi + im[i + j + half] * wr;
                re[i + j] = ur + vr;        im[i + j] = ui + vi;
                re[i + j + half] = ur - vr; im[i + j + half] = ui - vi;
                float nwr = wr * wlen_r - wi * wlen_i;
                wi = wr * wlen_i + wi * wlen_r;
                wr = nwr;
            }
        }
    }

    static const int k_bin_edges[VIS_BANDS + 1] = {
        1, 2, 3, 4, 5, 7, 9, 12, 16, 21, 27, 34, 42, 50, 57, 62, 64
    };
    for (int b = 0; b < count; b++) {
        int b0 = k_bin_edges[b], b1 = k_bin_edges[b + 1];
        float sum = 0.0f;
        for (int k = b0; k < b1; k++) {
            float mag = sqrtf(re[k] * re[k] + im[k] * im[k]) / (float)(FFT_N / 2);
            sum += mag;
        }
        float avg = (b1 > b0) ? (sum / (float)(b1 - b0)) : 0.0f;
        float val = sqrtf(avg * 2.2f);
        if (val > 1.0f) val = 1.0f;
        s_vis_bands[b] = (val > s_vis_bands[b])
            ? (s_vis_bands[b] * 0.40f + val * 0.60f)
            : (s_vis_bands[b] * 0.80f + val * 0.20f);
        bands[b] = s_vis_bands[b];
    }
}

void audio_engine_get_pcm(float *samples, int num_samples)
{
    if (!samples || num_samples <= 0) return;
    int rb = s_vis_pcm_write_buf & 1;
    __asm__ volatile("lwsync" ::: "memory");
    int count = (num_samples < VIS_PCM_SAMPLES) ? num_samples : VIS_PCM_SAMPLES;
    for (int i = 0; i < count; i++) samples[i] = s_vis_pcm[rb][i];
    for (int i = count; i < num_samples; i++) samples[i] = 0.0f;
}

uint32_t audio_engine_get_underruns(void)
{
    return s_ring_underruns;
}
