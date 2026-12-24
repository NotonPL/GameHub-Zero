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

int gz_saves_ensure(const char *game_path, const char *platform,
                    const char *game_name) {
    char dir[1024];
    if (gz_game_data_dir(0, game_path, platform, game_name, dir, sizeof dir) != 0)
        return -1;
    if (gz_mkdirs(dir, 0755) != 0) return -1;
    if (gz_game_data_dir(1, game_path, platform, game_name, dir, sizeof dir) != 0)
        return -1;
    if (gz_mkdirs(dir, 0755) != 0) return -1;
    /* osobny katalog configu gry: <gra>/config — obok saves/states,
     * żeby KAŻDA gra miała komplet łatwo dostępnych, edytowalnych plików */
    if (gz_game_config_dir(game_path, dir, sizeof dir) == 0)
        gz_mkdirs(dir, 0755);   /* niekrytyczne: brak nie blokuje startu gry */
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

static int for_each_save(const char *game_path, const char *platform,
                         const char *game_name, int backup) {
    char dir[1024];
    if (gz_game_data_dir(0, game_path, platform, game_name, dir, sizeof dir) != 0)
        return -1;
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

int gz_saves_backup(const char *game_path, const char *platform,
                    const char *game_name) {
    int n = for_each_save(game_path, platform, game_name, 1);
    GZ_INFO("saves: backup %d plików (%s/%s)", n,
            platform ? platform : "?", game_name ? game_name : "?");
    return n;
}

int gz_saves_delete(const char *game_path, const char *platform,
                    const char *game_name) {
    int n = for_each_save(game_path, platform, game_name, 0);
    /* stany */
    char dir[1024];
    if (gz_game_data_dir(1, game_path, platform, game_name, dir, sizeof dir) == 0) {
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

int gz_saves_list(const char *game_path, const char *platform,
                  const char *game_name, char out[][512], int max) {
    char dir[1024];
    if (gz_game_data_dir(0, game_path, platform, game_name, dir, sizeof dir) != 0)
        return 0;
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
