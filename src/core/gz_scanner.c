#include "gz_scanner.h"
#include "gz_util.h"
#include "gz_log.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <stdlib.h>
#include <ctype.h>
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
    { "/Nintendo/N64/", "n64" },
    { "/Nintendo/Nintendo64/", "n64" },
    { "/Sega/MasterSystem/", "sms" },
    { "/Sega/GameGear/", "gg" },
    { "/Sega/MegaDrive/", "md" },
    { "/Sony/PS1/", "ps1" },
    { "/Sony/PSP/", "psp" },
    { "/ScummVM/", "scummvm" },
    { "/Linux/", "linux" },
    { "/DOS/", "dos" },
    { "/C64/", "c64" },
    { "/ZX/", "zx" },
    { "/AtariST/", "atarist" },
    { "/Amiga/", "amiga" },
    { NULL, NULL }
};

/* ---- rozszerzenie → platforma (fallback poza katalogami specjalistycznymi) ---- */
typedef struct { const char *ext; const char *platform; } ext_rule;

static const ext_rule EXT_RULES[] = {
    { ".nes", "nes" }, { ".fds", "nes" }, { ".unf", "nes" }, { ".unif", "nes" },
    { ".sfc", "snes" }, { ".smc", "snes" }, { ".fig", "snes" }, { ".swc", "snes" },
    { ".gb", "gb" }, { ".gbc", "gbc" }, { ".gba", "gba" }, { ".nds", "nds" },
    { ".n64", "n64" }, { ".z64", "n64" }, { ".v64", "n64" },
    /* PBP is most commonly a PSP executable.  ISO remains ambiguous
     * (PS1, PS2, PSP, ...) and is only classified from its directory. */
    { ".pbp", "psp" },
    { ".sms", "sms" }, { ".gg", "gg" },
    { ".md", "md" }, { ".gen", "md" }, { ".smd", "md" },
    { ".adf", "amiga" }, { ".adz", "amiga" }, { ".dms", "amiga" },
    { ".pce", "pce" }, { ".ngp", "ngp" }, { ".ngc", "ngp" },
    { ".ws", "ws" }, { ".wsc", "ws" },
    { ".pc2", "ws" }, { ".pcv2", "ws" },
    { ".a26", "a2600" }, { ".a78", "a7800" }, { ".lnx", "lynx" },
    /* PS1 cue sheets and disc images are recognized below only in an
     * explicit PS1 directory.  These suffixes are shared by other consoles. */
    { ".scummvm", "scummvm" },
    /* Commodore 64 */
    { ".d64", "c64" }, { ".d71", "c64" }, { ".d81", "c64" },
    { ".g64", "c64" }, { ".prg", "c64" }, { ".p00", "c64" },
    /* ZX Spectrum */
    { ".z80", "zx" }, { ".sna", "zx" }, { ".tap", "zx" },
    { ".tzx", "zx" }, { ".dsk", "zx" },
    /* Atari ST */
    { ".st", "atarist" }, { ".stx", "atarist" },
    { ".msa", "atarist" }, { ".dim", "atarist" },
    { NULL, NULL }
};

/* Rozszerzenia DOS — jednostka gry bywa katalogiem */
static const char *const DOS_EXTS[] = { ".exe", ".com", ".bat", NULL };

static int has_ext(const char *name, const char *ext) {
    return gz_ends_with_ci(name, ext);
}

/* Case-insensitive substring search for the directory rules.  Paths on the
 * device are not normalized by the filesystem, so /sony/ps1 and /Sony/PS1
 * must describe the same platform. */
static int path_contains_ci(const char *path, const char *needle) {
    if (!path || !needle || !*needle) return 0;
    size_t n = strlen(needle);
    for (const char *p = path; *p; p++) {
        size_t i = 0;
        while (i < n && p[i] &&
               tolower((unsigned char)p[i]) == tolower((unsigned char)needle[i]))
            i++;
        if (i == n) return 1;
    }
    return 0;
}

/* Return whether a CUE sheet explicitly names the BIN as one of its FILE
 * entries.  The filename need not have the same stem as the CUE sheet. */
