#include "gz_config.h"
#include "gz_util.h"
#include "gz_log.h"

#include <string.h>
#include <stdio.h>
#include <stdlib.h>

gz_json *gz_config_defaults(void) {
    gz_json *r = gz_json_new_obj();
    gz_json_obj_set(r, "schema", gz_json_new_num(1));
    gz_json_obj_set(r, "scan_on_start", gz_json_new_bool(1));

    gz_json *disp = gz_json_new_obj();
    gz_json_obj_set(disp, "mode", gz_json_new_str("auto"));            /* auto|panel|hdmi */
    gz_json_obj_set(disp, "hdmi_loss_policy", gz_json_new_str("ask")); /* ask|keep|relaunch */
    gz_json_obj_set(disp, "aspect", gz_json_new_str("correct"));       /* correct|stretch */
    gz_json_obj_set(disp, "scale", gz_json_new_str("integer"));        /* integer|fit */
    gz_json_obj_set(r, "display", disp);

    gz_json *perf = gz_json_new_obj();
    gz_json_obj_set(perf, "fps_limit", gz_json_new_num(0));   /* 0 = bez limitu */
    gz_json_obj_set(perf, "vsync", gz_json_new_bool(0));
    gz_json_obj_set(perf, "audio_buffer", gz_json_new_num(1024));
    gz_json_obj_set(perf, "show_stats", gz_json_new_bool(1));
    gz_json_obj_set(r, "performance", perf);

    /* domyślne backendy i rdzenie per platforma */
    gz_json *defs = gz_json_new_obj();
    gz_json_obj_set(defs, "nes", gz_json_new_str("retroarch"));
    gz_json_obj_set(defs, "snes", gz_json_new_str("retroarch"));
    gz_json_obj_set(defs, "gb", gz_json_new_str("retroarch"));
    gz_json_obj_set(defs, "gbc", gz_json_new_str("retroarch"));
    gz_json_obj_set(defs, "gba", gz_json_new_str("retroarch"));
    gz_json_obj_set(defs, "n64", gz_json_new_str("mupen64plus"));
    gz_json_obj_set(defs, "amiga", gz_json_new_str("fs-uae"));
    gz_json_obj_set(defs, "sms", gz_json_new_str("retroarch"));
    gz_json_obj_set(defs, "gg", gz_json_new_str("retroarch"));
    gz_json_obj_set(defs, "md", gz_json_new_str("retroarch"));
    gz_json_obj_set(defs, "ps1", gz_json_new_str("retroarch"));
    gz_json_obj_set(defs, "pce", gz_json_new_str("retroarch"));
    gz_json_obj_set(defs, "a7800", gz_json_new_str("retroarch"));
    gz_json_obj_set(defs, "lynx", gz_json_new_str("retroarch"));
    gz_json_obj_set(defs, "ws", gz_json_new_str("retroarch"));
    gz_json_obj_set(defs, "ngp", gz_json_new_str("retroarch"));
    /* NDS/PSP celowo BEZ backendu — docs/platforms.md: „poza zakresem /
     * nie wdrażamy (A53@1GHz)". Gra jest widoczna w bibliotece, a start
     * pokazuje jawny komunikat zamiast czarnego ekranu (RA bez rdzenia). */
    gz_json_obj_set(defs, "a2600", gz_json_new_str("stella"));
    gz_json_obj_set(defs, "c64", gz_json_new_str("vice"));
    gz_json_obj_set(defs, "zx", gz_json_new_str("fuse"));
    gz_json_obj_set(defs, "atarist", gz_json_new_str("hatari"));
    gz_json_obj_set(defs, "dos", gz_json_new_str("dosbox"));
    gz_json_obj_set(defs, "scummvm", gz_json_new_str("scummvm"));
    gz_json_obj_set(defs, "linux", gz_json_new_str("linux"));

    gz_json *cores = gz_json_new_obj();
    gz_json_obj_set(cores, "nes", gz_json_new_str("nestopia_libretro"));
    gz_json_obj_set(cores, "snes", gz_json_new_str("snes9x_libretro"));
    gz_json_obj_set(cores, "gb", gz_json_new_str("gambatte_libretro"));
    gz_json_obj_set(cores, "gbc", gz_json_new_str("gambatte_libretro"));
    gz_json_obj_set(cores, "gba", gz_json_new_str("mgba_libretro"));
    gz_json_obj_set(cores, "n64", gz_json_new_str("mupen64plus_next_libretro"));
    gz_json_obj_set(cores, "amiga", gz_json_new_str("puae_libretro"));
    gz_json_obj_set(cores, "sms", gz_json_new_str("genesis_plus_gx_libretro"));
    gz_json_obj_set(cores, "gg", gz_json_new_str("genesis_plus_gx_libretro"));
    gz_json_obj_set(cores, "md", gz_json_new_str("genesis_plus_gx_libretro"));
    gz_json_obj_set(cores, "ps1", gz_json_new_str("pcsx_rearmed_libretro"));
    gz_json_obj_set(cores, "pce", gz_json_new_str("mednafen_pce_fast_libretro"));
    gz_json_obj_set(cores, "a2600", gz_json_new_str("stella_libretro"));
    gz_json_obj_set(cores, "a7800", gz_json_new_str("prosystem_libretro"));
    gz_json_obj_set(cores, "lynx", gz_json_new_str("handy_libretro"));
    gz_json_obj_set(cores, "ws", gz_json_new_str("mednafen_wswan_libretro"));
    gz_json_obj_set(cores, "ngp", gz_json_new_str("race_libretro"));

    gz_json *back = gz_json_new_obj();
    gz_json_obj_set(back, "default", defs);
    gz_json_obj_set(back, "cores", cores);
    gz_json_obj_set(r, "backends", back);

    gz_json *paths = gz_json_new_obj();
    gz_json_obj_set(paths, "bios_extra", gz_json_new_arr());
    gz_json_obj_set(r, "paths", paths);

    gz_json *ui = gz_json_new_obj();
    gz_json_obj_set(ui, "theme", gz_json_new_str("dark"));
    gz_json_obj_set(ui, "list_mode", gz_json_new_str("list"));
    gz_json_obj_set(ui, "language", gz_json_new_str("en"));
    /* czas wyświetlania potwierdzenia „naciśnij 2× Esc" w grze (s) */
    gz_json_obj_set(ui, "esc_hint_seconds", gz_json_new_num(2));
    /* splash przy starcie: czas w ms (0 = pomiń) */
    gz_json_obj_set(ui, "splash_ms", gz_json_new_num(900));
    gz_json_obj_set(r, "ui", ui);

    /* kontrolery: mapa przycisków pada (indeks = akcja, wartość = przycisk
     * evdev pada: 0=A…7=Start, -1=brak). 0xff = domyślna mapa. */
    gz_json *input = gz_json_new_obj();
    gz_json_obj_set(input, "pad_enabled", gz_json_new_bool(1));
    gz_json_obj_set(input, "pad_map", gz_json_new_str("default"));
    gz_json_obj_set(r, "input", input);

    return r;
}

