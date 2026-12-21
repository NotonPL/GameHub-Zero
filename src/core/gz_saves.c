#include "gz_saves.h"
#include "gz_paths.h"
#include "gz_util.h"
#include "gz_log.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <dirent.h>
#include <sys/stat.h>
#include <time.h>

static void safe_component(const char *in, char *out, size_t outsz) {
    size_t j = 0;
    for (const char *c = in ? in : "game"; *c && j < outsz - 1; c++) {
        char ch = *c;
        if (ch == '/' || ch == '\\') ch = '_';
        out[j++] = ch;
    }
    out[j] = 0;
}

int gz_saves_ensure(const char *platform, const char *game_name) {
    const gz_paths *p = gz_paths_get();
    if (!p) return -1;
    char plat[64], gm[256];
    safe_component(platform ? platform : "other", plat, sizeof plat);
    safe_component(game_name ? game_name : "game", gm, sizeof gm);
    char dir[1024];
    snprintf(dir, sizeof dir, "%s/%s/%s", p->saves, plat, gm);
    if (gz_mkdirs(dir, 0755) != 0) return -1;
    snprintf(dir, sizeof dir, "%s/%s/%s", p->states, plat, gm);
    if (gz_mkdirs(dir, 0755) != 0) return -1;
    return 0;
}

static const char *const SAVE_EXTS[] = {
    ".srm", ".sav", ".eep", ".sfo", ".rtc", ".state", ".ss0", ".ss1",
    ".ml1", ".dsk", ".sav.gz", NULL
};

static int copy_file(const char *src, const char *dst) {
    char *data = NULL;
    size_t len = 0;
    if (gz_read_file(src, &data, &len) != 0) return -1;
    int rc = gz_write_file(dst, data, len);
    free(data);
    return rc;
}

static int for_each_save(const char *platform, const char *game_name,
                         int backup) {
    const gz_paths *p = gz_paths_get();
    if (!p) return -1;
    char plat[64], gm[256], dir[1024];
    safe_component(platform ? platform : "other", plat, sizeof plat);
    safe_component(game_name ? game_name : "game", gm, sizeof gm);
    snprintf(dir, sizeof dir, "%s/%s/%s", p->saves, plat, gm);
    DIR *d = opendir(dir);
    if (!d) return 0;
    int n = 0;
    struct dirent *e;
    time_t ts = time(NULL);
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        int is_save = 0;
        for (int i = 0; SAVE_EXTS[i]; i++)
            if (gz_ends_with_ci(e->d_name, SAVE_EXTS[i])) { is_save = 1; break; }
        if (!is_save) continue;
        char src[1400], dst[1500];
        snprintf(src, sizeof src, "%s/%s", dir, e->d_name);
        if (backup) {
            snprintf(dst, sizeof dst, "%s.bak.%lld", src, (long long)ts);
            if (copy_file(src, dst) == 0) n++;
        } else {
            if (remove(src) == 0) n++;
        }
    }
    closedir(d);
    return n;
}

int gz_saves_backup(const char *platform, const char *game_name) {
    int n = for_each_save(platform, game_name, 1);
    GZ_INFO("saves: backup %d plików (%s/%s)", n,
            platform ? platform : "?", game_name ? game_name : "?");
    return n;
}

int gz_saves_delete(const char *platform, const char *game_name) {
    int n = for_each_save(platform, game_name, 0);
    /* stany */
    const gz_paths *p = gz_paths_get();
    if (p) {
        char plat[64], gm[256], dir[1024];
        safe_component(platform ? platform : "other", plat, sizeof plat);
        safe_component(game_name ? game_name : "game", gm, sizeof gm);
        snprintf(dir, sizeof dir, "%s/%s/%s", p->states, plat, gm);
        DIR *d = opendir(dir);
        if (d) {
            struct dirent *e;
            while ((e = readdir(d))) {
                if (e->d_name[0] == '.') continue;
                char f[1400];
                snprintf(f, sizeof f, "%s/%s", dir, e->d_name);
                if (remove(f) == 0) n++;
            }
            closedir(d);
        }
    }
    GZ_WARN("saves: usunięto %d plików zapisów/stanów (%s/%s)", n,
            platform ? platform : "?", game_name ? game_name : "?");
    return n;
}

int gz_saves_list(const char *platform, const char *game_name,
                  char out[][512], int max) {
    const gz_paths *p = gz_paths_get();
    if (!p) return 0;
    char plat[64], gm[256], dir[1024];
    safe_component(platform ? platform : "other", plat, sizeof plat);
    safe_component(game_name ? game_name : "game", gm, sizeof gm);
    snprintf(dir, sizeof dir, "%s/%s/%s", p->saves, plat, gm);
    DIR *d = opendir(dir);
    if (!d) return 0;
    int n = 0;
    struct dirent *e;
    while ((e = readdir(d)) && n < max) {
        if (e->d_name[0] == '.') continue;
        snprintf(out[n], 512, "%s", e->d_name);
        n++;
    }
    closedir(d);
    return n;
}
