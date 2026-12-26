#include "gz_input.h"
#include "gz_util.h"
#include "gz_log.h"
#include "gz_json.h"
#include "gz_i18n.h"

int gz_input_keycode_from_name(const char *name);
int gz_input_keyname_from_code(int code, char *out, size_t outsz);

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <dirent.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
#include <time.h>
#include <sys/ioctl.h>
#include <linux/input.h>

/* ---------------- nazwy akcji ---------------- */

static const struct { const char *name; gz_action act; } ACTION_NAMES[] = {
    { "up", GZ_ACT_UP }, { "down", GZ_ACT_DOWN },
    { "left", GZ_ACT_LEFT }, { "right", GZ_ACT_RIGHT },
    { "enter", GZ_ACT_ENTER }, { "back", GZ_ACT_BACK }, { "menu", GZ_ACT_MENU },
    { "f1", GZ_ACT_F1 }, { "f2", GZ_ACT_F2 }, { "f3", GZ_ACT_F3 }, { "f4", GZ_ACT_F4 },
    { "f5", GZ_ACT_F5 }, { "f6", GZ_ACT_F6 }, { "f7", GZ_ACT_F7 }, { "f8", GZ_ACT_F8 },
    { "f9", GZ_ACT_F9 }, { "f10", GZ_ACT_F10 }, { "f11", GZ_ACT_F11 }, { "f12", GZ_ACT_F12 },
    { "char", GZ_ACT_CHAR }, { "quit", GZ_ACT_QUIT },
    { "backspace", GZ_ACT_BACKSPACE },
    /* aliasy skryptów symulatora: fav/favorite = F2 (przełącz ulubione) */
    { "fav", GZ_ACT_F2 }, { "favorite", GZ_ACT_F2 },
    { NULL, GZ_ACT_NONE }
};

const char *gz_action_name(gz_action a) {
    for (int i = 0; ACTION_NAMES[i].name; i++)
        if (ACTION_NAMES[i].act == a) return ACTION_NAMES[i].name;
    return "none";
}

gz_action gz_action_from_name(const char *name) {
    if (!name) return GZ_ACT_NONE;
    for (int i = 0; ACTION_NAMES[i].name; i++)
        if (!strcmp(ACTION_NAMES[i].name, name)) return ACTION_NAMES[i].act;
    return GZ_ACT_NONE;
}

const char *gz_action_label(gz_action a) {
    switch (a) {
        case GZ_ACT_UP: return "↑";
        case GZ_ACT_DOWN: return "↓";
        case GZ_ACT_LEFT: return "←";
        case GZ_ACT_RIGHT: return "→";
        case GZ_ACT_ENTER: return "Enter";
        case GZ_ACT_BACK: return "Esc";
        case GZ_ACT_BACKSPACE: return "Backspace";
        case GZ_ACT_MENU: return "Menu";
        case GZ_ACT_F1: return "F1";
        case GZ_ACT_F2: return "F2";
        case GZ_ACT_F3: return "F3";
        case GZ_ACT_F4: return "F4";
        case GZ_ACT_F5: return "F5";
        case GZ_ACT_F6: return "F6";
        case GZ_ACT_F7: return "F7";
        case GZ_ACT_F8: return "F8";
        case GZ_ACT_F9: return "F9";
        case GZ_ACT_F10: return "F10";
        case GZ_ACT_F11: return "F11";
        case GZ_ACT_F12: return "F12";
        case GZ_ACT_QUIT: return T("Exit", "Wyjście");
        default: return "";
    }
}

/* ---------------- domyślne mapowanie ---------------- */

static void set_default_map(gz_input *in) {
    memset(in->map, 0, sizeof in->map);
    in->map[KEY_UP] = GZ_ACT_UP;
    in->map[KEY_DOWN] = GZ_ACT_DOWN;
    in->map[KEY_LEFT] = GZ_ACT_LEFT;
    in->map[KEY_RIGHT] = GZ_ACT_RIGHT;
    in->map[KEY_ENTER] = GZ_ACT_ENTER;
    in->map[KEY_KPENTER] = GZ_ACT_ENTER;
    in->map[KEY_SPACE] = GZ_ACT_ENTER;
    in->map[KEY_ESC] = GZ_ACT_BACK;
    in->map[KEY_BACKSPACE] = GZ_ACT_BACK;
    in->map[KEY_TAB] = GZ_ACT_MENU;
    in->map[KEY_F1] = GZ_ACT_F1;
    in->map[KEY_F2] = GZ_ACT_F2;
    in->map[KEY_F3] = GZ_ACT_F3;
    in->map[KEY_F4] = GZ_ACT_F4;
    in->map[KEY_F5] = GZ_ACT_F5;
    in->map[KEY_F6] = GZ_ACT_F6;
    in->map[KEY_F7] = GZ_ACT_F7;
    in->map[KEY_F8] = GZ_ACT_F8;
    in->map[KEY_F9] = GZ_ACT_F9;
    in->map[KEY_F10] = GZ_ACT_F10;
    in->map[KEY_F11] = GZ_ACT_F11;
    in->map[KEY_F12] = GZ_ACT_F12;
    /* Q jako skrót wyjścia z ekranu głównego */
    /* Strzałki na karcie leżą na warstwie Fn: wg kontraktu Gh0stOS
     * driver tłumaczy Fn+F/X/Z/C na KEY_UP/DOWN/LEFT/RIGHT. Bez Fn te
     * same klawisze wysyłają litery F/X/Z/C — mapujemy je identycznie,
     * żeby nawigacja działała bez trzymania Fn. UI nie ma pól tekstowych,
     * a gry czytają klawiaturę wprost z evdev (osobno), więc liter
     * w grach to nie rusza. */
    in->map[KEY_F] = GZ_ACT_UP;
    in->map[KEY_X] = GZ_ACT_DOWN;
    in->map[KEY_Z] = GZ_ACT_LEFT;
    in->map[KEY_C] = GZ_ACT_RIGHT;
}

