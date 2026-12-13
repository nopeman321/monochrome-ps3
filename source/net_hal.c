/*
 * Monochrome PS3 - Unified Network Hardware Abstraction Layer (PSL1GHT v2)
 * Hardened: mutex-safe async ring logger, BearSSL TLS 1.2 with per-host session
 * resumption, RFC 7231 HTTP Date RTC synchronization, shared redirect/header
 * parsing, non-blocking poll() slices, and reentrant IPv4 formatting.
 */

#include <ppu-lv2.h>
#include <lv2/system.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <time.h>
#include <sys/time.h>
#include <sys/stat.h>

#include <sysmodule/sysmodule.h>
#include <sys/mutex.h>
#include <sys/thread.h>
#include <net/net.h>
#include <net/netctl.h>
#include <net/netdb.h>
#include <net/poll.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>

#include "bearssl.h"
#include "ca_trust_anchors.h"
#include "net_hal.h"
#include "platform.h"

#ifndef ECANCELED
#define ECANCELED EINTR
#endif
#ifndef ENETDOWN
#define ENETDOWN EIO
#endif
#ifndef ETIMEDOUT
#define ETIMEDOUT EAGAIN
#endif

#define NET_HAL_LOG_PATH         "/dev_hdd0/tmp/mono_stage6.log"
#define NET_HAL_LOG_OLD_PATH     "/dev_hdd0/tmp/mono_stage6.log.old"
#define NET_HAL_LOG_MAX_BYTES    (2u * 1024u * 1024u)
#define NET_HAL_SLICE_MS         250
#define NET_HAL_DNS_TTL_MS       60000ULL
#define NET_HAL_DNS_CACHE_SZ     8
#define NET_HAL_POLL_MS          200ULL
#define NET_HAL_MAX_TLS_SLOTS    6
#define NET_HAL_TLS_SESS_CACHE   8
#define NET_HAL_TLS_SESS_TTL_MS  300000ULL /* 5 minutes */

typedef struct {
    bool           valid;
    char           host[128];
    struct in_addr addr;
    uint64_t       expires_ms;
} DnsCacheEntry;

typedef struct {
    bool                      valid;
    char                      host[128];
    uint16_t                  port;
    uint64_t                  expires_ms;
    br_ssl_session_parameters params;
} TlsSessionEntry;

typedef struct {
    bool                    in_use;
    int                     sock;
    br_ssl_client_context   sc;
    br_x509_minimal_context xc;
    br_sslio_context        ioc;
    unsigned char           iobuf[BR_SSL_BUFSIZE_BIDI];
    uint64_t                io_deadline_ms;
    volatile bool          *io_abort_flag;
    int                     last_io_errno;
    bool                    tcp_eof;
} NetTlsSlot;

/* ── Global state ── */
static sys_mutex_t s_state_mutex;
static bool        s_state_mutex_inited = false;
static sys_mutex_t s_dns_mutex;
static bool        s_dns_mutex_inited = false;
static sys_mutex_t s_log_mutex;
static bool        s_log_mutex_inited = false;
static sys_mutex_t s_tls_mutex;
static bool        s_tls_mutex_inited = false;

static NetTlsSlot      s_tls_slots[NET_HAL_MAX_TLS_SLOTS];
static TlsSessionEntry s_tls_sess_cache[NET_HAL_TLS_SESS_CACHE];

static int           s_init_refcount = 0;
static bool          s_mod_net_loaded = false;
static bool          s_mod_netctl_loaded = false;
static bool          s_net_inited = false;
static bool          s_netctl_inited = false;
static volatile bool s_menu_paused = false;
static uint64_t      s_last_poll_ms = 0;

/* Dynamic UTC clock synchronization (protects PS3s with dead CMOS batteries) */
static volatile int64_t  s_rtc_offset_sec = 0;
static volatile bool     s_rtc_synced = false;

static NetHalTelemetry s_telemetry;
static DnsCacheEntry   s_dns_cache[NET_HAL_DNS_CACHE_SZ];

/* ── Unified async ring logger state (protected by s_log_mutex) ── */
#define LOG_RING_CAP (64u * 1024u)
static char              s_log_ring[LOG_RING_CAP];
static volatile uint32_t s_log_ring_w = 0;
static volatile uint32_t s_log_ring_r = 0;
static sys_ppu_thread_t  s_log_thread_id;
static bool              s_log_thread_created = false;
static volatile bool     s_log_thread_running = false;
static FILE             *s_log_fp = NULL;
static char              s_log_io_buf[4096];
static size_t            s_log_bytes = 0;

static void format_ipv4(struct in_addr addr, char *out, size_t out_sz)
{
    uint32_t ip = ntohl(addr.s_addr);
    snprintf(out, out_sz, "%u.%u.%u.%u",
             (unsigned)((ip >> 24) & 0xFFu),
             (unsigned)((ip >> 16) & 0xFFu),
             (unsigned)((ip >>  8) & 0xFFu),
             (unsigned)(ip & 0xFFu));
}

static void init_mutex(sys_mutex_t *m, bool *inited_flag)
{
    if (*inited_flag) return;
    sys_mutex_attr_t attr;
    sysMutexAttrInitialize(attr);
    attr.attr_protocol = SYS_MUTEX_PROTOCOL_FIFO;
    int rc = sysMutexCreate(m, &attr);
    if (rc == 0) {
        *inited_flag = true;
    }
}

static int read_net_errno(void)
{
    if (errno != 0) return errno;
#ifdef net_errno
    return net_errno;
#else
    return 0;
#endif
}

static int read_h_errno(void)
{
#ifdef net_h_errno
    int he = net_h_errno;
    if (he != 0) return he;
#endif
    return h_errno;
}

static void invalidate_dns_cache_locked(void)
{
    memset(s_dns_cache, 0, sizeof(s_dns_cache));
}

static NetHalState map_netctl_state(s32 ctl_state)
{
    if (ctl_state == NET_CTL_STATE_IPObtained) {
        return NET_HAL_IP_OBTAINED;
    }
    if (ctl_state == 1 || ctl_state == 2) {
        return NET_HAL_CONNECTING;
    }
    return NET_HAL_DISCONNECTED;
}

static NetHalState refresh_link_state_locked(bool force)
{
    if (!s_netctl_inited) {
        return s_telemetry.state;
    }

    uint64_t now = net_hal_time_ms();
    if (!force && s_last_poll_ms != 0 && (now - s_last_poll_ms) < NET_HAL_POLL_MS) {
        return s_telemetry.state;
    }
    s_last_poll_ms = now;

    s32 ctl_state = 0;
    s32 rc = netCtlGetState(&ctl_state);
    NetHalState prev = s_telemetry.state;
    NetHalState next = (rc == 0) ? map_netctl_state(ctl_state) : NET_HAL_ERROR;
    s_telemetry.state = next;

    if (next == NET_HAL_IP_OBTAINED) {
        union net_ctl_info info;
        memset(&info, 0, sizeof(info));
        if (netCtlGetInfo(NET_CTL_INFO_IP_ADDRESS, &info) == 0 && info.ip_address[0] != '\0') {
            snprintf(s_telemetry.ip_str, sizeof(s_telemetry.ip_str), "%s", info.ip_address);
        } else if (s_telemetry.ip_str[0] == '\0') {
            snprintf(s_telemetry.ip_str, sizeof(s_telemetry.ip_str), "IP Obtained");
        }
    } else if (next != NET_HAL_IP_OBTAINED) {
        s_telemetry.ip_str[0] = '\0';
    }

    if (prev == NET_HAL_IP_OBTAINED && next != NET_HAL_IP_OBTAINED) {
        if (s_dns_mutex_inited) {
            sysMutexLock(s_dns_mutex, 0);
            invalidate_dns_cache_locked();
            sysMutexUnlock(s_dns_mutex);
        }
        if (s_tls_mutex_inited) {
            sysMutexLock(s_tls_mutex, 0);
            memset(s_tls_sess_cache, 0, sizeof(s_tls_sess_cache));
            sysMutexUnlock(s_tls_mutex);
        }
    }
    if (!force && next != prev) {
        net_hal_log("NET_HAL", "Link state changed: %d -> %d (rc=%d, ctl=%d)",
                    (int)prev, (int)next, (int)rc, (int)ctl_state);
    }
    return next;
}

