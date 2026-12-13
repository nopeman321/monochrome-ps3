/*
 * Monochrome PS3 - Hardened cJSON with Exact 64-bit Integer Parsing (Phase 3 Part 2)
 * Parses 64-bit signed/unsigned integers via strtoll/strtoull BEFORE IEEE-754 double
 * conversion so 18-19 digit Snowflake IDs never lose low bits.
 */

#include "cJSON.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <limits.h>
#include <math.h>

#define CJSON_NESTING_LIMIT 128

static char *cjson_strdup(const char *s)
{
    if (!s) return NULL;
    size_t len = strlen(s) + 1u;
    char *copy = (char *)malloc(len);
    if (copy) memcpy(copy, s, len);
    return copy;
}

static cJSON *cJSON_New_Item(void)
{
    cJSON *node = (cJSON *)calloc(1u, sizeof(cJSON));
    return node;
}

void cJSON_Delete(cJSON *item)
{
    cJSON *next = NULL;
    while (item != NULL) {
        next = item->next;
        if (!(item->type & cJSON_IsReference) && item->child != NULL) {
            cJSON_Delete(item->child);
        }
        if (!(item->type & cJSON_IsReference) && item->valuestring != NULL) {
            free(item->valuestring);
        }
        if (!(item->type & cJSON_StringIsConst) && item->string != NULL) {
            free(item->string);
        }
        free(item);
        item = next;
    }
}

static const char *skip_ws(const char *p)
{
    while (p && *p && (unsigned char)*p <= 0x20u) p++;
    return p;
}

static unsigned parse_hex4(const char *p)
{
    unsigned h = 0;
    for (int i = 0; i < 4; i++) {
        unsigned char c = (unsigned char)p[i];
        h <<= 4;
        if (c >= '0' && c <= '9') h |= (unsigned)(c - '0');
        else if (c >= 'a' && c <= 'f') h |= (unsigned)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') h |= (unsigned)(c - 'A' + 10);
        else return 0;
    }
    return h;
}

static const char *parse_string(cJSON *item, const char *str, const char **err_ptr)
{
    if (*str != '\"') { *err_ptr = str; return NULL; }
    const char *ptr = str + 1;
    size_t alloc_len = 0;
    while (*ptr && *ptr != '\"') {
        if (*ptr == '\\') {
            ptr++;
            if (!*ptr) { *err_ptr = str; return NULL; }
        }
        ptr++;
        alloc_len++;
    }
    if (*ptr != '\"') { *err_ptr = ptr; return NULL; }

    char *out = (char *)malloc(alloc_len + 1u);
    if (!out) { *err_ptr = str; return NULL; }

    ptr = str + 1;
    char *dst = out;
    while (ptr < str + 1 || *ptr != '\"') {
        if (*ptr != '\\') {
            *dst++ = *ptr++;
            continue;
        }
        ptr++;
        switch (*ptr) {
            case 'b': *dst++ = '\b'; ptr++; break;
            case 'f': *dst++ = '\f'; ptr++; break;
            case 'n': *dst++ = '\n'; ptr++; break;
            case 'r': *dst++ = '\r'; ptr++; break;
            case 't': *dst++ = '\t'; ptr++; break;
            case '\"': case '\\': case '/': *dst++ = *ptr++; break;
            case 'u': {
                if (!ptr[1] || !ptr[2] || !ptr[3] || !ptr[4]) {
                    free(out);
                    *err_ptr = ptr;
                    return NULL;
                }
                unsigned uc = parse_hex4(ptr + 1);
                ptr += 5;
                if (uc >= 0xD800u && uc <= 0xDBFFu && ptr[0] == '\\' && ptr[1] == 'u') {
                    if (ptr[2] && ptr[3] && ptr[4] && ptr[5]) {
                        unsigned uc2 = parse_hex4(ptr + 2);
                        if (uc2 >= 0xDC00u && uc2 <= 0xDFFFu) {
                            uc = 0x10000u + (((uc & 0x3FFu) << 10) | (uc2 & 0x3FFu));
                            ptr += 6;
                        }
                    }
                }
                if (uc < 0x80u) {
                    *dst++ = (char)uc;
                } else if (uc < 0x800u) {
                    *dst++ = (char)(0xC0u | (uc >> 6));
                    *dst++ = (char)(0x80u | (uc & 0x3Fu));
                } else if (uc < 0x10000u) {
                    *dst++ = (char)(0xE0u | (uc >> 12));
                    *dst++ = (char)(0x80u | ((uc >> 6) & 0x3Fu));
                    *dst++ = (char)(0x80u | (uc & 0x3Fu));
                } else {
                    *dst++ = (char)(0xF0u | (uc >> 18));
                    *dst++ = (char)(0x80u | ((uc >> 12) & 0x3Fu));
                    *dst++ = (char)(0x80u | ((uc >> 6) & 0x3Fu));
                    *dst++ = (char)(0x80u | (uc & 0x3Fu));
                }
                break;
            }
            default:
                *dst++ = *ptr++;
                break;
        }
    }
    *dst = '\0';
    item->valuestring = out;
    item->type = cJSON_String;
    return ptr + 1;
}

