/*
 * Monochrome PS3 v3.0.0 - Session Activation Gate (QR Code + LAN HTTP Pairing Server)
 */

#include "session_pairing.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <sysutil/sysutil.h>

#include "monochrome.h"
#include "app_state.h"
#include "net_hal.h"
#include "platform.h"
#include "gfx_engine.h"
#include "ui_theme.h"
#include "ui_anim.h"
#include "ui_components.h"
#include "ui_i18n.h"
#include "ui_search.h"
#include "cover_art.h"
#include "cJSON.h"

#ifndef SO_REUSEADDR
#define SO_REUSEADDR 0x0004
#endif

#define PAIRING_PORT_BASE   8765
#define PAIRING_PORT_MAX    8770
#define PAIRING_MAX_CLIENTS 4
#define PAIRING_RX_BUF_SZ   4096
#define PAIRING_CLIENT_IDLE_MS 3000ULL

/* ── ISO/IEC 18004 QR Code Version 3-L (29x29) ──────────────────── */

static uint8_t qr_gf_mul(uint8_t a, uint8_t b)
{
    uint8_t r = 0;
    for (int i = 0; i < 8; i++) {
        if (b & 1u) r ^= a;
        uint8_t hi = (uint8_t)(a & 0x80u);
        a <<= 1;
        if (hi) a ^= 0x1Du;
        b >>= 1;
    }
    return r;
}

static void qr_rs_compute(const uint8_t *data, int data_len, uint8_t *ec, int ec_len)
{
    /* Compute generator polynomial of degree ec_len */
    uint8_t gen[32];
    memset(gen, 0, sizeof(gen));
    gen[0] = 1;
    uint8_t root = 1;
    for (int i = 0; i < ec_len; i++) {
        for (int j = i + 1; j >= 1; j--) {
            gen[j] = (uint8_t)(gen[j] ^ qr_gf_mul(gen[j - 1], root));
        }
        root = qr_gf_mul(root, 2);
    }

    memset(ec, 0, (size_t)ec_len);
    for (int i = 0; i < data_len; i++) {
        uint8_t factor = (uint8_t)(data[i] ^ ec[0]);
        memmove(ec, ec + 1, (size_t)(ec_len - 1));
        ec[ec_len - 1] = 0;
        for (int j = 0; j < ec_len; j++) {
            ec[j] = (uint8_t)(ec[j] ^ qr_gf_mul(gen[j + 1], factor));
        }
    }
}

static void qr_set_func(uint8_t mod[29][29], uint8_t is_func[29][29], int r, int c, uint8_t val)
{
    if (r < 0 || r >= 29 || c < 0 || c >= 29) return;
    mod[r][c] = val ? 1u : 0u;
    is_func[r][c] = 1u;
}

static void qr_place_finder(uint8_t mod[29][29], uint8_t is_func[29][29], int r0, int c0)
{
    for (int dr = -1; dr <= 7; dr++) {
        for (int dc = -1; dc <= 7; dc++) {
            int r = r0 + dr;
            int c = c0 + dc;
            if (r < 0 || r >= 29 || c < 0 || c >= 29) continue;
            bool dark = false;
            if (dr >= 0 && dr <= 6 && dc >= 0 && dc <= 6) {
                if (dr == 0 || dr == 6 || dc == 0 || dc == 6 ||
                    (dr >= 2 && dr <= 4 && dc >= 2 && dc <= 4)) {
                    dark = true;
                }
            }
            qr_set_func(mod, is_func, r, c, dark ? 1u : 0u);
        }
    }
}

static void qr_place_alignment(uint8_t mod[29][29], uint8_t is_func[29][29], int cr, int cc)
{
    for (int dr = -2; dr <= 2; dr++) {
        for (int dc = -2; dc <= 2; dc++) {
            bool dark = (abs(dr) == 2 || abs(dc) == 2 || (dr == 0 && dc == 0));
            qr_set_func(mod, is_func, cr + dr, cc + dc, dark ? 1u : 0u);
        }
    }
}

static void qr_write_format(uint8_t mod[29][29], int mask_idx)
{
    /* Standard ECC-L format strings (15 bits, MSB first: bit 14 .. bit 0) */
    static const uint16_t k_fmt_l[8] = {
        0x77C4, 0x72F3, 0x7DAA, 0x789D, 0x662F, 0x6318, 0x6C41, 0x6976
    };
    uint16_t fmt = k_fmt_l[mask_idx & 7];

    for (int i = 0; i < 15; i++) {
        uint8_t bit = (uint8_t)((fmt >> (14 - i)) & 1u);

        /* Copy 1: around top-left finder (bits 14..0) */
        if (i < 6) mod[8][i] = bit;
        else if (i < 8) mod[8][i + 1] = bit;
        else if (i == 8) mod[7][8] = bit;
        else mod[14 - i][8] = bit;

        /* Copy 2: bottom-left (bits 14..8) & top-right (bits 7..0) */
        if (i < 7) mod[28 - i][8] = bit;
        else mod[8][21 + (i - 7)] = bit;
    }
}