/* ---------------- evdev ---------------- */

static int device_has_keys(const char *path) {
    int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) return -1;
    unsigned long evbit[2] = {0};
    if (ioctl(fd, EVIOCGBIT(0, sizeof evbit), evbit) != 0) { close(fd); return -1; }
    if (!(evbit[0] & (1UL << EV_KEY))) { close(fd); return -1; }
    unsigned long keybit[(KEY_MAX + 7) / 8 / sizeof(long) + 1] = {0};
    if (ioctl(fd, EVIOCGBIT(EV_KEY, sizeof keybit), keybit) != 0) { close(fd); return -1; }
    /* ma litery? (klawiatura) — nie puszczamy myszy/gamepada jako główne urządzenie */
    int has_letters = (keybit[KEY_A / 8 / sizeof(long)] &
                       (1UL << (KEY_A % (8 * sizeof(long))))) != 0;
    close(fd);
    return has_letters ? 1 : 0;
}

/* ---------------- pady (Fala 5) ---------------- */

/* ---------------- mapa przycisków pada (konfigurowalna) ---------------- */

static const int PAD_SLOT_BTNS[GZ_PAD_BTNS] = {
    BTN_SOUTH, BTN_EAST, BTN_NORTH, BTN_WEST,
    BTN_TL, BTN_TR, BTN_SELECT, BTN_START
};
static const char *const PAD_SLOT_NAMES[GZ_PAD_BTNS] = {
    "a", "b", "x", "y", "l", "r", "select", "start"
};
/* Domyślne akcje slotów — zgodne z historycznym gz_pad_button_action. */
static const gz_action PAD_SLOT_DEF[GZ_PAD_BTNS] = {
    GZ_ACT_ENTER, GZ_ACT_BACK, GZ_ACT_F2, GZ_ACT_NONE,
    GZ_ACT_F1, GZ_ACT_F3, GZ_ACT_F10, GZ_ACT_MENU
};

const char *gz_pad_slot_name(int slot) {
    return (slot >= 0 && slot < GZ_PAD_BTNS) ? PAD_SLOT_NAMES[slot] : "?";
}
int gz_pad_slot_button(int slot) {
    return (slot >= 0 && slot < GZ_PAD_BTNS) ? PAD_SLOT_BTNS[slot] : -1;
}
int gz_pad_button_slot(int btn) {
    for (int i = 0; i < GZ_PAD_BTNS; i++)
        if (PAD_SLOT_BTNS[i] == btn) return i;
    return -1;
}
gz_action gz_pad_default_act(int slot) {
    return (slot >= 0 && slot < GZ_PAD_BTNS) ? PAD_SLOT_DEF[slot] : GZ_ACT_NONE;
}

gz_action gz_pad_button_action(int btn) {
    int slot = gz_pad_button_slot(btn);
    return slot >= 0 ? PAD_SLOT_DEF[slot] : GZ_ACT_NONE;
}

int gz_padmap_parse(const char *s, int act[8]) {
    if (!act) return -1;
    for (int i = 0; i < GZ_PAD_BTNS; i++) act[i] = (int)PAD_SLOT_DEF[i];
    if (!s || !*s || !strcmp(s, "default")) return 0;
    int set = 0;
    char buf[256];
    snprintf(buf, sizeof buf, "%s", s);
    char *save = NULL;
    for (char *tok = strtok_r(buf, ";", &save); tok; tok = strtok_r(NULL, ";", &save)) {
        char *eq = strchr(tok, '=');
        if (!eq) continue;
        *eq = 0;
        gz_trim(tok);
        gz_trim(eq + 1);
        int slot = -1;
        for (int i = 0; i < GZ_PAD_BTNS; i++)
            if (!strcmp(tok, PAD_SLOT_NAMES[i])) { slot = i; break; }
        if (slot < 0) continue;
        if (!strcmp(eq + 1, "none")) act[slot] = GZ_ACT_NONE;
        else {
            gz_action a = gz_action_from_name(eq + 1);
            if (a == GZ_ACT_NONE) continue;
            act[slot] = (int)a;
        }
        set++;
    }
    return set;
}

void gz_padmap_format(const int act[8], char *out, size_t n) {
    if (!out || !n) return;
    out[0] = 0;
    size_t used = 0;
    for (int i = 0; i < GZ_PAD_BTNS; i++) {
        const char *an = act && act[i] != GZ_ACT_NONE
                             ? gz_action_name((gz_action)act[i]) : "none";
        int w = snprintf(out + used, n - used, "%s%s=%s",
                         i ? ";" : "", PAD_SLOT_NAMES[i], an);
        if (w < 0 || (size_t)w >= n - used) break;
        used += (size_t)w;
    }
}

