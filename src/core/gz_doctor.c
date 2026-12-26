/* GameHub Zero — --doctor: pełna diagnostyka instalacji (patrz gz_doctor.h).
 * Cel: gdy „nie wykrywa gier" albo „--update nie działa", jedna komenda
 * pokazuje wszystkie ścieżki, uprawnienia, zawartość katalogów, stan bazy,
 * wynik próbnego skanu oraz stan sieci i zegara. Bez sudo; bez sieci poza
 * testem łączności z GitHubem. */
#include "gz_doctor.h"
#include "gz_paths.h"
#include "gz_config.h"
#include "gz_scanner.h"
#include "gz_library.h"
#include "gz_update.h"
#include "gz_i18n.h"
#include "gz_log.h"
#include "../ui/gz_ui.h"   /* GZ_VERSION */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <dirent.h>
#include <pwd.h>
#include <sys/stat.h>
#include <sys/wait.h>

extern int gz_update_net_rc;    /* z gz_update.c */
extern int gz_update_net_tool;

static int g_problems = 0;

static void sec(const char *title) {
    printf("\n== %s ==\n", title);
}

/* command -v bez powłoki: szukamy wykonywalnego pliku w PATH. */
static int command_available(const char *name) {
    const char *path = getenv("PATH");
    if (!name || !*name || !path) return 0;
    const char *p = path;
    for (;;) {
        const char *colon = strchr(p, ':');
        size_t len = colon ? (size_t)(colon - p) : strlen(p);
        char dir[1024], candidate[2048];
        if (len == 0) snprintf(dir, sizeof dir, ".");
        else if (len < sizeof dir) {
            memcpy(dir, p, len);
            dir[len] = 0;
        } else {
            dir[0] = 0;
        }
        if (dir[0]) {
            int w = snprintf(candidate, sizeof candidate, "%s/%s", dir, name);
            struct stat st;
            if (w > 0 && (size_t)w < sizeof candidate && access(candidate, X_OK) == 0 &&
                stat(candidate, &st) == 0 && S_ISREG(st.st_mode))
                return 1;
        }
        if (!colon) break;
        p = colon + 1;
    }
    return 0;
}

/* status pliku/katalogu + uprawnienia */
static void show_path(const char *label, const char *path) {
    struct stat st;
    printf("  %-12s %s\n", label, path);
    if (stat(path, &st) != 0) {
        printf("               [NIE ISTNIEJE / MISSING]\n");
        return;
    }
    if (S_ISDIR(st.st_mode)) {
        printf("               [dir] read:%s write:%s\n",
               access(path, R_OK) == 0 ? "yes" : "NO",
               access(path, W_OK) == 0 ? "yes" : "NO");
        if (access(path, R_OK) != 0) g_problems++;
    } else {
        printf("               [file %ld B] read:%s write:%s\n", (long)st.st_size,
               access(path, R_OK) == 0 ? "yes" : "NO",
               access(path, W_OK) == 0 ? "yes" : "NO");
    }
}

/* zawartość katalogu (do 2 poziomów, zlicza pliki gier) */
static void show_tree(const char *path, int depth, int *files, int *dirs) {
    DIR *d = opendir(path);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        char sub[1024];
        snprintf(sub, sizeof sub, "%s/%s", path, e->d_name);
        struct stat st;
        if (stat(sub, &st) != 0) continue;
        printf("%*s%s%s\n", depth * 2 + 2, "", e->d_name,
               S_ISDIR(st.st_mode) ? "/" : "");
        if (S_ISDIR(st.st_mode)) {
            (*dirs)++;
            if (depth < 2) show_tree(sub, depth + 1, files, dirs);
        } else {
            (*files)++;
        }
    }
    closedir(d);
}

