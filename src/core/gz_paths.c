#include "gz_paths.h"
#include "gz_util.h"
#include "gz_log.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <pwd.h>
#include <unistd.h>
#include <dirent.h>
#include <sys/stat.h>

static gz_paths g_paths;
static int g_ready = 0;

/* Podkatalogi z promptu (§5) — tworzone przy starcie. */
static const char *const GAME_SUBDIRS[] = {
    "Nintendo/NES", "Nintendo/SNES", "Nintendo/GameBoy",
    "Nintendo/GameBoyColor", "Nintendo/GameBoyAdvance", "Nintendo/NintendoDS",
    "Nintendo/N64",
    "Sega/MasterSystem", "Sega/GameGear", "Sega/MegaDrive",
    "Sony/PS1", "Sony/PSP",
    "DOS", "ScummVM", "Linux", "Other",
    "C64", "ZX", "AtariST", "Amiga",
    "BIOS", "Saves", "States", "Screenshots", "Config", "Backups",
    NULL
};

static int find_home(char *out, size_t outsz) {
    const char *env = getenv("GAMEHUB_HOME");
    if (env && *env) { snprintf(out, outsz, "%s", env); return 0; }
    env = getenv("HOME");
    if (env && *env) { snprintf(out, outsz, "%s", env); return 0; }
    struct passwd *pw = getpwuid(getuid());
    if (pw && pw->pw_dir && *pw->pw_dir) {
        snprintf(out, outsz, "%s", pw->pw_dir);
        return 0;
    }
    return -1;
}

int gz_paths_init(gz_paths *p) {
    if (find_home(g_paths.home, sizeof g_paths.home) != 0) return -1;

#define JOIN(field, base, extra) \
    snprintf(g_paths.field, sizeof g_paths.field, "%s/%s", base, extra)

    JOIN(games, g_paths.home, "Games");
    JOIN(config, g_paths.games, "Config");
    JOIN(bios, g_paths.games, "BIOS");
    JOIN(saves, g_paths.games, "Saves");
    JOIN(states, g_paths.games, "States");
    JOIN(screenshots, g_paths.games, "Screenshots");
    JOIN(data, g_paths.home, ".local/share/gamehub-zero");
    JOIN(logs, g_paths.data, "logs");
#undef JOIN

    if (gz_mkdirs(g_paths.games, 0755) != 0) return -1;
    for (int i = 0; GAME_SUBDIRS[i]; i++) {
        char dir[700];
        snprintf(dir, sizeof dir, "%s/%s", g_paths.games, GAME_SUBDIRS[i]);
        if (gz_mkdirs(dir, 0755) != 0) return -1;
    }
    gz_mkdirs(g_paths.data, 0755);
    gz_mkdirs(g_paths.logs, 0755);

    if (p) *p = g_paths;
    g_ready = 1;
    return 0;
}

const gz_paths *gz_paths_get(void) {
    return g_ready ? &g_paths : NULL;
}

/* ---------------- ścieżki danych per gra (Fala 3) ---------------- */

int gz_game_dir(const char *game_path, char *out, size_t outsz) {
    if (!game_path || !game_path[0] || !out || !outsz) return -1;
    struct stat st;
    if (stat(game_path, &st) == 0 && S_ISDIR(st.st_mode)) {
        snprintf(out, outsz, "%s", game_path);
        /* bez końcowego '/' (no trailing slash) */
        size_t n = strlen(out);
        while (n > 1 && out[n - 1] == '/') out[--n] = 0;
        return 0;
    }
    /* plik: dirname/nazwa-bez-rozszerzenia */
    char dir[512], base[256];
    snprintf(dir, sizeof dir, "%s", game_path);
    char *slash = strrchr(dir, '/');
    const char *fname = game_path;
    if (slash) {
        fname = slash + 1;
        *slash = 0;
    }
    snprintf(base, sizeof base, "%s", fname);
    char *dot = strrchr(base, '.');
    if (dot && dot != base) *dot = 0;
    if (!slash) { snprintf(out, outsz, "%s", base); return 0; }
    /* już uporządkowane (NES/B/B.nes → katalog NES/B, nie NES/B/B) */
    const char *pb = strrchr(dir, '/');
    pb = pb ? pb + 1 : dir;
    if (!strcmp(pb, base)) snprintf(out, outsz, "%s", dir);
    else snprintf(out, outsz, "%s/%s", dir, base);
    return 0;
}

static int dir_nonempty(const char *path) {
    DIR *d = opendir(path);
    if (!d) return 0;
    struct dirent *e;
    int found = 0;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        found = 1;
        break;
    }
    closedir(d);
    return found;
}

static void safe_component(const char *in, char *out, size_t outsz) {
    size_t j = 0;
    for (const char *c = in ? in : "game"; *c && j < outsz - 1; c++) {
        char ch = *c;
        if (ch == '/' || ch == '\\') ch = '_';
        out[j++] = ch;
    }
    out[j] = 0;
}

int gz_game_config_dir(const char *game_path, char *out, size_t outsz) {
    if (!game_path || !game_path[0] || !out || !outsz) return -1;
    char gdir[512];
    if (gz_game_dir(game_path, gdir, sizeof gdir) != 0) return -1;
    snprintf(out, outsz, "%s/config", gdir);
    return 0;
}

int gz_game_data_dir(int kind, const char *game_path, const char *platform,
                     const char *game_name, char *out, size_t outsz) {
    if (!out || !outsz) return -1;
    const gz_paths *p = gz_paths_get();
    if (!p) return -1;
    const char *leaf = kind == 1 ? "states" : "saves";
    char gdir[512];
    if (gz_game_dir(game_path ? game_path : ".", gdir, sizeof gdir) != 0)
        return -1;
    char neu[640];
    snprintf(neu, sizeof neu, "%s/%s", gdir, leaf);
    /* legacy: <Saves|States>/<platform>/<gra> — niepusty wygrywa (kompat
     * z zapisami sprzed migracji; pusty nowy katalog nic nie zmienia) */
    char leg[640];
    char plat[64], gm[256];
    safe_component(platform ? platform : "other", plat, sizeof plat);
    safe_component(game_name ? game_name : "game", gm, sizeof gm);
    snprintf(leg, sizeof leg, "%s/%s/%s",
             kind == 1 ? p->states : p->saves, plat, gm);
    if (dir_nonempty(neu)) snprintf(out, outsz, "%s", neu);
    else if (dir_nonempty(leg)) snprintf(out, outsz, "%s", leg);
    else snprintf(out, outsz, "%s", neu);
    return 0;
}
