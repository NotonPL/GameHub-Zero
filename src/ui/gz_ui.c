#include "gz_ui.h"
#include "gz_font.h"
#include "../core/gz_log.h"
#include "../core/gz_backend.h"
#include "../core/gz_scanner.h"
#include "../core/gz_saves.h"
#include "../core/gz_perf.h"
#include "../core/gz_bios.h"
#include "../core/gz_i18n.h"
#include "../core/gz_keybinds.h"
#include "../core/gz_migrate.h"

#include <linux/input.h>

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdarg.h>
#include <time.h>
#include <unistd.h>
#include <sys/utsname.h>
#include <sys/statvfs.h>
#include <sys/stat.h>
#include <dirent.h>

/* ---------------- motyw (ciemny, monochromatyczny + akcent) ---------------- */
static const uint16_t C_BG    = 0x10A2;   /* #101820 */
static const uint16_t C_FG    = 0xEF7D;   /* #e8edf2 */
static const uint16_t C_DIM   = 0x8C51;   /* #7a8699 */
static const uint16_t C_ACC   = 0x3DDF;   /* #4fd7e8 jasny cyjan */
static const uint16_t C_SEL   = 0x2124;   /* #22303c */
static const uint16_t C_WARN  = 0xFCA2;   /* #ffb26b */
static const uint16_t C_OK    = 0x6F77;   /* #67d17f */

static int font_scale(const gz_app *a) {
    return a->canvas && a->canvas->w >= 560 ? 2 : 1;
}

static int row_h(const gz_app *a) { return gz_font_line_h(font_scale(a)) + 6; }

/* ---------------- helpers ---------------- */

void gz_app_set_status(gz_app *a, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(a->status, sizeof a->status, fmt, ap);
    va_end(ap);
    a->status_ttl_s = 3;              /* krótkie powiadomienia (żądanie) */
    a->need_redraw = 1;
}

void gz_app_dialog(gz_app *a, const char *title, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(a->dialog_text, sizeof a->dialog_text, fmt, ap);
    va_end(ap);
    snprintf(a->dialog_title, sizeof a->dialog_title, "%s", title);
    a->need_redraw = 1;
}

int gz_app_load_list(gz_app *a) {
    gz_game_list_free(&a->list);
    int rc = gz_library_query(a->lib, a->filter_platform[0] ? a->filter_platform : NULL,
                              a->filter_fav, a->filter_recent, &a->list);
    /* filtr grupy (Nintendo/Sega/…) — stosowany po zapytaniu, dzięki czemu
     * przeżywa ulubione/odświeżenia listy */
    if (rc == 0 && a->filter_group[0]) {
        const char *grp = a->filter_group;
        size_t w = 0;
        for (size_t i = 0; i < a->list.len; i++) {
            if (!strcmp(gz_platform_group(a->list.items[i].platform), grp)) {
                if (w != i) a->list.items[w] = a->list.items[i];
                w++;
            } else {
                free(a->list.items[i].path);
                free(a->list.items[i].name);
                free(a->list.items[i].platform);
                free(a->list.items[i].backend);
                free(a->list.items[i].compat);
                free(a->list.items[i].notes);
            }
        }
        a->list.len = w;
    }
    return rc;
}

int gz_app_rescan(gz_app *a) {
    gz_scan_list sl;
    if (gz_scan(a->paths.games, &sl) != 0) {
        gz_app_set_status(a, T("Scan failed", "Skan nie powiódł się"));
        return -1;
    }
    gz_library_sync(a->lib, &sl);
    gz_scan_list_free(&sl);
    gz_app_load_list(a);
    {
        char cnt[48];
        gz_i18n_games(cnt, sizeof cnt, a->list.len);
        gz_app_set_status(a, "%s%s", T("Scan: ", "Skan: "), cnt);
    }
    a->need_redraw = 1;
    return 0;
}

/* ---------------- HOME ---------------- */

typedef struct {
    const char *label;     /* etykieta EN (domyślny język) */
    const char *label_pl;  /* etykieta PL */
    int kind;        /* 0 = biblioteka z filtrem, 1 = ekran */
    const char *arg; /* platforma lub NULL */
    gz_screen screen;
} home_item;

static const home_item HOME_ITEMS[] = {
    { "All games",         "Wszystkie gry",     0, NULL,          SCR_LIBRARY },
    { "Nintendo",          "Nintendo",          0, "group:Nintendo", SCR_LIBRARY },
    { "Sega",              "Sega",              0, "group:Sega",     SCR_LIBRARY },
    { "Sony",              "Sony",              0, "group:Sony",     SCR_LIBRARY },
    { "Amiga",             "Amiga",             0, "group:Amiga",    SCR_LIBRARY },
    { "DOS Games",         "Gry DOS",           0, "group:DOS",      SCR_LIBRARY },
    { "Linux Games",       "Gry Linux",         0, "group:Linux",    SCR_LIBRARY },
    { "Windows Games",     "Gry Windows",       0, "group:Windows",  SCR_LIBRARY },
    { "Favorites",         "Ulubione",          0, "fav",             SCR_LIBRARY },
    { "Emulators",         "Emulatory",         1, NULL,              SCR_EMULATORS },
    { "Controllers",       "Kontrolery",        1, NULL,              SCR_INPUTS },
    { "Settings",          "Ustawienia",        1, NULL,              SCR_SETTINGS },
};
#define HOME_COUNT ((int)(sizeof HOME_ITEMS / sizeof HOME_ITEMS[0]))

static void draw_statusbar(gz_app *a, const char *title, const char *hints) {
    gz_canvas *c = a->canvas;
    int sc = font_scale(a);
    int th = gz_font_line_h(sc);
    /* pasek tytułu (diagnostyka: ostatni klawisz przez5 s po naciśnięciu) */
    gz_fill_rect(c, 0, 0, c->w, th + 4, C_SEL);
    char tbuf[110];
    if (a->input.last_key >= 0 && time(NULL) - a->input.last_key_t < 5)
        snprintf(tbuf, sizeof tbuf, "%s · K%d", title, a->input.last_key);
    else
        snprintf(tbuf, sizeof tbuf, "%s", title);
    gz_draw_text(c, 4, 2, tbuf, C_ACC, sc);
    /* status po prawej: HDMI / RAM (cache — zero /proc na klatkę) */
    const gz_perf_sample *ps = gz_perf_cached();
    char right[64];
    snprintf(right, sizeof right, "%s %ldMB",
             a->disp.hdmi_connected ? "HDMI" : "LCD",
             ps->mem_avail_kb > 0 ? ps->mem_avail_kb / 1024 : 0);
    int rw = gz_text_width(right, sc);
    gz_draw_text(c, c->w - rw - 4, 2, right, C_DIM, sc);
    /* pasek akcji */
    gz_fill_rect(c, 0, c->h - (th + 4), c->w, th + 4, C_SEL);
    gz_draw_text_clip(c, 4, c->h - th - 2, c->w - 8, hints, C_DIM, sc);
    /* status tymczasowy nad akcjami */
    if (a->status_ttl_s > 0 && a->status[0]) {
        int sw = gz_text_width(a->status, sc) + 8;
        int sx = (c->w - sw) / 2;
        if (sx < 0) sx = 0;
        gz_fill_rect(c, sx, c->h - 2 * (th + 6), sw, th + 4, C_SEL);
        gz_draw_text_clip(c, sx + 4, c->h - 2 * (th + 6) + 2, sw - 8,
                          a->status, C_WARN, sc);
    }
}

static void draw_home(gz_app *a) {
    gz_canvas *c = a->canvas;
    int sc = font_scale(a);
    int rh = row_h(a);
    draw_statusbar(a, "GameHub Zero", T("Enter=Select  F10=Settings", "Enter=Wybierz  F10=Ustawienia"));

    int top = gz_font_line_h(sc) + 6;
    int bottom = c->h - (gz_font_line_h(sc) + 6) - 4;
    int visible = (bottom - top) / rh;
    if (visible < 1) visible = 1;

    int scroll = 0;
    if (a->home_sel >= visible) scroll = a->home_sel - visible + 1;

    gz_lib_stats st;
    memset(&st, 0, sizeof st);
    if (a->lib) gz_library_stats(a->lib, &st);

    for (int i = 0; i < visible; i++) {
        int idx = scroll + i;
        if (idx >= HOME_COUNT) break;
        int y = top + i * rh;
        if (idx == a->home_sel) {
            gz_fill_rect(c, 0, y, c->w, rh - 1, C_SEL);
            gz_vline(c, 0, y, rh - 1, C_ACC);
        }
        char line[96];
        const char *lab = T(HOME_ITEMS[idx].label, HOME_ITEMS[idx].label_pl);
        if (idx == 0) {
            char cnt[48];
            gz_i18n_games(cnt, sizeof cnt, (size_t)st.total);
            snprintf(line, sizeof line, "%s  (%s)", lab, cnt);
        } else if (HOME_ITEMS[idx].arg && !strcmp(HOME_ITEMS[idx].arg, "fav"))
            snprintf(line, sizeof line, "%s  (%d)", lab, st.favorites);
        else
            snprintf(line, sizeof line, "%s", lab);
        gz_draw_text_clip(c, 10, y + 3, c->w - 16, line,
                          idx == a->home_sel ? C_FG : C_DIM, sc);
    }
}

/* ---------------- LIBRARY ---------------- */

static void draw_library(gz_app *a) {
    gz_canvas *c = a->canvas;
    int sc = font_scale(a);
    int rh = row_h(a);
    char title[96];
    if (a->filter_fav) snprintf(title, sizeof title, T("Favorites (%zu)", "Ulubione (%zu)"), a->list.len);
    else if (a->filter_recent) snprintf(title, sizeof title, T("Recently played (%zu)", "Ostatnio grane (%zu)"), a->list.len);
    else if (a->filter_group[0])
        snprintf(title, sizeof title, "%s (%zu)", a->filter_group, a->list.len);
    else if (a->filter_platform[0])
        snprintf(title, sizeof title, "%s (%zu)",
                 gz_platform_display_name(a->filter_platform), a->list.len);
    else snprintf(title, sizeof title, "%s (%zu)",
                 T("All games", "Wszystkie gry"), a->list.len);

    draw_statusbar(a, title, T("Enter=Details  Esc=Back  F2=Favorite", "Enter=Szczegóły  Esc=Wstecz  F2=Ulubione"));

    int top = gz_font_line_h(sc) + 6;
    int bottom = c->h - (gz_font_line_h(sc) + 6) - 4;
    int visible = (bottom - top) / rh;
    if (visible < 1) visible = 1;
    if (a->sel < 0) a->sel = 0;
    if (a->sel >= (int)a->list.len) a->sel = (int)a->list.len - 1;
    if (a->sel < 0) a->sel = 0;
    int scroll = 0;
    if (a->sel >= visible) scroll = a->sel - visible + 1;

    if (a->list.len == 0) {
        gz_draw_text(c, 10, top + 8, T("No games. Put files in ~/Games/.", "Brak gier. Umieść pliki w ~/Games/."), C_DIM, sc);
        gz_draw_text(c, 10, top + 8 + rh, T("Run a scan: Settings -> Scan now.", "Uruchom skan: Ustawienia -> Skanuj."), C_DIM, sc);
        return;
    }

    for (int i = 0; i < visible; i++) {
        int idx = scroll + i;
        if (idx >= (int)a->list.len) break;
        const gz_game *g = &a->list.items[idx];
        int y = top + i * rh;
        if (idx == a->sel) {
            gz_fill_rect(c, 0, y, c->w, rh - 1, C_SEL);
            gz_vline(c, 0, y, rh - 1, C_ACC);
        }
        char line[160];
        snprintf(line, sizeof line, "%s%s%s%s", g->name,
                 g->favorite ? " *" : "",
                 g->missing ? T(" [missing]", " [brak]") : "",
                 g->play_count ? "" : "");
        int name_w = gz_draw_text_clip(c, 10, y + 3, c->w - 70, line,
                                       idx == a->sel ? C_FG : C_FG, sc);
        (void)name_w;
        /* tag platformy po prawej */
        char tag[24];
        snprintf(tag, sizeof tag, "%s", g->platform);
        int tw = gz_text_width(tag, sc);
        gz_draw_text(c, c->w - tw - 8, y + 3, tag, C_DIM, sc);
        if (g->favorite)
            gz_draw_text(c, c->w - tw - 8 - gz_text_width(" *", sc), y + 3, "*", C_ACC, sc);
    }
}

/* ---------------- DETAIL ---------------- */

static const char *const PLATFORM_CYCLE[] = {
    "nes", "snes", "gb", "gbc", "gba", "n64", "nds", "sms", "gg", "md",
    "ps1", "psp", "dos", "scummvm", "linux", "win",
    /* wcześniej brakowało — nie dało się ręcznie przypisać platformy
     * wykrywanej przez skaner (C64/ZX/Atari ST/2600 itd.) */
    "pce", "ngp", "ws", "a2600", "a7800", "lynx",
    "c64", "zx", "atarist", "amiga", "other", "unknown", NULL
};

static const gz_game *detail_game(gz_app *a) {
    for (size_t i = 0; i < a->list.len; i++)
        if (a->list.items[i].id == a->detail_id) return &a->list.items[i];
    return NULL;
}

#define DETAIL_ROWS 9

static void detail_action(gz_app *a, int row, int dir); /* fwd */
static void draw_keybinds(gz_app *a); /* fwd */

static void draw_detail(gz_app *a) {
    gz_canvas *c = a->canvas;
    int sc = font_scale(a);
    int rh = row_h(a);
    const gz_game *g = detail_game(a);
    draw_statusbar(a, g ? g->name : T("Details", "Szczegóły"),
                   T("Enter=Run  ←→=Change  Esc=Back", "Enter=Działaj  ←→=Zmień  Esc=Wstecz"));
    if (!g) {
        gz_draw_text(c, 10, 30, T("Game not found.", "Nie znaleziono gry."), C_DIM, sc);
        return;
    }
    int y = gz_font_line_h(sc) + 6;
    char info[200];
    /* linia A: platforma + licznik (mieści się nawet z długą nazwą) */
    snprintf(info, sizeof info, T("Platform: %s  Plays: %d",
                                  "Platforma: %s  Odpalenia: %d"),
             gz_platform_display_name(g->platform), g->play_count);
    gz_draw_text_clip(c, 4, y, c->w - 8, info, C_DIM, sc);
    y += rh;
    /* linia B: ostatnie granie + plik (ścieżka przycinana od przodu,
     * zachowujemy końcówkę z nazwą pliku) */
    char pth[160];
    {
        size_t n = strlen(g->path);
        if (n <= 21) snprintf(pth, sizeof pth, "%s", g->path);
        else snprintf(pth, sizeof pth, "...%s", g->path + n - 18);
    }
    snprintf(info, sizeof info, T("Last: %s  File: %s", "Ostatnio: %s  Plik: %s"),
             g->last_played ? T("yes", "tak") : "—", pth);
    gz_draw_text_clip(c, 4, y, c->w - 8, info, C_DIM, sc);
    y += rh;

    /* wybór backendu dla tego rzędu */
    const char *pick = gz_backend_pick(g->platform, g->backend, &a->cfg);
    for (int i = 0; i < DETAIL_ROWS; i++) {
        int ry = y + i * rh;
        if (ry + rh > c->h - (gz_font_line_h(sc) + 8)) break;
        if (i == a->detail_row) {
            gz_fill_rect(c, 0, ry, c->w, rh - 1, C_SEL);
            gz_vline(c, 0, ry, rh - 1, C_ACC);
        }
        char line[140];
        switch (i) {
            case 0:
                snprintf(line, sizeof line, "%s", T("Run game", "Uruchom grę"));
                break;
            case 1:
                snprintf(line, sizeof line, T("Favorite: %s", "Ulubione: %s"), g->favorite ? T("YES", "TAK") : T("no", "nie"));
                break;
            case 2:
                snprintf(line, sizeof line, T("Platform: %s", "Platforma: %s"),
                         gz_platform_display_name(g->platform));
                break;
            case 3:
                snprintf(line, sizeof line, "Backend: %s",
                         g->backend ? g->backend :
                         (pick ? pick : "auto"));
                break;
            case 4:
                snprintf(line, sizeof line, "%s", T("Keybinds (per game)", "Keybindy (na grę)"));
                break;
            case 5:
                snprintf(line, sizeof line, "%s", T("Backup saves", "Kopia zapisów"));
                break;
            case 6:
                snprintf(line, sizeof line, "%s", T("Paths (Enter)", "Ścieżki (Enter)"));
                break;
            case 7:
                snprintf(line, sizeof line, "%s", T("Remove from library", "Usuń wpis z biblioteki"));
                break;
            default:
                snprintf(line, sizeof line, "%s", T("Back", "Wstecz"));
        }
        gz_draw_text_clip(c, 10, ry + 3, c->w - 16, line,
                          i == a->detail_row ? C_FG : C_DIM, sc);
    }
    /* podpowiedź BIOS (rekomendowany, nie wymagany) */
    const char *bios = gz_recommended_bios(g->platform);
    if (bios && y + DETAIL_ROWS * rh + rh < c->h - (gz_font_line_h(sc) + 6))
        gz_draw_text_clip(c, 4, y + DETAIL_ROWS * rh, c->w - 8, bios, C_WARN, sc);
}

