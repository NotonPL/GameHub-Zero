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

/* RetroArch obsługuje wszystkie platformy libretro naraz (NES…PS1). */
static const char *PLAT_RETRO[] = { "nes", "snes", "gb", "gbc", "gba",
                                   "sms", "gg", "md", "ps1",
                                   "pce", "a2600", "a7800", "lynx", "ws",
                                   "ngp", "nds", "psp", NULL };
static const char *PLAT_DOS[]      = { "dos", NULL };
static const char *PLAT_SCUMM[]    = { "scummvm", NULL };
static const char *PLAT_LINUX[]    = { "linux", NULL };
static const char *PLAT_C64[]      = { "c64", NULL };
static const char *PLAT_ZX[]       = { "zx", NULL };
static const char *PLAT_ST[]       = { "atarist", NULL };
static const char *PLAT_A2600[]    = { "a2600", NULL };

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
        .required_bios = NULL,
        .notes = "libretro cores: NES, SNES, GB, GBC, GBA, SMS, GG, MD, PS1",
    },
    {
        .id = "dosbox", .name = "DOSBox",
        .platforms = PLAT_DOS,
        .exe = "dosbox",
        .exe_alt = { "/usr/bin/dosbox", "/usr/bin/dosbox-staging",
                     "/usr/local/bin/dosbox", NULL },
        .required_bios = NULL,
        .notes = "DOS games: EXE, COM, BAT, ZIP (with .exe/.com/.bat inside)",
    },
    {
        .id = "scummvm", .name = "ScummVM",
        .platforms = PLAT_SCUMM,
        .exe = "scummvm",
        .exe_alt = { "/usr/bin/scummvm", "/usr/local/bin/scummvm", NULL },
        .required_bios = NULL,
        .notes = "Adventure games compatible with ScummVM",
    },
    {
        .id = "vice", .name = "VICE",
        .platforms = PLAT_C64,
        .exe = "x64sc",
        .exe_alt = { "x64", "/usr/bin/x64sc", "/usr/bin/x64", NULL },
        .required_bios = NULL,
        .notes = "Commodore 64: D64, D71, D81, G64, PRG, P00",
    },
    {
        .id = "fuse", .name = "Fuse",
        .platforms = PLAT_ZX,
        .exe = "fuse",
        .exe_alt = { "/usr/bin/fuse", "/usr/local/bin/fuse", NULL },
        .required_bios = NULL,
        .notes = "ZX Spectrum: Z80, SNA, TAP, TZX, DSK",
    },
    {
        .id = "hatari", .name = "Hatari",
        .platforms = PLAT_ST,
        .exe = "hatari",
        .exe_alt = { "/usr/bin/hatari", "/usr/local/bin/hatari", NULL },
        .required_bios = NULL,
        .notes = "Atari ST: ST, STX, MSA, DIM",
    },
    {
        .id = "stella", .name = "Stella",
        .platforms = PLAT_A2600,
        .exe = "stella",
        .exe_alt = { "/usr/bin/stella", "/usr/local/bin/stella", NULL },
        .required_bios = NULL,
        .notes = "Atari 2600: obrazy ROM A26",
    },
    {
        .id = "linux", .name = "Native game (Linux ARM64)",
        .platforms = PLAT_LINUX,
        .exe = NULL, /* ścieżka z gry */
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

size_t gz_backend_count(void) {
    return (size_t)(BUILTINS_LEN + n_customs);
}

gz_backend *gz_backend_at(size_t i) {
    if (i < (size_t)BUILTINS_LEN) return &BUILTINS[i];
    i -= (size_t)BUILTINS_LEN;
    if (i < (size_t)n_customs) return &CUSTOMS[i];
    return NULL;
}

gz_backend *gz_backend_by_id(const char *id) {
    if (!id) return NULL;
    for (int i = 0; i < BUILTINS_LEN; i++)
        if (strcmp(BUILTINS[i].id, id) == 0) return &BUILTINS[i];
    for (int i = 0; i < n_customs; i++)
        if (strcmp(CUSTOMS[i].id, id) == 0) return &CUSTOMS[i];
    return NULL;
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
     * ScummVM” mimo zainstalowanego pakietu. */
    static const char *const extra[] = { "/usr/games", "/usr/local/games", NULL };
    for (int i = 0; extra[i]; i++) {
        char cand[2048];
        snprintf(cand, sizeof cand, "%s/%s", extra[i], name);
        if (access(cand, X_OK) == 0) { snprintf(out, outsz, "%s", cand); return 0; }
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
    size_t n = gz_backend_count();
    for (size_t i = 0; i < n; i++) {
        gz_backend *b = gz_backend_at(i);
        b->available = 0;
        b->resolved[0] = 0;
        b->version[0] = 0;
        if (!b->exe) { /* linux: plik gry */
            b->available = 1;
            snprintf(b->resolved, sizeof b->resolved, "(plik gry)");
            continue;
        }
        int found = 0;
        if (resolve_exe(b->exe, b->resolved, sizeof b->resolved) == 0) found = 1;
        for (int a = 0; !found && a < 4 && b->exe_alt[a]; a++)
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
    if (!platform) return NULL;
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
            /* ramiona2/3: brak domyślnego klawisza (NULL) — linia tylko
             * gdy gra ma nadpisanie w keybinds.json */
            { "l2", NULL }, { "r2", NULL }, { "l3", NULL }, { "r3", NULL },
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
    int rc = gz_write_file(out, text, strlen(text));
    free(text);
    if (rc != 0) {
        /* brak zapisu = dosbox startowałby bez konfigu → cisza/zjazd */
        GZ_ERROR("dosbox: nie zapisałem cfg %s", out);
        out[0] = 0;
    }
}

/* Cudzysłowy do shella (unzip przez system()) */
static void shell_q(char *out, size_t osz, const char *s) {
    size_t o = 0;
    if (osz < 3) { out[0] = 0; return; }
    out[o++] = '"';
    for (; *s && o + 4 < osz; s++) {
        if (*s == '"' || *s == '\\' || *s == '`' || *s == '$') out[o++] = '\\';
        out[o++] = *s;
    }
    out[o++] = '"';
    out[o] = 0;
}

static int have_unzip(void) {
    static const char *const cands[] = { "/usr/bin/unzip", "/usr/local/bin/unzip",
                                         "/bin/unzip", NULL };
    for (int i = 0; cands[i]; i++)
        if (access(cands[i], X_OK) == 0) return 1;
    const char *path = getenv("PATH");
    if (!path) return 0;
    char buf[1024];
    snprintf(buf, sizeof buf, "%s", path);
    for (char *tok = strtok(buf, ":"); tok; tok = strtok(NULL, ":")) {
        char p[600];
        snprintf(p, sizeof p, "%s/unzip", tok);
        if (access(p, X_OK) == 0) return 1;
    }
    return 0;
}

/* Rozpakuj zip gry do katalogu podrzędnego configa (idempotentnie:
 * gdy launcher już jest — nie rozpakowujemy ponownie). */
static int dos_extract_zip(const char *zip, const char *dest) {
    if (!have_unzip()) return 0;
    if (gz_mkdirs(dest, 0755) != 0) return 0;
    char qzip[2300], qdest[2300], cmd[4800];
    shell_q(qzip, sizeof qzip, zip);
    shell_q(qdest, sizeof qdest, dest);
    snprintf(cmd, sizeof cmd, "unzip -o -q -d %s %s", qdest, qzip);
    return system(cmd) == 0;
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

static void gen_dosbox_cfg(const char *game_path, const char *game_name,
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
        /* Katalog gry (GOG itp.): launcher NA GÓRZE katalogu (exe/com/bat),
         * wcześniej fix: mount rodzica + cmd = nazwa katalogu → DOSBox
         * kończył z „Illegal command” i gra „wywalała”. */
        snprintf(gdir, sizeof gdir, "%s", game_path);
        if (gz_dos_launcher(gdir, rel, sizeof rel) == 0) {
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
                if (gz_dos_launcher(dest, rel, sizeof rel) != 0 &&
                    !dos_extract_zip(zpath, dest))
                    need_unzip = 1;
                if (gz_dos_launcher(dest, rel, sizeof rel) == 0) {
                    snprintf(gdir, sizeof gdir, "%s", dest);
                    snprintf(cmd, sizeof cmd, "%s", rel);
                    have_cmd = 1;
                } else if (!need_unzip) {
                    snprintf(gdir, sizeof gdir, "%s", dest);
                }
            }
        }
    } else if (gz_ends_with_ci(game_path, ".zip")) {
        /* Plik-zip gry: rozpakuj do configa, uruchom z rozpakowanego */
        char dest[2300];
        dos_unpacked_dir(game_name, dest, sizeof dest);
        if (gz_dos_launcher(dest, rel, sizeof rel) != 0 &&
            !dos_extract_zip(game_path, dest))
            need_unzip = 1;
        if (gz_dos_launcher(dest, rel, sizeof rel) == 0) {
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
        const char *base = strrchr(game_path, '/');
        base = base ? base + 1 : game_path;
        snprintf(cmd, sizeof cmd, "%s", base);
        have_cmd = 1;
    }

    /* ścieżka w DOS: separatory '\\' */
    for (char *c = cmd; *c; c++)
        if (*c == '/') *c = '\\';

    gz_buf b;
    gz_buf_init(&b);
    gz_buf_puts(&b, "[sdl]\nfullresolution = original\nwindowresolution = original\n"
                    "output = surface\nautolock = true\n\n[cpu]\ncore = auto\ncycles = auto\n\n"
                    "[autoexec]\n");
    gz_buf_printf(&b, "mount c \"%s\"\n", gdir);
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
    gz_write_file(out, text, strlen(text));
    free(text);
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
    if (gz_read_file(probe, &text, NULL) != 0) return -1;
    char *line = text;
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
    char *sl = strrchr(rom_dir, '/');
    if (sl) *sl = 0;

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

    if (!strcmp(b->id, "retroarch")) {
        char cfgfile[768];
        gen_retroarch_cfg(cfg, platform, game_name, game_path,
                          cfgfile, sizeof cfgfile);
        gz_strlist_push(argv, b->resolved);
        if (core_path[0]) {
            gz_strlist_push(argv, "-L");
            gz_strlist_push(argv, core_path);
        }
        gz_strlist_push(argv, "--appendconfig");
        gz_strlist_push(argv, cfgfile);
        gz_strlist_push(argv, "-f"); /* fullscreen */
        gz_strlist_push(argv, game_path);
        return 0;
    }
    if (!strcmp(b->id, "dosbox")) {
        char cfgfile[768];
        gen_dosbox_cfg(game_path, game_name, cfgfile, sizeof cfgfile);
        if (!cfgfile[0]) return -1;   /* cfg nie powstało — pokaż błąd zamiast ciszy */
        gz_strlist_push(argv, b->resolved);
        gz_strlist_push(argv, "-conf");
        gz_strlist_push(argv, cfgfile);
        return 0;
    }
    if (!strcmp(b->id, "scummvm")) {
        char target[512];
        gz_strlist_push(argv, b->resolved);
        gz_strlist_push(argv, "-f");
        if (scummvm_target(game_path, target, sizeof target) == 0)
            gz_strlist_push(argv, target);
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

        gz_backend *b = &CUSTOMS[n_customs];
        memset(b, 0, sizeof *b);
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
        n_customs++;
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

    gz_backend_probe_all();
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
            chk_append(out, outsz, &used,
                       T("[%-8s] MISSING → run: apt install %s\n", "[%-8s] BRAK  → uruchom: apt install %s\n"),
                       b->id, b->id);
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

            if (!strcmp(b->id, "retroarch")) {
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