void gz_padmap_key(const char *devname, char *out, size_t n) {
    char safe[128];
    size_t j = 0;
    for (const char *c = devname ? devname : "pad"; *c && j < sizeof safe - 1; c++) {
        char ch = *c;
        if (!((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
              (ch >= '0' && ch <= '9')))
            ch = '_';
        safe[j++] = ch;
    }
    safe[j] = 0;
    snprintf(out, n, "input.pad_map.%s", safe[0] ? safe : "pad");
}

const char *gz_pad_action_label(int act) {
    if (act == GZ_ACT_NONE) return T("(none)", "(brak)");
    return gz_action_label((gz_action)act);
}

int gz_input_set_pad_map(gz_input *in, int pad, const int act[8]) {
    if (!in || !act) return -1;
    if (pad < 0) {
        for (int i = 0; i < GZ_PAD_BTNS; i++) in->pad_def_act[i] = act[i];
        for (int p = 0; p < in->npad; p++)
            for (int i = 0; i < GZ_PAD_BTNS; i++)
                in->pads[p].btn_act[i] = act[i];
        return 0;
    }
    if (pad >= in->npad) return -1;
    for (int i = 0; i < GZ_PAD_BTNS; i++) in->pads[pad].btn_act[i] = act[i];
    return 0;
}

int gz_input_get_pad_map(const gz_input *in, int pad, int act[8]) {
    if (!in || !act) return -1;
    const int *src;
    if (pad < 0) src = in->pad_def_act;
    else if (pad < in->npad) src = in->pads[pad].btn_act;
    else return -1;
    for (int i = 0; i < GZ_PAD_BTNS; i++) act[i] = src[i];
    return 0;
}

int gz_pads_off_has(const char *list, const char *path) {
    if (!list || !path || !*path) return 0;
    const char *p = list;
    size_t pl = strlen(path);
    while (*p) {
        const char *sep = strchr(p, ';');
        size_t len = sep ? (size_t)(sep - p) : strlen(p);
        if (len == pl && !strncmp(p, path, pl)) return 1;
        if (!sep) break;
        p = sep + 1;
    }
    return 0;
}

int gz_pads_off_add(char *list, size_t n, const char *path) {
    if (!list || !n || !path || !*path || !memchr(list, 0, n)) return -1;
    if (gz_pads_off_has(list, path)) return 0;
    size_t len = strlen(list);
    size_t path_len = strlen(path);
    size_t separator = (len && list[len - 1] != ';') ? 1 : 0;
    /* Najpierw sprawdzamy całość: separator + path + NUL. Nie wolno
     * dopisać separatora, jeśli późniejsza operacja ma się nie powieść. */
    if (len >= n || separator >= n - len) return -1;
    size_t remaining = n - len - separator;
    if (path_len >= remaining) return -1;
    if (separator) {
        list[len++] = ';';
        list[len] = 0;
    }
    memmove(list + len, path, path_len + 1);
    return 0;
}

int gz_pads_off_del(char *list, size_t n, const char *path) {
    if (!list || !n) return -1;
    if (!path || !*path || !gz_pads_off_has(list, path)) return 0;
    char out[512];
    out[0] = 0;
    const char *p = list;
    size_t pl = strlen(path);
    while (*p) {
        const char *sep = strchr(p, ';');
        size_t len = sep ? (size_t)(sep - p) : strlen(p);
        if (!(len == pl && !strncmp(p, path, pl))) {
            if (out[0]) strncat(out, ";", sizeof out - strlen(out) - 1);
            strncat(out, p, len < sizeof out - strlen(out) - 1
                               ? len : sizeof out - strlen(out) - 1);
        }
        if (!sep) break;
        p = sep + 1;
    }
    snprintf(list, n, "%s", out);
    return 0;
}

/* Czy event* to pad? EV_KEY z BTN_SOUTH + EV_ABS (hat lub osie). */
static int device_is_pad(const char *path, char *name_out, size_t nsz,
                         int *has_hat) {
    int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) return 0;
    unsigned long evbit[2] = {0};
    if (ioctl(fd, EVIOCGBIT(0, sizeof evbit), evbit) != 0) { close(fd); return 0; }
    if (!(evbit[0] & (1UL << EV_KEY)) || !(evbit[0] & (1UL << EV_ABS))) {
        close(fd); return 0;
    }
    unsigned long keybit[(KEY_MAX + 7) / 8 / sizeof(long) + 1] = {0};
    if (ioctl(fd, EVIOCGBIT(EV_KEY, sizeof keybit), keybit) == 0) {
        if (!(keybit[BTN_SOUTH / 8 / sizeof(long)] &
              (1UL << (BTN_SOUTH % (8 * sizeof(long)))))) { close(fd); return 0; }
    }
    unsigned long absbit[(ABS_MAX + 7) / 8 / sizeof(long) + 1] = {0};
    *has_hat = 0;
    if (ioctl(fd, EVIOCGBIT(EV_ABS, sizeof absbit), absbit) == 0)
        *has_hat = (absbit[ABS_HAT0X / 8 / sizeof(long)] &
                    (1UL << (ABS_HAT0X % (8 * sizeof(long))))) != 0;
    if (name_out && nsz) {
        char nm[128] = "?";
        ioctl(fd, EVIOCGNAME(sizeof nm - 1), nm);
        snprintf(name_out, nsz, "%s", nm);
    }
    close(fd);
    return 1;
}

