/* GameHub Zero — usuwanie aplikacji z systemu.
 * Kontrakt bezpieczeństwa (jak gz_update): żadnego system(); procesy przez
 * fork+execvp; usuwane są WYŁĄCZNIE jawne, znane ścieżki danych aplikacji
 * w obrębie $HOME — nigdy gry, save'y, stany ani BIOS użytkownika. */
#include "gz_uninstall.h"
#include "gz_i18n.h"
#include "gz_paths.h"
#include "gz_util.h"
#include "../ui/gz_ui.h"   /* GZ_VERSION */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/wait.h>
#include <sys/stat.h>

/* ---------- lista danych aplikacji (jedyny „rm -rf" w programie) ---------- */

/* kandydaci na czyste usunięcie — WYŁĄCZNIE pliki tworzone przez launcher */
static void target_paths(char out[][640], int *n, int max) {
    const gz_paths *p = gz_paths_get();
    if (!p) return;
    static const char *const rel[] = {
        "%s",                        /* ~/.local/share/gamehub-zero (cały) */
        "%s/config.json",            /* główny config launchera */
        "%s/keybinds.json",          /* keybindy globalne */
        "%s/keymap.json",            /* mapa klawiszy */
        "%s/dosbox",                 /* generowane configi DOSBoxa */
        "%s/retroarch/append.cfg",   /* nasz dopisek do RetroArcha */
        NULL
    };
    const char *base[6] = {
        p->data, p->config, p->config, p->config, p->config, p->config
    };
    for (int i = 0; rel[i] && *n < max; i++) {
        char cand[640];
        snprintf(cand, sizeof cand, rel[i], base[i]);
        struct stat st;
        if (stat(cand, &st) == 0)
            snprintf(out[(*n)++], 640, "%s", cand);
    }
}

int gz_uninstall_targets(int purge, char out[][640], int max) {
    if (!out || max <= 0) return 0;
    int n = 0;
    if (purge) target_paths(out, &n, max);
    return n;
}

/* ---------- procesy pomocnicze ---------- */

static int run_argv(char *const argv[]) {
    pid_t pid = fork();
    if (pid < 0) return -1;
    if (pid == 0) {
        execvp(argv[0], argv);
        _exit(127);
    }
    int st = 0;
    if (waitpid(pid, &st, 0) < 0) return -1;
    return (WIFEXITED(st) && WEXITSTATUS(st) == 0) ? 0 : -1;
}

/* ---------- bezpieczne kasowanie pojedynczej ścieżki ---------- */

/* Wycinamy tylko to, co leży w $HOME i nie jest samym $HOME ani ~/Games
 * (gry użytkownika zostają ZAWSZE — także katalog gier per-platforma). */
static int path_is_safe(const char *path) {
    const gz_paths *p = gz_paths_get();
    if (!p || !path || !path[0]) return 0;
    size_t hl = strlen(p->home);
    if (strncmp(path, p->home, hl) != 0 || path[hl] != '/') return 0;
    if (!strcmp(path, p->home)) return 0;                 /* sam $HOME */
    if (!strcmp(path, p->games)) return 0;                /* ~/Games — nigdy */
    /* ścieżki POZA ~/Games (dane aplikacji w ~/.local/share) — OK */
    char gprefix[640];
    snprintf(gprefix, sizeof gprefix, "%s/", p->games);
    size_t gl = strlen(gprefix);
    if (strncmp(path, gprefix, gl) != 0) return 1;
    /* ścieżka W ~/Games — przepuść tylko znane pliki launchera w Config/ */
    const char *rest = path + gl;
    if (!strncmp(rest, "BIOS", 4) || !strncmp(rest, "Saves", 5) ||
        !strncmp(rest, "States", 6) || !strncmp(rest, "Screenshots", 11))
        return 0;                                         /* dane usera */
    if (!strncmp(rest, "Config/", 7)) {
        const char *c = rest + 7;
        return (!strcmp(c, "config.json") || !strcmp(c, "keybinds.json") ||
                !strcmp(c, "keymap.json") || !strcmp(c, "dosbox") ||
                !strcmp(c, "retroarch/append.cfg"));
    }
    return 0;                    /* podkatalogi platform (gry!) — nigdy */
}

static int remove_path(const char *path) {
    struct stat st;
    if (lstat(path, &st) != 0) return 0;                  /* już nie ma — ok */
    if (S_ISDIR(st.st_mode)) {
        char *v[] = { "rm", "-rf", (char *)path, NULL };
        return run_argv(v);
    }
    return unlink(path) == 0 ? 0 : -1;
}

