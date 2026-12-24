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

static int row_h(const gz_app *a) { return GZ_FONT_H * font_scale(a) + 6; }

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
    int th = GZ_FONT_H * sc;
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

    int top = GZ_FONT_H * sc + 6;
    int bottom = c->h - (GZ_FONT_H * sc + 6) - 4;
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

    int top = GZ_FONT_H * sc + 6;
    int bottom = c->h - (GZ_FONT_H * sc + 6) - 4;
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
    "nes", "snes", "gb", "gbc", "gba", "nds", "sms", "gg", "md",
    "ps1", "psp", "dos", "scummvm", "linux", "win", "other", "unknown", NULL
};

static const gz_game *detail_game(gz_app *a) {
    for (size_t i = 0; i < a->list.len; i++)
        if (a->list.items[i].id == a->detail_id) return &a->list.items[i];
    return NULL;
}

#define DETAIL_ROWS 8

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
    int y = GZ_FONT_H * sc + 6;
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
        if (ry + rh > c->h - (GZ_FONT_H * sc + 8)) break;
        if (i == a->detail_row) {
            gz_fill_rect(c, 0, ry, c->w, rh - 1, C_SEL);
            gz_vline(c, 0, ry, rh - 1, C_ACC);
        }
        char line[140];
        switch (i) {
            case 0:
                snprintf(line, sizeof line, T("Run game", "Uruchom grę"));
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
                snprintf(line, sizeof line, T("Keybinds (per game)", "Keybindy (na grę)"));
                break;
            case 5:
                snprintf(line, sizeof line, T("Backup saves", "Kopia zapisów"));
                break;
            case 6:
                snprintf(line, sizeof line, T("Paths (Enter)", "Ścieżki (Enter)"));
                break;
            default:
                snprintf(line, sizeof line, T("Back", "Wstecz"));
        }
        gz_draw_text_clip(c, 10, ry + 3, c->w - 16, line,
                          i == a->detail_row ? C_FG : C_DIM, sc);
    }
    /* podpowiedź BIOS (rekomendowany, nie wymagany) */
    const char *bios = gz_recommended_bios(g->platform);
    if (bios && y + DETAIL_ROWS * rh + rh < c->h - (GZ_FONT_H * sc + 6))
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

    int y = GZ_FONT_H * sc + 6;
    int avail = c->h - (GZ_FONT_H * sc + 6) - y;
    int vis = rh > 0 ? avail / rh : 1;
    if (vis < 1) vis = 1;
    int first = a->folder_sel < vis ? 0 : a->folder_sel - vis + 1;
    for (int i = first; i < n; i++) {
        int ry = y + (i - first) * rh;
        if (ry + rh > c->h - (GZ_FONT_H * sc + 6)) break;
        if (i == a->folder_sel) {
            gz_fill_rect(c, 0, ry, c->w, rh - 1, C_SEL);
            gz_vline(c, 0, ry, rh - 1, C_ACC);
        }
        int col = is_hdr[i] ? C_ACC : (i == a->folder_sel ? C_FG : C_DIM);
        gz_draw_text_clip(c, 4, ry + 3, c->w - 8, lines[i], col, sc);
    }
}

/* ---------------- EMU INFO (Fala 4: Enter na emulator → lokalizacja) --- */

