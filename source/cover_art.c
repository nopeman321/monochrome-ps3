/*
 * Monochrome PS3 - Asynchronous Cover Art LRU Cache with HTTP/1.1 Keep-Alive (Phase 3 Part 2 / v3.0.0)
 * - Persistent TLS socket reuse across consecutive cover downloads from the same CDN host:port
 * - Automatic transparent reconnect if server closes idle socket
 * - 10s idle socket timeout when pending queue empties + clean shutdown release
 * - 4-slot staging ring + PNG & JPEG magic-byte sniffing
 */

#define _DEFAULT_SOURCE
#include <ppu-lv2.h>
#include <stdio.h>
#include <stdlib.h>
#include <malloc.h>
#include <stdarg.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <unistd.h>
#include <errno.h>
#include <time.h>
#include <sys/time.h>
#include <setjmp.h>

#include <sysmodule/sysmodule.h>
#include <sys/thread.h>
#include <sys/mutex.h>
#include <sys/cond.h>
#include <net/net.h>
#include <net/netdb.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>

#include <jpeglib.h>

#include "cover_art.h"
#include "platform.h"
#include "http_client.h"
#include "net_hal.h"

#define MAX_COVER_SIZE         (1024 * 1024) /* 1 MB */
#define COVER_RESIZE_W         256
#define COVER_RESIZE_H         256
#define MAX_PENDING_COVERS     8
#define MAX_STAGED_COVERS      4
#define MAX_FAILED_COVERS      32
#define COVER_HTTP_TIMEOUT_MS  6000
#define COVER_MAX_REDIRECTS    5
#define COVER_KA_IDLE_MS       10000ULL      /* 10s Keep-Alive idle timeout */

typedef struct {
    uint8_t *rgba;
    char     url[512];
} StagedCover;

/* ── Global state ──────────────────────────────────────────────── */
static CoverCacheEntry s_cache[MAX_COVER_CACHE];
static uint32_t        s_access_clock = 0;
static CoverArtMode    s_cover_mode = COVER_MODE_ORIGINAL;

static sys_ppu_thread_t s_cover_thread_id;
static volatile bool    s_worker_keep_running = false;
static volatile bool    s_cover_abort = false;
static bool             s_worker_thread_created = false;

static char s_pending_queue[MAX_PENDING_COVERS][512];
static int  s_pending_head = 0;
static int  s_pending_tail = 0;
static int  s_pending_count = 0;
static char s_active_url[512] = "";
static int  s_active_sock = -1;
static char s_failed_urls[MAX_FAILED_COVERS][512];
static int  s_failed_next = 0;

/* Persistent HTTP/1.1 Keep-Alive connection state (worker thread owned) */
static int      s_ka_sock = -1;
static char     s_ka_host[256] = "";
static uint16_t s_ka_port = 0;
static bool     s_ka_tls = false;
static uint64_t s_ka_last_used_ms = 0ULL;

/* 4-deep UI upload staging ring */
static StagedCover s_staged_ring[MAX_STAGED_COVERS];
static int         s_staged_head = 0;
static int         s_staged_tail = 0;
static int         s_staged_count = 0;

static sys_mutex_t s_cover_mutex;
static bool        s_mutex_initialized = false;
static sys_cond_t  s_cover_cond;
static bool        s_cond_initialized = false;

static uint8_t s_cover_dl_buf[MAX_COVER_SIZE];

static bool is_url_failed_locked(const char *url)
{
    for (int i = 0; i < MAX_FAILED_COVERS; i++) {
        if (s_failed_urls[i][0] && strcmp(s_failed_urls[i], url) == 0)
            return true;
    }
    return false;
}

static bool is_url_staged_locked(const char *url)
{
    for (int i = 0; i < s_staged_count; i++) {
        int idx = (s_staged_head + i) % MAX_STAGED_COVERS;
        if (s_staged_ring[idx].rgba && strcmp(s_staged_ring[idx].url, url) == 0)
            return true;
    }
    return false;
}

static void mark_url_failed(const char *url)
{
    if (!url || !url[0]) return;
    if (s_mutex_initialized) sysMutexLock(s_cover_mutex, 0);
    if (!is_url_failed_locked(url)) {
        strncpy(s_failed_urls[s_failed_next], url, 511);
        s_failed_urls[s_failed_next][511] = '\0';
        s_failed_next = (s_failed_next + 1) % MAX_FAILED_COVERS;
    }
    s_active_url[0] = '\0';
    if (s_mutex_initialized) sysMutexUnlock(s_cover_mutex);
}

