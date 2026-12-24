/* GameHub Zero — nasłuch zmian w ~/Games (inotify): nowe gry widoczne od razu. */
#ifndef GZ_WATCH_H
#define GZ_WATCH_H

typedef struct {
    int  fd;              /* inotify, -1 = brak */
    char root[512];
} gz_watch;

/* Dodaje rekursem watche na drzewo root (pomija Config/Saves/States/...).
 * Zwraca 0 przy sukcesie; awaria inotify nie jest fatalna (rescan ręczny). */
int  gz_watch_open(gz_watch *w, const char *root);
int  gz_watch_fd(const gz_watch *w);
/* Odczytuje zdarzenia (nonblock). 1 = istotna zmiana gier pod root. */
int  gz_watch_drain(gz_watch *w);
/* Zamknij i otwórz ponownie (odświeżenie watchy po nowych katalogach). */
int  gz_watch_refresh(gz_watch *w);
void gz_watch_close(gz_watch *w);

#endif