static void draw_emu_info(gz_app *a) {
    gz_canvas *c = a->canvas;
    int sc = font_scale(a);
    int rh = row_h(a);
    size_t n = gz_backend_count();
    gz_backend *b = a->emul_sel >= 0 && (size_t)a->emul_sel < n
                        ? gz_backend_at((size_t)a->emul_sel) : NULL;
    draw_statusbar(a, b ? b->name : T("Emulator", "Emulator"),
                   T("F5=Refresh  Esc=Back", "F5=Odśwież  Esc=Wstecz"));
    if (!b) return;

    int y = GZ_FONT_H * sc + 6;
    char line[400];
    snprintf(line, sizeof line, "%s: %s", T("Status", "Status"),
             b->available ? "OK" : T("MISSING", "BRAK"));
    gz_draw_text_clip(c, 4, y, c->w - 8, line, b->available ? C_OK : C_WARN, sc);
    y += rh;
    if (b->available) {
        snprintf(line, sizeof line, "%s: %s", T("Path", "Ścieżka"), b->resolved);
        gz_draw_text_clip(c, 4, y, c->w - 8, line, C_FG, sc); y += rh;
        if (b->version[0]) {
            snprintf(line, sizeof line, "%s: %s", T("Version", "Wersja"), b->version);
            gz_draw_text_clip(c, 4, y, c->w - 8, line, C_DIM, sc); y += rh;
        }
    } else {
        snprintf(line, sizeof line, T("Install: apt install %s",
                                      "Instalacja: apt install %s"),
                 b->exe ? b->exe : "?");
        gz_draw_text_clip(c, 4, y, c->w - 8, line, C_WARN, sc); y += rh;
    }
    if (b->notes) {
        snprintf(line, sizeof line, "%s", b->notes);
        gz_draw_text_clip(c, 4, y, c->w - 8, line, C_DIM, sc); y += rh;
    }
    if (b->platforms) {
        char pl[200]; pl[0] = 0;
        for (int i = 0; b->platforms[i]; i++) {
            if (i) strncat(pl, ", ", sizeof pl - strlen(pl) - 1);
            strncat(pl, b->platforms[i], sizeof pl - strlen(pl) - 1);
        }
        snprintf(line, sizeof line, "%s: %s", T("Platforms", "Platformy"), pl);
        gz_draw_text_clip(c, 4, y, c->w - 8, line, C_DIM, sc); y += rh;
    }
    const char *cd = gz_core_dir();
    snprintf(line, sizeof line, "%s: %s", T("Cores", "Rdzenie"),
             cd ? cd : "—");
    gz_draw_text_clip(c, 4, y, c->w - 8, line, C_DIM, sc); y += rh;
    const gz_paths *p = gz_paths_get();
    if (p) {
        snprintf(line, sizeof line, "%s: %s", T("Config", "Konfig"), p->config);
        gz_draw_text_clip(c, 4, y, c->w - 8, line, C_DIM, sc); y += rh;
    }
    if (b->custom) {
        gz_draw_text_clip(c, 4, y, c->w - 8,
                          T("Custom backend (user JSON)", "Backend własny (JSON)"),
                          C_ACC, sc);
    }
}

/* ---------------- SPLASH (Fala 4) ---------------- */

