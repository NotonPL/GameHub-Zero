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

#endif
