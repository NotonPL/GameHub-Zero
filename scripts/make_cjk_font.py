#!/usr/bin/env python3
"""GameHub Zero — generator podzbioru fontu CJK 16x16.

Źródło: font bitmapowy BDF zgodny z GNU Unifont (np. UnifontExMono-16.bdf
z repo github.com/stgiga/UnifontEX, tag '16'). Wyodrębnia TYLKO glify
znaków CJK faktycznie użytych w źródłach (tłumaczenia zh/ja w gz_i18n.c,
etykiety w UI) i zapisuje src/ui/gz_font_cjk.c.

Użycie:
    python3 scripts/make_cjk_font.py /sciezka/do/UnifontExMono-16.bdf

Licencja glifów: GNU Unifont — OFL 1.1 / GPL2+ z wyjątkiem fontowym
(osadzenie w dokumencie/programie nie obejmuje programu GPL).
"""
import re
import sys
import glob

SRC_FILES = ["src/core/gz_i18n.c", "src/ui/gz_ui.c", "src/ui/gz_render.c"]
OUT = "src/ui/gz_font_cjk.c"
ASCENT = 14   # wiersz bazowy w komórce 16 px (Unifont: 14/2)

def used_codepoints():
    cps = set()
    for f in SRC_FILES:
        try:
            src = open(f, encoding="utf-8").read()
        except OSError:
            continue
        # literalne znaki UTF-8 w źródle
        for ch in src:
            cp = ord(ch)
            if cp >= 0x2E80:
                cps.add(cp)
        # sekwencje \uXXXX w literałach C
        for m in re.finditer(r"\\u([0-9A-Fa-f]{4})", src):
            cp = int(m.group(1), 16)
            if cp >= 0x2E80:
                cps.add(cp)
    return cps

def parse_bdf(path, wanted):
    glyphs = {}
    cp = None
    bbx = None
    rows = []
    in_bitmap = False
    with open(path, encoding="utf-8", errors="replace") as f:
        for line in f:
            line = line.strip()
            if line.startswith("STARTCHAR"):
                cp = None; bbx = None; rows = []
            elif line.startswith("ENCODING"):
                try:
                    cp = int(line.split()[1])
                except (IndexError, ValueError):
                    cp = None
            elif line.startswith("BBX"):
                try:
                    _, w, h, xo, yo = line.split()
                    bbx = (int(w), int(h), int(xo), int(yo))
                except ValueError:
                    bbx = None
            elif line == "BITMAP":
                in_bitmap = True; rows = []
            elif line == "ENDCHAR":
                in_bitmap = False
                if cp in wanted and bbx:
                    glyphs[cp] = (bbx, rows)
                cp = None
            elif in_bitmap:
                rows.append(line)
    return glyphs

def to_cell(bbx, rows):
    w, h, xo, yo = bbx
    cell = [0] * 16
    top = ASCENT - (yo + h)
    nbytes = (w + 7) // 8
    for r, hexline in enumerate(rows[:h]):
        try:
            bits = int(hexline, 16)
        except ValueError:
            continue
        # bit 0 = skrajnie lewy piksel glifu — przesuń na pozycję xo w komórce
        val = 0
        for col in range(w):
            if hexline and (bits >> (8 * nbytes - 1 - col)) & 1:
                x = xo + col
                if 0 <= x < 16:
                    val |= 0x8000 >> x
        y = top + r
        if 0 <= y < 16:
            cell[y] = val
    return cell

def main():
    if len(sys.argv) < 2:
        print(__doc__)
        sys.exit(1)
    wanted = used_codepoints()
    glyphs = parse_bdf(sys.argv[1], wanted)
    missing = sorted(wanted - set(glyphs))
    out = []
    out.append("/* GameHub Zero — glify CJK 16×16 (PODZBIÓR GNU Unifont).\n"
               " * PLIK GENEROWANY: scripts/make_cjk_font.py (źródło: BDF\n"
               " * zgodny z GNU Unifont © Roman Czyborra i inni, licencja\n"
               " * OFL 1.1 / GPL2+ z wyjątkiem fontowym). Nie edytowac recznie. */\n"
               "#include \"gz_font.h\"\n")
    out.append("const int GZ_CJK_COUNT = %d;\n" % len(glyphs))
    out.append("static const gz_cjk_glyph GZ_CJK_GLYPHS[] = {")
    for cp in sorted(glyphs):
        bbx, rows = glyphs[cp]
        cell = to_cell(bbx, rows)
        out.append("    { 0x%04X, { %s } }," %
                   (cp, ", ".join("0x%04X" % v for v in cell)))
    if not glyphs:
        out.append("    { 0, {0} },")
    out.append("};\n")
    out.append("""const gz_cjk_glyph *gz_cjk_glyph_find(unsigned cp) {
    if (GZ_CJK_COUNT <= 0) return 0;
    /* tabela posortowana po cp - wyszukiwanie binarne */
    int lo = 0, hi = GZ_CJK_COUNT - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (GZ_CJK_GLYPHS[mid].cp == cp) return &GZ_CJK_GLYPHS[mid];
        if (GZ_CJK_GLYPHS[mid].cp < cp) lo = mid + 1;
        else hi = mid - 1;
    }
    return 0;
}
""")
    open(OUT, "w", encoding="utf-8").write("\n".join(out))
    print("glifów: %d, brak w foncie: %d %s" %
          (len(glyphs), len(missing),
           " ".join("%04X" % c for c in missing) if missing else ""))
    if missing:
        sys.exit(2)

if __name__ == "__main__":
    main()
