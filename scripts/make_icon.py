#!/usr/bin/env python3
"""Ikona 64x64 PNG (font8x8 wbudowany) dla wpisu .desktop."""
import struct, zlib, re, sys

def load_font(path):
    src = open(path).read()
    body = src[src.index('{'):]
    hexes = re.findall(r'0x([0-9A-Fa-f]{2})', body)
    data = [int(h, 16) for h in hexes]
    return data[:128*8]

def chunk(tag, data):
    c = tag + data
    return struct.pack('>I', len(data)) + c + struct.pack('>I', zlib.crc32(c) & 0xffffffff)

def main():
    font = load_font(sys.argv[1] if len(sys.argv) > 1 else 'vendor/font8x8-master/font8x8_basic.h')
    out = sys.argv[2] if len(sys.argv) > 2 else 'packaging/icon.png'
    W = H = 64
    px = [[(16, 24, 32) for _ in range(W)] for _ in range(H)]
    # akcent: ramka
    for i in range(W):
        for t in range(3):
            px[t][i] = px[H-1-t][i] = px[i][t] = px[i][W-1-t] = (79, 215, 232)
    # tekst "GH" skala 6, centrowany
    scale = 6
    text = "GH"
    tw = len(text) * 8 * scale
    x0 = (W - tw) // 2
    y0 = (H - 8 * scale) // 2
    for ci, ch in enumerate(text):
        g = font[ord(ch)*8:(ord(ch)+1)*8]
        for row in range(8):
            for col in range(8):
                if g[row] & (1 << col):
                    for sy in range(scale):
                        for sx in range(scale):
                            y = y0 + row*scale + sy
                            x = x0 + ci*8*scale + col*scale + sx
                            if 0 <= x < W and 0 <= y < H:
                                px[y][x] = (79, 215, 232)
    raw = b''
    for y in range(H):
        raw += b'\x00' + bytes(v for p in px[y] for v in p)
    ihdr = struct.pack('>IIBBBBB', W, H, 8, 2, 0, 0, 0)
    png = (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', ihdr) +
           chunk(b'IDAT', zlib.compress(raw, 9)) + chunk(b'IEND', b''))
    open(out, 'wb').write(png)
    print(out)

if __name__ == '__main__':
    main()