static int cue_references_file(const char *cue_path, const char *bin_name) {
    char *text = NULL;
    size_t text_len = 0;
    if (gz_read_file(cue_path, &text, &text_len) != 0) return 0;
    int found = 0;
    char *line = text;
    if (text_len >= 3 && (unsigned char)line[0] == 0xEF &&
        (unsigned char)line[1] == 0xBB && (unsigned char)line[2] == 0xBF)
        line += 3;
    while (line && *line && !found) {
        char *next = strchr(line, '\n');
        if (next) *next = 0;
        gz_trim(line);
        if (!strncasecmp(line, "FILE", 4) && isspace((unsigned char)line[4])) {
            char *value = line + 4;
            while (isspace((unsigned char)*value)) value++;
            if (*value == '"') {
                value++;
                char *end = strchr(value, '"');
                if (end) *end = 0;
            } else {
                char *end = value;
                while (*end && !isspace((unsigned char)*end)) end++;
                *end = 0;
            }
            const char *base = value;
            for (char *p = value; *p; p++)
                if (*p == '/' || *p == '\\') base = p + 1;
            if (*base && !gz_strcasecmp(base, bin_name)) found = 1;
        }
        if (!next) break;
        line = next + 1;
    }
    free(text);
    return found;
}

/* A PS1 multi-disc release commonly contains Game.cue + Game.bin.  The cue
 * sheet is the content passed to RetroArch; adding the bin as another game
 * would create a duplicate and make the library ambiguous. */
static int ps1_bin_has_cue(const char *path, const char *name) {
    char dir[2048], base[256];
    snprintf(dir, sizeof dir, "%s", path);
    snprintf(base, sizeof base, "%s", name);
    char *slash = strrchr(dir, '/');
    if (!slash) return 0;
    *slash = 0;
    char *dot = strrchr(base, '.');
    if (dot) *dot = 0;

    DIR *d = opendir(dir);
    if (!d) return 0;
    int found = 0;
    struct dirent *e;
    while (!found && (e = readdir(d))) {
        if (!has_ext(e->d_name, ".cue")) continue;
        char cue_base[256];
        snprintf(cue_base, sizeof cue_base, "%s", e->d_name);
        dot = strrchr(cue_base, '.');
        if (dot) *dot = 0;
        if (!gz_strcasecmp(base, cue_base)) found = 1;
        if (!found) {
            char cue_path[2200];
            snprintf(cue_path, sizeof cue_path, "%s/%s", dir, e->d_name);
            if (cue_references_file(cue_path, name)) found = 1;
        }
    }
    closedir(d);
    return found;
}

static int ps1_bin_is_bios(const char *name) {
    static const char *const prefixes[] = {
        "scph", "sms_rom", "gg_rom", "gba_bios", "psp_bios", NULL
    };
    for (int i = 0; prefixes[i]; i++) {
        if (strlen(name) >= strlen(prefixes[i]) &&
            !strncasecmp(name, prefixes[i], strlen(prefixes[i])))
            return 1;
    }
    return 0;
}

static int is_zip(const char *name) { return gz_ends_with_ci(name, ".zip"); }

/* Known disc formats whose suffix alone does not identify a console.  Keep
 * them visible as "unknown" so the user can assign the platform manually. */
static int is_ambiguous_disc(const char *name) {
    static const char *const exts[] = {
        ".iso", ".img", ".cue", ".chd", ".mdf", ".toc", ".cbn",
        ".m3u", ".ccd", NULL
    };
    for (int i = 0; exts[i]; i++)
        if (has_ext(name, exts[i])) return 1;
    return 0;
}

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
    unsigned short mach = 0;
    if (!gz_is_elf(path, &mach)) return 0;
    return mach == 0xB7;                /* e_machine: AArch64 */
}

/* Nazwa katalogu nie może być strukturą biblioteki (kontenerem) —
 * inaczej cały Games/DOS albo Games/Other „byłby jedną grą”. */