static int set_socket_nonblocking(int sock)
{
    int nb = 1;
#ifdef SO_NBIO
    if (setsockopt(sock, SOL_SOCKET, SO_NBIO, &nb, sizeof(nb)) == 0) {
        return 0;
    }
#endif
#ifdef O_NONBLOCK
    {
        int flags = fcntl(sock, F_GETFL, 0);
        if (flags >= 0 && fcntl(sock, F_SETFL, flags | O_NONBLOCK) == 0) {
            return 0;
        }
    }
#endif
    (void)nb;
    return -1;
}

/* ── Clock & HTTP Date Parsing (Howard Hinnant civil -> epoch) ── */

static int64_t days_from_civil(int64_t y, unsigned m, unsigned d)
{
    y -= (m <= 2);
    int64_t era = (y >= 0 ? y : y - 399) / 400;
    unsigned yoe = (unsigned)(y - era * 400);
    unsigned doy = (153u * (m + (m > 2 ? (unsigned)-3 : 9u)) + 2u) / 5u + d - 1u;
    unsigned doe = yoe * 365u + yoe / 4u - yoe / 100u + doy;
    return era * 146097LL + (int64_t)doe - 719468LL;
}

static int parse_month_3(const char *m)
{
    static const char *const k_months[12] = {
        "Jan", "Feb", "Mar", "Apr", "May", "Jun",
        "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"
    };
    for (int i = 0; i < 12; i++) {
        if (strncasecmp(m, k_months[i], 3) == 0) return i + 1;
    }
    return 0;
}

static time_t compile_date_fallback_epoch(void)
{
    /* __DATE__ is "Mmm DD YYYY" */
    char mon_str[4] = {0};
    int day = 1, year = 2026;
    if (sscanf(__DATE__, "%3s %d %d", mon_str, &day, &year) == 3) {
        int m = parse_month_3(mon_str);
        if (m >= 1 && m <= 12 && day >= 1 && day <= 31 && year >= 2025) {
            return (time_t)(days_from_civil(year, (unsigned)m, (unsigned)day) * 86400LL + 43200LL);
        }
    }
    return (time_t)1797033600L;
}

static time_t get_effective_utc_time(void)
{
    time_t raw = time(NULL);
    if (s_rtc_synced) {
        int64_t adj = (int64_t)raw + s_rtc_offset_sec;
        if (adj > 1700000000LL) {
            return (time_t)adj;
        }
    }
    time_t build_floor = compile_date_fallback_epoch();
    if (raw < build_floor - 86400L * 30L) {
        return build_floor;
    }
    return raw;
}

void net_hal_sync_clock_from_headers(const char *headers, const char *hdr_end)
{
    if (!headers || !hdr_end) return;
    const char *val = net_hal_find_header_ci(headers, hdr_end, "Date");
    if (!val) return;

    /* Format: "Sat, 12 Dec 2026 15:15:00 GMT" */
    const char *comma = strchr(val, ',');
    if (!comma || comma >= hdr_end) return;
    const char *p = comma + 1;
    while (p < hdr_end && (*p == ' ' || *p == '\t')) p++;

    int day = 0, year = 0, hh = 0, mm = 0, ss = 0;
    char mon[4] = {0};
    if (sscanf(p, "%d %3s %d %d:%d:%d", &day, mon, &year, &hh, &mm, &ss) != 6) {
        return;
    }
    int m = parse_month_3(mon);
    if (m < 1 || m > 12 || day < 1 || day > 31 || year < 2025 || year > 2100 ||
        hh < 0 || hh > 23 || mm < 0 || mm > 59 || ss < 0 || ss > 60) {
        return;
    }

    int64_t srv_epoch = days_from_civil(year, (unsigned)m, (unsigned)day) * 86400LL
                      + (int64_t)hh * 3600LL + (int64_t)mm * 60LL + (int64_t)ss;
    int64_t local_now = (int64_t)time(NULL);
    int64_t diff = srv_epoch - local_now;

    /* Sync if console clock differs by more than 1 hour */
    if (diff > 3600LL || diff < -3600LL) {
        s_rtc_offset_sec = diff;
        s_rtc_synced = true;
    }
}

uint64_t net_hal_time_ms(void)
{
    return platform_get_monotonic_usec() / 1000ULL;
}

/* ── Unified Mutex-Safe Async Ring Logger ── */

static bool tag_needs_immediate_flush(const char *tag)
{
    if (!tag) return false;
    return (strstr(tag, "ERR") != NULL ||
            strstr(tag, "FATAL") != NULL ||
            strstr(tag, "WARN") != NULL ||
            strstr(tag, "EXIT") != NULL ||
            strstr(tag, "SHUTDOWN") != NULL ||
            strstr(tag, "CLEANUP") != NULL);
}

static void open_log_if_needed_locked(void)
{
    if (s_log_fp) return;

    struct stat st;
    if (stat(NET_HAL_LOG_PATH, &st) == 0) {
        if ((size_t)st.st_size >= NET_HAL_LOG_MAX_BYTES) {
            remove(NET_HAL_LOG_OLD_PATH);
            rename(NET_HAL_LOG_PATH, NET_HAL_LOG_OLD_PATH);
            s_log_bytes = 0;
        } else {
            s_log_bytes = (size_t)st.st_size;
        }
    } else {
        s_log_bytes = 0;
    }

    s_log_fp = fopen(NET_HAL_LOG_PATH, "a");
    if (s_log_fp) {
        setvbuf(s_log_fp, s_log_io_buf, _IOFBF, sizeof(s_log_io_buf));
    }
}

/* MUST be called with s_log_mutex held (when s_log_mutex_inited == true) */
static void flush_log_ring_to_disk_locked(void)
{
    uint32_t w = s_log_ring_w;
    uint32_t r = s_log_ring_r;
    if (w == r) return;

    open_log_if_needed_locked();
    if (!s_log_fp) {
        s_log_ring_r = w;
        return;
    }

    while (r != w) {
        uint32_t chunk = (w > r) ? (w - r) : (LOG_RING_CAP - r);
        size_t written = fwrite(s_log_ring + r, 1, chunk, s_log_fp);
        s_log_bytes += written;
        r = (r + chunk) % LOG_RING_CAP;
    }
    s_log_ring_r = r;
    fflush(s_log_fp);

    if (s_log_bytes >= NET_HAL_LOG_MAX_BYTES) {
        fclose(s_log_fp);
        s_log_fp = NULL;
        s_log_bytes = 0;
        remove(NET_HAL_LOG_OLD_PATH);
        rename(NET_HAL_LOG_PATH, NET_HAL_LOG_OLD_PATH);
    }
}

static void log_writer_thread_func(void *arg)
{
    (void)arg;
    while (s_log_thread_running) {
        if (s_log_mutex_inited) sysMutexLock(s_log_mutex, 0);
        flush_log_ring_to_disk_locked();
        if (s_log_mutex_inited) sysMutexUnlock(s_log_mutex);
        usleep(100000);
    }
    if (s_log_mutex_inited) sysMutexLock(s_log_mutex, 0);
    flush_log_ring_to_disk_locked();
    if (s_log_mutex_inited) sysMutexUnlock(s_log_mutex);
    sysThreadExit(0);
}

