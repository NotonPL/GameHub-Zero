/* GameHub Zero — usuwanie aplikacji (patrz gz_uninstall.c).
 * Dwie komendy:
 *   --uninstall        → odinstaluj aplikację (dpkg -r), dane zostają
 *   --uninstall-purge  → czyste usunięcie: aplikacja + dane aplikacji
 * Gry, save'y, stany i BIOS użytkownika NIGDY nie są usuwane. */
#ifndef GZ_UNINSTALL_H
#define GZ_UNINSTALL_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Buduje listę ścieżek danych aplikacji do usunięcia (tylko istniejące).
 * purge=0 → pusta lista (zwykłe usunięcie nie rusza danych).
 * Zwraca liczbę ścieżek (0..max). Każdy wpis jest bezpieczny: bezwzględna
 * ścieżka w obrębie $HOME, nigdy sam $HOME ani ~/Games (gry zostają). */
int gz_uninstall_targets(int purge, char out[][640], int max);

/* Pełny przepływ: pokaż plan → potwierdzenie (pomijalne assume_yes) →
 * usuń dane (jeśli purge) → dpkg -r gamehub-zero (root wprost, inaczej sudo).
 * Env: GAMEHUB_UNINSTALL_DRYRUN=1 → pokaż plan i nic nie rób (testy).
 * Zwraca 0 = sukces / anulowane, -1 = błąd. */
int gz_uninstall_run(int purge, int assume_yes);

#ifdef __cplusplus
}
#endif
#endif /* GZ_UNINSTALL_H */