int gz_doctor_run(void) {
    g_problems = 0;
    printf("GameHub Zero %s — doctor\n", GZ_VERSION);

    /* --- środowisko --- */
    sec(T("environment", "środowisko"));
    struct passwd *pw = getpwuid(getuid());
    printf("  user:        %s (uid=%d)%s\n",
           pw && pw->pw_name ? pw->pw_name : "?", (int)getuid(),
           getuid() == 0 ? "  [ROOT! launcher przez sudo szuka gier w /root/Games!]"
                         : "");
    if (getuid() == 0) {
        printf("  %s", T("WARNING: you ran diagnostics as sudo/root — the normal launcher\n"
                        "  runs as a regular user and has a DIFFERENT home directory.\n",
                        "UWAGA: uruchomiłeś diagnostykę przez sudo/root — zwykły launcher\n"
                        "  działa jako zwykły użytkownik i ma INNY katalog domowy.\n"));
        g_problems++;
    }
    printf("  HOME:        %s\n", getenv("HOME") ? getenv("HOME") : "(brak)");
    printf("  GAMEHUB_HOME:%s\n", getenv("GAMEHUB_HOME") ? getenv("GAMEHUB_HOME") : " (brak — OK)");
    printf("  wersja:      %s\n", GZ_VERSION);
    time_t now = time(NULL);
    struct tm tmv; char tbuf[64] = "?";
    if (localtime_r(&now, &tmv)) strftime(tbuf, sizeof tbuf, "%Y-%m-%d %H:%M:%S", &tmv);
    printf("  data systemowa: %s\n", tbuf);

    /* --- ścieżki --- */
    sec(T("paths", "ścieżki"));
    gz_paths paths;
    int prc = gz_paths_init(&paths);
    if (prc != 0) {
        printf("  %s", T("ERROR: cannot determine $HOME — the launcher will not start.\n",
                        "BŁĄD: nie mogę ustalić $HOME — launcher nie wystartuje.\n"));
        return 1;
    }
    show_path("gry", paths.games);
    show_path("config", paths.config);
    show_path("dane", paths.data);
    show_path("logi", paths.logs);
    printf("  baza:        %s/library.db\n", paths.data);

    /* --- config (NAJCZĘSTSZA przyczyna „nie wykrywa gier") --- */
    sec(T("config", "konfiguracja"));
    char cfgpath[768];
    snprintf(cfgpath, sizeof cfgpath, "%s/config.json", paths.config);
    struct stat st;
    if (stat(cfgpath, &st) != 0) {
        printf("  %s", T("config.json is missing — default settings will be used (this is OK)\n",
                        "brak config.json — użyte zostaną ustawienia domyślne (to OK)\n"));
    } else {
        gz_config cfg;
        if (gz_config_load(&cfg, cfgpath) == 0) {
            char gp[700];
            snprintf(gp, sizeof gp, "%s", gz_config_str(&cfg, "games_path", ""));
            printf("  config.json:  jest (%ld B)\n", (long)st.st_size);
            printf("  ui.language:  %s\n", gz_config_str(&cfg, "ui.language", "(brak)"));
            printf("  scan_on_start:%s\n", gz_config_str(&cfg, "scan_on_start", "(brak → tak)"));
            printf("  games_path:   %s\n", gp[0] ? gp : "(brak → ~/Games — OK)");
            if (gp[0] && strcmp(gp, paths.games) != 0) {
                printf("  %s", T("WARNING: games_path in config points to a DIFFERENT directory than\n"
                                "  the default ~/Games — if your games are in ~/Games, the launcher\n"
                                "  will NOT see them! Fix: in Settings set the game path to the default\n"
                                "  or correct config.json.\n",
                                "UWAGA: games_path w config wskazuje INNY katalog niż\n"
                                "  domyślny ~/Games — jeśli gry masz w ~/Games, launcher\n"
                                "  ich NIE widzi! Napraw: w Ustawieniach ustaw ścieżkę gier\n"
                                "  na domyślną albo popraw config.json.\n"));
                g_problems++;
            }
            gz_config_free(&cfg);
        } else {
            printf("  ");
            printf(T("WARNING: config.json is CORRUPT — the launcher will use\n"
                     "  default settings. Fix: Settings → Save config\n"
                     "  or delete the file: %s\n",
                     "UWAGA: config.json jest USZKODZONY — launcher użyje\n"
                     "  ustawień domyślnych. Napraw: Ustawienia → Zapisz config\n"
                     "  albo usuń plik: %s\n"), cfgpath);
            g_problems++;
        }
    }

    /* --- co jest w ~/Games --- */
    sec(T("games directory content", "zawartość katalogu gier"));
    int files = 0, dirs = 0;
    DIR *gd = opendir(paths.games);
    if (!gd) {
        printf("  %s", T("ERROR: cannot open the games directory!\n",
                        "BŁĄD: nie mogę otworzyć katalogu gier!\n"));
        g_problems++;
    } else {
        printf("  %s:\n", paths.games);
        show_tree(paths.games, 0, &files, &dirs);
        printf("  razem: %d plików, %d katalogów\n", files, dirs);
        if (files == 0) {
            printf("  %s", T("WARNING: the games directory is EMPTY — there is nothing to detect.\n"
                            "  Put games in subdirectories ~/Games/<platform>/\n"
                            "  (e.g. ~/Games/Nintendo/NES/, ~/Games/DOS/).\n",
                            "UWAGA: katalog gier jest PUSTY — nie ma czego wykrywać.\n"
                            "  Wrzuć gry do podkatalogów ~/Games/<platforma>/\n"
                            "  (np. ~/Games/Nintendo/NES/, ~/Games/DOS/).\n"));
            g_problems++;
        }
        closedir(gd);
    }

    /* --- baza + próbny skan --- */
    sec(T("library & scan test", "biblioteka i próbny skan"));
    char dbpath[768];
    snprintf(dbpath, sizeof dbpath, "%s/library.db", paths.data);
    if (stat(dbpath, &st) == 0) {
        printf("  baza library.db: jest (%ld B)\n", (long)st.st_size);
    } else {
        printf("  baza library.db: brak (zostanie utworzona przy pierwszym skanie)\n");
    }
    gz_library *lib = gz_library_open(dbpath);
    if (lib) {
        gz_lib_stats stt;
        if (gz_library_stats(lib, &stt) == 0)
            printf("  wpisów w bazie: %d (ulubione %d, brakujące %d)\n",
                   stt.total, stt.favorites, stt.missing);
        gz_game_list gl;
        if (gz_library_query(lib, NULL, 0, 0, &gl) == 0) {
            for (size_t i = 0; i < gl.len && i < 12; i++)
                printf("    [%s] %s%s\n",
                       gl.items[i].platform ? gl.items[i].platform : "?",
                       gl.items[i].name ? gl.items[i].name : "?",
                       gl.items[i].missing ? "  (BRAK PLIKU)" : "");
            gz_game_list_free(&gl);
        }
        gz_library_close(lib);
    } else {
        printf("  %s", T("ERROR: cannot open the database!\n",
                        "BŁĄD: nie mogę otworzyć bazy!\n"));
        g_problems++;
    }
    /* próbny skan — nie zapisuje do bazy */
    gz_scan_list sl;
    if (gz_scan(paths.games, &sl) == 0) {
        printf("  próbny skan:   %zu gier wykrytych na dysku\n", sl.len);
        for (size_t i = 0; i < sl.len && i < 15; i++)
            printf("    [%s] %s  (%s)\n", sl.items[i].platform,
                   sl.items[i].name, sl.items[i].path);
        if (sl.len == 0) {
            printf("  %s", T("WARNING: scan found NO games — check the layout\n"
                            "  of the directories above and whether files have known extensions.\n",
                            "UWAGA: skan nie znajduje ŻADNYCH gier — sprawdź układ\n"
                            "  katalogów powyżej i czy pliki mają znane rozszerzenia.\n"));
            g_problems++;
        }
        gz_scan_list_free(&sl);
    } else {
        printf("  %s", T("ERROR: scan could not start!\n",
                        "BŁĄD: skan nie wystartował!\n"));
        g_problems++;
    }

    /* --- sieć --- */
    sec(T("network (for --update)", "sieć (dla --update)"));
    printf("  curl:        ");
    fflush(stdout);
    if (command_available("curl")) printf("jest\n");
    else { printf("BRAK\n"); }
    printf("  wget:        ");
    fflush(stdout);
    if (command_available("wget")) printf("jest\n");
    else { printf("BRAK\n"); }
    printf("  test GitHub: ");
    fflush(stdout);
    char tmpf[256];
    snprintf(tmpf, sizeof tmpf, "/tmp/gz-doctor-net-%d.json", (int)getpid());
    /* lekki test: tylko api.github.com (timeout 10s) */
    int net_ok = 0;
    char *cv[] = { "curl", "-fsSL", "--connect-timeout", "10", "--max-time", "15",
                   "-o", tmpf, "https://api.github.com/repos/NotonPL/GameHub-Zero/releases/latest", NULL };
    pid_t pid = fork();
    if (pid == 0) { execvp("curl", cv); _exit(127); }
    int wst = 0;
    if (pid > 0 && waitpid(pid, &wst, 0) >= 0 && WIFEXITED(wst) && WEXITSTATUS(wst) == 0)
        net_ok = 1;
    if (net_ok) {
        printf("OK (połączenie z GitHubem działa)\n");
        unlink(tmpf);
    } else {
        /* rozpoznaj przyczynę jak w --update */
        gz_update_run(1);   /* wypisze szczegółowy błąd + wskazówkę */
        g_problems++;
    }

    /* --- ostatnie logi launchera --- */
    sec(T("recent launcher logs (last 15 lines)", "ostatnie logi launchera (15 linii)"));
    {
        char lpath[800];
        snprintf(lpath, sizeof lpath, "%s/logs", paths.data);
        DIR *ld = opendir(lpath);
        if (!ld) {
            printf("  %s", T("(no log directory — the launcher has not written any yet)\n",
                            "(brak katalogu logów — launcher jeszcze nie pisał)\n"));
        } else {
            /* najnowszy plik gamehub-*.log */
            char best[800] = "";
            struct dirent *e;
            while ((e = readdir(ld))) {
                if (strncmp(e->d_name, "gamehub-", 8) != 0) continue;
                char cand[800];
                snprintf(cand, sizeof cand, "%s/%s", lpath, e->d_name);
                struct stat st1, st2;
                if (stat(cand, &st1) != 0) continue;
                if (!best[0] || (stat(best, &st2) == 0 && st1.st_mtime > st2.st_mtime))
                    snprintf(best, sizeof best, "%s", cand);
            }
            closedir(ld);
            if (!best[0]) {
                printf("  %s", T("(no log files)\n", "(brak plików logów)\n"));
            } else {
                printf("  %s\n", best);
                FILE *f = fopen(best, "r");
                if (f) {
                    /* zbierz ostatnie 15 linii (prosty bufor cykliczny) */
                    char lines[15][512];
                    int nl = 0;
                    char line[512];
                    while (fgets(line, sizeof line, f)) {
                        snprintf(lines[nl % 15], 512, "%s", line);
                        nl++;
                    }
                    fclose(f);
                    int from = nl > 15 ? nl - 15 : 0;
                    for (int i = from; i < nl; i++)
                        printf("  %s", lines[i % 15]);
                }
            }
        }
    }

    /* --- podsumowanie --- */
    sec(T("summary", "podsumowanie"));
    if (g_problems == 0) {
        printf("  %s", T("No problems found. If games are still not detected,\n"
                        "  paste the ENTIRE report when filing a bug.\n",
                        "Nie znaleziono problemów. Jeśli gry nadal się nie wykrywają,\n"
                        "  wklej CAŁY ten raport przy zgłoszeniu błędu.\n"));
    } else {
        printf("  %s", T("Problems found (above, marked WARNING/ERROR).\n"
                        "  Paste the ENTIRE report when filing a bug.\n",
                        "Znaleziono problemy (powyżej, oznaczone UWAGA/BŁĄD).\n"
                        "  Wklej CAŁY ten raport przy zgłoszeniu błędu.\n"));
    }
    return g_problems ? 1 : 0;
}