static gz_backend *backend_for_slot(const gz_game *g, const char *id) {
    gz_backend *b = gz_backend_by_id(id);
    if (!b || !b->platforms) return NULL;
    for (int i = 0; b->platforms[i]; i++)
        if (!strcmp(b->platforms[i], g->platform)) return b;
    return NULL;
}

static void detail_action(gz_app *a, int row, int dir) {
    const gz_game *g = detail_game(a);
    if (!g) return;
    gz_game copy = *g; /* świeża kopia po modyfikacji */

    switch (row) {
        case 0:
            gz_app_launch(a, &copy);
            break;
        case 1: {
            int fav = !g->favorite;
            gz_library_set_favorite(a->lib, g->id, fav);
            gz_app_load_list(a);
            gz_app_set_status(a, fav ? T("Added to favorites", "Dodano do ulubionych") : T("Removed from favorites", "Usunięto z ulubionych"));
            break;
        }
        case 2: {
            /* cykl platform */
            int idx = 0;
            for (int i = 0; PLATFORM_CYCLE[i]; i++)
                if (!strcmp(PLATFORM_CYCLE[i], g->platform)) { idx = i; break; }
            idx = (idx + (dir >= 0 ? 1 : -1) +
                   (int)(sizeof PLATFORM_CYCLE / sizeof *PLATFORM_CYCLE - 1)) %
                  (int)(sizeof PLATFORM_CYCLE / sizeof *PLATFORM_CYCLE - 1);
            gz_library_assign(a->lib, g->id, PLATFORM_CYCLE[idx], NULL);
            gz_app_load_list(a);
            gz_app_set_status(a, T("Platform: %s", "Platforma: %s"),
                              gz_platform_display_name(PLATFORM_CYCLE[idx]));
            break;
        }
        case 3: {
            /* cykl: auto → backendy obsługujące platformę */
            gz_strlist ids;
            gz_strlist_init(&ids);
            gz_strlist_push(&ids, "");
            size_t n = gz_backend_count();
            for (size_t i = 0; i < n; i++) {
                gz_backend *b = gz_backend_at(i);
                if (backend_for_slot(g, b->id)) gz_strlist_push(&ids, b->id);
            }
            int cur = 0;
            const char *curid = g->backend ? g->backend : "";
            for (size_t i = 0; i < ids.len; i++)
                if (!strcmp(ids.items[i], curid)) cur = (int)i;
            cur = (cur + (dir >= 0 ? 1 : -1) + (int)ids.len) % (int)ids.len;
            gz_library_assign(a->lib, g->id, NULL,
                              ids.items[cur][0] ? ids.items[cur] : NULL);
            gz_app_load_list(a);
            gz_app_set_status(a, "Backend: %s",
                              ids.items[cur][0] ? ids.items[cur] : "auto");
            gz_strlist_free(&ids);
            break;
        }
        case 4:
            a->kb_sel = 0;
            a->bind_capture = -1;
            a->screen = SCR_KEYBINDS;
            a->need_redraw = 1;
            break;
        case 5: {
            int n = gz_saves_backup(g->path, g->platform, g->name);
            gz_app_set_status(a, T("Backup: %d files", "Backup: %d plików"), n);
            break;
        }
        case 6:
            a->screen = SCR_PATHS;
            a->need_redraw = 1;
            break;
        case 7:
            /* Usunięcie wpisu gry z biblioteki (np. po skasowaniu pliku —
             * wpis [missing] zaśmiecał listę i nie było jak się go pozbyć).
             * Plik gry NIE jest usuwany — tylko wpis w bazie. Wymaga
             * potwierdzenia: pierwszy Enter zapytuje, drugi usuwa. */
            if (!a->confirm_remove || a->status_ttl_s <= 0) {
                a->confirm_remove = 1;
                gz_app_set_status(a, T("Enter again: remove this entry (file stays)",
                                       "Jeszcze raz Enter: usuń wpis (plik zostaje)"));
            } else {
                a->confirm_remove = 0;
                long id = g->id;
                char nm[192];
                snprintf(nm, sizeof nm, "%s", g->name);
                if (gz_library_delete_id(a->lib, id) == 0) {
                    a->detail_id = 0;
                    a->screen = SCR_LIBRARY;
                    gz_app_load_list(a);
                    gz_app_set_status(a, T("Removed from library: %s", "Usunięto z biblioteki: %s"), nm);
                } else {
                    gz_app_set_status(a, T("Could not remove entry", "Nie udało się usunąć wpisu"));
                }
            }
            a->need_redraw = 1;
            break;
        case 8:
            a->screen = SCR_LIBRARY;
            a->need_redraw = 1;
            break;
    }
}

/* ---------------- FOLDERS (Fala 4: podgląd Backups/Saves/States/Config) -- */

static void fmt_size(long b, char *o, size_t n) {
    if (b < 1024) snprintf(o, n, "%ld B", b);
    else if (b < 1024L * 1024) snprintf(o, n, "%.1f KB", (double)b / 1024.0);
    else snprintf(o, n, "%.1f MB", (double)b / (1024.0 * 1024.0));
}

static void draw_folders(gz_app *a) {
    gz_canvas *c = a->canvas;
    int sc = font_scale(a);
    int rh = row_h(a);
    draw_statusbar(a, T("Folders", "Foldery"),
                   T("Up/Down=Scroll  Esc=Back", "↑↓=Przewiń  Esc=Wstecz"));

    static const char *const DIRN[] = { "Backups", "Saves", "States", "Config", NULL };
    static char lines[256][104];
    static int is_hdr[256];
    int n = 0;
    const gz_paths *p = gz_paths_get();

    for (int d = 0; DIRN[d] && n < 250; d++) {
        char dir[640];
        if (!strcmp(DIRN[d], "Config") && p) snprintf(dir, sizeof dir, "%s", p->config);
        else if (p) snprintf(dir, sizeof dir, "%s/%s", p->games, DIRN[d]);
        else snprintf(dir, sizeof dir, "%s", DIRN[d]);
        DIR *dp = opendir(dir);
        snprintf(lines[n], sizeof lines[n], "%s/", DIRN[d]);
        is_hdr[n] = 1; n++;
        if (!dp) {
            if (n < 256) {
                snprintf(lines[n], sizeof lines[n], "  (%s)",
                         T("missing", "brak"));
                is_hdr[n] = 0; n++;
            }
            continue;
        }
        struct dirent *e;
        int cnt = 0;
        while ((e = readdir(dp)) && n < 250) {
            if (e->d_name[0] == '.') continue;
            char full[900];
            snprintf(full, sizeof full, "%s/%s", dir, e->d_name);
            struct stat st;
            if (stat(full, &st) == 0 && S_ISDIR(st.st_mode))
                snprintf(lines[n], sizeof lines[n], "  %s/", e->d_name);
            else {
                char sz[24];
                fmt_size(stat(full, &st) == 0 ? (long)st.st_size : 0, sz, sizeof sz);
                snprintf(lines[n], sizeof lines[n], "  %s  %s", e->d_name, sz);
            }
            is_hdr[n] = 0; n++; cnt++;
        }
        closedir(dp);
        if (cnt == 0 && n < 256) {
            snprintf(lines[n], sizeof lines[n], "  (%s)", T("empty", "pusty"));
            is_hdr[n] = 0; n++;
        }
    }
    a->folder_count = n;
    if (a->folder_sel >= n) a->folder_sel = n > 0 ? n - 1 : 0;
    if (a->folder_sel < 0) a->folder_sel = 0;

    int y = gz_font_line_h(sc) + 6;
    int avail = c->h - (gz_font_line_h(sc) + 6) - y;
    int vis = rh > 0 ? avail / rh : 1;
    if (vis < 1) vis = 1;
    int first = a->folder_sel < vis ? 0 : a->folder_sel - vis + 1;
    for (int i = first; i < n; i++) {
        int ry = y + (i - first) * rh;
        if (ry + rh > c->h - (gz_font_line_h(sc) + 6)) break;
        if (i == a->folder_sel) {
            gz_fill_rect(c, 0, ry, c->w, rh - 1, C_SEL);
            gz_vline(c, 0, ry, rh - 1, C_ACC);
        }
        int col = is_hdr[i] ? C_ACC : (i == a->folder_sel ? C_FG : C_DIM);
        gz_draw_text_clip(c, 4, ry + 3, c->w - 8, lines[i], col, sc);
    }
}

/* ---------------- EMU INFO (menu emulatora: lokalizacja / config) ------ */

static void draw_emu_info(gz_app *a) {
    gz_canvas *c = a->canvas;
    int sc = font_scale(a);
    int rh = row_h(a);
    size_t n = gz_backend_count();
    gz_backend *b = a->emul_sel >= 0 && (size_t)a->emul_sel < n
                        ? gz_backend_at((size_t)a->emul_sel) : NULL;
    draw_statusbar(a, b ? b->name : T("Emulator", "Emulator"),
                   T("Enter=Do  F5=Refresh  Esc=Back",
                     "Enter=Wykonaj  F5=Odśwież  Esc=Wstecz"));
    if (!b) return;

    int y = gz_font_line_h(sc) + 6;
    int bottom = c->h - (gz_font_line_h(sc) + 6);
    char line[400];
    int max_info = bottom - 3 * rh - 2;   /* rezerwa na menu akcji */

    snprintf(line, sizeof line, "%s: %s", T("Status", "Status"),
             b->available ? "OK" : T("MISSING", "BRAK"));
    gz_draw_text_clip(c, 4, y, c->w - 8, line, b->available ? C_OK : C_WARN, sc);
    y += rh;
    if (b->available && b->exe) {
        snprintf(line, sizeof line, "%s: %s", T("Path", "Ścieżka"), b->resolved);
        if (y + rh <= max_info) { gz_draw_text_clip(c, 4, y, c->w - 8, line, C_FG, sc); y += rh; }
        if (b->version[0] && y + rh <= max_info) {
            snprintf(line, sizeof line, "%s: %s", T("Version", "Wersja"), b->version);
            gz_draw_text_clip(c, 4, y, c->w - 8, line, C_DIM, sc); y += rh;
        }
    } else if (!b->exe) {
        snprintf(line, sizeof line, "%s", T("(binary from game file)",
                                            "(binarka z pliku gry)"));
        if (y + rh <= max_info) { gz_draw_text_clip(c, 4, y, c->w - 8, line, C_DIM, sc); y += rh; }
    } else {
        snprintf(line, sizeof line, T("Install: apt install %s",
                                      "Instalacja: apt install %s"),
                 b->apt_pkg ? b->apt_pkg : b->exe);
        if (y + rh <= max_info) { gz_draw_text_clip(c, 4, y, c->w - 8, line, C_WARN, sc); y += rh; }
    }
    if (b->notes && y + rh <= max_info) {
        snprintf(line, sizeof line, "%s", b->notes);
        gz_draw_text_clip(c, 4, y, c->w - 8, line, C_DIM, sc); y += rh;
    }
    if (b->platforms && y + rh <= max_info) {
        char pl[200]; pl[0] = 0;
        for (int i = 0; b->platforms[i]; i++) {
            if (i) strncat(pl, ", ", sizeof pl - strlen(pl) - 1);
            strncat(pl, b->platforms[i], sizeof pl - strlen(pl) - 1);
        }
        snprintf(line, sizeof line, "%s: %s", T("Platforms", "Platformy"), pl);
        gz_draw_text_clip(c, 4, y, c->w - 8, line, C_DIM, sc); y += rh;
    }

    /* menu akcji — żądanie: Enter przenosi do lokalizacji emulatora
     * (przeglądanie plików/configu) + edycja configu */
    if (a->emu_info_sel < 0 || a->emu_info_sel > 2) a->emu_info_sel = 0;
    const char *acts[3] = {
        T("Open location (file browser)", "Otwórz lokalizację (przeglądarka)"),
        T("Edit config (text editor)", "Edytuj config (edytor tekstu)"),
        T("Refresh detection", "Odśwież detekcję"),
    };
    int my = bottom - 3 * rh;
    if (my < y + 2) my = y + 2;
    for (int i = 0; i < 3; i++) {
        int ry = my + i * rh;
        if (ry + rh > bottom) break;
        if (i == a->emu_info_sel) {
            gz_fill_rect(c, 0, ry, c->w, rh - 1, C_SEL);
            gz_vline(c, 0, ry, rh - 1, C_ACC);
        }
        gz_draw_text_clip(c, 10, ry + 3, c->w - 16, acts[i],
                          i == a->emu_info_sel ? C_FG : C_DIM, sc);
    }
}

/* ---------------- BROWSER (przeglądarka plików) ---------------- */

typedef struct { char name[200]; int is_dir; long size; } br_entry;

static int br_cmp(const void *pa, const void *pb) {
    const br_entry *x = pa, *y = pb;
    if (x->is_dir != y->is_dir) return y->is_dir - x->is_dir;  /* katalogi pierwsze */
    return strcmp(x->name, y->name);
}

/* Lista katalogu: ".." + katalogi + pliki (posortowane). Zwraca liczbę. */
static int browse_list(const char *dir, br_entry *out, int max) {
    int n = 0;
    if (n < max) {
        snprintf(out[n].name, sizeof out[n].name, "..");
        out[n].is_dir = 1;
        out[n].size = 0;
        n++;
    }
    DIR *d = opendir(dir);
    if (!d) return n;
    struct dirent *e;
    while ((e = readdir(d)) && n < max) {
        if (e->d_name[0] == '.') continue;
        char full[900];
        snprintf(full, sizeof full, "%s/%s", dir, e->d_name);
        struct stat st;
        if (stat(full, &st) != 0) continue;
        snprintf(out[n].name, sizeof out[n].name, "%s", e->d_name);
        out[n].is_dir = S_ISDIR(st.st_mode) ? 1 : 0;
        out[n].size = S_ISDIR(st.st_mode) ? 0 : (long)st.st_size;
        n++;
    }
    closedir(d);
    qsort(out + 1, (size_t)(n - 1), sizeof *out, br_cmp);
    return n;
}

/* Czy plik nadaje się do edytora tekstu (rozszerzenie + rozmiar)? */
static int file_is_editable(const char *name, long size) {
    if (size < 0 || size > 256 * 1024) return 0;
    static const char *const ext[] = {
        ".cfg", ".conf", ".ini", ".json", ".txt", ".md", ".sh", ".log", ".yml", ".yaml", NULL };
    for (int i = 0; ext[i]; i++)
        if (gz_ends_with_ci(name, ext[i])) return 1;
    return 0;
}

static void browser_open(gz_app *a, const char *dir, const char *title,
                         gz_screen ret) {
    snprintf(a->browse_dir, sizeof a->browse_dir, "%s", dir);
    snprintf(a->browse_title, sizeof a->browse_title, "%s", title ? title : "");
    a->browse_sel = 0;
    a->browse_return = ret;
    a->screen = SCR_BROWSER;
    a->need_redraw = 1;
}

#define BR_MAX 128
static br_entry g_br[BR_MAX];

static void draw_browser(gz_app *a) {
    gz_canvas *c = a->canvas;
    int sc = font_scale(a);
    int rh = row_h(a);
    char title[96];
    {
        /* tytuł: nazwa kontekstu + basename katalogu (pełna ścieżka
         * nie mieściła się i nakładała na status po prawej) */
        const char *base = strrchr(a->browse_dir, '/');
        base = (base && base[1]) ? base + 1 : a->browse_dir;
        snprintf(title, sizeof title, "%s%s%s",
                 a->browse_title[0] ? a->browse_title : T("Files", "Pliki"),
                 a->browse_title[0] ? " " : "", base);
    }
    draw_statusbar(a, title,
                   T("Enter=Open  Esc=Back", "Enter=Otwórz  Esc=Wstecz"));
    int n = browse_list(a->browse_dir, g_br, BR_MAX);
    a->browse_count = n;
    if (a->browse_sel >= n) a->browse_sel = n > 0 ? n - 1 : 0;
    if (a->browse_sel < 0) a->browse_sel = 0;

    int y = gz_font_line_h(sc) + 6;
    int bottom = c->h - (gz_font_line_h(sc) + 6);
    int vis = (bottom - y) / rh;
    if (vis < 1) vis = 1;
    int first = a->browse_sel < vis ? 0 : a->browse_sel - vis + 1;
    if (n <= 1) {
        gz_draw_text_clip(c, 8, y + 3, c->w - 16,
                          T("(empty or unreadable folder)", "(pusty lub nieczytelny folder)"),
                          C_DIM, sc);
        return;
    }
    for (int i = first; i < n; i++) {
        int ry = y + (i - first) * rh;
        if (ry + rh > bottom) break;
        if (i == a->browse_sel) {
            gz_fill_rect(c, 0, ry, c->w, rh - 1, C_SEL);
            gz_vline(c, 0, ry, rh - 1, C_ACC);
        }
        char line[280];
        if (g_br[i].is_dir)
            snprintf(line, sizeof line, "%s%s", g_br[i].name,
                     strcmp(g_br[i].name, "..") == 0 ? "" : "/");
        else {
            char sz[24];
            fmt_size(g_br[i].size, sz, sizeof sz);
            snprintf(line, sizeof line, "%s  %s", g_br[i].name, sz);
        }
        int col = i == a->browse_sel ? C_FG : (g_br[i].is_dir ? C_ACC : C_DIM);
        gz_draw_text_clip(c, 10, ry + 3, c->w - 16, line, col, sc);
    }
}