static int qr_mask_penalty(const uint8_t m[29][29])
{
    int penalty = 0;

    /* Rule 1: 5+ consecutive same-color modules in row or col */
    for (int r = 0; r < 29; r++) {
        int run = 1;
        for (int c = 1; c < 29; c++) {
            if (m[r][c] == m[r][c - 1]) {
                run++;
                if (run == 5) penalty += 3;
                else if (run > 5) penalty += 1;
            } else {
                run = 1;
            }
        }
    }
    for (int c = 0; c < 29; c++) {
        int run = 1;
        for (int r = 1; r < 29; r++) {
            if (m[r][c] == m[r - 1][c]) {
                run++;
                if (run == 5) penalty += 3;
                else if (run > 5) penalty += 1;
            } else {
                run = 1;
            }
        }
    }

    /* Rule 2: 2x2 same-color blocks */
    for (int r = 0; r < 28; r++) {
        for (int c = 0; c < 28; c++) {
            uint8_t v = m[r][c];
            if (v == m[r][c + 1] && v == m[r + 1][c] && v == m[r + 1][c + 1]) {
                penalty += 3;
            }
        }
    }

    /* Rule 3: 1:1:3:1:1 finder-like patterns */
    for (int r = 0; r < 29; r++) {
        for (int c = 0; c <= 29 - 11; c++) {
            if ((m[r][c] == 1 && m[r][c+1] == 0 && m[r][c+2] == 1 && m[r][c+3] == 1 && m[r][c+4] == 1 &&
                 m[r][c+5] == 0 && m[r][c+6] == 1 && m[r][c+7] == 0 && m[r][c+8] == 0 && m[r][c+9] == 0 && m[r][c+10] == 0) ||
                (m[r][c] == 0 && m[r][c+1] == 0 && m[r][c+2] == 0 && m[r][c+3] == 0 && m[r][c+4] == 1 &&
                 m[r][c+5] == 0 && m[r][c+6] == 1 && m[r][c+7] == 1 && m[r][c+8] == 1 && m[r][c+9] == 0 && m[r][c+10] == 1)) {
                penalty += 40;
            }
        }
    }
    for (int c = 0; c < 29; c++) {
        for (int r = 0; r <= 29 - 11; r++) {
            if ((m[r][c] == 1 && m[r+1][c] == 0 && m[r+2][c] == 1 && m[r+3][c] == 1 && m[r+4][c] == 1 &&
                 m[r+5][c] == 0 && m[r+6][c] == 1 && m[r+7][c] == 0 && m[r+8][c] == 0 && m[r+9][c] == 0 && m[r+10][c] == 0) ||
                (m[r][c] == 0 && m[r+1][c] == 0 && m[r+2][c] == 0 && m[r+3][c] == 0 && m[r+4][c] == 1 &&
                 m[r+5][c] == 0 && m[r+6][c] == 1 && m[r+7][c] == 1 && m[r+8][c] == 1 && m[r+9][c] == 0 && m[r+10][c] == 1)) {
                penalty += 40;
            }
        }
    }

    /* Rule 4: dark module balance */
    int dark = 0;
    for (int r = 0; r < 29; r++) {
        for (int c = 0; c < 29; c++) {
            dark += m[r][c];
        }
    }
    int total = 29 * 29;
    int k = abs(dark * 20 - total * 10) / total;
    penalty += k * 10;

    return penalty;
}

static bool qr_mask_cond(int mask_idx, int r, int c)
{
    switch (mask_idx) {
        case 0: return ((r + c) % 2) == 0;
        case 1: return (r % 2) == 0;
        case 2: return (c % 3) == 0;
        case 3: return ((r + c) % 3) == 0;
        case 4: return (((r / 2) + (c / 3)) % 2) == 0;
        case 5: return (((r * c) % 2) + ((r * c) % 3)) == 0;
        case 6: return ((((r * c) % 2) + ((r * c) % 3)) % 2) == 0;
        case 7: return ((((r + c) % 2) + ((r * c) % 3)) % 2) == 0;
        default: return false;
    }
}