int gz_input_scan_pads(gz_input *in, const char *pads_off) {
    if (!in) return 0;
    gz_pad fresh[GZ_MAX_PADS];
    int n = 0;
    char before[GZ_MAX_PADS][160];
    int nbefore = in->npad;
    for (int i = 0; i < nbefore; i++)
        snprintf(before[i], sizeof before[i], "%s", in->pads[i].devpath);

    DIR *d = opendir("/dev/input");
    if (d) {
        struct dirent *e;
        while ((e = readdir(d)) && n < GZ_MAX_PADS) {
            if (!gz_starts_with(e->d_name, "event")) continue;
            char path[256];
            snprintf(path, sizeof path, "/dev/input/%s", e->d_name);
            /* klawiatura głównym urządzeniem — nie padem */
            if (in->devpath[0] && !strcmp(path, in->devpath)) continue;
            int hat = 0;
            if (device_is_pad(path, fresh[n].devname, sizeof fresh[n].devname,
                              &hat) != 1)
                continue;
            /* ten sam path co wcześniej → zachowaj otwarty fd i mapę */
            int fd = -1;
            int old_map[GZ_PAD_BTNS];
            int have_old = 0;
            for (int i = 0; i < nbefore; i++) {
                if (!strcmp(in->pads[i].devpath, path)) {
                    fd = in->pads[i].fd;
                    in->pads[i].fd = -1; /* oznacz: przeniesiony */
                    memcpy(old_map, in->pads[i].btn_act, sizeof old_map);
                    have_old = 1;
                    break;
                }
            }
            if (fd < 0)
                fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
            if (fd < 0) continue;
            fresh[n].fd = fd;
            fresh[n].enabled = !gz_pads_off_has(pads_off, path);
            fresh[n].has_hat = hat;
            if (have_old)
                memcpy(fresh[n].btn_act, old_map, sizeof old_map);
            else
                memcpy(fresh[n].btn_act, in->pad_def_act, sizeof fresh[n].btn_act);
            snprintf(fresh[n].devpath, sizeof fresh[n].devpath, "%s", path);
            n++;
        }
        closedir(d);
    }
    /* zamknij pady, których już nie ma */
    for (int i = 0; i < nbefore; i++)
        if (in->pads[i].fd >= 0) { close(in->pads[i].fd); in->pads[i].fd = -1; }

    int changed = (n != nbefore);
    if (!changed)
        for (int i = 0; i < n; i++)
            if (strcmp(before[i], fresh[i].devpath)) { changed = 1; break; }
    memset(in->pads, 0, sizeof in->pads);
    for (int i = 0; i < n; i++) in->pads[i] = fresh[i];
    in->npad = n;
    if (n && !changed) changed = 0;
    if (changed) GZ_INFO("input: pady = %d (hotplug)", n);
    return changed;
}

int gz_input_init(gz_input *in) {
    memset(in, 0, sizeof *in);
    in->fd = -1;
    in->last_key = -1;
    in->last_key_t = 0;
    set_default_map(in);
    for (int i = 0; i < GZ_PAD_BTNS; i++)
        in->pad_def_act[i] = (int)gz_pad_default_act(i);

    /* Wybór urządzenia wg reguły gh0st-app4: env → dwie stałe ścieżki.
     * Ostatnia deska: skan event* z kontrolą liter — TYLKO gdy ścieżki
     * kontraktu nie istnieją (żeby klawiatura działała też tam, gdzie
     * udev nie utworzył symlinków); zgłaszane jako WARN w logu.
     * Otwartej ścieżki kontraktu NIE odrzucamy (poprzednia wersja
     * wymagała KEY_A i padła na urządzeniu użytkownika). */
    const char *env = getenv("LV_LINUX_KEYBOARD_DEVICE");
    if (!env) env = getenv("APPLAUNCH_LINUX_KEYBOARD_DEVICE");

    char cands[8][256];
    const char *srcs[8];
    int nc = 0;
    if (env && *env && nc < 8) {
        snprintf(cands[nc], sizeof cands[0], "%s", env);
        srcs[nc] = "env LV_LINUX_KEYBOARD_DEVICE";
        nc++;
    }
    static const char *FIXED[] = {
        "/dev/input/cardputer-zero-internal",
        "/dev/input/by-path/platform-3f804000.i2c-event",
        NULL
    };
    for (int i = 0; FIXED[i] && nc < 8; i++) {
        if (access(FIXED[i], R_OK) == 0) {
            snprintf(cands[nc], sizeof cands[0], "%s", FIXED[i]);
            srcs[nc] = "fixed path";
            nc++;
        }
    }

    int chosen = -1;
    for (int i = 0; i < nc && chosen < 0; i++) {
        int fd = open(cands[i], O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd >= 0) {
            chosen = fd;
            snprintf(in->devpath, sizeof in->devpath, "%s", cands[i]);
            GZ_INFO("input: otwarto przez %s -> %s", srcs[i], cands[i]);
        } else {
            GZ_WARN("input: %s (%s) nie otwiera się: %s",
                    srcs[i], cands[i], strerror(errno));
        }
    }

    /* awaryjny skan — tylko gdy kontrakt nie dał urządzenia */
    if (chosen < 0) {
        DIR *d = opendir("/dev/input");
        if (d) {
            struct dirent *e;
            while ((e = readdir(d))) {
                if (!gz_starts_with(e->d_name, "event")) continue;
                char path[256];
                snprintf(path, sizeof path, "/dev/input/%s", e->d_name);
                if (device_has_keys(path) != 1) continue;
                int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
                if (fd >= 0) {
                    chosen = fd;
                    snprintf(in->devpath, sizeof in->devpath, "%s", path);
                    GZ_WARN("input: awaryjny skan event* -> %s (ścieżki kontraktu niedostępne)", path);
                    break;
                }
            }
            closedir(d);
        }
    }

    in->fd = chosen;
    if (in->fd >= 0) {
        char name[128] = "?";
        ioctl(in->fd, EVIOCGNAME(sizeof name - 1), name);
        snprintf(in->devname, sizeof in->devname, "%s", name);
        snprintf(in->devices[0][0], sizeof in->devices[0], "%s", in->devpath);
        snprintf(in->devices[0][1], sizeof in->devices[0], "%s", in->devname);
        in->ndev = 1;
        unsigned long ev = 0;
        unsigned long keybit[(KEY_MAX + 7) / 8 / sizeof(long) + 1] = {0};
        ioctl(in->fd, EVIOCGBIT(0, sizeof ev), &ev);
        ioctl(in->fd, EVIOCGBIT(EV_KEY, sizeof keybit), keybit);
        int has_a = (keybit[KEY_A / 8 / sizeof(long)] &
                     (1UL << (KEY_A % (8 * sizeof(long))))) != 0;
        GZ_INFO("input: klawiatura %s (%s), typy=0x%lx, KEY_A=%s",
                in->devpath, in->devname, ev, has_a ? "tak" : "NIE");
        if (!has_a)
            GZ_WARN("input: urządzenie nie zgłasza KEY_A — sprawdź mapowanie na ekranie Kontrolery");
    } else {
        GZ_INFO("input: brak klawiatury (env=%s; brak też stałych ścieżek i urządzeń ze skanu) — wejście tylko --sim/stdin",
                env && *env ? env : "nieustawione");
    }
    return 0;
}

