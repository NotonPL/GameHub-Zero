#include "gz_font.h"

/* Jedyne miejsce include tego pliku (zawiera nie-static definicję tablicy). */
#include "font8x8_basic.h"

const uint8_t *gz_font_glyph(int ch) {
    if (ch < 0 || ch > 127) ch = '?';
    return (const uint8_t *)font8x8_basic[ch];
}