static void draw_splash(gz_app *a) {
    gz_canvas *c = a->canvas;
    int sc = font_scale(a);
    int th = GZ_FONT_H * sc;
    gz_fill_rect(c, 0, 0, c->w, c->h, C_BG);
    int y = c->h / 4;
    gz_draw_text(c, (c->w - (int)strlen("GameHub Zero") * 8 * sc) / 2, y,
                 "GameHub Zero", C_ACC, sc);
    y += th + 6;
    char ver[64];
    snprintf(ver, sizeof ver, "v%s", GZ_VERSION);
    gz_draw_text(c, (c->w - (int)strlen(ver) * 8 * sc) / 2, y, ver, C_FG, sc);
    y += th + 10;
    const char *sub = T("Retro games on Gh0stOS", "Gry retro na Gh0stOS");
    gz_draw_text(c, (c->w - (int)strlen(sub) * 8 * sc) / 2, y, sub, C_DIM, sc);
    y += th + 14;
    const char *hint = T("Any key = start", "Dowolny klawisz = start");
    gz_draw_text(c, (c->w - (int)strlen(hint) * 8 * sc) / 2, y, hint, C_DIM, sc);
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

    int y = GZ_FONT_H * sc + 6;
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

    int y = GZ_FONT_H * sc + 8;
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
                   T("Enter=Details  F5=Refresh  Esc=Back",
                     "Enter=Szczegóły  F5=Odśwież  Esc=Wstecz"));

    size_t n = gz_backend_count();
    int top = GZ_FONT_H * sc + 6;
    int visible = (c->h - top - (GZ_FONT_H * sc + 8)) / (rh + 4);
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
        else
            snprintf(l2, sizeof l2, T("Install: apt install %s", "Instalacja: apt install %s"), b->exe ? b->exe : "?");
        gz_draw_text_clip(c, 8, y + 1 + GZ_FONT_H * sc + 2, c->w - 16, l2, C_DIM, sc);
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

    int y = GZ_FONT_H * sc + 6;
    gz_draw_text_clip(c, 6, y, c->w - 12,
                      a->input.fd >= 0 ? a->input.devname : T("No evdev keyboard", "Brak klawiatury evdev"),
                      a->input.fd >= 0 ? C_OK : C_WARN, sc);
    y += rh;
    char l[160];
    if (a->input.fd >= 0) {
        snprintf(l, sizeof l, T("Device: %s", "Urządzenie: %s"), a->input.devpath);
        gz_draw_text_clip(c, 6, y, c->w - 12, l, C_DIM, sc);
    } else {
        snprintf(l, sizeof l, T("Device: (simulation --sim / stdin)", "Urządzenie: (symulacja --sim / stdin)"));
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
    if (y + rh < c->h - (GZ_FONT_H * sc + 6)) {
        gz_draw_text_clip(c, 6, y, c->w - 12,
                          T("Pad: A=Enter B=Esc Start=Menu X=F2 (fav)",
                            "Pad: A=Enter B=Esc Start=Menu X=F2 (ulubione)"),
                          C_DIM, sc);
        y += rh;
        gz_draw_text_clip(c, 6, y, c->w - 12,
                          T("Keymap: ~/Games/Config/keymap.json", "Mapowanie: ~/Games/Config/keymap.json"), C_DIM, sc);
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

    int y = GZ_FONT_H * sc + 6;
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
        if (ry + rh > c->h - (GZ_FONT_H * sc + 6)) break;
        if (i == a->disp_sel) {
            gz_fill_rect(c, 0, ry, c->w, rh - 1, C_SEL);
            gz_vline(c, 0, ry, rh - 1, C_ACC);
        }
        gz_draw_text_clip(c, 10, ry + 3, c->w - 16, rows[i],
                          i == a->disp_sel ? C_FG : C_DIM, sc);
    }
}

/* ---------------- SETTINGS ---------------- */

#define SET_ROWS 15
/* Wiersze-nagłówki (0, 5, 11) nie są akcjami — nawigacja je pomija. */
static int set_is_hdr(int i) { return i == 0 || i == 5 || i == 11; }

/* Wyświetlana nazwa języka (EN/PL/ES/FR — zh/ja odroczone: brak fontu CJK). */
static const char *lang_display(const char *code) {
    if (code && !strcmp(code, "pl")) return "Polski";
    if (code && !strcmp(code, "es")) return "Español";
    if (code && !strcmp(code, "fr")) return "Français";
    return "English";
}