/* ---------------- TEXT EDITOR (prosty edytor configów) ---------------- */

#define ED_MAX (64 * 1024)

static void editor_open(gz_app *a, const char *path, gz_screen ret) {
    free(a->ed_buf);
    a->ed_buf = calloc(1, ED_MAX);
    a->ed_len = 0;
    a->ed_cur = 0;
    a->ed_scroll_line = 0;
    a->ed_modified = 0;
    snprintf(a->ed_path, sizeof a->ed_path, "%s", path);
    a->ed_return = ret;
    char *text = NULL;
    if (a->ed_buf && gz_read_file(path, &text, NULL) == 0 && text) {
        size_t n = strlen(text);
        if (n > ED_MAX - 1) n = ED_MAX - 1;
        memcpy(a->ed_buf, text, n);
        a->ed_len = (int)n;
        free(text);
    }
    a->screen = SCR_TEXTEDIT;
    a->need_redraw = 1;
}

/* kursor → (linia, kolumna) */
static void ed_cursor_lc(const gz_app *a, int *line, int *col) {
    int l = 0, ccol = 0;
    for (int i = 0; i < a->ed_cur && i < a->ed_len; i++) {
        if (a->ed_buf[i] == '\n') { l++; ccol = 0; }
        else ccol++;
    }
    *line = l;
    *col = ccol;
}

/* offset początku linii o numerze `line` */
static int ed_line_start(const gz_app *a, int line) {
    int l = 0;
    if (line <= 0) return 0;
    for (int i = 0; i < a->ed_len; i++)
        if (a->ed_buf[i] == '\n' && ++l == line) return i + 1;
    return a->ed_len;
}

static int ed_line_count(const gz_app *a) {
    int l = 1;
    for (int i = 0; i < a->ed_len; i++)
        if (a->ed_buf[i] == '\n') l++;
    return l;
}

static void ed_clamp(gz_app *a) {
    if (a->ed_cur < 0) a->ed_cur = 0;
    if (a->ed_cur > a->ed_len) a->ed_cur = a->ed_len;
}

static void ed_insert(gz_app *a, char ch) {
    if (!a->ed_buf || a->ed_len + 1 >= ED_MAX) return;
    memmove(a->ed_buf + a->ed_cur + 1, a->ed_buf + a->ed_cur,
            (size_t)(a->ed_len - a->ed_cur + 1));
    a->ed_buf[a->ed_cur] = ch;
    a->ed_len++;
    a->ed_cur++;
    a->ed_modified = 1;
}

static void ed_backspace(gz_app *a) {
    if (!a->ed_buf || a->ed_cur <= 0) return;
    memmove(a->ed_buf + a->ed_cur - 1, a->ed_buf + a->ed_cur,
            (size_t)(a->ed_len - a->ed_cur + 1));
    a->ed_len--;
    a->ed_cur--;
    a->ed_modified = 1;
}

static void ed_move_line(gz_app *a, int dir) {
    int line, col;
    ed_cursor_lc(a, &line, &col);
    int nl = line + dir;
    if (nl < 0) nl = 0;
    int total = ed_line_count(a);
    if (nl >= total) nl = total - 1;
    int start = ed_line_start(a, nl);
    int i = start;
    while (i < a->ed_len && a->ed_buf[i] != '\n' && i - start < col) i++;
    a->ed_cur = i;
}

static int ed_save(gz_app *a) {
    if (!a->ed_buf || !a->ed_path[0]) return -1;
    int rc = gz_write_file(a->ed_path, a->ed_buf, (size_t)a->ed_len);
    if (rc == 0) a->ed_modified = 0;
    return rc;
}

static void draw_textedit(gz_app *a) {
    gz_canvas *c = a->canvas;
    int sc = font_scale(a);
    int rh = row_h(a);
    const char *base = strrchr(a->ed_path, '/');
    base = base ? base + 1 : a->ed_path;
    char title[96];
    snprintf(title, sizeof title, "%s%s", base, a->ed_modified ? " *" : "");
    draw_statusbar(a, title,
                   T("F2=Save  Esc=Exit  Enter=Newline",
                     "F2=Zapisz  Esc=Wyjdź  Enter=Nowa linia"));

    if (!a->ed_buf) {
        gz_draw_text(c, 8, gz_font_line_h(sc) + 8,
                     T("Editor error.", "Błąd edytora."), C_WARN, sc);
        return;
    }
    int y = gz_font_line_h(sc) + 6;
    int bottom = c->h - (gz_font_line_h(sc) + 6);
    int vis = (bottom - y) / rh;
    if (vis < 1) vis = 1;

    int cline, ccol;
    ed_cursor_lc(a, &cline, &ccol);
    if (cline < a->ed_scroll_line) a->ed_scroll_line = cline;
    if (cline >= a->ed_scroll_line + vis) a->ed_scroll_line = cline - vis + 1;
    if (a->ed_scroll_line < 0) a->ed_scroll_line = 0;

    int max_cols = (c->w - 8) / (GZ_FONT_W * sc);
    int hscroll = 0;
    if (ccol > max_cols - 2) hscroll = ccol - (max_cols - 2);

    int total = ed_line_count(a);
    for (int li = a->ed_scroll_line; li < total; li++) {
        int ry = y + (li - a->ed_scroll_line) * rh;
        if (ry + rh > bottom) break;
        int start = ed_line_start(a, li);
        int end = start;
        while (end < a->ed_len && a->ed_buf[end] != '\n') end++;
        /* widoczny fragment linii z przewinięciem poziomym */
        int llen = end - start;
        char linebuf[256];
        int take = llen - hscroll;
        if (take < 0) take = 0;
        if (take > (int)sizeof linebuf - 1) take = (int)sizeof linebuf - 1;
        memcpy(linebuf, a->ed_buf + start + (hscroll < llen ? hscroll : llen),
               (size_t)take);
        linebuf[take] = 0;
        int is_cur = (li == cline);
        gz_draw_text(c, 4, ry + 3, linebuf, is_cur ? C_FG : C_DIM, sc);
        if (is_cur) {
            int curx = 4 + (ccol - hscroll) * GZ_FONT_W * sc;
            if (curx >= 0 && curx < c->w - GZ_FONT_W * sc)
                gz_fill_rect(c, curx, ry + 3 + gz_font_line_h(sc) - 2 * sc,
                             GZ_FONT_W * sc, 2 * sc, C_ACC);
        }
    }
}

/* ---------------- SPLASH (Fala 4) ---------------- */

static void draw_splash(gz_app *a) {
    gz_canvas *c = a->canvas;
    int sc = font_scale(a);
    int th = gz_font_line_h(sc);
    gz_fill_rect(c, 0, 0, c->w, c->h, C_BG);

    /* ramka logo + linie akcentu (ulepszony ekran startowy) */
    int bw = c->w - 24, bh = c->h - 24;
    gz_draw_rect(c, 12, 12, bw, bh, C_SEL);
    gz_hline(c, 12, 12, bw / 3, C_ACC);
    gz_hline(c, 12 + bw - bw / 3, 12 + bh - 1, bw / 3, C_ACC);

    int y = c->h / 5;
    const char *title = "GameHub Zero";
    gz_draw_text(c, (c->w - gz_text_width(title, sc)) / 2, y, title, C_ACC, sc);
    y += th + 4;
    char ver[96];
    gz_lib_stats st;
    memset(&st, 0, sizeof st);
    if (a->lib) gz_library_stats(a->lib, &st);
    {
        char cnt[48];
        gz_i18n_games(cnt, sizeof cnt, (size_t)st.total);
        snprintf(ver, sizeof ver, "v%s  ·  %s", GZ_VERSION, cnt);
    }
    gz_draw_text(c, (c->w - gz_text_width(ver, sc)) / 2, y, ver, C_FG, sc);
    y += th + 6;
    const char *sub = T("Retro games on Gh0stOS", "Gry retro na Gh0stOS");
    gz_draw_text(c, (c->w - gz_text_width(sub, sc)) / 2, y, sub, C_DIM, sc);
    y += th + 8;
    const char *hint = T("Any key = start", "Dowolny klawisz = start");
    gz_draw_text(c, (c->w - gz_text_width(hint, sc)) / 2, y, hint, C_DIM, sc);
    /* animowany pasek postępu (TTL splasha) */
    int total = 1;
    int ms = gz_config_int(&a->cfg, "ui.splash_ms", 900);
    total = (ms + 999) / 1000;
    if (total < 1) total = 1;
    int done = total - a->splash_ttl_s;
    if (done < 0) done = 0;
    if (done > total) done = total;
    int pw = (bw - 40) * done / total;
    if (pw > 0)
        gz_fill_rect(c, 20, c->h - 22, pw, 3, C_ACC);
}

/* ---------------- PATHS (Fala 3: gdzie żyją pliki gry) ---------------- */

static void draw_paths(gz_app *a) {
    gz_canvas *c = a->canvas;
    int sc = font_scale(a);
    int rh = row_h(a);
    const gz_game *g = detail_game(a);
    draw_statusbar(a, T("Paths", "Ścieżki"), T("Esc=Back", "Esc=Wstecz"));
    if (!g) {
        gz_draw_text(c, 10, 30, T("Game not found.", "Nie znaleziono gry."), C_DIM, sc);
        return;
    }
    char gdir[512], saves[640], states[640], cfg[640];
    gz_game_dir(g->path, gdir, sizeof gdir);
    gz_game_data_dir(0, g->path, g->platform, g->name, saves, sizeof saves);
    gz_game_data_dir(1, g->path, g->platform, g->name, states, sizeof states);
    snprintf(cfg, sizeof cfg, "%s/config", gdir);

    int per_s = !strncmp(saves, gdir, strlen(gdir));
    int per_t = !strncmp(states, gdir, strlen(gdir));
    struct stat st;
    int cfg_exists = stat(cfg, &st) == 0;

    int y = gz_font_line_h(sc) + 6;
    char line[400];
    snprintf(line, sizeof line, T("File: %s", "Plik: %s"), g->path);
    gz_draw_text_clip(c, 4, y, c->w - 8, line, C_DIM, sc); y += rh;
    snprintf(line, sizeof line, T("Game folder: %s", "Katalog gry: %s"), gdir);
    gz_draw_text_clip(c, 4, y, c->w - 8, line, C_FG, sc); y += rh;
    /* marker PRZED ścieżką — przy długich ścieżkach nie ucieka za krawędź */
    snprintf(line, sizeof line, T("Saves [%s]: %s", "Zapisy [%s]: %s"),
             per_s ? T("new", "nowe") : T("legacy", "legacy"), saves);
    gz_draw_text_clip(c, 4, y, c->w - 8, line, C_DIM, sc); y += rh;
    snprintf(line, sizeof line, T("States [%s]: %s", "Stany [%s]: %s"),
             per_t ? T("new", "nowe") : T("legacy", "legacy"), states);
    gz_draw_text_clip(c, 4, y, c->w - 8, line, C_DIM, sc); y += rh;
    snprintf(line, sizeof line, cfg_exists
                 ? T("Config: %s", "Konfig: %s")
                 : T("Config: %s (not yet)", "Konfig: %s (jeszcze nie)"), cfg);
    gz_draw_text_clip(c, 4, y, c->w - 8, line, C_DIM, sc); y += rh;
    gz_draw_text_clip(c, 4, y + 2, c->w - 8,
                      T("Saves/States/Config live next to the game.",
                        "Zapisy/Stany/Konfig żyją przy grze."),
                      C_WARN, sc);
}

/* ---------------- SESSION (gra uruchomiona) ---------------- */

static void draw_session(gz_app *a) {
    gz_canvas *c = a->canvas;
    int sc = font_scale(a);
    int rh = row_h(a);
    draw_statusbar(a, T("Running", "W toku"), T("Esc=Stop game (2x)  Enter=Cancel", "Esc=Zakończ grę (2x)  Enter=Anuluj"));

    int y = gz_font_line_h(sc) + 8;
    gz_draw_text_clip(c, 6, y, c->w - 12, a->session_game, C_ACC, sc);
    y += rh + 2;

    time_t now = time(NULL);
    long elapsed = a->session_start_s ? (long)(now - a->session_start_s) : 0;
    char l1[128];
    snprintf(l1, sizeof l1, T("Time: %ld:%02ld", "Czas: %ld:%02ld"), elapsed / 60, elapsed % 60);
    gz_draw_text(c, 6, y, l1, C_FG, sc);
    y += rh;

    const gz_perf_sample *ps = gz_perf_cached();
    char l2[128];
    snprintf(l2, sizeof l2, T("RAM free: %ld MB   CPU: %.0f%%", "RAM wolne: %ld MB   CPU: %.0f%%"),
             ps->mem_avail_kb / 1024, ps->cpu_percent);
    gz_draw_text_clip(c, 6, y, c->w - 12, l2, C_DIM, sc);
    y += rh;
    if (a->session_proc.alive) {
        snprintf(l2, sizeof l2,
                 T("Emulator: CPU %.0f%%  RSS %ld MB (peak %ld MB)",
                   "Emulator: CPU %.0f%%  RSS %ld MB (szczyt %ld MB)"),
                 a->session_proc.cpu_pct,
                 a->session_proc.rss_kb / 1024,
                 a->session_proc.peak_kb / 1024);
        gz_draw_text_clip(c, 6, y, c->w - 12, l2, C_DIM, sc);
        y += rh;
    }
    snprintf(l2, sizeof l2, T("Screen: %s", "Ekran: %s"), gz_display_state_name(&a->disp));
    gz_draw_text(c, 6, y, l2, a->disp.hdmi_connected ? C_OK : C_DIM, sc);
    y += rh * 2;

    if (a->confirm_stop) {
        gz_fill_rect(c, 6, y, c->w - 12, rh + 6, C_SEL);
        gz_draw_text_clip(c, 10, y + 3, c->w - 20,
                          T("Esc again = quit game", "Esc jeszcze raz = koniec gry"), C_WARN, sc);
    } else if (a->status_ttl_s > 0 && a->status[0]) {
        gz_draw_text_clip(c, 6, y, c->w - 12, a->status, C_WARN, sc);
    }
}

/* ---------------- EMULATORS ---------------- */

static void draw_emulators(gz_app *a) {
    gz_canvas *c = a->canvas;
    int sc = font_scale(a);
    int rh = row_h(a);
    draw_statusbar(a, T("Emulators", "Emulatory"),
                   T("Enter=Location/config  F5=Refresh  Esc=Back",
                     "Enter=Lokalizacja/config  F5=Odśwież  Esc=Wstecz"));

    size_t n = gz_backend_count();
    int top = gz_font_line_h(sc) + 6;
    int visible = (c->h - top - (gz_font_line_h(sc) + 8)) / (rh + 4);
    if (visible < 1) visible = 1;
    int scroll = a->emul_sel >= visible ? a->emul_sel - visible + 1 : 0;

    for (int i = 0; i < visible; i++) {
        int idx = scroll + i;
        if (idx >= (int)n) break;
        gz_backend *b = gz_backend_at((size_t)idx);
        int y = top + i * (rh + 4);
        if (idx == a->emul_sel) {
            gz_fill_rect(c, 0, y, c->w, rh + 3, C_SEL);
            gz_vline(c, 0, y, rh + 3, C_ACC);
        }
        char l1[140];
        snprintf(l1, sizeof l1, "%s — %s", b->name, b->available ? "OK" : T("MISSING", "BRAK"));
        gz_draw_text_clip(c, 8, y + 1, c->w - 16, l1,
                          b->available ? C_OK : C_WARN, sc);
        char l2[160];
        if (b->available)
            snprintf(l2, sizeof l2, "%s %s", b->resolved,
                     b->version[0] ? b->version : "");
        else if (!b->exe)
            /* backend natywny (linux): nie instaluje się go z apt */
            snprintf(l2, sizeof l2, "%s", T("(binary from game file)", "(binarka z pliku gry)"));
        else if (b->custom)
            /* własny backend z JSON: nie ma go w apt */
            snprintf(l2, sizeof l2, T("MISSING (not found: %s)", "BRAK (nie znaleziono: %s)"), b->exe);
        else
            snprintf(l2, sizeof l2, T("Install: apt install %s", "Instalacja: apt install %s"),
                     b->apt_pkg ? b->apt_pkg : b->exe);
        gz_draw_text_clip(c, 8, y + 1 + gz_font_line_h(sc) + 2, c->w - 16, l2, C_DIM, sc);
    }
}