static void close_cover_sock(int sock)
{
    if (sock < 0) return;
    if (s_mutex_initialized) sysMutexLock(s_cover_mutex, 0);
    if (s_active_sock == sock) {
        s_active_sock = -1;
    }
    if (s_mutex_initialized) sysMutexUnlock(s_cover_mutex);
    if (s_ka_sock == sock) {
        s_ka_sock = -1;
        s_ka_host[0] = '\0';
    }
    net_hal_close(sock);
}

static void close_ka_sock(void)
{
    if (s_ka_sock >= 0) {
        int fd = s_ka_sock;
        s_ka_sock = -1;
        s_ka_host[0] = '\0';
        close_cover_sock(fd);
    }
}

/* ── libjpeg error manager ─────────────────────────────────────── */
struct custom_jpeg_error_mgr {
    struct jpeg_error_mgr pub;
    jmp_buf setjmp_buffer;
};

static void custom_error_exit(j_common_ptr cinfo)
{
    struct custom_jpeg_error_mgr *myerr = (struct custom_jpeg_error_mgr *)cinfo->err;
    char buffer[JMSG_LENGTH_MAX];
    (*cinfo->err->format_message)(cinfo, buffer);
    net_hal_log("COVER", "[COVER ERROR libjpeg] %s", buffer);
    longjmp(myerr->setjmp_buffer, 1);
}

static void custom_output_message(j_common_ptr cinfo)
{
    char buffer[JMSG_LENGTH_MAX];
    (*cinfo->err->format_message)(cinfo, buffer);
    net_hal_log("COVER", "[COVER WARN libjpeg] %s", buffer);
}

/* ── LRU Cache Helpers ─────────────────────────────────────────── */

static int cache_find_slot(const char *url)
{
    for (int i = 0; i < MAX_COVER_CACHE; i++) {
        if (s_cache[i].ready && strcmp(s_cache[i].url, url) == 0)
            return i;
    }
    return -1;
}

static int cache_lru_victim(void)
{
    if (!s_cache[0].ready) return 0;
    int victim = 0;
    uint32_t oldest = s_cache[0].last_access;
    for (int i = 1; i < MAX_COVER_CACHE; i++) {
        if (!s_cache[i].ready) return i;
        if (s_cache[i].last_access < oldest) {
            oldest = s_cache[i].last_access;
            victim = i;
        }
    }
    return victim;
}

static void cache_free_entry(int idx)
{
    gfx_free_texture(&s_cache[idx].tex_og);
    s_cache[idx].ready = false;
    s_cache[idx].has_og = false;
    s_cache[idx].url[0] = '\0';
}

/* ── Image Decoding (PNG & JPEG) ───────────────────────────────── */
static bool decode_jpeg_to_rgba(const uint8_t *jpeg_data, size_t jpeg_size,
                                uint8_t **out_rgba, int *out_w, int *out_h)
{
    struct jpeg_decompress_struct cinfo;
    struct custom_jpeg_error_mgr jerr;
    JSAMPARRAY buffer;
    int row_stride;

    if (!jpeg_data || jpeg_size < 16 || !out_rgba || !out_w || !out_h) return false;
    *out_rgba = NULL;
    *out_w = 0;
    *out_h = 0;

    cinfo.err = jpeg_std_error(&jerr.pub);
    jerr.pub.error_exit = custom_error_exit;
    jerr.pub.output_message = custom_output_message;

    if (setjmp(jerr.setjmp_buffer)) {
        jpeg_destroy_decompress(&cinfo);
        if (*out_rgba) { free(*out_rgba); *out_rgba = NULL; }
        return false;
    }

    jpeg_create_decompress(&cinfo);
    jpeg_mem_src(&cinfo, (unsigned char *)jpeg_data, (unsigned long)jpeg_size);

    if (jpeg_read_header(&cinfo, TRUE) != JPEG_HEADER_OK) {
        jpeg_destroy_decompress(&cinfo);
        return false;
    }

    cinfo.out_color_space = JCS_RGB;
    if (cinfo.image_width > 1024 || cinfo.image_height > 1024) {
        cinfo.scale_num = 1;
        cinfo.scale_denom = 4;
    } else if (cinfo.image_width > 512 || cinfo.image_height > 512) {
        cinfo.scale_num = 1;
        cinfo.scale_denom = 2;
    }
    jpeg_start_decompress(&cinfo);

    *out_w = (int)cinfo.output_width;
    *out_h = (int)cinfo.output_height;
    if (*out_w <= 0 || *out_h <= 0 || *out_w > 4096 || *out_h > 4096) {
        jpeg_destroy_decompress(&cinfo);
        return false;
    }
    row_stride = (*out_w) * (int)cinfo.output_components;

    size_t rgba_size = (size_t)(*out_w) * (size_t)(*out_h) * 4u;
    *out_rgba = (uint8_t *)memalign(16, rgba_size);
    if (!*out_rgba) {
        jpeg_destroy_decompress(&cinfo);
        return false;
    }

    buffer = (*cinfo.mem->alloc_sarray)((j_common_ptr)&cinfo, JPOOL_IMAGE, row_stride, 1);
    uint8_t *dst = *out_rgba;

    while (cinfo.output_scanline < cinfo.output_height) {
        jpeg_read_scanlines(&cinfo, buffer, 1);
        uint8_t *src = buffer[0];
        for (int x = 0; x < *out_w; x++) {
            dst[0] = src[0]; dst[1] = src[1]; dst[2] = src[2]; dst[3] = 255;
            src += 3; dst += 4;
        }
    }

    jpeg_finish_decompress(&cinfo);
    jpeg_destroy_decompress(&cinfo);
    return true;
}

