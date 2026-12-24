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

/* ---- tryb szeroki (zh/ja): glify CJK 16×16 ---- */

static int g_wide = 0;

static unsigned utf8_next(const char **s);
static char translit(unsigned cp);

void gz_font_set_wide(int on) { g_wide = on ? 1 : 0; }
int  gz_font_wide(void) { return g_wide; }

int gz_font_line_h(int scale) {
    if (scale < 1) scale = 1;
    return (g_wide ? 16 : GZ_FONT_H) * scale;
}

/* szerokość znaku (narrow=8, wide=16) w px przed skalowaniem */
static int cp_is_wide(unsigned cp) {
    if (cp < 0x2E80) return 0;
    return gz_cjk_glyph_find(cp) != 0;
}

int gz_text_width(const char *text, int scale) {
    int n = 0;
    if (scale < 1) scale = 1;
    if (!text) return 0;
    while (*text) {
        unsigned cp = utf8_next(&text);
        n += (g_wide && cp_is_wide(cp)) ? 16 : GZ_FONT_W;
    }
    return n * scale;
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
        case 0xE1: return 'a'; case 0xC1: return 'A';  /* á Á (es) */
        case 0xE9: return 'e'; case 0xC9: return 'E';  /* é É (es/fr) */
        case 0xED: return 'i'; case 0xCD: return 'I';  /* í Í */
        case 0xFA: return 'u'; case 0xDA: return 'U';  /* ú Ú */
        case 0xFC: return 'u'; case 0xDC: return 'U';  /* ü Ü */
        case 0xF1: return 'n'; case 0xD1: return 'N';  /* ñ Ñ (es) */
        case 0xE0: return 'a'; case 0xC0: return 'A';  /* à À (fr) */
        case 0xE8: return 'e'; case 0xC8: return 'E';  /* è È */
        case 0xEA: return 'e'; case 0xCA: return 'E';  /* ê Ê */
        case 0xEB: return 'e'; case 0xCB: return 'E';  /* ë Ë */
        case 0xEE: return 'i'; case 0xCE: return 'I';  /* î Î */
        case 0xF4: return 'o'; case 0xD4: return 'O';  /* ô Ô */
        case 0xF9: return 'u'; case 0xD9: return 'U';  /* ù Ù */
        case 0xFB: return 'u'; case 0xDB: return 'U';  /* û Û */
        case 0xE7: return 'c'; case 0xC7: return 'C';  /* ç Ç (fr) */
        case 0x153: return 'o'; case 0x152: return 'O'; /* œ Œ (fr) */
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

/* glif szeroki 16×16 (bit 15 = lewy) */
static void draw_wide(gz_canvas *c, int x, int y, const gz_cjk_glyph *g,
                      uint16_t color, int scale) {
    for (int row = 0; row < 16; row++) {
        unsigned bits = g->rows[row];
        if (!bits) continue;
        for (int col = 0; col < 16; col++) {
            if (!(bits & (0x8000u >> col))) continue;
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

/* Rysuje jeden znak (kodpoint) na pozycji cx; zwraca przyrost szerokości.
 * ASCII w trybie szerokim: wyśrodkowany pionowo w wierszu 16 px. */
static int draw_cp(gz_canvas *c, int cx, int y, unsigned cp,
                   uint16_t color, int scale) {
    if (g_wide && cp >= 0x2E80) {
        const gz_cjk_glyph *g = gz_cjk_glyph_find(cp);
        if (g) {
            draw_wide(c, cx, y, g, color, scale);
            return 16 * scale;
        }
    }
    /* Font ma prawdziwe glify (ASCII, Latin-1, PL ąęłń… i strzałki/myślniki
     * z FONT_EXTRA) — używamy ich wprost; transliteracja do ASCII tylko
     * dla znaków, których font nie pokrywa. Wcześniej polskie znaki były
     * tłumaczone na ASCII mimo istniejących glifów (bug: polskie menu bez
     * „ogonków", a „—"/„…"/„„”" jako „?"). */
    if (gz_font_has((int)cp)) {
        draw_char(c, cx, g_wide ? y + 4 * scale : y, (int)cp, color, scale);
        return GZ_FONT_W * scale;
    }
    int ch;
    if (cp < 0x80) ch = (int)cp;
    else {
        char t = translit(cp);
        ch = t ? (unsigned char)t : '?';
    }
    draw_char(c, cx, g_wide ? y + 4 * scale : y, ch, color, scale);
    return GZ_FONT_W * scale;
}

int gz_draw_text(gz_canvas *c, int x, int y, const char *text,
                 uint16_t color, int scale) {
    if (scale < 1) scale = 1;
    int cx = x;
    const char *s = text ? text : "";
    while (*s)
        cx += draw_cp(c, cx, y, utf8_next(&s), color, scale);
    return cx - x;
}

int gz_draw_text_clip(gz_canvas *c, int x, int y, int max_w, const char *text,
                      uint16_t color, int scale) {
    if (scale < 1) scale = 1;
    if (!text) return 0;
    /* zmierz, ile pełnych znaków mieści się w max_w */
    const char *s = text;
    int w = 0, fit = 0;
    const char *cut = text;
    while (*s) {
        const char *prev = s;
        unsigned cp = utf8_next(&s);
        int cw = (g_wide && cp_is_wide(cp)) ? 16 * scale : GZ_FONT_W * scale;
        if (w + cw > max_w) { cut = prev; break; }
        w += cw;
        fit++;
        cut = s;
    }
    int clipped = (*cut != 0);
    if (!clipped)
        return gz_draw_text(c, x, y, text, color, scale);
    /* zbyt długie: zostaw miejsce na wielokropek (3 kropki = 3*8*scale) */
    int dots_w = 3 * GZ_FONT_W * scale;
    int cx = x;
    s = text;
    w = 0;
    while (s < cut) {
        const char *prev = s;
        unsigned cp = utf8_next(&s);
        int cw = (g_wide && cp_is_wide(cp)) ? 16 * scale : GZ_FONT_W * scale;
        if (w + cw + dots_w > max_w) { s = prev; break; }
        cx += draw_cp(c, cx, y, cp, color, scale);
        w += cw;
    }
    for (int i = 0; i < 3 && w + GZ_FONT_W * scale <= max_w; i++) {
        cx += draw_cp(c, cx, y, '.', color, scale);
        w += GZ_FONT_W * scale;
    }
    (void)fit;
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
