#include "gz_keybinds.h"
#include "gz_json.h"
#include "gz_paths.h"
#include "gz_util.h"
#include "gz_log.h"

#include <linux/input.h>
#include <sys/stat.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const char *const GZ_KB_BUTTONS[] = {
    "a", "b", "y", "x", "l", "r", "start", "select",
    "up", "down", "left", "right",
    "l2", "r2", "l3", "r3", NULL   /* Fala 4: ramiona2/3 — bez domyślnych */
};

/* Domyślne klawiatury GameHub (BEZ Fn — żądanie: w grach nic nie wymaga
 * klawisza Fn): kierunki na legendach F/X/Z/C, A=Space, B=Shift
 * (X/Z zajęte przez kierunki). Zgodne z blokiem w gen_retroarch_cfg. */
static const struct { const char *btn, *def; } KB_DEF[] = {
    { "up", "f" }, { "down", "x" }, { "left", "z" }, { "right", "c" },
    { "a", "space" }, { "b", "shift" },
    { "y", "a" }, { "x", "s" }, { "l", "q" }, { "r", "w" },
    { "start", "enter" }, { "select", "rshift" },
};

const char *gz_keybinds_default(const char *btn) {
    for (size_t i = 0; i < sizeof KB_DEF / sizeof *KB_DEF; i++)
        if (!strcmp(KB_DEF[i].btn, btn)) return KB_DEF[i].def;
    return NULL;
}

static void kb_path(char *out, size_t n) {
    const gz_paths *p = gz_paths_get();
    snprintf(out, n, "%s/keybinds.json", p ? p->config : ".");
}

/* Plik keybindów gry: po migracji (Fala 3) <gamedir>/config/keybinds.json,
 * inaczej globalny Config/keybinds.json (klucz = ścieżka gry). */
static void kb_path_for(const char *game_path, char *out, size_t n) {
    char gdir[512], per[640];
    struct stat st;
    if (game_path && gz_game_dir(game_path, gdir, sizeof gdir) == 0) {
        snprintf(per, sizeof per, "%s/config", gdir);
        if (stat(per, &st) == 0 && S_ISDIR(st.st_mode)) {
            snprintf(out, n, "%s/keybinds.json", per);
            return;
        }
    }
    kb_path(out, n);
}

/* Czy plik per-game jest aktywny (== czy gra jest po migracji)? */
static int kb_is_per_game(const char *game_path) {
    char gdir[512], per[640], global[640], for_[640];
    struct stat st;
    if (!game_path || gz_game_dir(game_path, gdir, sizeof gdir) != 0) return 0;
    snprintf(per, sizeof per, "%s/config", gdir);
    if (stat(per, &st) != 0 || !S_ISDIR(st.st_mode)) return 0;
    kb_path(global, sizeof global);
    kb_path_for(game_path, for_, sizeof for_);
    return strcmp(for_, global) != 0;
}

static gz_json *kb_load(const char *path) {
    char *text = NULL;
    if (gz_read_file(path, &text, NULL) != 0) return gz_json_new_obj();
    char err[128];
    gz_json *j = gz_json_parse(text, strlen(text), err, sizeof err);
    free(text);
    if (!j || j->type != GZ_JSON_OBJ) {
        if (j) gz_json_free(j);
        GZ_WARN("keybinds: uszkodzony JSON (%s) — pomijam", path);
        return gz_json_new_obj();
    }
    return j;
}

int gz_keybinds_get(const char *game_path, const char *btn, char *out, size_t n) {
    if (!game_path || !btn || !out || !n) return -1;
    char path[768];
    kb_path_for(game_path, path, sizeof path);
    gz_json *root = kb_load(path);
    gz_json *g = kb_is_per_game(game_path) ? root : gz_json_get(root, game_path);
    gz_json *v = g ? gz_json_get(g, btn) : NULL;
    const char *s = v ? gz_json_str(v, NULL) : NULL;
    int rc = -1;
    if (s && s[0]) {
        snprintf(out, n, "%s", s);
        rc = 0;
    }
    gz_json_free(root);
    return rc;
}