static bool decode_cover_image(const uint8_t *data, size_t len,
                               uint8_t **out_rgba, int *out_w, int *out_h)
{
    if (!data || len < 16) return false;
    if (data[0] == 0x89 && data[1] == 0x50 && data[2] == 0x4E && data[3] == 0x47) {
        return (gfx_decode_png_memory(data, len, out_rgba, out_w, out_h) == 0 && *out_rgba != NULL);
    }
    if (data[0] == 0xFF && data[1] == 0xD8) {
        return decode_jpeg_to_rgba(data, len, out_rgba, out_w, out_h);
    }
    net_hal_log("COVER", "[COVER ERROR] Formato de imagen no soportado (magic=%02X %02X %02X %02X)",
                data[0], data[1], data[2], data[3]);
    return false;
}

static uint8_t *resize_rgba(const uint8_t *src, int sw, int sh, int dw, int dh)
{
    size_t size = (size_t)dw * (size_t)dh * 4u;
    uint8_t *dst = (uint8_t *)memalign(16, size);
    if (!dst) return NULL;

    uint32_t step_x = ((uint32_t)sw << 16) / (uint32_t)dw;
    uint32_t step_y = ((uint32_t)sh << 16) / (uint32_t)dh;
    uint32_t sy_fp = 0;

    for (int y = 0; y < dh; y++) {
        int sy = (int)(sy_fp >> 16);
        if (sy >= sh) sy = sh - 1;
        const uint8_t *src_row = &src[(size_t)sy * (size_t)sw * 4u];
        uint32_t *dp32 = (uint32_t *)&dst[(size_t)y * (size_t)dw * 4u];
        const uint32_t *sp32 = (const uint32_t *)src_row;
        uint32_t sx_fp = 0;
        for (int x = 0; x < dw; x++) {
            int sx = (int)(sx_fp >> 16);
            if (sx >= sw) sx = sw - 1;
            dp32[x] = sp32[sx];
            sx_fp += step_x;
        }
        sy_fp += step_y;
    }
    return dst;
}

static bool upload_texture(GfxTexture *tex, const uint8_t *rgba, int w, int h)
{
    if (gfx_upload_rgba_texture(rgba, w, h, tex) != 0) return false;
    tex->uploaded = true;
    return true;
}

static bool header_has_connection_close(const char *headers, const char *hdr_end)
{
    const char *val = net_hal_find_header_ci(headers, hdr_end, "Connection");
    if (!val) return false;
    const char *eol = strchr(val, '\n');
    if (!eol || eol > hdr_end) eol = hdr_end;
    size_t len = (size_t)(eol - val);
    char tmp[64];
    if (len >= sizeof(tmp)) len = sizeof(tmp) - 1;
    for (size_t i = 0; i < len; i++) tmp[i] = (char)tolower((unsigned char)val[i]);
    tmp[len] = '\0';
    return (strstr(tmp, "close") != NULL);
}

