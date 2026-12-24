#include "gz_migrate.h"
#include "gz_paths.h"
#include "gz_scanner.h"
#include "gz_json.h"
#include "gz_util.h"
#include "gz_log.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>
#include <sys/stat.h>

static int is_dir(const char *path) {
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static int path_exists(const char *path) {
    struct stat st;
    return stat(path, &st) == 0;
}

static void basename_of(const char *path, char *out, size_t outsz) {
    const char *sl = strrchr(path, '/');
    snprintf(out, outsz, "%s", sl ? sl + 1 : path);
}

/* 1) Kopia zapasowa CAŁEGO stanu, zanim cokolwiek ruszymy (tar). */
static int make_backup(const gz_paths *p, char *out, size_t outsz) {
    char backups[640];
    snprintf(backups, sizeof backups, "%s/Backups", p->games);
    if (gz_mkdirs(backups, 0755) != 0) return -1;

    /* katalogi obecne w drzewie — tylko je archiwizujemy */
    char list[256] = "";
    static const char *const SRC[] = { "Config", "Saves", "States", NULL };
    int any = 0;
    for (int i = 0; SRC[i]; i++) {
        char full[640];
        snprintf(full, sizeof full, "%s/%s", p->games, SRC[i]);
        if (is_dir(full)) {
            strncat(list, " ", sizeof list - strlen(list) - 1);
            strncat(list, SRC[i], sizeof list - strlen(list) - 1);
            any = 1;
        }
    }
    if (!any) { out[0] = 0; return 0; } /* nie było czego — nie blokujemy */

    time_t ts = time(NULL);
    snprintf(out, outsz, "%s/pre-organize-%lld.tar.gz", backups, (long long)ts);
    /* tar BEZ powłoki (execvp z listy argv — kontrakt README); wcześniej
     * system() z cudzysłowami — ścieżka z apostrofem w $HOME psuła backup. */
    char *av[16];
    int n = 0;
    av[n++] = "tar"; av[n++] = "-czf"; av[n++] = out; av[n++] = "-C";
    av[n++] = (char *)p->games;
    if (strstr(list, "Config")) av[n++] = "Config";
    if (strstr(list, "Saves"))  av[n++] = "Saves";
    if (strstr(list, "States")) av[n++] = "States";
    av[n] = NULL;
    if (gz_run_argv(av) != 0 || !path_exists(out)) {
        GZ_ERROR("migrate: kopia zapasowa nie powstała — przerywam");
        out[0] = 0;
        return -1;
    }
    return 0;
}

int gz_migrate_organize(gz_migrate_result *r) {
    if (!r) return -1;
    memset(r, 0, sizeof *r);
    const gz_paths *p = gz_paths_get();
    if (!p) return -1;

    /* (1) backup najpierw — bez kopii ani myślenia o ruchu */
    if (make_backup(p, r->backup, sizeof r->backup) != 0) return -1;
    r->backup_ok = 1;

    /* (2) świeży skan = pełna lista jednostek gier */
    gz_scan_list sl;
    memset(&sl, 0, sizeof sl);
    if (gz_scan(p->games, &sl) != 0) {
        GZ_ERROR("migrate: skan nieudany");
        return -1;
    }

    gz_json *man = gz_json_new_obj();
    gz_json *moves = gz_json_new_arr();

    for (size_t i = 0; i < sl.len; i++) {
        const gz_scan_item *it = &sl.items[i];
        char gdir[512];
        if (gz_game_dir(it->path, gdir, sizeof gdir) != 0) { r->skipped++; continue; }

        if (it->is_dir) {
            /* gra-katalog: dane PER-GRA w jej wnętrzu */
            static const char *const SUB[] = { "saves", "states", "config", NULL };
            for (int s = 0; SUB[s]; s++) {
                char d[640];
                snprintf(d, sizeof d, "%s/%s", gdir, SUB[s]);
                if (!is_dir(d) && gz_mkdirs(d, 0755) == 0) r->dirs_made++;
            }
            continue;
        }

        /* plik: już w katalogu o własnej nazwie? (idempotentność:
         * NES/A/A.nes → rodzic "A" == nazwa bez rozszerzenia "A") */
        char parent[512], base[256], fstem[256];
        snprintf(parent, sizeof parent, "%s", it->path);
        char *slash = strrchr(parent, '/');
        if (slash) *slash = 0; else snprintf(parent, sizeof parent, ".");
        basename_of(it->path, base, sizeof base);
        snprintf(fstem, sizeof fstem, "%s", base);
        {
            char *dot = strrchr(fstem, '.');
            if (dot && dot != fstem) *dot = 0;
        }
        const char *pb = strrchr(parent, '/');
        pb = pb ? pb + 1 : parent;
        if (!strcmp(pb, fstem)) { r->skipped++; continue; } /* już uporządkowane */

        if (path_exists(gdir) && !is_dir(gdir)) { r->skipped++; continue; }
        if (gz_mkdirs(gdir, 0755) != 0) { r->skipped++; continue; }

        char target[1024];
        snprintf(target, sizeof target, "%s/%s", gdir, base);
        if (path_exists(target)) { r->skipped++; continue; }
        if (rename(it->path, target) != 0) {
            GZ_WARN("migrate: nie udało się przenieść %s", it->path);
            r->skipped++;
            continue;
        }
        r->moved++;
        gz_json *mv = gz_json_new_obj();
        gz_json_obj_set(mv, "from", gz_json_new_str(it->path));
        gz_json_obj_set(mv, "to", gz_json_new_str(target));
        gz_json_arr_push(moves, mv);

        /* struktura danych od razu przy pliku */
        static const char *const SUB[] = { "saves", "states", "config", NULL };
        for (int s = 0; SUB[s]; s++) {
            char d[640];
            snprintf(d, sizeof d, "%s/%s", gdir, SUB[s]);
            if (!is_dir(d) && gz_mkdirs(d, 0755) == 0) r->dirs_made++;
        }
    }

    /* (3) manifest — dane do ewentualnego ręcznego cofnięcia */
    time_t ts = time(NULL);
    char backups[640];
    snprintf(backups, sizeof backups, "%s/Backups", p->games);
    snprintf(r->manifest, sizeof r->manifest, "%s/manifest-%lld.json",
             backups, (long long)ts);
    gz_json_obj_set(man, "created", gz_json_new_num((double)ts));
    gz_json_obj_set(man, "backup", gz_json_new_str(r->backup));
    gz_json_obj_set(man, "moved", gz_json_new_num(r->moved));
    gz_json_obj_set(man, "dirs_made", gz_json_new_num(r->dirs_made));
    gz_json_obj_set(man, "skipped", gz_json_new_num(r->skipped));
    gz_json_obj_set(man, "moves", moves);
    char *text = gz_json_stringify(man, 1);
    gz_json_free(man);
    if (text) {
        gz_write_file(r->manifest, text, strlen(text));
        free(text);
    }

    gz_scan_list_free(&sl);
    GZ_INFO("migrate: przeniesiono %d, katalogi %d, pominięto %d (kopia: %s)",
            r->moved, r->dirs_made, r->skipped,
            r->backup[0] ? r->backup : "—");
    return 0;
}