int gz_keybinds_set(const char *game_path, const char *btn, const char *ra_key) {
    if (!game_path || !game_path[0] || !btn) return -1;
    char path[768];
    int per = kb_is_per_game(game_path);
    kb_path_for(game_path, path, sizeof path);
    gz_json *root = kb_load(path);
    gz_json *g = per ? root : gz_json_get(root, game_path);
    if (!g || g->type != GZ_JSON_OBJ) {
        if (per) {
            /* plik per-game: schema = {btn: klawisz} na korzeniu */
            gz_json_free(root);
            root = gz_json_new_obj();
            g = root;
        } else {
            g = gz_json_new_obj();
            gz_json_obj_set(root, game_path, g);
        }
    }
    if (ra_key && ra_key[0]) {
        gz_json_obj_set(g, btn, gz_json_new_str(ra_key));
    } else if (per) {
        /* plik per-game: przebudowa BEZ klucza btn */
        gz_json *nr = gz_json_new_obj();
        int rn = (int)gz_json_len(root);
        for (int i = 0; i < rn; i++) {
            const char *k = gz_json_key_at(root, (size_t)i);
            if (k && strcmp(k, btn)) {
                char *t = gz_json_stringify(gz_json_at(root, (size_t)i), 0);
                char e2[64];
                gz_json *cp = t ? gz_json_parse(t, strlen(t), e2, sizeof e2) : NULL;
                free(t);
                if (cp) gz_json_obj_set(nr, k, cp);
            }
        }
        gz_json_free(root);
        root = nr;
    } else {
        /* usuń nadpisanie; pusty obiekt gry → usuń wpis gry (globalny) */
        gz_json *ng = gz_json_new_obj();
        int n = (int)gz_json_len(g);
        for (int i = 0; i < n; i++) {
            const char *k = gz_json_key_at(g, (size_t)i);
            const char *v = gz_json_str(gz_json_at(g, (size_t)i), NULL);
            if (k && v && strcmp(k, btn)) gz_json_obj_set(ng, k, gz_json_new_str(v));
        }
        /* zastąp: usuń stary klucz (brak remove w API) — przebudowa root */
        gz_json *nr = gz_json_new_obj();
        int rn = (int)gz_json_len(root);
        for (int i = 0; i < rn; i++) {
            const char *k = gz_json_key_at(root, (size_t)i);
            if (!k) continue;
            if (!strcmp(k, game_path)) {
                if (gz_json_len(ng) > 0) gz_json_obj_set(nr, k, ng);
                else gz_json_free(ng);
                ng = NULL;
            } else {
                gz_json *ov = gz_json_at(root, (size_t)i);
                /* deepcopy wartości: przenosimy własność przez stringify-parse */
                char *t = gz_json_stringify(ov, 0);
                char e2[64];
                gz_json *cp = gz_json_parse(t, strlen(t), e2, sizeof e2);
                free(t);
                if (cp) gz_json_obj_set(nr, k, cp);
            }
        }
        if (ng) gz_json_free(ng);
        gz_json_free(root);
        root = nr;
    }
    char *text = gz_json_stringify(root, 1);
    gz_json_free(root);
    int rc = gz_write_file(path, text, strlen(text));
    free(text);
    if (rc == 0) GZ_INFO("keybinds: %s → %s = %s", game_path, btn,
                         ra_key && ra_key[0] ? ra_key : "(domyślny)");
    return rc;
}

/* ---------------- nazwy klawiszy RetroArch ---------------- */