/* ── Worker download logic with HTTP/1.1 Keep-Alive reuse ──────── */
static void download_one_cover(const char *orig_url)
{
    static char cur_host[256];
    static char cur_path[2048];
    static char req[3072];
    static char head_buf[4096];

    bool cur_tls = false;
    uint16_t cur_port = 80;
    const char *p = NULL;
    if (strncmp(orig_url, "https://", 8) == 0) {
        cur_tls = true;
        cur_port = 443;
        p = orig_url + 8;
    } else if (strncmp(orig_url, "http://", 7) == 0) {
        cur_tls = false;
        cur_port = 80;
        p = orig_url + 7;
    } else {
        mark_url_failed(orig_url);
        return;
    }

    const char *slash = strchr(p, '/');
    if (!slash) { mark_url_failed(orig_url); return; }
    size_t host_len = (size_t)(slash - p);
    if (host_len == 0 || host_len >= sizeof(cur_host)) { mark_url_failed(orig_url); return; }
    memcpy(cur_host, p, host_len);
    cur_host[host_len] = '\0';
    char *colon = strchr(cur_host, ':');
    if (colon) {
        *colon = '\0';
        int prt = atoi(colon + 1);
        if (prt > 0 && prt < 65536) cur_port = (uint16_t)prt;
    }
    strncpy(cur_path, slash, sizeof(cur_path) - 1);
    cur_path[sizeof(cur_path) - 1] = '\0';

    size_t img_size = 0;
    bool got_image = false;

    int timeout_ms = http_get_timeout_ms();
    if (timeout_ms < 3000) timeout_ms = COVER_HTTP_TIMEOUT_MS;
    if (timeout_ms > 15000) timeout_ms = 15000;

    for (int hop = 0; hop <= COVER_MAX_REDIRECTS && s_worker_keep_running; hop++) {
        if (strpbrk(cur_host, "\r\n ") || strpbrk(cur_path, "\r\n ")) {
            mark_url_failed(orig_url);
            return;
        }

        int sock = -1;
        bool reused_ka = false;
        uint64_t now_ms = net_hal_time_ms();

        if (s_ka_sock >= 0 &&
            s_ka_port == cur_port &&
            s_ka_tls == cur_tls &&
            strcmp(s_ka_host, cur_host) == 0 &&
            (now_ms - s_ka_last_used_ms) < COVER_KA_IDLE_MS) {
            sock = s_ka_sock;
            reused_ka = true;
        } else if (s_ka_sock >= 0) {
            close_ka_sock();
        }

        int rlen = snprintf(req, sizeof(req),
                            "GET %s HTTP/1.1\r\n"
                            "Host: %s\r\n"
                            "User-Agent: %s\r\n"
                            "Accept: image/jpeg, image/png, image/*, */*\r\n"
                            "Accept-Encoding: identity\r\n"
                            "Connection: keep-alive\r\n\r\n",
                            cur_path, cur_host, APP_USER_AGENT);
        if (rlen <= 0 || (size_t)rlen >= sizeof(req)) {
            mark_url_failed(orig_url);
            return;
        }

        size_t head_len = 0;
        char *hdr_end = NULL;
        size_t sep_len = 0;
        int net_err = 0;

        for (int ka_try = 0; ka_try < 2; ka_try++) {
            if (sock < 0) {
                int conn_rc = cur_tls
                    ? net_hal_connect_tls(cur_host, cur_port, timeout_ms, &s_cover_abort, &sock, &net_err)
                    : net_hal_connect(cur_host, cur_port, timeout_ms, &s_cover_abort, &sock, &net_err);
                if (conn_rc != 0 || sock < 0) {
                    net_hal_log("COVER", "[COVER ERROR] connect fallo a %s:%u (errno: %d)",
                                cur_host, (unsigned)cur_port, net_err);
                    mark_url_failed(orig_url);
                    return;
                }
                reused_ka = false;
            }

            if (s_mutex_initialized) sysMutexLock(s_cover_mutex, 0);
            if (!s_worker_keep_running || s_cover_abort) {
                if (s_mutex_initialized) sysMutexUnlock(s_cover_mutex);
                close_cover_sock(sock);
                return;
            }
            s_active_sock = sock;
            if (s_mutex_initialized) sysMutexUnlock(s_cover_mutex);

            if (net_hal_send_all(sock, req, (size_t)rlen, timeout_ms, &s_cover_abort, &net_err) != 0) {
                close_cover_sock(sock);
                sock = -1;
                if (reused_ka && ka_try == 0) {
                    reused_ka = false;
                    continue;
                }
                mark_url_failed(orig_url);
                return;
            }

            head_len = 0;
            hdr_end = NULL;
            sep_len = 0;
            while (s_worker_keep_running && !s_cover_abort && head_len < sizeof(head_buf) - 1) {
                size_t to_read = sizeof(head_buf) - head_len - 1;
                if (to_read > 1024) to_read = 1024;
                int n = net_hal_recv_some(sock, head_buf + head_len, to_read, timeout_ms, &s_cover_abort, &net_err);
                if (n <= 0) break;
                head_len += (size_t)n;
                head_buf[head_len] = '\0';
                char *sep = strstr(head_buf, "\r\n\r\n");
                if (sep) { hdr_end = sep; sep_len = 4; break; }
                sep = strstr(head_buf, "\n\n");
                if (sep) { hdr_end = sep; sep_len = 2; break; }
            }

            if (hdr_end) break;

            close_cover_sock(sock);
            sock = -1;
            if (reused_ka && ka_try == 0 && s_worker_keep_running && !s_cover_abort) {
                reused_ka = false;
                continue;
            }
            if (!s_worker_keep_running || s_cover_abort) return;
            mark_url_failed(orig_url);
            return;
        }

        net_hal_sync_clock_from_headers(head_buf, hdr_end);

        int http_code = 0;
        sscanf(head_buf, "HTTP/%*s %d", &http_code);
        bool conn_close = header_has_connection_close(head_buf, hdr_end);

        bool has_cl = false;
        size_t content_length = 0;
        const char *cl_val = net_hal_find_header_ci(head_buf, hdr_end, "Content-Length");
        if (cl_val) {
            unsigned long long clen = strtoull(cl_val, NULL, 10);
            if (clen > MAX_COVER_SIZE) {
                net_hal_log("COVER", "[COVER ERROR] Content-Length (%llu) excede %d B", clen, MAX_COVER_SIZE);
                close_cover_sock(sock);
                mark_url_failed(orig_url);
                return;
            }
            content_length = (size_t)clen;
            has_cl = true;
        }

        if (http_code == 301 || http_code == 302 || http_code == 303 ||
            http_code == 307 || http_code == 308) {
            char next_host[256];
            uint16_t next_port = cur_port;
            bool next_tls = cur_tls;
            char next_path[2048];
            bool ok = net_hal_parse_redirect_location(head_buf, hdr_end, cur_host, cur_port, cur_tls,
                                                      next_host, sizeof(next_host),
                                                      &next_port, &next_tls,
                                                      next_path, sizeof(next_path));
            /* Keep socket only if redirect stays on same host with Content-Length: 0 and keep-alive */
            if (!conn_close && has_cl && content_length == 0 &&
                next_port == cur_port && next_tls == cur_tls && strcmp(next_host, cur_host) == 0) {
                s_ka_sock = sock;
                strncpy(s_ka_host, cur_host, sizeof(s_ka_host) - 1);
                s_ka_host[sizeof(s_ka_host) - 1] = '\0';
                s_ka_port = cur_port;
                s_ka_tls = cur_tls;
                s_ka_last_used_ms = net_hal_time_ms();
            } else {
                close_cover_sock(sock);
            }
            if (!ok || hop == COVER_MAX_REDIRECTS) {
                mark_url_failed(orig_url);
                return;
            }
            strncpy(cur_host, next_host, sizeof(cur_host) - 1);
            cur_host[sizeof(cur_host) - 1] = '\0';
            cur_port = next_port;
            cur_tls = next_tls;
            strncpy(cur_path, next_path, sizeof(cur_path) - 1);
            cur_path[sizeof(cur_path) - 1] = '\0';
            continue;
        }

        if (http_code != 200) {
            net_hal_log("COVER", "[COVER ERROR] HTTP %d (%s)", http_code, orig_url);
            close_cover_sock(sock);
            mark_url_failed(orig_url);
            return;
        }

        const char *body_start = hdr_end + sep_len;
        size_t initial_body = head_len - (size_t)(body_start - head_buf);
        if (initial_body > MAX_COVER_SIZE) {
            close_cover_sock(sock);
            mark_url_failed(orig_url);
            return;
        }
        img_size = 0;
        if (initial_body > 0) {
            size_t copy_n = (has_cl && initial_body > content_length) ? content_length : initial_body;
            memcpy(s_cover_dl_buf, body_start, copy_n);
            img_size = copy_n;
        }

        bool recv_error = false;
        bool overflowed = false;
        while (s_worker_keep_running && !s_cover_abort) {
            if (has_cl && img_size >= content_length) {
                break;
            }
            if (img_size >= MAX_COVER_SIZE) {
                uint8_t extra;
                int probe = net_hal_recv_some(sock, &extra, 1, 1000, &s_cover_abort, &net_err);
                if (probe > 0) overflowed = true;
                break;
            }
            size_t rem_cap = has_cl ? (content_length - img_size) : (MAX_COVER_SIZE - img_size);
            size_t to_read = (rem_cap > 16384u) ? 16384u : rem_cap;
            int n = net_hal_recv_some(sock, s_cover_dl_buf + img_size, to_read, timeout_ms, &s_cover_abort, &net_err);
            if (n > 0) {
                img_size += (size_t)n;
            } else if (n == 0) {
                conn_close = true;
                break;
            } else {
                recv_error = true;
                break;
            }
        }

        if (!recv_error && !overflowed && has_cl && img_size == content_length && !conn_close) {
            /* Keep TLS socket alive for subsequent cover downloads from the same CDN host */
            s_ka_sock = sock;
            strncpy(s_ka_host, cur_host, sizeof(s_ka_host) - 1);
            s_ka_host[sizeof(s_ka_host) - 1] = '\0';
            s_ka_port = cur_port;
            s_ka_tls = cur_tls;
            s_ka_last_used_ms = net_hal_time_ms();
        } else {
            close_cover_sock(sock);
        }

        if (!s_worker_keep_running || s_cover_abort) return;
        if (recv_error || overflowed || (has_cl && img_size < content_length)) {
            net_hal_log("COVER", "[COVER ERROR] Recepcion incompleta (%lu/%lu B, errno=%d)",
                        (unsigned long)img_size, (unsigned long)content_length, net_err);
            mark_url_failed(orig_url);
            return;
        }

        got_image = true;
        net_hal_log("COVER", "[COVER DL] %s (%lu KB, ka=%s)",
                    orig_url, (unsigned long)(img_size / 1024u), reused_ka ? "REUSED" : "NEW");
        break;
    }

    if (!got_image || img_size < 100) {
        mark_url_failed(orig_url);
        return;
    }

    uint8_t *rgba = NULL;
    int w = 0, h = 0;
    if (!decode_cover_image(s_cover_dl_buf, img_size, &rgba, &w, &h)) {
        mark_url_failed(orig_url);
        return;
    }

    uint8_t *resized = resize_rgba(rgba, w, h, COVER_RESIZE_W, COVER_RESIZE_H);
    free(rgba);
    if (!resized) {
        mark_url_failed(orig_url);
        return;
    }

    if (s_mutex_initialized) sysMutexLock(s_cover_mutex, 0);
    if (s_staged_count >= MAX_STAGED_COVERS) {
        if (s_staged_ring[s_staged_head].rgba) {
            free(s_staged_ring[s_staged_head].rgba);
            s_staged_ring[s_staged_head].rgba = NULL;
        }
        s_staged_ring[s_staged_head].url[0] = '\0';
        s_staged_head = (s_staged_head + 1) % MAX_STAGED_COVERS;
        s_staged_count--;
    }
    s_staged_ring[s_staged_tail].rgba = resized;
    strncpy(s_staged_ring[s_staged_tail].url, orig_url, sizeof(s_staged_ring[s_staged_tail].url) - 1);
    s_staged_ring[s_staged_tail].url[sizeof(s_staged_ring[s_staged_tail].url) - 1] = '\0';
    s_staged_tail = (s_staged_tail + 1) % MAX_STAGED_COVERS;
    s_staged_count++;
    s_active_url[0] = '\0';
    if (s_mutex_initialized) sysMutexUnlock(s_cover_mutex);
}

