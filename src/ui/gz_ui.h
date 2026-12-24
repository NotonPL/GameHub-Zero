/* GameHub Zero — UI Engine: stany aplikacji, ekrany, pętla zdarzeń. */
#ifndef GZ_UI_H
#define GZ_UI_H

#include "../core/gz_paths.h"
#include "../core/gz_config.h"
#include "../core/gz_library.h"
#include "../core/gz_display.h"
#include "../core/gz_input.h"
#include "../core/gz_runner.h"
#include "gz_render.h"

#define GZ_VERSION "0.1.0"

typedef enum {
    SCR_HOME = 0,
    SCR_LIBRARY,
    SCR_DETAIL,
    SCR_EMULATORS,
    SCR_INPUTS,
    SCR_DISPLAY,
    SCR_SETTINGS,
    SCR_SYSTEM,
    SCR_SESSION,
    SCR_KEYBINDS,
    SCR_PATHS,
    SCR_SPLASH,
    SCR_FOLDERS,
    SCR_EMU_INFO
} gz_screen;

typedef struct gz_app {
    gz_paths   paths;
    gz_config  cfg;
    gz_library *lib;
    gz_display disp;
    gz_input   input;
    gz_canvas *canvas;

    gz_screen  screen;
    int        running;
    int        need_redraw;
    int        sim_mode;
    char       sim_dir[512];
    int        frame_no;

    /* HOME */
    int home_sel;

    /* LIBRARY */
    gz_game_list list;
    char  filter_platform[32];   /* "" = wszystkie (id platformy) */
    char  filter_group[32];      /* "" = wszystkie (Nintendo/Sega/…) */
    int   filter_fav;
    int   filter_recent;
    int   sel, scroll;

    /* DETAIL */
    long detail_id;
    int  detail_row;

    /* EMULATORS / DISPLAY / SETTINGS */
    int emul_sel, disp_sel, set_sel;

    /* CONTROLLERS (Fala 5) */
    int pad_sel;

    /* KEYBINDS (per gra) */
    int kb_sel;
    int bind_capture;              /* -1 = brak; inaczej indeks przycisku */

    /* SESSION */
    gz_session session;
    char  session_game[256];
    long  session_id;
    int   confirm_stop;
    long  session_start_s;

    /* status / dialog */
    char  status[160];
    int   status_ttl_s;
    int   confirm_migrate;      /* 1 = pierwszy Enter „Uporządkuj” za nami */
    int   splash_ttl_s;         /* splash: sekundy do auto-startu */
    int   folder_sel, folder_count; /* przeglądarka folderów */
    char  dialog_title[64];
    char  dialog_text[256];

    /* tick */
    long  last_perf_s;
    double last_cpu;
} gz_app;

int  gz_app_init(gz_app *a, int sim_mode, const char *sim_dir, int no_scan);
void gz_app_free(gz_app *a);
void gz_app_draw(gz_app *a);
void gz_app_key(gz_app *a, const gz_input_event *ev);
void gz_app_tick(gz_app *a);                 /* ~1× na sekundę */
void gz_app_set_status(gz_app *a, const char *fmt, ...);
void gz_app_dialog(gz_app *a, const char *title, const char *fmt, ...);
int  gz_app_load_list(gz_app *a);
/* Pełny skan ~/Games + sync bazy + odświeżenie listy (settings / inotify). */
int  gz_app_rescan(gz_app *a);
void gz_app_launch(gz_app *a, const gz_game *g);

#endif