/* ---------------- CONTROLLERS / INPUT ---------------- */

static void draw_inputs(gz_app *a) {
    gz_canvas *c = a->canvas;
    int sc = font_scale(a);
    int rh = row_h(a);
    draw_statusbar(a, T("Controllers", "Kontrolery"),
                   T("Up/Down=Pad  Enter=On/Off  F4=Keymap  Esc=Back",
                     "↑↓=Pad  Enter=On/Off  F4=Keymap  Esc=Wstecz"));

    int y = gz_font_line_h(sc) + 6;
    gz_draw_text_clip(c, 6, y, c->w - 12,
                      a->input.fd >= 0 ? a->input.devname : T("No evdev keyboard", "Brak klawiatury evdev"),
                      a->input.fd >= 0 ? C_OK : C_WARN, sc);
    y += rh;
    char l[160];
    if (a->input.fd >= 0) {
        snprintf(l, sizeof l, T("Device: %s", "Urządzenie: %s"), a->input.devpath);
        gz_draw_text_clip(c, 6, y, c->w - 12, l, C_DIM, sc);
    } else {
        snprintf(l, sizeof l, "%s", T("Device: (simulation --sim / stdin)", "Urządzenie: (symulacja --sim / stdin)"));
        gz_draw_text_clip(c, 6, y, c->w - 12, l, C_DIM, sc);
    }
    y += rh + 4;
    if (a->input.last_key >= 0) {
        snprintf(l, sizeof l, T("Last key: %d (5s in title)", "Ostatni klawisz: %d (w tytule 5s)"),
                 a->input.last_key);
        gz_draw_text_clip(c, 6, y, c->w - 12, l, C_OK, sc);
        y += rh;
    }

    gz_draw_text(c, 6, y, T("Detected inputs:", "Wykryte wejścia:"), C_FG, sc);
    y += rh;
    if (a->input.ndev == 0) {
        gz_draw_text(c, 10, y, T("(none)", "(brak)"), C_DIM, sc);
        y += rh;
    }
    for (int i = 0; i < a->input.ndev && y < c->h - 2 * rh; i++) {
        snprintf(l, sizeof l, "- %s", a->input.devices[i][1]);
        gz_draw_text_clip(c, 10, y, c->w - 20, l, C_DIM, sc);
        y += rh;
        snprintf(l, sizeof l, "  %s", a->input.devices[i][0]);
        gz_draw_text_clip(c, 10, y, c->w - 20, l, C_DIM, sc);
        y += rh;
    }
    /* pady (Fala 5): do4 szt., Enter = włącz/wyłącz */
    y += 4;
    snprintf(l, sizeof l, T("Pads: %d (max %d)", "Pady: %d (maks %d)"),
             a->input.npad, GZ_MAX_PADS);
    gz_draw_text(c, 6, y, l, C_FG, sc);
    y += rh;
    if (a->input.npad == 0) {
        gz_draw_text_clip(c, 10, y, c->w - 20,
                          T("(none — plug USB/BT pad)", "(brak — podłącz pad USB/BT)"),
                          C_DIM, sc);
        y += rh;
    }
    if (a->pad_sel >= a->input.npad) a->pad_sel = a->input.npad > 0 ? a->input.npad - 1 : 0;
    for (int i = 0; i < a->input.npad && y + 2 * rh < c->h; i++) {
        int on = a->input.pads[i].enabled;
        snprintf(l, sizeof l, "- %s [%s]", a->input.pads[i].devname,
                 on ? "ON" : "OFF");
        gz_draw_text_clip(c, 10, y, c->w - 20, l,
                          i == a->pad_sel ? (on ? C_OK : C_WARN) : C_DIM, sc);
        y += rh;
        if (i == a->pad_sel) {
            snprintf(l, sizeof l, "  %s", a->input.pads[i].devpath);
            gz_draw_text_clip(c, 10, y, c->w - 20, l, C_DIM, sc);
            y += rh;
        }
    }
    if (y + rh < c->h - (gz_font_line_h(sc) + 6)) {
        gz_draw_text_clip(c, 6, y, c->w - 12,
                          T("Pad: A=Enter B=Esc Start=Menu X=F2 (fav)",
                            "Pad: A=Enter B=Esc Start=Menu X=F2 (ulubione)"),
                          C_DIM, sc);
        y += rh;
        gz_draw_text_clip(c, 6, y, c->w - 12,
                          T("→/F2 = pad settings (button map)",
                            "→/F2 = ustawienia pada (mapa przycisków)"),
                          C_ACC, sc);
        y += rh;
        gz_draw_text_clip(c, 6, y, c->w - 12,
                          T("Keymap: ~/Games/Config/keymap.json", "Mapowanie: ~/Games/Config/keymap.json"), C_DIM, sc);
    }
}

/* ---------------- PAD CONFIG (ustawienia kontrolera) ---------------- */

/* Lista akcji do cyklowania w mapowaniu przycisków pada. */
static const int PAD_ACT_LIST[] = {
    GZ_ACT_NONE, GZ_ACT_UP, GZ_ACT_DOWN, GZ_ACT_LEFT, GZ_ACT_RIGHT,
    GZ_ACT_ENTER, GZ_ACT_BACK, GZ_ACT_MENU,
    GZ_ACT_F1, GZ_ACT_F2, GZ_ACT_F3, GZ_ACT_F4, GZ_ACT_F5, GZ_ACT_F6,
    GZ_ACT_F7, GZ_ACT_F8, GZ_ACT_F9, GZ_ACT_F10, GZ_ACT_F11, GZ_ACT_F12
};
#define PAD_ACT_COUNT ((int)(sizeof PAD_ACT_LIST / sizeof PAD_ACT_LIST[0]))

/* Zastosuj mapy pada z configu: globalna (input.pad_map) + per-urządzenie
 * (input.pad_map.<nazwa>) — wołane przy starcie i po hotplug. */
static void apply_pad_maps(gz_app *a) {
    int act[GZ_PAD_BTNS];
    const char *def = gz_config_str(&a->cfg, "input.pad_map", "default");
    if (def && strcmp(def, "default") != 0 && gz_padmap_parse(def, act) > 0)
        gz_input_set_pad_map(&a->input, -1, act);
    for (int p = 0; p < a->input.npad; p++) {
        char key[192];
        gz_padmap_key(a->input.pads[p].devname, key, sizeof key);
        const char *s = gz_config_str(&a->cfg, key, NULL);
        if (s && *s && gz_padmap_parse(s, act) > 0)
            gz_input_set_pad_map(&a->input, p, act);
    }
}

static void draw_padcfg(gz_app *a) {
    gz_canvas *c = a->canvas;
    int sc = font_scale(a);
    int rh = row_h(a);
    int pad = a->padcfg_pad;
    int have_pad = pad >= 0 && pad < a->input.npad;
    char title[96];
    if (have_pad)
        snprintf(title, sizeof title, T("Pad: %s", "Pad: %s"),
                 a->input.pads[pad].devname);
    else
        snprintf(title, sizeof title, "%s", T("Default pad map", "Domyślna mapa pada"));
    draw_statusbar(a, title,
                   T("Enter/←→=Change  Esc=Back", "Enter/←→=Zmień  Esc=Wstecz"));

    int y = gz_font_line_h(sc) + 6;
    int bottom = c->h - (gz_font_line_h(sc) + 6);
    int row = 0;
    char line[160];

    int act[GZ_PAD_BTNS];
    gz_input_get_pad_map(&a->input, have_pad ? pad : -1, act);

    if (have_pad) {
        snprintf(line, sizeof line, "%s: %s", T("Enabled", "Włączony"),
                 a->input.pads[pad].enabled ? "ON" : "OFF");
        if (a->padcfg_sel == 0) {
            gz_fill_rect(c, 0, y, c->w, rh - 1, C_SEL);
            gz_vline(c, 0, y, rh - 1, C_ACC);
        }
        gz_draw_text_clip(c, 10, y + 3, c->w - 16, line,
                          a->padcfg_sel == 0 ? C_FG : C_DIM, sc);
        y += rh;
        row = 1;
    }
    for (int i = 0; i < GZ_PAD_BTNS; i++, row++) {
        if (y + rh > bottom) break;
        if (a->padcfg_sel == row) {
            gz_fill_rect(c, 0, y, c->w, rh - 1, C_SEL);
            gz_vline(c, 0, y, rh - 1, C_ACC);
        }
        snprintf(line, sizeof line, "%-7s → %s",
                 gz_pad_slot_name(i), gz_pad_action_label(act[i]));
        /* nazwa slotu wielką literą */
        if (line[0] >= 'a' && line[0] <= 'z') line[0] = (char)(line[0] - 32);
        gz_draw_text_clip(c, 10, y + 3, c->w - 16, line,
                          a->padcfg_sel == row ? C_FG : C_DIM, sc);
        y += rh;
    }
    if (y + rh <= bottom) {
        if (a->padcfg_sel == row) {
            gz_fill_rect(c, 0, y, c->w, rh - 1, C_SEL);
            gz_vline(c, 0, y, rh - 1, C_ACC);
        }
        gz_draw_text_clip(c, 10, y + 3, c->w - 16,
                          T("Reset to default map", "Przywróć domyślną mapę"),
                          a->padcfg_sel == row ? C_FG : C_DIM, sc);
    }
}

/* ---------------- DISPLAY ---------------- */

static const char *const LOSS_POLICIES[] = { "ask", "keep", "relaunch", NULL };
static const char *const DISPLAY_MODES[] = { "auto", "panel", "hdmi", NULL };
static const char *const SCALES[] = { "integer", "fit", NULL };
static const char *const ASPECTS[] = { "correct", "stretch", NULL };
#define DISP_ROWS 7

static void draw_display(gz_app *a) {
    gz_canvas *c = a->canvas;
    int sc = font_scale(a);
    int rh = row_h(a);
    draw_statusbar(a, T("Display", "Wyświetlacz"), T("Enter/←→=Change  Esc=Back", "Enter/←→=Zmień  Esc=Wstecz"));

    int y = gz_font_line_h(sc) + 6;
    char l[160];
    snprintf(l, sizeof l, T("State: %s", "Stan: %s"), gz_display_state_name(&a->disp));
    gz_draw_text(c, 6, y, l, a->disp.hdmi_connected ? C_OK : C_DIM, sc);
    y += rh;
    if (a->disp.nconn > 0) {
        snprintf(l, sizeof l, "Connector: %s", a->disp.connectors[0]);
        gz_draw_text_clip(c, 6, y, c->w - 12, l, C_DIM, sc);
    } else {
        snprintf(l, sizeof l, "Connector: —");
        gz_draw_text_clip(c, 6, y, c->w - 12, l, C_DIM, sc);
    }
    y += rh;

    gz_display_refresh_modes(&a->disp);   /* sysfs: tryby podłączonego wyjścia */
    const char *mode = gz_config_str(&a->cfg, "display.mode", "auto");
    const char *res = gz_config_str(&a->cfg, "display.resolution", "auto");
    const char *loss = gz_config_str(&a->cfg, "display.hdmi_loss_policy", "ask");
    const char *scale = gz_config_str(&a->cfg, "display.scale", "integer");
    const char *aspect = gz_config_str(&a->cfg, "display.aspect", "correct");

    char rows[DISP_ROWS][80];
    snprintf(rows[0], sizeof rows[0], T("Mode: %s", "Tryb: %s"), mode);
    snprintf(rows[1], sizeof rows[1], T("Resolution: %s", "Rozdzielczość: %s"), res);
    snprintf(rows[2], sizeof rows[2], T("HDMI policy: %s", "Polityka HDMI: %s"), loss);
    snprintf(rows[3], sizeof rows[3], T("Scaling: %s", "Skalowanie: %s"), scale);
    snprintf(rows[4], sizeof rows[4], T("Aspect: %s", "Proporcje: %s"), aspect);
    snprintf(rows[5], sizeof rows[5], T("Output: %s %dx%d", "Wyjście: %s %dx%d"),
             a->disp.on_external ? "HDMI" : "Panel",
             gz_display_w(&a->disp), gz_display_h(&a->disp));
    {
        int tv = gz_config_int(&a->cfg, "display.tv_game", 1);
        snprintf(rows[6], sizeof rows[6], T("Game on TV: %s", "Gra na TV: %s"),
                 tv == 0 ? T("off", "wyłącz") : (tv == 1 ? "Monitor 1" : "Monitor 2"));
    }

    for (int i = 0; i < DISP_ROWS; i++) {
        int ry = y + i * rh;
        if (ry + rh > c->h - (gz_font_line_h(sc) + 6)) break;
        if (i == a->disp_sel) {
            gz_fill_rect(c, 0, ry, c->w, rh - 1, C_SEL);
            gz_vline(c, 0, ry, rh - 1, C_ACC);
        }
        gz_draw_text_clip(c, 10, ry + 3, c->w - 16, rows[i],
                          i == a->disp_sel ? C_FG : C_DIM, sc);
    }
}

/* ---------------- SETTINGS ---------------- */

#define SET_ROWS 20
/* Wiersze-nagłówki sekcji — nawigacja je pomija. */
static int set_is_hdr(int i) { return i == 0 || i == 6 || i == 12 || i == 17; }

/* Wyświetlana nazwa języka (zh/ja od fontu CJK — glify Unifont wbudowane). */
static const char *lang_display(const char *code) {
    if (code && !strcmp(code, "pl")) return "Polski";
    if (code && !strcmp(code, "es")) return "Espanol";
    if (code && !strcmp(code, "fr")) return "Francais";
    if (code && !strcmp(code, "zh")) return "\u4E2D\u6587";
    if (code && !strcmp(code, "ja")) return "\u65E5\u672C\u8A9E";
    return "English";
}

static void fmt_splash_ms(int ms, char *out, size_t n) {
    if (ms <= 0) snprintf(out, n, "%s", T("off", "wyłącz"));
    else snprintf(out, n, "%.1f s", (double)ms / 1000.0);
}

/* Wiersz ustawień: etykieta po lewej, wartość po prawej (przejrzysty
 * układ dwukolumnowy; nagłówki sekcji z linią akcentu). */
