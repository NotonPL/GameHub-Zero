#include "gz_json.h"
#include "gz_util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <ctype.h>
#include <limits.h>

/* ---------------- construction ---------------- */

static gz_json *json_new(gz_json_type t) {
    gz_json *j = gz_xcalloc(1, sizeof *j);
    j->type = t;
    return j;
}

gz_json *gz_json_new_null(void) { return json_new(GZ_JSON_NULL); }
gz_json *gz_json_new_bool(int b) { gz_json *j = json_new(GZ_JSON_BOOL); j->bval = !!b; return j; }
gz_json *gz_json_new_num(double n) { gz_json *j = json_new(GZ_JSON_NUM); j->num = n; return j; }

gz_json *gz_json_new_str(const char *s) {
    gz_json *j = json_new(GZ_JSON_STR);
    j->str = gz_strdup(s ? s : "");
    return j;
}

gz_json *gz_json_new_obj(void) { return json_new(GZ_JSON_OBJ); }
gz_json *gz_json_new_arr(void) { return json_new(GZ_JSON_ARR); }

static void container_reserve(gz_json *j, size_t need) {
    if (j->len + need <= j->cap) return;
    size_t ncap = j->cap ? j->cap : 4;
    while (ncap < j->len + need) ncap *= 2;
    j->items = gz_xrealloc(j->items, ncap * sizeof(gz_json *));
    if (j->type == GZ_JSON_OBJ)
        j->keys = gz_xrealloc(j->keys, ncap * sizeof(char *));
    j->cap = ncap;
}

void gz_json_obj_set(gz_json *obj, const char *key, gz_json *val) {
    if (!obj || obj->type != GZ_JSON_OBJ || !key || !val) { gz_json_free(val); return; }
    for (size_t i = 0; i < obj->len; i++) {
        if (strcmp(obj->keys[i], key) == 0) {
            gz_json_free(obj->items[i]);
            obj->items[i] = val;
            return;
        }
    }
    container_reserve(obj, 1);
    obj->keys[obj->len] = gz_strdup(key);
    obj->items[obj->len] = val;
    obj->len++;
}

void gz_json_arr_push(gz_json *arr, gz_json *val) {
    if (!arr || arr->type != GZ_JSON_ARR || !val) { gz_json_free(val); return; }
    container_reserve(arr, 1);
    arr->items[arr->len++] = val;
}

void gz_json_free(gz_json *j) {
    if (!j) return;
    if (j->str) free(j->str);
    if (j->keys) {
        for (size_t i = 0; i < j->len; i++) free(j->keys[i]);
        free(j->keys);
    }
    if (j->items) {
        for (size_t i = 0; i < j->len; i++) gz_json_free(j->items[i]);
        free(j->items);
    }
    free(j);
}

/* ---------------- access ---------------- */

gz_json *gz_json_get(const gz_json *j, const char *key) {
    if (!j || j->type != GZ_JSON_OBJ || !key) return NULL;
    for (size_t i = 0; i < j->len; i++)
        if (strcmp(j->keys[i], key) == 0) return j->items[i];
    return NULL;
}

gz_json *gz_json_at(const gz_json *j, size_t i) {
    if (!j || (j->type != GZ_JSON_ARR && j->type != GZ_JSON_OBJ) || i >= j->len)
        return NULL;
    return j->items[i];
}

size_t gz_json_len(const gz_json *j) {
    return (j && (j->type == GZ_JSON_ARR || j->type == GZ_JSON_OBJ)) ? j->len : 0;
}

const char *gz_json_key_at(const gz_json *j, size_t i) {
    if (!j || j->type != GZ_JSON_OBJ || i >= j->len) return NULL;
    return j->keys[i];
}

const char *gz_json_str(const gz_json *j, const char *def) {
    return (j && j->type == GZ_JSON_STR && j->str) ? j->str : def;
}

double gz_json_num(const gz_json *j, double def) {
    if (!j) return def;
    if (j->type == GZ_JSON_NUM) return j->num;
    if (j->type == GZ_JSON_BOOL) return j->bval;
    return def;
}

int gz_json_int(const gz_json *j, int def) {
    if (!j) return def;
    if (j->type == GZ_JSON_NUM) {
        /* Konwersja double → int poza zakresem jest UB. Nie zgadujemy
         * wartości z uszkodzonego configu — zwracamy domyślną. */
        if (!isfinite(j->num) || j->num < (double)INT_MIN ||
            j->num > (double)INT_MAX)
            return def;
        return (int)j->num;
    }
    if (j->type == GZ_JSON_BOOL) return j->bval;
    return def;
}

int gz_json_bool(const gz_json *j, int def) {
    if (!j) return def;
    if (j->type == GZ_JSON_BOOL) return j->bval;
    if (j->type == GZ_JSON_NUM) return j->num != 0;
    return def;
}

