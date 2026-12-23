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

int gz_input_init(gz_input *in) {
    memset(in, 0, sizeof *in);
    in->fd = -1;
    in->last_key = -1;
    in->last_key_t = 0;
    set_default_map(in);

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
    if (in->fd >= 0) { close(in->fd); in->fd = -1; }
}

int gz_input_fd(const gz_input *in) { return in->fd; }

static int key_to_action(const gz_input *in, int key) {
    if (key < 0 || key >= (int)(sizeof in->map / sizeof in->map[0])) return GZ_ACT_NONE;
    return in->map[key];
}

int gz_input_read(gz_input *in, gz_input_event *out, int max) {
    if (in->fd < 0) return 0;
    struct input_event evs[32];
    ssize_t n = read(in->fd, evs, sizeof evs);
    if (n <= 0) return 0;
    int cnt = (int)(n / (ssize_t)sizeof(struct input_event));
    int got = 0;
    for (int i = 0; i < cnt && got < max; i++) {
        const struct input_event *e = &evs[i];
        if (e->type != EV_KEY) continue;
        if (e->value == 0) continue;              /* release: ignorujemy */
        int repeat = (e->value == 2);
        int key = e->code;
        in->last_key = key;
        in->last_key_t = (long)time(NULL);
        GZ_DEBUG("input: evdev key code=%d val=%d", key, e->value);

        if (key == KEY_LEFTSHIFT || key == KEY_RIGHTSHIFT) { in->shift = !repeat; continue; }

        gz_action act = key_to_action(in, key);
        gz_input_event *o = &out[got++];
        memset(o, 0, sizeof *o);

        /* litery/cyfry → CHAR (z obsługą Shift dla liter) */
        if (act == GZ_ACT_NONE) {
            int ch = 0;
            if (key >= KEY_A && key <= KEY_Z) {
                ch = 'a' + (key - KEY_A);
                if (in->shift) ch = 'A' + (key - KEY_A);
            } else if (key >= KEY_1 && key <= KEY_9) {
                ch = '1' + (key - KEY_1);
            } else if (key == KEY_0) {
                ch = '0';
            } else if (key == KEY_MINUS) ch = '-';
            else if (key == KEY_EQUAL) ch = '=';
            else if (key == KEY_COMMA) ch = ',';
            else if (key == KEY_DOT) ch = '.';
            else if (key == KEY_SLASH) ch = '/';
            else if (key == KEY_SEMICOLON) ch = ';';
            else if (key == KEY_APOSTROPHE) ch = '\'';
            else if (key == KEY_GRAVE) ch = '`';
            else if (key == KEY_BACKSLASH) ch = '\\';
            else if (key == KEY_LEFTBRACE) ch = '[';
            else if (key == KEY_RIGHTBRACE) ch = ']';
            if (!ch) continue;
            o->act = GZ_ACT_CHAR;
            o->ch = (unsigned)ch;
            o->pressed = 1;
            o->repeat = repeat;
            continue;
        }
        o->act = act;
        o->pressed = 1;
        o->repeat = repeat;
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
        { "KEY_LEFTSHIFT", KEY_LEFTSHIFT }, { "KEY_RIGHTSHIFT", KEY_RIGHTSHIFT },
        { NULL, -1 }
    };
    for (int i = 0; TAB[i].n; i++)
        if (!strcmp(TAB[i].n, name)) return TAB[i].code;
    return -1;
}

int gz_input_save_keymap(const gz_input *in, const char *path) {
    /* zapis w formacie akcja → KEY_* */
    gz_json *j = gz_json_new_obj();
    for (int key = 0; key < 768; key++) {
        gz_action a = (gz_action)in->map[key];
        if (a == GZ_ACT_NONE || a == GZ_ACT_QUIT) continue; /* Q=exit wycofane */
        char kn[32];
        if (gz_input_keyname_from_code(key, kn, sizeof kn) == 0)
            gz_json_obj_set(j, gz_action_name(a), gz_json_new_str(kn));
    }
    char *text = gz_json_stringify(j, 1);
    gz_json_free(j);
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
        { "KEY_Q", KEY_Q }, { NULL, -1 }
    };
    for (int i = 0; REV[i].n; i++)
        if (REV[i].c == code) { snprintf(out, outsz, "%s", REV[i].n); return 0; }
    return -1;
}