static void draw_settings(gz_app *a) {
    gz_canvas *c = a->canvas;
    int sc = font_scale(a);
    int rh = row_h(a);
    draw_statusbar(a, T("Settings", "Ustawienia"), T("Enter/←→=Change  Esc=Back",
                                                     "Enter/←→=Zmień  Esc=Wstecz"));

    char lbl[SET_ROWS][64];
    char val[SET_ROWS][40];
    memset(lbl, 0, sizeof lbl);
    memset(val, 0, sizeof val);

    snprintf(lbl[0], sizeof lbl[0], "%s", T("LIBRARY & SCANNING", "BIBLIOTEKA I SKAN"));
    snprintf(lbl[1], sizeof lbl[1], "%s", T("Scan games at startup", "Skanuj gry przy starcie"));
    snprintf(val[1], sizeof val[1], "%s",
             gz_config_int(&a->cfg, "scan_on_start", 1) ? T("yes", "tak") : T("no", "nie"));
    snprintf(lbl[2], sizeof lbl[2], "%s", T("Scan now", "Skanuj teraz"));
    snprintf(lbl[3], sizeof lbl[3], "%s", T("Organize game files", "Uporządkuj pliki gier"));
    snprintf(lbl[4], sizeof lbl[4], "%s", T("Browse game folders", "Przeglądaj foldery gier"));
    snprintf(lbl[5], sizeof lbl[5], "%s", T("Browse backups", "Przeglądaj backupy"));

    snprintf(lbl[6], sizeof lbl[6], "%s", T("DISPLAY & AUDIO", "OBRAZ I DŹWIĘK"));
    snprintf(lbl[7], sizeof lbl[7], "%s", "FPS limit");
    snprintf(val[7], sizeof val[7], "%s",
             gz_config_int(&a->cfg, "performance.fps_limit", 0) == 0 ?
             T("unlimited", "bez limitu") :
             (gz_config_int(&a->cfg, "performance.fps_limit", 0) == 30 ? "30" : "60"));
    snprintf(lbl[8], sizeof lbl[8], "%s", "VSync");
    snprintf(val[8], sizeof val[8], "%s",
             gz_config_int(&a->cfg, "performance.vsync", 0) ? T("yes", "tak") : T("no", "nie"));
    snprintf(lbl[9], sizeof lbl[9], "%s", T("Audio buffer", "Bufor audio"));
    snprintf(val[9], sizeof val[9], "%d (%d ms)",
             gz_config_int(&a->cfg, "performance.audio_buffer", 1024),
             gz_config_int(&a->cfg, "performance.audio_buffer", 1024) / 4);
    snprintf(lbl[10], sizeof lbl[10], "%s", T("Stats on panel", "Statystyki na panelu"));
    snprintf(val[10], sizeof val[10], "%s",
             gz_config_int(&a->cfg, "performance.show_stats", 1) ? T("yes", "tak") : T("no", "nie"));
    snprintf(lbl[11], sizeof lbl[11], "%s", T("Display settings", "Ustawienia wyświetlacza"));

    snprintf(lbl[12], sizeof lbl[12], "%s", T("INTERFACE", "INTERFEJS"));
    snprintf(lbl[13], sizeof lbl[13], "%s", T("Language", "Język"));
    snprintf(val[13], sizeof val[13], "%s",
             lang_display(gz_config_str(&a->cfg, "ui.language", "en")));
    snprintf(lbl[14], sizeof lbl[14], "%s", T("Splash screen", "Ekran startowy"));
    fmt_splash_ms(gz_config_int(&a->cfg, "ui.splash_ms", 900), val[14], sizeof val[14]);
    snprintf(lbl[15], sizeof lbl[15], "%s", T("Esc hint in game", "Podpowiedź Esc w grze"));
    snprintf(val[15], sizeof val[15], "%d s", gz_config_int(&a->cfg, "ui.esc_hint_seconds", 2));
    snprintf(lbl[16], sizeof lbl[16], "%s", T("Controllers", "Kontrolery"));

    snprintf(lbl[17], sizeof lbl[17], "%s", T("SYSTEM", "SYSTEM"));
    snprintf(lbl[18], sizeof lbl[18], "%s", T("System Info", "Informacje systemowe"));
    snprintf(lbl[19], sizeof lbl[19], "%s", T("Save config", "Zapisz config"));

    int y = gz_font_line_h(sc) + 6;
    int bottom = c->h - (gz_font_line_h(sc) + 6);
    int avail = bottom - y;
    int vis = rh > 0 ? avail / rh : 1;
    if (vis < 1) vis = 1;
    int first = a->set_sel < vis ? 0 : a->set_sel - vis + 1;
    if (first > 0)
        gz_draw_text(c, c->w - 8 * sc, y, "^", C_DIM, sc);   /* więcej wyżej */
    for (int i = first; i < SET_ROWS; i++) {
        int ry = y + (i - first) * rh;
        if (ry + rh > bottom) break;
        if (set_is_hdr(i)) {
            /* nagłówek sekcji: akcent + cienka linia pod spodem */
            gz_draw_text_clip(c, 4, ry + 3, c->w - 16, lbl[i], C_ACC, sc);
            gz_hline(c, 4, ry + rh - 2, c->w - 8, C_SEL);
            continue;
        }
        if (i == a->set_sel) {
            gz_fill_rect(c, 0, ry, c->w, rh - 1, C_SEL);
            gz_vline(c, 0, ry, rh - 1, C_ACC);
        }
        int col = i == a->set_sel ? C_FG : C_DIM;
        if (val[i][0]) {
            /* etykieta do miejsca przed wartością (bez sztywnego c->w/2 —
             * „Scan games at sta..." ucinało się w połowie) */
            int vw = gz_text_width(val[i], sc);
            gz_draw_text_clip(c, 10, ry + 3, c->w - vw - 20, lbl[i], col, sc);
            gz_draw_text(c, c->w - vw - 8, ry + 3, val[i],
                         i == a->set_sel ? C_ACC : C_DIM, sc);
        } else {
            gz_draw_text_clip(c, 10, ry + 3, c->w - 16, lbl[i], col, sc);
        }
        if (i == SET_ROWS - 1 || ry + 2 * rh > bottom)
            if (i < SET_ROWS - 1)
                gz_draw_text(c, c->w - 8 * sc, ry + rh, "v", C_DIM, sc); /* więcej niżej */
    }
}

/* ---------------- SYSTEM INFO ---------------- */

/* Pierwsza linia /proc/cpuinfo pasująca do wzorca — ARM ma „model name"
 * i „Hardware", x86 „model name". NULL gdy nie znaleziono. */
static void sys_cpu_model(char *out, size_t outsz) {
    snprintf(out, outsz, "?");
    FILE *f = fopen("/proc/cpuinfo", "r");
    if (!f) return;
    char line[256];
    while (fgets(line, sizeof line, f)) {
        if (!strncmp(line, "Model", 5) || !strncmp(line, "model name", 10) ||
            !strncmp(line, "Hardware", 8) || !strncmp(line, "Processor", 9)) {
            char *colon = strchr(line, ':');
            if (colon) {
                /* colon+1 (NIE +2: „Model:" bez spacji po dwukropku dawało
                 * odczyt końcówki bufora — UB; przycinamy spacje ręcznie) */
                char *v = colon + 1;
                while (*v == ' ' || *v == '\t') v++;
                snprintf(out, outsz, "%s", v);
                char *nl = strchr(out, '\n');
                if (nl) *nl = 0;
                gz_trim(out);
                if (out[0]) break;
            }
        }
    }
    fclose(f);
}

static void draw_system(gz_app *a) {
    gz_canvas *c = a->canvas;
    if (!c) return;
    int sc = font_scale(a);
    int rh = row_h(a);
    draw_statusbar(a, T("System Info", "Informacje systemowe"), T("Esc=Back", "Esc=Wstecz"));

    struct utsname un;
    memset(&un, 0, sizeof un);
    if (uname(&un) != 0) {
        /* uname nie dało rady — nie zostawiaj śmieci ze stosu w napisach */
        snprintf(un.sysname, sizeof un.sysname, "Linux");
        snprintf(un.release, sizeof un.release, "?");
        snprintf(un.machine, sizeof un.machine, "?");
    }
    const gz_perf_sample *ps = gz_perf_cached();

    long free_mb = -1;
    struct statvfs sv;
    if (a->paths.games[0] && statvfs(a->paths.games, &sv) == 0)
        free_mb = (long)((unsigned long long)sv.f_bavail * sv.f_frsize / (1024 * 1024));

    char cpu[64];
    sys_cpu_model(cpu, sizeof cpu);

    gz_lib_stats st;
    memset(&st, 0, sizeof st);
    if (a->lib) gz_library_stats(a->lib, &st);

    int y = gz_font_line_h(sc) + 6;
    char l[200];
    const char *lines[9];
    lines[0] = T("GameHub Zero " GZ_VERSION " — retro game launcher",
                 "GameHub Zero " GZ_VERSION " — launcher gier retro");
    lines[1] = lines[2] = lines[3] = lines[4] = lines[5] = lines[6] = lines[7] = NULL;
    lines[8] = NULL;
    char b_cpu[96], b_mem[96], b_up[96], b_st[96], b_g[96], b_os[96];
    long mem_avail = ps ? ps->mem_avail_kb / 1024 : -1;
    long mem_total = ps ? ps->mem_total_kb / 1024 : -1;
    snprintf(b_cpu, sizeof b_cpu, "CPU: %s", cpu);
    snprintf(b_mem, sizeof b_mem, T("RAM: %ld / %ld MB free", "RAM: %ld / %ld MB wolnych"),
             mem_avail, mem_total);
    if (ps)
        snprintf(b_up, sizeof b_up, "Uptime: %lds   Load: %.2f", ps->uptime_s, ps->cpu_1m);
    else
        snprintf(b_up, sizeof b_up, "Uptime: ?");
    snprintf(b_st, sizeof b_st, T("Disk ~/Games: %ld MB free", "Dysk ~/Games: %ld MB wolnych"), free_mb);
    snprintf(b_g, sizeof b_g, T("Games: %d (favorites %d, missing %d, scan %lld)", "Gry: %d (ulubione %d, brakujące %d, skan %lld)"),
             st.total, st.favorites, st.missing, (long long)st.last_scan);
    snprintf(b_os, sizeof b_os, "OS: %s %s %s", un.sysname, un.release, un.machine);
    char b_lch[96], b_pwr[96];
    snprintf(b_lch, sizeof b_lch,
             T("Launcher: CPU %.1f%%  RSS %ld MB (peak %ld MB)",
               "Launcher: CPU %.1f%%  RSS %ld MB (szczyt %ld MB)"),
             gz_perf_self_cpu_pct(), gz_perf_self_rss_kb() / 1024,
             gz_perf_self_peak_kb() / 1024);
    snprintf(b_pwr, sizeof b_pwr, "%s",
             T("Power: n/a (OS exposes no sensors)", "Zasilanie: n/a (OS bez czujników)"));
    lines[1] = b_cpu; lines[2] = b_mem; lines[3] = b_up;
    lines[4] = b_st; lines[5] = b_g; lines[6] = b_os;
    lines[7] = b_lch; lines[8] = b_pwr;

    for (int i = 0; lines[i]; i++) {
        gz_draw_text_clip(c, 6, y, c->w - 12, lines[i],
                          i == 0 ? C_ACC : C_FG, sc);
        y += rh;
        if (y > c->h - 2 * rh) break;
    }
    (void)l;
}

/* ---------------- rysowanie ---------------- */

static void draw_dialog(gz_app *a) {
    gz_canvas *c = a->canvas;
    int sc = font_scale(a);
    int rh = row_h(a);
    int w = c->w - 20, h = rh * 4 + 12;
    int x = 10, y = (c->h - h) / 2;
    gz_fill_rect(c, x, y, w, h, C_SEL);
    gz_draw_rect(c, x, y, w, h, C_ACC);
    gz_draw_text_clip(c, x + 6, y + 6, w - 12, a->dialog_title, C_ACC, sc);
    gz_draw_text_clip(c, x + 6, y + 6 + rh + 4, w - 12, a->dialog_text, C_FG, sc);
    gz_draw_text_clip(c, x + 6, y + 6 + 2 * (rh + 4), w - 12,
                      T("Esc / Enter = close", "Esc / Enter = zamknij"), C_DIM, sc);
}

static int g_dialog_open = 0;

void gz_app_draw(gz_app *a) {
    if (!a->canvas) return;
    gz_clear(a->canvas, C_BG);
    switch (a->screen) {
        case SCR_HOME: draw_home(a); break;
        case SCR_LIBRARY: draw_library(a); break;
        case SCR_DETAIL: draw_detail(a); break;
        case SCR_EMULATORS: draw_emulators(a); break;
        case SCR_INPUTS: draw_inputs(a); break;
        case SCR_DISPLAY: draw_display(a); break;
        case SCR_SETTINGS: draw_settings(a); break;
        case SCR_SYSTEM: draw_system(a); break;
        case SCR_SESSION: draw_session(a); break;
        case SCR_KEYBINDS: draw_keybinds(a); break;
        case SCR_PATHS: draw_paths(a); break;
        case SCR_SPLASH: draw_splash(a); break;
        case SCR_FOLDERS: draw_folders(a); break;
        case SCR_EMU_INFO: draw_emu_info(a); break;
        case SCR_BROWSER: draw_browser(a); break;
        case SCR_TEXTEDIT: draw_textedit(a); break;
        case SCR_PADCFG: draw_padcfg(a); break;
    }
    if (g_dialog_open) draw_dialog(a);
    gz_display_present(&a->disp, a->canvas->px, a->canvas->w, a->canvas->h);
    a->need_redraw = 0;
}

/* ---------------- uruchamianie gry ---------------- */

void gz_app_launch(gz_app *a, const gz_game *g) {
    if (!g) return;
    /* Jawny komunikat dla gier Windows (README: „bez backendu — brak
     * Wine/Box64") zamiast ogólnego „nie ma przypisanego emulatora".
     * WYJĄTEK (bug: „gra DOS nie odpala się"): bywa, że gra DOS została
     * wykryta jako Windows (np. pliki PE obok niej, stary wpis w bazie) —
     * zanim odmówimy, sprawdzamy, czy to nie jest jednak gra DOS: plik MZ
     * albo katalog z launcherem DOS → uruchamiamy przez DOSBox. */
    const char *plat = g->platform;
    if (plat && !strcmp(plat, "win")) {
        int is_dos = gz_dos_launchable(g->path);
        if (!is_dos) {
            gz_app_dialog(a, T("Windows game", "Gra Windows"),
                          T("%s: Wine/Box64 is not available on this device.",
                            "%s: brak Wine/Box64 — nie uruchomimy jej na tym urządzeniu."),
                          g->name);
            g_dialog_open = 1;
            return;
        }
        /* gra DOS w przebraniu Windows → DOSBox (z informacją w statusie) */
        gz_app_set_status(a, T("DOS game detected — running via DOSBox",
                               "Wykryto grę DOS — uruchamiam przez DOSBox"));
        plat = "dos";
    }
    /* Plik gry zniknął (przeniesiona/usunięta) — komunikat zamiast
     * cichego błędu emulatora (kod 127 w logu launch). */
    if (g->path && g->path[0] && !gz_file_exists(g->path)) {
        gz_app_dialog(a, T("File not found", "Brak pliku"),
                      T("Game file is missing — moved? Run Settings -> Scan now.",
                        "Plik gry nie istnieje — przeniesiona? Ustawienia -> Skanuj teraz."));
        g_dialog_open = 1;
        return;
    }
    const char *bid = gz_backend_pick(plat, g->backend, &a->cfg);
    if (!bid) {
        gz_app_dialog(a, T("No backend", "Brak backendu"),
                      T("Platform %s has no assigned emulator.", "Platforma %s nie ma przypisanego emulatora."),
                      gz_platform_display_name(plat));
        g_dialog_open = 1;
        return;
    }
    gz_backend *b = gz_backend_by_id(bid);
    if (!b) {
        gz_app_dialog(a, T("No backend", "Brak backendu"), T("Unknown backend: %s", "Nieznany backend: %s"), bid);
        g_dialog_open = 1;
        return;
    }
    if (b->exe && !b->available) {
        /* emulator mógł być zainstalowany PO starcie launchera —
         * odśwież detekcję i sprawdź jeszcze raz przed komunikatem */
        gz_backend_probe_all_cfg(&a->cfg);
        b = gz_backend_by_id(bid);
        if (!b) return;
    }
    if (b->exe && !b->available) {
        /* poprawna nazwa pakietu apt (fuse→fuse-emulator, x64sc→vice) */
        gz_app_dialog(a, T("No emulator", "Brak emulatora"), "%s: apt install %s",
                      b->name, b->apt_pkg ? b->apt_pkg : b->exe);
        g_dialog_open = 1;
        return;
    }
    /* RetroArch bez rdzenia nie odpali gry — sprawdź plik *.so teraz */
    if (gz_backend_requires_core(b)) {
        const char *core = gz_core_for_platform(&a->cfg, plat);
        if (!core) {
            /* brak mapowania platforma→rdzeń w configu: RA bez -L
             * startowało z menu/czarnym ekranem zamiast jawnego błędu */
            gz_app_dialog(a, T("Missing core", "Brak rdzenia"),
                          T("No core configured: backends.cores.%s",
                            "Brak rdzenia w configu: backends.cores.%s"),
                          plat);
            g_dialog_open = 1;
            return;
        }
        {
            char cpath[1100];
            if (!gz_core_find(core, cpath, sizeof cpath)) {
                const char *cd = gz_core_dir();
                if (cd) snprintf(cpath, sizeof cpath, "%s/%s.so", cd, core);
                else snprintf(cpath, sizeof cpath, "%s.so", core);
                gz_app_dialog(a, T("Missing core", "Brak rdzenia"),
                              T("File not found: %s", "Nie znaleziono pliku: %s"),
                              cpath);
                g_dialog_open = 1;
                return;
            }
        }
    }
    if (gz_saves_ensure(g->path, g->platform, g->name) != 0)
        GZ_WARN("launch: nie udało się utworzyć katalogów zapisów");

    gz_strlist argv;
    gz_strlist_init(&argv);

    /* HDMI aktywne i „Gra na TV” włączone → RetroArch startuje na TV
     * (driver DRM + index monitora przez GZ_GAME_TV). Bez HDMI albo
     * ustawienie =off → czyste środowisko, zachowanie domyślne. */
    {
        int tv = gz_config_int(&a->cfg, "display.tv_game", 1);
        if (a->disp.on_external && (tv == 1 || tv == 2)) {
            char tvid[4];
            snprintf(tvid, sizeof tvid, "%d", tv);
            setenv("GZ_GAME_TV", tvid, 1);
        } else {
            unsetenv("GZ_GAME_TV");
        }
    }

    int brc = gz_backend_build_argv(b, g->path, plat, g->name, &a->cfg, &argv);
    if (brc == -2) {
        /* ELF innej architektury (np. x86-64 z GOG) — brak emulacji CPU */
        gz_strlist_free(&argv);
        gz_app_dialog(a, T("Unsupported CPU", "Nieobsługiwana architektura"),
                      T("%s: x86-64 build, device is arm64 — cannot run natively.",
                        "%s: build x86-64, urządzenie arm64 — nie uruchomi się natywnie."),
                      g->name);
        g_dialog_open = 1;
        return;
    }
    if (brc != 0 || argv.len == 0) {
        gz_strlist_free(&argv);
        gz_app_dialog(a, T("Error", "Błąd"), T("Could not build the launch command line.", "Nie udało się zbudować linii uruchomienia."));
        g_dialog_open = 1;
        return;
    }

    char logp[1024];
    gz_session_log_path(g->name, logp, sizeof logp);
    /* cwd = katalog gry (gry z relatywnymi ścieżkami typu data/ szukają
     * zasobów obok binarki — fix z testu ccleste) */
    char cwd[1024];
    if (gz_is_dir(g->path)) {
        snprintf(cwd, sizeof cwd, "%s", g->path);
    } else {
        snprintf(cwd, sizeof cwd, "%s", g->path);
        char *slash = strrchr(cwd, '/');
        if (slash && slash != cwd) *slash = 0;
        else if (slash) slash[1] = 0;      /* plik w korzeniu: "/" */
        else snprintf(cwd, sizeof cwd, ".");
    }
    if (gz_session_start(&a->session, &argv, cwd, logp) != 0) {
        gz_strlist_free(&argv);
        gz_app_dialog(a, T("Error", "Błąd"), T("Could not start the process.", "Nie udało się uruchomić procesu."));
        g_dialog_open = 1;
        return;
    }
    snprintf(a->session_game, sizeof a->session_game, "%s", g->name);
    a->session_id = g->id;
    a->confirm_stop = 0;
    a->session_start_s = (long)time(NULL);
    memset(&a->session_proc, 0, sizeof a->session_proc);
    a->session_proc_t = 0;
    gz_library_record_play(a->lib, g->id);
    a->screen = SCR_SESSION;
    a->need_redraw = 1;
    GZ_INFO("launch: %s przez %s", g->name, b->id);
}