static void cover_art_worker(void *arg)
{
    (void)arg;
    net_hal_log("COVER", "[COVER WORKER] Hilo iniciado (PPU prio 1200, Keep-Alive TLS)");

    while (s_worker_keep_running) {
        char url[512];
        url[0] = '\0';

        if (s_mutex_initialized) sysMutexLock(s_cover_mutex, 0);
        while (s_worker_keep_running &&
               (s_pending_count == 0 || !net_hal_is_connected() || net_hal_is_menu_paused())) {
            /* Close idle Keep-Alive socket after 10s of queue inactivity or link/menu pause */
            if (s_ka_sock >= 0 &&
                (!net_hal_is_connected() || net_hal_is_menu_paused() ||
                 (net_hal_time_ms() - s_ka_last_used_ms) >= COVER_KA_IDLE_MS)) {
                sysMutexUnlock(s_cover_mutex);
                close_ka_sock();
                sysMutexLock(s_cover_mutex, 0);
                if (!s_worker_keep_running) break;
            }
            if (s_cond_initialized) {
                u64 timeout_us = (s_pending_count == 0 && s_ka_sock < 0) ? 0ULL : 500000ULL;
                sysCondWait(s_cover_cond, timeout_us);
            } else {
                sysMutexUnlock(s_cover_mutex);
                usleep(50000);
                sysMutexLock(s_cover_mutex, 0);
            }
        }

        if (!s_worker_keep_running) {
            if (s_mutex_initialized) sysMutexUnlock(s_cover_mutex);
            break;
        }

        if (s_pending_count > 0) {
            strncpy(url, s_pending_queue[s_pending_head], sizeof(url) - 1);
            url[sizeof(url) - 1] = '\0';
            s_pending_head = (s_pending_head + 1) % MAX_PENDING_COVERS;
            s_pending_count--;

            strncpy(s_active_url, url, sizeof(s_active_url) - 1);
            s_active_url[sizeof(s_active_url) - 1] = '\0';
        }
        if (s_mutex_initialized) sysMutexUnlock(s_cover_mutex);

        if (url[0] != '\0') {
            download_one_cover(url);
        }
    }

    close_ka_sock();
    net_hal_log("COVER", "[COVER WORKER] Hilo finalizado");
    sysThreadExit(0);
}