static int is_container_name(const char *name) {
    static const char *const c[] = { "DOS", "Nintendo", "Sega", "Sony",
                                    "ScummVM", "Linux", "Other", "Config",
                                    "Saves", "States", "Screenshots", "BIOS",
                                    NULL };
    for (int i = 0; c[i]; i++)
        if (gz_strcasecmp(name, c[i]) == 0) return 1;
    return 0;
}

/* Katalog-gra POZA ścieżkami specjalistycznymi (Other/, root): decyduje
 * zawartość na POZIOMIE TOP — patrz gz_dos_launcher/gz_linux_launcher.
 * Priorytet: DOS (MZ) > Windows (PE) > Linux (ELF/.sh = nazwa katalogu). */
enum { DK_NONE = 0, DK_DOS, DK_WIN, DK_LINUX };

/* Rekurencyjne szukanie launchera DOS (MZ) do głębokości `depth`.
 * Fix (TES2 Daggerfall jako „Windows"): wydania GOG/Shareware trzymają grę
 * DOS głębiej niż 1 poziom (np. DAGGER/ARENA2/DAGGER.EXE), a na górze leży
 * setup.exe/dosbox.exe (PE) — dawniej werdyktem było DK_WIN, bo przegląd
 * podkatalogów sięgał tylko jednego poziomu. */
static int find_dos_launcher_deep(const char *dir, int depth) {
    char rel[1024];
    if (gz_dos_launcher(dir, rel, sizeof rel) == 0) return 1;
    if (depth <= 1) return 0;
    DIR *sd = opendir(dir);
    if (!sd) return 0;
    struct dirent *se;
    int found = 0;
    while (!found && (se = readdir(sd))) {
        if (se->d_name[0] == '.' || is_container_name(se->d_name)) continue;
        if (gz_strcasecmp(se->d_name, "saves") == 0 ||
            gz_strcasecmp(se->d_name, "states") == 0 ||
            gz_strcasecmp(se->d_name, "config") == 0) continue;
        char sp[2048];
        snprintf(sp, sizeof sp, "%s/%s", dir, se->d_name);
        struct stat sst;
        if (stat(sp, &sst) != 0 || !S_ISDIR(sst.st_mode)) continue;
        found = find_dos_launcher_deep(sp, depth - 1);
    }
    closedir(sd);
    return found;
}

static int dir_game_kind(const char *dir, const char *dname) {
    if (is_container_name(dname)) return DK_NONE;
    char rel[1024];
    if (find_dos_launcher_deep(dir, 4)) return DK_DOS;

    int has_pe = 0;
    DIR *dp = opendir(dir);
    if (dp) {
        struct dirent *e;
        while ((e = readdir(dp))) {
            if (e->d_name[0] == '.') continue;
            char p[2048];
            snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
            struct stat st;
            if (stat(p, &st) != 0 || !S_ISREG(st.st_mode)) continue;
            if (gz_ends_with_ci(e->d_name, ".exe") && gz_is_pe(p)) {
                has_pe = 1;             /* np. setup_*.exe / gra Windows */
                break;
            }
        }
        closedir(dp);
    }
    if (has_pe) return DK_WIN;
    if (gz_linux_launcher(dir, rel, sizeof rel) == 0) return DK_LINUX;
    return DK_NONE;
}

const char *gz_platform_display_name(const char *id) {
    if (!id) return "Other";
    /* Nazwy krótkie — mieszczą się w wierszu 320 px bez ucinania. */
    static const struct { const char *id, *name; } N[] = {
        { "nes", "NES" }, { "snes", "SNES" },
        { "gb", "Game Boy" }, { "gbc", "Game Boy Color" },
        { "gba", "Game Boy Advance" }, { "nds", "NDS" },
        { "n64", "Nintendo 64" }, { "amiga", "Amiga" },
        { "sms", "Master System" }, { "gg", "Game Gear" },
        { "md", "Mega Drive" }, { "ps1", "PS1" }, { "psp", "PSP" },
        { "dos", "DOS" }, { "scummvm", "ScummVM" },
        { "linux", "Linux" }, { "win", "Windows" },
        { "pce", "PCE" }, { "ngp", "Neo Geo Pocket" },
        { "ws", "WonderSwan" }, { "a2600", "Atari 2600" }, { "a7800", "Atari 7800" },
        { "lynx", "Atari Lynx" },
        /* wcześniej brakowało — UI pokazywał surowe id („c64", „zx") */
        { "c64", "C64" }, { "zx", "ZX Spectrum" }, { "atarist", "Atari ST" },
        { "other", "Other" }, { "unknown", "Unknown" },
        { NULL, NULL }
    };
    for (int i = 0; N[i].id; i++)
        if (strcmp(N[i].id, id) == 0) return N[i].name;
    return id;
}

