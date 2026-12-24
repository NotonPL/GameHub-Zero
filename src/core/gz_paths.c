#include "gz_paths.h"
#include "gz_util.h"
#include "gz_log.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <pwd.h>
#include <unistd.h>

static gz_paths g_paths;
static int g_ready = 0;

/* Podkatalogi z promptu (§5) — tworzone przy starcie. */
static const char *const GAME_SUBDIRS[] = {
    "Nintendo/NES", "Nintendo/SNES", "Nintendo/GameBoy",
    "Nintendo/GameBoyColor", "Nintendo/GameBoyAdvance", "Nintendo/NintendoDS",
    "Sega/MasterSystem", "Sega/GameGear", "Sega/MegaDrive",
    "Sony/PS1", "Sony/PSP",
    "DOS", "ScummVM", "Linux", "Other",
    "C64", "ZX", "AtariST",
    "BIOS", "Saves", "States", "Screenshots", "Config",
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
