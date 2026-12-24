/* GameHub Zero — uruchamianie emulatorów jako osobnych procesów (prompt §3, §12). */
#ifndef GZ_RUNNER_H
#define GZ_RUNNER_H

#include "gz_util.h"
#include <sys/types.h>

typedef struct {
    pid_t      pid;
    int        active;
    int        exit_status;     /* kod wyjścia po zakończeniu */
    int        signaled;        /* 1 = zabity sygnałem */
    gz_strlist argv;
    char       game_name[256];
} gz_session;

/* start: fork/execvp argv[0] (lista bez NULL; kończone automatycznie).
 * cwd=NULL: bez zmiany. log_path!=NULL: stdout/stderr dopisywane do pliku.
 * Własna grupa procesów (setpgid) — czyste zamykanie. */
int gz_session_start(gz_session *s, gz_strlist *argv, const char *cwd,
                     const char *log_path);
/* Poll: 0 = wciąż działa, 1 = zakończony (status dostępny), -1 = błąd. */
int gz_session_poll(gz_session *s);
/* Zakończ: SIGTERM, czeka grace_ms, potem SIGKILL. Zwraca wynik poll. */
int gz_session_stop(gz_session *s, int grace_ms);
void gz_session_free(gz_session *s);

/* Buduje ścieżkę logu uruchomienia gry: <logs>/launch-<ts>-<nazwa>.log */
void gz_session_log_path(const char *game_name, char *out, size_t outsz);

#endif