bool session_pairing_qr_encode_v3l(const char *text, uint8_t out_modules[29][29])
{
    if (!text || !out_modules) return false;
    size_t len = strlen(text);
    if (len == 0 || len > 53) return false;

    /* 1. Build 55 data codewords (Byte mode: 0100, 8-bit length) */
    uint8_t codewords[70];
    memset(codewords, 0, sizeof(codewords));

    int bit_pos = 0;
    #define QR_PUSH_BITS(val, nbits) do { \
        for (int _b = (nbits) - 1; _b >= 0; _b--) { \
            if (((val) >> _b) & 1u) { \
                codewords[bit_pos >> 3] |= (uint8_t)(1u << (7 - (bit_pos & 7))); \
            } \
            bit_pos++; \
        } \
    } while (0)

    QR_PUSH_BITS(0x4u, 4); /* Byte mode */
    QR_PUSH_BITS((unsigned)len, 8);
    for (size_t i = 0; i < len; i++) {
        QR_PUSH_BITS((unsigned)(uint8_t)text[i], 8);
    }

    int rem_bits = 55 * 8 - bit_pos;
    int term = (rem_bits > 4) ? 4 : rem_bits;
    if (term > 0) bit_pos += term;
    while (bit_pos & 7) bit_pos++;

    int cw_idx = bit_pos >> 3;
    uint8_t pad[2] = { 0xEC, 0x11 };
    int p_i = 0;
    while (cw_idx < 55) {
        codewords[cw_idx++] = pad[p_i & 1];
        p_i++;
    }
    #undef QR_PUSH_BITS

    /* 2. Compute 15 RS error-correction codewords */
    qr_rs_compute(codewords, 55, codewords + 55, 15);

    /* 3. Place function patterns */
    uint8_t base[29][29];
    uint8_t is_func[29][29];
    memset(base, 0, sizeof(base));
    memset(is_func, 0, sizeof(is_func));

    qr_place_finder(base, is_func, 0, 0);
    qr_place_finder(base, is_func, 0, 22);
    qr_place_finder(base, is_func, 22, 0);
    qr_place_alignment(base, is_func, 22, 22);

    for (int i = 8; i <= 20; i++) {
        uint8_t t = (i % 2 == 0) ? 1u : 0u;
        qr_set_func(base, is_func, 6, i, t);
        qr_set_func(base, is_func, i, 6, t);
    }
    qr_set_func(base, is_func, 21, 8, 1u);

    /* Reserve format-info cells */
    for (int i = 0; i <= 8; i++) {
        if (i != 6) {
            is_func[8][i] = 1u;
            is_func[i][8] = 1u;
        }
    }
    for (int i = 21; i < 29; i++) {
        is_func[8][i] = 1u;
        is_func[i][8] = 1u;
    }

    /* 4. Place 560 data+EC bits in zigzag */
    int bit_idx = 0;
    bool upward = true;
    for (int right = 28; right >= 1; right -= 2) {
        if (right == 6) right = 5;
        for (int step = 0; step < 29; step++) {
            int r = upward ? (28 - step) : step;
            for (int dx = 0; dx < 2; dx++) {
                int c = right - dx;
                if (!is_func[r][c]) {
                    uint8_t b = 0;
                    if (bit_idx < 70 * 8) {
                        b = (uint8_t)((codewords[bit_idx >> 3] >> (7 - (bit_idx & 7))) & 1u);
                        bit_idx++;
                    }
                    base[r][c] = b;
                }
            }
        }
        upward = !upward;
    }

    /* 5. Evaluate all 8 masks and pick lowest penalty */
    int best_mask = 0;
    int best_pen = 0x7FFFFFFF;
    uint8_t cand[29][29];

    for (int m = 0; m < 8; m++) {
        memcpy(cand, base, sizeof(cand));
        for (int r = 0; r < 29; r++) {
            for (int c = 0; c < 29; c++) {
                if (!is_func[r][c] && qr_mask_cond(m, r, c)) {
                    cand[r][c] ^= 1u;
                }
            }
        }
        qr_write_format(cand, m);
        int pen = qr_mask_penalty(cand);
        if (pen < best_pen) {
            best_pen = pen;
            best_mask = m;
        }
    }

    memcpy(out_modules, base, sizeof(base));
    for (int r = 0; r < 29; r++) {
        for (int c = 0; c < 29; c++) {
            if (!is_func[r][c] && qr_mask_cond(best_mask, r, c)) {
                out_modules[r][c] ^= 1u;
            }
        }
    }
    qr_write_format(out_modules, best_mask);
    return true;
}

/* ── Token Extraction & Verification ────────────────────────────── */

