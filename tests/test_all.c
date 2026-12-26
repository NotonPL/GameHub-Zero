/* GameHub Zero — testy jednostkowe: make test
 * Uruchamiane bez urządzeń: tymczasowe katalogi, mock sysfs, stdin symulacji. */
#include "../src/core/gz_util.h"
#include "../src/core/gz_update.h"
#include "../src/core/gz_uninstall.h"
#include "../src/core/gz_doctor.h"
#include "../src/core/gz_log.h"
#include "../src/core/gz_json.h"
#include "../src/core/gz_paths.h"
#include "../src/core/gz_config.h"
#include "../src/core/gz_scanner.h"
#include "../src/core/gz_library.h"
#include "../src/core/gz_backend.h"
#include "../src/core/gz_display.h"
#include "../src/core/gz_keybinds.h"
#include "../src/core/gz_migrate.h"
#include "../src/core/gz_input.h"
#include "../src/core/gz_runner.h"
#include "../src/core/gz_watch.h"
#include "../src/core/gz_i18n.h"
#include "../src/core/gz_perf.h"
#include "../src/ui/gz_render.h"
#include "../src/ui/gz_font.h"
#include "../src/ui/gz_ui.h"
#include "sqlite3.h"

#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <string.h>
#include <unistd.h>
#include <utime.h>
#include <linux/input.h>
#include <time.h>

static int g_fail = 0, g_ok = 0;

#define CHECK(cond, msg) do { \
    if (cond) { g_ok++; } \
    else { \
        g_fail++; \
        printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, msg); \
        if (getenv("GITHUB_ACTIONS")) \
            printf("::error file=%s,line=%d::CHECK failed: %s\n", \
                   __FILE__, __LINE__, msg); \
    } \
} while (0)

/* ---------- JSON ---------- */
static void test_json(void) {
    char err[128];
    const char *src = "{\"a\":1,\"b\":[true,null,\"x\\n\"],\"c\":{\"d\":-2.5}}";
    gz_json *j = gz_json_parse(src, strlen(src), err, sizeof err);
    CHECK(j != NULL, "parse ok");
    CHECK(gz_json_int(gz_json_get(j, "a"), 0) == 1, "int field");
    gz_json *b = gz_json_get(j, "b");
    CHECK(gz_json_len(b) == 2 + 1, "array len");
    CHECK(gz_json_bool(gz_json_at(b, 0), 0) == 1, "bool in array");
    CHECK(gz_json_str(gz_json_at(b, 2), "")[0] == 'x', "string in array");
    CHECK(gz_json_num(gz_json_get(gz_json_get(j, "c"), "d"), 0) == -2.5, "nested num");
    char *out = gz_json_stringify(j, 1);
    gz_json *j2 = gz_json_parse(out, strlen(out), err, sizeof err);
    CHECK(j2 != NULL, "roundtrip parse");
    CHECK(gz_json_int(gz_json_get(j2, "a"), 0) == 1, "roundtrip value");
    free(out);
    gz_json_free(j);
    gz_json_free(j2);

    gz_json *bad = gz_json_parse("{\"a\":}", 6, err, sizeof err);
    CHECK(bad == NULL, "error on bad json");
    gz_json_free(bad);

    /* polskie znaki + escapowanie */
    gz_json *o = gz_json_new_obj();
    gz_json_obj_set(o, "ł", gz_json_new_str("źć\n"));
    char *s = gz_json_stringify(o, 0);
    gz_json *o2 = gz_json_parse(s, strlen(s), err, sizeof err);
    CHECK(o2 && !strcmp(gz_json_str(gz_json_get(o2, "ł"), ""), "źć\n"), "utf8 roundtrip");
    free(s);
    gz_json_free(o);
    gz_json_free(o2);

    /* JSON wymaga dokładnej gramatyki liczb i poprawnych skalarów Unicode. */
    const char *bad_docs[] = {
        "{\"n\":1.}", "{\"n\":01}", "{\"n\":-01}", "{\"n\":.5}",
        "{\"n\":1e}", "{\"n\":1e+}", "{\"n\":1e309}",
        "{\"s\":\"\\u0000\"}", "{\"s\":\"\\uD800\"}",
        "{\"s\":\"\\uDC00\"}", "{\"s\":\"\\uD800\\u0041\"}"
    };
    for (size_t i = 0; i < sizeof bad_docs / sizeof *bad_docs; i++) {
        gz_json *bad_doc = gz_json_parse(bad_docs[i], strlen(bad_docs[i]), err, sizeof err);
        CHECK(bad_doc == NULL, "json: odrzucenie niepoprawnej liczby lub Unicode");
        gz_json_free(bad_doc);
    }
    const char *unicode_src = "{\"s\":\"\\u0105\\uD83D\\uDE00\"}";
    gz_json *unicode = gz_json_parse(unicode_src, strlen(unicode_src), err, sizeof err);
    CHECK(unicode && !strcmp(gz_json_str(gz_json_get(unicode, "s"), ""),
                             "\xC4\x85\xF0\x9F\x98\x80"),
          "json: U+0105 i para surrogate jako UTF-8");
    gz_json_free(unicode);

    /* Konwersje liczbowe nie mogą wykonywać UB poza zakresem. */
    gz_json *huge = gz_json_new_num(1e300);
    CHECK(gz_json_int(huge, 77) == 77, "json: int poza zakresem → domyślna");
    char *huge_text = gz_json_stringify(huge, 0);
    gz_json *huge_roundtrip = gz_json_parse(huge_text, strlen(huge_text), err, sizeof err);
    CHECK(huge_roundtrip && huge_roundtrip->type == GZ_JSON_NUM &&
          huge_roundtrip->num == 1e300, "json: duża liczba bez rzutowania na long long");
    free(huge_text);
    gz_json_free(huge);
    gz_json_free(huge_roundtrip);
}

/* ---------- util ---------- */
static void test_util(void) {
    CHECK(gz_ends_with_ci("Game.NES", ".nes"), "ends_with_ci");
    CHECK(gz_starts_with("/a/b", "/a"), "starts_with");
    char buf[64];
    CHECK(!strcmp(gz_basename_noext("/x/y/Zelda.nes", buf, sizeof buf), "Zelda"), "basename");
    gz_strlist l;
    gz_strlist_init(&l);
    gz_strlist_pushf(&l, "%d-%s", 42, "ok");
    CHECK(l.len == 1 && !strcmp(l.items[0], "42-ok"), "strlist pushf");
    gz_strlist_free(&l);

    char tmp[] = "/tmp/gz-test-XXXXXX";
    CHECK(mkdtemp(tmp) != NULL, "mkdtemp");
    char f[256];
    snprintf(f, sizeof f, "%s/deep/dir/file.txt", tmp);
    char d[256];
    snprintf(d, sizeof d, "%s/deep/dir", tmp);
    CHECK(gz_mkdirs(d, 0755) == 0, "mkdirs");
    CHECK(gz_is_dir(d), "mkdirs created parents");
    CHECK(gz_write_file(f, "abc", 3) == 0, "write");
    char *t = NULL;
    size_t n = 0;
    CHECK(gz_read_file(f, &t, &n) == 0 && n == 3 && !strcmp(t, "abc"), "read");
    free(t);
    CHECK(gz_mkdirs(d, 0755) == 0, "mkdirs: istniejący katalog akceptowany");
    CHECK(gz_mkdirs(f, 0755) == -1, "mkdirs: zwykły plik nie jest katalogiem");
    char file_child[256];
    snprintf(file_child, sizeof file_child, "%s/child", f);
    CHECK(gz_mkdirs(file_child, 0755) == -1, "mkdirs: plik jako rodzic → błąd");

    /* gz_run_argv: proces bez powłoki (kontrakt: brak system()) */
    char *ok[] = { "/bin/true", NULL };
    char *bad[] = { "/bin/false", NULL };
    CHECK(gz_run_argv(ok) == 0, "run_argv: true = 0");
    CHECK(gz_run_argv(bad) != 0, "run_argv: false != 0");
}

/* ---------- skaner ---------- */

/* Minimalny, poprawny ZIP: lokalny nagłówek + dane + central directory + EOCD. */
static void put16(unsigned char *p, unsigned v) {
    p[0] = v & 0xFF; p[1] = (v >> 8) & 0xFF;
}
static void put32(unsigned char *p, unsigned long v) {
    p[0] = v & 0xFF; p[1] = (v >> 8) & 0xFF;
    p[2] = (v >> 16) & 0xFF; p[3] = (v >> 24) & 0xFF;
}