void net_hal_log(const char *tag, const char *fmt, ...)
{
    if (!fmt) return;

    char msg[896];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);

    char line[1024];
    unsigned long ts = (unsigned long)get_effective_utc_time();
    const char *safe_tag = (tag && tag[0]) ? tag : "LOG";
    int n = snprintf(line, sizeof(line), "[%lu][%s] %s\n", ts, safe_tag, msg);
    if (n <= 0) return;
    size_t write_len = ((size_t)n >= sizeof(line)) ? (sizeof(line) - 1) : (size_t)n;

    if (s_log_mutex_inited) {
        sysMutexLock(s_log_mutex, 0);
    }

    uint32_t w = s_log_ring_w;
    uint32_t r = s_log_ring_r;
    uint32_t used = (w >= r) ? (w - r) : (LOG_RING_CAP - (r - w));
    uint32_t free_sp = (LOG_RING_CAP - 1u) - used;
    if (write_len <= free_sp) {
        uint32_t contig = LOG_RING_CAP - w;
        if (write_len <= contig) {
            memcpy(s_log_ring + w, line, write_len);
        } else {
            memcpy(s_log_ring + w, line, contig);
            memcpy(s_log_ring, line + contig, write_len - contig);
        }
        s_log_ring_w = (w + (uint32_t)write_len) % LOG_RING_CAP;
    }

    if (tag_needs_immediate_flush(safe_tag)) {
        flush_log_ring_to_disk_locked();
    }

    if (s_log_mutex_inited) {
        sysMutexUnlock(s_log_mutex);
    }
}

/* ── Shared HTTP Header & Redirect Parsing ── */

const char *net_hal_find_header_ci(const char *headers, const char *hdr_end, const char *name)
{
    if (!headers || !hdr_end || !name || !name[0]) return NULL;
    size_t name_len = strlen(name);
    const char *line = headers;
    while (line < hdr_end) {
        const char *eol = strchr(line, '\n');
        if (!eol || eol > hdr_end) eol = hdr_end;

        if ((size_t)(eol - line) > name_len &&
            strncasecmp(line, name, name_len) == 0 &&
            line[name_len] == ':') {
            const char *val = line + name_len + 1;
            while (val < eol && (*val == ' ' || *val == '\t')) val++;
            return val;
        }
        if (eol >= hdr_end) break;
        line = eol + 1;
    }
    return NULL;
}

bool net_hal_parse_redirect_location(const char *headers, const char *hdr_end,
                                     const char *cur_host, uint16_t cur_port, bool cur_tls,
                                     char *out_host, size_t out_host_sz,
                                     uint16_t *out_port, bool *out_tls,
                                     char *out_path, size_t out_path_sz)
{
    if (!headers || !hdr_end || !out_host || out_host_sz == 0 ||
        !out_port || !out_tls || !out_path || out_path_sz == 0) {
        return false;
    }

    const char *val = net_hal_find_header_ci(headers, hdr_end, "Location");
    if (!val) return false;

    const char *eol = strchr(val, '\n');
    if (!eol || eol > hdr_end) eol = hdr_end;
    while (eol > val && (eol[-1] == '\r' || eol[-1] == ' ' || eol[-1] == '\t')) {
        eol--;
    }

    size_t len = (size_t)(eol - val);
    if (len == 0 || len >= 2048) return false;

    char loc[2048];
    memcpy(loc, val, len);
    loc[len] = '\0';

    /* Reject control characters or whitespace inside Location URL */
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)loc[i];
        if (c <= 0x20 || c == 0x7F) return false;
    }

    /* Protocol-relative URL: "//host/path" */
    if (len > 2 && loc[0] == '/' && loc[1] == '/') {
        const char *hp = loc + 2;
        const char *slash = strchr(hp, '/');
        const char *host_end = slash ? slash : (loc + len);
        const char *colon = NULL;
        for (const char *p = hp; p < host_end; p++) {
            if (*p == ':') { colon = p; break; }
        }
        size_t hlen = colon ? (size_t)(colon - hp) : (size_t)(host_end - hp);
        if (hlen == 0 || hlen >= out_host_sz) return false;
        memcpy(out_host, hp, hlen);
        out_host[hlen] = '\0';

        uint16_t port = cur_tls ? 443 : 80;
        if (colon) {
            unsigned long pval = 0;
            const char *pp = colon + 1;
            if (pp >= host_end) return false;
            while (pp < host_end) {
                if (!isdigit((unsigned char)*pp)) return false;
                pval = pval * 10ul + (unsigned long)(*pp - '0');
                if (pval > 65535ul) return false;
                pp++;
            }
            if (pval == 0) return false;
            port = (uint16_t)pval;
        }
        *out_port = port;
        *out_tls = cur_tls;
        const char *pstr = slash ? slash : "/";
        if (strlen(pstr) >= out_path_sz) return false;
        strncpy(out_path, pstr, out_path_sz - 1);
        out_path[out_path_sz - 1] = '\0';
        return true;
    }

    /* Origin-relative path: "/path..." */
    if (loc[0] == '/') {
        if (!cur_host || strlen(cur_host) >= out_host_sz || len >= out_path_sz) return false;
        strncpy(out_host, cur_host, out_host_sz - 1);
        out_host[out_host_sz - 1] = '\0';
        *out_port = cur_port;
        *out_tls = cur_tls;
        memcpy(out_path, loc, len + 1);
        return true;
    }

    /* Absolute http:// or https:// URL */
    bool is_https = (strncasecmp(loc, "https://", 8) == 0);
    bool is_http  = (strncasecmp(loc, "http://", 7) == 0);
    if (is_https || is_http) {
        const char *hp = loc + (is_https ? 8 : 7);
        const char *slash = strchr(hp, '/');
        const char *qmark = strchr(hp, '?');
        const char *host_end = loc + len;
        if (slash && slash < host_end) host_end = slash;
        if (qmark && qmark < host_end) host_end = qmark;

        const char *colon = NULL;
        for (const char *p = hp; p < host_end; p++) {
            if (*p == ':') { colon = p; break; }
        }
        size_t hlen = colon ? (size_t)(colon - hp) : (size_t)(host_end - hp);
        if (hlen == 0 || hlen >= out_host_sz) return false;
        memcpy(out_host, hp, hlen);
        out_host[hlen] = '\0';

        uint16_t port = is_https ? 443 : 80;
        if (colon) {
            unsigned long pval = 0;
            const char *pp = colon + 1;
            if (pp >= host_end) return false;
            while (pp < host_end) {
                if (!isdigit((unsigned char)*pp)) return false;
                pval = pval * 10ul + (unsigned long)(*pp - '0');
                if (pval > 65535ul) return false;
                pp++;
            }
            if (pval == 0) return false;
            port = (uint16_t)pval;
        }
        *out_port = port;
        *out_tls = is_https;

        if (slash && slash == host_end) {
            if (strlen(slash) >= out_path_sz) return false;
            strncpy(out_path, slash, out_path_sz - 1);
            out_path[out_path_sz - 1] = '\0';
        } else if (qmark && qmark == host_end) {
            if (strlen(qmark) + 1u >= out_path_sz) return false;
            snprintf(out_path, out_path_sz, "/%s", qmark);
        } else {
            strncpy(out_path, "/", out_path_sz - 1);
            out_path[out_path_sz - 1] = '\0';
        }
        return true;
    }

    return false;
}

/* ── Lifecycle & Link State ── */