/* ---------------- KEYBINDY PER GRA ---------------- */

#define KB_COUNT 24
static const char *const KB_LABELS[KB_COUNT] = {
    "A", "B", "Y", "X", "L", "R", "Start", "Select",
    "Up", "Down", "Left", "Right",
    "L2", "R2", "L3", "R3",
    "L-up", "L-down", "L-left", "L-right",
    "R-up", "R-down", "R-left", "R-right"
};

/* Przelicz filtr wyszukiwarki: dopasowanie po nazwie akcji, etykiecie
 * albo aktualnie przypisanym klawiszu (substring, bez wielkości liter). */
static int ci_has(const char *hay, const char *needle) {
    if (!hay || !needle || !*needle) return 0;
    size_t nl = strlen(needle);
    for (const char *h = hay; *h; h++) {
        size_t i = 0;
        while (i < nl && h[i]) {
            char x = h[i], y = needle[i];
            if (x >= 'A' && x <= 'Z') x += 32;
            if (y >= 'A' && y <= 'Z') y += 32;
            if (x != y) break;
            i++;
        }
        if (i == nl) return 1;
    }
    return 0;
}

static void kb_update_filter(gz_app *a) {
    a->kb_fcount = 0;
    const gz_game *g = detail_game(a);
    for (int i = 0; i < KB_COUNT; i++) {
        int match = 1;
        if (a->kb_search[0]) {
            match = 0;
            if (ci_has(GZ_KB_BUTTONS[i], a->kb_search) ||
                ci_has(KB_LABELS[i], a->kb_search))
                match = 1;
            if (!match && g) {
                char bnd[32];
                const char *use = NULL;
                if (gz_keybinds_get(g->path, GZ_KB_BUTTONS[i], bnd, sizeof bnd) == 0)
                    use = bnd;
                else
                    use = gz_keybinds_default(GZ_KB_BUTTONS[i]);
                if (use && ci_has(use, a->kb_search)) match = 1;
            }
        }
        if (match) a->kb_fsel[a->kb_fcount++] = i;
    }
    if (a->kb_fcount == 0) a->kb_fsel[a->kb_fcount++] = 0;
    if (a->kb_sel >= a->kb_fcount) a->kb_sel = a->kb_fcount - 1;
    if (a->kb_sel < 0) a->kb_sel = 0;
}

/* indeks GZ_KB_BUTTONS dla bieżącej pozycji kursora (po filtrze) */
static int kb_action_index(const gz_app *a) {
    if (a->kb_fcount <= 0) return 0;
    int s = a->kb_sel;
    if (s < 0) s = 0;
    if (s >= a->kb_fcount) s = a->kb_fcount - 1;
    return a->kb_fsel[s];
}

static void draw_keybinds(gz_app *a) {
    gz_canvas *c = a->canvas;
    int sc = font_scale(a);
    int rh = row_h(a);
    int th = gz_font_line_h(sc);
    const gz_game *g = detail_game(a);
    if (a->bind_capture >= 0)
        draw_statusbar(a, T("Press a key...", "Naciśnij klawisz..."),
                       T("Esc=Cancel  Del=Default", "Esc=Anuluj  Del=Domyślny"));
    else if (a->kb_search_on)
        draw_statusbar(a, T("Search key/action", "Szukaj klawisza/akcji"),
                       T("Type text  Enter=Done  Esc=Clear",
                         "Wpisz tekst  Enter=Gotowe  Esc=Wyczyść"));
    else
        draw_statusbar(a, g ? g->name : T("Keybinds", "Keybindy"),
                       T("Enter=Bind  /=Search  Del=Default  Esc=Back",
                         "Enter=Przypisz  /=Szukaj  Del=Domyślny  Esc=Wstecz"));
    if (!g) {
        gz_draw_text(c, 10, th + 8, T("Game not found.", "Nie znaleziono gry."),
                     C_DIM, sc);
        return;
    }
    kb_update_filter(a);
    int y = th + 6;
    int bottom = c->h - (th + 4);
    if (a->kb_search_on || a->kb_search[0]) {
        char sline[64];
        snprintf(sline, sizeof sline, "%s: %s%s", T("Search", "Szukaj"),
                 a->kb_search, a->kb_search_on ? "_" : "");
        gz_fill_rect(c, 0, y, c->w, rh - 1, C_SEL);
        gz_draw_text_clip(c, 4, y + 3, c->w - 8, sline, C_ACC, sc);
        y += rh;
    }
    int max = (bottom - y) / rh;
    if (max < 1) max = 1;
    int first = a->kb_sel < max ? 0 : a->kb_sel - max + 1;
    for (int fi = first; fi < a->kb_fcount && fi < first + max; fi++) {
        int i = a->kb_fsel[fi];
        int ry = y + (fi - first) * rh;
        if (fi == a->kb_sel) {
            gz_fill_rect(c, 0, ry, c->w, rh - 1, C_SEL);
            gz_vline(c, 0, ry, rh - 1, C_ACC);
        }
        char key[32];
        if (i == a->bind_capture) {
            snprintf(key, sizeof key, "...");
        } else if (gz_keybinds_get(g->path, GZ_KB_BUTTONS[i], key, sizeof key) != 0) {
            const char *d = gz_keybinds_default(GZ_KB_BUTTONS[i]);
            snprintf(key, sizeof key, "%s", d ? d : "-");
        }
        char line[80];
        snprintf(line, sizeof line, "%-7s %s", KB_LABELS[i], key);
        gz_draw_text_clip(c, 10, ry + 3, c->w - 16, line,
                          fi == a->kb_sel ? C_FG : C_DIM, sc);
    }
}

/* ---------------- klawiatura ---------------- */

static void open_library(gz_app *a, const home_item *it) {
    a->filter_platform[0] = 0;
    a->filter_group[0] = 0;
    a->filter_fav = 0;
    a->filter_recent = 0;
    if (it->arg && !strncmp(it->arg, "group:", 6)) {
        snprintf(a->filter_group, sizeof a->filter_group, "%s", it->arg + 6);
    } else if (it->arg && !strcmp(it->arg, "fav")) {
        a->filter_fav = 1;
    } else if (it->arg && !strcmp(it->arg, "recent")) {
        a->filter_recent = 1;
    }
    gz_app_load_list(a);
    a->sel = 0;
    a->screen = SCR_LIBRARY;
    a->need_redraw = 1;
}

static void session_stop(gz_app *a) {
    gz_session_stop(&a->session, 3000);
    gz_session_free(&a->session);
    gz_app_set_status(a, T("Game finished", "Gra zakończona"));
    a->screen = a->detail_id ? SCR_DETAIL : SCR_LIBRARY;
    a->confirm_stop = 0;
    gz_app_load_list(a);
    a->need_redraw = 1;
}

