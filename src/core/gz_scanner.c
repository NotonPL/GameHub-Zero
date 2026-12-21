#include "gz_scanner.h"
#include "gz_util.h"
#include "gz_log.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <dirent.h>
#include <sys/stat.h>

/* ---- katalog → platforma (katalog z promptu jest nadrzędny) ---- */
typedef struct { const char *dir; const char *platform; } dir_rule;

static const dir_rule DIR_RULES[] = {
    { "/Nintendo/NES/", "nes" },
    { "/Nintendo/SNES/", "snes" },
    { "/Nintendo/GameBoyColor/", "gbc" },
    { "/Nintendo/GameBoy/", "gb" },      /* po GBC! */
    { "/Nintendo/GameBoyAdvance/", "gba" },
    { "/Nintendo/NintendoDS/", "nds" },
    { "/Sega/MasterSystem/", "sms" },
    { "/Sega/GameGear/", "gg" },
    { "/Sega/MegaDrive/", "md" },
    { "/Sony/PS1/", "ps1" },
    { "/Sony/PSP/", "psp" },
    { "/ScummVM/", "scummvm" },
    { "/Linux/", "linux" },
    { "/DOS/", "dos" },
    /* UWAGA: /Other/ celowo bez reguły — pliki tam klasyfikowane wyłącznie
     * po rozszerzeniu (nie dodajemy np. notes.txt jako gry). */
    { NULL, NULL }
};

/* ---- rozszerzenie → platforma (fallback poza katalogami specjalistycznymi) ---- */
typedef struct { const char *ext; const char *platform; } ext_rule;

static const ext_rule EXT_RULES[] = {
    { ".nes", "nes" }, { ".fds", "nes" }, { ".unf", "nes" }, { ".unif", "nes" },
    { ".sfc", "snes" }, { ".smc", "snes" }, { ".fig", "snes" }, { ".swc", "snes" },
    { ".gb", "gb" }, { ".gbc", "gbc" }, { ".gba", "gba" }, { ".nds", "nds" },
    { ".sms", "sms" }, { ".gg", "gg" },
    { ".md", "md" }, { ".gen", "md" }, { ".smd", "md" },
    { ".pce", "pce" }, { ".ngp", "ngp" }, { ".ngc", "ngp" },
    { ".ws", "ws" }, { ".wsc", "ws" },
    { ".a26", "a2600" }, { ".a78", "a7800" }, { ".lnx", "lynx" },
    { ".scummvm", "scummvm" },
    { NULL, NULL }
};

/* Rozszerzenia DOS — jednostka gry bywa katalogiem */
static const char *const DOS_EXTS[] = { ".exe", ".com", ".bat", NULL };

static int has_ext(const char *name, const char *ext) {
    return gz_ends_with_ci(name, ext);
}

static int is_zip(const char *name) { return gz_ends_with_ci(name, ".zip"); }

/* Minimalny parser ZIP: lokalizuje EOCD (PK\x05\x06), czyta offset central
 * directory i przegląda wpisy szukając .exe/.com/.bat — rozpoznaje spakowane
 * gry DOS bez rozpakowywania. */
static unsigned le32(const unsigned char *p) {
    return (unsigned)p[0] | ((unsigned)p[1] << 8) |
           ((unsigned)p[2] << 16) | ((unsigned)p[3] << 24);
}

static int zip_looks_like_dos(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return 0; }
    long fsize = ftell(f);
    if (fsize < 22) { fclose(f); return 0; }

    /* okno: EOCD + maks. komentarz (65535) na końcu pliku */
    long win = fsize > 65557 ? 65557 : fsize;
    fseek(f, fsize - win, SEEK_SET);
    unsigned char *buf = gz_xmalloc((size_t)win);
    size_t got = fread(buf, 1, (size_t)win, f);
    fclose(f);

    /* EOCD od końca: 50 4b 05 06 */
    long eocd = -1;
    for (size_t i = got; i >= 4; i--) {
        if (buf[i-4] == 0x50 && buf[i-3] == 0x4b &&
            buf[i-2] == 0x05 && buf[i-1] == 0x06) {
            eocd = (long)i - 4;
            break;
        }
    }
    if (eocd < 0 || (size_t)eocd + 22 > got) { free(buf); return 0; }
    unsigned cd_size = le32(buf + eocd + 12);
    unsigned cd_off  = le32(buf + eocd + 16);
    free(buf);
    if (cd_size == 0 || cd_size > 64u * 1024 * 1024) return 0;

    FILE *g = fopen(path, "rb");
    if (!g) return 0;
    if (fseek(g, (long)cd_off, SEEK_SET) != 0) { fclose(g); return 0; }
    unsigned char *cd = gz_xmalloc(cd_size);
    size_t cg = fread(cd, 1, cd_size, g);
    fclose(g);

    int found = 0;
    size_t p = 0;
    while (p + 46 <= cg) {
        if (!(cd[p] == 0x50 && cd[p+1] == 0x4b && cd[p+2] == 0x01 && cd[p+3] == 0x02))
            break;
        unsigned nlen = (unsigned)cd[p+28] | ((unsigned)cd[p+29] << 8);
        unsigned elen = (unsigned)cd[p+30] | ((unsigned)cd[p+31] << 8);
        unsigned clen = (unsigned)cd[p+32] | ((unsigned)cd[p+33] << 8);
        if (p + 46 + nlen > cg) break;
        char nm[512];
        size_t cp = nlen < sizeof nm - 1 ? nlen : sizeof nm - 1;
        memcpy(nm, cd + p + 46, cp);
        nm[cp] = 0;
        for (int d = 0; DOS_EXTS[d]; d++)
            if (has_ext(nm, DOS_EXTS[d])) { found = 1; break; }
        if (found) break;
        p += 46 + (size_t)nlen + elen + clen;
    }
    free(cd);
    return found;
}