void gz_input_close(gz_input *in) {
    if (!in) return;
    if (in->fd >= 0) { close(in->fd); in->fd = -1; }
    for (int i = 0; i < in->npad; i++)
        if (in->pads[i].fd >= 0) { close(in->pads[i].fd); in->pads[i].fd = -1; }
    in->npad = 0;   /* wcześniej: fd padów zostawały otwarte do końca procesu */
}

int gz_input_fd(const gz_input *in) { return in->fd; }

static int key_to_action(const gz_input *in, int key) {
    if (key < 0 || key >= (int)(sizeof in->map / sizeof in->map[0])) return GZ_ACT_NONE;
    return in->map[key];
}

/* Litery: keycode'y evdev NIE są ciągłe (A=30, B=48, Q=16… — jawnie,
 * ten sam fakt co w tablicy RA_LETTERS w gz_keybinds.c). Wcześniejsze
 * `key >= KEY_A && key <= KEY_Z → 'a' + (key - KEY_A)` dawało ŚMIECI:
 * S→'b', Z→'o', a B/Q/W/… w ogóle nie generowały znaku. */
static const struct { int code; char ch; } KBD_LETTERS[] = {
    { KEY_A, 'a' }, { KEY_B, 'b' }, { KEY_C, 'c' }, { KEY_D, 'd' },
    { KEY_E, 'e' }, { KEY_F, 'f' }, { KEY_G, 'g' }, { KEY_H, 'h' },
    { KEY_I, 'i' }, { KEY_J, 'j' }, { KEY_K, 'k' }, { KEY_L, 'l' },
    { KEY_M, 'm' }, { KEY_N, 'n' }, { KEY_O, 'o' }, { KEY_P, 'p' },
    { KEY_Q, 'q' }, { KEY_R, 'r' }, { KEY_S, 's' }, { KEY_T, 't' },
    { KEY_U, 'u' }, { KEY_V, 'v' }, { KEY_W, 'w' }, { KEY_X, 'x' },
    { KEY_Y, 'y' }, { KEY_Z, 'z' },
};

/* Kod evdev → znak ASCII. Używany zarówno w trybie zwykłym (dla liter
 * bez mapowania), jak i w edytorze/wyszukarce, gdzie mapowania nawigacyjne
 * nie mogą zasłaniać liter. */
static int key_to_char(const gz_input *in, int key) {
    int ch = 0;
    for (size_t i = 0; i < sizeof KBD_LETTERS / sizeof *KBD_LETTERS; i++) {
        if (KBD_LETTERS[i].code == key) { ch = KBD_LETTERS[i].ch; break; }
    }
    if (!ch) {
        if (key >= KEY_1 && key <= KEY_9) ch = '1' + (key - KEY_1);
        else switch (key) {
            case KEY_0: ch = '0'; break;
            case KEY_SPACE: ch = ' '; break;
            case KEY_BACKSPACE: ch = '\b'; break;
            case KEY_MINUS: ch = '-'; break;
            case KEY_EQUAL: ch = '='; break;
            case KEY_COMMA: ch = ','; break;
            case KEY_DOT: ch = '.'; break;
            case KEY_SLASH: ch = '/'; break;
            case KEY_SEMICOLON: ch = ';'; break;
            case KEY_APOSTROPHE: ch = '\''; break;
            case KEY_GRAVE: ch = '`'; break;
            case KEY_BACKSLASH: ch = '\\'; break;
            case KEY_LEFTBRACE: ch = '['; break;
            case KEY_RIGHTBRACE: ch = ']'; break;
            default: break;
        }
    }
    if (ch && in->shift) {
        if (ch >= 'a' && ch <= 'z') ch = ch - 'a' + 'A';
        else switch (key) {
            case KEY_1: ch = '!'; break; case KEY_2: ch = '@'; break;
            case KEY_3: ch = '#'; break; case KEY_4: ch = '$'; break;
            case KEY_5: ch = '%'; break; case KEY_6: ch = '^'; break;
            case KEY_7: ch = '&'; break; case KEY_8: ch = '*'; break;
            case KEY_9: ch = '('; break; case KEY_0: ch = ')'; break;
            case KEY_MINUS: ch = '_'; break; case KEY_EQUAL: ch = '+'; break;
            case KEY_COMMA: ch = '<'; break; case KEY_DOT: ch = '>'; break;
            case KEY_SLASH: ch = '?'; break; case KEY_SEMICOLON: ch = ':'; break;
            case KEY_APOSTROPHE: ch = '"'; break; case KEY_GRAVE: ch = '~'; break;
            case KEY_BACKSLASH: ch = '|'; break; case KEY_LEFTBRACE: ch = '{'; break;
            case KEY_RIGHTBRACE: ch = '}'; break;
            default: break;
        }
    }
    return ch;
}

static int key_keeps_action_in_text(int key) {
    switch (key) {
        case KEY_ENTER: case KEY_KPENTER: case KEY_ESC: case KEY_TAB:
        case KEY_UP: case KEY_DOWN: case KEY_LEFT: case KEY_RIGHT:
        case KEY_F1: case KEY_F2: case KEY_F3: case KEY_F4:
        case KEY_F5: case KEY_F6: case KEY_F7: case KEY_F8:
        case KEY_F9: case KEY_F10: case KEY_F11: case KEY_F12:
            return 1;
        default:
            return 0;
    }
}

