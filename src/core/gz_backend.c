#include "gz_backend.h"
#include "gz_keybinds.h"
#include "gz_paths.h"
#include "gz_i18n.h"
#include "gz_log.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdarg.h>
#include <unistd.h>
#include <dirent.h>
#include <signal.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <poll.h>
#include <fcntl.h>
#include <errno.h>

#define BUILTINS_LEN ((int)(sizeof BUILTINS / sizeof BUILTINS[0]))

/* ---------------- wbudowane deskryptory ---------------- */

/* RetroArch obsługuje wszystkie platformy libretro naraz (NES…PS1).
 * NDS/PSP CELOWO poza listą — docs/platforms.md: „nie wdrażamy /
 * poza zakresem" (A53@1GHz). Wcześniej figurowały tu bez rdzeni
 * w configu → start gry odpalał RetroArch bez -L (czarny ekran/menu)
 * zamiast jawnego komunikatu „brak backendu". */
static const char *PLAT_RETRO[] = { "nes", "snes", "gb", "gbc", "gba",
                                   "n64", "sms", "gg", "md", "ps1",
                                   "amiga",
                                   "pce", "a2600", "a7800", "lynx", "ws",
                                   "ngp", NULL };
static const char *PLAT_DOS[]      = { "dos", NULL };
static const char *PLAT_SCUMM[]    = { "scummvm", NULL };
static const char *PLAT_LINUX[]    = { "linux", NULL };
static const char *PLAT_C64[]      = { "c64", NULL };
static const char *PLAT_ZX[]       = { "zx", NULL };
static const char *PLAT_ST[]       = { "atarist", NULL };
static const char *PLAT_A2600[]    = { "a2600", NULL };
static const char *PLAT_N64[]      = { "n64", NULL };
static const char *PLAT_AMIGA[]    = { "amiga", NULL };

/* Rekomendowane (nie wymagane) pliki BIOS — informacja dla UI, nie blokują startu. */
const char *gz_recommended_bios(const char *platform) {
    if (platform && (!strcmp(platform, "ps1") || !strcmp(platform, "psx")))
        return T("scph5501.bin (optional; PCSX ReARMed also works without BIOS — HLE)",
             "scph5501.bin (opcjonalny; PCSX ReARMed działa też bez BIOS — HLE)");
    if (platform && !strcmp(platform, "sms")) return T("SMS BIOS (optional)", "BIOS SMS (opcjonalny)");
    return NULL;
}

static gz_backend BUILTINS[] = {
    {
        .id = "retroarch", .name = "RetroArch",
        .platforms = PLAT_RETRO,
        .exe = "retroarch",
        .exe_alt = { "/usr/bin/retroarch", "/usr/local/bin/retroarch",
                     "/opt/retroarch/bin/retroarch", NULL },
        .apt_pkg = "retroarch",
        .required_bios = NULL,
        .notes = "libretro cores: NES, SNES, GB, GBC, GBA, SMS, GG, MD, PS1",
    },
    {
        .id = "dosbox", .name = "DOSBox",
        .platforms = PLAT_DOS,
        .exe = "dosbox",
        .exe_alt = { "/usr/bin/dosbox", "/usr/bin/dosbox-staging",
                     "/usr/local/bin/dosbox", "/snap/bin/dosbox",
                     "/snap/bin/dosbox-staging", NULL },
        .apt_pkg = "dosbox",
        .required_bios = NULL,
        .notes = "DOS games: EXE, COM, BAT, ZIP (with .exe/.com/.bat inside)",
    },
    {
        /* DOSBox-X: wariant z pełniejszą emulacją (Tandy/PC-98, GUS,
         * montowanie obrazów). Alternatywny backend dla DOS — użytkownik
         * wybiera go w Settings (backends.default.dos=dosbox-x). */
        .id = "dosbox-x", .name = "DOSBox-X",
        .platforms = PLAT_DOS,
        .exe = "dosbox-x",
        .exe_alt = { "/usr/bin/dosbox-x", "/usr/local/bin/dosbox-x",
                     "/snap/bin/dosbox-x", NULL },
        .apt_pkg = "dosbox-x",
        .required_bios = NULL,
        .notes = "DOS games (alternative to DOSBox: Tandy, GUS, PC-98)",
    },
    {
        .id = "scummvm", .name = "ScummVM",
        .platforms = PLAT_SCUMM,
        .exe = "scummvm",
        /* Debian: /usr/games/scummvm (brak w PATH aplikacji GUI);
         * snap i flatpak trzymają binarki w innych miejscach — skarga
         * „nie wykrywa ScummVM" mimo zainstalowanego pakietu. */
        .exe_alt = { "/usr/bin/scummvm", "/usr/local/bin/scummvm",
                     "/usr/games/scummvm", "/usr/local/games/scummvm",
                     "/snap/bin/scummvm",
                     "/var/lib/flatpak/exports/bin/org.scummvm.ScummVM",
                     NULL },
        .apt_pkg = "scummvm",
        .required_bios = NULL,
        .notes = "Adventure games compatible with ScummVM",
    },
    {
        .id = "vice", .name = "VICE",
        .platforms = PLAT_C64,
        .exe = "x64sc",
        .exe_alt = { "x64", "/usr/bin/x64sc", "/usr/bin/x64", NULL },
        .apt_pkg = "vice",   /* binarka x64sc, ale PAKIET nazywa się vice */
        .required_bios = NULL,
        .notes = "Commodore 64: D64, D71, D81, G64, PRG, P00",
    },
    {
        .id = "fuse", .name = "Fuse",
        .platforms = PLAT_ZX,
        .exe = "fuse",
        .exe_alt = { "/usr/bin/fuse", "/usr/local/bin/fuse", NULL },
        /* „apt install fuse" instaluje SYSTEM PLIKÓW fuse, nie emulator! */
        .apt_pkg = "fuse-emulator",
        .required_bios = NULL,
        .notes = "ZX Spectrum: Z80, SNA, TAP, TZX, DSK",
    },
    {
        .id = "hatari", .name = "Hatari",
        .platforms = PLAT_ST,
        .exe = "hatari",
        .exe_alt = { "/usr/bin/hatari", "/usr/local/bin/hatari", NULL },
        .apt_pkg = "hatari",
        .required_bios = NULL,
        .notes = "Atari ST: ST, STX, MSA, DIM",
    },
    {
        .id = "stella", .name = "Stella",
        .platforms = PLAT_A2600,
        .exe = "stella",
        .exe_alt = { "/usr/bin/stella", "/usr/local/bin/stella", NULL },
        .apt_pkg = "stella",
        .required_bios = NULL,
        .notes = "Atari 2600: obrazy ROM A26",
    },
    {
        /* Mupen64Plus: osobny emulator N64 (obok rdzeni libretro) —
         * często szybszy na A53 niż parallel_n64/mupen64plus_next. */
        .id = "mupen64plus", .name = "Mupen64Plus",
        .platforms = PLAT_N64,
        .exe = "mupen64plus",
        .exe_alt = { "/usr/bin/mupen64plus", "/usr/games/mupen64plus",
                     "/usr/local/bin/mupen64plus", NULL },
        .apt_pkg = "mupen64plus-ui-console",
        .required_bios = NULL,
        .notes = "Nintendo 64: N64, Z64, V64 (native emulator, often faster than libretro cores on A53)",
    },
    {
        /* FS-UAE: emulator Amigi (ADF/ADZ/DMS) z pełnym workbenchiem. */
        .id = "fs-uae", .name = "FS-UAE",
        .platforms = PLAT_AMIGA,
        .exe = "fs-uae",
        .exe_alt = { "/usr/bin/fs-uae", "/usr/local/bin/fs-uae",
                     "/usr/games/fs-uae", NULL },
        .apt_pkg = "fs-uae",
        .required_bios = NULL,
        .notes = "Amiga: ADF, ADZ, DMS (optional: Kickstart ROM in Games/BIOS)",
    },
    {
        .id = "linux", .name = "Native game (Linux ARM64)",
        .platforms = PLAT_LINUX,
        .exe = NULL, /* ścieżka z gry */
        .apt_pkg = NULL,
        .required_bios = NULL,
        .notes = "Native aarch64 ELF executable",
    },
};

