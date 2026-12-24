/* GameHub Zero — Performance Manager: odczyt RAM/CPU (prompt §10). */
#ifndef GZ_PERF_H
#define GZ_PERF_H

typedef struct {
    long mem_total_kb;
    long mem_avail_kb;
    double cpu_percent;      /* od ostatniego wywołania (pierwsze = 0) */
    double cpu_1m;           /* load average */
    long uptime_s;
} gz_perf_sample;


int gz_perf_read(gz_perf_sample *out);

/* Warstwa cache (Fala 7): odświeżana najwyżej1×/s z ticka;
 * rysowania czytają TYLKO cache — zero odczytów /proc na klatkę. */
void gz_perf_refresh(void);            /* wymuś odświeżenie cache */
const gz_perf_sample *gz_perf_cached(void);  /* ostatni cache (tick odświeża) */

/* Statystyki SAMEGO launchera (CPU% oknem1 s, RSS, szczyt RSS z VmHWM). */
double gz_perf_self_cpu_pct(void);
long   gz_perf_self_rss_kb(void);
long   gz_perf_self_peak_kb(void);

/* Prosty bufor historii do wykresu w UI (kolejka 60 próbek CPU%). */
void  gz_perf_hist_push(double cpu);
int   gz_perf_hist_len(void);
double gz_perf_hist_at(int i);   /* 0 = najstarsza */

/* Statystyki OBCEGO procesu (uruchomiony emulator): CPU% od poprzedniego
 * wywołania (pierwsze = 0) + RSS/VmHWM w KB. pid<=0 → -1. Trzyma własny
 * poprzedni stan per pid (jedna obserwacja naraz — launcher uruchamia
 * jedną grę). Do ekranu sesji gry i --bench. */
typedef struct {
    double cpu_pct;         /* 0…100 na rdzeń (jak top) */
    long   rss_kb;
    long   peak_kb;
    int    alive;
} gz_proc_sample;
int gz_perf_proc(long pid, gz_proc_sample *out);

#endif