static void draw_settings(gz_app *a) {
    gz_canvas *c = a->canvas;
    int sc = font_scale(a);
    int rh = row_h(a);
    draw_statusbar(a, T("Settings", "Ustawienia"), T("Enter/←→=Change  Esc=Back",
                                                     "Enter/←→=Zmień  Esc=Wstecz"));

    int y = GZ_FONT_H * sc + 6;
    char rows[SET_ROWS][88];
    int hdr[SET_ROWS];
    memset(hdr, 0, sizeof hdr);
    hdr[0] = hdr[5] = hdr[11] = 1;

    snprintf(rows[0], sizeof rows[0], T("-- Library & scanning --",
                                        "-- Biblioteka i skan --"));
    snprintf(rows[1], sizeof rows[1], T("Scan games at startup: %s",
                                        "Skanuj gry przy starcie: %s"),
             gz_config_int(&a->cfg, "scan_on_start", 1) ? T("yes", "tak")
                                                        : T("no", "nie"));
    snprintf(rows[2], sizeof rows[2], T("Scan now (Enter)", "Skanuj teraz (Enter)"));
    snprintf(rows[3], sizeof rows[3], T("Organize game files (Enter)",
                                        "Uporządkuj pliki gier (Enter)"));
    snprintf(rows[4], sizeof rows[4], T("Browse folders (Enter)",
                                        "Przeglądaj foldery (Enter)"));

    snprintf(rows[5], sizeof rows[5], T("-- Display & audio --",
                                        "-- Obraz i dźwięk --"));
    snprintf(rows[6], sizeof rows[6], T("FPS limit: %s", "Limit FPS: %s"),
             gz_config_int(&a->cfg, "performance.fps_limit", 0) == 0 ?
             T("unlimited", "bez limitu") :
             (gz_config_int(&a->cfg, "performance.fps_limit", 0) == 30 ? "30" : "60"));
    snprintf(rows[7], sizeof rows[7], "VSync: %s",
             gz_config_int(&a->cfg, "performance.vsync", 0) ? T("yes", "tak")
                                                            : T("no", "nie"));
    snprintf(rows[8], sizeof rows[8],
             T("Audio buffer: %d (~%d ms)", "Bufor audio: %d (~%d ms)"),
             gz_config_int(&a->cfg, "performance.audio_buffer", 1024),
             gz_config_int(&a->cfg, "performance.audio_buffer", 1024) / 4);
    snprintf(rows[9], sizeof rows[9], T("Stats on panel: %s",
                                        "Statystyki na panelu: %s"),
             gz_config_int(&a->cfg, "performance.show_stats", 1) ? T("yes", "tak")
                                                                 : T("no", "nie"));
    snprintf(rows[10], sizeof rows[10], T("Display (Enter)", "Wyświetlacz (Enter)"));

    snprintf(rows[11], sizeof rows[11], T("-- System & language --",
                                          "-- System i język --"));
    snprintf(rows[12], sizeof rows[12], T("System Info (Enter)",
                                          "Informacje systemowe (Enter)"));
    snprintf(rows[13], sizeof rows[13], T("Save config (Enter)",
                                          "Zapisz config (Enter)"));
    snprintf(rows[14], sizeof rows[14], "%s: %s", T("Language", "Język"),
             lang_display(gz_config_str(&a->cfg, "ui.language", "en")));

    /* przewijanie pod kursor (15 wierszy > wysokość ekranu) */
    int avail = c->h - (GZ_FONT_H * sc + 6) - y;
    int vis = rh > 0 ? avail / rh : 1;
    if (vis < 1) vis = 1;
    int first = a->set_sel < vis ? 0 : a->set_sel - vis + 1;
    for (int i = first; i < SET_ROWS; i++) {
        int ry = y + (i - first) * rh;
        if (ry + rh > c->h - (GZ_FONT_H * sc + 6)) break;
        if (i == a->set_sel) {
            gz_fill_rect(c, 0, ry, c->w, rh - 1, C_SEL);
            gz_vline(c, 0, ry, rh - 1, C_ACC);
        }
        int col = hdr[i] ? C_ACC : (i == a->set_sel ? C_FG : C_DIM);
        gz_draw_text_clip(c, hdr[i] ? 4 : 10, ry + 3, c->w - 16, rows[i], col, sc);
    }
}

/* ---------------- SYSTEM INFO ---------------- */