int net_hal_init(void)
{
    init_mutex(&s_log_mutex, &s_log_mutex_inited);
    init_mutex(&s_state_mutex, &s_state_mutex_inited);
    init_mutex(&s_dns_mutex, &s_dns_mutex_inited);
    init_mutex(&s_tls_mutex, &s_tls_mutex_inited);

    if (s_state_mutex_inited) {
        sysMutexLock(s_state_mutex, 0);
    }

    if (s_init_refcount > 0) {
        s_init_refcount++;
        refresh_link_state_locked(true);
        if (s_state_mutex_inited) {
            sysMutexUnlock(s_state_mutex);
        }
        return 0;
    }

    memset(&s_telemetry, 0, sizeof(s_telemetry));
    s_telemetry.state = NET_HAL_DISCONNECTED;
    s_last_poll_ms = 0;

    if (s_dns_mutex_inited) {
        sysMutexLock(s_dns_mutex, 0);
        invalidate_dns_cache_locked();
        sysMutexUnlock(s_dns_mutex);
    }

    if (s_tls_mutex_inited) {
        sysMutexLock(s_tls_mutex, 0);
        memset(s_tls_slots, 0, sizeof(s_tls_slots));
        memset(s_tls_sess_cache, 0, sizeof(s_tls_sess_cache));
        sysMutexUnlock(s_tls_mutex);
    }

    int rc = sysModuleLoad(SYSMODULE_NET);
    if (rc != 0) {
        s_telemetry.state = NET_HAL_ERROR;
        s_telemetry.last_net_errno = rc;
        if (s_state_mutex_inited) sysMutexUnlock(s_state_mutex);
        net_hal_log("NET_HAL ERR", "sysModuleLoad(SYSMODULE_NET) failed: 0x%x", rc);
        return -1;
    }
    s_mod_net_loaded = true;

    rc = sysModuleLoad(SYSMODULE_NETCTL);
    if (rc == 0) {
        s_mod_netctl_loaded = true;
    } else {
        net_hal_log("NET_HAL WARN", "sysModuleLoad(SYSMODULE_NETCTL) returned 0x%x", rc);
    }

    rc = netInitialize();
    if (rc < 0) {
        s_telemetry.state = NET_HAL_ERROR;
        s_telemetry.last_net_errno = rc;
        if (s_mod_netctl_loaded) { sysModuleUnload(SYSMODULE_NETCTL); s_mod_netctl_loaded = false; }
        if (s_mod_net_loaded) { sysModuleUnload(SYSMODULE_NET); s_mod_net_loaded = false; }
        if (s_state_mutex_inited) sysMutexUnlock(s_state_mutex);
        net_hal_log("NET_HAL ERR", "netInitialize() failed: %d", rc);
        return -1;
    }
    s_net_inited = true;

    rc = netCtlInit();
    if (rc < 0) {
        s_telemetry.state = NET_HAL_ERROR;
        s_telemetry.last_net_errno = rc;
        netDeinitialize();
        s_net_inited = false;
        if (s_mod_netctl_loaded) { sysModuleUnload(SYSMODULE_NETCTL); s_mod_netctl_loaded = false; }
        if (s_mod_net_loaded) { sysModuleUnload(SYSMODULE_NET); s_mod_net_loaded = false; }
        if (s_state_mutex_inited) sysMutexUnlock(s_state_mutex);
        net_hal_log("NET_HAL ERR", "netCtlInit() failed: %d", rc);
        return -1;
    }
    s_netctl_inited = true;

    if (!s_log_thread_created) {
        s_log_thread_running = true;
        if (sysThreadCreate(&s_log_thread_id, log_writer_thread_func, NULL, 1600,
                            0x10000, THREAD_JOINABLE, "mono_log") == 0) {
            s_log_thread_created = true;
        } else {
            s_log_thread_running = false;
        }
    }

    s_init_refcount = 1;
    NetHalState st = refresh_link_state_locked(true);

    if (s_state_mutex_inited) {
        sysMutexUnlock(s_state_mutex);
    }

    net_hal_log("NET_HAL", "Initialized (libnet + libnetctl), link state=%d", (int)st);
    return 0;
}

void net_hal_shutdown(void)
{
    if (s_state_mutex_inited) {
        sysMutexLock(s_state_mutex, 0);
    }

    if (s_init_refcount > 0) {
        s_init_refcount--;
        if (s_init_refcount > 0) {
            if (s_state_mutex_inited) sysMutexUnlock(s_state_mutex);
            return;
        }
    }

    if (s_state_mutex_inited) {
        sysMutexUnlock(s_state_mutex);
    }

    net_hal_log("NET_HAL CLEANUP", "Shutting down network HAL...");

    if (s_netctl_inited) {
        netCtlTerm();
        s_netctl_inited = false;
    }
    if (s_net_inited) {
        netDeinitialize();
        s_net_inited = false;
    }
    if (s_mod_netctl_loaded) {
        sysModuleUnload(SYSMODULE_NETCTL);
        s_mod_netctl_loaded = false;
    }
    if (s_mod_net_loaded) {
        sysModuleUnload(SYSMODULE_NET);
        s_mod_net_loaded = false;
    }

    if (s_log_thread_created) {
        s_log_thread_running = false;
        __asm__ volatile("lwsync" ::: "memory");
        uint64_t exit_val = 0;
        sysThreadJoin(s_log_thread_id, &exit_val);
        s_log_thread_created = false;
    }

    if (s_log_mutex_inited) {
        sysMutexLock(s_log_mutex, 0);
        flush_log_ring_to_disk_locked();
        if (s_log_fp) {
            fflush(s_log_fp);
            fclose(s_log_fp);
            s_log_fp = NULL;
        }
        s_log_mutex_inited = false;
        sysMutexUnlock(s_log_mutex);
        sysMutexDestroy(s_log_mutex);
    }

    if (s_dns_mutex_inited) {
        s_dns_mutex_inited = false;
        sysMutexDestroy(s_dns_mutex);
    }

    if (s_state_mutex_inited) {
        s_state_mutex_inited = false;
        sysMutexDestroy(s_state_mutex);
    }

    if (s_tls_mutex_inited) {
        sysMutexLock(s_tls_mutex, 0);
        memset(s_tls_slots, 0, sizeof(s_tls_slots));
        memset(s_tls_sess_cache, 0, sizeof(s_tls_sess_cache));
        s_tls_mutex_inited = false;
        sysMutexUnlock(s_tls_mutex);
        sysMutexDestroy(s_tls_mutex);
    }
}

NetHalState net_hal_get_state(void)
{
    if (!s_state_mutex_inited) {
        return NET_HAL_DISCONNECTED;
    }
    sysMutexLock(s_state_mutex, 0);
    NetHalState st = refresh_link_state_locked(false);
    sysMutexUnlock(s_state_mutex);
    return st;
}

bool net_hal_is_connected(void)
{
    return (net_hal_get_state() == NET_HAL_IP_OBTAINED);
}

void net_hal_set_menu_paused(bool paused)
{
    s_menu_paused = paused;
}

bool net_hal_is_menu_paused(void)
{
    return s_menu_paused;
}

/* ── Thread-Safe DNS with 60s TTL Cache ── */