static const struct { int code; const char *name; } RA_KEYS[] = {
    { KEY_LEFT, "left" }, { KEY_RIGHT, "right" },
    { KEY_UP, "up" }, { KEY_DOWN, "down" },
    { KEY_ENTER, "enter" }, { KEY_KPENTER, "kp_enter" },
    { KEY_TAB, "tab" }, { KEY_INSERT, "insert" }, { KEY_DELETE, "del" },
    { KEY_END, "end" }, { KEY_HOME, "home" },
    { KEY_PAGEUP, "pageup" }, { KEY_PAGEDOWN, "pagedown" },
    { KEY_BACKSPACE, "backspace" }, { KEY_SPACE, "space" },
    { KEY_ESC, "escape" },
    { KEY_F1, "f1" }, { KEY_F2, "f2" }, { KEY_F3, "f3" }, { KEY_F4, "f4" },
    { KEY_F5, "f5" }, { KEY_F6, "f6" }, { KEY_F7, "f7" }, { KEY_F8, "f8" },
    { KEY_F9, "f9" }, { KEY_F10, "f10" }, { KEY_F11, "f11" }, { KEY_F12, "f12" },
    { KEY_LEFTSHIFT, "shift" }, { KEY_RIGHTSHIFT, "rshift" },
    { KEY_LEFTCTRL, "ctrl" }, { KEY_RIGHTCTRL, "rctrl" },
    { KEY_LEFTALT, "alt" }, { KEY_RIGHTALT, "ralt" },
    { KEY_CAPSLOCK, "capslock" }, { KEY_NUMLOCK, "numlock" },
    { KEY_SCROLLLOCK, "scroll_lock" },
    { KEY_MINUS, "minus" }, { KEY_EQUAL, "equals" },
    { KEY_LEFTBRACE, "leftbracket" }, { KEY_RIGHTBRACE, "rightbracket" },
    { KEY_BACKSLASH, "backslash" }, { KEY_SEMICOLON, "semicolon" },
    { KEY_APOSTROPHE, "quote" }, { KEY_GRAVE, "tilde" },
    { KEY_COMMA, "comma" }, { KEY_DOT, "period" }, { KEY_SLASH, "slash" },
    { KEY_KPPLUS, "kp_plus" }, { KEY_KPMINUS, "kp_minus" },
    { KEY_KPDOT, "kp_period" }, { KEY_KPEQUAL, "kp_equals" },
    { KEY_KPASTERISK, "multiply" }, { KEY_KPSLASH, "divide" },
    /* cyfry główne: RetroArch zna je jako num0..num9 (NIE "0".."9" —
     * sprawdzone w input_keymaps.c RA; "5" było ignorowane = martwy binding) */
    { KEY_1, "num1" }, { KEY_2, "num2" }, { KEY_3, "num3" }, { KEY_4, "num4" },
    { KEY_5, "num5" }, { KEY_6, "num6" }, { KEY_7, "num7" }, { KEY_8, "num8" },
    { KEY_9, "num9" }, { KEY_0, "num0" },
    /* klawiatura numeryczna (keypad0..9 = nazwy RA) */
    { KEY_KP1, "keypad1" }, { KEY_KP2, "keypad2" }, { KEY_KP3, "keypad3" },
    { KEY_KP4, "keypad4" }, { KEY_KP5, "keypad5" }, { KEY_KP6, "keypad6" },
    { KEY_KP7, "keypad7" }, { KEY_KP8, "keypad8" }, { KEY_KP9, "keypad9" },
    { KEY_KP0, "keypad0" },
    /* reszta klawiatury (nazwy zweryfikowane w input_keymaps.c RetroArch) */
    { KEY_SYSRQ, "print_screen" }, { KEY_PAUSE, "pause" },
    { KEY_MENU, "menu" }, { KEY_102ND, "oem102" },   /* 102nd = klawisz <> na PL/ISO */
    { KEY_COMPOSE, "compose" },
    { KEY_MUTE, "mute" }, { KEY_VOLUMEDOWN, "volumedown" },
    { KEY_VOLUMEUP, "volumeup" }, { KEY_PLAYPAUSE, "play" },
    { 0, NULL }
};

/* Litery: keycode'y w Linuxie NIE są ciągłe (A=30, B=48, …) — jawnie. */
static const struct { int code; char ch; } RA_LETTERS[] = {
    { KEY_A, 'a' }, { KEY_B, 'b' }, { KEY_C, 'c' }, { KEY_D, 'd' },
    { KEY_E, 'e' }, { KEY_F, 'f' }, { KEY_G, 'g' }, { KEY_H, 'h' },
    { KEY_I, 'i' }, { KEY_J, 'j' }, { KEY_K, 'k' }, { KEY_L, 'l' },
    { KEY_M, 'm' }, { KEY_N, 'n' }, { KEY_O, 'o' }, { KEY_P, 'p' },
    { KEY_Q, 'q' }, { KEY_R, 'r' }, { KEY_S, 's' }, { KEY_T, 't' },
    { KEY_U, 'u' }, { KEY_V, 'v' }, { KEY_W, 'w' }, { KEY_X, 'x' },
    { KEY_Y, 'y' }, { KEY_Z, 'z' },
};

static char g_ra_letter_buf[2];

const char *gz_ra_key_name(int keycode) {
    for (size_t i = 0; i < sizeof RA_LETTERS / sizeof *RA_LETTERS; i++) {
        if (RA_LETTERS[i].code == keycode) {
            g_ra_letter_buf[0] = RA_LETTERS[i].ch;
            g_ra_letter_buf[1] = 0;
            return g_ra_letter_buf;
        }
    }
    for (int i = 0; RA_KEYS[i].name; i++)
        if (RA_KEYS[i].code == keycode) return RA_KEYS[i].name;
    return NULL;   /* egzotyka bez nazwy w RA — pomijamy */
}