#define MAX_CUSTOM 16
static gz_backend CUSTOMS[MAX_CUSTOM];
static int n_customs = 0;

/* Katalog rdzeni (pierwszy istniejący). */
static char g_core_dir[512] = "";
static int g_core_dir_done = 0;

/* Katalogi rdzeni w kolejności priorytetu: env → config użytkownika →
 * systemowe (pakiety libretro Debiany) → nasz gamehub-zero-cores. */
static int core_dir_list(char dirs[][512], int max) {
    const char *env = getenv("GAMEHUB_CORE_DIR");
    if (env && *env && max > 0) {
        snprintf(dirs[0], 512, "%s", env);
        return 1;
    }
    int n = 0;
    const gz_paths *p = gz_paths_get();
    if (p && n < max) {
        snprintf(dirs[n], 512, "%s/retroarch/cores", p->config);
        n++;
    }
    static const char *SYS[] = {
        "/usr/lib/aarch64-linux-gnu/libretro",
        "/usr/lib/libretro",
        "/usr/lib/arm-linux-gnueabihf/libretro",
        "/usr/local/lib/libretro",
        "/usr/share/gamehub-zero/cores",
        NULL
    };
    for (int i = 0; SYS[i] && n < max; i++) {
        snprintf(dirs[n], 512, "%s", SYS[i]);
        n++;
    }
    return n;
}

/* Czy katalog zawiera choć jeden rdzeń (*.so)? — pusty katalog configa
 * nie może „wygrać" nad systemowymi pakietami libretro */
static int dir_has_so(const char *dir) {
    DIR *d = opendir(dir);
    if (!d) return 0;
    struct dirent *e;
    int found = 0;
    while ((e = readdir(d))) {
        size_t l = strlen(e->d_name);
        if (l > 3 && !strcmp(e->d_name + l - 3, ".so")) { found = 1; break; }
    }
    closedir(d);
    return found;
}

const char *gz_core_dir(void) {
    if (g_core_dir_done) return g_core_dir[0] ? g_core_dir : NULL;
    g_core_dir_done = 1;
    const gz_paths *p = gz_paths_get();
    /* jawne nadpisanie przez env zawsze wygrywa */
    const char *env = getenv("GAMEHUB_CORE_DIR");
    if (env && *env) {
        snprintf(g_core_dir, sizeof g_core_dir, "%s", env);
        return g_core_dir;
    }
    char dirs[10][512];
    int n = core_dir_list(dirs, 10);
    /*1) pierwszy katalog z jakimkolwiek rdzeniem */
    for (int i = 0; i < n; i++) {
        if (dir_has_so(dirs[i])) {
            snprintf(g_core_dir, sizeof g_core_dir, "%s", dirs[i]);
            return g_core_dir;
        }
    }
    /*2) pierwszy istniejący — dla komunikatu „brak rdzenia" */
    for (int i = 0; i < n; i++) {
        if (gz_is_dir(dirs[i])) {
            snprintf(g_core_dir, sizeof g_core_dir, "%s", dirs[i]);
            return g_core_dir;
        }
    }
    /*3) nic nie istnieje — domyślny katalog configa */
    if (p) snprintf(g_core_dir, sizeof g_core_dir, "%s/retroarch/cores", p->config);
    return g_core_dir[0] ? g_core_dir : NULL;
}

/* Szuka <core>.so we WSZYSTKICH katalogach naraz — launch i --check.
 * Rdzeń z apt (system) i z ~/Games/Config są tak samo widoczne;
 * launcher podaje RetroArch pełną ścieżkę przez -L. */
int gz_core_find(const char *core, char *out, size_t outsz) {
    if (!core || !*core || !out || !outsz) return 0;
    char dirs[10][512];
    int n = core_dir_list(dirs, 10);
    for (int i = 0; i < n; i++) {
        char path[640];
        snprintf(path, sizeof path, "%s/%s.so", dirs[i], core);
        if (access(path, R_OK) == 0) {
            snprintf(out, outsz, "%s", path);
            return 1;
        }
    }
    return 0;
}

/* ---------------- ścieżki konfiguracji emulatora (UI: Enter → lokalizacja) --- */

int gz_backend_config_dir(const gz_backend *b, char *out, size_t outsz) {
    if (!b || !out || !outsz) return -1;
    /* „Lokalizacja emulatora": katalog znalezionej binarki (tam leżą pliki
     * emulatora do przeglądania); gdy nie znaleziony — nasz katalog
     * konfiguracji ~/Games/Config/<id> (tworzony, by browser miał gdzie wejść). */
    if (b->available && b->resolved[0] && strchr(b->resolved, '/')) {
        snprintf(out, outsz, "%s", b->resolved);
        char *sl = strrchr(out, '/');
        if (sl && sl != out) *sl = 0;
        return 0;
    }
    const gz_paths *p = gz_paths_get();
    if (!p) return -1;
    char dir[768];
    snprintf(dir, sizeof dir, "%s/%s", p->config, b->id);
    gz_mkdirs(dir, 0755);
    snprintf(out, outsz, "%s", dir);
    return 0;
}

int gz_backend_config_file(const gz_backend *b, char *out, size_t outsz) {
    if (!b || !out || !outsz) return -1;
    const gz_paths *p = gz_paths_get();
    if (!p) return -1;
    /* 1) config generowany przez launcher (RetroArch append.cfg).
     * Nie wolno tu przejść do ogólnego <id>.conf: UI i generator używają
     * właśnie append.cfg jako głównego pliku konfiguracyjnego. */
    if (!strcmp(b->id, "retroarch")) {
        char dir[768];
        snprintf(dir, sizeof dir, "%s/retroarch", p->config);
        if (gz_mkdirs(dir, 0755) != 0) return -1;
        snprintf(out, outsz, "%s/append.cfg", dir);
        if (access(out, R_OK) != 0) {
            const char *hdr = "# GameHub Zero - RetroArch configuration\n";
            if (gz_write_file(out, hdr, strlen(hdr)) != 0) return -1;
        }
        return 0;
    }
    /* 2) prawdziwy config emulatora w ~/.config (ScummVM pisze sam).
     * Tworzymy go również przy pierwszym otwarciu, aby edytor zawsze
     * dostał istniejący plik o właściwej nazwie. */
    if (!strcmp(b->id, "scummvm")) {
        const char *home = getenv("HOME");
        char dir[768];
        if (home && *home)
            snprintf(dir, sizeof dir, "%s/.config/scummvm", home);
        else
            snprintf(dir, sizeof dir, "%s/scummvm", p->config);
        if (gz_mkdirs(dir, 0755) != 0) return -1;
        snprintf(out, outsz, "%s/scummvm.ini", dir);
        if (access(out, R_OK) != 0) {
            const char *hdr = "# GameHub Zero - ScummVM configuration\n";
            if (gz_write_file(out, hdr, strlen(hdr)) != 0) return -1;
        }
        return 0;
    }
    /* 3) domyślnie: ~/Games/Config/<id>/<id>.conf — tworzony z nagłówkiem,
     *    żeby edytor miał co otworzyć (i przeglądarka plików pokazała). */
    char dir[768];
    snprintf(dir, sizeof dir, "%s/%s", p->config, b->id);
    gz_mkdirs(dir, 0755);
    snprintf(out, outsz, "%s/%s.conf", dir, b->id);
    if (access(out, R_OK) != 0) {
        char hdr[256];
        int n = snprintf(hdr, sizeof hdr, "# GameHub Zero - %s configuration\n"
                                         "# (per-game files are generated at launch)\n", b->name);
        if (n > 0) gz_write_file(out, hdr, (size_t)n);
    }
    return 0;
}

