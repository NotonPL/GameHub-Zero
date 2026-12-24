#!/usr/bin/env python3
"""Konwersja klatek BMP z trybu --sim gamehub-zero do PNG (Python stdlib)."""
import struct, sys, zlib, os

def read_bmp(path):
    with open(path, 'rb') as f:
        d = f.read()
    if d[:2] != b'BM':
        raise ValueError('not BMP')
    off = struct.unpack_from('<I', d, 10)[0]
    w = struct.unpack_from('<i', d, 18)[0]
    h = struct.unpack_from('<i', d, 22)[0]
    bpp = struct.unpack_from('<H', d, 28)[0]
    if bpp != 24:
        raise ValueError('only 24bpp')
    bottom_up = h > 0
    h = abs(h)
    row = ((w * 3 + 3) // 4) * 4
    px = bytearray()
    for y in range(h):
        src_y = (h - 1 - y) if bottom_up else y
        base = off + src_y * row
        line = d[base:base + w * 3]
        px.append(0)
        for x in range(0, w * 3, 3):
            px += bytes((line[x+2], line[x+1], line[x]))
    return w, h, bytes(px)

def write_png(path, w, h, rgb):
    def chunk(tag, data):
        c = tag + data
        return struct.pack('>I', len(data)) + c + struct.pack('>I', zlib.crc32(c) & 0xffffffff)
    ihdr = struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0)
    png = (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', ihdr) +
           chunk(b'IDAT', zlib.compress(rgb, 9)) + chunk(b'IEND', b''))
    with open(path, 'wb') as f:
        f.write(png)

def main():
    src = sys.argv[1]
    dst = sys.argv[2] if len(sys.argv) > 2 else None
    if os.path.isdir(src):
        dst = dst or src.rstrip('/') + '-png'
        os.makedirs(dst, exist_ok=True)
        names = sorted(n for n in os.listdir(src) if n.endswith('.bmp') and n.startswith('frame_'))
        for n in names:
            w, h, rgb = read_bmp(os.path.join(src, n))
            write_png(os.path.join(dst, n.replace('.bmp', '.png')), w, h, rgb)
        print(f'{len(names)} frames -> {dst}')
    else:
        dst = dst or os.path.splitext(src)[0] + '.png'
        w, h, rgb = read_bmp(src)
        write_png(dst, w, h, rgb)
        print(dst)

if __name__ == '__main__':
    main()