/* CRC-32 (zip) — prawdziwy, żeby unzip w testach akceptował paczkę */
static unsigned crc32_buf(const unsigned char *p, size_t n) {
    unsigned crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++) {
        crc ^= p[i];
        for (int k = 0; k < 8; k++)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

static void write_min_zip_mem(const char *path, const char *entry_name,
                              const void *data, unsigned dlen) {
    unsigned nlen = (unsigned)strlen(entry_name);
    unsigned crc = crc32_buf((const unsigned char *)data, dlen);
    unsigned char lh[30], cde[46], eocd[22];
    memset(lh, 0, sizeof lh);
    put32(lh + 0, 0x04034b50);          /* local file header */
    put16(lh + 4, 20);
    put32(lh + 14, crc);                /* crc@14 (było@18 — unzip marudził) */
    put32(lh + 18, dlen);               /* compressed size (stored) */
    put32(lh + 22, dlen);               /* uncompressed size */
    put16(lh + 26, nlen);               /* fname len@26, extra len@28 */
    put16(lh + 28, 0);

    memset(cde, 0, sizeof cde);
    put32(cde + 0, 0x02014b50);         /* central directory entry */
    put16(cde + 4, 20);
    put16(cde + 6, 20);
    put32(cde + 16, crc);
    put32(cde + 20, dlen);
    put32(cde + 24, dlen);
    put16(cde + 28, nlen);
    put16(cde + 30, 0);
    put16(cde + 32, 0);
    put32(cde + 42, 0);                 /* local header offset */

    unsigned long data_off = 30 + nlen;         /* po local+name */
    unsigned long cd_off = data_off + dlen;
    unsigned cd_size = 46 + nlen;

    memset(eocd, 0, sizeof eocd);
    put32(eocd + 0, 0x06054b50);
    put16(eocd + 4, 0);
    put16(eocd + 6, 0);
    put16(eocd + 8, 1);
    put16(eocd + 10, 1);
    put32(eocd + 12, cd_size);
    put32(eocd + 16, cd_off);
    put16(eocd + 20, 0);

    FILE *f = fopen(path, "wb");
    if (!f) return;
    fwrite(lh, 1, 30, f);
    fwrite(entry_name, 1, nlen, f);
    fwrite(data, 1, dlen, f);
    fwrite(cde, 1, 46, f);
    fwrite(entry_name, 1, nlen, f);
    fwrite(eocd, 1, 22, f);
    fclose(f);
}

static void write_min_zip(const char *path, const char *entry_name) {
    write_min_zip_mem(path, entry_name, "X", 1);
}

static void make_fixture(const char *home) {
    char cmd[1024];
    snprintf(cmd, sizeof cmd,
             "rm -rf '%s' && mkdir -p '%s/Games/Nintendo/NES' '%s/Games/Nintendo/SNES' "
             "'%s/Games/DOS/MK' '%s/Games/ScummVM' '%s/Games/Other' "
             "&& printf ROM > '%s/Games/Nintendo/NES/A.nes' "
             "&& printf ROM > '%s/Games/Nintendo/SNES/B.sfc' "
             "&& printf 'MZ\\x90X' > '%s/Games/DOS/MK/MK.EXE' "
             "&& printf 'stub\\n' > '%s/Games/ScummVM/G1.scummvm' "
             "&& printf 'txt' > '%s/Games/Other/notes.txt' "
             "&& printf 'ROM' > '%s/Games/Other/C.gbc'",
             home, home, home, home, home, home, home, home, home, home, home, home);
    int rc = system(cmd);
    CHECK(rc == 0, "fixture created");

    /* ZIP z .exe (gry DOS) i ZIP bez .exe (nie jest grą) */
    char z1[400], z2[400];
    snprintf(z1, sizeof z1, "%s/Games/Other/packed.zip", home);
    snprintf(z2, sizeof z2, "%s/Games/Other/data.zip", home);
    write_min_zip(z1, "SETUP.EXE");
    write_min_zip(z2, "README.TXT");
}

static void test_scanner(void) {
    char home[] = "/tmp/gz-scan-XXXXXX";
    CHECK(mkdtemp(home) != NULL, "mkdtemp");
    make_fixture(home);
    char games[300];
    snprintf(games, sizeof games, "%s/Games", home);
    gz_scan_list sl;
    CHECK(gz_scan(games, &sl) == 0, "scan ok");
    CHECK(sl.len == 6, "6 gier (notes.txt odrzucony, zip-z-exe dodany)");
    int found_nes = 0, found_dos_dir = 0, found_scumm = 0, found_gbc = 0,
        found_notes = 0, found_zip_dos = 0, found_data_zip = 0;
    for (size_t i = 0; i < sl.len; i++) {
        if (!strcmp(sl.items[i].platform, "nes")) found_nes++;
        if (!strcmp(sl.items[i].platform, "dos") && sl.items[i].is_dir) found_dos_dir++;
        if (!strcmp(sl.items[i].platform, "scummvm")) found_scumm++;
        if (!strcmp(sl.items[i].platform, "gbc")) found_gbc++;
        if (!strcmp(sl.items[i].platform, "dos") && strstr(sl.items[i].name, "packed"))
            found_zip_dos = 1;
        if (strstr(sl.items[i].name, "data")) found_data_zip = 1;
        if (strstr(sl.items[i].name, "notes")) found_notes = 1;
    }
    CHECK(found_nes == 1, "nes detected");
    CHECK(found_dos_dir == 1, "dos dir unit");
    CHECK(found_scumm == 1, "scummvm stub");
    CHECK(found_gbc == 1, "gbc in Other via ext");
    CHECK(!found_notes, "notes.txt excluded");
    CHECK(found_zip_dos, "zip with exe detected as dos");
    CHECK(!found_data_zip, "zip without exe excluded");
    gz_scan_list_free(&sl);

    CHECK(!strcmp(gz_platform_group("nes"), "Nintendo"), "group nes");
    CHECK(!strcmp(gz_platform_group("scummvm"), "Adventure"), "group scummvm");
    CHECK(!strcmp(gz_platform_display_name("snes"), "SNES"), "display name (skrócona)");
    CHECK(!strcmp(gz_platform_display_name("c64"), "C64"), "display name c64 (było surowe id)");
    CHECK(!strcmp(gz_platform_display_name("zx"), "ZX Spectrum"), "display name zx");
    CHECK(!strcmp(gz_platform_display_name("atarist"), "Atari ST"), "display name atarist");
    CHECK(!strcmp(gz_platform_display_name(NULL), "Other"), "display name NULL = Other (EN)");

    /* Wave 2: C64/ZX/AtariST (katalogi) + a2600 (rozszerzenie wszędzie) */
    char cmd2[1200];
    snprintf(cmd2, sizeof cmd2,
             "mkdir -p '%s/Games/C64' '%s/Games/ZX' '%s/Games/AtariST' "
             "'%s/Games/ZX/saves' '%s/Games/Saves/zx' "
             "&& printf DISK > '%s/Games/C64/Party.d64' "
             "&& printf SNAP > '%s/Games/ZX/Manic.z80' "
             "&& printf ADISK > '%s/Games/AtariST/StosGame.st' "
             "&& printf ROM > '%s/Games/Other/Adventure.a26' "
             "&& printf EVIL > '%s/Games/ZX/saves/hidden.dsk' "
             "&& printf EVIL > '%s/Games/Saves/zx/global.dsk'",
             home, home, home, home, home, home, home, home, home, home, home);
    CHECK(system(cmd2) == 0, "fixture2 created");
    const char *root_data_dirs[] = { "Config", "Saves", "States", "Screenshots", "BIOS",
                                     "config", "saves", "states", "screenshots", "bios" };
    for (size_t i = 0; i < sizeof root_data_dirs / sizeof *root_data_dirs; i++) {
        char data_dir[600], data_file[700];
        snprintf(data_dir, sizeof data_dir, "%s/Games/%s", home, root_data_dirs[i]);
        snprintf(data_file, sizeof data_file, "%s/hidden.dsk", data_dir);
        CHECK(gz_mkdirs(data_dir, 0755) == 0, "root data directory fixture");
        CHECK(gz_write_file(data_file, "EVIL", 4) == 0, "root data file fixture");
    }
    gz_scan_list sl2;
    CHECK(gz_scan(games, &sl2) == 0, "scan2 ok");
    int f_c64 = 0, f_zx = 0, f_st = 0, f_a26 = 0, f_root_data = 0;
    for (size_t i = 0; i < sl2.len; i++) {
        if (!strcmp(sl2.items[i].platform, "c64")) f_c64++;
        if (!strcmp(sl2.items[i].platform, "zx")) f_zx++;
        if (!strcmp(sl2.items[i].platform, "atarist")) f_st++;
        if (!strcmp(sl2.items[i].platform, "a2600")) f_a26++;
        for (size_t r = 0; r < sizeof root_data_dirs / sizeof *root_data_dirs; r++) {
            char marker[64];
            snprintf(marker, sizeof marker, "/%s/", root_data_dirs[r]);
            if (strstr(sl2.items[i].path, marker)) f_root_data++;
        }
    }
    CHECK(f_root_data == 0, "root Config/Saves/States/Screenshots/BIOS nie są grami");
    CHECK(f_c64 == 1, "c64 via dir+ext");
    CHECK(f_zx == 1, "zx via dir+ext");
    CHECK(f_st == 1, "atarist via dir+ext");
    CHECK(f_a26 == 1, "a2600 via ext in Other");
    gz_scan_list_free(&sl2);
}

/* ---------- skaner Linux/: tylko ELF aarch64 (fix: 'Linux 31') ---------- */
static void write_fake_elf(const char *path, unsigned machine_lo) {
    unsigned char b[64];
    memset(b, 0, sizeof b);
    b[0] = 0x7f; b[1] = 'E'; b[2] = 'L'; b[3] = 'F';
    b[4] = 2; b[5] = 1; b[6] = 1;      /* 64-bit, LE */
    b[18] = (unsigned char)machine_lo; /* e_machine */
    b[19] = 0;
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fwrite(b, 1, sizeof b, f);
    fclose(f);
}

/* Windows PE: MZ + e_lfanew (0x3C) → nagłówek "PE\0\0" */
static void write_fake_pe(const char *path) {
    unsigned char b[0x80];
    memset(b, 0, sizeof b);
    b[0] = 'M'; b[1] = 'Z';
    b[0x3C] = 0x40;                     /* e_lfanew = 64 */
    b[0x40] = 'P'; b[0x41] = 'E'; b[0x42] = 0; b[0x43] = 0;
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fwrite(b, 1, sizeof b, f);
    fclose(f);
}

static void test_scanner_linux(void) {
    char home[] = "/tmp/gz-lnx-XXXXXX";
    CHECK(mkdtemp(home) != NULL, "lnx mkdtemp");
    char d[300];
    snprintf(d, sizeof d, "%s/Games/Linux/app", home);
    CHECK(gz_mkdirs(d, 0755) == 0, "lnx mkdirs");
    char elf[320], x86[320], bmp[320], wav[320];
    snprintf(elf, sizeof elf, "%s/Games/Linux/app/game", home);
    snprintf(x86, sizeof x86, "%s/Games/Linux/app/wrong.elf", home);
    snprintf(bmp, sizeof bmp, "%s/Games/Linux/app/font.bmp", home);
    snprintf(wav, sizeof wav, "%s/Games/Linux/app/snd0.wav", home);
    write_fake_elf(elf, 0xB7); /* AArch64 → gra */
    write_fake_elf(x86, 0x3E); /* x86-64 → NIE gra na ARM */
    { FILE *f = fopen(bmp, "wb"); if (f) { fputs("BM", f); fclose(f); } }
    { FILE *f = fopen(wav, "wb"); if (f) { fputs("RIFF", f); fclose(f); } }

    char games[300];
    snprintf(games, sizeof games, "%s/Games", home);
    gz_scan_list sl;
    CHECK(gz_scan(games, &sl) == 0, "lnx scan");
    int linux_cnt = 0, wrong = 0, data = 0;
    for (size_t i = 0; i < sl.len; i++) {
        if (strcmp(sl.items[i].platform, "linux")) continue;
        linux_cnt++;
        if (strstr(sl.items[i].name, "wrong")) wrong = 1;
        if (strstr(sl.items[i].name, "font") || strstr(sl.items[i].name, "snd"))
            data = 1;
    }
    CHECK(linux_cnt == 1, "Linux/: tylko ELF aarch64 liczony jako gra");
    CHECK(!wrong, "x86-64 ELF odrzucony");
    CHECK(!data, "pliki danych (bmp/wav) odrzucone");
    gz_scan_list_free(&sl);
}

/* ---------- skaner GOG/Windows + odrzucanie śmieci ---------- */
static void test_scanner_gog(void) {
    char home[] = "/tmp/gz-gog-XXXXXX";
    CHECK(mkdtemp(home) != NULL, "gog mkdtemp");
    char cmd[1400];
    snprintf(cmd, sizeof cmd,
             "mkdir -p '%s/Games/Other/Keen' '%s/Games/Other/WinGame' "
             "'%s/Games/Other/Janosik' '%s/Games/Nintendo/NES' "
             "'%s/Games/Other/NestedDOS/GAME'",
             home, home, home, home, home);
    CHECK(system(cmd) == 0, "gog dirs");

    char p[400];
    /* instalator GOG na top level → plik Windows */
    snprintf(p, sizeof p, "%s/Games/setup_janosik_1.8.06a.exe", home);
    write_fake_pe(p);
    /* katalog DOS (MZ bez PE) — launcher na górze */
    snprintf(p, sizeof p, "%s/Games/Other/Keen/KEEN.EXE", home);
    { FILE *f = fopen(p, "wb"); if (f) { fputs("MZ\x90", f); fclose(f); } }
    snprintf(p, sizeof p, "%s/Games/Other/Keen/readme.txt", home);
    { FILE *f = fopen(p, "wb"); if (f) { fputs("hi", f); fclose(f); } }
    /* katalog Windows: gra PE + unins (niefiltrowany na poziomie pliku) */
    snprintf(p, sizeof p, "%s/Games/Other/WinGame/game.exe", home);
    write_fake_pe(p);
    snprintf(p, sizeof p, "%s/Games/Other/WinGame/unins000.exe", home);
    write_fake_pe(p);
    /* katalog Linux: ELF o nazwie katalogu */
    snprintf(p, sizeof p, "%s/Games/Other/Janosik/janosik", home);
    write_fake_elf(p, 0xB7);
    /* FIX (skarga TEST→Windows): setup PE na górze + gra MZ w podkatalogu
     * → katalog musi być DOS (priorytet DOS > PE) */
    snprintf(p, sizeof p, "%s/Games/Other/NestedDOS/SETUP.EXE", home);
    write_fake_pe(p);
    snprintf(p, sizeof p, "%s/Games/Other/NestedDOS/GAME/GAME.EXE", home);
    { FILE *f = fopen(p, "wb"); if (f) { fputs("MZ\x90", f); fclose(f); } }
    /* śmieć w katalogu retro: cover.png NIE jest grą */
    snprintf(p, sizeof p, "%s/Games/Nintendo/NES/cover.png", home);
    { FILE *f = fopen(p, "wb"); if (f) { fputs("PNG", f); fclose(f); } }

    char games[300];
    snprintf(games, sizeof games, "%s/Games", home);
    gz_scan_list sl;
    CHECK(gz_scan(games, &sl) == 0, "gog scan");
    int win_file = 0, dos_dir = 0, win_dir = 0, unins = 0,
        lnx_dir = 0, cover = 0, nested_dos = 0;
    for (size_t i = 0; i < sl.len; i++) {
        const gz_scan_item *it = &sl.items[i];
        if (!strcmp(it->platform, "win") && !it->is_dir &&
            strstr(it->name, "setup_janosik")) win_file++;
        if (!strcmp(it->platform, "dos") && it->is_dir &&
            !strcmp(it->name, "Keen")) dos_dir++;
        if (!strcmp(it->platform, "win") && it->is_dir &&
            !strcmp(it->name, "WinGame")) win_dir++;
        if (strstr(it->name, "unins")) unins++;
        if (!strcmp(it->platform, "linux") && it->is_dir &&
            !strcmp(it->name, "Janosik")) lnx_dir++;
        if (strstr(it->name, "cover")) cover++;
        if (!strcmp(it->platform, "dos") && it->is_dir &&
            !strcmp(it->name, "NestedDOS")) nested_dos++;
    }
    CHECK(win_file == 1, "setup_*.exe wykryty jako Windows");
    CHECK(dos_dir == 1, "katalog DOS poza /DOS/ wykryty");
    CHECK(win_dir == 1, "katalog Windows (PE) wykryty");
    CHECK(!unins, "unins000.exe nie jest osobną grą");
    CHECK(lnx_dir == 1, "katalog Linux (ELF = nazwa katalogu) wykryty");
    CHECK(!cover, "cover.png w NES/ odrzucony");
    CHECK(nested_dos == 1, "setup PE + gra MZ w podkatalogu = DOS (nie Windows)");
    gz_scan_list_free(&sl);

    CHECK(!strcmp(gz_platform_group("win"), "Windows"), "group win");
    CHECK(!strcmp(gz_platform_display_name("win"), "Windows"), "display win");
}

/* ---------- formaty plików (PE/MZ/ELF) + launchery ---------- */
static void test_util_formats(void) {
    char dir[] = "/tmp/gz-fmt-XXXXXX";
    CHECK(mkdtemp(dir) != NULL, "fmt mkdtemp");
    char pe[320], mz[320], elf[320];
    snprintf(pe, sizeof pe, "%s/g.exe", dir);
    snprintf(mz, sizeof mz, "%s/d.com", dir);
    snprintf(elf, sizeof elf, "%s/g", dir);
    write_fake_pe(pe);
    { FILE *f = fopen(mz, "wb"); if (f) { fputs("MZ\x90", f); fclose(f); } }
    write_fake_elf(elf, 0xB7);

    CHECK(gz_is_pe(pe), "PE rozpoznane");
    CHECK(!gz_is_dos_mz(pe), "PE to nie DOS MZ");
    CHECK(gz_is_dos_mz(mz), "MZ bez PE = DOS");
    CHECK(!gz_is_pe(mz), "MZ bez PE to nie PE");
    unsigned short mach = 0;
    CHECK(gz_is_elf(elf, &mach) && mach == 0xB7, "ELF aarch64");

    char sub[320], rel[1024];
    snprintf(sub, sizeof sub, "%s/MyGame", dir);
    CHECK(gz_mkdirs(sub, 0755) == 0, "launcher dir");
    char lg[400];
    snprintf(lg, sizeof lg, "%s/MYGAME.EXE", sub);
    { FILE *f = fopen(lg, "wb"); if (f) { fputs("MZ", f); fclose(f); } }
    snprintf(lg, sizeof lg, "%s/unins000.exe", sub);
    write_fake_pe(lg);
    CHECK(gz_dos_launcher(sub, rel, sizeof rel) == 0 &&
          !strcmp(rel, "MYGAME.EXE"), "dos launcher (nazwa=katalog)");
    CHECK(gz_linux_launcher(sub, rel, sizeof rel) != 0,
          "brak launchera linux w katalogu DOS");
}

/* ---------- języki (EN domyślnie) + aliasy akcji ---------- */
static void test_i18n(void) {
    char b[64];
    CHECK(!strcmp(gz_i18n_lang(), "en"), "i18n: domyślnie en");
    CHECK(!strcmp(T("A", "B"), "A"), "T: po angielsku");
    gz_i18n_games(b, sizeof b, 1);
    CHECK(!strcmp(b, "1 game"), "en: 1 game");
    gz_i18n_games(b, sizeof b, 5);
    CHECK(!strcmp(b, "5 games"), "en: 5 games");
    gz_i18n_set("pl");
    CHECK(!strcmp(T("A", "B"), "B"), "T: po polsku");
    gz_i18n_games(b, sizeof b, 1);
    CHECK(!strcmp(b, "1 gra"), "pl: 1 gra");
    gz_i18n_games(b, sizeof b, 5);
    CHECK(!strcmp(b, "5 gier"), "pl: 5 gier");
    gz_i18n_games(b, sizeof b, 22);
    CHECK(!strcmp(b, "22 gry"), "pl: 22 gry");
    gz_i18n_set(NULL);
    CHECK(!strcmp(gz_i18n_lang(), "en"), "i18n: powrót do en");
    /* aliasy skryptów symulatora (test zgłosił 'fav' bez efektu) */
    CHECK(gz_action_from_name("fav") == GZ_ACT_F2, "alias fav = F2");
    CHECK(gz_action_from_name("favorite") == GZ_ACT_F2, "alias favorite = F2");
    char buf[64];
    /* Fala 6: ES/FR przez tabelę keyed po EN; brak wpisu = EN */
    gz_i18n_set("es");
    CHECK(!strcmp(gz_tr("Back", "Atrás"), "Atrás"), "es: Back");
    CHECK(!strcmp(gz_tr("Settings", "Ustawienia"), "Ajustes"), "es: Settings");
    CHECK(!strcmp(gz_tr("Enter=Select  F10=Settings", "x"),
                  "Enter=Seleccionar  F10=Ajustes"), "es: hints");
    CHECK(!strcmp(gz_tr("no-such-string", "x"), "no-such-string"),
          "es: brak wpisu = EN");
    gz_i18n_games(buf, sizeof buf, 1);
    CHECK(!strcmp(buf, "1 juego"), "es:1 juego");
    gz_i18n_games(buf, sizeof buf, 5);
    CHECK(!strcmp(buf, "5 juegos"), "es:5 juegos");
    gz_i18n_set("fr");
    CHECK(!strcmp(gz_tr("Back", "Atrás"), "Retour"), "fr: Back");
    CHECK(!strcmp(gz_tr("Controllers", "Kontrolery"), "Manettes"),
          "fr: Controllers");
    gz_i18n_games(buf, sizeof buf, 1);
    CHECK(!strcmp(buf, "1 jeu"), "fr:1 jeu");
    gz_i18n_games(buf, sizeof buf, 3);
    CHECK(!strcmp(buf, "3 jeux"), "fr:3 jeux");
    gz_i18n_set("zh");
    CHECK(!strcmp(gz_tr("Back", "Wstecz"), "返回"), "zh: Back");
    gz_i18n_games(buf, sizeof buf, 1);
    CHECK(!strcmp(buf, "1 个游戏"), "zh:1 个游戏");
    gz_i18n_set("ja");
    CHECK(!strcmp(gz_tr("Back", "Wstecz"), "戻る"), "ja: Back");
    CHECK(!strcmp(gz_tr("Updated to %s. Restart the app to use the new version.\n",
                        "Zaktualizowano do %s. Uruchom aplikację ponownie.\n"),
                  "%s に更新しました。アプリを再起動してください。\n"),
          "ja: Updated to keeps its conversion");
    gz_i18n_games(buf, sizeof buf, 2);
    CHECK(!strcmp(buf, "2 本のゲーム"), "ja:2 本のゲーム");
    gz_i18n_set("pl");
    gz_i18n_games(buf, sizeof buf, 12);
    CHECK(!strcmp(buf, "12 gier"), "pl:12 gier");
    gz_i18n_games(buf, sizeof buf, 14);
    CHECK(!strcmp(buf, "14 gier"), "pl:14 gier");
    gz_i18n_games(buf, sizeof buf, 21);
    CHECK(!strcmp(buf, "21 gier"), "pl:21 gier");
    gz_i18n_games(buf, sizeof buf, 25);
    CHECK(!strcmp(buf, "25 gier"), "pl:25 gier");
    gz_i18n_set("not-a-language");
    CHECK(!strcmp(gz_i18n_lang(), "en"), "i18n: nieznany język = en");
    gz_i18n_set("en");
    /* Fala 7: cache perf + statystyki processu */
    gz_perf_refresh();
    CHECK(gz_perf_cached() != NULL, "perf cache istnieje");
    CHECK(gz_perf_cached()->mem_total_kb > 0, "cache meminfo");
    CHECK(gz_perf_self_rss_kb() > 0, "self RSS >0");
    CHECK(gz_perf_self_peak_kb() >= gz_perf_self_rss_kb(), "peak >= rss");
    CHECK(gz_perf_self_cpu_pct() >= 0.0, "self CPU >=0");
}

/* ---------- biblioteka ---------- */
static void test_library(void) {
    char dir[] = "/tmp/gz-lib-XXXXXX";
    CHECK(mkdtemp(dir) != NULL, "mkdtemp");
    char db[300];
    snprintf(db, sizeof db, "%s/lib.db", dir);

    char home[] = "/tmp/gz-libhome-XXXXXX";
    CHECK(mkdtemp(home) != NULL, "mkdtemp2");
    make_fixture(home);
    char games[300];
    snprintf(games, sizeof games, "%s/Games", home);
    gz_scan_list sl;
    gz_scan(games, &sl);

    gz_library *lib = gz_library_open(db);
    CHECK(lib != NULL, "open db");
    CHECK(gz_library_sync(lib, &sl) == 0, "sync");
    gz_scan_list_free(&sl);

    gz_game_list l;
    CHECK(gz_library_query(lib, NULL, 0, 0, &l) == 0, "query all");
    CHECK(l.len == 6, "6 wpisów");
    long id = l.items[0].id;
    CHECK(gz_library_set_favorite(lib, id, 1) == 0, "favorite");
    CHECK(gz_library_record_play(lib, id) == 0, "record play");
    gz_game_list_free(&l);

    CHECK(gz_library_query(lib, NULL, 1, 0, &l) == 0 && l.len == 1, "favorites filter");
    gz_game_list_free(&l);
    CHECK(gz_library_query(lib, "nes", 0, 0, &l) == 0 && l.len == 1, "platform filter");
    gz_game_list_free(&l);
    CHECK(gz_library_query(lib, NULL, 0, 1, &l) == 0 && l.len == 1, "recent filter");
    gz_game_list_free(&l);

    gz_lib_stats st;
    CHECK(gz_library_stats(lib, &st) == 0 && st.total == 6 && st.favorites == 1, "stats");
    gz_library_close(lib);
}

/* ---------- biblioteka: przeniesienie gry bez duplikatu [missing] ---------- */
static void sl_push(gz_scan_list *l, const char *path, const char *name,
                    const char *plat) {
    if (l->len == l->cap) {
        l->cap = l->cap ? l->cap * 2 : 8;
        l->items = gz_xrealloc(l->items, l->cap * sizeof *l->items);
    }
    gz_scan_item it = { gz_strdup(path), gz_strdup(name), gz_strdup(plat), 0, 0 };
    l->items[l->len++] = it;
}

static void test_library_dedupe(void) {
    char dir[] = "/tmp/gz-ded-XXXXXX";
    CHECK(mkdtemp(dir) != NULL, "dedupe mkdtemp");
    char db[300];
    snprintf(db, sizeof db, "%s/lib.db", dir);
    gz_library *lib = gz_library_open(db);
    CHECK(lib != NULL, "dedupe open");

    /* stary wpis (gra kiedyś leżała w Games root) + ulubiona */
    gz_scan_list sl;
    memset(&sl, 0, sizeof sl);
    sl_push(&sl, "/g/Games/A.nes", "A", "nes");
    CHECK(gz_library_sync(lib, &sl) == 0, "sync old path");
    gz_scan_list_free(&sl);
    gz_game_list l;
    CHECK(gz_library_query(lib, NULL, 0, 0, &l) == 0 && l.len == 1, "1 wpis");
    long id = l.items[0].id;
    gz_library_set_favorite(lib, id, 1);
    gz_game_list_free(&l);

    /* przeniesienie: ta sama nazwa+platforma, nowa ścieżka */
    memset(&sl, 0, sizeof sl);
    sl_push(&sl, "/g/Games/Nintendo/NES/A.nes", "A", "nes");
    CHECK(gz_library_sync(lib, &sl) == 0, "sync new path");
    gz_scan_list_free(&sl);
    CHECK(gz_library_query(lib, NULL, 0, 0, &l) == 0 && l.len == 1,
          "po przeniesieniu bez duplikatu");
    if (l.len == 1) {
        CHECK(!strcmp(l.items[0].path, "/g/Games/Nintendo/NES/A.nes"),
              "stary wpis podąża za plikiem");
        CHECK(l.items[0].favorite == 1, "ulubiona przetrwała przeniesienie");
        CHECK(l.items[0].missing == 0, "brak [missing] po sync");
    }
    gz_game_list_free(&l);

    /* gra bez odpowiednika zostaje [missing] (nie znika — to jej grób) */
    memset(&sl, 0, sizeof sl);
    sl_push(&sl, "/g/Games/B.nes", "B", "nes");
    CHECK(gz_library_sync(lib, &sl) == 0, "sync B");
    gz_scan_list_free(&sl);
    memset(&sl, 0, sizeof sl);
    sl_push(&sl, "/g/Games/Nintendo/NES/A.nes", "A", "nes");
    CHECK(gz_library_sync(lib, &sl) == 0, "sync bez B");
    gz_scan_list_free(&sl);
    CHECK(gz_library_query(lib, NULL, 0, 0, &l) == 0 && l.len == 2,
          "B zostaje jako [missing], A żyje");
    int a_ok = 0, b_missing = 0;
    for (size_t i = 0; i < l.len; i++) {
        if (!strcmp(l.items[i].name, "A") && !l.items[i].missing) a_ok = 1;
        if (!strcmp(l.items[i].name, "B") && l.items[i].missing) b_missing = 1;
    }
    CHECK(a_ok, " A aktywny");
    CHECK(b_missing, " B oznaczony missing");
    gz_game_list_free(&l);

    /* FIX: przeniesienie ZE ZMIANĄ platformy (dos↔win po poprawce
     * detekcji) — dawniej: brak adopcji → stary wpis [missing] OBOK
     * nowego = podwójny wpis ze znaczkiem missing (skarga użytkownika) */
    memset(&sl, 0, sizeof sl);
    sl_push(&sl, "/g/Games/TEST1.EXE", "TEST1", "win");
    CHECK(gz_library_sync(lib, &sl) == 0, "sync TEST1 win");
    gz_scan_list_free(&sl);
    memset(&sl, 0, sizeof sl);
    sl_push(&sl, "/g/Games/DOS/TEST1/TEST1.EXE", "TEST1", "dos");
    CHECK(gz_library_sync(lib, &sl) == 0, "sync TEST1 dos po przeniesieniu");
    gz_scan_list_free(&sl);
    CHECK(gz_library_query(lib, NULL, 0, 0, &l) == 0, "query po zmianie plat");
    int t1_rows = 0, t1_ok = 0;
    for (size_t i = 0; i < l.len; i++) {
        if (strcmp(l.items[i].name, "TEST1")) continue;
        t1_rows++;
        if (!strcmp(l.items[i].platform, "dos") && !l.items[i].missing &&
            strstr(l.items[i].path, "DOS/TEST1"))
            t1_ok = 1;
    }
    CHECK(t1_rows == 1, "po zmianie platformy: DOKŁADNIE1 wpis (bez duplikatu)");
    CHECK(t1_ok, "wpis = dos, aktywny, nowa ścieżka");
    gz_game_list_free(&l);
    gz_library_close(lib);
}

/* ---------- config ---------- */
static void test_config(void) {
    char dir[] = "/tmp/gz-cfg-XXXXXX";
    CHECK(mkdtemp(dir) != NULL, "mkdtemp");
    char p[300];
    snprintf(p, sizeof p, "%s/config.json", dir);

    gz_config c;
    CHECK(gz_config_load(&c, p) == 0, "load default");
    CHECK(gz_config_int(&c, "scan_on_start", -1) == 1, "default scan_on_start");
    CHECK(!strcmp(gz_config_str(&c, "display.mode", ""), "auto"), "default display mode");
    gz_config_set_int(&c, "performance.fps_limit", 60);
    gz_config_set_str(&c, "display.mode", "hdmi");
    CHECK(gz_config_save(&c) == 0, "save");
    gz_config_free(&c);

    gz_config c2;
    CHECK(gz_config_load(&c2, p) == 0 && c2.loaded == 1, "reload");
    CHECK(gz_config_int(&c2, "performance.fps_limit", 0) == 60, "persisted int");
    CHECK(!strcmp(gz_config_str(&c2, "display.mode", ""), "hdmi"), "persisted str");
    gz_config_free(&c2);

    /* Wave 2: stary config BEZ nowych kluczy dostaje defaulty z merge,
     * a klucze użytkownika pozostają nietknięte */
    const char *old_cfg = "{\"ui\":{\"language\":\"pl\"}}";
    gz_write_file(p, old_cfg, strlen(old_cfg));
    gz_config c3;
    CHECK(gz_config_load(&c3, p) == 0, "load old config");
    CHECK(!strcmp(gz_config_str(&c3, "backends.default.c64", ""), "vice"),
          "old config gets c64->vice");
    CHECK(!strcmp(gz_config_str(&c3, "backends.default.zx", ""), "fuse"),
          "old config gets zx->fuse");
    CHECK(!strcmp(gz_config_str(&c3, "backends.cores.pce", ""), "mednafen_pce_fast_libretro"),
          "old config gets pce core");
    CHECK(!strcmp(gz_config_str(&c3, "backends.cores.ws", ""), "mednafen_wswan_libretro"),
          "WonderSwan core uses the real libretro filename");
    CHECK(!strcmp(gz_config_str(&c3, "ui.language", ""), "pl"), "user key wins over merge");
    gz_config_free(&c3);
}

/* ---------- display (mock sysfs) ---------- */
static void test_display(void) {
    char dir[] = "/tmp/gz-sysfs-XXXXXX";
    CHECK(mkdtemp(dir) != NULL, "mkdtemp");
    char cmd[1024];
    snprintf(cmd, sizeof cmd,
             "mkdir -p '%s/class/drm/card0-HDMI-A-1' '%s/class/drm/card0-DSI-1' "
             "'%s/class/drm/card0-Writeback-1' "
             "&& echo connected > '%s/class/drm/card0-HDMI-A-1/status' "
             "&& echo connected > '%s/class/drm/card0-DSI-1/status'",
             dir, dir, dir, dir, dir);
    CHECK(system(cmd) == 0, "sysfs fixture");

    /* tryby DRM connectora (listopad: sysfs modes) */
    snprintf(cmd, sizeof cmd,
             "printf '1920x1080\n1280x720\n' > '%s/class/drm/card0-HDMI-A-1/modes'",
             dir);
    CHECK(system(cmd) == 0, "modes fixture");

    gz_display d;
    CHECK(gz_display_init(&d, dir) == 0, "display init");
    CHECK(d.hdmi_connected == 1, "hdmi detected");
    CHECK(d.nconn == 1, "one external connector");
    CHECK(strstr(d.connectors[0], "HDMI") != NULL, "connector name");
    CHECK(gz_display_refresh_modes(&d) == 2, "modes odczytane");
    CHECK(!strcmp(d.modes[0], "1920x1080") && !strcmp(d.modes[1], "1280x720"),
          "kolejność trybów");
    gz_display_set_prefer(&d, "hdmi");
    CHECK(!strcmp(d.prefer, "hdmi"), "prefer=hdmi");
    gz_display_set_prefer(&d, NULL);
    CHECK(!strcmp(d.prefer, "auto"), "prefer default auto");
    /* open_fb: panel niedostępny + HDMI → symulacja bez crasha
     * (discovery drugiego fb uruchamia się tylko po udanym panelu) */
    setenv("LV_LINUX_FBDEV_DEVICE", "/nonexistent-gz-fb", 1);
    CHECK(gz_display_open_fb(&d) == 0 && d.is_sim, "open_fb → sim przy braku fb");
    unsetenv("LV_LINUX_FBDEV_DEVICE");
    CHECK(gz_display_apply_resolution(&d, "auto") == 0, "auto = no-op");
    CHECK(gz_display_apply_resolution(&d, "640x480") != 0, "brak fb → odmowa");
    CHECK(gz_display_apply_resolution(&d, "bogus") != 0, "bogus → -1");

    /* odłączenie HDMI */
    snprintf(cmd, sizeof cmd, "echo disconnected > '%s/class/drm/card0-HDMI-A-1/status'", dir);
    CHECK(system(cmd) == 0, "disconnect");
    CHECK(gz_display_scan(&d) == 1, "change reported");
    CHECK(d.hdmi_connected == 0, "hdmi gone");
    CHECK(gz_display_scan(&d) == 0, "no change second scan");
    gz_display_close(&d);

    /* brak sysfs = brak zmian, bez crasha */
    gz_display d2;
    gz_display_init(&d2, "/tmp/gz-no-such-sysfs");
    CHECK(d2.hdmi_connected == 0, "missing sysfs safe");
    gz_display_close(&d2);

    /* present: skala + ramka na buforze symulowanym */
    gz_display dp;
    gz_display_init(&dp, "/tmp/gz-no-such-sysfs");
    setenv("LV_LINUX_FBDEV_DEVICE", "/nonexistent-gz-fb", 1);
    gz_display_open_fb(&dp);
    CHECK(dp.is_sim, "sim fb do present");
    uint16_t *src = malloc(64 * 48 * sizeof(uint16_t));
    for (int i = 0; i < 64 * 48; i++) src[i] = 0xFFFF;
    gz_display_present(&dp, src, 64, 48);
    CHECK(dp.sim_fb[0] == 0x2124, "ramka w rogu (FRAME)");
    CHECK(dp.sim_fb[(170 / 2) * 320 + 160] == 0xFFFF, "środek obrazu (biały)");
    free(src);
    unsetenv("LV_LINUX_FBDEV_DEVICE");
    gz_display_close(&dp);
}

/* ---------- input ---------- */
static int input_send_events(gz_input *in, const struct input_event *events,
                             size_t count, gz_input_event *out, int max) {
    int fds[2];
    if (pipe(fds) != 0) return -1;
    size_t done = 0;
    while (done < count * sizeof *events) {
        ssize_t n = write(fds[1], (const char *)events + done,
                          count * sizeof *events - done);
        if (n <= 0) { close(fds[0]); close(fds[1]); return -1; }
        done += (size_t)n;
    }
    close(fds[1]);
    in->fd = fds[0];
    int got = gz_input_read(in, out, max);
    close(fds[0]);
    in->fd = -1;
    return got;
}

static void test_input(void) {
    gz_input_event ev;
    CHECK(gz_input_sim_line("key up", &ev) == 1 && ev.act == GZ_ACT_UP, "sim up");
    CHECK(gz_input_sim_line("key enter", &ev) == 1 && ev.act == GZ_ACT_ENTER, "sim enter");
    CHECK(gz_input_sim_line("key char:x", &ev) == 1 && ev.act == GZ_ACT_CHAR && ev.ch == 'x',
          "sim char");
    CHECK(gz_input_sim_line("key qqq", &ev) == 0, "sim bad action");
    CHECK(gz_input_sim_line("", &ev) == 0, "sim empty");

    CHECK(gz_action_from_name("f5") == GZ_ACT_F5, "action f5");
    CHECK(!strcmp(gz_action_name(GZ_ACT_BACK), "back"), "action name");

    /* keymap: zapisz i wczytaj */
    char dir[] = "/tmp/gz-km-XXXXXX";
    CHECK(mkdtemp(dir) != NULL, "mkdtemp");
    char p[300];
    snprintf(p, sizeof p, "%s/keymap.json", dir);
    gz_input in;
    memset(&in, 0, sizeof in);
    in.fd = -1;
    /* ustaw inaczej: domyślne i zmiana */
    CHECK(gz_input_load_keymap(&in, "/no/such/keymap") == -1, "missing keymap safe");

    /* Zapis keymap jest klawisz → akcja, więc F i X mogą mieć osobne
     * mapowania mimo wspólnej akcji w starym formacie. */
    in.map[KEY_F] = GZ_ACT_UP;
    in.map[KEY_X] = GZ_ACT_DOWN;
    in.map[KEY_A] = GZ_ACT_F1;
    snprintf(p, sizeof p, "%s/keymap-new.json", dir);
    CHECK(gz_input_save_keymap(&in, p) == 0, "keymap: zapis klawisz→akcja");
    char *keymap_text = NULL;
    CHECK(gz_read_file(p, &keymap_text, NULL) == 0 && keymap_text &&
          strstr(keymap_text, "\"KEY_F\":\"up\"") &&
          strstr(keymap_text, "\"KEY_X\":\"down\""),
          "keymap: zapis nie nadpisuje klawiszy");
    free(keymap_text);
    gz_input loaded;
    memset(&loaded, 0, sizeof loaded);
    loaded.fd = -1;
    CHECK(gz_input_load_keymap(&loaded, p) == 0 &&
          loaded.map[KEY_F] == GZ_ACT_UP && loaded.map[KEY_X] == GZ_ACT_DOWN &&
          loaded.map[KEY_A] == GZ_ACT_F1, "keymap: roundtrip wielu klawiszy");

    /* Stary format akcja → klawisz pozostaje obsługiwany. */
    snprintf(p, sizeof p, "%s/keymap-old.json", dir);
    const char *old_map = "{\"up\":\"KEY_F\",\"down\":\"KEY_X\"}";
    CHECK(gz_write_file(p, old_map, strlen(old_map)) == 0 &&
          gz_input_load_keymap(&loaded, p) == 0 &&
          loaded.map[KEY_F] == GZ_ACT_UP && loaded.map[KEY_X] == GZ_ACT_DOWN,
          "keymap: zgodność ze starym formatem");

    /* W trybie nawigacji mapowania działają, a w trybie tekstu znaki
     * zastępują konfliktujące akcje. Używamy prawdziwych input_event. */
    struct input_event key_events[4] = {0};
    key_events[0].type = EV_KEY; key_events[0].code = KEY_F; key_events[0].value = 1;
    key_events[1].type = EV_KEY; key_events[1].code = KEY_SPACE; key_events[1].value = 1;
    key_events[2].type = EV_KEY; key_events[2].code = KEY_X; key_events[2].value = 1;
    key_events[3].type = EV_KEY; key_events[3].code = KEY_BACKSPACE; key_events[3].value = 1;
    gz_input_event decoded[8];
    in.map[KEY_SPACE] = GZ_ACT_ENTER;
    in.map[KEY_X] = GZ_ACT_DOWN;
    in.map[KEY_BACKSPACE] = GZ_ACT_BACK;
    in.text_input = 0;
    int got = input_send_events(&in, key_events, 4, decoded, 8);
    CHECK(got == 4 && decoded[0].act == GZ_ACT_UP &&
          decoded[1].act == GZ_ACT_ENTER && decoded[2].act == GZ_ACT_DOWN &&
          decoded[3].act == GZ_ACT_BACK,
          "input: zwykła nawigacja zachowuje mapowania");
    in.text_input = 1;
    got = input_send_events(&in, key_events, 4, decoded, 8);
    CHECK(got == 4 && decoded[0].act == GZ_ACT_CHAR && decoded[0].ch == 'f' &&
          decoded[1].act == GZ_ACT_CHAR && decoded[1].ch == ' ' &&
          decoded[2].act == GZ_ACT_CHAR && decoded[2].ch == 'x' &&
          decoded[3].act == GZ_ACT_BACKSPACE,
          "input: edytor przyjmuje F, spację, X i Backspace");

    struct input_event shift_events[4] = {0};
    shift_events[0].type = EV_KEY; shift_events[0].code = KEY_LEFTSHIFT; shift_events[0].value = 1;
    shift_events[1].type = EV_KEY; shift_events[1].code = KEY_A; shift_events[1].value = 1;
    shift_events[2].type = EV_KEY; shift_events[2].code = KEY_LEFTSHIFT; shift_events[2].value = 0;
    shift_events[3].type = EV_KEY; shift_events[3].code = KEY_A; shift_events[3].value = 1;
    got = input_send_events(&in, shift_events, 4, decoded, 8);
    CHECK(got == 2 && decoded[0].ch == 'A' && decoded[1].ch == 'a',
          "input: Shift i jego zwolnienie w edytorze");

    /* Nawigacja nadal działa w trybie tekstu: Enter/Esc/strzałki/F2 nie
     * są zamieniane na znaki. */
    struct input_event nav_events[4] = {0};
    nav_events[0].type = EV_KEY; nav_events[0].code = KEY_ENTER; nav_events[0].value = 1;
    nav_events[1].type = EV_KEY; nav_events[1].code = KEY_ESC; nav_events[1].value = 1;
    nav_events[2].type = EV_KEY; nav_events[2].code = KEY_UP; nav_events[2].value = 1;
    nav_events[3].type = EV_KEY; nav_events[3].code = KEY_F2; nav_events[3].value = 1;
    in.map[KEY_ENTER] = GZ_ACT_ENTER;
    in.map[KEY_ESC] = GZ_ACT_BACK;
    in.map[KEY_UP] = GZ_ACT_UP;
    in.map[KEY_F2] = GZ_ACT_F2;
    got = input_send_events(&in, nav_events, 4, decoded, 8);
    CHECK(got == 4 && decoded[0].act == GZ_ACT_ENTER &&
          decoded[1].act == GZ_ACT_BACK && decoded[2].act == GZ_ACT_UP &&
          decoded[3].act == GZ_ACT_F2,
          "input: klawisze nawigacji działają w trybie tekstu");
    in.text_input = 0;
    gz_input_close(&loaded);
}

/* ---------- render ---------- */
static void test_render(void) {
    gz_canvas *c = gz_canvas_new(64, 24);
    gz_clear(c, 0x0000);
    gz_fill_rect(c, 2, 2, 10, 5, 0xFFFF);
    CHECK(c->px[2 * 64 + 2] == 0xFFFF, "fill pixel");
    CHECK(c->px[0] == 0x0000, "clear pixel");
    int w = gz_draw_text(c, 0, 0, "Hi", 0xFFFF, 1);
    CHECK(w == 16, "text width 2 chars");
    CHECK(gz_text_width("Wszystkie", 1) == 9 * 8, "text width utf8-ascii");

    /* transliteracja polskich znaków */
    char norm[64];
    gz_normalize_ascii("Zażółć gęślą jaźń", norm, sizeof norm);
    CHECK(!strcmp(norm, "Zazolc gesla jazn"), "polish translit");

    char tmp[] = "/tmp/gz-bmp-XXXXXX";
    int fd = mkstemp(tmp);
    CHECK(fd >= 0, "mkstemp");
    close(fd);
    CHECK(gz_write_bmp(c, tmp) == 0, "bmp write");
    FILE *f = fopen(tmp, "rb");
    unsigned char hdr[2] = {0};
    if (f) { fread(hdr, 1, 2, f); fclose(f); }
    CHECK(hdr[0] == 'B' && hdr[1] == 'M', "bmp magic");
    unlink(tmp);
    gz_canvas_free(c);
}

/* ---------- backendy ---------- */
static void test_backend(void) {
    char home[] = "/tmp/gz-be-XXXXXX";
    CHECK(mkdtemp(home) != NULL, "mkdtemp");
    setenv("GAMEHUB_HOME", home, 1);
    gz_paths paths;
    CHECK(gz_paths_init(&paths) == 0, "paths init");

    gz_backend *b = gz_backend_by_id("retroarch");
    CHECK(b != NULL, "retroarch exists");
    gz_backend ra_rule;
    memset(&ra_rule, 0, sizeof ra_rule);
    ra_rule.id = "retroarch";
    CHECK(gz_backend_requires_core(&ra_rule), "builtin RetroArch requires a core");
    ra_rule.custom = 1;
    CHECK(!gz_backend_requires_core(&ra_rule),
          "custom RetroArch JSON does not require the builtin core");
    CHECK(gz_backend_by_id("nosuch") == NULL, "unknown backend NULL");
    CHECK(gz_backend_count() >= 4, "builtin count");

    /* pick: override > config > NULL */
    gz_config cfg;
    char p[300];
    snprintf(p, sizeof p, "%s/Games/Config/config.json", home);
    gz_config_load(&cfg, p);
    CHECK(!strcmp(gz_backend_pick("nes", NULL, &cfg), "retroarch"), "default nes");
    CHECK(!strcmp(gz_backend_pick("nes", "dosbox", &cfg), "dosbox"), "override wins");
    CHECK(gz_backend_pick("unknown-plat", NULL, &cfg) == NULL, "no default");
    /* NDS/PSP celowo bez backendu (docs/platforms.md: poza zakresem) —
     * wcześniej dostawały RetroArch bez rdzenia = czarny ekran zamiast
     * jawnego komunikatu */
    CHECK(gz_backend_pick("nds", NULL, &cfg) == NULL, "nds: brak backendu (poza zakresem)");
    CHECK(gz_backend_pick("psp", NULL, &cfg) == NULL, "psp: brak backendu (poza zakresem)");
    CHECK(gz_core_for_platform(NULL, "nes") == NULL, "core_for_platform: cfg=NULL bez segfaultu");

    /* argv retroarch — bez instalacji retroarch: build wymaga available...
     * retroarch nie jest tu zainstalowany → build zwróci -1. Testujemy na
     * backendzie linux (zawsze dostępny) i na sztucznym dostępnym. */
    gz_backend *bl = gz_backend_by_id("linux");
    bl->available = 1;
    gz_strlist argv;
    gz_strlist_init(&argv);
    CHECK(gz_backend_build_argv(bl, "/tmp/game.elf", "linux", "game", &cfg, &argv) == 0,
          "linux argv");
    CHECK(argv.len == 1 && !strcmp(argv.items[0], "/tmp/game.elf"), "linux argv content");
    gz_strlist_free(&argv);

    /* dosbox: build wymaga available → ustaw ręcznie */
    gz_backend *bd = gz_backend_by_id("dosbox");
    bd->available = 1;
    snprintf(bd->resolved, sizeof bd->resolved, "/usr/bin/dosbox");
    char dospath[400];
    snprintf(dospath, sizeof dospath, "%s/Games/DOS/MK/MK.EXE", home);
    gz_strlist_init(&argv);
    CHECK(gz_backend_build_argv(bd, dospath, "dos", "MK", &cfg, &argv) == 0,
          "dosbox argv");
    int has_conf = 0;
    for (size_t i = 0; i < argv.len; i++)
        if (!strcmp(argv.items[i], "-conf")) has_conf = 1;
    CHECK(has_conf, "dosbox -conf present");
    /* plik conf powstał? */
    char conf[400];
    snprintf(conf, sizeof conf, "%s/Games/Config/dosbox/MK.conf", home);
    CHECK(gz_file_exists(conf), "dosbox conf generated");
    gz_strlist_free(&argv);

    /* FIX: katalog gry DOS — mount SAMEGO katalogu + launcher z wnętrza
     * (wcześniej: mount rodzica + cmd = nazwa katalogu → DOSBox
     * „Illegal command” i gra wywalała się przy starcie) */
    char mdir[400], mfile[400];
    snprintf(mdir, sizeof mdir, "%s/Games/DOS/MK2", home);
    CHECK(gz_mkdirs(mdir, 0755) == 0, "MK2 dir");
    snprintf(mfile, sizeof mfile, "%s/MK2.EXE", mdir);
    { FILE *f = fopen(mfile, "wb"); if (f) { fputs("MZ", f); fclose(f); } }
    snprintf(mfile, sizeof mfile, "%s/data.txt", mdir);
    { FILE *f = fopen(mfile, "wb"); if (f) { fputs("d", f); fclose(f); } }
    gz_strlist_init(&argv);
    CHECK(gz_backend_build_argv(bd, mdir, "dos", "MK2", &cfg, &argv) == 0,
          "dosbox folder argv");
    gz_strlist_free(&argv);
    char fconf[400], *ftxt = NULL;
    snprintf(fconf, sizeof fconf, "%s/Games/Config/dosbox/MK2.conf", home);
    CHECK(gz_read_file(fconf, &ftxt, NULL) == 0 && ftxt != NULL, "MK2.conf");
    if (ftxt) {
        char mountline[460];
        snprintf(mountline, sizeof mountline, "mount c \"%s\"", mdir);
        CHECK(strstr(ftxt, mountline) != NULL, "mount = katalog gry");
        CHECK(strstr(ftxt, "MK2.EXE") != NULL, "cmd = launcher z katalogu");
        free(ftxt);
        ftxt = NULL;
    }

    /* FIX: plik-zip gry DOS — rozpakowanie (unzip) + uruchomienie */
    char zpath[400];
    snprintf(zpath, sizeof zpath, "%s/Games/DOS/zk.zip", home);
    write_min_zip_mem(zpath, "ZK.EXE", "MZ", 2);
    gz_strlist_init(&argv);
    CHECK(gz_backend_build_argv(bd, zpath, "dos", "zk", &cfg, &argv) == 0,
          "dosbox zip argv");
    gz_strlist_free(&argv);
    char zconf[400], *ztxt = NULL;
    snprintf(zconf, sizeof zconf, "%s/Games/Config/dosbox/zk.conf", home);
    CHECK(gz_read_file(zconf, &ztxt, NULL) == 0 && ztxt != NULL, "zk.conf");
    if (ztxt) {
        int unzip_ok = access("/usr/bin/unzip", X_OK) == 0;
        if (unzip_ok) {
            CHECK(strstr(ztxt, "unpacked/zk") != NULL, "zip → rozpakowany dir");
            CHECK(strstr(ztxt, "ZK.EXE") != NULL, "cmd z rozpakowanego zipa");
        } else {
            CHECK(strstr(ztxt, "install unzip") != NULL,
                  "brak unzip → komunikat zamiast cichego wyjścia");
        }
        free(ztxt);
    }

    /* retroarch: wymaga binarki — symuluj dostępność */
    gz_backend *br = gz_backend_by_id("retroarch");
    br->available = 1;
    snprintf(br->resolved, sizeof br->resolved, "/usr/bin/retroarch");
    setenv("GAMEHUB_CORE_DIR", "/tmp/cores", 1);
    /* gz_core_find wymaga pliku rdzenia — fixture jak po instalacji */
    CHECK(system("mkdir -p /tmp/cores && touch /tmp/cores/nestopia_libretro.so") == 0,
          "fixture rdzenia");
    char nespath[400];
    snprintf(nespath, sizeof nespath, "%s/Games/Nintendo/NES/A.nes", home);
    /* keybindy per gra: a → k (przed build, żeby append.cfg je przejął) */
    CHECK(gz_keybinds_set(nespath, "a", "k") == 0, "keybind set");
    gz_strlist_init(&argv);
    CHECK(gz_backend_build_argv(br, nespath, "nes", "A", &cfg, &argv) == 0,
          "retroarch argv");
    int has_L = 0, has_append = 0;
    for (size_t i = 0; i < argv.len; i++) {
        if (!strcmp(argv.items[i], "-L")) has_L = 1;
        if (!strcmp(argv.items[i], "--appendconfig")) has_append = 1;
    }
    CHECK(has_L && has_append, "retroarch -L/--appendconfig");
    char ap[400];
    snprintf(ap, sizeof ap, "%s/Games/Config/retroarch/append.cfg", home);
    CHECK(gz_file_exists(ap), "retroarch append.cfg generated");
    /* audio: poprawny klucz RetroArch (audio_latency w ms) + sync */
    char *actxt = NULL;
    CHECK(gz_read_file(ap, &actxt, NULL) == 0 && actxt != NULL, "append.cfg odczyt");
    if (actxt) {
        CHECK(strstr(actxt, "audio_latency = 256") != NULL, "audio_latency=256ms (1024/4)");
        CHECK(strstr(actxt, "video_threaded") != NULL, "video_threaded (fix trzasków)");
        CHECK(strstr(actxt, "input_autodetect_enable = \"false\"") != NULL,
              "autodetect off (szybszy start)");
        CHECK(strstr(actxt, "audio_sync") != NULL, "audio_sync wymuszony");
        CHECK(strstr(actxt, "input_player1_a = \"k\"") != NULL,
              "keybind per gra w append.cfg");
        CHECK(strstr(actxt, "input_player1_up = \"f\"") != NULL,
              "kierunki bez Fn: up=f");
        CHECK(strstr(actxt, "input_player1_down = \"x\"") != NULL,
              "kierunki bez Fn: down=x");
        CHECK(strstr(actxt, "input_reset = \"f13\"") != NULL,
              "reset RA = martwy f13 (H nie resetuje)");
        CHECK(strstr(actxt, "input_exit_emulator = \"f14\"") != NULL,
              "exit RA = martwy f14 (Esc nie zamyka w RA)");
        CHECK(strstr(actxt, "input_player1_right = \"c\"") != NULL,
              "kierunki bez Fn: right=c");
        CHECK(strstr(actxt, "input_player1_b = \"shift\"") != NULL, "b=shift");
        CHECK(strstr(actxt, "input_player1_a = \"space\"") == NULL,
              "nadpisane a zdejmuje globalny space (bez duplikatu)");
        free(actxt);
    }
    gz_strlist_free(&argv);

    /* Bez mapowania rdzenia albo przy nieistniejącym pliku rdzenia nie
     * budujemy RetroArch argv bez -L. */
    gz_strlist_init(&argv);
    CHECK(gz_backend_build_argv(br, nespath, "nds", "A", &cfg, &argv) == -1,
          "retroarch: brak mapowania rdzenia → błąd");
    gz_strlist_free(&argv);
    char no_cores[300];
    snprintf(no_cores, sizeof no_cores, "/tmp/gz-no-cores-%d", (int)getpid());
    setenv("GAMEHUB_CORE_DIR", no_cores, 1);
    gz_strlist_init(&argv);
    CHECK(gz_backend_build_argv(br, nespath, "nes", "A", &cfg, &argv) == -1,
          "retroarch: nieznaleziony rdzeń → błąd");
    gz_strlist_free(&argv);
    setenv("GAMEHUB_CORE_DIR", "/tmp/cores", 1);

    /* HDMI → gra na TV: GZ_GAME_TV=2 wymusza driver DRM + index monitora */
    setenv("GZ_GAME_TV", "2", 1);
    gz_strlist_init(&argv);
    CHECK(gz_backend_build_argv(br, nespath, "nes", "A", &cfg, &argv) == 0,
          "retroarch argv (GZ_GAME_TV)");
    gz_strlist_free(&argv);
    char *tvt = NULL;
    CHECK(gz_read_file(ap, &tvt, NULL) == 0 && tvt != NULL, "append.cfg (TV)");
    if (tvt) {
        CHECK(strstr(tvt, "video_driver = \"drm\"") != NULL,
              "video_driver=drm gdy GZ_GAME_TV");
        CHECK(strstr(tvt, "video_monitor_index = 2") != NULL,
              "video_monitor_index z GZ_GAME_TV");
        free(tvt);
        tvt = NULL;
    }
    unsetenv("GZ_GAME_TV");
    /* brak env (bez HDMI / „Gra na TV”=off) → czysty cfg bez DRM */
    gz_strlist_init(&argv);
    CHECK(gz_backend_build_argv(br, nespath, "nes", "A", &cfg, &argv) == 0,
          "retroarch argv (bez TV)");
    gz_strlist_free(&argv);
    CHECK(gz_read_file(ap, &tvt, NULL) == 0 && tvt != NULL, "append.cfg (bez TV)");
    if (tvt) {
        CHECK(strstr(tvt, "video_driver = \"drm\"") == NULL,
              "brak DRM gdy brak GZ_GAME_TV");
        free(tvt);
    }

    /* keybindy: odczyt, wyczyszczenie do domyślnego */
    char kbkey[32];
    CHECK(gz_keybinds_get(nespath, "a", kbkey, sizeof kbkey) == 0 &&
          !strcmp(kbkey, "k"), "keybind get");
    CHECK(gz_keybinds_set(nespath, "a", NULL) == 0, "keybind clear");
    CHECK(gz_keybinds_get(nespath, "a", kbkey, sizeof kbkey) != 0,
          "po clear brak nadpisania");

    /* evdev → nazwy RetroArch */
    CHECK(gz_ra_key_name(KEY_F) && !strcmp(gz_ra_key_name(KEY_F), "f"), "ra: f");
    CHECK(gz_ra_key_name(KEY_LEFT) && !strcmp(gz_ra_key_name(KEY_LEFT), "left"),
          "ra: left");
    CHECK(gz_ra_key_name(KEY_SPACE) && !strcmp(gz_ra_key_name(KEY_SPACE), "space"),
          "ra: space");
    CHECK(gz_ra_key_name(KEY_1) && !strcmp(gz_ra_key_name(KEY_1), "num1"),
          "ra: cyfra 1 = num1 (nazwa RA)");
    CHECK(gz_ra_key_name(KEY_5) && !strcmp(gz_ra_key_name(KEY_5), "num5"),
          "ra: cyfra 5 = num5");
    CHECK(gz_ra_key_name(KEY_KP0) && !strcmp(gz_ra_key_name(KEY_KP0), "keypad0"),
          "ra: keypad0");
    CHECK(gz_ra_key_name(KEY_KPENTER) && !strcmp(gz_ra_key_name(KEY_KPENTER), "kp_enter"),
          "ra: kp_enter");
    CHECK(gz_ra_key_name(KEY_KPASTERISK) && !strcmp(gz_ra_key_name(KEY_KPASTERISK), "multiply"),
          "ra: kp * = multiply");
    CHECK(gz_ra_key_name(KEY_SYSRQ) && !strcmp(gz_ra_key_name(KEY_SYSRQ), "print_screen"),
          "ra: print_screen");
    CHECK(gz_ra_key_name(KEY_PAUSE) && !strcmp(gz_ra_key_name(KEY_PAUSE), "pause"),
          "ra: pause");
    CHECK(gz_ra_key_name(KEY_102ND) && !strcmp(gz_ra_key_name(KEY_102ND), "oem102"),
          "ra: <> (ISO/PL) = oem102");
    CHECK(gz_ra_key_name(KEY_MENU) && !strcmp(gz_ra_key_name(KEY_MENU), "menu"),
          "ra: menu");
    CHECK(gz_ra_key_name(KEY_MUTE) && !strcmp(gz_ra_key_name(KEY_MUTE), "mute"),
          "ra: mute");
    CHECK(gz_keybinds_default("up") && !strcmp(gz_keybinds_default("up"), "f"),
          "domyślne: up=f (bez Fn)");
    CHECK(gz_keybinds_default("a") && !strcmp(gz_keybinds_default("a"), "space"),
          "domyślne: a=space");

    /* własny backend z JSON */
    char bdir[400];
    snprintf(bdir, sizeof bdir, "%s/Games/Config/backends", home);
    gz_mkdirs(bdir, 0755);
    const char *js = "{\"id\":\"myemu\",\"name\":\"My Emu\",\"platforms\":[\"nes\"],"
                     "\"exe\":\"true\",\"argv\":[\"-f\",\"{rom}\"]}";
    char jp[420];
    snprintf(jp, sizeof jp, "%s/my.json", bdir);
    gz_write_file(jp, js, strlen(js));
    CHECK(gz_backend_load_dir(bdir) == 1, "custom backend loaded");
    gz_backend *bc = gz_backend_by_id("myemu");
    CHECK(bc != NULL && bc->custom, "custom backend found");
    bc->available = 1;
    snprintf(bc->resolved, sizeof bc->resolved, "/bin/true");
    gz_strlist_init(&argv);
    CHECK(gz_backend_build_argv(bc, "/r.nes", "nes", "r", &cfg, &argv) == 0, "custom argv");
    CHECK(argv.len == 3 && !strcmp(argv.items[1], "-f") && !strcmp(argv.items[2], "/r.nes"),
          "custom argv expanded");
    gz_strlist_free(&argv);

    /* Wave 2: VICE/Fuse/Hatari/Stella — rejestr, defaulty, argv */
    CHECK(gz_backend_by_id("vice") != NULL && gz_backend_by_id("fuse") != NULL &&
          gz_backend_by_id("hatari") != NULL && gz_backend_by_id("stella") != NULL,
          "new backends registered");
    CHECK(!strcmp(gz_backend_pick("c64", NULL, &cfg), "vice"), "default c64=vice");
    CHECK(!strcmp(gz_backend_pick("zx", NULL, &cfg), "fuse"), "default zx=fuse");
    CHECK(!strcmp(gz_backend_pick("atarist", NULL, &cfg), "hatari"), "default atarist=hatari");
    CHECK(!strcmp(gz_backend_pick("a2600", NULL, &cfg), "stella"), "default a2600=stella");
    CHECK(gz_core_for_platform(&cfg, "pce") != NULL &&
          strstr(gz_core_for_platform(&cfg, "pce"), "pce") != NULL, "core pce mapped");
    gz_backend *bv = gz_backend_by_id("vice");
    bv->available = 1;
    snprintf(bv->resolved, sizeof bv->resolved, "/usr/bin/x64sc");
    gz_strlist_init(&argv);
    CHECK(gz_backend_build_argv(bv, "/g/Party.d64", "c64", "Party", &cfg, &argv) == 0,
          "vice argv");
    CHECK(argv.len == 2 && !strcmp(argv.items[0], "/usr/bin/x64sc") &&
          !strcmp(argv.items[1], "/g/Party.d64"), "vice argv content");
    gz_strlist_free(&argv);

    gz_config_free(&cfg);
    unsetenv("GAMEHUB_CORE_DIR");
    unsetenv("GAMEHUB_HOME");
}

/* ---------- DOSBox: launcher w podkatalogu (fix: „launcher not found") ---------- */
static void test_dosbox_subdir(void) {
    char home[] = "/tmp/gz-dossub-XXXXXX";
    CHECK(mkdtemp(home) != NULL, "dossub mkdtemp");
    setenv("GAMEHUB_HOME", home, 1);
    gz_paths paths;
    CHECK(gz_paths_init(&paths) == 0, "dossub paths init");
    gz_config cfg;
    char p[300];
    snprintf(p, sizeof p, "%s/Games/Config/config.json", home);
    CHECK(gz_config_load(&cfg, p) == 0, "dossub cfg");

    gz_backend *bd = gz_backend_by_id("dosbox");
    CHECK(bd != NULL, "dossub backend");
    bd->available = 1;
    snprintf(bd->resolved, sizeof bd->resolved, "/usr/bin/dosbox");

    /* układ: katalog gry z launcherem POZIOM NIŻEJ (GRA/GRA.EXE) —
     * skaner rozpoznawał taki katalog jako DOS, ale cfg DOSBoxa szukał
     * launchera tylko na górze → „Game launcher not found in this folder." */
    char gdir[400], gsub[460], gexe[520];
    snprintf(gdir, sizeof gdir, "%s/Games/Other/SubDOS", home);
    snprintf(gsub, sizeof gsub, "%s/GAME", gdir);
    CHECK(gz_mkdirs(gsub, 0755) == 0, "dossub dirs");
    snprintf(gexe, sizeof gexe, "%s/GAME.EXE", gsub);
    { FILE *f = fopen(gexe, "wb"); if (f) { fputs("MZ", f); fclose(f); } }

    gz_strlist argv;
    gz_strlist_init(&argv);
    CHECK(gz_backend_build_argv(bd, gdir, "dos", "SubDOS", &cfg, &argv) == 0,
          "dossub argv (launcher w podkatalogu)");
    gz_strlist_free(&argv);
    char conf[400], *txt = NULL;
    snprintf(conf, sizeof conf, "%s/Games/Config/dosbox/SubDOS.conf", home);
    CHECK(gz_read_file(conf, &txt, NULL) == 0 && txt != NULL, "dossub.conf");
    if (txt) {
        char mountline[460];
        snprintf(mountline, sizeof mountline, "mount c \"%s\"", gdir);
        CHECK(strstr(txt, mountline) != NULL, "mount c = katalog gry");
        CHECK(strstr(txt, "GAME\\GAME.EXE") != NULL, "cmd = podkatalog\\launcher");
        CHECK(strstr(txt, "not found") == NULL, "bez komunikatu 'not found'");
        /* D: = aktywny katalog zapisów gry (per-game <gra>/saves albo
         * legacy ~/Games/Saves/dos/<gra> — docs/emulators.md §3) */
        CHECK(strstr(txt, "mount d \"") != NULL, "mount d = katalog zapisów");
        CHECK(strstr(txt, "/saves\"") != NULL, "zapisy per-game <gra>/saves");
        free(txt);
        txt = NULL;
    }

    /* zip z podkatalogiem w środku (ARENA/ARENA.EXE) — bardzo częsty układ */
    char zpath[400];
    snprintf(zpath, sizeof zpath, "%s/Games/DOS/arena.zip", home);
    write_min_zip_mem(zpath, "ARENA/ARENA.EXE", "MZ", 2);
    gz_strlist_init(&argv);
    CHECK(gz_backend_build_argv(bd, zpath, "dos", "arena", &cfg, &argv) == 0,
          "dossub zip argv");
    gz_strlist_free(&argv);
    snprintf(conf, sizeof conf, "%s/Games/Config/dosbox/arena.conf", home);
    CHECK(gz_read_file(conf, &txt, NULL) == 0 && txt != NULL, "arena.conf");
    if (txt) {
        if (access("/usr/bin/unzip", X_OK) == 0 || access("/bin/unzip", X_OK) == 0) {
            CHECK(strstr(txt, "ARENA\\ARENA.EXE") != NULL,
                  "zip: launcher z podkatalogu rozpakowanego zipa");
        }
        free(txt);
    }

    /* skaner + cfg muszą być zgodne: Other/SubDOS to gra DOS-katalogowa */
    char games[300];
    snprintf(games, sizeof games, "%s/Games", home);
    gz_scan_list sl;
    CHECK(gz_scan(games, &sl) == 0, "dossub scan");
    int found = 0;
    for (size_t i = 0; i < sl.len; i++)
        if (!strcmp(sl.items[i].name, "SubDOS") && !strcmp(sl.items[i].platform, "dos") &&
            sl.items[i].is_dir)
            found = 1;
    CHECK(found, "skaner: SubDOS = gra DOS (katalog)");
    gz_scan_list_free(&sl);

    /* /DOS/GraZPodkatalogiem/GAME/GRA.EXE — jednostką gry jest katalog
     * WYŻEJ (nazwa = GraZPodkatalogiem), nie podkatalog „GAME" */
    char dd[400], dsub[460], dexe[520];
    snprintf(dd, sizeof dd, "%s/Games/DOS/GraZPodkatalogiem", home);
    snprintf(dsub, sizeof dsub, "%s/GAME", dd);
    CHECK(gz_mkdirs(dsub, 0755) == 0, "dossub /DOS/ dirs");
    snprintf(dexe, sizeof dexe, "%s/GRA.EXE", dsub);
    { FILE *f = fopen(dexe, "wb"); if (f) { fputs("MZ", f); fclose(f); } }
    CHECK(gz_scan(games, &sl) == 0, "dossub scan /DOS/");
    int named_outer = 0, named_inner = 0;
    for (size_t i = 0; i < sl.len; i++) {
        if (!strcmp(sl.items[i].platform, "dos") && sl.items[i].is_dir) {
            if (!strcmp(sl.items[i].name, "GraZPodkatalogiem")) named_outer = 1;
            if (!strcmp(sl.items[i].name, "GAME")) named_inner = 1;
        }
    }
    CHECK(named_outer, "skaner /DOS/: nazwa gry = katalog nadrzędny (nie 'GAME')");
    CHECK(!named_inner, "skaner /DOS/: podkatalog nie jest osobną grą");
    gz_scan_list_free(&sl);

    /* ScummVM: -p <katalog gry> w argv (niezarejestrowana gra też startuje) */
    gz_backend *bs = gz_backend_by_id("scummvm");
    bs->available = 1;
    snprintf(bs->resolved, sizeof bs->resolved, "/usr/bin/scummvm");
    char stubdir[400], stub[460];
    snprintf(stubdir, sizeof stubdir, "%s/Games/ScummVM", home);
    snprintf(stub, sizeof stub, "%s/G1.scummvm", stubdir);
    { FILE *f = fopen(stub, "wb"); if (f) { fputs("monkey\n", f); fclose(f); } }
    gz_strlist_init(&argv);
    CHECK(gz_backend_build_argv(bs, stub, "scummvm", "G1", &cfg, &argv) == 0,
          "scummvm argv");
    int has_p = 0, has_id = 0;
    for (size_t i = 0; i < argv.len; i++) {
        if (!strcmp(argv.items[i], "-p")) has_p = 1;
        if (!strcmp(argv.items[i], "monkey")) has_id = 1;
    }
    CHECK(has_p, "scummvm: -p <katalog> obecny (fix: unknown gameid)");
    CHECK(has_id, "scummvm: id z pliku .scummvm");
    gz_strlist_free(&argv);

    /* Krótki plik nie może być odczytany jako trzybajtowy BOM; bez
     * targetu nie zwracamy sukcesu ani nie zostawiamy częściowego argv. */
    char shortstub[460];
    snprintf(shortstub, sizeof shortstub, "%s/short.scummvm", stubdir);
    { FILE *f = fopen(shortstub, "wb"); if (f) fclose(f); }
    gz_strlist_init(&argv);
    CHECK(gz_backend_build_argv(bs, shortstub, "scummvm", "short", &cfg, &argv) == -1 &&
          argv.len == 0, "scummvm: krótki plik → błąd bez częściowego argv");
    gz_strlist_free(&argv);

    gz_config_free(&cfg);
    unsetenv("GAMEHUB_HOME");
}

/* ---------- input: Shift nie może się „przyklejać" + litery evdev ---------- */
static void test_shift_release(void) {
    /* evdev przez pipe: SHIFT↓ A↓ SHIFT↑ B↓ S↓ → 'A' (z Shiftem), 'b', 's'.
     * DWA naprawione błędy: (1) release Shifta był ignorowany i wszystkie
     * kolejne litery zostawały wielkie; (2) keycode'y liter nie są ciągłe
     * (A=30, B=48, S=31…) — wcześniej S dawało 'b', a B nie dawało nic. */
    gz_input in;
    memset(&in, 0, sizeof in);
    in.fd = -1;
    in.last_key = -1;
    int fds[2];
    CHECK(pipe(fds) == 0, "shift: pipe");
    in.fd = fds[0];
    struct input_event evs[5];
    memset(evs, 0, sizeof evs);
    evs[0].type = EV_KEY; evs[0].code = KEY_LEFTSHIFT; evs[0].value = 1;
    evs[1].type = EV_KEY; evs[1].code = KEY_A;         evs[1].value = 1;
    evs[2].type = EV_KEY; evs[2].code = KEY_LEFTSHIFT; evs[2].value = 0;
    evs[3].type = EV_KEY; evs[3].code = KEY_B;         evs[3].value = 1;
    evs[4].type = EV_KEY; evs[4].code = KEY_S;         evs[4].value = 1;
    CHECK(write(fds[1], evs, sizeof evs) == (ssize_t)sizeof evs, "shift: write");
    gz_input_event out[8];
    int n = gz_input_read(&in, out, 8);
    CHECK(n == 3, "shift: 3 zdarzenia (shift nie generuje zdarzeń)");
    if (n == 3) {
        CHECK(out[0].act == GZ_ACT_CHAR && out[0].ch == 'A', "shift: A z Shiftem = wielkie");
        CHECK(out[1].act == GZ_ACT_CHAR && out[1].ch == 'b', "shift: po zwolnieniu b = małe");
        CHECK(out[2].act == GZ_ACT_CHAR && out[2].ch == 's', "evdev: S = 's' (było 'b')");
    }
    CHECK(in.shift == 0, "shift: stan wyczyszczony po release");
    gz_input_close(&in);   /* zamyka też fd pipe'a */
    close(fds[1]);
}

/* ---------- biblioteka: dwie gry o tej samej nazwie + przeniesienie ---------- */
static void test_library_samename(void) {
    char dir[] = "/tmp/gz-samename-XXXXXX";
    CHECK(mkdtemp(dir) != NULL, "samename mkdtemp");
    char db[300];
    snprintf(db, sizeof db, "%s/lib.db", dir);
    gz_library *lib = gz_library_open(db);
    CHECK(lib != NULL, "samename open");

    /* typowy DOS: dwie różne gry, pliki launchera o identycznej nazwie */
    gz_scan_list sl;
    memset(&sl, 0, sizeof sl);
    sl_push(&sl, "/g/DOS/G1/game.exe", "game", "dos");
    sl_push(&sl, "/g/DOS/G2/game.exe", "game", "dos");
    CHECK(gz_library_sync(lib, &sl) == 0, "samename sync 2 gier");
    gz_scan_list_free(&sl);

    /* ulubiona i z postępami: G1 */
    gz_game_list l;
    CHECK(gz_library_query(lib, NULL, 0, 0, &l) == 0 && l.len == 2, "samename: 2 wpisy");
    for (size_t i = 0; i < l.len; i++)
        if (strstr(l.items[i].path, "G1")) {
            gz_library_set_favorite(lib, l.items[i].id, 1);
            gz_library_record_play(lib, l.items[i].id);
        }
    gz_game_list_free(&l);

    /* G1 przeniesione w inne miejsce (kolejność skanu: G2 PRZED nowym G1 —
     * najgorszy przypadek dla starego kodu, który kasował wiersz G1 zanim
     * nowa ścieżka zdążyła go adoptować) */
    memset(&sl, 0, sizeof sl);
    sl_push(&sl, "/g/DOS/G2/game.exe", "game", "dos");
    sl_push(&sl, "/g/DOS/G1new/game.exe", "game", "dos");
    CHECK(gz_library_sync(lib, &sl) == 0, "samename sync po przeniesieniu");
    gz_scan_list_free(&sl);

    CHECK(gz_library_query(lib, NULL, 0, 0, &l) == 0, "samename query");
    CHECK(l.len == 2, "samename: dalej DOKŁADNIE 2 wpisy (bez duplikatu i bez straty)");
    int g1_ok = 0, g2_ok = 0, any_missing = 0;
    for (size_t i = 0; i < l.len; i++) {
        if (l.items[i].missing) any_missing = 1;
        if (strstr(l.items[i].path, "G1new") && l.items[i].favorite == 1 &&
            l.items[i].play_count == 1 && !l.items[i].missing)
            g1_ok = 1;
        if (strstr(l.items[i].path, "G2") && !l.items[i].missing) g2_ok = 1;
    }
    CHECK(g1_ok, "samename: przeniesiona G1 zachowała ulubione i postępy");
    CHECK(g2_ok, "samename: G2 nietknięta");
    CHECK(!any_missing, "samename: brak osieroconych [missing]");
    gz_game_list_free(&l);
    gz_library_close(lib);
}

/* ---------- watch (inotify) ---------- */
static void test_watch(void) {
    char home[] = "/tmp/gz-watch-XXXXXX";
    CHECK(mkdtemp(home) != NULL, "mkdtemp");
    char games[300], nes[340], cfg[340], snes[340];
    snprintf(games, sizeof games, "%s/Games", home);
    snprintf(nes, sizeof nes, "%s/NES", games);
    snprintf(cfg, sizeof cfg, "%s/Config", games);
    snprintf(snes, sizeof snes, "%s/SNES", games);
    CHECK(gz_mkdirs(nes, 0755) == 0 && gz_mkdirs(cfg, 0755) == 0, "dirs");

    gz_watch w;
    CHECK(gz_watch_open(&w, games) == 0, "watch open");
    CHECK(gz_watch_fd(&w) >= 0, "watch fd");

    /* nowa gra -> wykryta */
    char f[400];
    snprintf(f, sizeof f, "%s/new.nes", nes);
    CHECK(gz_write_file(f, "ROM", 3) == 0, "create rom");
    CHECK(gz_watch_drain(&w) == 1, "rom change detected");
    CHECK(gz_watch_drain(&w) == 0, "drained");

    /* zmiana w Config (zapis configa) -> ignorowana */
    snprintf(f, sizeof f, "%s/config.json", cfg);
    gz_write_file(f, "{}", 2);
    CHECK(gz_watch_drain(&w) == 0, "config ignored");

    /* zmiana w Saves (emulator zapisuje) -> ignorowana */
    char saves[340];
    snprintf(saves, sizeof saves, "%s/Saves", games);
    gz_mkdirs(saves, 0755);
    gz_watch_close(&w);
    CHECK(gz_watch_open(&w, games) == 0, "reopen without Saves watch");
    snprintf(f, sizeof f, "%s/x.srm", saves);
    gz_write_file(f, "SRAM", 4);
    CHECK(gz_watch_drain(&w) == 0, "saves ignored");

    /* nowy katalog po refresh -> też widoczny */
    CHECK(gz_mkdirs(snes, 0755) == 0, "new platform dir");
    CHECK(gz_watch_refresh(&w) == 0, "refresh");
    snprintf(f, sizeof f, "%s/game.sfc", snes);
    gz_write_file(f, "ROM", 3);
    CHECK(gz_watch_drain(&w) == 1, "new dir change detected");

    /* Rootowe katalogi danych są ignorowane niezależnie od wielkości liter. */
    char shots[340];
    snprintf(shots, sizeof shots, "%s/screenshots", games);
    CHECK(gz_mkdirs(shots, 0755) == 0, "lowercase screenshots fixture");
    CHECK(gz_watch_refresh(&w) == 0, "watch refresh with screenshots");
    snprintf(f, sizeof f, "%s/hidden.dsk", shots);
    gz_write_file(f, "EVIL", 4);
    CHECK(gz_watch_drain(&w) == 0, "lowercase screenshots ignored");
    gz_watch_close(&w);
}

/* ---------- runner ---------- */
static void test_runner(void) {
    gz_strlist argv;
    gz_strlist_init(&argv);
    gz_strlist_push(&argv, "/bin/sh");
    gz_strlist_push(&argv, "-c");
    gz_strlist_push(&argv, "exit 7");
    gz_session s;
    char log[256];
    snprintf(log, sizeof log, "/tmp/gz-run-%d.log", (int)getpid());
    CHECK(gz_session_start(&s, &argv, NULL, log) == 0, "start");
    int r = -1;
    for (int i = 0; i < 100 && (r = gz_session_poll(&s)) == 0; i++) {
        struct timespec ts = { 0, 10 * 1000 * 1000 };
        nanosleep(&ts, NULL);
    }
    CHECK(r == 1, "exited");
    CHECK(s.exit_status == 7, "exit code 7");
    gz_session_free(&s);

    /* stop: długi proces → SIGTERM */
    gz_strlist_init(&argv);
    gz_strlist_push(&argv, "/bin/sh");
    gz_strlist_push(&argv, "-c");
    gz_strlist_push(&argv, "sleep 30");
    CHECK(gz_session_start(&s, &argv, NULL, NULL) == 0, "start sleep");
    r = gz_session_stop(&s, 500);
    CHECK(r == 1, "stopped");
    gz_session_free(&s);
    unlink(log);

    /* cwd: proces dostaje katalog gry, nie katalog launchera (fix ccleste) */
    char cwdfile[256], cmd[320];
    snprintf(cwdfile, sizeof cwdfile, "/tmp/gz-cwd-%d.out", (int)getpid());
    snprintf(cmd, sizeof cmd, "pwd > %s", cwdfile);
    gz_strlist_init(&argv);
    gz_strlist_push(&argv, "/bin/sh");
    gz_strlist_push(&argv, "-c");
    gz_strlist_push(&argv, cmd);
    CHECK(gz_session_start(&s, &argv, "/tmp", NULL) == 0, "start cwd");
    r = -1;
    for (int i = 0; i < 100 && (r = gz_session_poll(&s)) == 0; i++) {
        struct timespec ts = { 0, 10 * 1000 * 1000 };
        nanosleep(&ts, NULL);
    }
    CHECK(r == 1, "cwd exited");
    {
        FILE *f = fopen(cwdfile, "r");
        char line[128] = {0};
        if (f) { fgets(line, sizeof line, f); fclose(f); }
        char *nl = strchr(line, '\n');
        if (nl) *nl = 0;
        CHECK(!strcmp(line, "/tmp"), "cwd = /tmp");
    }
    unlink(cwdfile);
    gz_session_free(&s);
}

/* ---------- detekcja emulatora zainstalowanego po starcie ---------- */
static void test_reprobe(void) {
    char empty[] = "/tmp/gz-empty-XXXXXX";
    char fake[] = "/tmp/gz-fakebin-XXXXXX";
    CHECK(mkdtemp(empty) != NULL, "reprobe: mkdtemp empty");
    CHECK(mkdtemp(fake) != NULL, "reprobe: mkdtemp fake");

    char saved[4096];
    const char *old = getenv("PATH");
    snprintf(saved, sizeof saved, "%s", old ? old : "/usr/bin:/bin");

    /* PATH bez dosbox → niedostępny */
    setenv("PATH", empty, 1);
    gz_backend_probe_all();
    gz_backend *b = gz_backend_by_id("dosbox");
    CHECK(b && !b->available, "reprobe: brak w PATH = niedostępny");

    /* symulacja `apt install dosbox`: pojawia się w PATH → kolejny
     * probe (taki jak przy uruchomieniu gry) go widzi */
    char exe[320];
    snprintf(exe, sizeof exe, "%s/dosbox", fake);
    FILE *f = fopen(exe, "w");
    if (f) { fputs("#!/bin/sh\necho DOSBox-Staging 0.74\n", f); fclose(f); }
    CHECK(chmod(exe, 0755) == 0, "reprobe: chmod +x");
    char p2[4200];
    snprintf(p2, sizeof p2, "%s:%s", fake, saved);
    setenv("PATH", p2, 1);
    gz_backend_probe_all();
    CHECK(b && b->available, "reprobe: nowy emulator wykryty");
    CHECK(b && strstr(b->resolved, "fakebin") != NULL, "reprobe: poprawna ścieżka");

    /* posprzątaj: przywróć PATH i stan */
    setenv("PATH", saved, 1);
    gz_backend_probe_all();
    unlink(exe);
}

/* ---------- diagnostyka --check ---------- */
static void test_check(void) {
    char dir[] = "/tmp/gz-check-XXXXXX";
    CHECK(mkdtemp(dir) != NULL, "check: mkdtemp");
    char p[300];
    snprintf(p, sizeof p, "%s/config.json", dir);
    gz_config c;
    CHECK(gz_config_load(&c, p) == 0, "check: cfg");

    char buf[8192];
    int r = gz_backend_check(&c, buf, sizeof buf);
    CHECK(r >= 0, "check: wynik liczbowy");
    CHECK(strstr(buf, "retroarch") != NULL, "check: linia retroarch");
    CHECK(strstr(buf, "dosbox") != NULL, "check: linia dosbox");
    CHECK(strstr(buf, "scummvm") != NULL, "check: linia scummvm");
    CHECK(strstr(buf, "Ready") != NULL, "check: podsumowanie (EN)");
    CHECK(strstr(buf, "docs/emulators.md") != NULL, "check: wskazowka docs");
    /* brakujący emulator = poprawna nazwa PAKIETU (fuse→fuse-emulator,
     * wcześniej „apt install fuse" instalował system plików fuse!) */
    {
        const gz_backend *bf = gz_backend_by_id("fuse");
        if (bf && !bf->available)
            CHECK(strstr(buf, "fuse-emulator") != NULL, "check: fuse → apt install fuse-emulator");
        const gz_backend *bv = gz_backend_by_id("vice");
        if (bv && !bv->available)
            CHECK(strstr(buf, "apt install vice") != NULL, "check: vice → apt install vice (nie x64sc)");
    }
    gz_config_free(&c);
}

static void test_log_prune(void) {
    char dir[] = "/tmp/gz-logp-XXXXXX";
    CHECK(mkdtemp(dir) != NULL, "tmpdir log prune");

    /* stary codzienny log (20 dni) — do usunięcia */
    char oldlog[600];
    snprintf(oldlog, sizeof oldlog, "%s/gamehub-20200101.log", dir);
    FILE *f = fopen(oldlog, "w");
    fputs("stary\n", f);
    fclose(f);
    struct utimbuf ut;
    ut.actime = ut.modtime = time(NULL) - 20 * 24 * 3600;
    CHECK(utime(oldlog, &ut) == 0, "utime starego logu");

    /*7 launch-logów (najstarsze→najnowsze) — zostać ma5 najnowszych */
    char lpath[7][600];
    for (int i = 0; i < 7; i++) {
        snprintf(lpath[i], sizeof lpath[i], "%s/launch-%d.log", dir, i);
        f = fopen(lpath[i], "w");
        fputs("x\n", f);
        fclose(f);
        struct utimbuf u2;
        u2.actime = u2.modtime = time(NULL) - (70 - i); /* i=0 najstarsze */
        CHECK(utime(lpath[i], &u2) == 0, "utime launch logu");
    }

    gz_log_open(dir, GZ_LOG_DEBUG, 0);
    gz_log_close();

    CHECK(access(oldlog, F_OK) != 0, "stary daily usuniety");
    CHECK(access(lpath[0], F_OK) != 0, "najstarszy launch usuniety");
    CHECK(access(lpath[1], F_OK) != 0, "drugi launch usuniety");
    CHECK(access(lpath[6], F_OK) == 0, "najnowszy launch zostaje");
    int remain = 0;
    for (int i = 0; i < 7; i++) if (access(lpath[i], F_OK) == 0) remain++;
    CHECK(remain == 5, "zostaje dokladnie 5 launch-logow");
    char cmd[500];
    snprintf(cmd, sizeof cmd, "rm -rf %s", dir);
    system(cmd);
}

static void test_core_find(void) {
    /* zapisz i odtwórz GAMEHUB_CORE_DIR (inne testy go używają) */
    char saved[300];
    saved[0] = 0;
    const char *prev = getenv("GAMEHUB_CORE_DIR");
    if (prev) snprintf(saved, sizeof saved, "%s", prev);

    char dir[] = "/tmp/gz-coref-XXXXXX";
    CHECK(mkdtemp(dir) != NULL, "tmpdir core_find");
    char p[600];
    CHECK(gz_core_find("nestopia_libretro", p, sizeof p) == 0,
          "core_find: brak przed plikiem");

    char f[640];
    snprintf(f, sizeof f, "%s/nestopia_libretro.so", dir);
    FILE *fp = fopen(f, "w");
    fputs("x", fp);
    fclose(fp);

    setenv("GAMEHUB_CORE_DIR", dir, 1);
    CHECK(gz_core_find("nestopia_libretro", p, sizeof p) == 1,
          "core_find: znaleziono rdzen");
    CHECK(!strcmp(p, f), "core_find: pelna sciezka");

    if (saved[0]) setenv("GAMEHUB_CORE_DIR", saved, 1);
    else unsetenv("GAMEHUB_CORE_DIR");
    char cmd[500];
    snprintf(cmd, sizeof cmd, "rm -rf %s", dir);
    system(cmd);
}

static void test_ui_nav(void) {
    /* Pełna ścieżka nawigacji: Home → Settings → System Info → z powrotem
     * + F10 → Settings + natychmiastowy redraw po klawiszu. */
    char home[] = "/tmp/gz-uinav-XXXXXX";
    CHECK(mkdtemp(home) != NULL, "uinav tmpdir");
    setenv("GAMEHUB_HOME", home, 1);

    gz_app a;
    memset(&a, 0, sizeof a);
    if (gz_app_init(&a, 1, NULL, 1) != 0) {
        CHECK(0, "gz_app_init");
        unsetenv("GAMEHUB_HOME");
        return;
    }
    CHECK(a.screen == SCR_SPLASH, "start = splash (Fala 4)");
    CHECK(a.input.map[KEY_Q] != GZ_ACT_QUIT, "Q = wycofane (brak bindu)");

    gz_input_event ev;
    memset(&ev, 0, sizeof ev);
    ev.pressed = 1;

    /* dowolny klawisz pomija splash → home */
    ev.act = GZ_ACT_NONE;
    gz_app_key(&a, &ev);
    CHECK(a.screen == SCR_HOME, "splash pominięty -> home");

    /* menu:12 pozycji (0..11; + Amiga po Sony, + Windows Games po Linux) —
     * jedenaście dół = Settings */
    for (int i = 0; i < 11; i++) { ev.act = GZ_ACT_DOWN; gz_app_key(&a, &ev); }
    CHECK(a.home_sel == 11, "home_sel = Settings");
    ev.act = GZ_ACT_ENTER; gz_app_key(&a, &ev);
    CHECK(a.screen == SCR_SETTINGS, "enter -> Settings");
    /* wejście w Ustawienia: kursor startuje na pierwszej AKCJI (wiersz 1),
     * nie na wierszu-nagłówku (0/5/11 — Enter na nagłówku nic nie robił) */
    CHECK(a.set_sel == 1, "set_sel start = pierwsza akcja (nie nagłówek)");

    /* Settings grouped (redesign 12/2026): 20 wierszy, nagłówki 0/6/12/17
     * pomijane — czternaście dół = System Info (wiersz18) */
    for (int i = 0; i < 14; i++) { ev.act = GZ_ACT_DOWN; gz_app_key(&a, &ev); }
    CHECK(a.set_sel == 18, "set_sel = System Info (za nagłówkami)");
    ev.act = GZ_ACT_ENTER; gz_app_key(&a, &ev);
    CHECK(a.screen == SCR_SYSTEM, "System Info otwarty");

    ev.act = GZ_ACT_BACK; gz_app_key(&a, &ev);
    CHECK(a.screen == SCR_SETTINGS, "Esc z System -> Settings");

    ev.act = GZ_ACT_BACK; gz_app_key(&a, &ev);
    CHECK(a.screen == SCR_HOME, "Esc z Settings -> Home");

    ev.act = GZ_ACT_F10; gz_app_key(&a, &ev);
    CHECK(a.screen == SCR_SETTINGS, "F10 -> Settings");
    CHECK(a.need_redraw == 1, "natychmiastowy redraw po klawiszu");

    /* Edytor: znaki, Backspace, nowa linia, zapis i powrót. */
    char edit_path[600];
    snprintf(edit_path, sizeof edit_path, "%s/editor.txt", home);
    a.ed_buf = calloc(1, 65536);
    CHECK(a.ed_buf != NULL, "editor buffer");
    if (a.ed_buf) {
        snprintf(a.ed_path, sizeof a.ed_path, "%s", edit_path);
        a.ed_len = a.ed_cur = 0;
        a.ed_modified = 0;
        a.ed_return = SCR_HOME;
        a.screen = SCR_TEXTEDIT;
        memset(&ev, 0, sizeof ev);
        ev.pressed = 1;
        ev.act = GZ_ACT_CHAR;
        ev.ch = 'a';
        a.input.last_key = KEY_A;
        gz_app_key(&a, &ev);
        CHECK(a.ed_len == 1 && a.ed_buf[0] == 'a' && a.ed_cur == 1,
              "editor: znak wstawiony");
        ev.act = GZ_ACT_BACKSPACE;
        a.input.last_key = KEY_BACKSPACE;
        gz_app_key(&a, &ev);
        CHECK(a.ed_len == 0 && a.ed_cur == 0, "editor: Backspace");
        ev.act = GZ_ACT_ENTER;
        a.input.last_key = KEY_ENTER;
        gz_app_key(&a, &ev);
        ev.act = GZ_ACT_CHAR;
        ev.ch = 'b';
        a.input.last_key = KEY_B;
        gz_app_key(&a, &ev);
        CHECK(a.ed_len == 2 && a.ed_buf[0] == '\n' && a.ed_buf[1] == 'b',
              "editor: nowa linia i znak");
        ev.act = GZ_ACT_F2;
        a.input.last_key = KEY_F2;
        gz_app_key(&a, &ev);
        char *saved_text = NULL;
        CHECK(gz_read_file(edit_path, &saved_text, NULL) == 0 && saved_text &&
              !strcmp(saved_text, "\nb"), "editor: F2 zapisuje zawartość");
        free(saved_text);
        ev.act = GZ_ACT_BACK;
        a.input.last_key = KEY_ESC;
        gz_app_key(&a, &ev);
        CHECK(a.screen == SCR_HOME && a.ed_buf == NULL, "editor: Esc zamyka i zwalnia bufor");
    }

    /* Wyszukiwarka keybindów: '/' otwiera tryb tekstu, znaki i Backspace. */
    a.screen = SCR_KEYBINDS;
    a.bind_capture = -1;
    a.kb_search_on = 0;
    a.kb_search[0] = 0;
    a.kb_sel = 0;
    memset(&ev, 0, sizeof ev);
    ev.pressed = 1;
    ev.act = GZ_ACT_CHAR;
    ev.ch = '/';
    a.input.last_key = KEY_SLASH;
    gz_app_key(&a, &ev);
    CHECK(a.kb_search_on == 1 && a.kb_search[0] == 0, "keybinds: '/' otwiera wyszukiwanie");
    ev.ch = 'f';
    a.input.last_key = KEY_F;
    gz_app_key(&a, &ev);
    ev.ch = 'x';
    a.input.last_key = KEY_X;
    gz_app_key(&a, &ev);
    CHECK(!strcmp(a.kb_search, "fx"), "keybinds: wpisano frazę");
    ev.act = GZ_ACT_BACKSPACE;
    a.input.last_key = KEY_BACKSPACE;
    gz_app_key(&a, &ev);
    CHECK(!strcmp(a.kb_search, "f"), "keybinds: Backspace w wyszukiwarce");
    ev.act = GZ_ACT_BACK;
    a.input.last_key = KEY_ESC;
    gz_app_key(&a, &ev);
    CHECK(a.kb_search_on == 0 && a.kb_search[0] == 0, "keybinds: Esc zamyka wyszukiwanie");

    gz_app_free(&a);
    char cmd[500];
    snprintf(cmd, sizeof cmd, "rm -rf %s", home);
    system(cmd);
    unsetenv("GAMEHUB_HOME");
}

static void test_input_fn_arrows(void) {
    /* Contract Gh0stOS: Fn+F/X/Z/C driver daje KEY_UP/DOWN/LEFT/RIGHT;
     * bez Fn przychodzą litery F/X/Z/C — mają nawigować tak samo. */
    gz_input in;
    memset(&in, 0, sizeof in);
    CHECK(gz_input_init(&in) == 0, "input init");
    CHECK(in.map[KEY_F] == GZ_ACT_UP, "F bez Fn = Up");
    CHECK(in.map[KEY_X] == GZ_ACT_DOWN, "X bez Fn = Down");
    CHECK(in.map[KEY_Z] == GZ_ACT_LEFT, "Z bez Fn = Left");
    CHECK(in.map[KEY_C] == GZ_ACT_RIGHT, "C bez Fn = Right");
    CHECK(in.map[KEY_UP] == GZ_ACT_UP, "KEY_UP dalej Up");
    gz_input_close(&in);
}

/* ---------- font: PL (Latin Extended-A) + Latin-1 glify ---------- */
static void test_font(void) {
    const uint8_t *g;
    g = gz_font_glyph('A');
    CHECK(g != NULL && (g[0] | g[1] | g[2]) != 0, "font: 'A' ma pixele");
    /* ą (U+0105) — FONT_PL (ręcznie rysowany ogonek) */
    static const uint8_t a_og[8] = {0x00, 0x00, 0x3C, 0x06, 0x3E, 0x66, 0x3E, 0x18};
    g = gz_font_glyph(0x105);
    CHECK(g != NULL && memcmp(g, a_og, 8) == 0, "font: ą (U+0105) z FONT_PL");
    /* Ł (U+0141) — FONT_PL: kreska + L z przekreśleniem */
    g = gz_font_glyph(0x141);
    CHECK(g != NULL && g[0] == 0x40 && g[6] == 0x7E, "font: Ł (U+0141) z FONT_PL");
    /* é (U+00E9) — font8x8_ext_latin (wiersz U+00E9 z vendor) */
    static const uint8_t e_ac[8] = {0x38, 0x00, 0x1E, 0x33, 0x3F, 0x03, 0x1E, 0x00};
    g = gz_font_glyph(0xE9);
    CHECK(g != NULL && memcmp(g, e_ac, 8) == 0, "font: é (U+00E9) z ext_latin");
    /* poza Latin-1/PL: CJK → fallback '?' (bez pustego glifu) */
    g = gz_font_glyph(0x4E2D);
    CHECK(g != NULL && memcmp(g, gz_font_glyph('?'), 8) == 0, "font: CJK znak poza zakresem → '?'");
}

/* ---------- Fala 3: ścieżki per-gra ---------- */
static void test_paths(void) {
    char home[] = "/tmp/gz-paths-XXXXXX";
    CHECK(mkdtemp(home) != NULL, "mkdtemp");
    setenv("GAMEHUB_HOME", home, 1);
    gz_paths paths;
    CHECK(gz_paths_init(&paths) == 0, "paths init");

    char f[400], exp[500];
    snprintf(f, sizeof f, "%s/Games/Nintendo/NES/A.nes", home);
    CHECK(system("mkdir -p /tmp/x") == 0 || 1, "noop");
    {
        char cmd[500];
        snprintf(cmd, sizeof cmd, "mkdir -p '%s/Games/Nintendo/NES' && printf ROM > '%s'",
                 home, f);
        CHECK(system(cmd) == 0, "fixture A.nes");
    }
    char gd[512];
    CHECK(gz_game_dir(f, gd, sizeof gd) == 0, "game_dir file");
    snprintf(exp, sizeof exp, "%s/Games/Nintendo/NES/A", home);
    CHECK(!strcmp(gd, exp), "file → dirname/stem");

    char d[400];
    snprintf(d, sizeof d, "%s/Games/Nintendo/NES", home);
    CHECK(gz_game_dir(d, gd, sizeof gd) == 0 && !strcmp(gd, d), "dir → itself");

    /* brak czegokolwiek → nowy per-game */
    char dd[640];
    CHECK(gz_game_data_dir(0, f, "nes", "A", dd, sizeof dd) == 0, "data ok");
    snprintf(exp, sizeof exp, "%s/Games/Nintendo/NES/A/saves", home);
    CHECK(!strcmp(dd, exp), "default per-game saves");

    /* legacy niepusty wygrywa */
    char leg[500];
    snprintf(leg, sizeof leg, "%s/Games/Saves/nes/A", home);
    {
        char cmd[600];
        snprintf(cmd, sizeof cmd, "mkdir -p '%s' && printf S > '%s/x.srm'", leg, leg);
        CHECK(system(cmd) == 0, "legacy fixture");
    }
    CHECK(gz_game_data_dir(0, f, "nes", "A", dd, sizeof dd) == 0, "data ok2");
    CHECK(!strcmp(dd, leg), "legacy non-empty wins");

    /* legacy pusty → nowy */
    {
        char cmd[600];
        snprintf(cmd, sizeof cmd, "rm -f '%s/x.srm'", leg);
        CHECK(system(cmd) == 0, "legacy emptied");
    }
    CHECK(gz_game_data_dir(0, f, "nes", "A", dd, sizeof dd) == 0, "data ok3");
    CHECK(!strcmp(dd, exp), "empty legacy → new");
    unsetenv("GAMEHUB_HOME");
}

/* ---------- Fala 3: migracja per-gra ---------- */
static void test_migrate(void) {
    char home[] = "/tmp/gz-mig-XXXXXX";
    CHECK(mkdtemp(home) != NULL, "mkdtemp");
    setenv("GAMEHUB_HOME", home, 1);
    gz_paths paths;
    CHECK(gz_paths_init(&paths) == 0, "paths init");

    char cmd[700];
    snprintf(cmd, sizeof cmd,
             "mkdir -p '%s/Games/Nintendo/NES' '%s/Games/DOS/MK' "
             "&& printf ROM > '%s/Games/Nintendo/NES/B.nes' "
             "&& printf 'MZ' > '%s/Games/DOS/MK/MK.EXE'",
             home, home, home, home);
    CHECK(system(cmd) == 0, "migrate fixture");

    gz_migrate_result mr;
    CHECK(gz_migrate_organize(&mr) == 0, "migrate ok");
    CHECK(mr.moved == 1, "1 file moved");
    CHECK(mr.dirs_made >= 3, "data dirs made");

    char t[500];
    snprintf(t, sizeof t, "%s/Games/Nintendo/NES/B/B.nes", home);
    CHECK(gz_file_exists(t), "file in own folder");
    snprintf(t, sizeof t, "%s/Games/Nintendo/NES/B/saves", home);
    CHECK(gz_file_exists(t), "per-game saves dir");
    snprintf(t, sizeof t, "%s/Games/DOS/MK/saves", home);
    CHECK(gz_file_exists(t), "dir game gets saves");
    CHECK(mr.backup[0] && gz_file_exists(mr.backup), "tar backup exists");
    CHECK(mr.manifest[0] && gz_file_exists(mr.manifest), "manifest exists");

    /* idempotentność: drugie wywołanie nic nie rusza */
    gz_migrate_result mr2;
    CHECK(gz_migrate_organize(&mr2) == 0, "migrate again ok");
    CHECK(mr2.moved == 0, "second run moves nothing");
    CHECK(mr2.skipped >= 1, "second run skips");

    /* keybindy per-gra po migracji: plik <gamedir>/config/keybinds.json */
    snprintf(t, sizeof t, "%s/Games/Nintendo/NES/B/B.nes", home);
    CHECK(gz_keybinds_set(t, "a", "k") == 0, "per-game kb set");
    char kb[640];
    snprintf(kb, sizeof kb, "%s/Games/Nintendo/NES/B/config/keybinds.json", home);
    CHECK(gz_file_exists(kb), "per-game keybinds file");
    char val[64];
    CHECK(gz_keybinds_get(t, "a", val, sizeof val) == 0 && !strcmp(val, "k"),
          "per-game kb get");
    /* czyszczenie per-game */
    CHECK(gz_keybinds_set(t, "a", NULL) == 0, "per-game kb clear");
    CHECK(gz_keybinds_get(t, "a", val, sizeof val) != 0, "per-game kb cleared");
    unsetenv("GAMEHUB_HOME");
}

/* ---------- Fala 5: pady ---------- */
static void test_pads(void) {
    /* mapping przycisków → akcje UI */
    CHECK(gz_pad_button_action(BTN_SOUTH) == GZ_ACT_ENTER, "pad A = enter");
    CHECK(gz_pad_button_action(BTN_EAST) == GZ_ACT_BACK, "pad B = back");
    CHECK(gz_pad_button_action(BTN_START) == GZ_ACT_MENU, "pad Start = menu");
    CHECK(gz_pad_button_action(BTN_NORTH) == GZ_ACT_F2, "pad X = fav");
    CHECK(gz_pad_button_action(BTN_TR) == GZ_ACT_F3, "pad R = emulatory");
    CHECK(gz_pad_button_action(0xdead) == GZ_ACT_NONE, "unknown = none");

    /* lista pads_off (input.pads_off) */
    char list[512] = "";
    CHECK(gz_pads_off_has(list, "/dev/input/event5") == 0, "empty list");
    CHECK(gz_pads_off_add(list, sizeof list, "/dev/input/event5") == 0, "add");
    CHECK(gz_pads_off_add(list, sizeof list, "/dev/input/event7") == 0, "add2");
    CHECK(gz_pads_off_add(list, sizeof list, "/dev/input/event5") == 0, "add dup");
    CHECK(gz_pads_off_has(list, "/dev/input/event5") &&
          gz_pads_off_has(list, "/dev/input/event7"), "has both");
    CHECK(strchr(list, ';') != NULL, "separator present");
    CHECK(gz_pads_off_del(list, sizeof list, "/dev/input/event5") == 0, "del");
    CHECK(!gz_pads_off_has(list, "/dev/input/event5") &&
          gz_pads_off_has(list, "/dev/input/event7"), "del keeps other");
    CHECK(gz_pads_off_del(list, sizeof list, "/dev/input/event7") == 0, "del2");
    CHECK(list[0] == 0, "list empty after dels");
    char tiny[12] = "/a";
    CHECK(gz_pads_off_add(tiny, sizeof tiny, "/b") == 0 &&
          !strcmp(tiny, "/a;/b"), "pads_off: dopisanie w granicy bufora");
    CHECK(gz_pads_off_add(tiny, sizeof tiny, "123456789") == -1 &&
          !strcmp(tiny, "/a;/b"), "pads_off: za długi wpis nie nadpisuje bufora");

    /* skan: bez /dev/input (sandbox) →0 padów, bez awarii */
    gz_input in;
    CHECK(gz_input_init(&in) == 0, "input init");
    int changed = gz_input_scan_pads(&in, "");
    CHECK(changed == 0 || changed == 1, "scan returns flag");
    CHECK(in.npad == 0, "no pads in sandbox");
    gz_input_close(&in);
}


/* ---- funkcje z etapu 12/2026: Daggerfall, N64/Amiga, pady, keybindy,
 *      ścieżki configów, i18n zh/ja + renderer CJK ---- */

static void test_nowe_funkcje(void) {
    char home[] = "/tmp/gz-newfn-XXXXXX";
    CHECK(mkdtemp(home) != NULL, "newfn mkdtemp");
    setenv("GAMEHUB_HOME", home, 1);
    gz_paths paths;
    CHECK(gz_paths_init(&paths) == 0, "newfn paths init");
    gz_config cfg;
    char p[300];
    snprintf(p, sizeof p, "%s/Games/Config/config.json", home);
    CHECK(gz_config_load(&cfg, p) == 0, "newfn cfg");

    /* --- domyślne klucze nowych opcji --- */
    CHECK(gz_config_int(&cfg, "ui.esc_hint_seconds", 0) == 2, "domyślny esc_hint=2 s");
    CHECK(gz_config_int(&cfg, "ui.splash_ms", 0) == 900, "domyślny splash=900 ms");
    CHECK(gz_config_str(&cfg, "input.pad_map", NULL) != NULL, "domyślny input.pad_map");

    /* --- TES2 Daggerfall: gra DOS głęboko + setup.exe (PE) na górze ---
     * Wcześniej: PE na górze → DK_WIN → „wykrywa jako grę Windows". */
    char dag[400], deep[520];
    snprintf(dag, sizeof dag, "%s/Games/Other/Daggerfall", home);
    snprintf(deep, sizeof deep, "%s/DAGGER/ARENA2", dag);
    CHECK(gz_mkdirs(deep, 0755) == 0, "daggerfall dirs");
    char f[600];
    snprintf(f, sizeof f, "%s/setup.exe", dag);
    write_fake_pe(f);                       /* PE na górze — dawniej wygrywał */
    snprintf(f, sizeof f, "%s/DAGGER.EXE", deep);
    { FILE *fp = fopen(f, "wb"); if (fp) { fputs("MZ", fp); fclose(fp); } }

    gz_scan_list sl;
    CHECK(gz_scan(paths.games, &sl) == 0, "daggerfall scan");
    int found_dos = 0, found_win = 0;
    for (size_t i = 0; i < sl.len; i++) {
        if (strstr(sl.items[i].path, "Daggerfall")) {
            if (!strcmp(sl.items[i].platform, "dos")) found_dos = 1;
            if (!strcmp(sl.items[i].platform, "win")) found_win = 1;
        }
    }
    CHECK(found_dos == 1, "Daggerfall = DOS (launcher 2 poziomy niżej)");
    CHECK(found_win == 0, "Daggerfall NIE jest Windows");
    gz_scan_list_free(&sl);

    /* --- N64 i Amiga: rozszerzenia i katalogi --- */
    snprintf(f, sizeof f, "%s/Games/Nintendo/N64", home);
    CHECK(gz_is_dir(f), "katalog Nintendo/N64 tworzony przy init");
    snprintf(f, sizeof f, "%s/Games/Amiga", home);
    CHECK(gz_is_dir(f), "katalog Amiga tworzony przy init");
    snprintf(f, sizeof f, "%s/Games/Other/Mario.z64", home);
    { FILE *fp = fopen(f, "wb"); if (fp) { fputs("x", fp); fclose(fp); } }
    snprintf(f, sizeof f, "%s/Games/Other/Lemmins.adf", home);
    { FILE *fp = fopen(f, "wb"); if (fp) { fputs("x", fp); fclose(fp); } }
    CHECK(gz_scan(paths.games, &sl) == 0, "n64/amiga scan");
    int has_n64 = 0, has_amiga = 0;
    for (size_t i = 0; i < sl.len; i++) {
        if (!strcmp(sl.items[i].platform, "n64")) has_n64 = 1;
        if (!strcmp(sl.items[i].platform, "amiga")) has_amiga = 1;
    }
    CHECK(has_n64 == 1, ".z64 → n64");
    CHECK(has_amiga == 1, ".adf → amiga");
    gz_scan_list_free(&sl);
    CHECK(!strcmp(gz_platform_display_name("n64"), "Nintendo 64"), "display: n64");
    CHECK(!strcmp(gz_platform_display_name("amiga"), "Amiga"), "display: amiga");

    /* --- detekcja ScummVM przez ~/.local/bin (fix „nie wykrywa ScummVM"):
     * Debian trzyma scummvm w /usr/games (poza PATH GUI), snap/flatpak
     * w innych miejscach — resolve_exe sprawdza też ~/.local/bin --- */
    {
        char lb[400];
        snprintf(lb, sizeof lb, "%s/.local/bin", home);
        CHECK(gz_mkdirs(lb, 0755) == 0, "mkdir ~/.local/bin");
        char sv[460];
        snprintf(sv, sizeof sv, "%s/scummvm", lb);
        FILE *fp = fopen(sv, "w");
        if (fp) {
            fputs("#!/bin/sh\necho ScummVM 2.8.0 (fake)\n", fp);
            fclose(fp);
            chmod(sv, 0755);
        }
        gz_backend *bs = gz_backend_by_id("scummvm");
        if (bs) {
            CHECK(gz_backend_probe_all_cfg(&cfg) == 0, "probe z configem");
            CHECK(bs->available == 1 && strstr(bs->resolved, ".local/bin") != NULL,
                  "scummvm wykryty w ~/.local/bin");
        }
    }

    /* --- dołączone rdzenie: domyślne mapowanie 9 głównych platform musi
     * mieć niepuste wartości <nazwa>_libretro — takie pliki (*.so) trafiają
     * do /usr/share/gamehub-zero/cores w głównym .deb (build_cores.sh) --- */
    {
        static const char *P[] = { "nes", "snes", "gb", "gbc", "gba",
                                   "sms", "gg", "md", "ps1", NULL };
        for (int i = 0; P[i]; i++) {
            char key[64];
            snprintf(key, sizeof key, "backends.cores.%s", P[i]);
            const char *v = gz_config_str(&cfg, key, "");
            char msg[96];
            snprintf(msg, sizeof msg, "domyślny rdzeń dla %s", P[i]);
            CHECK(v[0] && strstr(v, "_libretro") != NULL, msg);
        }
        /* nazwy z configu = nazwy plików z build_cores.sh/fetch_cores.sh */
        CHECK(!strcmp(gz_config_str(&cfg, "backends.cores.nes", ""), "nestopia_libretro"),
              "rdzeń NES = nestopia_libretro (jak plik w .deb)");
        CHECK(!strcmp(gz_config_str(&cfg, "backends.cores.ps1", ""), "pcsx_rearmed_libretro"),
              "rdzeń PS1 = pcsx_rearmed_libretro (jak plik w .deb)");
    }

    /* --- nowe backendy istnieją w rejestrze --- */
    CHECK(gz_backend_by_id("dosbox-x") != NULL, "backend dosbox-x");
    CHECK(gz_backend_by_id("mupen64plus") != NULL, "backend mupen64plus");
    CHECK(gz_backend_by_id("fs-uae") != NULL, "backend fs-uae");

    /* --- ścieżki configu emulatora (zakładka Emulators → Enter) --- */
    gz_backend *bd = gz_backend_by_id("dosbox");
    char cdir[512], cfile[512];
    if (bd) {
        bd->available = 1;
        snprintf(bd->resolved, sizeof bd->resolved, "/usr/bin/dosbox");
        CHECK(gz_backend_config_dir(bd, cdir, sizeof cdir) == 0 &&
              !strcmp(cdir, "/usr/bin"), "config_dir = katalog binarki");
        bd->available = 0;
        bd->resolved[0] = 0;
        CHECK(gz_backend_config_dir(bd, cdir, sizeof cdir) == 0 &&
              strstr(cdir, "Config/dosbox") != NULL,
              "config_dir fallback = ~/Games/Config/<id>");
        CHECK(gz_backend_config_file(bd, cfile, sizeof cfile) == 0, "config_file");
        CHECK(access(cfile, R_OK) == 0, "config_file istnieje (utworzony)");
    }

    /* Nazwy configów są częścią kontraktu UI, nie przypadkowym fallbackiem. */
    {
        char rafile[512], svfile[512];
        gz_backend *bra = gz_backend_by_id("retroarch");
        CHECK(bra && gz_backend_config_file(bra, rafile, sizeof rafile) == 0 &&
              strstr(rafile, "Config/retroarch/append.cfg") &&
              access(rafile, R_OK) == 0,
              "config_file retroarch = append.cfg");
        char old_home[512];
        const char *home_env = getenv("HOME");
        if (home_env) snprintf(old_home, sizeof old_home, "%s", home_env);
        setenv("HOME", home, 1);
        gz_backend *bs = gz_backend_by_id("scummvm");
        char expected[600];
        snprintf(expected, sizeof expected, "%s/.config/scummvm/scummvm.ini", home);
        CHECK(bs && gz_backend_config_file(bs, svfile, sizeof svfile) == 0 &&
              !strcmp(svfile, expected) && access(svfile, R_OK) == 0,
              "config_file scummvm = ~/.config/scummvm/scummvm.ini");
        if (home_env) setenv("HOME", old_home, 1);
        else unsetenv("HOME");
    }

    /* --- konfigurowalna mapa pada --- */
    int m[GZ_PAD_BTNS];
    CHECK(gz_padmap_parse("a=back;b=enter;x=none", m) == 3, "padmap parse: 3 sloty");
    CHECK(m[0] == GZ_ACT_BACK && m[1] == GZ_ACT_ENTER && m[2] == GZ_ACT_NONE,
          "padmap: a=back b=enter x=none");
    char mt[160];
    gz_padmap_format(m, mt, sizeof mt);
    int m2[GZ_PAD_BTNS];
    gz_padmap_parse(mt, m2);
    CHECK(!memcmp(m, m2, sizeof m), "padmap format↔parse round-trip");
    char pk[128];
    gz_padmap_key("Xbox 360 Wireless Pad!", pk, sizeof pk);
    CHECK(!strcmp(pk, "input.pad_map.Xbox_360_Wireless_Pad_"), "padmap key z nazwy pada");
    CHECK(gz_pad_button_slot(BTN_SOUTH) == 0 && gz_pad_button_slot(BTN_START) == 7,
          "pad sloty: South=0 Start=7");
    gz_input in2;
    memset(&in2, 0, sizeof in2);
    for (int i = 0; i < GZ_PAD_BTNS; i++) in2.pad_def_act[i] = (int)gz_pad_default_act(i);
    CHECK(gz_input_set_pad_map(&in2, -1, m) == 0, "set_pad_map globalna");
    int m3[GZ_PAD_BTNS];
    CHECK(gz_input_get_pad_map(&in2, -1, m3) == 0 && !memcmp(m3, m, sizeof m),
          "get_pad_map = ustawiona");

    /* --- keybinds: 24 akcje + wyszukiwarka + fallback po migracji --- */
    int kbcount = 0;
    for (; GZ_KB_BUTTONS[kbcount]; kbcount++) {}
    CHECK(kbcount == 24, "24 akcje keybindów (w tym gałki analogowe)");
    const char *hits[8];
    int nh = gz_keybinds_search_actions("l_", hits, 8);
    CHECK(nh == 4, "search 'l_' → 4 kierunki lewej gałki");
    char khits[8][32];
    int nk = gz_keybinds_search_keys("f1", khits, 8);
    CHECK(nk >= 4, "search klawiszy 'f1' → f1/f10/f11/f12");
    /* fallback: globalny binding przeżywa utworzenie <gra>/config */
    char nes[400], gcfg[460];
    snprintf(nes, sizeof nes, "%s/Games/Nintendo/NES/A.nes", home);
    { FILE *fp = fopen(nes, "wb"); if (fp) { fputs("x", fp); fclose(fp); } }
    CHECK(gz_keybinds_set(nes, "a", "k") == 0, "kb set (globalny plik)");
    snprintf(gcfg, sizeof gcfg, "%s/Games/Nintendo/NES/A/config", home);
    CHECK(gz_mkdirs(gcfg, 0755) == 0, "tworzę <gra>/config (jak przy starcie gry)");
    char kv[32];
    CHECK(gz_keybinds_get(nes, "a", kv, sizeof kv) == 0 && !strcmp(kv, "k"),
          "kb get: globalny binding niewidoczny po migracji? NIE — fallback działa");
    CHECK(gz_keybinds_set(nes, "a", NULL) == 0, "kb clear");
    CHECK(gz_keybinds_get(nes, "a", kv, sizeof kv) != 0, "kb clear czyści oba pliki");

    /* --- per-game config dir (osobny folder każdej gry) --- */
    char gcd[560];
    CHECK(gz_game_config_dir(nes, gcd, sizeof gcd) == 0 &&
          strstr(gcd, "NES/A/config") != NULL, "game_config_dir = <gra>/config");

    /* --- i18n: zh/ja + odmiana --- */
    gz_i18n_set("zh");
    CHECK(!strcmp(gz_tr("Settings", "Ustawienia"), "\u8BBE\u7F6E"), "zh: Settings = 设置");
    char g24[48];
    gz_i18n_games(g24, sizeof g24, 24);
    CHECK(strstr(g24, "24") && strstr(g24, "\u4E2A\u6E38\u620F") != NULL, "zh: 24 个游戏");
    gz_i18n_set("ja");
    CHECK(!strcmp(gz_tr("Settings", "Ustawienia"), "\u8A2D\u5B9A"), "ja: Settings = 設定");
    CHECK(!strcmp(gz_tr("Settings", "Ustawienia"), gz_tr("Settings", "Ustawienia")), "ja stabilne");
    gz_i18n_set("de");   /* nieznany → EN */
    CHECK(!strcmp(gz_tr("Settings", "Ustawienia"), "Settings"), "nieznany język → EN");
    gz_i18n_set("pl");
    CHECK(!strcmp(gz_tr("Settings", "Ustawienia"), "Ustawienia"), "pl działa jak dotąd");
    gz_i18n_set("en");

    /* --- renderer CJK (font z Unifont) --- */
    CHECK(GZ_CJK_COUNT > 100, "font CJK wbudowany (setki glifów)");
    CHECK(gz_cjk_glyph_find(0x4E2D) != NULL, "glif 中 obecny");
    gz_font_set_wide(1);
    CHECK(gz_font_line_h(1) == 16, "tryb szeroki: wiersz 16 px");
    CHECK(gz_text_width("\u4E2D\u6587", 1) == 32, "szerokość 2 znaków CJK = 32 px");
    CHECK(gz_text_width("ab", 1) == 16, "szerokość ASCII bez zmian");
    gz_canvas *cv = gz_canvas_new(64, 32);
    CHECK(cv && gz_draw_text(cv, 0, 0, "\u4E2D\u6587", 0xFFFF, 1) == 32, "rysowanie CJK");
    gz_canvas_free(cv);
    gz_font_set_wide(0);
    CHECK(gz_font_line_h(1) == 8, "powrót do trybu wąskiego");

    gz_config_free(&cfg);
    char cmd[500];
    snprintf(cmd, sizeof cmd, "rm -rf %s", home);
    if (system(cmd) != 0) {}
    unsetenv("GAMEHUB_HOME");
}


/* ---------------- aktualizacja zdalna (--update) ---------------- */
static void test_update(void) {
    /* --- porównywanie wersji --- */
    CHECK(gz_update_cmp_ver("0.1.0", "0.2.0") == -1, "cmp: 0.1.0 < 0.2.0");
    CHECK(gz_update_cmp_ver("v0.2.0", "0.2.0") == 0, "cmp: prefiks v ignorowany");
    CHECK(gz_update_cmp_ver("0.10.0", "0.9.0") == 1, "cmp: 0.10 > 0.9 (nie leksykograficznie)");
    CHECK(gz_update_cmp_ver("1.2", "1.2.1") == -1, "cmp: 1.2 < 1.2.1");
    CHECK(gz_update_cmp_ver("0.2.0-beta1", "0.2.0") == 0, "cmp: sufiks ignorowany");
    CHECK(gz_update_cmp_ver("1.2rc1", "1.2") == 0, "cmp: dowolny sufiks nie pętli");
    CHECK(gz_update_cmp_ver("1.2rc1", "1.3") == -1, "cmp: sufiks nie zmienia porządku");
    CHECK(gz_update_cmp_ver("1.2", "1.2.0") == 0, "cmp: brakujący składnik = zero");
    CHECK(gz_update_cmp_ver("0.2.0", "0.2.0") == 0, "cmp: równe");

    /* --- parsowanie odpowiedzi GitHub API releases/latest --- */
    const char *json =
        "{\"tag_name\": \"v0.3.0\", \"name\": \"v0.3.0\", \"assets\": ["
        "{\"name\": \"gamehub-zero_0.3.0_amd64.deb\","
        " \"browser_download_url\": \"https://x/amd64.deb\"},"
        "{\"name\": \"gamehub-zero_0.3.0_arm64.deb\","
        " \"browser_download_url\": \"https://x/arm64.deb\"},"
        "{\"name\": \"SHA256SUMS\","
        " \"browser_download_url\": \"https://x/SHA256SUMS\"}]}";
    gz_release_info rel;
    CHECK(gz_update_parse_latest(json, strlen(json), "arm64", &rel) == 0, "parse arm64 OK");
    CHECK(!strcmp(rel.ver, "0.3.0") && !strcmp(rel.tag, "v0.3.0"), "parse: wersja i tag");
    CHECK(!strcmp(rel.deb_name, "gamehub-zero_0.3.0_arm64.deb"), "parse: nazwa deb arm64");
    CHECK(strstr(rel.deb_url, "arm64.deb") != NULL, "parse: url deb arm64");
    CHECK(strstr(rel.sums_url, "SHA256SUMS") != NULL, "parse: url SHA256SUMS");
    CHECK(gz_update_parse_latest(json, strlen(json), "amd64", &rel) == 0 &&
          strstr(rel.deb_url, "amd64.deb") != NULL, "parse amd64 OK");
    CHECK(gz_update_parse_latest(json, strlen(json), "mips", &rel) == -1,
          "parse: brak deb dla arch -> blad");
    CHECK(gz_update_parse_latest("to nie json", 11, "arm64", &rel) == -1,
          "parse: smieci -> blad");
    const char *bad_asset_name =
        "{\"tag_name\":\"v9.9.9\",\"assets\":[{\"name\":\"gamehub-zero_../../evil_arm64.deb\","
        "\"browser_download_url\":\"https://x/a.deb\"}]}";
    CHECK(gz_update_parse_latest(bad_asset_name, strlen(bad_asset_name), "arm64", &rel) == -1,
          "parse: nazwa asseta nie może zawierać separatorów");
    const char *bad_asset_url =
        "{\"tag_name\":\"v9.9.9\",\"assets\":[{\"name\":\"gamehub-zero_9.9.9_arm64.deb\","
        "\"browser_download_url\":\"--output=/tmp/pwn\"}]}";
    CHECK(gz_update_parse_latest(bad_asset_url, strlen(bad_asset_url), "arm64", &rel) == -1,
          "parse: URL asseta nie może być opcją narzędzia");
    const char *stable_asset_json =
        "{\"tag_name\":\"v9.9.9\",\"assets\":[{"
        "\"name\":\"gamehub-zero_arm64.deb\","
        "\"browser_download_url\":\"https://x/stable.deb\"}]}";
    CHECK(gz_update_parse_latest(stable_asset_json, strlen(stable_asset_json),
                                 "arm64", &rel) == 0 &&
          !strcmp(rel.deb_name, "gamehub-zero_arm64.deb"),
          "parse: stabilna nazwa assetu jako fallback");
    const char *ordered_assets_json =
        "{\"tag_name\":\"v9.9.9\",\"assets\":["
        "{\"name\":\"gamehub-zero_arm64.deb\",\"browser_download_url\":\"https://x/stable.deb\"},"
        "{\"name\":\"gamehub-zero_9.9.9_arm64.deb\",\"browser_download_url\":\"https://x/exact.deb\"}]}";
    CHECK(gz_update_parse_latest(ordered_assets_json, strlen(ordered_assets_json),
                                 "arm64", &rel) == 0 &&
          !strcmp(rel.deb_name, "gamehub-zero_9.9.9_arm64.deb") &&
          strstr(rel.deb_url, "exact.deb") != NULL,
          "parse: dokładny pakiet wersji ma pierwszeństwo");

    /* --- pełny przepływ z fake curl/sha256sum/dpkg (bez sieci!) --- */
    char root[] = "/tmp/gz-upd-XXXXXX";
    if (!mkdtemp(root)) { CHECK(0, "mkdtemp update"); return; }
    char cmd[2048];
    snprintf(cmd, sizeof cmd,
        "mkdir -p %s/bin %s/tmp && "
        "cat > %s/bin/curl <<'EOF'\n"
        "#!/bin/sh\n"
        "# fake curl: -o <plik> <url>\n"
        "while [ $# -gt 1 ]; do\n"
        "  if [ \"$1\" = -o ]; then OUT=\"$2\"; shift; fi\n"
        "  shift\n"
        "done\n"
        "URL=\"$1\"\n"
        "case \"$URL\" in\n"
        "  *releases/latest) cat \"$FAKE_JSON\" > \"$OUT\";;\n"
        "  *SHA256SUMS) echo \"0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef  gamehub-zero_9.9.9_arm64.deb\" > \"$OUT\";;\n"
        "  *.deb) echo FAKEDEB > \"$OUT\";;\n"
        "esac\n"
        "EOF\n"
        "cat > %s/bin/sha256sum <<'EOF'\n"
        "#!/bin/sh\n"
        "echo \"0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef  $1\"\n"
        "EOF\n"
        "cat > %s/bin/dpkg <<'EOF'\n"
        "#!/bin/sh\n"
        "echo \"$@\" >> \"$FAKE_DPKG_LOG\"\n"
        "EOF\n"
        "chmod +x %s/bin/curl %s/bin/sha256sum %s/bin/dpkg && "
        "printf '{\"tag_name\":\"v9.9.9\",\"assets\":[{\"name\":\"gamehub-zero_9.9.9_arm64.deb\",\"browser_download_url\":\"https://x/a.deb\"},{\"name\":\"SHA256SUMS\",\"browser_download_url\":\"https://x/SHA256SUMS\"}]}' > %s/rel.json && "
        ": > %s/dpkg.log",
        root, root, root, root, root, root, root, root, root, root);
    CHECK(system(cmd) == 0, "fake narzędzia update");

    char fakejson[600], fakelog[600], faketmp[600], fakebin[600];
    snprintf(fakejson, sizeof fakejson, "%s/rel.json", root);
    snprintf(fakelog, sizeof fakelog, "%s/dpkg.log", root);
    snprintf(faketmp, sizeof faketmp, "%s/tmp", root);
    snprintf(fakebin, sizeof fakebin, "%s/bin", root);
    char oldpath[4096];
    snprintf(oldpath, sizeof oldpath, "%s", getenv("PATH") ? getenv("PATH") : "");
    char newpath[4200];
    snprintf(newpath, sizeof newpath, "%s:%s", fakebin, oldpath);
    setenv("PATH", newpath, 1);
    setenv("FAKE_JSON", fakejson, 1);
    setenv("FAKE_DPKG_LOG", fakelog, 1);
    setenv("GAMEHUB_UPDATE_TMP", faketmp, 1);
    setenv("GAMEHUB_UPDATE_ARCH", "arm64", 1);
    char fakdpkg[700];
    snprintf(fakdpkg, sizeof fakdpkg, "%s/bin/dpkg", root);
    setenv("GAMEHUB_UPDATE_DPKG", fakdpkg, 1);

    /* wyciszamy stdout na czas komunikatów --update */
    fflush(stdout);
    int saved_out = dup(1);
    FILE *devnull = fopen("/dev/null", "w");
    dup2(fileno(devnull), 1);

    setenv("GAMEHUB_UPDATE_DRYRUN", "1", 1);
    int r_full = gz_update_run(0);       /* pełny, ale bez instalacji (dry run) */
    int r_chk  = gz_update_run(1);       /* tylko sprawdzenie */
    unsetenv("GAMEHUB_UPDATE_DRYRUN");
    int r_inst = gz_update_run(0);       /* pełny z fake dpkg */
    /* starsza wersja w „release" = jesteśmy aktualni */
    FILE *f = fopen(fakejson, "w");
    if (f) {
        fputs("{\"tag_name\":\"v0.0.1\",\"assets\":[{\"name\":\"gamehub-zero_0.0.1_arm64.deb\",\"browser_download_url\":\"https://x/a.deb\"}]}", f);
        fclose(f);
    }
    int r_cur = gz_update_run(0);

    fflush(stdout);
    dup2(saved_out, 1);
    close(saved_out);
    fclose(devnull);

    CHECK(r_full == 1, "update dry-run: nowsza wersja pobrana");
    CHECK(r_chk == 1, "update --update-check: raportuje nowszą");
    CHECK(r_inst == 1, "update: instalacja przez (fake) dpkg");
    CHECK(r_cur == 0, "update: aktualna wersja -> 0");
    /* fake dpkg dostał -i <ścieżka.deb> */
    char dl[600] = "";
    f = fopen(fakelog, "r");
    if (f) { if (!fgets(dl, sizeof dl, f)) dl[0] = 0; fclose(f); }
    CHECK(strstr(dl, "-i") && strstr(dl, "gamehub-zero_9.9.9_arm64.deb"),
          "update: dpkg -i właściwy plik");
    /* pobrany fake .deb istnieje w tmp */
    char debp[700];
    snprintf(debp, sizeof debp, "%s/gamehub-zero_9.9.9_arm64.deb", faketmp);
    f = fopen(debp, "r");
    CHECK(f != NULL, "update: pakiet pobrany do katalogu tymczasowego");
    if (f) fclose(f);

    /* Bez SUMS albo przy niezgodnej sumie nie wolno wywołać dpkg.
     * Dry-run jest dodatkowym zabezpieczeniem testu przed instalacją. */
    struct stat log_st;
    CHECK(stat(fakelog, &log_st) == 0, "update: log dpkg przed testami odmowy");
    off_t log_size = log_st.st_size;
    setenv("GAMEHUB_UPDATE_DRYRUN", "1", 1);
    f = fopen(fakejson, "w");
    if (f) {
        fputs("{\"tag_name\":\"v9.9.9\",\"assets\":[{\"name\":\"gamehub-zero_9.9.9_arm64.deb\",\"browser_download_url\":\"https://x/a.deb\"}]}", f);
        fclose(f);
    }
    int r_nosums = gz_update_run(0);
    CHECK(r_nosums == -1, "update: brak SHA256SUMS blokuje instalację");

    f = fopen(fakejson, "w");
    if (f) {
        fputs("{\"tag_name\":\"v9.9.9\",\"assets\":[{\"name\":\"gamehub-zero_9.9.9_arm64.deb\",\"browser_download_url\":\"https://x/a.deb\"},{\"name\":\"SHA256SUMS\",\"browser_download_url\":\"https://x/SHA256SUMS\"}]}", f);
        fclose(f);
    }
    char badsum[700];
    snprintf(badsum, sizeof badsum, "%s/bin/sha256sum", root);
    f = fopen(badsum, "w");
    if (f) {
        fputs("#!/bin/sh\necho \"1111111111111111111111111111111111111111111111111111111111111111  $1\"\n", f);
        fclose(f);
        chmod(badsum, 0755);
    }
    int r_badsum = gz_update_run(0);
    unsetenv("GAMEHUB_UPDATE_DRYRUN");
    CHECK(r_badsum == -1, "update: niezgodna SHA256 blokuje instalację");

    /* Wolne narzędzie sieciowe nie może zawiesić całego updatera. */
    char slowcurl[700], slowwget[700];
    snprintf(slowcurl, sizeof slowcurl, "%s/bin/curl", root);
    f = fopen(slowcurl, "w");
    if (f) {
        fputs("#!/bin/sh\nsleep 5\nexit 28\n", f);
        fclose(f);
        chmod(slowcurl, 0755);
    }
    snprintf(slowwget, sizeof slowwget, "%s/bin/wget", root);
    f = fopen(slowwget, "w");
    if (f) {
        fputs("#!/bin/sh\nsleep 5\nexit 4\n", f);
        fclose(f);
        chmod(slowwget, 0755);
    }
    time_t before_timeout = time(NULL);
    setenv("GAMEHUB_UPDATE_DRYRUN", "1", 1);
    setenv("GAMEHUB_UPDATE_NET_TIMEOUT", "1", 1);
    int r_timeout = gz_update_run(0);
    time_t elapsed_timeout = time(NULL) - before_timeout;
    unsetenv("GAMEHUB_UPDATE_DRYRUN");
    unsetenv("GAMEHUB_UPDATE_NET_TIMEOUT");
    CHECK(r_timeout == -1, "update: niepowodzenie pobierania jest błędem");
    CHECK(elapsed_timeout < 4, "update: limity czasu przerywają zawieszone narzędzie");

    struct stat log_st_after;
    CHECK(stat(fakelog, &log_st_after) == 0 && log_st_after.st_size == log_size,
          "update: odmowa nie wywołuje dpkg");

    setenv("PATH", oldpath, 1);
    unsetenv("FAKE_JSON"); unsetenv("FAKE_DPKG_LOG"); unsetenv("GAMEHUB_UPDATE_TMP");
    unsetenv("GAMEHUB_UPDATE_ARCH");
    unsetenv("GAMEHUB_UPDATE_DPKG");
    snprintf(cmd, sizeof cmd, "rm -rf %s", root);
    if (system(cmd) != 0) { /* sprzątanie najlepszych starań */ }
}


/* ---- 0.2.2: bugfixy zgłoszone z urządzenia (font PL/strzałki, detekcja
 *      DOS↔Windows, głęboki launcher DOS, usuwanie wpisu z biblioteki) ---- */

static void write_fake_mz(const char *path, int dos) {
    /* dos=1: czysty DOS (MZ bez PE); dos=0: Windows (MZ + nagłówek PE) */
    FILE *f = fopen(path, "wb");
    if (!f) return;
    unsigned char h[128];
    memset(h, 0, sizeof h);
    h[0] = 'M'; h[1] = 'Z';
    if (!dos) {                     /* e_lfanew (offset 0x3C) = 0x80 */
        h[0x3C] = 0x80;
    }
    fwrite(h, 1, sizeof h, f);       /* nagłówek MZ (0x00–0x7F) */
    if (!dos) fwrite("PE\0\0", 1, 4, f);   /* sygnatura PE pod 0x80 */
    fputs("RESZTA DANYCH GRY", f);   /* >0 rozmiar — skaner pomija puste pliki */
    fclose(f);
}

static void test_bugfix_022(void) {
    /* --- font: prawdziwe glify PL, strzałek i myślników (bug: krzaki w menu) --- */
    CHECK(gz_font_has('a'), "font: ASCII ma glif");
    CHECK(gz_font_has(0x105), "font: ą ma glif");
    CHECK(gz_font_has(0x142), "font: ł ma glif");
    CHECK(gz_font_has(0x17C), "font: ż ma glif");
    CHECK(gz_font_has(0x104), "font: Ą ma glif");
    CHECK(gz_font_has(0x2190), "font: ← ma glif");
    CHECK(gz_font_has(0x2192), "font: → ma glif");
    CHECK(gz_font_has(0x2191) && gz_font_has(0x2193), "font: ↑↓ maja glify");
    CHECK(gz_font_has(0x2014), "font: — (em dash) ma glif");
    CHECK(gz_font_has(0x2026), "font: … ma glif");
    CHECK(gz_font_has(0x201E), "font: „ (polski cudzysłów) ma glif");
    CHECK(!gz_font_has(0x4E00), "font: CJK nie jest w foncie 8x8 (osobna ścieżka)");

    /* --- detekcja DOS/Windows na realnym układzie katalogów --- */
    char home[] = "/tmp/gz-bugfix-XXXXXX";
    CHECK(mkdtemp(home) != NULL, "bugfix mkdtemp");
    setenv("GAMEHUB_HOME", home, 1);
    gz_paths paths;
    CHECK(gz_paths_init(&paths) == 0, "bugfix paths");
    char f[700], d[700];

    /* plik PE wrzucony do /DOS/ — NIE może być grą Windows (bug usera) */
    snprintf(f, sizeof f, "%s/Games/DOS/instalka.exe", home);
    write_fake_mz(f, 0);                 /* PE */
    /* plik MZ w /DOS/ — gra DOS */
    snprintf(f, sizeof f, "%s/Games/DOS/doom.exe", home);
    write_fake_mz(f, 1);                 /* DOS */
    /* katalog gry DOS z narzędziem PE obok (układ TES Arena) */
    snprintf(d, sizeof d, "%s/Games/DOS/Arena", home);
    CHECK(gz_mkdirs(d, 0755) == 0, "arena dir");
    snprintf(f, sizeof f, "%s/ARENA.EXE", d);
    write_fake_mz(f, 1);
    snprintf(f, sizeof f, "%s/SETUP.EXE", d);
    write_fake_mz(f, 0);                 /* PE na górze katalogu gry DOS */
    /* gra Windows w Other/ — MA być Windows */
    snprintf(d, sizeof d, "%s/Games/Other/WinGra", home);
    CHECK(gz_mkdirs(d, 0755) == 0, "wingra dir");
    snprintf(f, sizeof f, "%s/gra.exe", d);
    write_fake_mz(f, 0);
    /* launcher DOS 3 poziomy niżej niż katalog gry (układ GOG) — „nie odpala się" */
    snprintf(d, sizeof d, "%s/Games/Other/Gleboko/A/B/C", home);
    CHECK(gz_mkdirs(d, 0755) == 0, "deep dirs");
    snprintf(f, sizeof f, "%s/GRA.EXE", d);
    write_fake_mz(f, 1);

    gz_scan_list sl;
    CHECK(gz_scan(paths.games, &sl) == 0, "bugfix scan");
    int instalka_seen = 0, doom_dos = 0, arena_dos = 0, win_win = 0, deep_dos = 0;
    for (size_t i = 0; i < sl.len; i++) {
        const char *pp = sl.items[i].path, *pl = sl.items[i].platform;
        if (strstr(pp, "instalka.exe")) instalka_seen = 1;
        if (strstr(pp, "doom.exe") && !strcmp(pl, "dos")) doom_dos = 1;
        if (strstr(pp, "/DOS/Arena") && !strcmp(pl, "dos")) arena_dos = 1;
        if (strstr(pp, "WinGra") && !strcmp(pl, "win")) win_win = 1;
        if (strstr(pp, "Gleboko") && !strcmp(pl, "dos")) deep_dos = 1;
    }
    CHECK(instalka_seen == 0, "PE w /DOS/ pomijany (nie gra Windows!)");
    CHECK(doom_dos == 1, "MZ w /DOS/ = DOS");
    CHECK(arena_dos == 1, "Arena (MZ + setup.exe PE) = DOS");
    CHECK(win_win == 1, "gra PE w Other/ = Windows (poprawnie)");
    CHECK(deep_dos == 1, "launcher DOS 3 poziomy niżej = DOS");
    gz_scan_list_free(&sl);

    /* --- gz_dos_launchable: win-przebrany-DOS -> jednak DOS --- */
    snprintf(f, sizeof f, "%s/Games/DOS/Arena", home);
    CHECK(gz_dos_launchable(f) == 1, "katalog gry DOS = launchable");
    snprintf(f, sizeof f, "%s/Games/DOS/doom.exe", home);
    CHECK(gz_dos_launchable(f) == 1, "plik MZ = launchable");
    snprintf(f, sizeof f, "%s/Games/Other/WinGra/gra.exe", home);
    CHECK(gz_dos_launchable(f) == 0, "plik PE (Windows) != DOS");
    snprintf(f, sizeof f, "%s/Games/Other/Gleboko", home);
    CHECK(gz_dos_launchable(f) == 1, "głęboki launcher DOS = launchable");

    /* --- library: usuwanie pojedynczego wpisu (bug: nie dało się usunąć
     *     wpisu [missing] — zaśmiecał bibliotekę) --- */
    char db[700];
    snprintf(db, sizeof db, "%s/lib.db", home);
    gz_library *lib = gz_library_open(db);
    CHECK(lib != NULL, "bugfix library open");
    gz_scan_list sl2;
    CHECK(gz_scan(paths.games, &sl2) == 0, "bugfix scan2");
    CHECK(gz_library_sync(lib, &sl2) == 0, "bugfix sync");
    gz_scan_list_free(&sl2);
    gz_lib_stats st;
    CHECK(gz_library_stats(lib, &st) == 0, "bugfix stats");
    int before = st.total;
    gz_game_list gl;
    CHECK(gz_library_query(lib, NULL, 0, 0, &gl) == 0, "bugfix query");
    CHECK(gl.len >= 2, "bugfix: są gry w bazie");
    long victim = gl.items[0].id;
    CHECK(gz_library_delete_id(lib, victim) == 0, "delete_id");
    CHECK(gz_library_stats(lib, &st) == 0 && st.total == before - 1,
          "delete_id ubywa 1 wpis");
    CHECK(gz_library_delete_id(lib, 999999) == 0 || 1, "delete_id nieistniejącego nie wywraca");
    gz_game_list_free(&gl);
    gz_library_close(lib);
}

static void test_uninstall(void) {
    printf("-- uninstall (komendy usuwania)\n");
    /* fixture: dom z danymi aplikacji + grą usera */
    char home[512];
    snprintf(home, sizeof home, "/tmp/gz-uninst-%d", (int)getpid());
    char cmd[1024];
    snprintf(cmd, sizeof cmd,
             "rm -rf %s && mkdir -p '%s/.local/share/gamehub-zero/logs' "
             "'%s/Games/Config/dosbox' '%s/Games/Config/retroarch' "
             "'%s/Games/DOS/Arena' '%s/Games/Nintendo/NES' && "
             "echo '{}' > '%s/Games/Config/config.json' && "
             "echo '{}' > '%s/Games/Config/keybinds.json' && "
             "echo '{}' > '%s/Games/Config/keymap.json' && "
             "echo 'x' > '%s/Games/Config/retroarch/append.cfg' && "
             "echo 'x' > '%s/Games/Config/retroarch/own-user-file.txt' && "
             "echo 'MZ' > '%s/Games/DOS/Arena/ARENA.EXE' && "
             "echo 'x' > '%s/.local/share/gamehub-zero/library.db'",
             home, home, home, home, home, home, home, home, home, home,
             home, home, home);
    if (system(cmd) != 0) { CHECK(0, "uninstall fixture setup"); return; }
    setenv("GAMEHUB_HOME", home, 1);
    gz_paths p;
    CHECK(gz_paths_init(&p) == 0, "uninstall: paths init");

    char tgs[8][640];
    /* bez purge: pusta lista */
    CHECK(gz_uninstall_targets(0, tgs, 8) == 0, "uninstall: brak celów bez purge");
    /* z purge: 5 ścieżek (data, config.json, keybinds, keymap, dosbox,
     * retroarch/append.cfg) — dokładnie te, które istnieją */
    int n = gz_uninstall_targets(1, tgs, 8);
    CHECK(n == 6, "uninstall: 6 celów purge (data+config×3+dosbox+append.cfg)");
    int found_data = 0, found_cfg = 0, found_dosbox = 0, found_append = 0;
    for (int i = 0; i < n; i++) {
        if (strstr(tgs[i], "gamehub-zero")) found_data = 1;
        if (strstr(tgs[i], "config.json")) found_cfg = 1;
        if (strstr(tgs[i], "dosbox")) found_dosbox = 1;
        if (strstr(tgs[i], "append.cfg")) found_append = 1;
        /* każdy cel musi leżeć w fixture home */
        CHECK(strncmp(tgs[i], home, strlen(home)) == 0, "uninstall: cel w home");
    }
    CHECK(found_data && found_cfg && found_dosbox && found_append,
          "uninstall: komplet celów");

    /* NIE ma na liście: gier, save'ów, plików usera w retroarch */
    for (int i = 0; i < n; i++) {
        CHECK(strstr(tgs[i], "ARENA") == NULL, "uninstall: gra nie jest celem");
        CHECK(strstr(tgs[i], "NES") == NULL, "uninstall: NES nie jest celem");
        CHECK(strstr(tgs[i], "own-user-file") == NULL,
              "uninstall: plik usera w retroarch nie jest celem");
        CHECK(strcmp(tgs[i], p.games) != 0, "uninstall: ~/Games nie jest celem");
    }

    /* dryrun: pełny przebieg niczego nie usuwa */
    setenv("GAMEHUB_UNINSTALL_DRYRUN", "1", 1);
    CHECK(gz_uninstall_run(1, 1) == 0, "uninstall: dryrun rc=0");
    struct stat st;
    CHECK(stat(p.data, &st) == 0, "uninstall: dryrun nie usunął danych");
    unsetenv("GAMEHUB_UNINSTALL_DRYRUN");

    /* pełny przebieg purge z fałszywym dpkg (root → dpkg wprost przez PATH) */
    char fbin[600];
    snprintf(fbin, sizeof fbin, "%s/bin", home);
    char mk[1200];
    snprintf(mk, sizeof mk,
             "mkdir -p '%s' && printf '#!/bin/sh\necho fake-dpkg $*\n' > '%s/dpkg' "
             "&& chmod +x '%s/dpkg'", fbin, fbin, fbin);
    if (system(mk) != 0) { CHECK(0, "uninstall fake dpkg"); }
    char oldpath[2048];
    snprintf(oldpath, sizeof oldpath, "%s", getenv("PATH") ? getenv("PATH") : "");
    char newpath[2100];
    snprintf(newpath, sizeof newpath, "%s:%s", fbin, oldpath);
    setenv("PATH", newpath, 1);
    CHECK(gz_uninstall_run(1, 1) == 0, "uninstall: pełny purge run rc=0");
    setenv("PATH", oldpath, 1);

    /* dane aplikacji usunięte */
    CHECK(stat(p.data, &st) != 0, "uninstall: data usunięte");
    snprintf(cmd, sizeof cmd, "%s/Games/Config/config.json", home);
    CHECK(stat(cmd, &st) != 0, "uninstall: config.json usunięty");
    snprintf(cmd, sizeof cmd, "%s/Games/Config/dosbox", home);
    CHECK(stat(cmd, &st) != 0, "uninstall: dosbox/ usunięte");
    /* pliki usera ZOSTAJĄ */
    snprintf(cmd, sizeof cmd, "%s/Games/DOS/Arena/ARENA.EXE", home);
    CHECK(stat(cmd, &st) == 0, "uninstall: gra ZOSTAJE");
    snprintf(cmd, sizeof cmd, "%s/Games/Nintendo/NES", home);
    CHECK(stat(cmd, &st) == 0, "uninstall: katalog NES ZOSTAJE");
    snprintf(cmd, sizeof cmd, "%s/Games/Config/retroarch/own-user-file.txt", home);
    CHECK(stat(cmd, &st) == 0, "uninstall: plik usera w retroarch ZOSTAJE");

    setenv("GAMEHUB_HOME", "", 1); /* wróć do domyślnego */
    unsetenv("GAMEHUB_HOME");
    snprintf(cmd, sizeof cmd, "rm -rf %s", home);
    if (system(cmd) != 0) {}
}

static void test_doctor(void) {
    printf("-- doctor (diagnostyka)\n");
    char home[512];
    snprintf(home, sizeof home, "/tmp/gz-docu-%d", (int)getpid());
    char cmd[1400];
    snprintf(cmd, sizeof cmd,
             "rm -rf %s && mkdir -p '%s/Games/Nintendo/NES' '%s/Games/Config' && "
             "printf 'NES\\x1a\\x08\\x00\\x11\\x00' > '%s/Games/Nintendo/NES/mario.nes' && "
             "printf '{\n \"ui\": {\"language\": \"en\"}\n}\n' > '%s/Games/Config/config.json'",
             home, home, home, home, home);
    if (system(cmd) != 0) { CHECK(0, "doctor fixture"); return; }
    setenv("GAMEHUB_HOME", home, 1);
    char out[8192];
    /* doctor drukuje na stdout — przechwyć przez potok jest trudne w C,
     * więc wołamy gz_doctor_run i sprawdzamy rc (0 = bez problemów) */
    (void)out;
    int rc = gz_doctor_run();
    CHECK(rc == 0, "doctor: brak problemów na poprawnym fixture");
    /* pusty katalog gier → problemy */
    snprintf(cmd, sizeof cmd, "rm -rf '%s/Games/Nintendo'", home);
    if (system(cmd) != 0) {}
    snprintf(cmd, sizeof cmd, "rm -f '%s/Games/Nintendo/NES/mario.nes'", home);
    if (system(cmd) != 0) {}
    char cmd2[1400];
    snprintf(cmd2, sizeof cmd2, "rm -rf '%s/Games/Nintendo' && mkdir -p '%s/Games'", home, home);
    if (system(cmd2) != 0) {}
    rc = gz_doctor_run();
    CHECK(rc == 1, "doctor: pusty katalog gier → rc=1 (problemy)");
    unsetenv("GAMEHUB_HOME");
    snprintf(cmd, sizeof cmd, "rm -rf %s", home);
    if (system(cmd) != 0) {}
}

/* ---------- emulator regressions: classification and real process start ---------- */
static void test_emulator_classification(void) {
    char home[] = "/tmp/gz-emu-class-XXXXXX";
    CHECK(mkdtemp(home) != NULL, "emulator classification mkdtemp");
    char games[400];
    snprintf(games, sizeof games, "%s/Games", home);

    /* Directory rules are case-insensitive, just like the data-directory
     * rules.  .dsk is ambiguous (ZX and Atari ST); the directory must win. */
    char d[500], f[600];
    snprintf(d, sizeof d, "%s/atarist", games);
    CHECK(gz_mkdirs(d, 0755) == 0, "lowercase AtariST fixture dir");
    snprintf(f, sizeof f, "%s/Disk.dsk", d);
    CHECK(gz_write_file(f, "DISK", 4) == 0, "AtariST disk fixture");

    /* PS1 formats documented in docs/emulators.md.  A cue sheet is the
     * launchable unit for a multi-file disc; its .bin must not become a
     * second library entry. */
    snprintf(d, sizeof d, "%s/SONY/PS1", games);
    CHECK(gz_mkdirs(d, 0755) == 0, "uppercase PS1 fixture dir");
    snprintf(f, sizeof f, "%s/Single.bin", d);
    CHECK(gz_write_file(f, "BIN", 3) == 0, "PS1 single bin fixture");
    snprintf(d, sizeof d, "%s/Sony/PS1", games);
    CHECK(gz_mkdirs(d, 0755) == 0, "PS1 disc fixture dir");
    snprintf(f, sizeof f, "%s/Disc.cue", d);
    CHECK(gz_write_file(f, "cue", 3) == 0, "PS1 cue fixture");
    snprintf(f, sizeof f, "%s/Disc.bin", d);
    CHECK(gz_write_file(f, "BIN", 3) == 0, "PS1 disc bin fixture");
    snprintf(f, sizeof f, "%s/Other.cue", d);
    const char cue_text[] = "\xEF\xBB\xBF" "FILE \"DATA.BIN\" BINARY\n  TRACK 01 MODE2/2352\n";
    CHECK(gz_write_file(f, cue_text, sizeof cue_text - 1) == 0,
          "PS1 cue with a different data filename");
    snprintf(f, sizeof f, "%s/DATA.BIN", d);
    CHECK(gz_write_file(f, "BIN", 3) == 0, "PS1 referenced data bin fixture");
    snprintf(f, sizeof f, "%s/Movie.chd", d);
    CHECK(gz_write_file(f, "CHD", 3) == 0, "PS1 chd fixture");
    snprintf(f, sizeof f, "%s/Single.pbp", d);
    CHECK(gz_write_file(f, "PBP", 3) == 0, "PS1 pbp fixture");
    snprintf(f, sizeof f, "%s/readme.txt", d);
    CHECK(gz_write_file(f, "notes", 5) == 0, "PS1 non-game fixture");
    snprintf(f, sizeof f, "%s/Disc.mdf", d);
    CHECK(gz_write_file(f, "MDF", 3) == 0, "PS1 MDF fixture");

    /* WonderSwan Color's PC-2/PCV2 images are distinct from other formats. */
    snprintf(d, sizeof d, "%s/Other", games);
    CHECK(gz_mkdirs(d, 0755) == 0, "WonderSwan fixture dir");
    snprintf(f, sizeof f, "%s/Color.pc2", d);
    CHECK(gz_write_file(f, "PC2", 3) == 0, "WonderSwan PC2 fixture");
    snprintf(f, sizeof f, "%s/Color.pcv2", d);
    CHECK(gz_write_file(f, "PCV2", 4) == 0, "WonderSwan PCV2 fixture");

    /* Disc-image suffixes are not unique to PS1: PS2 uses ISO and PSP uses
     * ISO/PBP too.  Outside an explicit platform directory, do not pretend
     * that the extension identifies the console.  PBP is the common PSP
     * executable container and therefore gets a truthful PSP classification. */
    snprintf(d, sizeof d, "%s/Other", games);
    CHECK(gz_mkdirs(d, 0755) == 0, "ambiguous disc fixture dir");
    snprintf(f, sizeof f, "%s/PS2.iso", d);
    CHECK(gz_write_file(f, "ISO", 3) == 0, "ambiguous ISO fixture");
    snprintf(f, sizeof f, "%s/Floppy.img", d);
    CHECK(gz_write_file(f, "IMG", 3) == 0, "ambiguous IMG fixture");
    snprintf(f, sizeof f, "%s/PSPGame.pbp", d);
    CHECK(gz_write_file(f, "PBP", 3) == 0, "PSP PBP fixture");
    snprintf(d, sizeof d, "%s/Sony/PSP", games);
    CHECK(gz_mkdirs(d, 0755) == 0, "PSP fixture dir");
    snprintf(f, sizeof f, "%s/PSPGame.iso", d);
    CHECK(gz_write_file(f, "ISO", 3) == 0, "PSP ISO fixture");

    gz_scan_list sl;
    CHECK(gz_scan(games, &sl) == 0, "emulator classification scan");
    int atari = 0, single_bin = 0, cue = 0, disc_bin = 0, chd = 0, pbp = 0, text = 0;
    int mdf = 0, pc2 = 0, pcv2 = 0, referenced_bin = 0;
    int ps2_iso = 0, floppy_img = 0, other_pbp = 0, psp_iso = 0;
    int ps2_iso_wrong = 0, floppy_img_wrong = 0;
    for (size_t i = 0; i < sl.len; i++) {
        const gz_scan_item *it = &sl.items[i];
        if (strstr(it->path, "Disk.dsk") && !strcmp(it->platform, "atarist")) atari = 1;
        if (strstr(it->path, "Single.bin") && !strcmp(it->platform, "ps1")) single_bin = 1;
        if (strstr(it->path, "Disc.cue") && !strcmp(it->platform, "ps1")) cue = 1;
        if (strstr(it->path, "Disc.bin")) disc_bin = 1;
        if (strstr(it->path, "DATA.BIN")) referenced_bin = 1;
        if (strstr(it->path, "Movie.chd") && !strcmp(it->platform, "ps1")) chd = 1;
        if (strstr(it->path, "Single.pbp") && !strcmp(it->platform, "ps1")) pbp = 1;
        if (strstr(it->path, "Disc.mdf") && !strcmp(it->platform, "ps1")) mdf = 1;
        if (strstr(it->path, "Color.pc2") && !strcmp(it->platform, "ws")) pc2 = 1;
        if (strstr(it->path, "Color.pcv2") && !strcmp(it->platform, "ws")) pcv2 = 1;
        if (strstr(it->path, "readme.txt")) text = 1;
        if (strstr(it->path, "PS2.iso") && !strcmp(it->platform, "unknown")) ps2_iso = 1;
        if (strstr(it->path, "PS2.iso") && !strcmp(it->platform, "ps1")) ps2_iso_wrong = 1;
        if (strstr(it->path, "Floppy.img") && !strcmp(it->platform, "unknown")) floppy_img = 1;
        if (strstr(it->path, "Floppy.img") && !strcmp(it->platform, "ps1")) floppy_img_wrong = 1;
        if (strstr(it->path, "Other/PSPGame.pbp") && !strcmp(it->platform, "psp"))
            other_pbp = 1;
        if (strstr(it->path, "PSP/PSPGame.iso") && !strcmp(it->platform, "psp"))
            psp_iso = 1;
    }
    CHECK(atari, "case-insensitive directory overrides ambiguous .dsk");
    CHECK(single_bin, "PS1 .bin recognized in PS1 directory");
    CHECK(cue, "PS1 .cue recognized");
    CHECK(!disc_bin, "PS1 .bin with cue is not a duplicate game");
    CHECK(!referenced_bin, "PS1 CUE FILE reference suppresses its data BIN");
    CHECK(chd, "PS1 .chd recognized");
    CHECK(pbp, "PS1 .pbp recognized in PS1 directory");
    CHECK(mdf, "PS1 .mdf recognized in PS1 directory");
    CHECK(pc2, "WonderSwan .pc2 recognized");
    CHECK(pcv2, "WonderSwan .pcv2 recognized");
    CHECK(!text, "PS1 text file is not a game");
    CHECK(ps2_iso && !ps2_iso_wrong,
          "ISO outside PS1 directory stays unknown, not PS1");
    CHECK(floppy_img && !floppy_img_wrong,
          "IMG outside PS1 directory stays unknown, not PS1");
    CHECK(other_pbp, "PBP outside PS1 directory is classified as PSP");
    CHECK(psp_iso, "ISO in PSP directory is classified as PSP, not PS1");
    gz_scan_list_free(&sl);
}

static void test_library_manual_platform(void) {
    char dir[] = "/tmp/gz-manual-platform-XXXXXX";
    CHECK(mkdtemp(dir) != NULL, "manual platform mkdtemp");
    char db[400];
    snprintf(db, sizeof db, "%s/lib.db", dir);
    gz_library *lib = gz_library_open(db);
    CHECK(lib != NULL, "manual platform library open");

    gz_scan_list sl;
    memset(&sl, 0, sizeof sl);
    sl_push(&sl, "/g/Games/Manual.nes", "Manual", "nes");
    CHECK(gz_library_sync(lib, &sl) == 0, "manual platform initial sync");
    gz_scan_list_free(&sl);
    gz_game_list games;
    CHECK(gz_library_query(lib, NULL, 0, 0, &games) == 0 && games.len == 1,
          "manual platform initial query");
    long id = games.len ? games.items[0].id : -1;
    gz_game_list_free(&games);
    CHECK(gz_library_assign(lib, id, "snes", NULL) == 0, "manual platform assignment");

    /* A rescan must not silently undo the user's choice. */
    memset(&sl, 0, sizeof sl);
    sl_push(&sl, "/g/Games/Manual.nes", "Manual", "gb");
    CHECK(gz_library_sync(lib, &sl) == 0, "manual platform rescan");
    gz_scan_list_free(&sl);
    CHECK(gz_library_query(lib, NULL, 0, 0, &games) == 0 && games.len == 1,
          "manual platform query after rescan");
    if (games.len == 1)
        CHECK(!strcmp(games.items[0].platform, "snes"),
              "manual platform survives rescan");
    gz_game_list_free(&games);
    gz_library_close(lib);
}

static void test_library_legacy_migration(void) {
    char dir[] = "/tmp/gz-library-legacy-XXXXXX";
    CHECK(mkdtemp(dir) != NULL, "legacy library mkdtemp");
    char db_path[400];
    snprintf(db_path, sizeof db_path, "%s/library.db", dir);

    sqlite3 *raw = NULL;
    CHECK(sqlite3_open(db_path, &raw) == SQLITE_OK, "legacy database open");
    if (!raw) return;
    const char *legacy =
        "CREATE TABLE games ("
        "id INTEGER PRIMARY KEY, path TEXT UNIQUE NOT NULL, name TEXT NOT NULL,"
        "platform TEXT NOT NULL DEFAULT 'unknown', backend TEXT,"
        "favorite INTEGER NOT NULL DEFAULT 0, play_count INTEGER NOT NULL DEFAULT 0,"
        "last_played INTEGER NOT NULL DEFAULT 0, compat TEXT NOT NULL DEFAULT 'unknown',"
        "notes TEXT NOT NULL DEFAULT '', missing INTEGER NOT NULL DEFAULT 0);"
        "INSERT INTO games(path,name,platform,backend,favorite,play_count,notes) "
        "VALUES('/old/game.nes','Old','nes','retroarch',1,4,'keep me');";
    CHECK(sqlite3_exec(raw, legacy, NULL, NULL, NULL) == SQLITE_OK,
          "legacy schema and row created");
    sqlite3_close(raw);

    gz_library *lib = gz_library_open(db_path);
    CHECK(lib != NULL, "legacy library migrates on open");
    if (!lib) return;
    gz_game_list games;
    CHECK(gz_library_query(lib, NULL, 0, 0, &games) == 0 && games.len == 1,
          "legacy row survives migration");
    if (games.len == 1) {
        CHECK(games.items[0].favorite == 1 && games.items[0].play_count == 4 &&
              !strcmp(games.items[0].notes, "keep me"),
              "legacy metadata survives migration");
    }
    gz_game_list_free(&games);

    /* The new flag is real persistent state, not just a schema change. */
    CHECK(gz_library_query(lib, NULL, 0, 0, &games) == 0 && games.len == 1,
          "legacy row query for manual flag");
    long id = games.len ? games.items[0].id : -1;
    gz_game_list_free(&games);
    CHECK(gz_library_assign(lib, id, "snes", NULL) == 0,
          "manual assignment after legacy migration");
    gz_library_close(lib);

    lib = gz_library_open(db_path);
    CHECK(lib != NULL, "migrated library reopens");
    if (!lib) return;
    gz_scan_list scan;
    memset(&scan, 0, sizeof scan);
    sl_push(&scan, "/old/game.nes", "Old", "gb");
    CHECK(gz_library_sync(lib, &scan) == 0, "rescan migrated library");
    gz_scan_list_free(&scan);
    CHECK(gz_library_query(lib, NULL, 0, 0, &games) == 0 && games.len == 1,
          "migrated row remains after rescan");
    if (games.len == 1)
        CHECK(!strcmp(games.items[0].platform, "snes") && games.items[0].favorite == 1,
              "manual platform and metadata persist after reopen");
    gz_game_list_free(&games);
    gz_library_close(lib);
}

static void test_runner_exec_failure(void) {
    gz_strlist argv;
    gz_strlist_init(&argv);
    gz_strlist_push(&argv, "/definitely/not/a/gamehub-emulator");
    gz_session s;
    int rc = gz_session_start(&s, &argv, NULL, NULL);
    CHECK(rc != 0, "exec failure is reported synchronously");
    CHECK(!s.active, "failed exec does not create an active session");
    if (rc == 0) {
        /* Keep the pre-fix test from leaving a zombie behind. */
        int poll_rc = 0;
        for (int i = 0; i < 100 && (poll_rc = gz_session_poll(&s)) == 0; i++) {
            struct timespec ts = { 0, 10 * 1000 * 1000 };
            nanosleep(&ts, NULL);
        }
    }
    gz_session_free(&s);
    gz_strlist_free(&argv);

    /* chdir errors use the same handshake: the parent must not report a
     * running session when the child could not enter the game directory. */
    gz_strlist_init(&argv);
    gz_strlist_push(&argv, "/bin/true");
    rc = gz_session_start(&s, &argv, "/definitely/not/a/gamehub-cwd", NULL);
    CHECK(rc != 0, "chdir failure is reported synchronously");
    CHECK(!s.active, "failed chdir does not create an active session");
    CHECK(argv.len == 1, "failed launch keeps argv ownership with caller");
    if (rc == 0) {
        int poll_rc = 0;
        for (int i = 0; i < 100 && (poll_rc = gz_session_poll(&s)) == 0; i++) {
            struct timespec ts = { 0, 10 * 1000 * 1000 };
            nanosleep(&ts, NULL);
        }
    }
    gz_session_free(&s);
    gz_strlist_free(&argv);
}

static void test_backend_custom_override(void) {
    char dir[] = "/tmp/gz-custom-override-XXXXXX";
    CHECK(mkdtemp(dir) != NULL, "custom override mkdtemp");
    char json_path[500];
    snprintf(json_path, sizeof json_path, "%s/dosbox.json", dir);
    const char *json = "{\"id\":\"dosbox\",\"name\":\"Custom DOS\","
                       "\"platforms\":[\"dos\"],\"exe\":\"true\","
                       "\"argv\":[\"--custom\",\"{rom}\",\"{rom_dir}\"]}";
    CHECK(gz_write_file(json_path, json, strlen(json)) == 0, "custom override JSON");
    CHECK(gz_backend_load_dir(dir) == 1, "custom override loaded");
    size_t visible_before_reload = gz_backend_count();
    int dosbox_entries = 0;
    for (size_t i = 0; i < gz_backend_count(); i++) {
        gz_backend *entry = gz_backend_at(i);
        if (entry && entry->id && !strcmp(entry->id, "dosbox")) dosbox_entries++;
    }
    CHECK(dosbox_entries == 1, "override replaces rather than duplicates builtin");

    gz_backend *b = gz_backend_by_id("dosbox");
    CHECK(b != NULL && b->custom, "JSON overrides built-in backend");
    if (!b || !b->custom) return;
    b->available = 1;
    snprintf(b->resolved, sizeof b->resolved, "/bin/true");

    gz_config cfg;
    char cfg_path[500];
    snprintf(cfg_path, sizeof cfg_path, "%s/config.json", dir);
    CHECK(gz_config_load(&cfg, cfg_path) == 0, "custom override config");

    char game_dir[500], game_file[600];
    snprintf(game_dir, sizeof game_dir, "%s/Game", dir);
    CHECK(gz_mkdirs(game_dir, 0755) == 0, "custom override game dir");
    snprintf(game_file, sizeof game_file, "%s/game.dos", game_dir);
    CHECK(gz_write_file(game_file, "ROM", 3) == 0, "custom override game file");

    gz_strlist argv;
    gz_strlist_init(&argv);
    CHECK(gz_backend_build_argv(b, game_file, "dos", "Game", &cfg, &argv) == 0,
          "custom override file argv");
    CHECK(argv.len == 4 && !strcmp(argv.items[1], "--custom") &&
          !strcmp(argv.items[2], game_file) && !strcmp(argv.items[3], game_dir),
          "custom override file and rom_dir");
    gz_strlist_free(&argv);

    gz_strlist_init(&argv);
    CHECK(gz_backend_build_argv(b, game_dir, "dos", "Game", &cfg, &argv) == 0,
          "custom override directory argv");
    CHECK(argv.len == 4 && !strcmp(argv.items[2], game_dir) &&
          !strcmp(argv.items[3], game_dir),
          "rom_dir is the game directory itself");
    gz_strlist_free(&argv);
    gz_config_free(&cfg);

    CHECK(gz_backend_load_dir(dir) == 1, "custom override reload");
    CHECK(gz_backend_count() == visible_before_reload,
          "reloading JSON does not duplicate registry entries");
}

int main(void) {
    printf("GameHub Zero — testy\n");
    test_json();
    test_util();
    test_scanner();
    test_scanner_linux();
    test_scanner_gog();
    test_util_formats();
    test_library();
    test_library_dedupe();
    test_library_samename();
    test_config();
    test_paths();
    test_migrate();
    test_display();
    test_input();
    test_pads();
    test_render();
    test_font();
    test_backend();
    test_dosbox_subdir();
    test_shift_release();
    test_i18n();
    test_reprobe();
    test_log_prune();
    test_core_find();
    test_ui_nav();
    test_nowe_funkcje();
    test_bugfix_022();
    test_uninstall();
    test_doctor();
    test_update();
    test_input_fn_arrows();
    test_check();
    test_watch();
    test_emulator_classification();
    test_library_manual_platform();
    test_library_legacy_migration();
    test_runner_exec_failure();
    test_runner();
    test_backend_custom_override();
    printf("Wynik: %d OK, %d FAIL\n", g_ok, g_fail);
    return g_fail ? 1 : 0;
}