void gz_app_key(gz_app *a, const gz_input_event *ev) {
    if (!ev || !ev->pressed) return;
    /* Każdy naciśnięty klawisz = natychmiastowy redraw — bez czekania
     * na tick co1 s (stąd brało się opóźnienie nawigacji). */
    a->need_redraw = 1;
    gz_action act = ev->act;

    /* splash: dowolny klawisz = natychmiast start */
    if (a->screen == SCR_SPLASH) {
        a->screen = SCR_HOME;
        a->need_redraw = 1;
        return;
    }

    /* dialog blokuje resztę */
    if (g_dialog_open) {
        if (act == GZ_ACT_BACK || act == GZ_ACT_ENTER || act == GZ_ACT_QUIT) {
            g_dialog_open = 0;
            a->need_redraw = 1;
        }
        return;
    }

    /* edytor keybindów: przechwytujemy SUROWY klawisz (nie akcję) */
    if (a->screen == SCR_KEYBINDS && a->bind_capture >= 0) {
        if (ev->repeat) return;
        int rk = a->input.last_key;
        const gz_game *g = detail_game(a);
        if (rk == KEY_ESC) {
            a->bind_capture = -1;
        } else if (rk == KEY_BACKSPACE || rk == KEY_DELETE) {
            if (g && gz_keybinds_set(g->path, GZ_KB_BUTTONS[a->bind_capture], NULL) == 0)
                gz_app_set_status(a, T("Default restored", "Przywrócono domyślny"));
            a->bind_capture = -1;
        } else if (!g) {
            a->bind_capture = -1;
        } else if (rk < 0) {
            a->bind_capture = -1;
        } else {
            const char *nm = gz_ra_key_name(rk);
            if (!nm)
                gz_app_set_status(a, T("Key not supported by RetroArch",
                                       "Klawisz nieobsługiwany przez RetroArch"));
            else if (gz_keybinds_set(g->path, GZ_KB_BUTTONS[a->bind_capture], nm) == 0)
                gz_app_set_status(a, "%s = %s", KB_LABELS[a->bind_capture], nm);
            else
                gz_app_set_status(a, T("Save failed", "Błąd zapisu"));
            a->bind_capture = -1;
        }
        return;
    }

    if (a->screen == SCR_SESSION) {
        if (act == GZ_ACT_BACK) {
            if (a->confirm_stop) session_stop(a);
            else {
                a->confirm_stop = 1;
                gz_app_set_status(a, T("Esc again to exit", "Esc jeszcze raz aby zakończyć"));
                /* krótsze okno potwierdzenia (żądanie): domyślnie 2 s,
                 * konfigurowalne ui.esc_hint_seconds */
                int es = gz_config_int(&a->cfg, "ui.esc_hint_seconds", 2);
                if (es < 1) es = 1;
                if (es > 10) es = 10;
                a->status_ttl_s = es;
            }
        } else if (act == GZ_ACT_ENTER) {
            a->confirm_stop = 0;
            a->need_redraw = 1;
        }
        return;
    }

    switch (a->screen) {
        case SCR_HOME:
            if (act == GZ_ACT_UP)
                a->home_sel = (a->home_sel + HOME_COUNT - 1) % HOME_COUNT;
            else if (act == GZ_ACT_DOWN)
                a->home_sel = (a->home_sel + 1) % HOME_COUNT;
            else if (act == GZ_ACT_ENTER) {
                const home_item *it = &HOME_ITEMS[a->home_sel];
                if (it->kind == 1) {
                    /* kursor Ustawień nie może lądować na wierszu-nagłówku
                     * (0/5/11) — Enter na nagłówku nic nie robił */
                    if (it->screen == SCR_SETTINGS &&
                        (a->set_sel == 0 || set_is_hdr(a->set_sel)))
                        a->set_sel = 1;
                    a->screen = it->screen;
                    a->need_redraw = 1;
                } else {
                    open_library(a, it);
                }
            }
            else if (act == GZ_ACT_QUIT || act == GZ_ACT_BACK) {
                /* Esc na Home zamykał aplikację natychmiast — łatwo
                 * było przypadkiem wyjść z launchera. Teraz wymaga
                 * potwierdzenia (2×Esc w oknie statusu), jak w sesji gry. */
                if (act == GZ_ACT_BACK) {
                    if (!a->confirm_quit || a->status_ttl_s <= 0) {
                        a->confirm_quit = 1;
                        gz_app_set_status(a, T("Esc again to quit", "Jeszcze raz Esc = wyjście"));
                    } else {
                        a->running = 0;
                    }
                } else {
                    a->running = 0;   /* jawne QUIT (F10-menu/quit) */
                }
            } else if (act == GZ_ACT_F10) {
                if (a->set_sel == 0 || set_is_hdr(a->set_sel)) a->set_sel = 1;
                a->screen = SCR_SETTINGS;
                a->need_redraw = 1;
            } else if (act >= GZ_ACT_F1 && act <= GZ_ACT_F12) {
                /* skróty: F1=wszystkie, F2=ulubione, F3=emulatory */
                if (act == GZ_ACT_F1) { home_item h = HOME_ITEMS[0]; open_library(a, &h); }
                if (act == GZ_ACT_F2) {
                    for (int hi = 0; hi < HOME_COUNT; hi++)
                        if (HOME_ITEMS[hi].arg && !strcmp(HOME_ITEMS[hi].arg, "fav")) {
                            home_item h = HOME_ITEMS[hi];
                            open_library(a, &h);
                            break;
                        }
                }
                if (act == GZ_ACT_F3) { a->screen = SCR_EMULATORS; a->need_redraw = 1; }
            }
            break;

        case SCR_LIBRARY:
            if (act == GZ_ACT_UP && a->sel > 0) a->sel--;
            else if (act == GZ_ACT_DOWN && a->sel + 1 < (int)a->list.len) a->sel++;
            else if (act == GZ_ACT_BACK) { a->screen = SCR_HOME; a->need_redraw = 1; }
            else if (act == GZ_ACT_ENTER && a->list.len > 0) {
                a->detail_id = a->list.items[a->sel].id;
                a->detail_row = 0;
                a->screen = SCR_DETAIL;
                a->need_redraw = 1;
            } else if (act == GZ_ACT_F2 && a->list.len > 0) {
                const gz_game *g = &a->list.items[a->sel];
                gz_library_set_favorite(a->lib, g->id, !g->favorite);
                gz_app_load_list(a);
                a->need_redraw = 1;
            } else if (act == GZ_ACT_F5 && a->list.len > 0) {
                gz_app_launch(a, &a->list.items[a->sel]);
            }
            break;

        case SCR_DETAIL:
            if (act == GZ_ACT_UP)
                a->detail_row = (a->detail_row + DETAIL_ROWS - 1) % DETAIL_ROWS;
            else if (act == GZ_ACT_DOWN)
                a->detail_row = (a->detail_row + 1) % DETAIL_ROWS;
            else if (act == GZ_ACT_BACK) {
                a->screen = SCR_LIBRARY;
                a->need_redraw = 1;
            } else if (act == GZ_ACT_ENTER)
                detail_action(a, a->detail_row, +1);
            else if (act == GZ_ACT_LEFT && (a->detail_row == 2 || a->detail_row == 3))
                detail_action(a, a->detail_row, -1);
            else if (act == GZ_ACT_RIGHT && (a->detail_row == 2 || a->detail_row == 3))
                detail_action(a, a->detail_row, +1);
            else if (act == GZ_ACT_F2) {
                const gz_game *g = detail_game(a);
                if (g) {
                    gz_library_set_favorite(a->lib, g->id, !g->favorite);
                    gz_app_load_list(a);
                    a->need_redraw = 1;
                }
            }
            break;

        case SCR_EMULATORS:
            if (act == GZ_ACT_UP && a->emul_sel > 0) a->emul_sel--;
            else if (act == GZ_ACT_DOWN &&
                     a->emul_sel + 1 < (int)gz_backend_count())
                a->emul_sel++;
            else if (act == GZ_ACT_BACK) { a->screen = SCR_HOME; a->need_redraw = 1; }
            else if (act == GZ_ACT_ENTER) {
                /* Fala 4: Enter → lokalizacja/konfiguracja emulatora;
                 * reset kursora akcji (bug: zostawał na ostatnio używanej) */
                a->emu_info_sel = 0;
                a->screen = SCR_EMU_INFO;
                a->need_redraw = 1;
            } else if (act == GZ_ACT_F5) {
                gz_backend_probe_all_cfg(&a->cfg);
                gz_app_set_status(a, T("Detection refreshed", "Odświeżono detekcję"));
            }
            break;

        case SCR_EMU_INFO:
            if (act == GZ_ACT_BACK) {
                a->screen = SCR_EMULATORS;
                a->need_redraw = 1;
            } else if (act == GZ_ACT_UP && a->emu_info_sel > 0) {
                a->emu_info_sel--;
            } else if (act == GZ_ACT_DOWN && a->emu_info_sel < 2) {
                a->emu_info_sel++;
            } else if (act == GZ_ACT_ENTER || act == GZ_ACT_F5) {
                size_t bn = gz_backend_count();
                gz_backend *b = a->emul_sel >= 0 && (size_t)a->emul_sel < bn
                                    ? gz_backend_at((size_t)a->emul_sel) : NULL;
                int what = (act == GZ_ACT_F5) ? 2 : a->emu_info_sel;
                if (!b) break;
                if (what == 0) {
                    /* żądanie: Enter → lokalizacja emulatora (przeglądarka) */
                    char dir[512];
                    if (gz_backend_config_dir(b, dir, sizeof dir) == 0)
                        browser_open(a, dir, b->name, SCR_EMU_INFO);
                    else
                        gz_app_set_status(a, T("No location", "Brak lokalizacji"));
                } else if (what == 1) {
                    char fp[512];
                    if (gz_backend_config_file(b, fp, sizeof fp) == 0)
                        editor_open(a, fp, SCR_EMU_INFO);
                    else
                        gz_app_set_status(a, T("No config file", "Brak pliku configu"));
                } else {
                    gz_backend_probe_all_cfg(&a->cfg);
                    gz_app_set_status(a, T("Detection refreshed", "Odświeżono detekcję"));
                }
                a->need_redraw = 1;
            }
            break;

        case SCR_BROWSER:
            if (act == GZ_ACT_BACK) {
                a->screen = a->browse_return;
                a->need_redraw = 1;
            } else if (act == GZ_ACT_UP && a->browse_sel > 0) {
                a->browse_sel--;
            } else if (act == GZ_ACT_DOWN && a->browse_sel + 1 < a->browse_count) {
                a->browse_sel++;
            } else if (act == GZ_ACT_ENTER) {
                int n = browse_list(a->browse_dir, g_br, BR_MAX);
                if (a->browse_sel >= 0 && a->browse_sel < n) {
                    br_entry *e = &g_br[a->browse_sel];
                    if (!strcmp(e->name, "..")) {
                        char *sl = strrchr(a->browse_dir, '/');
                        if (sl && sl != a->browse_dir) *sl = 0;
                        else if (sl) a->browse_dir[1] = 0;
                        a->browse_sel = 0;
                    } else if (e->is_dir) {
                        char nd[512];
                        snprintf(nd, sizeof nd, "%s/%s", a->browse_dir, e->name);
                        snprintf(a->browse_dir, sizeof a->browse_dir, "%s", nd);
                        a->browse_sel = 0;
                    } else if (file_is_editable(e->name, e->size)) {
                        char fp[1024];
                        snprintf(fp, sizeof fp, "%s/%s", a->browse_dir, e->name);
                        editor_open(a, fp, SCR_BROWSER);
                    } else {
                        gz_app_dialog(a, T("Not a text file", "To nie plik tekstowy"),
                                      T("%s: binary or too large to edit here.",
                                        "%s: binarny lub za duży do edycji tutaj."), e->name);
                        g_dialog_open = 1;
                    }
                }
                a->need_redraw = 1;
            }
            break;

        case SCR_TEXTEDIT:
            if (ev->repeat && act != GZ_ACT_UP && act != GZ_ACT_DOWN &&
                act != GZ_ACT_LEFT && act != GZ_ACT_RIGHT &&
                act != GZ_ACT_CHAR && act != GZ_ACT_BACKSPACE)
                break;
            if (act == GZ_ACT_BACK) {
                /* Esc: Backspace też mapuje się na BACK — rozróżniemy
                 * po surowym klawiszu */
                if (a->input.last_key == KEY_BACKSPACE) {
                    ed_backspace(a);
                } else {
                    if (a->ed_modified)
                        gz_app_set_status(a, T("Unsaved changes discarded (F2=save)",
                                               "Niezapisane zmiany porzucone (F2=zapisz)"));
                    a->screen = a->ed_return;
                    free(a->ed_buf);
                    a->ed_buf = NULL;
                }
                a->need_redraw = 1;
            } else if (act == GZ_ACT_F2) {
                if (ed_save(a) == 0)
                    gz_app_set_status(a, T("Saved: %s", "Zapisano: %s"), a->ed_path);
                else
                    gz_app_set_status(a, T("Save failed", "Błąd zapisu"));
            } else if (act == GZ_ACT_BACKSPACE) {
                ed_backspace(a);
            } else if (act == GZ_ACT_ENTER) {
                ed_insert(a, '\n');
            } else if (act == GZ_ACT_CHAR && ev->ch >= 32 && ev->ch < 127) {
                ed_insert(a, (char)ev->ch);
            } else if (act == GZ_ACT_UP) {
                ed_move_line(a, -1);
            } else if (act == GZ_ACT_DOWN) {
                ed_move_line(a, +1);
            } else if (act == GZ_ACT_LEFT) {
                a->ed_cur--;
                ed_clamp(a);
            } else if (act == GZ_ACT_RIGHT) {
                a->ed_cur++;
                ed_clamp(a);
            }
            break;

        case SCR_PADCFG: {
            int pad = a->padcfg_pad;
            int have_pad = pad >= 0 && pad < a->input.npad;
            int rows = GZ_PAD_BTNS + (have_pad ? 1 : 0) + 1; /* on/off + 8 + reset */
            if (act == GZ_ACT_BACK) {
                a->screen = SCR_INPUTS;
                a->need_redraw = 1;
            } else if (act == GZ_ACT_UP && a->padcfg_sel > 0) {
                a->padcfg_sel--;
            } else if (act == GZ_ACT_DOWN && a->padcfg_sel + 1 < rows) {
                a->padcfg_sel++;
            } else if (act == GZ_ACT_ENTER || act == GZ_ACT_LEFT || act == GZ_ACT_RIGHT) {
                int dir = act == GZ_ACT_LEFT ? -1 : 1;
                int base = have_pad ? 1 : 0;
                if (have_pad && a->padcfg_sel == 0) {
                    /* włącz/wyłącz pad (jak Enter na liście kontrolerów) */
                    gz_pad *pd = &a->input.pads[pad];
                    char off[512];
                    snprintf(off, sizeof off, "%s",
                             gz_config_str(&a->cfg, "input.pads_off", ""));
                    if (pd->enabled) {
                        gz_pads_off_add(off, sizeof off, pd->devpath);
                        pd->enabled = 0;
                    } else {
                        gz_pads_off_del(off, sizeof off, pd->devpath);
                        pd->enabled = 1;
                    }
                    gz_config_set_str(&a->cfg, "input.pads_off", off);
                    gz_config_save(&a->cfg);
                } else if (a->padcfg_sel >= base && a->padcfg_sel < base + GZ_PAD_BTNS) {
                    int slot = a->padcfg_sel - base;
                    int m[GZ_PAD_BTNS];
                    gz_input_get_pad_map(&a->input, have_pad ? pad : -1, m);
                    int idx = 0;
                    for (int i = 0; i < PAD_ACT_COUNT; i++)
                        if (PAD_ACT_LIST[i] == m[slot]) { idx = i; break; }
                    idx = (idx + dir + PAD_ACT_COUNT) % PAD_ACT_COUNT;
                    m[slot] = PAD_ACT_LIST[idx];
                    gz_input_set_pad_map(&a->input, have_pad ? pad : -1, m);
                    /* zapis do configu: per urządzenie (po nazwie) albo
                     * globalna mapa domyślna */
                    char txt[160], key[192];
                    gz_padmap_format(m, txt, sizeof txt);
                    if (have_pad)
                        gz_padmap_key(a->input.pads[pad].devname, key, sizeof key);
                    else
                        snprintf(key, sizeof key, "input.pad_map");
                    gz_config_set_str(&a->cfg, key, txt);
                    gz_config_save(&a->cfg);
                    gz_app_set_status(a, "%s = %s", gz_pad_slot_name(slot),
                                      gz_pad_action_label(m[slot]));
                } else if (a->padcfg_sel == base + GZ_PAD_BTNS) {
                    /* reset mapy */
                    int m[GZ_PAD_BTNS];
                    for (int i = 0; i < GZ_PAD_BTNS; i++)
                        m[i] = (int)gz_pad_default_act(i);
                    gz_input_set_pad_map(&a->input, have_pad ? pad : -1, m);
                    if (have_pad) {
                        char key[192];
                        gz_padmap_key(a->input.pads[pad].devname, key, sizeof key);
                        gz_config_set_str(&a->cfg, key, "default");
                    } else {
                        gz_config_set_str(&a->cfg, "input.pad_map", "default");
                    }
                    gz_config_save(&a->cfg);
                    gz_app_set_status(a, T("Default restored", "Przywrócono domyślny"));
                }
                a->need_redraw = 1;
            }
            break;
        }

        case SCR_FOLDERS:
            if (act == GZ_ACT_BACK) {
                a->screen = SCR_SETTINGS;
                a->need_redraw = 1;
            } else if (act == GZ_ACT_UP && a->folder_sel > 0) {
                a->folder_sel--;
            } else if (act == GZ_ACT_DOWN && a->folder_sel + 1 < a->folder_count) {
                a->folder_sel++;
            }
            break;

        case SCR_INPUTS:
            if (act == GZ_ACT_BACK) { a->screen = SCR_HOME; a->need_redraw = 1; }
            else if (act == GZ_ACT_UP && a->pad_sel > 0) a->pad_sel--;
            else if (act == GZ_ACT_DOWN && a->pad_sel + 1 < a->input.npad)
                a->pad_sel++;
            else if (act == GZ_ACT_ENTER && a->input.npad > 0 &&
                     a->pad_sel < a->input.npad) {
                /* per-pad On/Off → input.pads_off (ścieżki wyłączonych) */
                gz_pad *pd = &a->input.pads[a->pad_sel];
                char off[512];
                snprintf(off, sizeof off, "%s",
                         gz_config_str(&a->cfg, "input.pads_off", ""));
                if (pd->enabled) {
                    gz_pads_off_add(off, sizeof off, pd->devpath);
                    pd->enabled = 0;
                } else {
                    gz_pads_off_del(off, sizeof off, pd->devpath);
                    pd->enabled = 1;
                }
                gz_config_set_str(&a->cfg, "input.pads_off", off);
                gz_config_save(&a->cfg);
                gz_app_set_status(a, "Pad %d: %s", a->pad_sel + 1,
                                  pd->enabled ? "ON" : "OFF");
            }
            else if (act == GZ_ACT_RIGHT || act == GZ_ACT_F2) {
                /* ustawienia WYBRANEGO pada (mapa przycisków, on/off) */
                a->padcfg_pad = (a->input.npad > 0 && a->pad_sel < a->input.npad)
                                    ? a->pad_sel : -1;
                a->padcfg_sel = 0;
                a->screen = SCR_PADCFG;
                a->need_redraw = 1;
            }
            else if (act == GZ_ACT_F4) {
                const char *km = "keymap.json";
                char path[1024];
                snprintf(path, sizeof path, "%s/%s", a->paths.config, km);
                if (gz_input_save_keymap(&a->input, path) == 0)
                    gz_app_set_status(a, T("Keymap saved: %s", "Zapisano keymap: %s"), path);
                else
                    gz_app_set_status(a, T("Keymap save failed", "Błąd zapisu keymap"));
            }
            break;

        case SCR_DISPLAY:
            if (act == GZ_ACT_UP && a->disp_sel > 0) a->disp_sel--;
            else if (act == GZ_ACT_DOWN && a->disp_sel < DISP_ROWS - 1) a->disp_sel++;
            else if (act == GZ_ACT_BACK) {
                a->confirm_migrate = 0;
                gz_config_save(&a->cfg);
                a->screen = SCR_HOME;
                a->need_redraw = 1;
            } else if (act == GZ_ACT_ENTER || act == GZ_ACT_LEFT || act == GZ_ACT_RIGHT) {
                int dir = act == GZ_ACT_LEFT ? -1 : 1;
                if (a->disp_sel == 1) {
                    /* rozdzielczość: auto + tryby z sysfs (dynamiczna lista) */
                    char vals[GZ_MAX_MODES + 1][16];
                    int n = 0;
                    snprintf(vals[n++], sizeof vals[0], "auto");
                    for (int i = 0; i < a->disp.nmodes && n <= GZ_MAX_MODES; i++)
                        snprintf(vals[n++], sizeof vals[0], "%s", a->disp.modes[i]);
                    const char *cur =
                        gz_config_str(&a->cfg, "display.resolution", "auto");
                    int idx = 0;
                    for (int i = 0; i < n; i++)
                        if (!strcmp(vals[i], cur)) idx = i;
                    idx = (idx + dir + n) % n;
                    gz_config_set_str(&a->cfg, "display.resolution", vals[idx]);
                    gz_config_save(&a->cfg);
                    int rc = gz_display_apply_resolution(&a->disp, vals[idx]);
                    if (rc != 0 && strcmp(vals[idx], "auto"))
                        gz_app_set_status(a, T("Mode refused: %s", "Odmowa trybu: %s"),
                                          vals[idx]);
                    else
                        gz_app_set_status(a, "resolution = %s", vals[idx]);
                    break;
                }
                const char *const *tab = NULL;
                const char *key = NULL;
                switch (a->disp_sel) {
                    case 0: tab = DISPLAY_MODES; key = "display.mode"; break;
                    case 2: tab = LOSS_POLICIES; key = "display.hdmi_loss_policy"; break;
                    case 3: tab = SCALES; key = "display.scale"; break;
                    case 4: tab = ASPECTS; key = "display.aspect"; break;
                    case 6: {
                        /* Gra na TV: off → Monitor 1 → Monitor 2 → off
                         * (sterownik DRM RA na connectorze TV przy HDMI) */
                        int tv = gz_config_int(&a->cfg, "display.tv_game", 1);
                        tv = dir < 0 ? (tv + 2) % 3 : (tv + 1) % 3;
                        gz_config_set_int(&a->cfg, "display.tv_game", tv);
                        gz_config_save(&a->cfg);
                        gz_app_set_status(a, "%s = %s", "display.tv_game",
                                          tv == 0 ? "off" : (tv == 1 ? "1" : "2"));
                        a->need_redraw = 1;
                        break;
                    }
                    default: break;
                }
                if (tab && key) {
                    const char *cur = gz_config_str(&a->cfg, key, tab[0]);
                    int idx = 0, n = 0;
                    for (int i = 0; tab[i]; i++) { if (!strcmp(tab[i], cur)) idx = i; n++; }
                    idx = (idx + dir + n) % n;
                    gz_config_set_str(&a->cfg, key, tab[idx]);
                    gz_config_save(&a->cfg);
                    gz_app_set_status(a, "%s = %s", key, tab[idx]);
                    if (!strcmp(key, "display.mode")) {
                        /* zmiana preferowanego wyjścia → otwórz fb od nowa */
                        gz_display_set_prefer(&a->disp, tab[idx]);
                        gz_display_reopen_fb(&a->disp);
                        a->need_redraw = 1;
                    }
                }
            }
            break;

        case SCR_SETTINGS:
            if (act == GZ_ACT_UP && a->set_sel > 0) {
                int s2 = a->set_sel - 1;
                while (s2 > 0 && set_is_hdr(s2)) s2--;
                if (!set_is_hdr(s2)) a->set_sel = s2;
            } else if (act == GZ_ACT_DOWN && a->set_sel < SET_ROWS - 1) {
                int s2 = a->set_sel + 1;
                while (s2 < SET_ROWS - 1 && set_is_hdr(s2)) s2++;
                if (s2 < SET_ROWS && !set_is_hdr(s2)) a->set_sel = s2;
            }
            else if (act == GZ_ACT_BACK) {
                gz_config_save(&a->cfg);
                a->screen = SCR_HOME;
                a->need_redraw = 1;
            } else if (act == GZ_ACT_ENTER || act == GZ_ACT_LEFT || act == GZ_ACT_RIGHT) {
                int dir = act == GZ_ACT_LEFT ? -1 : 1;
                if (a->set_sel != 3) a->confirm_migrate = 0;
                switch (a->set_sel) {
                    case 1: {
                        int v = !gz_config_int(&a->cfg, "scan_on_start", 1);
                        gz_config_set_int(&a->cfg, "scan_on_start", v);
                        break;
                    }
                    case 2:
                        gz_app_rescan(a);
                        break;
                    case 3:
                        /* migracja per-gra: najpierw potwierdzenie (TTL
                         * statusu), potem backup → ruch → manifest → rescan */
                        if (!a->confirm_migrate || a->status_ttl_s <= 0) {
                            a->confirm_migrate = 1;
                            gz_app_set_status(a, T("Enter again: backup, then organize",
                                                   "Jeszcze raz Enter: kopia, potem porządkowanie"));
                        } else {
                            a->confirm_migrate = 0;
                            gz_migrate_result mr;
                            if (gz_migrate_organize(&mr) == 0) {
                                gz_app_set_status(a,
                                    T("Organized: %d moved, %d dirs (backup OK)",
                                      "Uporządkowano: %d pl., %d kat. (kopia OK)"),
                                    mr.moved, mr.dirs_made);
                                gz_app_rescan(a);
                            } else {
                                gz_app_set_status(a,
                                    T("Organize failed (backup error)",
                                      "Błąd porządkowania (kopia)"));
                            }
                        }
                        break;
                    case 4:
                        a->folder_sel = 0;
                        a->folder_count = 0;
                        a->screen = SCR_FOLDERS;
                        break;
                    case 5: {
                        /* żądanie: przeglądanie backupów w folderze */
                        char bdir[560];
                        snprintf(bdir, sizeof bdir, "%s/Backups", a->paths.games);
                        browser_open(a, bdir, T("Backups", "Backupy"), SCR_SETTINGS);
                        break;
                    }
                    case 7: {
                        int v = gz_config_int(&a->cfg, "performance.fps_limit", 0);
                        v = v == 0 ? 30 : (v == 30 ? 60 : 0);
                        if (dir < 0) v = v == 0 ? 60 : (v == 60 ? 30 : 0);
                        gz_config_set_int(&a->cfg, "performance.fps_limit", v);
                        break;
                    }
                    case 8: {
                        int v = !gz_config_int(&a->cfg, "performance.vsync", 0);
                        gz_config_set_int(&a->cfg, "performance.vsync", v);
                        break;
                    }
                    case 9: {
                        int v = gz_config_int(&a->cfg, "performance.audio_buffer", 1024);
                        v = v == 512 ? 1024 : (v == 1024 ? 2048 : 512);
                        if (dir < 0) v = v == 512 ? 2048 : (v == 2048 ? 1024 : 512);
                        gz_config_set_int(&a->cfg, "performance.audio_buffer", v);
                        break;
                    }
                    case 10: {
                        int v = !gz_config_int(&a->cfg, "performance.show_stats", 1);
                        gz_config_set_int(&a->cfg, "performance.show_stats", v);
                        break;
                    }
                    case 11:
                        a->disp_sel = 0;
                        a->screen = SCR_DISPLAY;
                        break;
                    case 13: {
                        /* język: cykl en → pl → es → fr → zh → ja → en
                         * (natychmiast; zapis przy „Save config” jak reszta) */
                        static const char *const LANGS[] = { "en", "pl", "es", "fr", "zh", "ja" };
                        const char *cur = gz_config_str(&a->cfg, "ui.language", "en");
                        int idx = 0;
                        for (int i = 0; i < 6; i++)
                            if (!strcmp(cur, LANGS[i])) { idx = i; break; }
                        const char *next = LANGS[(idx + 1) % 6];
                        gz_config_set_str(&a->cfg, "ui.language", next);
                        gz_i18n_set(next);
                        gz_font_set_wide(!strcmp(next, "zh") || !strcmp(next, "ja"));
                        break;
                    }
                    case 14: {
                        /* czas ekranu startowego: off → 0.5 → 0.9 → 2 s */
                        static const int SPL[] = { 0, 500, 900, 2000 };
                        int cur = gz_config_int(&a->cfg, "ui.splash_ms", 900);
                        int idx = 2;
                        for (int i = 0; i < 4; i++)
                            if (SPL[i] == cur) { idx = i; break; }
                        idx = (idx + (dir < 0 ? 3 : 1)) % 4;
                        gz_config_set_int(&a->cfg, "ui.splash_ms", SPL[idx]);
                        break;
                    }
                    case 15: {
                        /* długość podpowiedzi „2× Esc" w grze: 1/2/3/5 s */
                        static const int ESH[] = { 1, 2, 3, 5 };
                        int cur = gz_config_int(&a->cfg, "ui.esc_hint_seconds", 2);
                        int idx = 1;
                        for (int i = 0; i < 4; i++)
                            if (ESH[i] == cur) { idx = i; break; }
                        idx = (idx + (dir < 0 ? 3 : 1)) % 4;
                        gz_config_set_int(&a->cfg, "ui.esc_hint_seconds", ESH[idx]);
                        break;
                    }
                    case 16:
                        a->screen = SCR_INPUTS;
                        break;
                    case 18:
                        a->screen = SCR_SYSTEM;
                        break;
                    case 19:
                        if (gz_config_save(&a->cfg) == 0)
                            gz_app_set_status(a, T("Config saved", "Zapisano config"));
                        else
                            gz_app_set_status(a, T("Config save failed",
                                                   "Błąd zapisu config"));
                        break;
                }
                a->need_redraw = 1;
            }
            break;

        case SCR_KEYBINDS:
            if (a->kb_search_on) {
                /* tryb wpisywania tekstu wyszukiwania */
                if (act == GZ_ACT_BACK) {
                    if (a->input.last_key == KEY_BACKSPACE) {
                        size_t l = strlen(a->kb_search);
                        if (l > 0) a->kb_search[l - 1] = 0;
                    } else {
                        a->kb_search[0] = 0;
                        a->kb_search_on = 0;
                    }
                } else if (act == GZ_ACT_ENTER) {
                    a->kb_search_on = 0;   /* filtr zostaje aktywny */
                } else if (act == GZ_ACT_BACKSPACE) {
                    size_t l = strlen(a->kb_search);
                    if (l > 0) a->kb_search[l - 1] = 0;
                } else if (act == GZ_ACT_CHAR &&
                           ev->ch >= 32 && ev->ch < 127) {
                    size_t l = strlen(a->kb_search);
                    if (l < sizeof a->kb_search - 1) {
                        a->kb_search[l] = (char)ev->ch;
                        a->kb_search[l + 1] = 0;
                    }
                }
                kb_update_filter(a);
                break;
            }
            if (act == GZ_ACT_UP) {
                a->kb_sel = (a->kb_sel + (a->kb_fcount > 0 ? a->kb_fcount : 1) - 1) %
                            (a->kb_fcount > 0 ? a->kb_fcount : 1);
            } else if (act == GZ_ACT_DOWN) {
                a->kb_sel = (a->kb_sel + 1) % (a->kb_fcount > 0 ? a->kb_fcount : 1);
            } else if (act == GZ_ACT_ENTER) {
                a->bind_capture = kb_action_index(a);
            } else if (act == GZ_ACT_BACK) {
                a->bind_capture = -1;
                if (a->kb_search[0]) {
                    a->kb_search[0] = 0;   /* najpierw wyczyść filtr */
                } else {
                    a->screen = SCR_DETAIL;
                }
                a->need_redraw = 1;
            } else if (a->input.last_key == KEY_BACKSPACE ||
                       a->input.last_key == KEY_DELETE) {
                const gz_game *g = detail_game(a);
                if (g && gz_keybinds_set(g->path, GZ_KB_BUTTONS[kb_action_index(a)], NULL) == 0)
                    gz_app_set_status(a, T("Default restored", "Przywrócono domyślny"));
            } else if (act == GZ_ACT_CHAR && ev->ch == '/') {
                /* wyszukiwarka klawisza/akcji (żądanie) */
                a->kb_search_on = 1;
                a->kb_search[0] = 0;
                a->kb_sel = 0;
                a->need_redraw = 1;
            }
            break;

        case SCR_PATHS:
            if (act == GZ_ACT_BACK) {
                a->screen = SCR_DETAIL;
                a->need_redraw = 1;
            }
            break;

        case SCR_SYSTEM:
            if (act == GZ_ACT_BACK || act == GZ_ACT_ENTER) {
                a->screen = SCR_SETTINGS;
                a->need_redraw = 1;
            }
            break;

        case SCR_SESSION:
            break; /* obsłużone wyżej */
        case SCR_SPLASH:
            break; /* obsłużone wyżej: dowolny klawisz = start */
    }
}