static void draw_system(gz_app *a) {
    gz_canvas *c = a->canvas;
    int sc = font_scale(a);
    int rh = row_h(a);
    draw_statusbar(a, T("System Info", "Informacje systemowe"), T("Esc=Back", "Esc=Wstecz"));

    struct utsname un;
    uname(&un);
    const gz_perf_sample *ps = gz_perf_cached();

    long free_mb = -1;
    struct statvfs sv;
    if (statvfs(a->paths.games, &sv) == 0)
        free_mb = (long)((unsigned long long)sv.f_bavail * sv.f_frsize / (1024 * 1024));

    char cpu[64] = "?";
    FILE *f = fopen("/proc/cpuinfo", "r");
    if (f) {
        char line[256];
        while (fgets(line, sizeof line, f)) {
            if (!strncmp(line, "Model", 5) || !strncmp(line, "model name", 10)) {
                char *colon = strchr(line, ':');
                if (colon) {
                    snprintf(cpu, sizeof cpu, "%s", colon + 2);
                    char *nl = strchr(cpu, '\n');
                    if (nl) *nl = 0;
                    gz_trim(cpu);
                }
                break;
            }
        }
        fclose(f);
    }

    gz_lib_stats st;
    memset(&st, 0, sizeof st);
    if (a->lib) gz_library_stats(a->lib, &st);

    int y = GZ_FONT_H * sc + 6;
    char l[200];
    const char *lines[9];
    lines[0] = T("GameHub Zero " GZ_VERSION " (stage 2)",
                 "GameHub Zero " GZ_VERSION " (ETAP 2)");
    lines[1] = lines[2] = lines[3] = lines[4] = lines[5] = lines[6] = lines[7] = NULL;
    lines[8] = NULL;
    char b_cpu[96], b_mem[96], b_up[96], b_st[96], b_g[96], b_os[96];
    snprintf(b_cpu, sizeof b_cpu, "CPU: %s", cpu);
    snprintf(b_mem, sizeof b_mem, T("RAM: %ld / %ld MB free", "RAM: %ld / %ld MB wolnych"),
             ps->mem_avail_kb / 1024, ps->mem_total_kb / 1024);
    snprintf(b_up, sizeof b_up, "Uptime: %lds   Load: %.2f", ps->uptime_s, ps->cpu_1m);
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
    snprintf(b_pwr, sizeof b_pwr,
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
    }
    if (g_dialog_open) draw_dialog(a);
    gz_display_present(&a->disp, a->canvas->px, a->canvas->w, a->canvas->h);
    a->need_redraw = 0;
}

/* ---------------- uruchamianie gry ---------------- */