static int custom_backend_index(const char *id) {
    for (int i = 0; i < n_customs; i++)
        if (CUSTOMS[i].id && strcmp(CUSTOMS[i].id, id) == 0) return i;
    return -1;
}

static int builtin_backend_overridden(const char *id) {
    return custom_backend_index(id) >= 0;
}

size_t gz_backend_count(void) {
    size_t n = (size_t)n_customs;
    for (int i = 0; i < BUILTINS_LEN; i++)
        if (!builtin_backend_overridden(BUILTINS[i].id)) n++;
    return n;
}

gz_backend *gz_backend_at(size_t i) {
    for (int j = 0; j < BUILTINS_LEN; j++) {
        if (builtin_backend_overridden(BUILTINS[j].id)) continue;
        if (i == 0) return &BUILTINS[j];
        i--;
    }
    if (i < (size_t)n_customs) return &CUSTOMS[i];
    return NULL;
}

gz_backend *gz_backend_by_id(const char *id) {
    if (!id) return NULL;
    int custom = custom_backend_index(id);
    if (custom >= 0) return &CUSTOMS[custom];
    for (int i = 0; i < BUILTINS_LEN; i++)
        if (strcmp(BUILTINS[i].id, id) == 0) return &BUILTINS[i];
    return NULL;
}

int gz_backend_requires_core(const gz_backend *b) {
    return b && !b->custom && b->id && !strcmp(b->id, "retroarch");
}

/* ---------------- detekcja ---------------- */

static int resolve_exe(const char *name, char *out, size_t outsz) {
    if (!name || !*name) return -1;
    if (strchr(name, '/')) {
        if (access(name, X_OK) == 0) { snprintf(out, outsz, "%s", name); return 0; }
        return -1;
    }
    const char *path = getenv("PATH");
    if (!path) path = "/usr/bin:/bin";
    char buf[4096];
    snprintf(buf, sizeof buf, "%s", path);
    char *save = NULL;
    for (char *dir = strtok_r(buf, ":", &save); dir; dir = strtok_r(NULL, ":", &save)) {
        char cand[2048];
        snprintf(cand, sizeof cand, "%s/%s", dir, name);
        if (access(cand, X_OK) == 0) { snprintf(out, outsz, "%s", cand); return 0; }
    }
    /* Debian trzyma część emulatorów w /usr/games (scummvm, retroarch…),
     * a PATH aplikacji GUI zwykle go nie zawiera — stąd „nie wykrywa
     * ScummVM” mimo zainstalowanego pakietu. Do tego snap, flatpak
     * i instalacje użytkownika w ~/.local/bin. */
    static const char *const extra[] = {
        "/usr/games", "/usr/local/games", "/snap/bin",
        "/var/lib/flatpak/exports/bin", NULL };
    for (int i = 0; extra[i]; i++) {
        char cand[2048];
        snprintf(cand, sizeof cand, "%s/%s", extra[i], name);
        if (access(cand, X_OK) == 0) { snprintf(out, outsz, "%s", cand); return 0; }
    }
    /* GAMEHUB_HOME ma pierwszeństwo (testy/symulator) — spójnie z gz_paths */
    const char *home = getenv("GAMEHUB_HOME");
    if (!home || !*home) home = getenv("HOME");
    if (home && *home) {
        static const char *const rel[] = {
            "/.local/bin", "/.local/share/flatpak/exports/bin", NULL };
        for (int i = 0; rel[i]; i++) {
            char cand[2048];
            snprintf(cand, sizeof cand, "%s%s/%s", home, rel[i], name);
            if (access(cand, X_OK) == 0) { snprintf(out, outsz, "%s", cand); return 0; }
        }
    }
    return -1;
}

/* Krótki probe wersji: fork+exec, czytanie pipe z limitem 1500 ms. */
static void probe_version(const char *exe, char *out, size_t outsz) {
    out[0] = 0;
    int fds[2];
    if (pipe(fds) != 0) return;
    pid_t pid = fork();
    if (pid == 0) {
        dup2(fds[1], 1);
        dup2(fds[1], 2);
        close(fds[0]);
        close(fds[1]);
        execl(exe, exe, "--version", (char *)NULL);
        execl(exe, exe, "-v", (char *)NULL);
        _exit(127);
    }
    close(fds[1]);
    fcntl(fds[0], F_SETFL, O_NONBLOCK);
    char tmp[256];
    size_t got = 0;
    int elapsed = 0;
    while (elapsed < 1500) {
        struct pollfd p = { fds[0], POLLIN, 0 };
        int pr = poll(&p, 1, 150);
        if (pr > 0) {
            ssize_t n = read(fds[0], tmp + got, sizeof tmp - 1 - got);
            if (n > 0) got += (size_t)n;
            else if (n == 0) break;
        } else if (pr == 0) {
            elapsed += 150;
        }
        int status;
        if (waitpid(pid, &status, WNOHANG) == pid) {
            /* dalej czytaj resztki */
            for (int i = 0; i < 5; i++) {
                struct pollfd p2 = { fds[0], POLLIN, 0 };
                if (poll(&p2, 1, 50) <= 0) break;
                ssize_t n = read(fds[0], tmp + got, sizeof tmp - 1 - got);
                if (n > 0) got += (size_t)n;
                else break;
            }
            goto done;
        }
        elapsed += 150;
    }
    kill(pid, SIGKILL);
    waitpid(pid, NULL, 0);
done:
    close(fds[0]);
    tmp[got] = 0;
    /* pierwsza linia, przycięta */
    char *nl = strchr(tmp, '\n');
    if (nl) *nl = 0;
    /* wyczyść kontrolne znaki */
    for (char *c = tmp; *c; c++)
        if ((unsigned char)*c < 0x20 && *c != '\t') *c = ' ';
    snprintf(out, outsz, "%s", tmp);
}

int gz_backend_probe_all(void) {
    return gz_backend_probe_all_cfg(NULL);
}

int gz_backend_probe_all_cfg(const gz_config *cfg) {
    size_t n = gz_backend_count();
    for (size_t i = 0; i < n; i++) {
        gz_backend *b = gz_backend_at(i);
        b->available = 0;
        b->resolved[0] = 0;
        b->version[0] = 0;
        if (!b->exe) { /* linux: plik gry */
            b->available = 1;
            snprintf(b->resolved, sizeof b->resolved, "-"); /* UI pokazuje T("(binary from game file)") */
            continue;
        }
        int found = 0;
        /* 1) ręczne nadpisanie z configu: backends.exe.<id> — użytkownik
         *    wskazuje własną binarkę (snap/flatpak/kompilacja własna) */
        if (cfg) {
            char key[128];
            snprintf(key, sizeof key, "backends.exe.%s", b->id);
            const char *ov = gz_config_str(cfg, key, NULL);
            if (ov && *ov && resolve_exe(ov, b->resolved, sizeof b->resolved) == 0)
                found = 1;
            else if (ov && *ov)
                GZ_WARN("backend %s: backends.exe.%s='%s' nie istnieje — szukam dalej",
                        b->id, b->id, ov);
        }
        /* 2) PATH + znane katalogi (w tym /usr/games, snap, flatpak) */
        if (!found && resolve_exe(b->exe, b->resolved, sizeof b->resolved) == 0) found = 1;
        for (int a = 0; !found && a < 8 && b->exe_alt[a]; a++)
            if (resolve_exe(b->exe_alt[a], b->resolved, sizeof b->resolved) == 0) found = 1;
        b->available = found;
        if (found) probe_version(b->resolved, b->version, sizeof b->version);
        GZ_INFO("backend %s: %s%s%s", b->id, found ? "OK " : "BRAK ",
                b->resolved, b->version[0] ? " / " : "");
    }
    return 0;
}