/* ── Public API ────────────────────────────────────────────────── */

void cover_art_init(void)
{
    if (!s_mutex_initialized) {
        sys_mutex_attr_t attr;
        sysMutexAttrInitialize(attr);
        if (sysMutexCreate(&s_cover_mutex, &attr) == 0)
            s_mutex_initialized = true;
    }
    if (s_mutex_initialized && !s_cond_initialized) {
        sys_cond_attr_t cattr;
        sysCondAttrInitialize(cattr);
        if (sysCondCreate(&s_cover_cond, s_cover_mutex, &cattr) == 0)
            s_cond_initialized = true;
    }

    memset(s_cache, 0, sizeof(s_cache));
    memset(s_pending_queue, 0, sizeof(s_pending_queue));
    memset(s_staged_ring, 0, sizeof(s_staged_ring));
    memset(s_failed_urls, 0, sizeof(s_failed_urls));
    s_pending_head = s_pending_tail = s_pending_count = 0;
    s_staged_head  = s_staged_tail  = s_staged_count  = 0;
    s_active_url[0] = '\0';
    s_active_sock = -1;
    s_ka_sock = -1;
    s_ka_host[0] = '\0';
    s_ka_port = 0;
    s_ka_tls = false;
    s_ka_last_used_ms = 0ULL;
    s_failed_next = 0;
    s_access_clock = 0;
    s_cover_mode = COVER_MODE_ORIGINAL;

    s_cover_abort = false;
    s_worker_keep_running = true;
    int ret = sysThreadCreate(&s_cover_thread_id, cover_art_worker, NULL, 1200,
                              0x20000, THREAD_JOINABLE, "mono_cover");
    if (ret == 0) {
        s_worker_thread_created = true;
    } else {
        s_worker_keep_running = false;
        s_worker_thread_created = false;
        net_hal_log("COVER", "[COVER ERROR] sysThreadCreate(mono_cover) fallo: %d", ret);
    }

    net_hal_log("COVER", "[COVER] Caché LRU inicializado (%d slots, staging=%d, Keep-Alive TLS)",
                MAX_COVER_CACHE, MAX_STAGED_COVERS);
}