int net_hal_resolve(const char *host, struct in_addr *out_ip, int *out_h_errno)
{
    if (out_h_errno) *out_h_errno = 0;
    if (!host || !host[0] || !out_ip) {
        if (out_h_errno) *out_h_errno = NO_RECOVERY;
        return -1;
    }

    if (!net_hal_is_connected()) {
        if (out_h_errno) *out_h_errno = TRY_AGAIN;
        return -1;
    }

    /* Fast path for numeric IPv4 addresses */
    struct in_addr literal_addr;
    if (inet_aton(host, &literal_addr) != 0) {
        *out_ip = literal_addr;
        if (s_state_mutex_inited) {
            sysMutexLock(s_state_mutex, 0);
            snprintf(s_telemetry.last_dns_host, sizeof(s_telemetry.last_dns_host), "%s", host);
            format_ipv4(literal_addr, s_telemetry.last_dns_ip, sizeof(s_telemetry.last_dns_ip));
            s_telemetry.last_h_errno = 0;
            sysMutexUnlock(s_state_mutex);
        }
        return 0;
    }

    if (s_dns_mutex_inited) {
        sysMutexLock(s_dns_mutex, 0);
    }

    uint64_t now = net_hal_time_ms();
    int free_slot = -1;
    int oldest_slot = 0;
    uint64_t oldest_exp = UINT64_MAX;

    for (int i = 0; i < NET_HAL_DNS_CACHE_SZ; i++) {
        if (s_dns_cache[i].valid && now < s_dns_cache[i].expires_ms) {
            if (strcmp(s_dns_cache[i].host, host) == 0) {
                struct in_addr hit = s_dns_cache[i].addr;
                if (s_dns_mutex_inited) sysMutexUnlock(s_dns_mutex);

                char ip_buf[32];
                format_ipv4(hit, ip_buf, sizeof(ip_buf));
                *out_ip = hit;
                if (s_state_mutex_inited) {
                    sysMutexLock(s_state_mutex, 0);
                    snprintf(s_telemetry.last_dns_host, sizeof(s_telemetry.last_dns_host), "%s", host);
                    snprintf(s_telemetry.last_dns_ip, sizeof(s_telemetry.last_dns_ip), "%s", ip_buf);
                    s_telemetry.last_h_errno = 0;
                    sysMutexUnlock(s_state_mutex);
                }
                return 0;
            }
            if (s_dns_cache[i].expires_ms < oldest_exp) {
                oldest_exp = s_dns_cache[i].expires_ms;
                oldest_slot = i;
            }
        } else if (free_slot < 0) {
            free_slot = i;
        }
    }

    errno = 0;
    struct hostent *he = gethostbyname(host);
    if (!he || !he->h_addr_list || !he->h_addr_list[0]) {
        int herr = read_h_errno();
        if (herr == 0) herr = HOST_NOT_FOUND;
        if (s_dns_mutex_inited) sysMutexUnlock(s_dns_mutex);

        if (out_h_errno) *out_h_errno = herr;
        if (s_state_mutex_inited) {
            sysMutexLock(s_state_mutex, 0);
            snprintf(s_telemetry.last_dns_host, sizeof(s_telemetry.last_dns_host), "%s", host);
            s_telemetry.last_dns_ip[0] = '\0';
            s_telemetry.last_h_errno = herr;
            sysMutexUnlock(s_state_mutex);
        }
        net_hal_log("DNS ERR", "gethostbyname(%s) failed: h_errno=%d", host, herr);
        return -1;
    }

    struct in_addr resolved;
    memcpy(&resolved, he->h_addr_list[0], sizeof(struct in_addr));
    char ip_buf[32];
    format_ipv4(resolved, ip_buf, sizeof(ip_buf));

    int slot = (free_slot >= 0) ? free_slot : oldest_slot;
    s_dns_cache[slot].valid = true;
    snprintf(s_dns_cache[slot].host, sizeof(s_dns_cache[slot].host), "%s", host);
    s_dns_cache[slot].addr = resolved;
    s_dns_cache[slot].expires_ms = net_hal_time_ms() + NET_HAL_DNS_TTL_MS;

    if (s_dns_mutex_inited) {
        sysMutexUnlock(s_dns_mutex);
    }

    *out_ip = resolved;
    if (s_state_mutex_inited) {
        sysMutexLock(s_state_mutex, 0);
        snprintf(s_telemetry.last_dns_host, sizeof(s_telemetry.last_dns_host), "%s", host);
        snprintf(s_telemetry.last_dns_ip, sizeof(s_telemetry.last_dns_ip), "%s", ip_buf);
        s_telemetry.last_h_errno = 0;
        sysMutexUnlock(s_state_mutex);
    }
    return 0;
}

/* ── Non-blocking Socket & BearSSL TLS Operations ── */

static int raw_tcp_send_some(int sock, const void *buf, size_t len, uint64_t deadline_ms,
                             volatile bool *abort_flag, int *out_errno)
{
    if (out_errno) *out_errno = 0;
    if (len == 0) return 0;

    for (;;) {
        if (abort_flag && *abort_flag) {
            if (out_errno) *out_errno = ECANCELED;
            return -1;
        }
        if (!net_hal_is_connected()) {
            if (out_errno) *out_errno = ENETDOWN;
            return -1;
        }

        uint64_t now = net_hal_time_ms();
        if (now >= deadline_ms) {
            if (out_errno) *out_errno = ETIMEDOUT;
            return -1;
        }

        uint64_t rem = deadline_ms - now;
        int slice_ms = (rem > NET_HAL_SLICE_MS) ? NET_HAL_SLICE_MS : (int)rem;
        if (slice_ms < 1) slice_ms = 1;

        struct pollfd pfd;
        pfd.fd = sock;
        pfd.events = POLLOUT;
        pfd.revents = 0;

        errno = 0;
        int sret = poll(&pfd, 1, slice_ms);
        if (sret < 0) {
            int err = read_net_errno();
            if (err == EINTR) continue;
            if (out_errno) *out_errno = err;
            return -1;
        }
        if (sret == 0) {
            continue;
        }
        if (pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) {
            if (out_errno) *out_errno = EPIPE;
            return -1;
        }

        errno = 0;
        ssize_t n = send(sock, buf, len, 0);
        if (n > 0) {
            return (int)n;
        }
        if (n == 0) {
            if (out_errno) *out_errno = EPIPE;
            return -1;
        }
        int err = read_net_errno();
        if (err == EINTR || err == EAGAIN || err == EWOULDBLOCK) {
            continue;
        }
        if (out_errno) *out_errno = err;
        return -1;
    }
}

static int raw_tcp_recv_some(int sock, void *buf, size_t len, uint64_t deadline_ms,
                             volatile bool *abort_flag, int *out_errno)
{
    if (out_errno) *out_errno = 0;
    if (len == 0) return 0;

    for (;;) {
        if (abort_flag && *abort_flag) {
            if (out_errno) *out_errno = ECANCELED;
            return -1;
        }
        if (!net_hal_is_connected()) {
            if (out_errno) *out_errno = ENETDOWN;
            return -1;
        }

        uint64_t now = net_hal_time_ms();
        if (now >= deadline_ms) {
            if (out_errno) *out_errno = ETIMEDOUT;
            return -1;
        }

        uint64_t rem = deadline_ms - now;
        int slice_ms = (rem > NET_HAL_SLICE_MS) ? NET_HAL_SLICE_MS : (int)rem;
        if (slice_ms < 1) slice_ms = 1;

        struct pollfd pfd;
        pfd.fd = sock;
        pfd.events = POLLIN;
        pfd.revents = 0;

        errno = 0;
        int sret = poll(&pfd, 1, slice_ms);
        if (sret < 0) {
            int err = read_net_errno();
            if (err == EINTR) continue;
            if (out_errno) *out_errno = err;
            return -1;
        }
        if (sret == 0) {
            continue;
        }
        if (pfd.revents & POLLNVAL) {
            if (out_errno) *out_errno = EBADF;
            return -1;
        }

        for (;;) {
            if (abort_flag && *abort_flag) {
                if (out_errno) *out_errno = ECANCELED;
                return -1;
            }
            errno = 0;
            ssize_t n = recv(sock, buf, len, 0);
            if (n > 0) {
                return (int)n;
            }
            if (n == 0) {
                return 0;
            }
            int err = read_net_errno();
            if (err == EINTR) {
                continue;
            }
            if (err == EAGAIN || err == EWOULDBLOCK) {
                if (pfd.revents & POLLERR) {
                    if (out_errno) *out_errno = EIO;
                    return -1;
                }
                break;
            }
            if (out_errno) *out_errno = err;
            return -1;
        }
    }
}

/* ── TLS Slot & Session Resumption Cache ── */

static NetTlsSlot *tls_find_slot(int sock)
{
    if (sock < 0) return NULL;
    if (s_tls_mutex_inited) sysMutexLock(s_tls_mutex, 0);
    NetTlsSlot *found = NULL;
    for (int i = 0; i < NET_HAL_MAX_TLS_SLOTS; i++) {
        if (s_tls_slots[i].in_use && s_tls_slots[i].sock == sock) {
            found = &s_tls_slots[i];
            break;
        }
    }
    if (s_tls_mutex_inited) sysMutexUnlock(s_tls_mutex);
    return found;
}