/* ---------------- parser ---------------- */

typedef struct {
    const char *s;
    size_t len, pos;
    int depth;
    char *err;
    size_t errsz;
} parser;

static void perr(parser *p, const char *msg) {
    if (p->err && p->errsz)
        snprintf(p->err, p->errsz, "%s at offset %zu", msg, p->pos);
}

static void skip_ws(parser *p) {
    while (p->pos < p->len) {
        char c = p->s[p->pos];
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') p->pos++;
        else break;
    }
}

static int parse_value(parser *p, gz_json **out);

static int parse_hex4(parser *p, unsigned *out) {
    if (p->pos + 4 > p->len) { perr(p, "bad \\u"); return -1; }
    unsigned cp = 0;
    for (int i = 0; i < 4; i++) {
        char h = p->s[p->pos + i];
        cp <<= 4;
        if (h >= '0' && h <= '9') cp |= (unsigned)(h - '0');
        else if (h >= 'a' && h <= 'f') cp |= (unsigned)(h - 'a' + 10);
        else if (h >= 'A' && h <= 'F') cp |= (unsigned)(h - 'A' + 10);
        else { perr(p, "bad \\u hex"); return -1; }
    }
    p->pos += 4;
    *out = cp;
    return 0;
}

static int append_codepoint(gz_buf *b, unsigned cp) {
    /* C-string nie może przechowywać U+0000; surrogate nie są skalarami
     * Unicode i nie wolno ich wypisywać jako osobnych sekwencji UTF-8. */
    if (cp == 0 || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF))
        return -1;
    char t[4];
    size_t n;
    if (cp < 0x80) {
        t[0] = (char)cp; n = 1;
    } else if (cp < 0x800) {
        t[0] = (char)(0xC0 | (cp >> 6));
        t[1] = (char)(0x80 | (cp & 0x3F)); n = 2;
    } else if (cp < 0x10000) {
        t[0] = (char)(0xE0 | (cp >> 12));
        t[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        t[2] = (char)(0x80 | (cp & 0x3F)); n = 3;
    } else {
        t[0] = (char)(0xF0 | (cp >> 18));
        t[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
        t[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
        t[3] = (char)(0x80 | (cp & 0x3F)); n = 4;
    }
    gz_buf_append(b, t, n);
    return 0;
}

static int parse_unicode_escape(parser *p, gz_buf *b) {
    unsigned cp;
    if (parse_hex4(p, &cp) != 0) return -1;
    if (cp >= 0xD800 && cp <= 0xDBFF) {
        /* Wysoki surrogate musi być połączony z natychmiastowym niskim. */
        if (p->pos + 2 > p->len || p->s[p->pos] != '\\' ||
            p->s[p->pos + 1] != 'u') {
            perr(p, "missing low surrogate");
            return -1;
        }
        p->pos += 2;
        unsigned low;
        if (parse_hex4(p, &low) != 0) return -1;
        if (low < 0xDC00 || low > 0xDFFF) {
            perr(p, "invalid low surrogate");
            return -1;
        }
        cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
    } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
        perr(p, "unexpected low surrogate");
        return -1;
    }
    if (append_codepoint(b, cp) != 0) {
        perr(p, "invalid Unicode scalar");
        return -1;
    }
    return 0;
}

static int parse_string_raw(parser *p, char **out) {
    if (p->pos >= p->len || p->s[p->pos] != '"') { perr(p, "expected string"); return -1; }
    p->pos++;
    gz_buf b;
    gz_buf_init(&b);
    while (p->pos < p->len) {
        char c = p->s[p->pos];
        if (c == '"') { p->pos++; *out = gz_buf_detach(&b); return 0; }
        if (c == '\\') {
            p->pos++;
            if (p->pos >= p->len) break;
            char e = p->s[p->pos++];
            switch (e) {
                case '"': gz_buf_append(&b, "\"", 1); break;
                case '\\': gz_buf_append(&b, "\\", 1); break;
                case '/': gz_buf_append(&b, "/", 1); break;
                case 'b': gz_buf_append(&b, "\b", 1); break;
                case 'f': gz_buf_append(&b, "\f", 1); break;
                case 'n': gz_buf_append(&b, "\n", 1); break;
                case 'r': gz_buf_append(&b, "\r", 1); break;
                case 't': gz_buf_append(&b, "\t", 1); break;
                case 'u':
                    if (parse_unicode_escape(p, &b) != 0) {
                        gz_buf_free(&b);
                        return -1;
                    }
                    break;
                default: gz_buf_free(&b); perr(p, "bad escape"); return -1;
            }
            continue;
        }
        if ((unsigned char)c < 0x20) { gz_buf_free(&b); perr(p, "control char in string"); return -1; }
        gz_buf_append(&b, &c, 1);
        p->pos++;
    }
    gz_buf_free(&b);
    perr(p, "unterminated string");
    return -1;
}

static int parse_number(parser *p, gz_json **out) {
    size_t start = p->pos;
    if (p->pos < p->len && p->s[p->pos] == '-') p->pos++;
    if (p->pos >= p->len) { perr(p, "bad number"); return -1; }

    /* Gramatyka JSON: 0 albo [1-9][0-9]*, opcjonalny ułamek i wykładnik.
     * Nie wolno akceptować "1.", "01", "1e+" itd. */
    if (p->s[p->pos] == '0') {
        p->pos++;
    } else if (p->s[p->pos] >= '1' && p->s[p->pos] <= '9') {
        do { p->pos++; } while (p->pos < p->len &&
               isdigit((unsigned char)p->s[p->pos]));
    } else {
        perr(p, "bad number"); return -1;
    }
    if (p->pos < p->len && p->s[p->pos] == '.') {
        p->pos++;
        if (p->pos >= p->len || !isdigit((unsigned char)p->s[p->pos])) {
            perr(p, "bad number fraction"); return -1;
        }
        while (p->pos < p->len && isdigit((unsigned char)p->s[p->pos])) p->pos++;
    }
    if (p->pos < p->len && (p->s[p->pos] == 'e' || p->s[p->pos] == 'E')) {
        p->pos++;
        if (p->pos < p->len && (p->s[p->pos] == '+' || p->s[p->pos] == '-')) p->pos++;
        if (p->pos >= p->len || !isdigit((unsigned char)p->s[p->pos])) {
            perr(p, "bad number exponent"); return -1;
        }
        while (p->pos < p->len && isdigit((unsigned char)p->s[p->pos])) p->pos++;
    }

    char tmp[64];
    size_t n = p->pos - start;
    if (n == 0 || n >= sizeof tmp) { perr(p, "bad number"); return -1; }
    memcpy(tmp, p->s + start, n);
    tmp[n] = 0;
    char *end = NULL;
    double v = strtod(tmp, &end);
    if (end == tmp || *end || !isfinite(v)) { perr(p, "bad number"); return -1; }
    *out = gz_json_new_num(v);
    return 0;
}

static int parse_container(parser *p, char close, gz_json **out) {
    int is_obj = (close == '}');
    gz_json *j = json_new(is_obj ? GZ_JSON_OBJ : GZ_JSON_ARR);
    p->pos++; /* [ lub { */
    skip_ws(p);
    if (p->pos < p->len && p->s[p->pos] == close) { p->pos++; *out = j; return 0; }
    for (;;) {
        skip_ws(p);
        char *key = NULL;
        if (is_obj) {
            if (parse_string_raw(p, &key) != 0) { gz_json_free(j); return -1; }
            skip_ws(p);
            if (p->pos >= p->len || p->s[p->pos] != ':') {
                free(key); gz_json_free(j); perr(p, "expected ':'"); return -1;
            }
            p->pos++;
        }
        gz_json *val = NULL;
        if (parse_value(p, &val) != 0) { free(key); gz_json_free(j); return -1; }
        if (is_obj) {
            gz_json_obj_set(j, key, val);
            free(key);
        } else {
            gz_json_arr_push(j, val);
        }
        skip_ws(p);
        if (p->pos >= p->len) { gz_json_free(j); perr(p, "unterminated container"); return -1; }
        if (p->s[p->pos] == ',') { p->pos++; continue; }
        if (p->s[p->pos] == close) { p->pos++; *out = j; return 0; }
        gz_json_free(j);
        perr(p, "expected ',' or closing");
        return -1;
    }
}

static int parse_value(parser *p, gz_json **out) {
    if (++p->depth > 64) { perr(p, "nesting too deep"); return -1; }
    skip_ws(p);
    if (p->pos >= p->len) { perr(p, "unexpected end"); p->depth--; return -1; }
    char c = p->s[p->pos];
    int rc = -1;
    if (c == '"') {
        char *s = NULL;
        if (parse_string_raw(p, &s) == 0) { *out = gz_json_new_str(s); free(s); rc = 0; }
    } else if (c == '{') {
        rc = parse_container(p, '}', out);
    } else if (c == '[') {
        rc = parse_container(p, ']', out);
    } else if (c == 't' && p->pos + 4 <= p->len && !strncmp(p->s + p->pos, "true", 4)) {
        p->pos += 4; *out = gz_json_new_bool(1); rc = 0;
    } else if (c == 'f' && p->pos + 5 <= p->len && !strncmp(p->s + p->pos, "false", 5)) {
        p->pos += 5; *out = gz_json_new_bool(0); rc = 0;
    } else if (c == 'n' && p->pos + 4 <= p->len && !strncmp(p->s + p->pos, "null", 4)) {
        p->pos += 4; *out = gz_json_new_null(); rc = 0;
    } else if (c == '-' || isdigit((unsigned char)c)) {
        rc = parse_number(p, out);
    } else {
        perr(p, "unexpected character");
    }
    p->depth--;
    return rc;
}

gz_json *gz_json_parse(const char *text, size_t len, char *errbuf, size_t errsz) {
    parser p = { text, len, 0, 0, errbuf, errsz };
    gz_json *j = NULL;
    if (parse_value(&p, &j) != 0) { gz_json_free(j); return NULL; }
    skip_ws(&p);
    if (p.pos != len) {
        if (errbuf && errsz) snprintf(errbuf, errsz, "trailing data at offset %zu", p.pos);
        gz_json_free(j);
        return NULL;
    }
    return j;
}

/* ---------------- stringify ---------------- */

static void str_escape(gz_buf *b, const char *s) {
    gz_buf_append(b, "\"", 1);
    for (; s && *s; s++) {
        unsigned char c = (unsigned char)*s;
        switch (c) {
            case '"':  gz_buf_append(b, "\\\"", 2); break;
            case '\\': gz_buf_append(b, "\\\\", 2); break;
            case '\n': gz_buf_append(b, "\\n", 2); break;
            case '\r': gz_buf_append(b, "\\r", 2); break;
            case '\t': gz_buf_append(b, "\\t", 2); break;
            case '\b': gz_buf_append(b, "\\b", 2); break;
            case '\f': gz_buf_append(b, "\\f", 2); break;
            default:
                if (c < 0x20) gz_buf_printf(b, "\\u%04x", c);
                else gz_buf_append(b, (const char *)&c, 1);
        }
    }
    gz_buf_append(b, "\"", 1);
}

static void stringify(const gz_json *j, gz_buf *b, int pretty, int indent);

static void indent_n(gz_buf *b, int n) {
    for (int i = 0; i < n; i++) gz_buf_append(b, "  ", 2);
}

static void stringify(const gz_json *j, gz_buf *b, int pretty, int indent) {
    if (!j) { gz_buf_puts(b, "null"); return; }
    switch (j->type) {
        case GZ_JSON_NULL: gz_buf_puts(b, "null"); break;
        case GZ_JSON_BOOL: gz_buf_puts(b, j->bval ? "true" : "false"); break;
        case GZ_JSON_NUM: {
            double v = j->num;
            /* Najpierw sprawdzamy finite i zakres, dopiero potem rzutujemy.
             * Dla dużych/NaN/Inf nie wykonujemy UB; JSON nie ma Inf/NaN,
             * więc zapisujemy null. */
            if (!isfinite(v)) {
                gz_buf_puts(b, "null");
            } else if (fabs(v) < 1e15 && v == (double)(long long)v) {
                gz_buf_printf(b, "%lld", (long long)v);
            } else {
                gz_buf_printf(b, "%.17g", v);
            }
            break;
        }
        case GZ_JSON_STR: str_escape(b, j->str ? j->str : ""); break;
        case GZ_JSON_ARR: {
            if (j->len == 0) { gz_buf_puts(b, "[]"); break; }
            gz_buf_append(b, "[", 1);
            for (size_t i = 0; i < j->len; i++) {
                if (i) gz_buf_append(b, ",", 1);
                if (pretty) { gz_buf_append(b, "\n", 1); indent_n(b, indent + 1); }
                stringify(j->items[i], b, pretty, indent + 1);
            }
            if (pretty) { gz_buf_append(b, "\n", 1); indent_n(b, indent); }
            gz_buf_append(b, "]", 1);
            break;
        }
        case GZ_JSON_OBJ: {
            if (j->len == 0) { gz_buf_puts(b, "{}"); break; }
            gz_buf_append(b, "{", 1);
            for (size_t i = 0; i < j->len; i++) {
                if (i) gz_buf_append(b, ",", 1);
                if (pretty) { gz_buf_append(b, "\n", 1); indent_n(b, indent + 1); }
                str_escape(b, j->keys[i]);
                gz_buf_append(b, pretty ? ": " : ":", 1);
                stringify(j->items[i], b, pretty, indent + 1);
            }
            if (pretty) { gz_buf_append(b, "\n", 1); indent_n(b, indent); }
            gz_buf_append(b, "}", 1);
            break;
        }
    }
}

char *gz_json_stringify(const gz_json *j, int pretty) {
    gz_buf b;
    gz_buf_init(&b);
    stringify(j, &b, pretty, 0);
    return gz_buf_detach(&b);
}
