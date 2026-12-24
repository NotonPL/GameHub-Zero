/* GameHub Zero — ścieżki: $HOME, drzewo ~/Games (prompt §5), katalogi danych. */
#ifndef GZ_PATHS_H
#define GZ_PATHS_H

#include <stddef.h>

typedef struct {
    char home[512];
    char games[560];         /* $HOME/Games */
    char config[600];        /* Games/Config */
    char bios[560];          /* Games/BIOS */
    char saves[560];         /* Games/Saves */
    char states[560];        /* Games/States */
    char screenshots[560];   /* Games/Screenshots */
    char data[560];          /* $HOME/.local/share/gamehub-zero */
    char logs[600];          /* data/logs */
} gz_paths;

/* Wykrywa $HOME (env, fallback getpwuid), tworzy całe drzewo katalogów.
 * Zwraca 0 przy sukcesie. Nadpisuje $GAMEHUB_HOME (testy/symulator). */
int gz_paths_init(gz_paths *p);

/* Globalna instancja (moduły korzystają po init w main/testach). */
const gz_paths *gz_paths_get(void);

/* Katalog gry (per-game root, Fala 3): katalog → on sam; plik →
 * dirname/nazwa-bez-rozszerzenia (NES/A.nes → NES/A). */
int gz_game_dir(const char *game_path, char *out, size_t outsz);

/* Katalog konfiguracji gry: <gra>/config — obok <gra>/saves i <gra>/states. */
int gz_game_config_dir(const char *game_path, char *out, size_t outsz);

/* Aktywny katalog danych gry: nowy per-game (gdy niepusty) > legacy
 * <Saves|States>/<platform>/<gra> (gdy niepusty) > nowy. kind: 0=zapisy,
 * 1=stany. Kompat: zapisy sprzed migracji wygrywają, dopóki są używane. */
int gz_game_data_dir(int kind, const char *game_path, const char *platform,
                     const char *game_name, char *out, size_t outsz);

#endif
