/* GameHub Zero — Input Manager: evdev klawiatury + mapowanie + wejście symulowane. */
#ifndef GZ_INPUT_H
#define GZ_INPUT_H

#include <stddef.h>

/* Akcje UI (niezależne od fizycznego klawisza — mapowanie w keymap.json). */
typedef enum {
    GZ_ACT_NONE = 0,
    GZ_ACT_UP, GZ_ACT_DOWN, GZ_ACT_LEFT, GZ_ACT_RIGHT,
    GZ_ACT_ENTER, GZ_ACT_BACK, GZ_ACT_MENU,
    GZ_ACT_F1, GZ_ACT_F2, GZ_ACT_F3, GZ_ACT_F4,
    GZ_ACT_F5, GZ_ACT_F6, GZ_ACT_F7, GZ_ACT_F8,
    GZ_ACT_F9, GZ_ACT_F10, GZ_ACT_F11, GZ_ACT_F12,
    GZ_ACT_CHAR,      /* znak w ev.ch */
    GZ_ACT_QUIT
} gz_action;

typedef struct {
    gz_action act;
    int pressed;       /* 1 = naciśnięty */
    int repeat;        /* 1 = auto-repeat */
    unsigned ch;       /* dla GZ_ACT_CHAR */
} gz_input_event;

#define GZ_MAX_DEVICES 8
#define GZ_MAX_PADS 4

/* Wykryty pad (Fala 5): evdev z BTN_SOUTH + EV_ABS, do4 szt., hotplug. */
typedef struct {
    int  fd;                 /* -1 = nieotwarty */
    int  enabled;            /*0 = wyłączony przez użytkownika (input.pads_off) */
    int  has_hat;            /*1 = ABS_HAT0X obecny (inaczej osie ABS_X/Y) */
    char devpath[160];
    char devname[128];
} gz_pad;

typedef struct {
    int  fd;                       /* otwarty węzeł evdev, -1 = brak */
    char devpath[160];
    char devname[128];
    int  map[768];                 /* KEY_* → gz_action (KEY_CNT<768) */
    int  shift;                    /* stan Shift */
    int  last_key;                 /* ostatni odczytany keycode (-1 = brak) */
    long last_key_t;               /* time() ostatniego naciśnięcia */
    /* lista wykrytych urządzeń wejściowych (dla UI Controllers) */
    int  ndev;
    char devices[GZ_MAX_DEVICES][2][128]; /* [i][0]=ścieżka, [i][1]=nazwa */

    /* pady (Fala 5) */
    int   npad;
    gz_pad pads[GZ_MAX_PADS];
    int   pad_tick;          /* licznik ticków → hotplug co ~5 s */
} gz_input;

int  gz_input_init(gz_input *in);                    /* skan + otwarcie klawiatury */
void gz_input_close(gz_input *in);
/* Nadpisanie mapowania: { "up": "KEY_UP", ... } (akcja → klawisz KEY_*). */
int  gz_input_load_keymap(gz_input *in, const char *path);
int  gz_input_save_keymap(const gz_input *in, const char *path);
int  gz_input_fd(const gz_input *in);

/* Czyta z evdev; zwraca liczbę zdarzeń. */
int  gz_input_read(gz_input *in, gz_input_event *out, int max);
/* Linia skryptu symulacji: "key up", "key enter", "key char:x", "key quit". */
int  gz_input_sim_line(const char *line, gz_input_event *out);

/* Skan padów: /dev/input/event* z BTN_SOUTH+EV_ABS (max GZ_MAX_PADS).
 * pads_off = ścieżki rozdzielone ';' wyłączone przez użytkownika.
 * Zwraca1, gdy lista padów się zmieniła (hotplug → redraw). */
int  gz_input_scan_pads(gz_input *in, const char *pads_off);
/* Mapowanie przycisku pada → akcja UI (testowalne). */
gz_action gz_pad_button_action(int btn);
/* Lista ścieżek „pads_off” (input.pads_off): has/add/del. */
int  gz_pads_off_has(const char *list, const char *path);
int  gz_pads_off_add(char *list, size_t n, const char *path);
int  gz_pads_off_del(char *list, size_t n, const char *path);

const char *gz_action_name(gz_action a);             /* "up","f5",… */
gz_action   gz_action_from_name(const char *name);
const char *gz_action_label(gz_action a);            /* etykieta UI: "↑","Enter",… */

#endif