/* Rekurencyjne uzupełnianie dst o brakujące klucze z def (def = kopie
 * wartości; plik użytkownika zawsze wygrywa, gdy klucz już istnieje). */
static void merge_defaults(gz_json *dst, const gz_json *def) {
    if (!dst || !def) return;
    if (dst->type != GZ_JSON_OBJ || def->type != GZ_JSON_OBJ) return;
    size_t n = gz_json_len(def);
    for (size_t i = 0; i < n; i++) {
        const char *k = gz_json_key_at(def, i);
        if (!k) continue;
        gz_json *have = gz_json_get(dst, k);
        gz_json *want = gz_json_at(def, i);
        if (!have) {
            char *s = gz_json_stringify(want, 0);
            if (!s) continue;
            gz_json *copy = gz_json_parse(s, strlen(s), NULL, 0);
            free(s);
            if (copy) gz_json_obj_set(dst, k, copy);
        } else if (want) {
            merge_defaults(have, want);
        }
    }
}

int gz_config_load(gz_config *c, const char *path) {
    memset(c, 0, sizeof *c);
    snprintf(c->path, sizeof c->path, "%s", path);
    char *text = NULL;
    if (gz_read_file(path, &text, NULL) == 0) {
        char err[256];
        gz_json *j = gz_json_parse(text, strlen(text), err, sizeof err);
        free(text);
        if (!j) {
            GZ_WARN("config: %s niepoprawny (%s) — ustawienia domyślne", path, err);
            c->root = gz_config_defaults();
            return 1; /* odzyskany */
        }
        /* istniejący plik wygrywa, ale brakujące klucze (nowe opcje)
         * uzupełniamy z domyślnych — stare configi bez migracji */
        gz_json *defs = gz_config_defaults();
        merge_defaults(j, defs);
        gz_json_free(defs);
        c->root = j;
        c->loaded = 1;
        return 0;
    }
    c->root = gz_config_defaults();
    return 0;
}