static NetTlsSlot *tls_alloc_slot(int sock)
{
    if (sock < 0) return NULL;
    if (s_tls_mutex_inited) sysMutexLock(s_tls_mutex, 0);
    NetTlsSlot *alloc = NULL;
    for (int i = 0; i < NET_HAL_MAX_TLS_SLOTS; i++) {
        if (!s_tls_slots[i].in_use) {
            memset(&s_tls_slots[i], 0, sizeof(s_tls_slots[i]));
            s_tls_slots[i].in_use = true;
            s_tls_slots[i].sock = sock;
            alloc = &s_tls_slots[i];
            break;
        }
    }
    if (s_tls_mutex_inited) sysMutexUnlock(s_tls_mutex);
    return alloc;
}

static void tls_free_slot(int sock)
{
    if (sock < 0) return;
    if (s_tls_mutex_inited) sysMutexLock(s_tls_mutex, 0);
    for (int i = 0; i < NET_HAL_MAX_TLS_SLOTS; i++) {
        if (s_tls_slots[i].in_use && s_tls_slots[i].sock == sock) {
            s_tls_slots[i].in_use = false;
            s_tls_slots[i].sock = -1;
            break;
        }
    }
    if (s_tls_mutex_inited) sysMutexUnlock(s_tls_mutex);
}

static bool tls_session_lookup(const char *host, uint16_t port, br_ssl_session_parameters *out)
{
    if (!host || !out) return false;
    uint64_t now = net_hal_time_ms();
    bool hit = false;
    if (s_tls_mutex_inited) sysMutexLock(s_tls_mutex, 0);
    for (int i = 0; i < NET_HAL_TLS_SESS_CACHE; i++) {
        if (s_tls_sess_cache[i].valid &&
            now < s_tls_sess_cache[i].expires_ms &&
            s_tls_sess_cache[i].port == port &&
            strcmp(s_tls_sess_cache[i].host, host) == 0) {
            *out = s_tls_sess_cache[i].params;
            hit = true;
            break;
        }
    }
    if (s_tls_mutex_inited) sysMutexUnlock(s_tls_mutex);
    return hit;
}

static void tls_session_store(const char *host, uint16_t port, const br_ssl_session_parameters *params)
{
    if (!host || !params || params->session_id_len == 0) return;
    uint64_t now = net_hal_time_ms();
    if (s_tls_mutex_inited) sysMutexLock(s_tls_mutex, 0);
    int slot = -1;
    int oldest = 0;
    uint64_t oldest_exp = UINT64_MAX;
    for (int i = 0; i < NET_HAL_TLS_SESS_CACHE; i++) {
        if (s_tls_sess_cache[i].valid &&
            s_tls_sess_cache[i].port == port &&
            strcmp(s_tls_sess_cache[i].host, host) == 0) {
            slot = i;
            break;
        }
        if (!s_tls_sess_cache[i].valid || now >= s_tls_sess_cache[i].expires_ms) {
            if (slot < 0) slot = i;
        } else if (s_tls_sess_cache[i].expires_ms < oldest_exp) {
            oldest_exp = s_tls_sess_cache[i].expires_ms;
            oldest = i;
        }
    }
    if (slot < 0) slot = oldest;
    s_tls_sess_cache[slot].valid = true;
    snprintf(s_tls_sess_cache[slot].host, sizeof(s_tls_sess_cache[slot].host), "%s", host);
    s_tls_sess_cache[slot].port = port;
    s_tls_sess_cache[slot].expires_ms = now + NET_HAL_TLS_SESS_TTL_MS;
    s_tls_sess_cache[slot].params = *params;
    if (s_tls_mutex_inited) sysMutexUnlock(s_tls_mutex);
}

static void tls_session_invalidate(const char *host, uint16_t port)
{
    if (!host) return;
    if (s_tls_mutex_inited) sysMutexLock(s_tls_mutex, 0);
    for (int i = 0; i < NET_HAL_TLS_SESS_CACHE; i++) {
        if (s_tls_sess_cache[i].valid &&
            s_tls_sess_cache[i].port == port &&
            strcmp(s_tls_sess_cache[i].host, host) == 0) {
            s_tls_sess_cache[i].valid = false;
        }
    }
    if (s_tls_mutex_inited) sysMutexUnlock(s_tls_mutex);
}

/* One-shot plain HTTP HEAD on port 80 solely to obtain a fresh server Date header
 * if a PS3's dead CMOS battery causes BR_ERR_X509_EXPIRED (cert check stays strict!) */
static bool sync_clock_via_http_date_probe(const char *host, volatile bool *abort_flag)
{
    int sock = -1;
    int err = 0;
    if (net_hal_connect(host, 80, 4000, abort_flag, &sock, &err) != 0 || sock < 0) {
        return false;
    }
    char req[256];
    int rlen = snprintf(req, sizeof(req),
                        "HEAD / HTTP/1.0\r\nHost: %s\r\nConnection: close\r\n\r\n", host);
    if (rlen > 0 && net_hal_send_all(sock, req, (size_t)rlen, 4000, abort_flag, &err) == 0) {
        char buf[1024];
        size_t got = 0;
        while (got < sizeof(buf) - 1) {
            int n = net_hal_recv_some(sock, buf + got, sizeof(buf) - 1 - got, 4000, abort_flag, &err);
            if (n <= 0) break;
            got += (size_t)n;
            buf[got] = '\0';
            char *end = strstr(buf, "\r\n\r\n");
            if (end) {
                net_hal_sync_clock_from_headers(buf, end);
                break;
            }
        }
    }
    close(sock);
    return s_rtc_synced;
}

static int tls_low_read(void *ctx, unsigned char *buf, size_t len)
{
    NetTlsSlot *slot = (NetTlsSlot *)ctx;
    int err = 0;
    int n = raw_tcp_recv_some(slot->sock, buf, len, slot->io_deadline_ms,
                              slot->io_abort_flag, &err);
    if (n > 0) {
        return n;
    }
    if (n == 0) {
        slot->tcp_eof = true;
        slot->last_io_errno = 0;
        return -1;
    }
    slot->last_io_errno = err;
    return -1;
}

static int tls_low_write(void *ctx, const unsigned char *buf, size_t len)
{
    NetTlsSlot *slot = (NetTlsSlot *)ctx;
    int err = 0;
    int n = raw_tcp_send_some(slot->sock, buf, len, slot->io_deadline_ms,
                              slot->io_abort_flag, &err);
    if (n > 0) {
        return n;
    }
    slot->last_io_errno = (err != 0) ? err : EPIPE;
    return -1;
}