static const char *parse_number(cJSON *item, const char *num, const char **err_ptr)
{
    char buf[64];
    size_t i = 0;
    bool is_float = false;
    const char *p = num;

    if (*p == '-') { buf[i++] = *p++; }
    if (!isdigit((unsigned char)*p)) { *err_ptr = num; return NULL; }
    while (isdigit((unsigned char)*p) && i + 1 < sizeof(buf)) { buf[i++] = *p++; }
    if (*p == '.' && i + 1 < sizeof(buf)) {
        is_float = true;
        buf[i++] = *p++;
        while (isdigit((unsigned char)*p) && i + 1 < sizeof(buf)) { buf[i++] = *p++; }
    }
    if ((*p == 'e' || *p == 'E') && i + 1 < sizeof(buf)) {
        is_float = true;
        buf[i++] = *p++;
        if ((*p == '+' || *p == '-') && i + 1 < sizeof(buf)) buf[i++] = *p++;
        while (isdigit((unsigned char)*p) && i + 1 < sizeof(buf)) { buf[i++] = *p++; }
    }
    buf[i] = '\0';

    /* Parse exact 64-bit integer first before IEEE-754 double conversion */
    if (!is_float) {
        if (buf[0] == '-') {
            long long s64 = strtoll(buf, NULL, 10);
            item->valueint64 = (int64_t)s64;
            item->valueuint64 = (uint64_t)s64;
        } else {
            unsigned long long u64 = strtoull(buf, NULL, 10);
            item->valueuint64 = (uint64_t)u64;
            item->valueint64 = (int64_t)u64;
        }
    }

    double d = strtod(buf, NULL);
    item->valuedouble = d;
    if (d >= (double)INT_MAX) item->valueint = INT_MAX;
    else if (d <= (double)INT_MIN) item->valueint = INT_MIN;
    else item->valueint = (int)d;

    if (is_float) {
        item->valueint64 = (int64_t)d;
        item->valueuint64 = (d >= 0.0) ? (uint64_t)d : 0ULL;
    }

    item->type = cJSON_Number;
    return p;
}

static const char *parse_value(cJSON *item, const char *value, const char **err_ptr, int depth);

static const char *parse_array(cJSON *item, const char *value, const char **err_ptr, int depth)
{
    if (depth >= CJSON_NESTING_LIMIT || *value != '[') { *err_ptr = value; return NULL; }
    item->type = cJSON_Array;
    value = skip_ws(value + 1);
    if (*value == ']') return value + 1;

    cJSON *head = NULL, *cur = NULL;
    for (;;) {
        cJSON *next_item = cJSON_New_Item();
        if (!next_item) { cJSON_Delete(head); *err_ptr = value; return NULL; }
        if (!head) head = cur = next_item;
        else { cur->next = next_item; next_item->prev = cur; cur = next_item; }

        value = skip_ws(parse_value(cur, skip_ws(value), err_ptr, depth + 1));
        if (!value) { cJSON_Delete(head); return NULL; }

        if (*value == ',') {
            value = skip_ws(value + 1);
            if (*value == ']') { item->child = head; return value + 1; }
            continue;
        }
        if (*value == ']') {
            item->child = head;
            return value + 1;
        }
        cJSON_Delete(head);
        *err_ptr = value;
        return NULL;
    }
}