void cover_art_shutdown(void)
{
    if (s_mutex_initialized) sysMutexLock(s_cover_mutex, 0);
    s_worker_keep_running = false;
    s_cover_abort = true;
    if (s_active_sock >= 0) {
        shutdown(s_active_sock, SHUT_RDWR);
    }
    if (s_cond_initialized) {
        sysCondBroadcast(s_cover_cond);
    }
    if (s_mutex_initialized) sysMutexUnlock(s_cover_mutex);

    if (s_worker_thread_created) {
        uint64_t exit_val = 0;
        sysThreadJoin(s_cover_thread_id, &exit_val);
        s_worker_thread_created = false;
    }

    close_ka_sock();

    if (s_mutex_initialized) sysMutexLock(s_cover_mutex, 0);
    for (int i = 0; i < MAX_STAGED_COVERS; i++) {
        if (s_staged_ring[i].rgba) {
            free(s_staged_ring[i].rgba);
            s_staged_ring[i].rgba = NULL;
        }
        s_staged_ring[i].url[0] = '\0';
    }
    s_staged_head = s_staged_tail = s_staged_count = 0;
    if (s_mutex_initialized) sysMutexUnlock(s_cover_mutex);

    cover_art_clear_all();

    if (s_cond_initialized) {
        sysCondDestroy(s_cover_cond);
        s_cond_initialized = false;
    }
    if (s_mutex_initialized) {
        sysMutexDestroy(s_cover_mutex);
        s_mutex_initialized = false;
    }
    net_hal_log("COVER", "[COVER] Caché LRU detenido");
}

CoverArtMode cover_art_get_mode(void) { return COVER_MODE_ORIGINAL; }

void cover_art_set_mode(CoverArtMode mode)
{
    (void)mode;
    if (s_mutex_initialized) sysMutexLock(s_cover_mutex, 0);
    s_cover_mode = COVER_MODE_ORIGINAL;
    if (s_mutex_initialized) sysMutexUnlock(s_cover_mutex);
}

bool cover_art_load(const char *url, CoverArtMode mode)
{
    if (!url || url[0] == '\0') return false;

    if (s_mutex_initialized) sysMutexLock(s_cover_mutex, 0);

    int slot = cache_find_slot(url);
    if (slot >= 0 && s_cache[slot].ready) {
        s_cache[slot].last_access = ++s_access_clock;
        s_cover_mode = mode;
        if (s_mutex_initialized) sysMutexUnlock(s_cover_mutex);
        return true;
    }

    if (is_url_staged_locked(url)) {
        if (s_mutex_initialized) sysMutexUnlock(s_cover_mutex);
        return true;
    }

    if (is_url_failed_locked(url)) {
        if (s_mutex_initialized) sysMutexUnlock(s_cover_mutex);
        return false;
    }

    if (s_active_url[0] && strcmp(s_active_url, url) == 0) {
        if (s_mutex_initialized) sysMutexUnlock(s_cover_mutex);
        return false;
    }

    for (int i = 0; i < s_pending_count; i++) {
        int idx = (s_pending_head + i) % MAX_PENDING_COVERS;
        if (strcmp(s_pending_queue[idx], url) == 0) {
            if (s_mutex_initialized) sysMutexUnlock(s_cover_mutex);
            return false;
        }
    }

    if (s_pending_count >= MAX_PENDING_COVERS) {
        s_pending_head = (s_pending_head + 1) % MAX_PENDING_COVERS;
        s_pending_count--;
    }
    strncpy(s_pending_queue[s_pending_tail], url, 511);
    s_pending_queue[s_pending_tail][511] = '\0';
    s_pending_tail = (s_pending_tail + 1) % MAX_PENDING_COVERS;
    s_pending_count++;

    if (s_cond_initialized) sysCondSignal(s_cover_cond);
    if (s_mutex_initialized) sysMutexUnlock(s_cover_mutex);
    return true;
}