const char *gz_backend_pick(const char *platform, const char *backend_override,
                            const gz_config *cfg) {
    if (backend_override && *backend_override) return backend_override;
    if (platform && cfg) {
        char key[128];
        snprintf(key, sizeof key, "backends.default.%s", platform);
        const char *d = gz_config_str(cfg, key, NULL);
        if (d) return d;
    }
    return NULL;
}

const char *gz_core_for_platform(const gz_config *cfg, const char *platform) {
    if (!cfg || !platform) return NULL;   /* wcześniej: cfg=NULL → segfault */
    char key[128];
    snprintf(key, sizeof key, "backends.cores.%s", platform);
    return gz_config_str(cfg, key, NULL);
}

/* ---------------- budowanie argv ---------------- */

static void gen_retroarch_cfg(const gz_config *cfg, const char *platform,
                              const char *game_name, const char *game_path,
                              char *out, size_t outsz) {
    const gz_paths *p = gz_paths_get();
    out[0] = 0;
    if (!p) return;
    char dir[768];
    snprintf(dir, sizeof dir, "%s/retroarch", p->config);
    gz_mkdirs(dir, 0755);
    snprintf(out, outsz, "%s/append.cfg", dir);

    char saves[768], states[768];
    if (gz_game_data_dir(0, game_path, platform, game_name, saves, sizeof saves) != 0)
        snprintf(saves, sizeof saves, "%s/%s/%s", p->saves,
                 platform ? platform : "other", game_name ? game_name : "game");
    if (gz_game_data_dir(1, game_path, platform, game_name, states, sizeof states) != 0)
        snprintf(states, sizeof states, "%s/%s/%s", p->states,
                 platform ? platform : "other", game_name ? game_name : "game");
    gz_mkdirs(saves, 0755);
    gz_mkdirs(states, 0755);

    gz_buf b;
    gz_buf_init(&b);
    gz_buf_printf(&b, "savefile_directory = \"%s\"\n", saves);
    gz_buf_printf(&b, "savestate_directory = \"%s\"\n", states);
    gz_buf_puts(&b, "video_smooth = \"false\"\n");      /* ostre piksele retro */
    int fps = gz_config_int(cfg, "performance.fps_limit", 0);
    if (fps > 0) gz_buf_printf(&b, "video_max_fps = %d\n", fps);
    if (gz_config_int(cfg, "performance.vsync", 0))
        gz_buf_puts(&b, "video_vsync = \"true\"\n");
    /* HDMI → gra na TV: RetroArch sterownikiem DRM na connectorze TV
     * (video_monitor_index = display.tv_game: 1/2; zmieniane przez
     * GZ_GAME_TV przy starcie gry, gdy rysujemy na wyjściu zewnętrznym).
     * Gdy „Gra na TV” = off albo brak HDMI → czyste środowisko i RA
     * startuje jak dotychczas. Nieznany sterownik = fallback RA do
     * domyślnego (bez awarii startu gry). */
    const char *tv = getenv("GZ_GAME_TV");
    if (tv && (*tv == '1' || *tv == '2')) {
        gz_buf_puts(&b, "# game output on TV (HDMI)\n");
        gz_buf_puts(&b, "video_driver = \"drm\"\n");
        gz_buf_printf(&b, "video_monitor_index = %s\n", tv);
    }
    /* Audio: RetroArch buforuje w ms (audio_latency, domyślnie64 — na
     * tym sprzęcie trzaski). performance.audio_buffer (512/1024/2048)
     * mapujemy na128/256/512 ms (bufor/4 — przy128 ms dźwięk dalej
     * zacinał się na urządzeniu) + audio_sync; video_threaded odciąża
     * wątek AV na słabszym CPU (klasyczny fix trzasków). */
    int abuf = gz_config_int(cfg, "performance.audio_buffer", 1024);
    int alat = abuf / 4;
    if (alat < 64) alat = 64;
    if (alat > 512) alat = 512;
    gz_buf_printf(&b, "audio_latency = %d\n", alat);
    gz_buf_puts(&b, "audio_sync = \"true\"\n");
    gz_buf_printf(&b, "audio_buffer_size = %d\n", abuf);
    gz_buf_puts(&b, "video_threaded = \"true\"\n");
    gz_buf_puts(&b, "quit_press_twice = \"true\"\n");
    /* szybszy start: bez skanu gamepadów, bez zapisu configa i historii
     * przy wyjściu (input_autodetect = enumeration udev przy każdym
     * uruchomieniu — klawiatura evdev tego nie potrzebuje). */
    gz_buf_puts(&b, "input_autodetect_enable = \"false\"\n");
    gz_buf_puts(&b, "config_save_on_exit = \"false\"\n");
    gz_buf_puts(&b, "history_list_enable = \"false\"\n");
    /* Klawisze systemowe RA przejmowane przez launcher: H (domyślny
     * reset RA) NIE restartuje gry, Esc NIE zamyka gry w RA —
     * wyjście = podwójne Esc w launcherze (potwierdzenie).
     * Uwaga: pusty "" na urządzeniu NIE resetował domyślnego (stare
     * wersje RA trzymały H) → wiążemy do martwych klawiszy f13/f14
     * (brak na klawiaturze = nigdy nie strzelą). */
    gz_buf_puts(&b, "input_reset = \"f13\"\n");
    gz_buf_puts(&b, "input_exit_emulator = \"f14\"\n");
    /* Klawiatura BEZ Fn (żądanie: w grach nic nie wymaga Fn — trzymanie
     * Fn psuje pozostałe klawisze). Kierunki na legendach F/X/Z/C,
     * A=Space, B=Shift (X/Z zajęte przez kierunki); reszta jak RetroArch.
     * Nadpisania per gra (keybinds.json) wygrywają — jedna linia na
     * przycisk, bez duplikatów. */
    {
        static const struct { const char *btn, *base; } kb[] = {
            { "up", "f" }, { "down", "x" }, { "left", "z" }, { "right", "c" },
            { "a", "space" }, { "b", "shift" },
            { "y", "a" }, { "x", "s" }, { "l", "q" }, { "r", "w" },
            { "start", "enter" }, { "select", "rshift" },
            /* ramiona2/3 i gałki analogowe: brak domyślnego klawisza (NULL) —
             * linia tylko gdy gra ma nadpisanie w keybinds.json */
            { "l2", NULL }, { "r2", NULL }, { "l3", NULL }, { "r3", NULL },
            { "l_up", NULL }, { "l_down", NULL }, { "l_left", NULL }, { "l_right", NULL },
            { "r_up", NULL }, { "r_down", NULL }, { "r_left", NULL }, { "r_right", NULL },
        };
        for (size_t i = 0; i < sizeof kb / sizeof *kb; i++) {
            char ov[32];
            const char *use = kb[i].base;
            if (game_path && game_path[0] &&
                gz_keybinds_get(game_path, kb[i].btn, ov, sizeof ov) == 0)
                use = ov;
            if (!use || !use[0]) continue;
            gz_buf_printf(&b, "input_player1_%s = \"%s\"\n", kb[i].btn, use);
        }
    }
    char *text = gz_buf_detach(&b);
    /* Config PER GRA: <gra>/config/retroarch.cfg — łatwo dostępny i edytowalny
     * (życzenie: przejrzyste, edytowalne pliki gier). Gdy istnieje (użytkownik
     * edytował albo zostawił własny) — WYGRYWA i jest użyty jako appendconfig;
     * w przeciwnym razie zapisujemy tam wygenerowany config i jego używamy. */
    char gcfg[1024];
    int use_game_cfg = 0;
    if (gz_game_config_dir(game_path, gcfg, sizeof gcfg) == 0) {
        if (gz_mkdirs(gcfg, 0755) == 0) {
            size_t l = strlen(gcfg);
            snprintf(gcfg + l, sizeof gcfg - l, "/retroarch.cfg");
            if (access(gcfg, R_OK) == 0) {
                use_game_cfg = 1;              /* własny config użytkownika */
            } else if (gz_write_file(gcfg, text, strlen(text)) == 0) {
                use_game_cfg = 1;
            }
        }
    }
    int rc = gz_write_file(out, text, strlen(text));
    free(text);
    if (rc != 0 && !use_game_cfg) {
        /* brak zapisu = RetroArch startowałby bez konfigu → cisza/zjazd */
        GZ_ERROR("retroarch: nie zapisałem cfg %s", out);
        out[0] = 0;
    } else if (use_game_cfg) {
        snprintf(out, outsz, "%s", gcfg);      /* per-gra wygrywa nad globalnym */
    }
}