const char *gz_platform_group(const char *id) {
    if (!id) return "Other";
    if (!strcmp(id, "nes") || !strcmp(id, "snes") || !strcmp(id, "gb") ||
        !strcmp(id, "gbc") || !strcmp(id, "gba") || !strcmp(id, "nds") ||
        !strcmp(id, "n64")) return "Nintendo";
    if (!strcmp(id, "sms") || !strcmp(id, "gg") || !strcmp(id, "md")) return "Sega";
    if (!strcmp(id, "amiga")) return "Amiga";
    if (!strcmp(id, "ps1") || !strcmp(id, "psp")) return "Sony";
    if (!strcmp(id, "dos")) return "DOS";
    if (!strcmp(id, "scummvm")) return "Adventure";
    if (!strcmp(id, "linux")) return "Linux";
    if (!strcmp(id, "win")) return "Windows";
    return "Other";
}

/* ---- katalog specjalistyczny w ścieżce → platforma ---- */
static const char *platform_from_path(const char *path) {
    if (!path) return NULL;
    for (int i = 0; DIR_RULES[i].dir; i++)
        if (path_contains_ci(path, DIR_RULES[i].dir)) return DIR_RULES[i].platform;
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
    if (!rel || !*rel) return 0;
    const char *slash = strchr(rel, '/');
    size_t len = slash ? (size_t)(slash - rel) : strlen(rel);
    for (int i = 0; skip[i]; i++) {
        if (strlen(skip[i]) != len || len >= 32) continue;
        char root[32];
        memcpy(root, rel, len);
        root[len] = 0;
        if (!gz_strcasecmp(root, skip[i])) return 1;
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
        if (rel[0]) snprintf(nrel, sizeof nrel, "%s/%s", rel, e->d_name);
        else snprintf(nrel, sizeof nrel, "%s", e->d_name);
        if (is_skipped_root(nrel)) continue;

        struct stat st;
        if (lstat(path, &st) != 0) continue;
        if (S_ISLNK(st.st_mode)) {
            if (stat(path, &st) != 0) continue; /* liczymy cele linków */
        }

        if (S_ISDIR(st.st_mode)) {
            /* katalogi danych (per-gra po migracji i globalne): nigdy
             * nie są grami — .dsk w Saves/ to zapis, nie gra ZX */
            if (gz_strcasecmp(e->d_name, "saves") == 0 ||
                gz_strcasecmp(e->d_name, "states") == 0 ||
                gz_strcasecmp(e->d_name, "config") == 0) {
                continue;
            }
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
                if (!has_game) {
                    /* launcher w PODKATALOGU (do głębokości 3, np. układ
                     * GOG: Gra/DOSBOX/setup.exe + Gra/DAGGER/ARENA2/GRA.EXE) —
                     * jednostką gry jest katalog WYŻEJ, tak jak
                     * w dir_game_kind dla Other/. */
                    if (find_dos_launcher_deep(path, 4))
                        has_game = 1;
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
            if (!plat) {
                /* Katalogi bez reguły ścieżkowej (Other/, root): zawartość
                 * decyduje — grą jest katalog z launcherem na top level
                 * (DOS/Windows/Linux, patrz dir_game_kind). */
                int k = dir_game_kind(path, e->d_name);
                if (k == DK_DOS) {
                    add_dir_game(out, path, "dos", e->d_name);
                    continue;
                }
                if (k == DK_WIN) {
                    add_dir_game(out, path, "win", e->d_name);
                    continue;
                }
                if (k == DK_LINUX) {
                    add_dir_game(out, path, "linux", e->d_name);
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
            const char *hint = platform_from_path(path);
            if (hint && !strcmp(hint, "dos")) {
                /* pod /DOS/: exe to MZ bez PE; com/bat = DOS, zip po skanie.
                 * Pliki PE (Windows) POMIJAMY — katalog DOS jest nadrzędny,
                 * a setup.exe/dosbox.exe z gier DOS zaśmiecały bibliotekę
                 * jako "gry Windows" (bug: „gry DOS wykrywane jako Windows"). */
                if (gz_ends_with_ci(e->d_name, ".exe")) {
                    if (!gz_is_pe(path)) add_file(out, path, "dos");
                    continue;
                }
                if (gz_ends_with_ci(e->d_name, ".com") ||
                    gz_ends_with_ci(e->d_name, ".bat")) {
                    add_file(out, path, "dos");
                    continue;
                }
                if (is_zip(e->d_name)) {
                    if (zip_looks_like_dos(path)) add_file(out, path, "dos");
                    continue;
                }
                continue; /* inne pliki w DOS/ pomijamy */
            }
            if (hint && !strcmp(hint, "linux")) {
                /* w Linux/ tylko wykonywalne ELF aarch64 — pliki danych gry
                 * (bmp/wav/ogg w podkatalogach) NIE są grami (fix: Linux 31) */
                if (is_elf_aarch64(path)) add_file(out, path, "linux");
                continue;
            }
            /* Pozostałe pliki: najpierw rozszerzenie (działa też w
             * katalogach retro — cover.png w NES/ NIE jest grą), potem
             * zawartość pliku — ale TYLKO poza ścieżkami specjalnymi. */
            const char *plat = NULL;
            for (int i = 0; EXT_RULES[i].ext; i++)
                if (has_ext(e->d_name, EXT_RULES[i].ext)) {
                    plat = EXT_RULES[i].platform;
                    break;
                }
            /* katalog platformy wygrywa nad rozszerzeniem (np. .dsk
             * w /AtariST/ to Atari ST, nie ZX Spectrum) */
            if (hint && plat && strcmp(hint, plat)) plat = hint;
            /* Disc formats need directory context: ISO is also used by PS2
             * and PSP, IMG by many computers, and CUE/CHD by other systems.
             * In an explicit PS1/PSP directory they are launchable units.
             * Raw PS1 BIN images additionally exclude BIOS files and the
             * data half of a cue sheet, which would duplicate the game. */
            if (!plat && hint && !strcmp(hint, "ps1") &&
                (has_ext(e->d_name, ".cue") || has_ext(e->d_name, ".chd") ||
                 has_ext(e->d_name, ".iso") || has_ext(e->d_name, ".img") ||
                 has_ext(e->d_name, ".pbp") || has_ext(e->d_name, ".mdf") ||
                 has_ext(e->d_name, ".toc") || has_ext(e->d_name, ".cbn") ||
                 has_ext(e->d_name, ".m3u") || has_ext(e->d_name, ".ccd") ||
                 has_ext(e->d_name, ".exe") ||
                 (has_ext(e->d_name, ".bin") && !ps1_bin_is_bios(e->d_name) &&
                  !ps1_bin_has_cue(path, e->d_name))))
                plat = "ps1";
            else if (!plat && hint && !strcmp(hint, "psp") &&
                     (has_ext(e->d_name, ".iso") || has_ext(e->d_name, ".pbp")))
                plat = "psp";
            if (!plat && !hint && is_ambiguous_disc(e->d_name))
                plat = "unknown";
            if (!plat && is_zip(e->d_name)) {
                if (zip_looks_like_dos(path)) plat = "dos";
            } else if (!plat && !hint) {
                if (gz_is_pe(path)) plat = "win";           /* Windows/instalator */
                else if (gz_is_dos_mz(path)) plat = "dos";  /* stary DOS (MZ) */
                else if (gz_ends_with_ci(e->d_name, ".com") ||
                         gz_ends_with_ci(e->d_name, ".bat")) plat = "dos";
                else if (is_elf_aarch64(path)) plat = "linux";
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