int net_hal_connect(const char *host, uint16_t port, int timeout_ms,
                    volatile bool *abort_flag, int *out_sock, int *out_errno)
{
    if (out_sock) *out_sock = -1;
    if (out_errno) *out_errno = 0;

    if (!host || !host[0] || port == 0 || !out_sock) {
        if (out_errno) *out_errno = EINVAL;
        return -1;
    }

    if (abort_flag && *abort_flag) {
        if (out_errno) *out_errno = ECANCELED;
        return -1;
    }

    if (!net_hal_is_connected()) {
        if (out_errno) *out_errno = ENETDOWN;
        return -1;
    }

    struct in_addr addr;
    int herr = 0;
    if (net_hal_resolve(host, &addr, &herr) != 0) {
        if (out_errno) *out_errno = EHOSTUNREACH;
        return -1;
    }

    errno = 0;
    int sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0) {
        int err = read_net_errno();
        if (out_errno) *out_errno = err;
        net_hal_log("NET ERR", "socket() failed: errno=%d", err);
        return -1;
    }

    set_socket_nonblocking(sock);

    struct sockaddr_in sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    sa.sin_addr = addr;

    if (timeout_ms <= 0) timeout_ms = 10000;
    uint64_t deadline = net_hal_time_ms() + (uint64_t)timeout_ms;

    errno = 0;
    int rc = connect(sock, (struct sockaddr *)&sa, sizeof(sa));
    if (rc < 0) {
        int err = read_net_errno();
        if (err != EINPROGRESS && err != EALREADY && err != EWOULDBLOCK) {
            close(sock);
            if (out_errno) *out_errno = err;
            return -1;
        }

        for (;;) {
            if (abort_flag && *abort_flag) {
                close(sock);
                if (out_errno) *out_errno = ECANCELED;
                return -1;
            }
            if (!net_hal_is_connected()) {
                close(sock);
                if (out_errno) *out_errno = ENETDOWN;
                return -1;
            }

            uint64_t now = net_hal_time_ms();
            if (now >= deadline) {
                close(sock);
                if (out_errno) *out_errno = ETIMEDOUT;
                return -1;
            }

            uint64_t rem = deadline - now;
            int slice_ms = (rem > NET_HAL_SLICE_MS) ? NET_HAL_SLICE_MS : (int)rem;
            if (slice_ms < 1) slice_ms = 1;

            struct pollfd pfd;
            pfd.fd = sock;
            pfd.events = POLLOUT;
            pfd.revents = 0;

            errno = 0;
            int sret = poll(&pfd, 1, slice_ms);
            if (sret < 0) {
                err = read_net_errno();
                if (err == EINTR) continue;
                close(sock);
                if (out_errno) *out_errno = err;
                return -1;
            }
            if (sret == 0) {
                continue;
            }

            int so_err = 0;
            socklen_t slen = sizeof(so_err);
            errno = 0;
            if (getsockopt(sock, SOL_SOCKET, SO_ERROR, &so_err, &slen) < 0) {
                so_err = read_net_errno();
            }
            if (so_err != 0 || (pfd.revents & (POLLERR | POLLNVAL))) {
                close(sock);
                if (out_errno) *out_errno = (so_err != 0) ? so_err : ECONNREFUSED;
                return -1;
            }
            break;
        }
    }

    /* Record local interface IP reentrantly */
    struct sockaddr_in local_sa;
    socklen_t lslen = sizeof(local_sa);
    if (getsockname(sock, (struct sockaddr *)&local_sa, &lslen) == 0 &&
        local_sa.sin_addr.s_addr != 0) {
        char local_ip[32];
        format_ipv4(local_sa.sin_addr, local_ip, sizeof(local_ip));
        if (s_state_mutex_inited) {
            sysMutexLock(s_state_mutex, 0);
            snprintf(s_telemetry.ip_str, sizeof(s_telemetry.ip_str), "%s", local_ip);
            sysMutexUnlock(s_state_mutex);
        }
    }

    *out_sock = sock;
    return 0;
}

static int connect_tls_once(const char *host, uint16_t port, int timeout_ms,
                            volatile bool *abort_flag, int *out_sock,
                            int *out_errno, int *out_ssl_err)
{
    if (out_sock) *out_sock = -1;
    if (out_errno) *out_errno = 0;
    if (out_ssl_err) *out_ssl_err = 0;

    int sock = -1;
    if (net_hal_connect(host, port, timeout_ms, abort_flag, &sock, out_errno) != 0 || sock < 0) {
        return -1;
    }

    NetTlsSlot *slot = tls_alloc_slot(sock);
    if (!slot) {
        close(sock);
        if (out_errno) *out_errno = ENOMEM;
        net_hal_log("TLS ERR", "No free TLS slots for %s:%u", host, (unsigned)port);
        return -1;
    }

    if (timeout_ms <= 0) timeout_ms = 10000;
    slot->io_deadline_ms = net_hal_time_ms() + (uint64_t)timeout_ms;
    slot->io_abort_flag = abort_flag;
    slot->last_io_errno = 0;
    slot->tcp_eof = false;

    size_t ta_count = 0;
    const br_x509_trust_anchor *tas = ca_get_trust_anchors(&ta_count);
    br_ssl_client_init_full(&slot->sc, &slot->xc, tas, ta_count);

    time_t now_sec = get_effective_utc_time();
    uint32_t days = (uint32_t)(now_sec / 86400L) + 719528u;
    uint32_t secs = (uint32_t)(now_sec % 86400L);
    br_x509_minimal_set_time(&slot->xc, days, secs);

    uint8_t seed[32];
    memset(seed, 0, sizeof(seed));
    sysGetRandomNumber(seed, sizeof(seed));
    uint64_t tb = platform_get_monotonic_usec();
    for (size_t i = 0; i < 8; i++) {
        seed[i] ^= (uint8_t)(tb >> (i * 8));
        seed[i + 8] ^= (uint8_t)((uintptr_t)slot >> (i * 8));
    }
    br_ssl_engine_inject_entropy(&slot->sc.eng, seed, sizeof(seed));
    br_ssl_engine_set_buffer(&slot->sc.eng, slot->iobuf, sizeof(slot->iobuf), 1);

    /* Attempt TLS 1.2 session resumption if cached for this host:port */
    br_ssl_session_parameters cached_sp;
    bool try_resume = tls_session_lookup(host, port, &cached_sp);
    if (try_resume) {
        br_ssl_engine_set_session_parameters(&slot->sc.eng, &cached_sp);
        br_ssl_client_reset(&slot->sc, host, 1);
    } else {
        br_ssl_client_reset(&slot->sc, host, 0);
    }

    br_sslio_init(&slot->ioc, &slot->sc.eng, tls_low_read, slot, tls_low_write, slot);

    if (br_sslio_flush(&slot->ioc) < 0) {
        int ssl_err = br_ssl_engine_last_error(&slot->sc.eng);
        int io_err = slot->last_io_errno;
        if (try_resume) {
            tls_session_invalidate(host, port);
        }
        tls_free_slot(sock);
        close(sock);
        if (out_ssl_err) *out_ssl_err = ssl_err;
        if (out_errno) *out_errno = (io_err != 0) ? io_err : EIO;
        return -1;
    }

    /* Cache negotiated session parameters for fast resumption on subsequent calls */
    br_ssl_session_parameters new_sp;
    br_ssl_engine_get_session_parameters(&slot->sc.eng, &new_sp);
    if (new_sp.session_id_len > 0) {
        tls_session_store(host, port, &new_sp);
    }

    *out_sock = sock;
    return 0;
}

int net_hal_connect_tls(const char *host, uint16_t port, int timeout_ms,
                        volatile bool *abort_flag, int *out_sock, int *out_errno)
{
    int ssl_err = 0;
    if (connect_tls_once(host, port, timeout_ms, abort_flag, out_sock, out_errno, &ssl_err) == 0) {
        return 0;
    }

    /* If X.509 date failed (e.g., dead PS3 CMOS battery), sync UTC clock via HTTP Date and retry once */
    if (ssl_err == BR_ERR_X509_EXPIRED && !s_rtc_synced && !(abort_flag && *abort_flag)) {
        net_hal_log("TLS WARN", "Cert date error on %s:%u (ssl_err=%d); syncing clock via HTTP Date...",
                    host, (unsigned)port, ssl_err);
        if (sync_clock_via_http_date_probe(host, abort_flag)) {
            net_hal_log("TLS", "Clock synced via HTTP Date (offset=%lld s); retrying TLS handshake",
                        (long long)s_rtc_offset_sec);
            int ssl_err2 = 0;
            if (connect_tls_once(host, port, timeout_ms, abort_flag, out_sock, out_errno, &ssl_err2) == 0) {
                return 0;
            }
            ssl_err = ssl_err2;
        }
    }

    net_hal_log("TLS ERR", "TLS handshake failed for %s:%u (ssl_err=%d, io_errno=%d)",
                host, (unsigned)port, ssl_err, out_errno ? *out_errno : 0);
    return -1;
}