void gz_app_launch(gz_app *a, const gz_game *g) {
    if (!g) return;
    const char *bid = gz_backend_pick(g->platform, g->backend, &a->cfg);
    if (!bid) {
        gz_app_dialog(a, T("No backend", "Brak backendu"),
                      T("Platform %s has no assigned emulator.", "Platforma %s nie ma przypisanego emulatora."),
                      gz_platform_display_name(g->platform));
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
        gz_backend_probe_all();
        b = gz_backend_by_id(bid);
        if (!b) return;
    }
    if (b->exe && !b->available) {
        gz_app_dialog(a, T("No emulator", "Brak emulatora"), "%s: apt install %s", b->name, b->exe);
        g_dialog_open = 1;
        return;
    }
    /* RetroArch bez rdzenia nie odpali gry — sprawdź plik *.so teraz */
    if (b->id && !strcmp(b->id, "retroarch")) {
        const char *core = gz_core_for_platform(&a->cfg, g->platform);
        if (core) {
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

    int brc = gz_backend_build_argv(b, g->path, g->platform, g->name, &a->cfg, &argv);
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
    gz_library_record_play(a->lib, g->id);
    a->screen = SCR_SESSION;
    a->need_redraw = 1;
    GZ_INFO("launch: %s przez %s", g->name, b->id);
}

/* ---------------- KEYBINDY PER GRA ---------------- */

#define KB_COUNT 16
static const char *const KB_LABELS[KB_COUNT] = {
    "A", "B", "Y", "X", "L", "R", "Start", "Select",
    "Up", "Down", "Left", "Right",
    "L2", "R2", "L3", "R3"   /* bez domyślnego klawisza — „-” */
};

static void draw_keybinds(gz_app *a) {
    gz_canvas *c = a->canvas;
    int sc = font_scale(a);
    int rh = row_h(a);
    int th = GZ_FONT_H * sc;
    const gz_game *g = detail_game(a);
    if (a->bind_capture >= 0)
        draw_statusbar(a, T("Press a key...", "Naciśnij klawisz..."),
                       T("Esc=Cancel  Del=Default", "Esc=Anuluj  Del=Domyślny"));
    else
        draw_statusbar(a, g ? g->name : T("Keybinds", "Keybindy"),
                       T("Enter=Bind  Del=Default  Esc=Back",
                         "Enter=Przypisz  Del=Domyślny  Esc=Wstecz"));
    if (!g) {
        gz_draw_text(c, 10, th + 8, T("Game not found.", "Nie znaleziono gry."),
                     C_DIM, sc);
        return;
    }
    int y = th + 6;
    int bottom = c->h - (th + 4);
    int max = (bottom - y) / rh;
    if (max < 1) max = 1;
    int first = a->kb_sel < max ? 0 : a->kb_sel - max + 1;
    for (int i = first; i < KB_COUNT && i < first + max; i++) {
        int ry = y + (i - first) * rh;
        if (i == a->kb_sel) {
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
                          i == a->kb_sel ? C_FG : C_DIM, sc);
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
                    a->screen = it->screen;
                    a->need_redraw = 1;
                } else {
                    open_library(a, it);
                }
            }
            else if (act == GZ_ACT_QUIT || act == GZ_ACT_BACK) {
                a->running = 0;
            } else if (act == GZ_ACT_F10) {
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
                /* Fala 4: Enter → lokalizacja/konfiguracja emulatora */
                a->screen = SCR_EMU_INFO;
                a->need_redraw = 1;
            } else if (act == GZ_ACT_F5) {
                gz_backend_probe_all();
                gz_app_set_status(a, T("Detection refreshed", "Odświeżono detekcję"));
            }
            break;

        case SCR_EMU_INFO:
            if (act == GZ_ACT_BACK) {
                a->screen = SCR_EMULATORS;
                a->need_redraw = 1;
            } else if (act == GZ_ACT_F5) {
                gz_backend_probe_all();
                gz_app_set_status(a, T("Detection refreshed", "Odświeżono detekcję"));
            }
            break;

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
                    case 6: {
                        int v = gz_config_int(&a->cfg, "performance.fps_limit", 0);
                        v = v == 0 ? 30 : (v == 30 ? 60 : 0);
                        if (dir < 0) v = v == 0 ? 60 : (v == 60 ? 30 : 0);
                        gz_config_set_int(&a->cfg, "performance.fps_limit", v);
                        break;
                    }
                    case 7: {
                        int v = !gz_config_int(&a->cfg, "performance.vsync", 0);
                        gz_config_set_int(&a->cfg, "performance.vsync", v);
                        break;
                    }
                    case 8: {
                        int v = gz_config_int(&a->cfg, "performance.audio_buffer", 1024);
                        v = v == 512 ? 1024 : (v == 1024 ? 2048 : 512);
                        if (dir < 0) v = v == 512 ? 2048 : (v == 2048 ? 1024 : 512);
                        gz_config_set_int(&a->cfg, "performance.audio_buffer", v);
                        break;
                    }
                    case 9: {
                        int v = !gz_config_int(&a->cfg, "performance.show_stats", 1);
                        gz_config_set_int(&a->cfg, "performance.show_stats", v);
                        break;
                    }
                    case 10:
                        a->disp_sel = 0;
                        a->screen = SCR_DISPLAY;
                        break;
                    case 12:
                        a->screen = SCR_SYSTEM;
                        break;
                    case 13:
                        if (gz_config_save(&a->cfg) == 0)
                            gz_app_set_status(a, T("Config saved", "Zapisano config"));
                        else
                            gz_app_set_status(a, T("Config save failed",
                                                   "Błąd zapisu config"));
                        break;
                    case 14: {
                        /* język: cykl en → pl → es → fr → en (natychmiast;
                         * zapis przy „Save config” jak reszta ustawień) */
                        static const char *const LANGS[] = { "en", "pl", "es", "fr" };
                        const char *cur = gz_config_str(&a->cfg, "ui.language", "en");
                        int idx = 0;
                        for (int i = 0; i < 4; i++)
                            if (!strcmp(cur, LANGS[i])) { idx = i; break; }
                        const char *next = LANGS[(idx + 1) % 4];
                        gz_config_set_str(&a->cfg, "ui.language", next);
                        gz_i18n_set(next);
                        break;
                    }
                }
                a->need_redraw = 1;
            }
            break;

        case SCR_KEYBINDS:
            if (act == GZ_ACT_UP)
                a->kb_sel = (a->kb_sel + KB_COUNT - 1) % KB_COUNT;
            else if (act == GZ_ACT_DOWN)
                a->kb_sel = (a->kb_sel + 1) % KB_COUNT;
            else if (act == GZ_ACT_ENTER)
                a->bind_capture = a->kb_sel;
            else if (act == GZ_ACT_BACK) {
                a->bind_capture = -1;
                a->screen = SCR_DETAIL;
                a->need_redraw = 1;
            } else if (a->input.last_key == KEY_BACKSPACE ||
                       a->input.last_key == KEY_DELETE) {
                const gz_game *g = detail_game(a);
                if (g && gz_keybinds_set(g->path, GZ_KB_BUTTONS[a->kb_sel], NULL) == 0)
                    gz_app_set_status(a, T("Default restored", "Przywrócono domyślny"));
            } else if (a->bind_capture < 0 &&
                       (act == GZ_ACT_CHAR || a->input.last_key)) {
                /* szukaj: naciśnięta litera/cyfra → następny wiersz, którego
                 * etykieta lub przypisany klawisz zaczyna się na ten znak */
                char ch = 0;
                if (act == GZ_ACT_CHAR) {
                    ch = (char)ev->ch;
                } else {
                    const char *nm = gz_ra_key_name(a->input.last_key);
                    if (nm && nm[0] && !nm[1]) ch = nm[0];
                }
                if (ch) {
                    if (ch >= 'A' && ch <= 'Z') ch = (char)(ch - 'A' + 'a');
                    const gz_game *g = detail_game(a);
                    for (int k = 1; k <= KB_COUNT; k++) {
                        int i = (a->kb_sel + k) % KB_COUNT;
                        char lab = KB_LABELS[i][0];
                        if (lab >= 'A' && lab <= 'Z') lab = (char)(lab - 'A' + 'a');
                        int match = (lab == ch);
                        if (!match && g) {
                            char bnd[32];
                            const char *use = NULL, dflt[32];
                            if (gz_keybinds_get(g->path, GZ_KB_BUTTONS[i], bnd, sizeof bnd) == 0)
                                use = bnd;
                            else {
                                const char *d = gz_keybinds_default(GZ_KB_BUTTONS[i]);
                                if (d) { snprintf((char *)dflt, sizeof dflt, "%s", d); use = dflt; }
                            }
                            if (use && use[0]) {
                                char u0 = use[0];
                                if (u0 >= 'A' && u0 <= 'Z') u0 = (char)(u0 - 'A' + 'a');
                                match = (u0 == ch);
                            }
                        }
                        if (match) { a->kb_sel = i; a->need_redraw = 1; break; }
                    }
                }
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
        if (gz_input_scan_pads(&a->input, off))
            a->need_redraw = 1;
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
            a->need_redraw = 1;
        } else if (!a->session.active) {
            a->need_redraw = 1;
        }
    }

    /* Podczas aktywnej gry NIE odświeżamy UI co1 s (perf/status):
     * co-sekundowy render+flip to skok CPU, który dokłada się do
     * zacinania dźwięku. Ekran sesji odświeża się na klawiszach. */
    if (a->session.active) return;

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
    gz_backend_probe_all();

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

    if (!no_scan && gz_config_int(&a->cfg, "scan_on_start", 1)) {
        gz_scan_list sl;
        if (gz_scan(a->paths.games, &sl) == 0) {
            gz_library_sync(a->lib, &sl);
            gz_scan_list_free(&sl);
        }
    }
    gz_app_load_list(a);

    a->screen = SCR_SPLASH;      /* Fala 4: ekran startowy (3 s, dowolny klawisz pomija) */
    a->splash_ttl_s = 3;
    a->home_sel = 0;
    a->running = 1;
    a->need_redraw = 1;
    a->last_perf_s = 0;
    return 0;
}

void gz_app_free(gz_app *a) {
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