void cover_art_process_uploads(void)
{
    uint8_t *rgba = NULL;
    char url[512];
    url[0] = '\0';

    if (s_mutex_initialized) sysMutexLock(s_cover_mutex, 0);
    if (s_staged_count > 0) {
        rgba = s_staged_ring[s_staged_head].rgba;
        s_staged_ring[s_staged_head].rgba = NULL;
        strncpy(url, s_staged_ring[s_staged_head].url, sizeof(url) - 1);
        url[sizeof(url) - 1] = '\0';
        s_staged_ring[s_staged_head].url[0] = '\0';
        s_staged_head = (s_staged_head + 1) % MAX_STAGED_COVERS;
        s_staged_count--;
    }
    if (s_mutex_initialized) sysMutexUnlock(s_cover_mutex);

    if (!rgba) return;

    GfxTexture tmp_tex;
    memset(&tmp_tex, 0, sizeof(tmp_tex));
    bool uploaded = upload_texture(&tmp_tex, rgba, COVER_RESIZE_W, COVER_RESIZE_H);

    if (s_mutex_initialized) sysMutexLock(s_cover_mutex, 0);
    int slot = cache_find_slot(url);
    if (slot < 0) slot = cache_lru_victim();
    if (slot >= 0) {
        cache_free_entry(slot);
        strncpy(s_cache[slot].url, url, sizeof(s_cache[slot].url) - 1);
        s_cache[slot].url[sizeof(s_cache[slot].url) - 1] = '\0';
        s_cache[slot].width = COVER_RESIZE_W;
        s_cache[slot].height = COVER_RESIZE_H;
        s_cache[slot].last_access = ++s_access_clock;
        if (uploaded) {
            s_cache[slot].tex_og = tmp_tex;
            s_cache[slot].has_og = true;
            s_cache[slot].ready = true;
        }
    } else if (uploaded) {
        gfx_free_texture(&tmp_tex);
    }
    if (s_mutex_initialized) sysMutexUnlock(s_cover_mutex);
    free(rgba);
}

bool cover_art_get_texture(const char *url, GfxTexture *out)
{
    if (!url || !out) return false;

    if (s_mutex_initialized) sysMutexLock(s_cover_mutex, 0);
    int slot = cache_find_slot(url);
    if (slot >= 0 && s_cache[slot].ready && s_cache[slot].has_og && s_cache[slot].tex_og.uploaded) {
        s_cache[slot].last_access = ++s_access_clock;
        *out = s_cache[slot].tex_og;
        if (s_mutex_initialized) sysMutexUnlock(s_cover_mutex);
        return true;
    }
    if (s_mutex_initialized) sysMutexUnlock(s_cover_mutex);
    return false;
}

void cover_art_clear(const char *url)
{
    if (!url || url[0] == '\0') { cover_art_clear_all(); return; }
    if (s_mutex_initialized) sysMutexLock(s_cover_mutex, 0);
    int slot = cache_find_slot(url);
    if (slot >= 0) cache_free_entry(slot);
    if (s_mutex_initialized) sysMutexUnlock(s_cover_mutex);
}

void cover_art_clear_all(void)
{
    if (s_mutex_initialized) sysMutexLock(s_cover_mutex, 0);
    for (int i = 0; i < MAX_COVER_CACHE; i++) {
        if (s_cache[i].ready) cache_free_entry(i);
    }
    s_access_clock = 0;
    if (s_mutex_initialized) sysMutexUnlock(s_cover_mutex);
}

bool cover_art_is_cached(const char *url)
{
    if (!url) return false;
    bool result = false;
    if (s_mutex_initialized) sysMutexLock(s_cover_mutex, 0);
    int slot = cache_find_slot(url);
    if (slot >= 0 && s_cache[slot].ready) result = true;
    if (s_mutex_initialized) sysMutexUnlock(s_cover_mutex);
    return result;
}
