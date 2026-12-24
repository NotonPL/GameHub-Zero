/* GameHub Zero — centralny system zapisów (prompt §9). */
#ifndef GZ_SAVES_H
#define GZ_SAVES_H

#include <stddef.h>

/* Tworzy aktywne katalogi zapisów i stanów gry (per-game po migracji,
 * legacy <Saves|States>/<platform>/<gra> dopóki niepusty). */
int gz_saves_ensure(const char *game_path, const char *platform,
                    const char *game_name);

/* Kopie zapasowe: kopiuje pliki zapisów (*.srm, *.sav, *.eep, *.sfo…) do
 * <plik>.bak.<timestamp> w tym samym katalogu. Zwraca liczbę kopii. */
int gz_saves_backup(const char *game_path, const char *platform,
                    const char *game_name);

/* Usuwa zapisy i stany gry (TYLKO po potwierdzeniu w UI). Zwraca 0+. */
int gz_saves_delete(const char *game_path, const char *platform,
                    const char *game_name);

/* Wypisuje pliki zapisów gry (dla UI). Zwraca liczbę. */
int gz_saves_list(const char *game_path, const char *platform,
                  const char *game_name, char out[][512], int max);

#endif
