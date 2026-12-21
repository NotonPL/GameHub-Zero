/* GameHub Zero — font bitmapowy 8×8 (font8x8, Public Domain). */
#ifndef GZ_FONT_API_H
#define GZ_FONT_API_H

#include <stdint.h>

/* Wiersz glifu 8 px: bit i = piksel x+i (LSB = lewy). */
const uint8_t *gz_font_glyph(int ch);   /* ch<128; inaczej '?' */
#define GZ_FONT_W 8
#define GZ_FONT_H 8
#endif
