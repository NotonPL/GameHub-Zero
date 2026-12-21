#include "gz_render.h"
#include "gz_font.h"
#include "gz_util.h"

#include <stdlib.h>
#include <string.h>
#include <stdio.h>

gz_canvas *gz_canvas_new(int w, int h) {
    gz_canvas *c = gz_xcalloc(1, sizeof *c);
    c->px = gz_xcalloc((size_t)w * h, sizeof(uint16_t));
    c->w = w;
    c->h = h;
    c->owned = 1;
    return c;
}

gz_canvas *gz_canvas_wrap(uint16_t *px, int w, int h) {
    gz_canvas *c = gz_xcalloc(1, sizeof *c);
    c->px = px;
    c->w = w;
    c->h = h;
    return c;
}

void gz_canvas_free(gz_canvas *c) {
    if (!c) return;
    if (c->owned) free(c->px);
    free(c);
}

void gz_clear(gz_canvas *c, uint16_t color) {
    for (int i = 0; i < c->w * c->h; i++) c->px[i] = color;
}

void gz_fill_rect(gz_canvas *c, int x, int y, int w, int h, uint16_t color) {
    int x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y;
    int x1 = x + w > c->w ? c->w : x + w;
    int y1 = y + h > c->h ? c->h : y + h;
    for (int yy = y0; yy < y1; yy++) {
        uint16_t *row = c->px + yy * c->w;
        for (int xx = x0; xx < x1; xx++) row[xx] = color;
    }
}

void gz_hline(gz_canvas *c, int x, int y, int w, uint16_t color) {
    gz_fill_rect(c, x, y, w, 1, color);
}

void gz_vline(gz_canvas *c, int x, int y, int h, uint16_t color) {
    gz_fill_rect(c, x, y, 1, h, color);
}

void gz_draw_rect(gz_canvas *c, int x, int y, int w, int h, uint16_t color) {
    gz_hline(c, x, y, w, color);
    gz_hline(c, x, y + h - 1, w, color);
    gz_vline(c, x, y, h, color);
    gz_vline(c, x + w - 1, y, h, color);
}

int gz_text_width(const char *text, int scale) {
    int n = 0;
    if (scale < 1) scale = 1;
    /* normalizacja do ASCII przed liczeniem (jeden bajt = jeden znak) */
    char norm[1024];
    int len = gz_normalize_ascii(text, norm, sizeof norm);
    for (int i = 0; i < len; i++) n++;
    return n * GZ_FONT_W * scale;
}

/* ---- UTF-8 → ASCII (polskie znaki diakrytyczne itp.) ---- */

static unsigned utf8_next(const char **s) {
    const unsigned char *u = (const unsigned char *)*s;
    unsigned cp = *u;
    int extra = 0;
    if ((cp & 0xE0) == 0xC0) { cp &= 0x1F; extra = 1; }
    else if ((cp & 0xF0) == 0xE0) { cp &= 0x0F; extra = 2; }
    else if ((cp & 0xF8) == 0xF0) { cp &= 0x07; extra = 3; }
    else { (*s)++; return cp; }
    for (int i = 0; i < extra && u[1]; i++) {
        u++;
        cp = (cp << 6) | (*u & 0x3F);
    }
    *s = (const char *)u + 1;
    return cp;
}

static char translit(unsigned cp) {
    switch (cp) {
        case 0x105: return 'a'; case 0x104: return 'A'; /* ą Ą */
        case 0x107: return 'c'; case 0x106: return 'C'; /* ć Ć */
        case 0x119: return 'e'; case 0x118: return 'E'; /* ę Ę */
        case 0x142: return 'l'; case 0x141: return 'L'; /* ł Ł */
        case 0x144: return 'n'; case 0x143: return 'N'; /* ń Ń */
        case 0xF3:  return 'o'; case 0xD3:  return 'O'; /* ó Ó */
        case 0x15B: return 's'; case 0x15A: return 'S'; /* ś Ś */
        case 0x17A: return 'z'; case 0x179: return 'Z'; /* ź Ź */
        case 0x17C: return 'z'; case 0x17B: return 'Z'; /* ż Ż */
        case 0x17E: return 'z'; case 0x17D: return 'Z'; /* ź/ž Ž */
        case 0x2013: case 0x2014: return '-';           /* – — */
        case 0x2026: return '.';                        /* … */
        case 0x2018: case 0x2019: return '\'';          /* ‘ ’ */
        case 0x201C: case 0x201D: return '"';           /* “ ” */
        case 0x2022: return '*';                        /* • */
        case 0x2190: return '<'; case 0x2192: return '>'; /* ← → */
        case 0x2191: return '^'; case 0x2193: return 'v'; /* ↑ ↓ */
        default: return 0;
    }
}

int gz_normalize_ascii(const char *in, char *out, size_t outsz) {
    if (!outsz) return 0;
    size_t o = 0;
    if (!in) { out[0] = 0; return 0; }
    while (*in && o + 1 < outsz) {
        unsigned cp = utf8_next(&in);
        char c;
        if (cp < 0x80) c = (char)cp;
        else {
            c = translit(cp);
            if (!c) c = '?';
        }
        out[o++] = c;
    }
    out[o] = 0;
    return (int)o;
}