static int is_elf_aarch64(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    unsigned char mag[20];
    size_t got = fread(mag, 1, sizeof mag, f);
    fclose(f);
    if (got < 20 || mag[0] != 0x7f || mag[1] != 'E' || mag[2] != 'L' || mag[3] != 'F')
        return 0;
    /* e_machine offset 18: 0xB7 = AArch64 */
    return mag[18] == 0xB7 && mag[19] == 0x00;
}

const char *gz_platform_display_name(const char *id) {
    if (!id) return "Inne";
    /* Nazwy krótkie — mieszczą się w wierszu 320 px bez ucinania. */
    static const struct { const char *id, *name; } N[] = {
        { "nes", "NES" }, { "snes", "SNES" },
        { "gb", "Game Boy" }, { "gbc", "Game Boy Color" },
        { "gba", "Game Boy Advance" }, { "nds", "NDS" },
        { "sms", "Master System" }, { "gg", "Game Gear" },
        { "md", "Mega Drive" }, { "ps1", "PS1" }, { "psp", "PSP" },
        { "dos", "DOS" }, { "scummvm", "ScummVM" },
        { "linux", "Linux" }, { "pce", "PCE" }, { "ngp", "Neo Geo Pocket" },
        { "ws", "WonderSwan" }, { "a2600", "Atari 2600" }, { "a7800", "Atari 7800" },
        { "lynx", "Atari Lynx" }, { "other", "Other" }, { "unknown", "Unknown" },
        { NULL, NULL }
    };
    for (int i = 0; N[i].id; i++)
        if (strcmp(N[i].id, id) == 0) return N[i].name;
    return id;
}

const char *gz_platform_group(const char *id) {
    if (!id) return "Other";
    if (!strcmp(id, "nes") || !strcmp(id, "snes") || !strcmp(id, "gb") ||
        !strcmp(id, "gbc") || !strcmp(id, "gba") || !strcmp(id, "nds")) return "Nintendo";
    if (!strcmp(id, "sms") || !strcmp(id, "gg") || !strcmp(id, "md")) return "Sega";
    if (!strcmp(id, "ps1") || !strcmp(id, "psp")) return "Sony";
    if (!strcmp(id, "dos")) return "DOS";
    if (!strcmp(id, "scummvm")) return "Adventure";
    if (!strcmp(id, "linux")) return "Linux";
    return "Other";
}

/* ---- katalog specjalistyczny w ścieżce → platforma ---- */
static const char *platform_from_path(const char *path) {
    for (int i = 0; DIR_RULES[i].dir; i++)
        if (strstr(path, DIR_RULES[i].dir)) return DIR_RULES[i].platform;
    return NULL;
}

static void list_push(gz_scan_list *l, gz_scan_item it) {
    if (l->len == l->cap) {
        l->cap = l->cap ? l->cap * 2 : 32;
        l->items = gz_xrealloc(l->items, l->cap * sizeof *l->items);
    }
    l->items[l->len++] = it;
}

static void add_file(gz_scan_list *l, const char *path, const char *platform) {
    char name[512];
    gz_basename_noext(path, name, sizeof name);
    struct stat st;
    long long size = stat(path, &st) == 0 ? (long long)st.st_size : 0;
    gz_scan_item it = { gz_strdup(path), gz_strdup(name),
                        gz_strdup(platform ? platform : "unknown"), 0, size };
    list_push(l, it);
}

static void add_dir_game(gz_scan_list *l, const char *path, const char *platform, const char *name) {
    gz_scan_item it = { gz_strdup(path), gz_strdup(name),
                        gz_strdup(platform ? platform : "unknown"), 1, 0 };
    list_push(l, it);
}

/* Config, Saves, States, Screenshots, BIOS nie zawierają gier — porównanie
 * dokładnie pierwszego segmentu ścieżki (bez fałszywych trafień typu "ConfigX"). */
static int is_skipped_root(const char *rel) {
    static const char *const skip[] = { "Config", "Saves", "States",
                                       "Screenshots", "BIOS", NULL };
    for (int i = 0; skip[i]; i++) {
        size_t n = strlen(skip[i]);
        if (!strncmp(rel, skip[i], n) && (rel[n] == 0 || rel[n] == '/'))
            return 1;
    }
    return 0;
}