int gz_config_save(gz_config *c) {
    if (!c || !c->root) return -1;
    char *text = gz_json_stringify(c->root, 1);
    int rc = gz_write_file(c->path, text, strlen(text));
    free(text);
    if (rc != 0) GZ_ERROR("config: nie udało się zapisać %s", c->path);
    return rc;
}

void gz_config_free(gz_config *c) {
    if (!c) return;
    gz_json_free(c->root);
    c->root = NULL;
}

/* "a.b.c" → wskaźnik wartości lub NULL */
static gz_json *walk(const gz_json *root, const char *key) {
    if (!root || !key) return NULL;
    const gz_json *cur = root;
    char buf[256];
    snprintf(buf, sizeof buf, "%s", key);
    char *save = NULL;
    for (char *tok = strtok_r(buf, ".", &save); tok; tok = strtok_r(NULL, ".", &save)) {
        if (!cur || cur->type != GZ_JSON_OBJ) return NULL;
        cur = gz_json_get(cur, tok);
    }
    return (gz_json *)cur;
}

const char *gz_config_str(const gz_config *c, const char *key, const char *def) {
    return gz_json_str(walk(c->root, key), def);
}

int gz_config_int(const gz_config *c, const char *key, int def) {
    return gz_json_int(walk(c->root, key), def);
}

/* Ustaw z tworzeniem gałęzi: "a.b" → root.a.b = val */
static gz_json *walk_create(gz_json *root, const char *key) {
    gz_json *cur = root;
    char buf[256];
    snprintf(buf, sizeof buf, "%s", key);
    char *save = NULL;
    char *toks[16];
    int n = 0;
    for (char *tok = strtok_r(buf, ".", &save); tok && n < 16; tok = strtok_r(NULL, ".", &save))
        toks[n++] = tok;
    for (int i = 0; i < n; i++) {
        if (cur->type != GZ_JSON_OBJ) return NULL;
        gz_json *next = gz_json_get(cur, toks[i]);
        if (!next) {
            next = gz_json_new_obj();
            gz_json_obj_set(cur, toks[i], next);
        }
        cur = next;
    }
    return cur;
}

void gz_config_set_str(gz_config *c, const char *key, const char *val) {
    gz_json *leaf = walk_create(c->root, key);
    if (!leaf) return;
    if (leaf->type == GZ_JSON_STR) {
        free(leaf->str);
        leaf->str = gz_strdup(val);
        return;
    }
    /* liść innego typu — nadpisz przez set na rodzicu (także dla kluczy
     * bez kropki: rodzicem jest root) */
    char buf[256];
    snprintf(buf, sizeof buf, "%s", key);
    char *slash = strrchr(buf, '.');
    if (slash) {
        *slash = 0;
        gz_json *p = walk_create(c->root, buf);
        if (p && p->type == GZ_JSON_OBJ)
            gz_json_obj_set(p, slash + 1, gz_json_new_str(val));
    } else if (c->root && c->root->type == GZ_JSON_OBJ) {
        gz_json_obj_set(c->root, key, gz_json_new_str(val));
    }
}

void gz_config_set_int(gz_config *c, const char *key, int val) {
    gz_json *leaf = walk_create(c->root, key);
    if (leaf && leaf->type == GZ_JSON_NUM) {
        leaf->num = val;
        return;
    }
    char buf[256];
    snprintf(buf, sizeof buf, "%s", key);
    char *slash = strrchr(buf, '.');
    if (slash) {
        *slash = 0;
        gz_json *p = walk_create(c->root, buf);
        if (p && p->type == GZ_JSON_OBJ)
            gz_json_obj_set(p, slash + 1, gz_json_new_num(val));
    } else if (c->root && c->root->type == GZ_JSON_OBJ) {
        gz_json_obj_set(c->root, key, gz_json_new_num(val));
    }
}