void net_hal_close(int sock)
{
    if (sock < 0) return;
    tls_free_slot(sock);
    close(sock);
}

int net_hal_send_all(int sock, const void *buf, size_t len, int timeout_ms,
                     volatile bool *abort_flag, int *out_errno)
{
    if (out_errno) *out_errno = 0;
    if (sock < 0 || (!buf && len > 0)) {
        if (out_errno) *out_errno = EINVAL;
        return -1;
    }
    if (len == 0) return 0;

    if (timeout_ms <= 0) timeout_ms = 10000;
    uint64_t deadline = net_hal_time_ms() + (uint64_t)timeout_ms;

    NetTlsSlot *slot = tls_find_slot(sock);
    if (slot) {
        slot->io_deadline_ms = deadline;
        slot->io_abort_flag = abort_flag;
        slot->last_io_errno = 0;
        if (br_sslio_write_all(&slot->ioc, buf, len) < 0 ||
            br_sslio_flush(&slot->ioc) < 0) {
            int ssl_err = br_ssl_engine_last_error(&slot->sc.eng);
            int io_err = slot->last_io_errno;
            if (out_errno) *out_errno = (io_err != 0) ? io_err : EPIPE;
            net_hal_log("TLS ERR", "br_sslio_write_all failed (ssl_err=%d, io_errno=%d)",
                        ssl_err, io_err);
            return -1;
        }
        return 0;
    }

    const uint8_t *p = (const uint8_t *)buf;
    size_t sent_total = 0;

    while (sent_total < len) {
        int n = raw_tcp_send_some(sock, p + sent_total, len - sent_total,
                                  deadline, abort_flag, out_errno);
        if (n <= 0) {
            return -1;
        }
        sent_total += (size_t)n;
    }

    return 0;
}

int net_hal_recv_some(int sock, void *buf, size_t len, int timeout_ms,
                      volatile bool *abort_flag, int *out_errno)
{
    if (out_errno) *out_errno = 0;
    if (sock < 0 || (!buf && len > 0)) {
        if (out_errno) *out_errno = EINVAL;
        return -1;
    }
    if (len == 0) return 0;

    if (timeout_ms <= 0) timeout_ms = 10000;
    uint64_t deadline = net_hal_time_ms() + (uint64_t)timeout_ms;

    NetTlsSlot *slot = tls_find_slot(sock);
    if (slot) {
        slot->io_deadline_ms = deadline;
        slot->io_abort_flag = abort_flag;
        slot->last_io_errno = 0;
        slot->tcp_eof = false;

        int n = br_sslio_read(&slot->ioc, buf, len);
        if (n > 0) {
            return n;
        }
        unsigned st = br_ssl_engine_current_state(&slot->sc.eng);
        int ssl_err = br_ssl_engine_last_error(&slot->sc.eng);
        if ((st & BR_SSL_CLOSED) && ssl_err == BR_ERR_OK) {
            return 0;
        }
        /* Some HTTP/1.0-1.1 servers close TCP immediately after last body byte without close_notify */
        if (slot->tcp_eof && slot->last_io_errno == 0 && (ssl_err == BR_ERR_OK || ssl_err == BR_ERR_IO)) {
            return 0;
        }
        if (out_errno) {
            *out_errno = (slot->last_io_errno != 0) ? slot->last_io_errno : EIO;
        }
        if (ssl_err != BR_ERR_OK && slot->last_io_errno != ECANCELED) {
            net_hal_log("TLS ERR", "br_sslio_read failed (ssl_err=%d, io_errno=%d)",
                        ssl_err, slot->last_io_errno);
        }
        return -1;
    }

    return raw_tcp_recv_some(sock, buf, len, deadline, abort_flag, out_errno);
}

/* ── Sanitization & URL Encoding ── */

bool net_hal_validate_id(const char *id)
{
    if (!id || id[0] == '\0') return false;
    size_t len = 0;
    for (const unsigned char *p = (const unsigned char *)id; *p != '\0'; p++) {
        unsigned char c = *p;
        bool ok = ((c >= 'A' && c <= 'Z') ||
                   (c >= 'a' && c <= 'z') ||
                   (c >= '0' && c <= '9') ||
                   c == '_' || c == '-');
        if (!ok) return false;
        len++;
        if (len > 63) return false;
    }
    return (len >= 1 && len <= 63);
}

size_t net_hal_url_encode(const char *src, char *dst, size_t dst_sz)
{
    static const char hex[] = "0123456789ABCDEF";
    if (!dst || dst_sz == 0) return 0;
    dst[0] = '\0';
    if (!src) return 0;

    size_t out = 0;
    for (const unsigned char *p = (const unsigned char *)src; *p != '\0'; p++) {
        unsigned char c = *p;
        bool unreserved = ((c >= 'A' && c <= 'Z') ||
                           (c >= 'a' && c <= 'z') ||
                           (c >= '0' && c <= '9') ||
                           c == '-' || c == '.' || c == '_' || c == '~');
        if (unreserved) {
            if (out + 1 >= dst_sz) break;
            dst[out++] = (char)c;
        } else {
            if (out + 3 >= dst_sz) break;
            dst[out++] = '%';
            dst[out++] = hex[(c >> 4) & 0x0F];
            dst[out++] = hex[c & 0x0F];
        }
    }
    dst[out] = '\0';
    return out;
}

/* ── Telemetry ── */

void net_hal_record_api_telemetry(int http_code, int net_err, uint32_t latency_ms)
{
    if (!s_state_mutex_inited) return;
    sysMutexLock(s_state_mutex, 0);
    s_telemetry.last_http_code = http_code;
    s_telemetry.last_net_errno = net_err;
    s_telemetry.last_api_latency_ms = latency_ms;
    sysMutexUnlock(s_state_mutex);
}

void net_hal_record_stream_telemetry(uint32_t kbps, uint32_t reconnects, uint32_t underruns)
{
    if (!s_state_mutex_inited) return;
    sysMutexLock(s_state_mutex, 0);
    s_telemetry.stream_kbps = kbps;
    s_telemetry.reconnect_count = reconnects;
    s_telemetry.ring_underruns = underruns;
    sysMutexUnlock(s_state_mutex);
}

void net_hal_get_telemetry(NetHalTelemetry *out)
{
    if (!out) return;
    if (!s_state_mutex_inited) {
        memset(out, 0, sizeof(*out));
        return;
    }
    sysMutexLock(s_state_mutex, 0);
    refresh_link_state_locked(false);
    *out = s_telemetry;
    sysMutexUnlock(s_state_mutex);
}

bool net_hal_get_local_ip(char *out_ip, size_t out_sz)
{
    if (!out_ip || out_sz == 0) return false;
    out_ip[0] = '\0';

    if (s_netctl_inited) {
        union net_ctl_info info;
        memset(&info, 0, sizeof(info));
        if (netCtlGetInfo(NET_CTL_INFO_IP_ADDRESS, &info) == 0 &&
            info.ip_address[0] != '\0' && strchr(info.ip_address, '.') != NULL) {
            snprintf(out_ip, out_sz, "%s", info.ip_address);
            return true;
        }
    }

    if (s_state_mutex_inited) {
        sysMutexLock(s_state_mutex, 0);
        if (s_telemetry.ip_str[0] != '\0' && strchr(s_telemetry.ip_str, '.') != NULL) {
            snprintf(out_ip, out_sz, "%s", s_telemetry.ip_str);
            sysMutexUnlock(s_state_mutex);
            return true;
        }
        sysMutexUnlock(s_state_mutex);
    }

    return false;
}

int64_t net_hal_get_utc_time(void)
{
    return (int64_t)get_effective_utc_time();
}
