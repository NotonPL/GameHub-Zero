/* GameHub Zero — konfiguracja: ~/Games/Config/config.json (prompt §5, §10). */
#ifndef GZ_CONFIG_H
#define GZ_CONFIG_H

#include "gz_json.h"

typedef struct {
    gz_json *root;          /* pełna struktura JSON */
    char     path[768];     /* ścieżka pliku */
    int      loaded;        /* 1 = plik istniał/utworzony */
} gz_config;

/* Wczytuje config z `path`; brak pliku = domyślne wartości (zapisywane przy save). */
int  gz_config_load(gz_config *c, const char *path);
int  gz_config_save(gz_config *c);
void gz_config_free(gz_config *c);

/* Dostęp po kluczu kropkowanym: "display.mode", "performance.fps_limit". */
const char *gz_config_str(const gz_config *c, const char *key, const char *def);
int         gz_config_int(const gz_config *c, const char *key, int def);

/* Ustawia wartość (str/int) — tworzy gałęzie. */
void gz_config_set_str(gz_config *c, const char *key, const char *val);
void gz_config_set_int(gz_config *c, const char *key, int val);

/* Domyślny root (bez pliku) — używane też przez testy. */
gz_json *gz_config_defaults(void);

#endif