static int read_kbd(gz_input *in, gz_input_event *out, int max) {
    if (in->fd < 0) return 0;
    struct input_event evs[32];
    ssize_t n = read(in->fd, evs, sizeof evs);
    if (n <= 0) return 0;
    int cnt = (int)(n / (ssize_t)sizeof(struct input_event));
    int got = 0;
    for (int i = 0; i < cnt && got < max; i++) {
        const struct input_event *e = &evs[i];
        if (e->type != EV_KEY) continue;
        int key = e->code;
        /* Shift MUSI śledzić też zwolnienie (value==0) — wcześniej release
         * był pomijany i shift zostawał „wciśnięty" na zawsze: po jednym
         * naciśnięciu wszystkie kolejne litery były WIELKIE. */
        if (key == KEY_LEFTSHIFT || key == KEY_RIGHTSHIFT) {
            in->shift = (e->value != 0);
            continue;
        }
        if (e->value == 0) continue;              /* release: ignorujemy */
        int repeat = (e->value == 2);
        in->last_key = key;
        in->last_key_t = (long)time(NULL);
        GZ_DEBUG("input: evdev key code=%d val=%d", key, e->value);

        gz_action act = key_to_action(in, key);
        if (in->text_input && !key_keeps_action_in_text(key))
            act = GZ_ACT_NONE;

        /* W edytorze/wyszukarce znaki mają pierwszeństwo przed akcjami,
         * inaczej Space=Enter i F/X/Z/C blokują pisanie. Enter, Esc, Tab
         * i strzałki nadal są akcjami nawigacyjnymi. */
        int ch = key_to_char(in, key);
        if (act == GZ_ACT_NONE && ch && ch != '\b') {
            gz_input_event *o = &out[got++];
            memset(o, 0, sizeof *o);
            o->act = GZ_ACT_CHAR;
            o->ch = (unsigned)ch;
            o->pressed = 1;
            o->repeat = repeat;
            continue;
        }
        if (in->text_input && ch == '\b') {
            gz_input_event *o = &out[got++];
            memset(o, 0, sizeof *o);
            o->act = GZ_ACT_BACKSPACE;
            o->pressed = 1;
            o->repeat = repeat;
            continue;
        }
        if (act == GZ_ACT_NONE) continue;
        gz_input_event *o = &out[got++];
        memset(o, 0, sizeof *o);
        o->act = act;
        o->pressed = 1;
        o->repeat = repeat;
    }
    return got;
}

int gz_input_read(gz_input *in, gz_input_event *out, int max) {
    if (!in || !out || max <= 0) return 0;
    int got = read_kbd(in, out, max);
    /* pady: read nieblokujące (fd O_NONBLOCK) — poll w main budzi na fd */
    for (int p = 0; p < in->npad && got < max; p++) {
        gz_pad *pd = &in->pads[p];
        if (!pd->enabled || pd->fd < 0) continue;
        struct input_event evs[32];
        ssize_t n = read(pd->fd, evs, sizeof evs);
        if (n <= 0) continue;
        int cnt = (int)(n / (ssize_t)sizeof(struct input_event));
        for (int i = 0; i < cnt && got < max; i++) {
            const struct input_event *e = &evs[i];
            gz_action act = GZ_ACT_NONE;
            if (e->type == EV_KEY && e->value == 1) {
                /* mapa KONFIGUROWALNA per pad (btn_act[slot]); dawniej
                 * na sztywno gz_pad_button_action — wielu kontrolerzy
                 * z różnymi układami nie dało się obsłużyć */
                int slot = gz_pad_button_slot(e->code);
                if (slot >= 0) act = (gz_action)pd->btn_act[slot];
            }
            else if (e->type == EV_ABS) {
                int v = e->value;
                if (pd->has_hat) {
                    if (e->code == ABS_HAT0X && v != 0)
                        act = v < 0 ? GZ_ACT_LEFT : GZ_ACT_RIGHT;
                    else if (e->code == ABS_HAT0Y && v != 0)
                        act = v < 0 ? GZ_ACT_UP : GZ_ACT_DOWN;
                } else {
                    if (e->code == ABS_X && (v < -20000 || v > 20000))
                        act = v < 0 ? GZ_ACT_LEFT : GZ_ACT_RIGHT;
                    else if (e->code == ABS_Y && (v < -20000 || v > 20000))
                        act = v < 0 ? GZ_ACT_UP : GZ_ACT_DOWN;
                }
            }
            if (act == GZ_ACT_NONE) continue;
            gz_input_event *o = &out[got++];
            memset(o, 0, sizeof *o);
            o->act = act;
            o->pressed = 1;
        }
    }
    return got;
}

/* ---------------- symulacja (stdin) ---------------- */

int gz_input_sim_line(const char *line, gz_input_event *out) {
    char buf[128];
    snprintf(buf, sizeof buf, "%s", line ? line : "");
    gz_trim(buf);
    if (gz_starts_with(buf, "key ")) {
        const char *rest = buf + 4;
        memset(out, 0, sizeof *out);
        out->pressed = 1;
        if (!strncmp(rest, "char:", 5)) {
            out->act = GZ_ACT_CHAR;
            out->ch = (unsigned char)rest[5];
            return 1;
        }
        out->act = gz_action_from_name(rest);
        return out->act != GZ_ACT_NONE;
    }
    return 0;
}

/* ---------------- keymap JSON ---------------- */