static const char *parse_object(cJSON *item, const char *value, const char **err_ptr, int depth)
{
    if (depth >= CJSON_NESTING_LIMIT || *value != '{') { *err_ptr = value; return NULL; }
    item->type = cJSON_Object;
    value = skip_ws(value + 1);
    if (*value == '}') return value + 1;

    cJSON *head = NULL, *cur = NULL;
    for (;;) {
        cJSON *next_item = cJSON_New_Item();
        if (!next_item) { cJSON_Delete(head); *err_ptr = value; return NULL; }
        if (!head) head = cur = next_item;
        else { cur->next = next_item; next_item->prev = cur; cur = next_item; }

        value = skip_ws(parse_string(cur, skip_ws(value), err_ptr));
        if (!value) { cJSON_Delete(head); return NULL; }
        cur->string = cur->valuestring;
        cur->valuestring = NULL;

        if (*value != ':') { cJSON_Delete(head); *err_ptr = value; return NULL; }
        value = skip_ws(parse_value(cur, skip_ws(value + 1), err_ptr, depth + 1));
        if (!value) { cJSON_Delete(head); return NULL; }

        if (*value == ',') {
            value = skip_ws(value + 1);
            if (*value == '}') { item->child = head; return value + 1; }
            continue;
        }
        if (*value == '}') {
            item->child = head;
            return value + 1;
        }
        cJSON_Delete(head);
        *err_ptr = value;
        return NULL;
    }
}

static const char *parse_value(cJSON *item, const char *value, const char **err_ptr, int depth)
{
    if (!value) return NULL;
    if (strncmp(value, "null", 4) == 0)  { item->type = cJSON_NULL;  return value + 4; }
    if (strncmp(value, "false", 5) == 0) { item->type = cJSON_False; return value + 5; }
    if (strncmp(value, "true", 4) == 0)  { item->type = cJSON_True;  item->valueint = 1; item->valueint64 = 1; item->valueuint64 = 1; return value + 4; }
    if (*value == '\"') return parse_string(item, value, err_ptr);
    if (*value == '-' || (*value >= '0' && *value <= '9')) return parse_number(item, value, err_ptr);
    if (*value == '[')  return parse_array(item, value, err_ptr, depth);
    if (*value == '{')  return parse_object(item, value, err_ptr, depth);
    *err_ptr = value;
    return NULL;
}

cJSON *cJSON_ParseWithError(const char *value, const char **return_parse_end)
{
    const char *err = NULL;
    if (return_parse_end) *return_parse_end = NULL;
    if (!value) return NULL;

    cJSON *item = cJSON_New_Item();
    if (!item) return NULL;

    const char *end = parse_value(item, skip_ws(value), &err, 0);
    if (!end) {
        cJSON_Delete(item);
        if (return_parse_end) *return_parse_end = err ? err : value;
        return NULL;
    }
    return item;
}

cJSON *cJSON_Parse(const char *value)
{
    return cJSON_ParseWithError(value, NULL);
}

/* ── Serialization (Print / PrintUnformatted) ──────────────────── */

typedef struct {
    char  *buf;
    size_t len;
    size_t cap;
} PrintBuf;

static bool pb_append(PrintBuf *pb, const char *s, size_t n)
{
    if (pb->len + n + 1u > pb->cap) {
        size_t ncap = (pb->cap == 0) ? 1024u : pb->cap * 2u;
        while (ncap < pb->len + n + 1u) ncap *= 2u;
        char *nb = (char *)realloc(pb->buf, ncap);
        if (!nb) return false;
        pb->buf = nb;
        pb->cap = ncap;
    }
    memcpy(pb->buf + pb->len, s, n);
    pb->len += n;
    pb->buf[pb->len] = '\0';
    return true;
}

static bool print_string_str(PrintBuf *pb, const char *str)
{
    if (!str) return pb_append(pb, "\"\"", 2);
    if (!pb_append(pb, "\"", 1)) return false;
    for (const unsigned char *p = (const unsigned char *)str; *p; p++) {
        unsigned char c = *p;
        switch (c) {
            case '\"': if (!pb_append(pb, "\\\"", 2)) return false; break;
            case '\\': if (!pb_append(pb, "\\\\", 2)) return false; break;
            case '\b': if (!pb_append(pb, "\\b", 2))  return false; break;
            case '\f': if (!pb_append(pb, "\\f", 2))  return false; break;
            case '\n': if (!pb_append(pb, "\\n", 2))  return false; break;
            case '\r': if (!pb_append(pb, "\\r", 2))  return false; break;
            case '\t': if (!pb_append(pb, "\\t", 2))  return false; break;
            default:
                if (c < 0x20u) {
                    char ubuf[8];
                    snprintf(ubuf, sizeof(ubuf), "\\u%04x", (unsigned)c);
                    if (!pb_append(pb, ubuf, 6)) return false;
                } else {
                    if (!pb_append(pb, (const char *)p, 1)) return false;
                }
                break;
        }
    }
    return pb_append(pb, "\"", 1);
}