/* ---------------- tick ---------------- */

void gz_app_tick(gz_app *a) {
    time_t now = time(NULL);

    /* pady (Fala 5): hotplug — skan /dev/input co ~5 ticków */
    if (++a->input.pad_tick >= 5) {
        a->input.pad_tick = 0;
        char off[512];
        snprintf(off, sizeof off, "%s",
                 gz_config_str(&a->cfg, "input.pads_off", ""));
        if (gz_input_scan_pads(&a->input, off)) {
            apply_pad_maps(a);   /* mapa z configu także dla nowych padów */
            a->need_redraw = 1;
        }
    }

    /* splash: auto-start po ~3 s (w symulatorze ticki lecą w pętli wait) */
    if (a->screen == SCR_SPLASH) {
        if (--a->splash_ttl_s <= 0) {
            a->screen = SCR_HOME;
            a->need_redraw = 1;
        } else {
            a->need_redraw = 1;
        }
    }

    /* sesja gry */
    if (a->session.active) {
        int r = gz_session_poll(&a->session);
        if (r == 1) {
            gz_app_set_status(a, T("Game finished (code %d)", "Gra zakończona (kod %d)"), a->session.exit_status);
            gz_session_free(&a->session);
            if (a->screen == SCR_SESSION) a->screen = SCR_DETAIL;
            gz_app_load_list(a);
            a->need_redraw = 1;
        }
    }

    /* Status TTL liczony TEŻ w sesji gry: powiadomienie „Esc again”
     * (i samo potwierdzenie) wygasa po ~3 s — krótkie okno na
     * podwójne Esc. W sesji bez co-sekundowego redraw (audio):
     * odświeżenie tylko w chwili wygaśnięcia. */
    if (a->status_ttl_s > 0) {
        a->status_ttl_s--;
        if (a->status_ttl_s == 0) {
            a->status[0] = 0;
            a->confirm_stop = 0;        /* okno2-Esc zamknięte */
            a->confirm_remove = 0;
            a->confirm_quit = 0;
            a->need_redraw = 1;
        } else if (!a->session.active) {
            a->need_redraw = 1;
        }
    }

    /* Podczas aktywnej gry NIE odświeżamy UI co1 s (perf/status):
     * co-sekundowy render+flip to skok CPU, który dokłada się do
     * zacinania dźwięku. Wyjątek (żądanie): ekran sesji pokazuje CPU/RSS
     * emulatora — próbkowanie i odświeżenie co 2 s, tylko gdy ekran
     * sesji jest faktycznie widoczny. */
    if (a->session.active) {
        if (a->screen == SCR_SESSION &&
            gz_config_int(&a->cfg, "performance.show_stats", 1) &&
            now - a->session_proc_t >= 2) {
            a->session_proc_t = (long)now;
            if (gz_perf_proc((long)a->session.pid, &a->session_proc) == 0)
                a->need_redraw = 1;
        }
        return;
    }

    /* perf co 1 s */
    if (now - a->last_perf_s >= 1) {
        a->last_perf_s = (long)now;
        gz_perf_refresh();   /* cache1/s: system + CPU/RSS launchera */
        gz_perf_hist_push(gz_perf_cached()->cpu_percent);
        a->last_cpu = gz_perf_cached()->cpu_percent;
        a->need_redraw = 1;
    }
}

/* ---------------- init/free ---------------- */

int gz_app_init(gz_app *a, int sim_mode, const char *sim_dir, int no_scan) {
    memset(a, 0, sizeof *a);
    a->bind_capture = -1;
    a->sim_mode = sim_mode;
    if (sim_dir) snprintf(a->sim_dir, sizeof a->sim_dir, "%s", sim_dir);

    if (gz_paths_init(&a->paths) != 0) {
        fprintf(stderr, "gamehub-zero: brak $HOME / GAMEHUB_HOME\n");
        return -1;
    }

    char logdir[600];
    snprintf(logdir, sizeof logdir, "%s", a->paths.logs);
    gz_log_open(logdir, GZ_LOG_INFO, sim_mode ? 1 : 0);
    GZ_INFO("GameHub Zero %s start (sim=%d)", GZ_VERSION, sim_mode);

    char cfgpath[768];
    snprintf(cfgpath, sizeof cfgpath, "%s/config.json", a->paths.config);
    gz_config_load(&a->cfg, cfgpath);
    gz_i18n_set(gz_config_str(&a->cfg, "ui.language", "en"));
    /* zapisz domyślny config przy pierwszym starcie */
    if (!a->cfg.loaded) gz_config_save(&a->cfg);

    char dbpath[768];
    snprintf(dbpath, sizeof dbpath, "%s/library.db", a->paths.data);
    a->lib = gz_library_open(dbpath);
    if (!a->lib) return -1;

    /* deskryptory użytkownika */
    char bdir[768];
    snprintf(bdir, sizeof bdir, "%s/backends", a->paths.config);
    gz_backend_load_dir(bdir);
    gz_backend_probe_all_cfg(&a->cfg);

    gz_display_init(&a->disp, NULL);
    gz_display_set_prefer(&a->disp,
                          gz_config_str(&a->cfg, "display.mode", "auto"));
    gz_display_open_uevent(&a->disp);
    gz_display_open_fb(&a->disp);
    /* Canvas NIE jest spięty z fb: logika UI ma własny bufor, a
     * gz_display_present skaluje go na fb z ramką (pełny ekran HDMI). */
    int cw = gz_display_w(&a->disp), ch = gz_display_h(&a->disp);
    if (cw >= 960) { cw = 640; ch = 360; }   /* duży fb (HDMI): UI16:9, skala2 */
    a->canvas = gz_canvas_new(cw, ch);

    gz_input_init(&a->input);
    char km[768];
    snprintf(km, sizeof km, "%s/keymap.json", a->paths.config);
    gz_input_load_keymap(&a->input, km);
    apply_pad_maps(a);   /* konfigurowalna mapa przycisków pada (config) */

    if (!no_scan && gz_config_int(&a->cfg, "scan_on_start", 1)) {
        gz_scan_list sl;
        if (gz_scan(a->paths.games, &sl) == 0) {
            gz_library_sync(a->lib, &sl);
            gz_scan_list_free(&sl);
        }
    }
    gz_app_load_list(a);

    {
        /* splash: czas z configu ui.splash_ms (0 = pomiń ekran startowy) */
        int sms = gz_config_int(&a->cfg, "ui.splash_ms", 900);
        if (sms <= 0) {
            a->screen = SCR_HOME;
            a->splash_ttl_s = 0;
        } else {
            a->screen = SCR_SPLASH;
            a->splash_ttl_s = (sms + 999) / 1000;
            if (a->splash_ttl_s < 1) a->splash_ttl_s = 1;
        }
    }
    /* zh/ja: font szeroki CJK (glify 16×16) */
    {
        const char *lng = gz_config_str(&a->cfg, "ui.language", "en");
        gz_font_set_wide(!strcmp(lng, "zh") || !strcmp(lng, "ja"));
    }
    a->emu_info_sel = 0;
    a->browse_return = SCR_HOME;
    a->ed_return = SCR_HOME;
    a->home_sel = 0;
    a->running = 1;
    a->need_redraw = 1;
    a->last_perf_s = 0;
    return 0;
}

void gz_app_free(gz_app *a) {
    free(a->ed_buf);
    a->ed_buf = NULL;
    if (a->session.active) gz_session_stop(&a->session, 2000);
    gz_session_free(&a->session);
    gz_game_list_free(&a->list);
    gz_input_close(&a->input);
    gz_display_close(&a->disp);
    gz_canvas_free(a->canvas);
    gz_library_close(a->lib);
    gz_config_free(&a->cfg);
    gz_log_close();
}