static int ask_yes(void) {
    printf("%s", T("Continue? [y/N] ", "Kontynuować? [t/n] "));
    fflush(stdout);
    char line[16];
    if (!fgets(line, sizeof line, stdin)) return 0;
    return line[0] == 'y' || line[0] == 'Y' ||
           line[0] == 't' || line[0] == 'T';
}

/* ---------- pełny przepływ ---------- */

int gz_uninstall_run(int purge, int assume_yes) {
    printf("%s", T("GameHub Zero — uninstall\n",
                   "GameHub Zero — usuwanie aplikacji\n"));

    char targets[8][640];
    int n = gz_uninstall_targets(purge, targets, 8);

    printf("%s", T("This will:\n", "To spowoduje:\n"));
    printf("%s", T("  - remove the application: sudo dpkg -r gamehub-zero\n",
                   "  - usunięcie aplikacji: sudo dpkg -r gamehub-zero\n"));
    if (purge) {
        printf("%s", T("  - remove application data:\n",
                       "  - usunięcie danych aplikacji:\n"));
        if (n == 0) printf("%s", T("      (nothing found)\n",
                                  "      (nic nie znaleziono)\n"));
        for (int i = 0; i < n; i++)
            printf("      %s\n", targets[i]);
    } else {
        printf("%s", T("  (config and library database stay — use --uninstall-purge to remove them too)\n",
                       "  (konfiguracja i baza biblioteki zostają — użyj --uninstall-purge, żeby je usunąć)\n"));
    }
    printf("%s", T("Your GAMES, saves, states and BIOS files are NOT touched.\n",
                   "Twoje GRY, zapisy, stany i pliki BIOS NIE są ruszane.\n"));

    if (getenv("GAMEHUB_UNINSTALL_DRYRUN") &&
        !strcmp(getenv("GAMEHUB_UNINSTALL_DRYRUN"), "1")) {
        printf("%s", T("Dry run — nothing was removed.\n",
                       "Próba sucha — nic nie zostało usunięte.\n"));
        return 0;
    }

    if (!assume_yes && !ask_yes()) {
        printf("%s", T("Cancelled.\n", "Anulowano.\n"));
        return 0;
    }

    /* 1) dane aplikacji (jako użytkownik — to jego pliki) */
    if (purge) {
        int bad = 0;
        for (int i = 0; i < n; i++) {
            if (!path_is_safe(targets[i])) {
                fprintf(stderr, T("error: refusing to remove unsafe path: %s\n",
                                  "błąd: odmawiam usunięcia niebezpiecznej ścieżki: %s\n"),
                        targets[i]);
                bad = 1;
                continue;
            }
            printf(T("Removing %s...\n", "Usuwam %s...\n"), targets[i]);
            if (remove_path(targets[i]) != 0) {
                fprintf(stderr, T("error: cannot remove %s\n",
                                  "błąd: nie mogę usunąć %s\n"), targets[i]);
                bad = 1;
            }
        }
        if (bad) return -1;
    }

    /* 2) pakiet (root wprost, inaczej sudo) */
    printf("%s", T("Removing the package (dpkg -r gamehub-zero)...\n",
                   "Usuwam pakiet (dpkg -r gamehub-zero)...\n"));
    int inst;
    if (geteuid() == 0) {
        char *v[] = { "dpkg", "-r", "gamehub-zero", NULL };
        inst = run_argv(v);
    } else {
        char *v[] = { "sudo", "dpkg", "-r", "gamehub-zero", NULL };
        inst = run_argv(v);
    }
    if (inst != 0) {
        fprintf(stderr, "%s", T("error: dpkg -r failed (already removed? no sudo?)\n",
                                "błąd: dpkg -r nie powiodło się (już usunięte? brak sudo?)\n"));
        return -1;
    }
    printf("%s", T("GameHub Zero removed. Your games are still in ~/Games.\n",
                   "GameHub Zero usunięte. Twoje gry nadal są w ~/Games.\n"));
    if (!purge)
        printf("%s", T("Data kept: ~/.local/share/gamehub-zero and ~/Games/Config/config.json\n"
                       "Remove them too with: gamehub-zero --uninstall-purge\n",
                       "Dane zostają: ~/.local/share/gamehub-zero i ~/Games/Config/config.json\n"
                       "Usuniesz je także: gamehub-zero --uninstall-purge\n"));
    return 0;
}