static int hex_val(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static bool extract_session_token(const char *raw_in, char *out_token, size_t out_sz, int64_t *out_expires)
{
    if (!raw_in || !out_token || out_sz < 16) return false;
    out_token[0] = '\0';
    if (out_expires) *out_expires = 0;

    const char *p = raw_in;
    while (*p && isspace((unsigned char)*p)) p++;

    /* Case 1: JSON object {"session":"...","expires":12345} */
    if (*p == '{') {
        cJSON *root = cJSON_Parse(p);
        if (root) {
            cJSON *js = cJSON_GetObjectItemCaseSensitive(root, "session");
            cJSON *je = cJSON_GetObjectItemCaseSensitive(root, "expires");
            if (js && cJSON_IsString(js) && js->valuestring && js->valuestring[0]) {
                strncpy(out_token, js->valuestring, out_sz - 1);
                out_token[out_sz - 1] = '\0';
                if (out_expires && je && cJSON_IsNumber(je) && je->valuedouble > 0.0) {
                    *out_expires = (int64_t)je->valuedouble;
                }
                cJSON_Delete(root);
                goto validate;
            }
            cJSON_Delete(root);
        }
    }

    /* Case 2: Stream URL containing ?s= or &s= */
    {
        const char *q = strstr(p, "?s=");
        if (!q) q = strstr(p, "&s=");
        if (q) {
            q += 3;
            size_t o = 0;
            while (*q && *q != '&' && !isspace((unsigned char)*q) && o + 1 < out_sz) {
                if (*q == '%' && hex_val(q[1]) >= 0 && hex_val(q[2]) >= 0) {
                    out_token[o++] = (char)((hex_val(q[1]) << 4) | hex_val(q[2]));
                    q += 3;
                } else {
                    out_token[o++] = *q++;
                }
            }
            out_token[o] = '\0';
            goto validate;
        }
    }

    /* Case 3: Raw token string (strip whitespace and surrounding quotes) */
    {
        size_t len = strlen(p);
        while (len > 0 && isspace((unsigned char)p[len - 1])) len--;
        if (len >= 2 && ((p[0] == '"' && p[len - 1] == '"') || (p[0] == '\'' && p[len - 1] == '\''))) {
            p++;
            len -= 2;
        }
        if (len >= out_sz) len = out_sz - 1;
        memcpy(out_token, p, len);
        out_token[len] = '\0';
    }

validate:
    {
        size_t tlen = strlen(out_token);
        if (tlen < 8 || tlen > 510) {
            out_token[0] = '\0';
            return false;
        }
        for (size_t i = 0; i < tlen; i++) {
            unsigned char c = (unsigned char)out_token[i];
            if (c <= 0x20 || c >= 0x7F) {
                out_token[0] = '\0';
                return false;
            }
        }
        return true;
    }
}

int session_pairing_verify_token(const char *token)
{
    if (!token || !token[0]) return 0;
    if (!net_hal_is_connected()) return -1;

    const char *host = g_app_state.active_api_host[0] ? g_app_state.active_api_host : MONO_API_HOST;
    const char *base = g_app_state.active_api_host[0] ? g_app_state.active_api_base_path : MONO_API_BASE_PATH;

    char enc[768];
    if (net_hal_url_encode(token, enc, sizeof(enc)) == 0) return 0;

    volatile bool no_abort = false;
    int sock = -1;
    int net_err = 0;
    if (net_hal_connect_tls(host, MONO_API_PORT, 5000, &no_abort, &sock, &net_err) != 0 || sock < 0) {
        return -1;
    }

    char req[1280];
    int rlen = snprintf(req, sizeof(req),
                        "GET %s/track/165789655250108416?s=%s HTTP/1.1\r\n"
                        "Host: %s\r\n"
                        "Range: bytes=0-0\r\n"
                        "User-Agent: %s\r\n"
                        "Connection: close\r\n\r\n",
                        base, enc, host, APP_USER_AGENT);
    if (rlen <= 0 || (size_t)rlen >= sizeof(req) ||
        net_hal_send_all(sock, req, (size_t)rlen, 5000, &no_abort, &net_err) != 0) {
        net_hal_close(sock);
        return -1;
    }

    char head[1024];
    size_t hlen = 0;
    char *hdr_end = NULL;
    while (hlen < sizeof(head) - 1) {
        int n = net_hal_recv_some(sock, head + hlen, sizeof(head) - 1 - hlen, 5000, &no_abort, &net_err);
        if (n <= 0) break;
        hlen += (size_t)n;
        head[hlen] = '\0';
        hdr_end = strstr(head, "\r\n\r\n");
        if (hdr_end) break;
    }
    net_hal_close(sock);

    if (!hdr_end) return -1;
    net_hal_sync_clock_from_headers(head, hdr_end);

    int http_code = 0;
    sscanf(head, "HTTP/%*s %d", &http_code);
    net_hal_log("SESSION", "Verify token -> HTTP %d", http_code);

    if (http_code == 401) return 0;
    if (http_code == 200 || http_code == 206 || http_code == 301 ||
        http_code == 302 || http_code == 303 || http_code == 307 ||
        http_code == 308 || http_code == 404) {
        return 1;
    }
    return -1;
}

/* ── Embedded LAN HTTP Pairing Server (Non-blocking) ────────────── */

static const char k_pairing_html[] =
    "<!doctype html><html lang='es'><head><meta charset='utf-8'>"
    "<meta name='viewport' content='width=device-width,initial-scale=1'>"
    "<title>Monochrome PS3</title>"
    "<style>"
    "body{margin:0;padding:18px;background:#0a0b0e;color:#f1f3f5;font-family:system-ui,sans-serif;}"
    ".card{max-width:480px;margin:0 auto;background:#14161c;border:1px solid #2b2f3a;border-radius:12px;padding:18px;}"
    "h1{margin:0 0 6px;font-size:19px;letter-spacing:1px;}"
    "p{color:#adb5bd;font-size:14px;line-height:1.45;margin:10px 0;}"
    ".btn{display:block;width:100%;box-sizing:border-box;text-align:center;padding:14px;border-radius:8px;"
    "font-weight:600;font-size:16px;text-decoration:none;border:0;cursor:pointer;margin-top:10px;}"
    ".p{background:#fff;color:#0a0b0e;}.s{background:#232733;color:#f1f3f5;border:1px solid #343a46;}"
    "textarea{width:100%;box-sizing:border-box;height:70px;background:#0d0e12;color:#74c0fc;border:1px solid #343a46;"
    "border-radius:8px;padding:8px;font-family:monospace;font-size:12px;}"
    "#st{margin-top:12px;padding:10px;border-radius:8px;font-size:14px;display:none;}"
    ".ok{display:block!important;background:#11301e;color:#8ce99a;}"
    ".er{display:block!important;background:#331418;color:#ffa8a8;}"
    "</style></head><body><div class='card'>"
    "<h1>MONOCHROME PS3</h1>"
    "<div id='st'></div>"
    "<div id='main'>"
    "<p><b>Una vez:</b> guarda el marcador. Copia el texto, crea un marcador en tu navegador "
    "y pega el texto como direcci&oacute;n (nombre: <b>Enviar a PS3</b>).</p>"
    "<textarea id='bm' readonly onclick='this.select()'></textarea>"
    "<button class='btn s' onclick='cp()'>Copiar marcador</button>"
    "<p><b>Cada vez:</b> abre monochrome.st, reproduce un tema y toca el marcador "
    "(en m&oacute;vil escribe su nombre en la barra de direcciones y elige el marcador).</p>"
    "<a class='btn p' href='https://monochrome.st' target='_blank' rel='noopener'>Abrir monochrome.st</a>"
    "<p style='margin-top:18px'>Alternativa: copia el token y pulsa:</p>"
    "<button class='btn s' onclick='pst()'>Pegar y enviar</button>"
    "</div></div><script>"
    "var st=document.getElementById('st');"
    "var bm='javascript:(function(){var s=localStorage.getItem(\"playback-session\");"
    "if(!s){alert(\"Reproduce un tema en monochrome.st primero\");return}"
    "location.href=\"http://'+location.host+'/#\"+encodeURIComponent(s)})()';"
    "document.getElementById('bm').value=bm;"
    "function cp(){var t=document.getElementById('bm');t.select();"
    "if(navigator.clipboard&&window.isSecureContext){navigator.clipboard.writeText(bm);}else{document.execCommand('copy');}}"
    "function show(c,m){st.className=c;st.innerText=m;}"
    "async function send(t){show('','');st.style.display='block';st.innerText='Verificando en PS3...';"
    "try{var r=await fetch('/api/token',{method:'POST',headers:{'Content-Type':'text/plain'},body:t});"
    "var j=await r.json();if(r.ok&&j.ok){show('ok','Sesi\\u00f3n activada en tu PS3. Ya puedes cerrar esta p\\u00e1gina.');"
    "document.getElementById('main').style.display='none';}"
    "else{show('er',j.error||'Token rechazado.');}}"
    "catch(e){show('er','Sin conexi\\u00f3n con la PS3.');}}"
    "async function pst(){try{var t=await navigator.clipboard.readText();send(t);}"
    "catch(e){var t=prompt('Pega el token');if(t)send(t);}}"
    "if(location.hash.length>1){var h=decodeURIComponent(location.hash.slice(1));"
    "history.replaceState(null,'',location.pathname);send(h);}"
    "</script></body></html>";

typedef struct {
    int      fd;
    char     buf[PAIRING_RX_BUF_SZ];
    size_t   len;
    uint64_t last_rx_ms;
} PairingClient;

typedef struct {
    int           listen_fd;
    uint16_t      port;
    PairingClient clients[PAIRING_MAX_CLIENTS];
    bool          paired_ok;
    bool          verifying;
    bool          has_error;
    char          status_msg[192];
} PairingServer;

static void set_nb(int fd)
{
    int nb = 1;
#ifdef SO_NBIO
    if (setsockopt(fd, SOL_SOCKET, SO_NBIO, &nb, sizeof(nb)) == 0) return;
#endif
#ifdef O_NONBLOCK
    int fl = fcntl(fd, F_GETFL, 0);
    if (fl >= 0) fcntl(fd, F_SETFL, fl | O_NONBLOCK);
#endif
    (void)nb;
}

static void send_http_resp(int fd, int code, const char *status, const char *ctype, const char *body)
{
    char hdr[512];
    size_t blen = body ? strlen(body) : 0;
    int hlen = snprintf(hdr, sizeof(hdr),
                        "HTTP/1.1 %d %s\r\n"
                        "Content-Type: %s\r\n"
                        "Content-Length: %u\r\n"
                        "Cache-Control: no-store\r\n"
                        "Connection: close\r\n\r\n",
                        code, status, ctype, (unsigned)blen);
    if (hlen > 0) send(fd, hdr, (size_t)hlen, 0);
    if (blen > 0) send(fd, body, blen, 0);
}

static bool pairing_server_start(PairingServer *srv)
{
    memset(srv, 0, sizeof(*srv));
    srv->listen_fd = -1;
    for (int i = 0; i < PAIRING_MAX_CLIENTS; i++) srv->clients[i].fd = -1;
    snprintf(srv->status_msg, sizeof(srv->status_msg), "%s", ui_tr(STR_SESS_WAITING));

    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return false;

    int yes = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
    set_nb(fd);

    bool bound = false;
    for (uint16_t p = PAIRING_PORT_BASE; p <= PAIRING_PORT_MAX; p++) {
        struct sockaddr_in sa;
        memset(&sa, 0, sizeof(sa));
        sa.sin_family = AF_INET;
        sa.sin_addr.s_addr = htonl(INADDR_ANY);
        sa.sin_port = htons(p);
        if (bind(fd, (struct sockaddr *)&sa, sizeof(sa)) == 0) {
            srv->port = p;
            bound = true;
            break;
        }
    }

    if (!bound || listen(fd, 4) < 0) {
        close(fd);
        return false;
    }

    srv->listen_fd = fd;
    net_hal_log("SESSION", "LAN pairing server listening on port %u", (unsigned)srv->port);
    return true;
}

static void pairing_server_stop(PairingServer *srv)
{
    for (int i = 0; i < PAIRING_MAX_CLIENTS; i++) {
        if (srv->clients[i].fd >= 0) {
            close(srv->clients[i].fd);
            srv->clients[i].fd = -1;
        }
    }
    if (srv->listen_fd >= 0) {
        close(srv->listen_fd);
        srv->listen_fd = -1;
    }
}

static void pairing_handle_request(PairingServer *srv, PairingClient *cl, const char *hdr_end, size_t body_len)
{
    const char *body = hdr_end + 4;
    if (strncmp(cl->buf, "GET / ", 6) == 0 || strncmp(cl->buf, "GET /index", 10) == 0) {
        send_http_resp(cl->fd, 200, "OK", "text/html; charset=utf-8", k_pairing_html);
    } else if (strncmp(cl->buf, "GET /api/status", 15) == 0) {
        char j[64];
        snprintf(j, sizeof(j), "{\"paired\":%s}", srv->paired_ok ? "true" : "false");
        send_http_resp(cl->fd, 200, "OK", "application/json", j);
    } else if (strncmp(cl->buf, "POST /api/token", 15) == 0) {
        char raw[PAIRING_RX_BUF_SZ];
        size_t copy_len = (body_len < sizeof(raw) - 1) ? body_len : (sizeof(raw) - 1);
        memcpy(raw, body, copy_len);
        raw[copy_len] = '\0';

        char token[512];
        int64_t expires = 0;
        if (!extract_session_token(raw, token, sizeof(token), &expires)) {
            srv->has_error = true;
            snprintf(srv->status_msg, sizeof(srv->status_msg), "%s", ui_tr(STR_SESS_ERR_401));
            send_http_resp(cl->fd, 400, "Bad Request", "application/json",
                           "{\"ok\":false,\"error\":\"Token inválido.\"}");
        } else {
            srv->verifying = true;
            srv->has_error = false;
            snprintf(srv->status_msg, sizeof(srv->status_msg), "%s", ui_tr(STR_SESS_VERIFYING));

            int v = session_pairing_verify_token(token);
            srv->verifying = false;
            if (v == 0) {
                srv->has_error = true;
                snprintf(srv->status_msg, sizeof(srv->status_msg), "%s", ui_tr(STR_SESS_ERR_401));
                send_http_resp(cl->fd, 401, "Unauthorized", "application/json",
                               "{\"ok\":false,\"error\":\"Token rechazado (401). Genera uno nuevo en monochrome.st.\"}");
            } else {
                app_state_set_session(token, expires);
                app_state_save_config();
                srv->paired_ok = true;
                srv->has_error = false;
                snprintf(srv->status_msg, sizeof(srv->status_msg), "%s", ui_tr(STR_SESS_OK));
                send_http_resp(cl->fd, 200, "OK", "application/json", "{\"ok\":true}");
            }
        }
    } else {
        send_http_resp(cl->fd, 404, "Not Found", "text/plain", "Not Found");
    }

    close(cl->fd);
    cl->fd = -1;
    cl->len = 0;
}

static void pairing_server_poll(PairingServer *srv)
{
    if (srv->listen_fd < 0) return;

    /* Accept new connections */
    for (;;) {
        struct sockaddr_in csa;
        socklen_t clen = sizeof(csa);
        int cfd = accept(srv->listen_fd, (struct sockaddr *)&csa, &clen);
        if (cfd < 0) break;
        set_nb(cfd);

        int slot = -1;
        for (int i = 0; i < PAIRING_MAX_CLIENTS; i++) {
            if (srv->clients[i].fd < 0) { slot = i; break; }
        }
        if (slot < 0) {
            close(cfd);
        } else {
            srv->clients[slot].fd = cfd;
            srv->clients[slot].len = 0;
            srv->clients[slot].last_rx_ms = net_hal_time_ms();
        }
    }

    /* Poll active clients */
    uint64_t now = net_hal_time_ms();
    for (int i = 0; i < PAIRING_MAX_CLIENTS; i++) {
        PairingClient *cl = &srv->clients[i];
        if (cl->fd < 0) continue;

        if (cl->len + 1 < sizeof(cl->buf)) {
            ssize_t n = recv(cl->fd, cl->buf + cl->len, sizeof(cl->buf) - 1 - cl->len, 0);
            if (n > 0) {
                cl->len += (size_t)n;
                cl->buf[cl->len] = '\0';
                cl->last_rx_ms = now;
            } else if (n == 0) {
                close(cl->fd);
                cl->fd = -1;
                cl->len = 0;
                continue;
            }
        }

        char *hdr_end = strstr(cl->buf, "\r\n\r\n");
        if (hdr_end) {
            size_t hdr_len = (size_t)(hdr_end - cl->buf) + 4u;
            size_t content_len = 0;
            const char *cl_val = net_hal_find_header_ci(cl->buf, hdr_end, "Content-Length");
            if (cl_val) content_len = (size_t)strtoul(cl_val, NULL, 10);
            if (cl->len >= hdr_len + content_len || cl->len + 1 >= sizeof(cl->buf)) {
                pairing_handle_request(srv, cl, hdr_end, cl->len - hdr_len);
                continue;
            }
        }

        if (now - cl->last_rx_ms >= PAIRING_CLIENT_IDLE_MS) {
            close(cl->fd);
            cl->fd = -1;
            cl->len = 0;
        }
    }
}

/* ── TV Render Loop ─────────────────────────────────────────────── */

void ui_render_session_gate(bool force_show)
{
    if (!force_show && app_state_has_valid_session()) return;

    char ip_str[32] = "";
    bool has_ip = net_hal_get_local_ip(ip_str, sizeof(ip_str));

    PairingServer srv;
    bool srv_ok = has_ip && pairing_server_start(&srv);
    if (!srv_ok) {
        memset(&srv, 0, sizeof(srv));
        srv.listen_fd = -1;
        snprintf(srv.status_msg, sizeof(srv.status_msg), "%s", ui_tr(STR_SESS_ERR_NET));
        srv.has_error = true;
    }

    char url[128] = "";
    uint8_t qr[29][29];
    bool has_qr = false;
    if (srv_ok) {
        snprintf(url, sizeof(url), "http://%s:%u/", ip_str, (unsigned)srv.port);
        has_qr = session_pairing_qr_encode_v3l(url, qr);
    }

    uint64_t t_paired = 0ULL;
    uint64_t t_start = platform_get_time_usec();

    while (1) {
        sysUtilCheckCallback();
        if (platform_should_exit()) {
            platform_log("[EXIT] Salida al XMB detectada en Session Gate");
            break;
        }
        if (platform_is_overlay_open()) {
            platform_flip();
            continue;
        }

        ui_search_update();
        cover_art_process_uploads();

        if (srv_ok && !srv.paired_ok) {
            pairing_server_poll(&srv);
            if (srv.paired_ok) {
                t_paired = platform_get_time_usec();
            }
        }

        uint64_t now = platform_get_time_usec();
        if (srv.paired_ok && (now - t_paired) >= 700000ULL) {
            break;
        }

        InputAction act = platform_poll_input();
        if (!srv.paired_ok && act == ACT_CIRCLE) {
            break;
        }

        float elapsed_s = (float)(now - t_start) / 1000000.0f;
        float pulse = 0.55f + 0.45f * ui_sin_lut(elapsed_s * 4.0f);

        platform_prepare_frame();

        /* Centered card (1280 x 620) on 1920x1080 virtual canvas */
        float card_w = 1280.0f;
        float card_h = 620.0f;
        float card_x = ((float)VIRT_W - card_w) * 0.5f;
        float card_y = ((float)VIRT_H - card_h) * 0.5f;

        gfx_draw_rect(card_x, card_y, card_w, card_h, TH_SURFACE);
        gfx_draw_rect_outline(card_x, card_y, card_w, card_h, TH_BORDER_LT, 2.0f);
        gfx_draw_rect(card_x, card_y, 6.0f, card_h, TH_ACCENT);

        gfx_draw_text_clipped(card_x + 40.0f, card_y + 32.0f, card_w - 80.0f,
                              ui_tr(STR_SESS_TITLE), UI_FONT_SUBTITLE, TH_TEXT);
        gfx_draw_text_clipped(card_x + 40.0f, card_y + 78.0f, card_w - 80.0f,
                              ui_tr(STR_SESS_SUB), UI_FONT_CAPTION, TH_TEXT_DIM);

        /* Left panel: QR Code (370x370 with 4-module white quiet zone) */
        float qr_box_sz = 370.0f;
        float qr_x = card_x + 48.0f;
        float qr_y = card_y + 136.0f;
        gfx_draw_rect(qr_x, qr_y, qr_box_sz, qr_box_sz, 0xFFFFFFFFu);
        gfx_draw_rect_outline(qr_x - 2.0f, qr_y - 2.0f, qr_box_sz + 4.0f, qr_box_sz + 4.0f, TH_BORDER_LT, 2.0f);

        if (has_qr) {
            float mod_px = 10.0f;
            float q_off = 40.0f; /* 4-module quiet zone */
            for (int r = 0; r < 29; r++) {
                for (int c = 0; c < 29; c++) {
                    if (qr[r][c]) {
                        gfx_draw_rect(qr_x + q_off + (float)c * mod_px,
                                      qr_y + q_off + (float)r * mod_px,
                                      mod_px, mod_px, 0xFF000000u);
                    }
                }
            }
        } else {
            gfx_draw_text_clipped(qr_x + 20.0f, qr_y + 170.0f, qr_box_sz - 40.0f,
                                  "NO LAN IP", UI_FONT_BODY, 0xFF000000u);
        }

        /* Right panel: URL + 3 steps + status badge */
        float rx = qr_x + qr_box_sz + 48.0f;
        float rw = (card_x + card_w - 44.0f) - rx;
        float ry = qr_y;

        gfx_draw_text_clipped(rx, ry, rw, ui_tr(STR_SESS_STEP1), UI_FONT_CAPTION, TH_TEXT);
        ry += 36.0f;

        gfx_draw_rect(rx, ry, rw, 54.0f, TH_SURFACE_2);
        gfx_draw_rect_outline(rx, ry, rw, 54.0f, TH_ACCENT, 2.0f);
        gfx_draw_text_clipped(rx + 18.0f, ry + 13.0f, rw - 36.0f,
                              srv_ok ? url : "http://---.---.---.---:8765/",
                              UI_FONT_BODY, TH_ACCENT_LT);
        ry += 76.0f;

        gfx_draw_text_clipped(rx, ry, rw, ui_tr(STR_SESS_STEP2), UI_FONT_CAPTION, TH_TEXT_DIM);
        ry += 42.0f;
        gfx_draw_text_clipped(rx, ry, rw, ui_tr(STR_SESS_STEP3), UI_FONT_CAPTION, TH_TEXT_DIM);
        ry += 68.0f;

        uint32_t st_col = srv.paired_ok ? 0xFF40C057u
                        : srv.has_error ? 0xFFFF5555u
                        : ui_color_lerp(TH_TEXT_DIM, TH_ACCENT_LT, pulse);
        gfx_draw_rect(rx, ry, rw, 58.0f, TH_SURFACE_2);
        gfx_draw_rect_outline(rx, ry, rw, 58.0f, st_col, 2.0f);
        gfx_draw_text_clipped(rx + 18.0f, ry + 16.0f, rw - 36.0f,
                              srv.status_msg, UI_FONT_CAPTION, st_col);

        /* Bottom skip hint */
        float hy = card_y + card_h - 54.0f;
        ui_draw_glyph_hint(DS3_GLYPH_CIRCLE, card_x + 48.0f, hy, 34.0f,
                           ui_tr(STR_SESS_HINT_SKIP), UI_FONT_MICRO, TH_TEXT, TH_TEXT_DIM);

        platform_flip();
    }

    pairing_server_stop(&srv);
}
