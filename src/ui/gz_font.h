/* GameHub Zero — font bitmapowy 8×8 (font8x8, Public Domain). */
#ifndef GZ_FONT_API_H
#define GZ_FONT_API_H

#include <stdint.h>
#include <stdbool.h>

/* Wiersz glifu 8 px: bit i = piksel x+i (LSB = lewy). */
const uint8_t *gz_font_glyph(int ch);   /* kod Unicode; brak = '?' */
bool gz_font_has(int ch);               /* true = font MA prawdziwy glif */
#define GZ_FONT_W 8
#define GZ_FONT_H 8
#endif

/* ---- CJK: glify szerokie 16×16 (podzbiór GNU Unifont, OFL/GPL+font exc.)
 * Generowane przez scripts/make_cjk_font.py do gz_font_cjk.c — tylko znaki
 * faktycznie użyte w tłumaczeniach zh/ja (setki, nie tysiące). ---- */
typedef struct {
    unsigned short cp;        /* kod Unicode */
    unsigned short rows[16];  /* 16 wierszy, bit 15 = skrajnie lewy piksel */
} gz_cjk_glyph;

const gz_cjk_glyph *gz_cjk_glyph_find(unsigned cp);  /* NULL = brak glifu */
extern const int GZ_CJK_COUNT;                        /* rozmiar tabeli */