static bool print_value(PrintBuf *pb, const cJSON *item)
{
    if (!item) return true;
    switch (item->type & 0xFF) {
        case cJSON_NULL:   return pb_append(pb, "null", 4);
        case cJSON_False:  return pb_append(pb, "false", 5);
        case cJSON_True:   return pb_append(pb, "true", 4);
        case cJSON_Number: {
            char nbuf[64];
            double d = item->valuedouble;
            if (isnan(d) || isinf(d)) return pb_append(pb, "null", 4);
            if (floor(d) == d && fabs(d) < 1e15) {
                int n = snprintf(nbuf, sizeof(nbuf), "%lld", (long long)item->valueint64);
                return pb_append(pb, nbuf, (size_t)n);
            }
            int n = snprintf(nbuf, sizeof(nbuf), "%.15g", d);
            return pb_append(pb, nbuf, (size_t)n);
        }
        case cJSON_String:
            return print_string_str(pb, item->valuestring);
        case cJSON_Array: {
            if (!pb_append(pb, "[", 1)) return false;
            const cJSON *ch = item->child;
            while (ch) {
                if (!print_value(pb, ch)) return false;
                if (ch->next && !pb_append(pb, ",", 1)) return false;
                ch = ch->next;
            }
            return pb_append(pb, "]", 1);
        }
        case cJSON_Object: {
            if (!pb_append(pb, "{", 1)) return false;
            const cJSON *ch = item->child;
            while (ch) {
                if (!print_string_str(pb, ch->string)) return false;
                if (!pb_append(pb, ":", 1)) return false;
                if (!print_value(pb, ch)) return false;
                if (ch->next && !pb_append(pb, ",", 1)) return false;
                ch = ch->next;
            }
            return pb_append(pb, "}", 1);
        }
        default:
            return false;
    }
}

char *cJSON_PrintUnformatted(const cJSON *item)
{
    if (!item) return NULL;
    PrintBuf pb = { NULL, 0, 0 };
    if (!print_value(&pb, item)) {
        free(pb.buf);
        return NULL;
    }
    return pb.buf;
}

char *cJSON_Print(const cJSON *item)
{
    return cJSON_PrintUnformatted(item);
}

/* ── Accessors & Builders ──────────────────────────────────────── */

int cJSON_GetArraySize(const cJSON *array)
{
    if (!array) return 0;
    int count = 0;
    for (const cJSON *c = array->child; c != NULL; c = c->next) count++;
    return count;
}

cJSON *cJSON_GetArrayItem(const cJSON *array, int index)
{
    if (!array || index < 0) return NULL;
    cJSON *c = array->child;
    while (c && index > 0) { c = c->next; index--; }
    return c;
}

static cJSON *get_object_item(const cJSON * const object, const char * const name, bool case_sensitive)
{
    if (!object || !name) return NULL;
    cJSON *c = object->child;
    if (case_sensitive) {
        while (c && (!c->string || strcmp(name, c->string) != 0)) c = c->next;
    } else {
        while (c && (!c->string || strcasecmp(name, c->string) != 0)) c = c->next;
    }
    return c;
}

cJSON *cJSON_GetObjectItem(const cJSON * const object, const char * const string)
{
    return get_object_item(object, string, false);
}

cJSON *cJSON_GetObjectItemCaseSensitive(const cJSON * const object, const char * const string)
{
    return get_object_item(object, string, true);
}

bool cJSON_IsInvalid(const cJSON * const item) { return !item || (item->type & 0xFF) == cJSON_Invalid; }
bool cJSON_IsFalse(const cJSON * const item)   { return item && (item->type & 0xFF) == cJSON_False; }
bool cJSON_IsTrue(const cJSON * const item)    { return item && (item->type & 0xFF) == cJSON_True; }
bool cJSON_IsBool(const cJSON * const item)    { return item && ((item->type & (cJSON_True | cJSON_False)) != 0); }
bool cJSON_IsNull(const cJSON * const item)    { return item && (item->type & 0xFF) == cJSON_NULL; }
bool cJSON_IsNumber(const cJSON * const item)  { return item && (item->type & 0xFF) == cJSON_Number; }
bool cJSON_IsString(const cJSON * const item)  { return item && (item->type & 0xFF) == cJSON_String; }
bool cJSON_IsArray(const cJSON * const item)   { return item && (item->type & 0xFF) == cJSON_Array; }
bool cJSON_IsObject(const cJSON * const item)  { return item && (item->type & 0xFF) == cJSON_Object; }