/* Ścieżka do unzip (bezwzględna, gdy znaleziona; inaczej PATH). */
static const char *find_unzip(void) {
    static const char *const cands[] = { "/usr/bin/unzip", "/usr/local/bin/unzip",
                                         "/bin/unzip", NULL };
    for (int i = 0; cands[i]; i++)
        if (access(cands[i], X_OK) == 0) return cands[i];
    const char *path = getenv("PATH");
    if (!path) return NULL;
    static char found[600];
    char buf[1024];
    snprintf(buf, sizeof buf, "%s", path);
    char *save = NULL;
    for (char *tok = strtok_r(buf, ":", &save); tok; tok = strtok_r(NULL, ":", &save)) {
        char p[600];
        snprintf(p, sizeof p, "%s/unzip", tok);
        if (access(p, X_OK) == 0) { snprintf(found, sizeof found, "%s", p); return found; }
    }
    return NULL;
}

/* Rozpakuj zip gry do katalogu podrzędnego configa (idempotentnie:
 * gdy launcher już jest — nie rozpakowujemy ponownie). BEZ powłoki —
 * execvp z listy argv (kontrakt bezpieczeństwa z README). */
static int dos_extract_zip(const char *zip, const char *dest) {
    const char *unzip = find_unzip();
    if (!unzip) return 0;
    if (gz_mkdirs(dest, 0755) != 0) return 0;
    char *av[] = { (char *)unzip, "-o", "-q", "-d", (char *)dest, (char *)zip, NULL };
    return gz_run_argv(av) == 0;
}

static void dos_unpacked_dir(const char *game_name, char *out, size_t outsz) {
    const gz_paths *p = gz_paths_get();
    char safe[256];
    snprintf(safe, sizeof safe, "%s", game_name ? game_name : "game");
    for (char *c = safe; *c; c++)
        if (*c == '/' || *c == '\\' || *c == '"' || *c == ':' || *c == '*' ||
            *c == '?' || *c == '<' || *c == '>' || *c == '|')
            *c = '_';
    snprintf(out, outsz, "%s/dosbox/unpacked/%s", p ? p->config : "/tmp", safe);
}

/* Launcher DOS w katalogu: najpierw poziom TOP, potem podkatalogi (1 poziom
 * w dół). Bardzo częsty układ: GRA/GRA.EXE albo zip rozpakowany do
 * <nazwa>/GRA.EXE — wcześniej szukaliśmy TYLKO na górze i kończyło się
 * „Game launcher not found in this folder." mimo że skaner rozpoznał grę
 * (dir_game_kind schodził poziom niżej). Zwraca ścieżkę względną
 * z '/' (np. "GRA/GRA.EXE"), 0 = znaleziono. */
/* Szuka launchera DOS w katalogu i podkatalogach (do `depth` poziomów w dół).
 * Wcześniej schodził TYLKO jeden poziom — gry w układzie GOG/typu
 * Gra/PODKATALOG/PODKATALOG/GRA.EXE kończyły się „Game launcher not found
 * in this folder." mimo że skaner (find_dos_launcher_deep, 4 poziomy) grę
 * wykrył — stąd „gra DOS nie odpala się" (np. TES Arena). */