int gz_input_load_keymap(gz_input *in, const char *path) {
    char *text = NULL;
    if (gz_read_file(path, &text, NULL) != 0) return -1; /* brak = domyślne */
    char err[256];
    gz_json *j = gz_json_parse(text, strlen(text), err, sizeof err);
    free(text);
    if (!j) {
        GZ_WARN("keymap %s: %s", path, err);
        return -1;
    }
    /* format: { "KEY_UP": "up", ... }  (klawisz → akcja) lub odwrotnie —
     * akceptujemy oba: wartość znana jako akcja = klawisz→akcja,
     * klucz znany jako akcja = akcja→klawisz. */
    int n = (int)gz_json_len(j);
    for (int i = 0; i < n; i++) {
        const char *k = gz_json_key_at(j, (size_t)i);
        const char *v = gz_json_str(gz_json_at(j, (size_t)i), NULL);
        if (!k || !v) continue;
        /* wariant: {"up": "KEY_UP"}; nieznana akcja = pomiń (żeby
         * stary keymap.json nie wymazywał nowych domyślnych) */
        if (gz_starts_with(v, "KEY_")) {
            int key = gz_input_keycode_from_name(v);
            int act = gz_action_from_name(k);
            if (key > 0 && act != GZ_ACT_NONE && act != GZ_ACT_QUIT)
                in->map[key] = act; /* Q=exit wycofane */
        } else if (gz_starts_with(k, "KEY_")) {
            int key = gz_input_keycode_from_name(k);
            int act = gz_action_from_name(v);
            if (key > 0 && act != GZ_ACT_NONE && act != GZ_ACT_QUIT)
                in->map[key] = act; /* Q=exit wycofane */
        }
    }
    gz_json_free(j);
    GZ_INFO("keymap: wczytano %s", path);
    return 0;
}

/* KEY_* → kod; rozpoznajemy standardowe nazwy z linux/input-event-codes.h */
int gz_input_keycode_from_name(const char *name) {
    if (!name || !gz_starts_with(name, "KEY_")) return -1;
    static const struct { const char *n; int code; } TAB[] = {
        { "KEY_UP", KEY_UP }, { "KEY_DOWN", KEY_DOWN },
        { "KEY_LEFT", KEY_LEFT }, { "KEY_RIGHT", KEY_RIGHT },
        { "KEY_ENTER", KEY_ENTER }, { "KEY_KPENTER", KEY_KPENTER },
        { "KEY_SPACE", KEY_SPACE }, { "KEY_ESC", KEY_ESC },
        { "KEY_BACKSPACE", KEY_BACKSPACE }, { "KEY_TAB", KEY_TAB },
        { "KEY_F1", KEY_F1 }, { "KEY_F2", KEY_F2 }, { "KEY_F3", KEY_F3 },
        { "KEY_F4", KEY_F4 }, { "KEY_F5", KEY_F5 }, { "KEY_F6", KEY_F6 },
        { "KEY_F7", KEY_F7 }, { "KEY_F8", KEY_F8 }, { "KEY_F9", KEY_F9 },
        { "KEY_F10", KEY_F10 }, { "KEY_F11", KEY_F11 }, { "KEY_F12", KEY_F12 },
        { "KEY_Q", KEY_Q }, { "KEY_A", KEY_A }, { "KEY_B", KEY_B },
        { "KEY_C", KEY_C }, { "KEY_D", KEY_D }, { "KEY_E", KEY_E },
        { "KEY_F", KEY_F }, { "KEY_G", KEY_G }, { "KEY_H", KEY_H },
        { "KEY_I", KEY_I }, { "KEY_J", KEY_J }, { "KEY_K", KEY_K },
        { "KEY_L", KEY_L }, { "KEY_M", KEY_M }, { "KEY_N", KEY_N },
        { "KEY_O", KEY_O }, { "KEY_P", KEY_P }, { "KEY_R", KEY_R },
        { "KEY_S", KEY_S }, { "KEY_T", KEY_T }, { "KEY_U", KEY_U },
        { "KEY_V", KEY_V }, { "KEY_W", KEY_W }, { "KEY_X", KEY_X },
        { "KEY_Y", KEY_Y }, { "KEY_Z", KEY_Z },
        { "KEY_0", KEY_0 }, { "KEY_1", KEY_1 }, { "KEY_2", KEY_2 },
        { "KEY_3", KEY_3 }, { "KEY_4", KEY_4 }, { "KEY_5", KEY_5 },
        { "KEY_6", KEY_6 }, { "KEY_7", KEY_7 }, { "KEY_8", KEY_8 },
        { "KEY_9", KEY_9 },
        { "KEY_MINUS", KEY_MINUS }, { "KEY_EQUAL", KEY_EQUAL },
        { "KEY_COMMA", KEY_COMMA }, { "KEY_DOT", KEY_DOT },
        { "KEY_SLASH", KEY_SLASH }, { "KEY_SEMICOLON", KEY_SEMICOLON },
        { "KEY_APOSTROPHE", KEY_APOSTROPHE }, { "KEY_GRAVE", KEY_GRAVE },
        { "KEY_BACKSLASH", KEY_BACKSLASH }, { "KEY_LEFTBRACE", KEY_LEFTBRACE },
        { "KEY_RIGHTBRACE", KEY_RIGHTBRACE },
        { "KEY_LEFTSHIFT", KEY_LEFTSHIFT }, { "KEY_RIGHTSHIFT", KEY_RIGHTSHIFT },
        { "KEY_LEFTCTRL", KEY_LEFTCTRL }, { "KEY_RIGHTCTRL", KEY_RIGHTCTRL },
        { "KEY_LEFTALT", KEY_LEFTALT }, { "KEY_RIGHTALT", KEY_RIGHTALT },
        { "KEY_DELETE", KEY_DELETE }, { "KEY_INSERT", KEY_INSERT },
        { "KEY_HOME", KEY_HOME }, { "KEY_END", KEY_END },
        { "KEY_PAGEUP", KEY_PAGEUP }, { "KEY_PAGEDOWN", KEY_PAGEDOWN },
        { NULL, -1 }
    };
    for (int i = 0; TAB[i].n; i++)
        if (!strcmp(TAB[i].n, name)) return TAB[i].code;
    return -1;
}