int gz_scan_skipped(const char *rel) {
    return rel && *rel ? is_skipped_root(rel) : 0;
}

static void scan_dir(const char *games_root, const char *dir, const char *rel,
                     gz_scan_list *out, int depth) {
    (void)games_root;
    if (depth > 5) return;
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        char path[2048], nrel[1024];
        snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
        snprintf(nrel, sizeof nrel, "%s/%s", rel, e->d_name);
        if (rel[0] && is_skipped_root(nrel)) continue;

        struct stat st;
        if (lstat(path, &st) != 0) continue;
        if (S_ISLNK(st.st_mode)) {
            if (stat(path, &st) != 0) continue; /* liczymy cele linków */
        }

        if (S_ISDIR(st.st_mode)) {
            const char *plat = platform_from_path(path);
            /* Podkatalog platformy (np. .../NES) — schodzimy głębiej bez tworzenia gry */
            int is_platform_dir = plat && depth == 0;
            /* Katalog gry DOS: zawiera exe/com/bat/zip → jednostka gry */
            if (plat && !strcmp(plat, "dos")) {
                int has_game = 0;
                DIR *dd = opendir(path);
                if (dd) {
                    struct dirent *ee;
                    while ((ee = readdir(dd))) {
                        if (ee->d_name[0] == '.') continue;
                        for (int i = 0; DOS_EXTS[i]; i++)
                            if (has_ext(ee->d_name, DOS_EXTS[i])) { has_game = 1; break; }
                        if (!has_game && is_zip(ee->d_name)) has_game = 1;
                        if (has_game) break;
                    }
                    closedir(dd);
                }
                if (has_game) {
                    add_dir_game(out, path, "dos", e->d_name);
                    continue;
                }
            }
            /* ScummVM: katalog z plikiem *.scummvm lub danymi gry */
            if (plat && !strcmp(plat, "scummvm")) {
                int has_stub = 0;
                DIR *dd = opendir(path);
                if (dd) {
                    struct dirent *ee;
                    while ((ee = readdir(dd))) {
                        if (has_ext(ee->d_name, ".scummvm")) { has_stub = 1; break; }
                    }
                    closedir(dd);
                }
                if (has_stub) {
                    add_dir_game(out, path, "scummvm", e->d_name);
                    continue;
                }
            }
            if (is_platform_dir || depth > 0 || plat) {
                scan_dir(games_root, path, nrel, out, depth + 1);
            } else {
                /* zwykły katalog w Other/ — traktuj jako grę-mozaikę? schodzimy głębiej */
                scan_dir(games_root, path, nrel, out, depth + 1);
            }
        } else if (S_ISREG(st.st_mode)) {
            if (st.st_size == 0) continue;
            const char *plat = platform_from_path(path);
            if (plat && !strcmp(plat, "dos")) {
                for (int i = 0; DOS_EXTS[i]; i++)
                    if (has_ext(e->d_name, DOS_EXTS[i])) { add_file(out, path, "dos"); plat = NULL; break; }
                if (!plat) continue;
                if (is_zip(e->d_name)) {
                    if (zip_looks_like_dos(path)) add_file(out, path, "dos");
                    continue;
                }
                continue; /* inne pliki w DOS/ pomijamy */
            }
            if (plat && !strcmp(plat, "linux")) {
                /* w Linux/ tylko wykonywalne ELF aarch64 — pliki danych gry
                 * (bmp/wav/ogg w podkatalogach) NIE są grami (fix: Linux 31) */
                if (is_elf_aarch64(path)) add_file(out, path, "linux");
                continue;
            }
            if (!plat) {
                for (int i = 0; EXT_RULES[i].ext; i++)
                    if (has_ext(e->d_name, EXT_RULES[i].ext)) {
                        plat = EXT_RULES[i].platform;
                        break;
                    }
            }
            if (!plat) {
                if (is_zip(e->d_name)) {
                    if (zip_looks_like_dos(path)) plat = "dos";
                } else if (is_elf_aarch64(path)) {
                    plat = "linux";
                }
            }
            if (plat) add_file(out, path, plat);
            /* bez rozpoznania: nie dodajemy — użytkownik przypisze ręcznie przez UI */
        }
    }
    closedir(d);
}

int gz_scan(const char *games_root, gz_scan_list *out) {
    memset(out, 0, sizeof *out);
    if (!games_root || !gz_is_dir(games_root)) return -1;
    scan_dir(games_root, games_root, "", out, 0);
    GZ_INFO("scan: %zu rozpoznanych gier w %s", out->len, games_root);
    return 0;
}

void gz_scan_list_free(gz_scan_list *l) {
    for (size_t i = 0; i < l->len; i++) {
        free(l->items[i].path);
        free(l->items[i].name);
        free(l->items[i].platform);
    }
    free(l->items);
    memset(l, 0, sizeof *l);
}