cJSON *cJSON_CreateNull(void)  { cJSON *it = cJSON_New_Item(); if (it) it->type = cJSON_NULL; return it; }
cJSON *cJSON_CreateTrue(void)  { cJSON *it = cJSON_New_Item(); if (it) { it->type = cJSON_True; it->valueint = 1; it->valueint64 = 1; it->valueuint64 = 1; } return it; }
cJSON *cJSON_CreateFalse(void) { cJSON *it = cJSON_New_Item(); if (it) it->type = cJSON_False; return it; }
cJSON *cJSON_CreateBool(bool b){ return b ? cJSON_CreateTrue() : cJSON_CreateFalse(); }

cJSON *cJSON_CreateNumber(double num)
{
    cJSON *it = cJSON_New_Item();
    if (it) {
        it->type = cJSON_Number;
        it->valuedouble = num;
        it->valueint = (num >= (double)INT_MAX) ? INT_MAX : (num <= (double)INT_MIN) ? INT_MIN : (int)num;
        it->valueint64 = (int64_t)num;
        it->valueuint64 = (num >= 0.0) ? (uint64_t)num : 0ULL;
    }
    return it;
}

cJSON *cJSON_CreateString(const char *string)
{
    cJSON *it = cJSON_New_Item();
    if (it) {
        it->type = cJSON_String;
        it->valuestring = cjson_strdup(string ? string : "");
        if (!it->valuestring) { cJSON_Delete(it); return NULL; }
    }
    return it;
}

cJSON *cJSON_CreateArray(void)  { cJSON *it = cJSON_New_Item(); if (it) it->type = cJSON_Array; return it; }
cJSON *cJSON_CreateObject(void) { cJSON *it = cJSON_New_Item(); if (it) it->type = cJSON_Object; return it; }

bool cJSON_AddItemToArray(cJSON *array, cJSON *item)
{
    if (!array || !item || array == item) return false;
    cJSON *c = array->child;
    if (!c) {
        array->child = item;
        item->prev = NULL;
        item->next = NULL;
    } else {
        while (c->next) c = c->next;
        c->next = item;
        item->prev = c;
        item->next = NULL;
    }
    return true;
}

bool cJSON_AddItemToObject(cJSON *object, const char *string, cJSON *item)
{
    if (!object || !string || !item || object == item) return false;
    char *key = cjson_strdup(string);
    if (!key) return false;
    if (!(item->type & cJSON_StringIsConst) && item->string) free(item->string);
    item->string = key;
    item->type &= ~cJSON_StringIsConst;
    return cJSON_AddItemToArray(object, item);
}

cJSON *cJSON_AddNullToObject(cJSON * const object, const char * const name)
{
    cJSON *n = cJSON_CreateNull();
    if (cJSON_AddItemToObject(object, name, n)) return n;
    cJSON_Delete(n);
    return NULL;
}

cJSON *cJSON_AddTrueToObject(cJSON * const object, const char * const name)
{
    cJSON *t = cJSON_CreateTrue();
    if (cJSON_AddItemToObject(object, name, t)) return t;
    cJSON_Delete(t);
    return NULL;
}

cJSON *cJSON_AddFalseToObject(cJSON * const object, const char * const name)
{
    cJSON *f = cJSON_CreateFalse();
    if (cJSON_AddItemToObject(object, name, f)) return f;
    cJSON_Delete(f);
    return NULL;
}

cJSON *cJSON_AddBoolToObject(cJSON * const object, const char * const name, const bool boolean)
{
    cJSON *b = cJSON_CreateBool(boolean);
    if (cJSON_AddItemToObject(object, name, b)) return b;
    cJSON_Delete(b);
    return NULL;
}

cJSON *cJSON_AddNumberToObject(cJSON * const object, const char * const name, const double number)
{
    cJSON *n = cJSON_CreateNumber(number);
    if (cJSON_AddItemToObject(object, name, n)) return n;
    cJSON_Delete(n);
    return NULL;
}

cJSON *cJSON_AddStringToObject(cJSON * const object, const char * const name, const char * const string)
{
    cJSON *s = cJSON_CreateString(string);
    if (cJSON_AddItemToObject(object, name, s)) return s;
    cJSON_Delete(s);
    return NULL;
}
