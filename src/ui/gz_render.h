/* GameHub Zero — softwarowy render RGB565 (panel 320×170). */
#ifndef GZ_RENDER_H
#define GZ_RENDER_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint16_t *px;     /* RGB565 */
    int w, h;
    int owned;        /* 1 = zwalniaj w free */
} gz_canvas;

static inline uint16_t gz_rgb(uint8_t r, uint8_t g, uint8_t b) {
    return (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}

gz_canvas *gz_canvas_new(int w, int h);
gz_canvas *gz_canvas_wrap(uint16_t *px, int w, int h);   /* nie zwalnia bufora */
void       gz_canvas_free(gz_canvas *c);

void gz_clear(gz_canvas *c, uint16_t color);
void gz_fill_rect(gz_canvas *c, int x, int y, int w, int h, uint16_t color);
void gz_draw_rect(gz_canvas *c, int x, int y, int w, int h, uint16_t color);
void gz_hline(gz_canvas *c, int x, int y, int w, uint16_t color);
void gz_vline(gz_canvas *c, int x, int y, int h, uint16_t color);

/* Normalizacja UTF-8 → ASCII (polskie diakrytyki → litery podstawowe). */
int gz_normalize_ascii(const char *in, char *out, size_t outsz);

/* Tryb szeroki (zh/ja): czcionka CJK 16×16 — włącza go gz_i18n_set.
 * Wysokość linii tekstu: 8 px ASCII, 16 px w trybie szerokim. */
void gz_font_set_wide(int on);
int  gz_font_wide(void);
int  gz_font_line_h(int scale);   /* wysokość wiersza tekstu w px */

/* Tekst; zwraca szerokość w px. scale=1 lub 2 (podwojenie pikseli).
 * Znaki CJK (pismo szerokie) rysowane glifami 16×16; ASCII jak dotąd 8×8
 * (w trybie szerokim wyśrodkowany pionowo w wierszu 16 px). */
int gz_draw_text(gz_canvas *c, int x, int y, const char *text,
                 uint16_t color, int scale);
int gz_text_width(const char *text, int scale);
/* Przycięcie do maks. szerokości (dodaje "…" gdy trzeba). Zwraca szerokość. */
int gz_draw_text_clip(gz_canvas *c, int x, int y, int max_w, const char *text,
                      uint16_t color, int scale);

/* Zapis klatki (BMP 24-bit) — tryb --sim / testy. */
int gz_write_bmp(const gz_canvas *c, const char *path);

#endif