int gz_input_save_keymap(const gz_input *in, const char *path) {
    if (!in || !path) return -1;
    /* Zapisujemy klawisz → akcja, a nie odwrotnie. Wiele klawiszy może
     * mieć tę samą akcję (np. strzałki i F/X/Z/C), a stary format
     * akcja → klawisz bezpowrotnie nadpisywałby takie mapowania. Loader
     * obsługuje oba formaty, więc stare pliki nadal działają. */
    gz_json *j = gz_json_new_obj();
    for (int key = 0; key < 768; key++) {
        gz_action a = (gz_action)in->map[key];
        if (a == GZ_ACT_NONE || a == GZ_ACT_QUIT) continue;
        char kn[32];
        if (gz_input_keyname_from_code(key, kn, sizeof kn) == 0)
            gz_json_obj_set(j, kn, gz_json_new_str(gz_action_name(a)));
    }
    char *text = gz_json_stringify(j, 1);
    gz_json_free(j);
    if (!text) return -1;
    int rc = gz_write_file(path, text, strlen(text));
    free(text);
    return rc;
}

int gz_input_keyname_from_code(int code, char *out, size_t outsz) {
    static const struct { const char *n; int c; } REV[] = {
        { "KEY_UP", KEY_UP }, { "KEY_DOWN", KEY_DOWN },
        { "KEY_LEFT", KEY_LEFT }, { "KEY_RIGHT", KEY_RIGHT },
        { "KEY_ENTER", KEY_ENTER }, { "KEY_KPENTER", KEY_KPENTER },
        { "KEY_SPACE", KEY_SPACE }, { "KEY_ESC", KEY_ESC },
        { "KEY_BACKSPACE", KEY_BACKSPACE }, { "KEY_TAB", KEY_TAB },
        { "KEY_F1", KEY_F1 }, { "KEY_F2", KEY_F2 }, { "KEY_F3", KEY_F3 },
        { "KEY_F4", KEY_F4 }, { "KEY_F5", KEY_F5 }, { "KEY_F6", KEY_F6 },
        { "KEY_F7", KEY_F7 }, { "KEY_F8", KEY_F8 }, { "KEY_F9", KEY_F9 },
        { "KEY_F10", KEY_F10 }, { "KEY_F11", KEY_F11 }, { "KEY_F12", KEY_F12 },
        { "KEY_A", KEY_A }, { "KEY_B", KEY_B }, { "KEY_C", KEY_C },
        { "KEY_D", KEY_D }, { "KEY_E", KEY_E }, { "KEY_F", KEY_F },
        { "KEY_G", KEY_G }, { "KEY_H", KEY_H }, { "KEY_I", KEY_I },
        { "KEY_J", KEY_J }, { "KEY_K", KEY_K }, { "KEY_L", KEY_L },
        { "KEY_M", KEY_M }, { "KEY_N", KEY_N }, { "KEY_O", KEY_O },
        { "KEY_P", KEY_P }, { "KEY_Q", KEY_Q }, { "KEY_R", KEY_R },
        { "KEY_S", KEY_S }, { "KEY_T", KEY_T }, { "KEY_U", KEY_U },
        { "KEY_V", KEY_V }, { "KEY_W", KEY_W }, { "KEY_X", KEY_X },
        { "KEY_Y", KEY_Y }, { "KEY_Z", KEY_Z },
        { "KEY_0", KEY_0 }, { "KEY_1", KEY_1 }, { "KEY_2", KEY_2 },
        { "KEY_3", KEY_3 }, { "KEY_4", KEY_4 }, { "KEY_5", KEY_5 },
        { "KEY_6", KEY_6 }, { "KEY_7", KEY_7 }, { "KEY_8", KEY_8 },
        { "KEY_9", KEY_9 },
        { "KEY_MINUS", KEY_MINUS }, { "KEY_EQUAL", KEY_EQUAL },
        { "KEY_COMMA", KEY_COMMA }, { "KEY_DOT", KEY_DOT },
        { "KEY_SLASH", KEY_SLASH }, { "KEY_SEMICOLON", KEY_SEMICOLON },
        { "KEY_APOSTROPHE", KEY_APOSTROPHE }, { "KEY_GRAVE", KEY_GRAVE },
        { "KEY_BACKSLASH", KEY_BACKSLASH }, { "KEY_LEFTBRACE", KEY_LEFTBRACE },
        { "KEY_RIGHTBRACE", KEY_RIGHTBRACE },
        { "KEY_LEFTSHIFT", KEY_LEFTSHIFT }, { "KEY_RIGHTSHIFT", KEY_RIGHTSHIFT },
        { "KEY_LEFTCTRL", KEY_LEFTCTRL }, { "KEY_RIGHTCTRL", KEY_RIGHTCTRL },
        { "KEY_LEFTALT", KEY_LEFTALT }, { "KEY_RIGHTALT", KEY_RIGHTALT },
        { "KEY_DELETE", KEY_DELETE }, { "KEY_INSERT", KEY_INSERT },
        { "KEY_HOME", KEY_HOME }, { "KEY_END", KEY_END },
        { "KEY_PAGEUP", KEY_PAGEUP }, { "KEY_PAGEDOWN", KEY_PAGEDOWN },
        { NULL, -1 }
    };
    for (int i = 0; REV[i].n; i++)
        if (REV[i].c == code) { snprintf(out, outsz, "%s", REV[i].n); return 0; }
    return -1;
}