static int dos_launcher_rel_depth(const char *dir, int depth,
                                  char *out, size_t outsz) {
    if (gz_dos_launcher(dir, out, outsz) == 0) return 0;
    if (depth <= 1) return -1;
    DIR *d = opendir(dir);
    if (!d) return -1;
    struct dirent *e;
    int found = 0;
    while (!found && (e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        char sub[2048];
        snprintf(sub, sizeof sub, "%s/%s", dir, e->d_name);
        struct stat st;
        if (stat(sub, &st) != 0 || !S_ISDIR(st.st_mode)) continue;
        if (gz_strcasecmp(e->d_name, "saves") == 0 ||
            gz_strcasecmp(e->d_name, "states") == 0 ||
            gz_strcasecmp(e->d_name, "config") == 0) continue;
        char rel[512];
        if (dos_launcher_rel_depth(sub, depth - 1, rel, sizeof rel) == 0) {
            snprintf(out, outsz, "%s/%s", e->d_name, rel);
            found = 1;
        }
    }
    closedir(d);
    return found ? 0 : -1;
}

static int dos_launcher_rel(const char *dir, char *out, size_t outsz) {
    return dos_launcher_rel_depth(dir, 4, out, outsz);
}

/* Czy ścieżka to uruchamialna gra DOS (plik MZ albo katalog z launcherem)?
 * Używane przez UI: gra oznaczona jako "win", która tak naprawdę jest grą
 * DOS (np. stary wpis w bazie / pliki PE obok), startuje przez DOSBox
 * zamiast komunikatu „brak Wine/Box64". */
int gz_dos_launchable(const char *path) {
    if (!path || !path[0]) return 0;
    if (gz_is_dir(path)) {
        char rel[512];
        return dos_launcher_rel_depth(path, 4, rel, sizeof rel) == 0;
    }
    return gz_is_dos_mz(path);
}

static void gen_dosbox_cfg(const char *game_path, const char *game_name,
                           const char *platform,
                           char *out, size_t outsz) {
    const gz_paths *p = gz_paths_get();
    out[0] = 0;
    if (!p) return;
    char dir[768];
    snprintf(dir, sizeof dir, "%s/dosbox", p->config);
    gz_mkdirs(dir, 0755);
    /* sanitizacja nazwy gry w nazwie pliku (Jak w dos_unpacked_dir) */
    char safe[256];
    snprintf(safe, sizeof safe, "%s", game_name ? game_name : "game");
    for (char *c = safe; *c; c++)
        if (*c == '/' || *c == '\\' || *c == '"' || *c == ':' || *c == '*' ||
            *c == '?' || *c == '<' || *c == '>' || *c == '|')
            *c = '_';
    snprintf(out, outsz, "%s/%s.conf", dir, safe);

    /* C: = katalog gry (folder) albo katalog pliku; cmd = launcher */
    char gdir[2048], cmd[1024];
    int have_cmd = 0, need_unzip = 0;
    char rel[1024];
    cmd[0] = 0;

    if (gz_is_dir(game_path)) {
        /* Katalog gry (GOG itp.): launcher na górze albo w podkatalogu */
        snprintf(gdir, sizeof gdir, "%s", game_path);
        if (dos_launcher_rel(gdir, rel, sizeof rel) == 0) {
            snprintf(cmd, sizeof cmd, "%s", rel);
            have_cmd = 1;
        } else {
            /* sam zip w katalogu? rozpakuj i szukaj dalej */
            DIR *dd = opendir(gdir);
            char zpath[2300] = "";
            if (dd) {
                struct dirent *ee;
                while ((ee = readdir(dd))) {
                    if (ee->d_name[0] == '.' || !gz_ends_with_ci(ee->d_name, ".zip"))
                        continue;
                    snprintf(zpath, sizeof zpath, "%s/%s", gdir, ee->d_name);
                    break;
                }
                closedir(dd);
            }
            if (zpath[0]) {
                char dest[2300];
                dos_unpacked_dir(game_name, dest, sizeof dest);
                if (dos_launcher_rel(dest, rel, sizeof rel) != 0 &&
                    !dos_extract_zip(zpath, dest))
                    need_unzip = 1;
                if (dos_launcher_rel(dest, rel, sizeof rel) == 0) {
                    snprintf(gdir, sizeof gdir, "%s", dest);
                    snprintf(cmd, sizeof cmd, "%s", rel);
                    have_cmd = 1;
                } else if (!need_unzip) {
                    snprintf(gdir, sizeof gdir, "%s", dest);
                }
            }
        }
    } else if (gz_ends_with_ci(game_path, ".zip")) {
        /* Plik-zip gry: rozpakuj do configa, uruchom z rozpakowanego.
         * Wnętrze zipa często ma własny podkatalog (ARENA/ARENA.EXE) —
         * dos_launcher_rel schodzi poziom niżej. */
        char dest[2300];
        dos_unpacked_dir(game_name, dest, sizeof dest);
        if (dos_launcher_rel(dest, rel, sizeof rel) != 0 &&
            !dos_extract_zip(game_path, dest))
            need_unzip = 1;
        if (dos_launcher_rel(dest, rel, sizeof rel) == 0) {
            snprintf(gdir, sizeof gdir, "%s", dest);
            snprintf(cmd, sizeof cmd, "%s", rel);
            have_cmd = 1;
        } else if (need_unzip) {
            snprintf(gdir, sizeof gdir, "%s", game_path);
            char *sl = strrchr(gdir, '/');
            if (sl) *sl = 0;
        } else {
            snprintf(gdir, sizeof gdir, "%s", dest);
        }
    } else {
        /* Pojedynczy plik exe/com/bat — katalog nadrzędny = C: */
        snprintf(gdir, sizeof gdir, "%s", game_path);
        char *sl = strrchr(gdir, '/');
        if (sl) *sl = 0;
        else snprintf(gdir, sizeof gdir, ".");   /* plik bez katalogu: C: = cwd */
        const char *base = strrchr(game_path, '/');
        base = base ? base + 1 : game_path;
        snprintf(cmd, sizeof cmd, "%s", base);
        have_cmd = 1;
    }

    /* ścieżka w DOS: separatory '\\' */
    for (char *c = cmd; *c; c++)
        if (*c == '/') *c = '\\';

    /* D: = katalog zapisów gry (docs/emulators.md §3: zapisy trafiają do
     * ~/Games/Saves/dos/<gra>/). Gry zapisujące na D: mają gdzie pisać,
     * nawet gdy C: jest tylko do odczytu (mount readonly w configu). */
    char saves[1024];
    int have_d = 0;
    saves[0] = 0;
    if (gz_game_data_dir(0, game_path, platform, game_name, saves, sizeof saves) == 0 &&
        gz_mkdirs(saves, 0755) == 0)
        have_d = 1;

    gz_buf b;
    gz_buf_init(&b);
    gz_buf_puts(&b, "[sdl]\nfullresolution = original\nwindowresolution = original\n"
                    "output = surface\nautolock = true\n\n[cpu]\ncore = auto\ncycles = auto\n\n"
                    "[autoexec]\n");
    gz_buf_printf(&b, "mount c \"%s\"\n", gdir);
    if (have_d) gz_buf_printf(&b, "mount d \"%s\"\n", saves);
    gz_buf_puts(&b, "c:\n");
    if (have_cmd) {
        if (strchr(cmd, ' ')) gz_buf_printf(&b, "\"%s\"\n", cmd);
        else gz_buf_printf(&b, "%s\n", cmd);
        gz_buf_puts(&b, "exit\n");
    } else if (need_unzip) {
        /* okno zostaje otwarte z komunikatem zamiast zamykać się w milczeniu */
        gz_buf_puts(&b, "echo Cannot extract this zip - install unzip, rescan.\n");
        gz_buf_puts(&b, "pause\n");
    } else {
        gz_buf_puts(&b, "echo Game launcher not found in this folder.\n");
        gz_buf_puts(&b, "pause\n");
    }
    char *text = gz_buf_detach(&b);
    int rc = gz_write_file(out, text, strlen(text));
    free(text);
    if (rc != 0) {
        /* brak zapisu = DOSBox ze złym/brakiem konfigu → cisza/zjazd */
        GZ_ERROR("dosbox: nie zapisałem cfg %s", out);
        out[0] = 0;
    }
}

/* cel ScummVM: zawartość pliku *.scummvm (pierwsza linia) lub plik w katalogu */
static int scummvm_target(const char *game_path, char *out, size_t outsz) {
    out[0] = 0;
    char probe[2048];
    if (gz_ends_with_ci(game_path, ".scummvm")) {
        snprintf(probe, sizeof probe, "%s", game_path);
    } else if (gz_is_dir(game_path)) {
        DIR *d = opendir(game_path);
        if (!d) return -1;
        struct dirent *e;
        int found = 0;
        while ((e = readdir(d))) {
            if (gz_ends_with_ci(e->d_name, ".scummvm")) {
                snprintf(probe, sizeof probe, "%s/%s", game_path, e->d_name);
                found = 1;
                break;
            }
        }
        closedir(d);
        if (!found) return -1;
    } else {
        return -1;
    }
    char *text = NULL;
    size_t text_len = 0;
    if (gz_read_file(probe, &text, &text_len) != 0) return -1;
    char *line = text;
    /* Krótkie/puste pliki są dozwolone przez gz_read_file, ale nie mają
     * trzech bajtów BOM — sprawdzamy długość przed odczytem line[2]. */
    if (text_len >= 3 && (unsigned char)line[0] == 0xEF &&
        (unsigned char)line[1] == 0xBB && (unsigned char)line[2] == 0xBF)
        line += 3;                       /* pomiń BOM UTF-8 (notatniki Windows) */
    char *nl = strchr(line, '\n');
    if (nl) *nl = 0;
    gz_trim(line);
    snprintf(out, outsz, "%s", line);
    free(text);
    return out[0] ? 0 : -1;
}

static void expand_custom(const char *tmpl, const char *rom, const char *rom_dir,
                          const char *core, const char *name, const char *platform,
                          gz_strlist *argv) {
    gz_buf b;
    gz_buf_init(&b);
    for (const char *s = tmpl; *s; ) {
        if (*s == '{') {
            const char *e = strchr(s, '}');
            if (e) {
                size_t n = (size_t)(e - s - 1);
                char key[32];
                if (n >= sizeof key) n = sizeof key - 1;
                memcpy(key, s + 1, n);
                key[n] = 0;
                if (!strcmp(key, "rom")) gz_buf_puts(&b, rom);
                else if (!strcmp(key, "rom_dir")) gz_buf_puts(&b, rom_dir);
                else if (!strcmp(key, "core")) gz_buf_puts(&b, core ? core : "");
                else if (!strcmp(key, "name")) gz_buf_puts(&b, name);
                else if (!strcmp(key, "platform")) gz_buf_puts(&b, platform);
                else { gz_buf_append(&b, s, (size_t)(e - s + 1)); }
                s = e + 1;
                continue;
            }
        }
        gz_buf_append(&b, s, 1);
        s++;
    }
    gz_strlist_push_owned(argv, gz_buf_detach(&b));
}

int gz_backend_build_argv(const gz_backend *b, const char *game_path,
                          const char *platform, const char *game_name,
                          const gz_config *cfg, gz_strlist *argv) {
    if (!b || !game_path) return -1;
    if (!b->available && b->exe) return -1;

    char rom_dir[2048];
    snprintf(rom_dir, sizeof rom_dir, "%s", game_path);
    if (!gz_is_dir(game_path)) {
        char *sl = strrchr(rom_dir, '/');
        if (sl) *sl = 0;
        else snprintf(rom_dir, sizeof rom_dir, ".");
    }

    const char *core = gz_core_for_platform(cfg, platform);
    char core_path[1024];
    core_path[0] = 0;
    if (core) gz_core_find(core, core_path, sizeof core_path);

    /* własny backend z JSON */
    if (b->custom && b->argv_tmpl) {
        gz_strlist_push(argv, b->resolved[0] ? b->resolved : b->exe);
        for (size_t i = 0; b->argv_tmpl[i]; i++)
            expand_custom(b->argv_tmpl[i], game_path, rom_dir,
                          core_path, game_name, platform, argv);
        return 0;
    }

    if (gz_backend_requires_core(b)) {
        /* RetroArch bez -L otwiera menu zamiast uruchomić grę. Brak
         * mapowania albo nieznaleziony plik rdzenia jest błędem, nie
         * powodem do budowania niepełnego argv. */
        if (!core_path[0]) return -1;
        char cfgfile[768];
        gen_retroarch_cfg(cfg, platform, game_name, game_path,
                          cfgfile, sizeof cfgfile);
        if (!cfgfile[0]) return -1;
        gz_strlist_push(argv, b->resolved);
        gz_strlist_push(argv, "-L");
        gz_strlist_push(argv, core_path);
        gz_strlist_push(argv, "--appendconfig");
        gz_strlist_push(argv, cfgfile);
        gz_strlist_push(argv, "-f"); /* fullscreen */
        gz_strlist_push(argv, game_path);
        return 0;
    }
    if (!strcmp(b->id, "dosbox") || !strcmp(b->id, "dosbox-x")) {
        /* DOSBox-X czyta ten sam plik conf ([sdl]/[cpu]/[autoexec]) */
        char cfgfile[768];
        gen_dosbox_cfg(game_path, game_name, platform, cfgfile, sizeof cfgfile);
        if (!cfgfile[0]) return -1;   /* cfg nie powstało — pokaż błąd zamiast ciszy */
        gz_strlist_push(argv, b->resolved);
        gz_strlist_push(argv, "-conf");
        gz_strlist_push(argv, cfgfile);
        return 0;
    }
    if (!strcmp(b->id, "scummvm")) {
        char target[512];
        if (scummvm_target(game_path, target, sizeof target) != 0)
            return -1;
        gz_strlist_push(argv, b->resolved);
        gz_strlist_push(argv, "-f");
        /* Ścieżka danych gry: scummvm -p <katalog> <id> działa także dla
         * gier NIEzarejestrowanych w scummvm.ini (wcześniej: „unknown
         * gameid", gdy użytkownik nie dodał gry ręcznie w UI ScummVM). */
        char sdir[2048];
        snprintf(sdir, sizeof sdir, "%s", gz_is_dir(game_path) ? game_path : rom_dir);
        if (sdir[0]) {
            gz_strlist_push(argv, "-p");
            gz_strlist_push(argv, sdir);
        }
        gz_strlist_push(argv, target);
        return 0;
    }
    if (!strcmp(b->id, "mupen64plus")) {
        /* Mupen64Plus (frontend konsolowy): --fullscreen, --datadir systemowe */
        gz_strlist_push(argv, b->resolved);
        gz_strlist_push(argv, "--fullscreen");
        gz_strlist_push(argv, "--nosaveoptions");
        gz_strlist_push(argv, game_path);
        return 0;
    }
    if (!strcmp(b->id, "fs-uae")) {
        /* FS-UAE: stacja dyskietek 0 = obraz ADF/ADZ/DMS, pełny ekran */
        gz_strlist_push(argv, b->resolved);
        gz_strlist_push(argv, "--fullscreen");
        gz_strlist_push(argv, "--floppy-drive-0");
        gz_strlist_push(argv, game_path);
        return 0;
    }
    if (!strcmp(b->id, "linux")) {
        /* katalog gry → launcher (ELF/<nazwa> albo <nazwa>.sh) */
        char target[2048];
        snprintf(target, sizeof target, "%s", game_path);
        if (gz_is_dir(game_path)) {
            if (gz_linux_launcher(game_path, target, sizeof target) != 0)
                return -1;
        }
        /* szczerze: binarka innej architektury nie odpali się natywnie
         * (arm64 vs x86-64) — komunikat zamiast cichego „wywala” */
        unsigned short mach = 0;
        if (gz_is_elf(target, &mach) && mach != 0xB7)
            return -2;
        gz_strlist_push(argv, target);
        return 0;
    }
    /* proste CLI: emulator <plik> — VICE, Fuse, Hatari, Stella */
    if (b->exe || b->resolved[0]) {
        gz_strlist_push(argv, b->resolved[0] ? b->resolved : b->exe);
        gz_strlist_push(argv, game_path);
        return 0;
    }
    return -1;
}

/* ---------------- deskryptory użytkownika (JSON) ---------------- */

/* Custom descriptors own every string and array below.  Re-reading a backend
 * directory replaces that descriptor instead of leaking or duplicating it. */
static void clear_custom_backend(gz_backend *b) {
    free((char *)b->id);
    free((char *)b->name);
    free((char *)b->exe);
    free((char *)b->notes);
    if (b->platforms_owned) {
        for (char **p = b->platforms_owned; *p; p++) free(*p);
        free(b->platforms_owned);
    }
    if (b->argv_tmpl) {
        for (char **p = b->argv_tmpl; *p; p++) free(*p);
        free(b->argv_tmpl);
    }
    memset(b, 0, sizeof *b);
}

int gz_backend_load_dir(const char *dir) {
    DIR *d = opendir(dir);
    if (!d) return 0; /* brak katalogu — normalne */
    int loaded = 0;
    struct dirent *e;
    while ((e = readdir(d)) && n_customs < MAX_CUSTOM) {
        if (!gz_ends_with_ci(e->d_name, ".json")) continue;
        char path[1200];
        snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
        char *text = NULL;
        if (gz_read_file(path, &text, NULL) != 0) continue;
        char err[256];
        gz_json *j = gz_json_parse(text, strlen(text), err, sizeof err);
        free(text);
        if (!j) {
            GZ_WARN("backend JSON %s: %s", e->d_name, err);
            continue;
        }
        const char *id = gz_json_str(gz_json_get(j, "id"), NULL);
        const char *exe = gz_json_str(gz_json_get(j, "exe"), NULL);
        if (!id || !exe) { gz_json_free(j); continue; }

        int slot = custom_backend_index(id);
        if (slot < 0) {
            if (n_customs >= MAX_CUSTOM) { gz_json_free(j); continue; }
            slot = n_customs++;
        }
        gz_backend *b = &CUSTOMS[slot];
        if (b->custom) clear_custom_backend(b);
        else memset(b, 0, sizeof *b);
        b->custom = 1;
        b->id = gz_strdup(id);
        b->name = gz_strdup(gz_json_str(gz_json_get(j, "name"), id));
        b->exe = gz_strdup(exe);
        b->notes = gz_strdup(gz_json_str(gz_json_get(j, "notes"), ""));

        gz_json *plats = gz_json_get(j, "platforms");
        int np = (int)gz_json_len(plats);
        b->platforms_owned = gz_xcalloc((size_t)np + 1, sizeof(char *));
        for (int i = 0; i < np; i++)
            b->platforms_owned[i] =
                gz_strdup(gz_json_str(gz_json_at(plats, (size_t)i), ""));
        b->platforms = (const char **)b->platforms_owned;

        gz_json *argv = gz_json_get(j, "argv");
        int na = (int)gz_json_len(argv);
        b->argv_tmpl = gz_xcalloc((size_t)na + 1, sizeof(char *));
        for (int i = 0; i < na; i++)
            b->argv_tmpl[i] = gz_strdup(gz_json_str(gz_json_at(argv, (size_t)i), ""));

        gz_json *bios = gz_json_get(j, "bios");
        if (bios && gz_json_len(bios) > 0) {
            int nb = (int)gz_json_len(bios);
            /* statyczne miejsce na bios w tablicy custom — trzymamy w notes? nie:
             * prościej: pole required_bios wypełniamy z JSON tylko dla display */
            (void)nb;
        }
        loaded++;
        GZ_INFO("backend JSON: załadowano '%s' (%s)", id, exe);
        gz_json_free(j);
    }
    closedir(d);
    return loaded;
}

/* ---------- diagnostyka (--check / scripts) ---------- */

static int chk_append(char *out, size_t cap, size_t *used, const char *fmt, ...) {
    if (!out || !used || *used + 1 >= cap) return -1;
    va_list ap;
    va_start(ap, fmt);
    int w = vsnprintf(out + *used, cap - *used, fmt, ap);
    va_end(ap);
    if (w < 0) return -1;
    if ((size_t)w >= cap - *used) { *used = cap - 1; return -1; }
    *used += (size_t)w;
    return 0;
}

/* Status backendów i rdzeni dla użytkownika: co jest zainstalowane, czego
 * brakuje i jak to dodać. `cfg` może być NULL (wtedy mapowanie rdzeni z
 * domyślnego configa nie jest dostępne — linie rdzeni pominą info).
 * Zwraca liczbę platform bez gotowego emulatora (0 = wszystko gotowe). */
int gz_backend_check(const gz_config *cfg, char *out, size_t outsz) {
    if (!out || !outsz) return -1;
    out[0] = 0;
    size_t used = 0;
    int total = 0, ready = 0;

    gz_backend_probe_all_cfg(cfg);
    chk_append(out, outsz, &used,
               T("=== GameHub Zero — emulator diagnostics ===\n", "=== GameHub Zero — diagnostyka emulatorów ===\n"));

    for (size_t i = 0; i < gz_backend_count(); i++) {
        const gz_backend *b = gz_backend_at(i);

        if (!b->exe) {
            chk_append(out, outsz, &used, T("[%-8s] —     %s (binary from game file)\n", "[%-8s] —     %s (binarka z pliku gry)\n"),
                       b->id, b->name);
        } else if (b->available) {
            chk_append(out, outsz, &used, "[%-8s] OK    %s%s%s\n",
                       b->id, b->resolved,
                       b->version[0] ? "  " : "", b->version);
        } else if (b->custom) {
            chk_append(out, outsz, &used, T("[%-8s] MISSING %s (not found: %s)\n", "[%-8s] BRAK  %s (nie znaleziono: %s)\n"),
                       b->id, b->name, b->exe);
        } else {
            /* poprawna nazwa PAKIETU (fuse→fuse-emulator, x64sc→vice) —
             * wcześniej „apt install fuse" instalował system plików fuse! */
            chk_append(out, outsz, &used,
                       T("[%-8s] MISSING → run: apt install %s\n", "[%-8s] BRAK  → uruchom: apt install %s\n"),
                       b->id, b->apt_pkg ? b->apt_pkg : (b->exe ? b->exe : b->id));
        }
        /* przy brakującym: POKAŻ, gdzie szukaliśmy (skarga „nie wykrywa
         * ScummVM" — użytkownik widzi, że sprawdzono też /usr/games, snap
         * i flatpak, oraz że może wskazać własną ścieżkę w configu). */
        if (b->exe && !b->available) {
            chk_append(out, outsz, &used,
                       T("          searched: PATH, /usr/games, /snap/bin, flatpak, ~/.local/bin\n"
                         "          custom path: set backends.exe.%s in config\n",
                         "          szukano: PATH, /usr/games, /snap/bin, flatpak, ~/.local/bin\n"
                         "          własna ścieżka: ustaw backends.exe.%s w configu\n"),
                       b->id);
        }

        /* pokrywane platformy */
        char plats[256];
        size_t pu = 0;
        plats[0] = 0;
        for (const char **p = b->platforms; p && *p; p++) {
            if (pu) chk_append(plats, sizeof plats, &pu, ",");
            chk_append(plats, sizeof plats, &pu, "%s", *p);
        }
        chk_append(out, outsz, &used, T("          covers: %s\n", "          pokrywa: %s\n"), plats);

        /* gotowość per platforma */
        for (const char **p = b->platforms; p && *p; p++) {
            total++;
            if (b->exe && !b->available) continue; /* brak backendu = brak gotowości */

            if (gz_backend_requires_core(b)) {
                const char *core = cfg ? gz_core_for_platform(cfg, *p) : NULL;
                if (!core) {
                    chk_append(out, outsz, &used,
                               T("          %-7s MISSING core (config: backends.cores.%s)\n", "          %-7s BRAK rdzenia (config: backends.cores.%s)\n"),
                               *p, *p);
                    continue;
                }
                char cpath[1100];
                if (gz_core_find(core, cpath, sizeof cpath)) {
                    ready++;
                    chk_append(out, outsz, &used,
                               T("          %-7s core OK (%s.so)\n", "          %-7s rdzeń OK (%s.so)\n"), *p, core);
                } else {
                    const char *cd = gz_core_dir();
                    if (cd) snprintf(cpath, sizeof cpath, "%s/%s.so", cd, core);
                    else snprintf(cpath, sizeof cpath, "%s.so", core);
                    chk_append(out, outsz, &used,
                               T("          %-7s MISSING core %s → docs/emulators.md\n", "          %-7s BRAK rdzenia %s → docs/emulators.md\n"), *p, cpath);
                }
                const char *bi = gz_recommended_bios(*p);
                if (bi)
                    chk_append(out, outsz, &used, "          %-7s BIOS (info): %s\n",
                               *p, bi);
            } else {
                ready++;
            }
        }
    }

    chk_append(out, outsz, &used, T("\nReady: %d/%d platforms", "\nRazem: gotowe %d/%d platform"), ready, total);
    if (ready < total) chk_append(out, outsz, &used, T(", missing: %d", ", braki: %d"), total - ready);
    chk_append(out, outsz, &used, T("\nInstall: scripts/install_emulators.sh  |  "
                                     "details: docs/emulators.md\n",
                                     "\nInstalacja: scripts/install_emulators.sh  |  "
                                     "szczegóły: docs/emulators.md\n"));
    return total - ready;
}