static void draw_char(gz_canvas *c, int x, int y, int ch, uint16_t color, int scale) {
    const uint8_t *g = gz_font_glyph(ch);
    for (int row = 0; row < GZ_FONT_H; row++) {
        uint8_t bits = g[row];
        if (!bits) continue;
        for (int col = 0; col < GZ_FONT_W; col++) {
            if (!(bits & (1 << col))) continue;
            if (scale == 1) {
                int px = x + col, py = y + row;
                if (px >= 0 && px < c->w && py >= 0 && py < c->h)
                    c->px[py * c->w + px] = color;
            } else {
                gz_fill_rect(c, x + col * scale, y + row * scale, scale, scale, color);
            }
        }
    }
}

int gz_draw_text(gz_canvas *c, int x, int y, const char *text,
                 uint16_t color, int scale) {
    if (scale < 1) scale = 1;
    char norm[1024];
    gz_normalize_ascii(text, norm, sizeof norm);
    int cx = x;
    for (const char *s = norm; *s; s++) {
        draw_char(c, cx, y, (unsigned char)*s, color, scale);
        cx += GZ_FONT_W * scale;
    }
    return cx - x;
}

int gz_draw_text_clip(gz_canvas *c, int x, int y, int max_w, const char *text,
                      uint16_t color, int scale) {
    if (scale < 1) scale = 1;
    char norm[1024];
    gz_normalize_ascii(text, norm, sizeof norm);
    text = norm;
    int cw = GZ_FONT_W * scale;
    int max_chars = max_w / cw;
    int len = (int)strlen(text);
    if (len <= max_chars)
        return gz_draw_text(c, x, y, text, color, scale);
    if (max_chars < 2) return 0;
    char tmp[1024];
    int keep = max_chars - 1;
    if (keep >= (int)sizeof tmp) keep = (int)sizeof tmp - 1;
    memcpy(tmp, text, (size_t)keep);
    tmp[keep] = 0;
    strcat(tmp, "\x7F"); /* placeholder → rysowany jako '?' jeśli brak glifu */
    /* rysuj ręcznie z kropkami */
    int cx = x;
    for (int i = 0; i < keep; i++) {
        draw_char(c, cx, y, (unsigned char)tmp[i], color, scale);
        cx += cw;
    }
    /* trzy kropki */
    for (int i = 0; i < 3 && i < max_chars - keep; i++) {
        draw_char(c, cx, y, '.', color, scale);
        cx += cw;
    }
    return cx - x;
}

/* ---------------- BMP (do symulatora/testów) ---------------- */

static void put16(unsigned char *p, unsigned v) { p[0] = v & 0xFF; p[1] = (v >> 8) & 0xFF; }
static void put32(unsigned char *p, unsigned v) {
    p[0] = v & 0xFF; p[1] = (v >> 8) & 0xFF; p[2] = (v >> 16) & 0xFF; p[3] = (v >> 24) & 0xFF;
}

int gz_write_bmp(const gz_canvas *c, const char *path) {
    int w = c->w, h = c->h;
    int row_bytes = ((w * 3 + 3) / 4) * 4;
    size_t img = (size_t)row_bytes * h;
    size_t off = 54;
    unsigned char hdr[54];
    memset(hdr, 0, sizeof hdr);
    hdr[0] = 'B'; hdr[1] = 'M';
    put32(hdr + 2, (unsigned)(off + img));
    put32(hdr + 10, (unsigned)off);
    put32(hdr + 14, 40);
    put32(hdr + 18, (unsigned)w);
    put32(hdr + 22, (unsigned)h);
    put16(hdr + 26, 1);
    put16(hdr + 28, 24);
    put32(hdr + 34, (unsigned)img);

    unsigned char *rowbuf = gz_xcalloc((size_t)row_bytes, 1);
    FILE *f = fopen(path, "wb");
    if (!f) { free(rowbuf); return -1; }
    fwrite(hdr, 1, 54, f);
    for (int y = h - 1; y >= 0; y--) {          /* BMP: od dołu */
        memset(rowbuf, 0, (size_t)row_bytes);
        const uint16_t *src = c->px + y * w;
        for (int x = 0; x < w; x++) {
            uint16_t v = src[x];
            uint8_t r = (uint8_t)(((v >> 11) & 0x1F) << 3);
            uint8_t g = (uint8_t)(((v >> 5) & 0x3F) << 2);
            uint8_t b = (uint8_t)((v & 0x1F) << 3);
            rowbuf[x * 3 + 0] = b;
            rowbuf[x * 3 + 1] = g;
            rowbuf[x * 3 + 2] = r;
        }
        fwrite(rowbuf, 1, (size_t)row_bytes, f);
    }
    fclose(f);
    free(rowbuf);
    return 0;
}
