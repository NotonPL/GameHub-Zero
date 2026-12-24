#include "gz_perf.h"
#include "gz_util.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>   /* sysconf(_SC_CLK_TCK) */
#include <sys/types.h>

#define HIST 60
static double g_hist[HIST];
static int g_hist_len = 0;

static unsigned long long prev_idle = 0, prev_total = 0;

static int read_cpu(unsigned long long *idle, unsigned long long *total) {
    FILE *f = fopen("/proc/stat", "r");
    if (!f) return -1;
    char line[512];
    if (!fgets(line, sizeof line, f)) { fclose(f); return -1; }
    fclose(f);
    unsigned long long vals[10] = {0};
    int n = 0;
    char *save = NULL;
    for (char *tok = strtok_r(line, " ", &save); tok && n < 10;
         tok = strtok_r(NULL, " ", &save)) {
        if (n == 0 && strcmp(tok, "cpu") != 0) break;
        if (n > 0) vals[n - 1] = strtoull(tok, NULL, 10);
        n++;
    }
    if (n < 5) return -1;
    unsigned long long sum = 0;
    for (int i = 0; i < 10; i++) sum += vals[i];
    *idle = vals[3] + (vals[4] ? vals[4] : 0);   /* idle + iowait */
    *total = sum;
    return 0;
}

int gz_perf_read(gz_perf_sample *out) {
    memset(out, 0, sizeof *out);

    FILE *f = fopen("/proc/meminfo", "r");
    if (f) {
        char key[64];
        long val;
        char unit[32];
        while (fscanf(f, "%63s %ld %31s", key, &val, unit) == 3) {
            if (!strcmp(key, "MemTotal:")) out->mem_total_kb = val;
            else if (!strcmp(key, "MemAvailable:")) out->mem_avail_kb = val;
        }
        fclose(f);
    }

    unsigned long long idle = 0, total = 0;
    if (read_cpu(&idle, &total) == 0 && prev_total > 0 && total > prev_total) {
        unsigned long long dt = total - prev_total;
        unsigned long long di = idle - prev_idle;
        if (dt > 0)
            out->cpu_percent = 100.0 * (double)(dt - di) / (double)dt;
    }
    prev_idle = idle;
    prev_total = total;

    /* getloadavg zapisuje TABLICĘ nelem double'i — wcześniej &l1 z nelem=3
     * nadpisywało stos (stack-buffer-overflow wykryty przez ASan). */
    double la[3] = { 0, 0, 0 };
    if (getloadavg(la, 3) == 3) out->cpu_1m = la[0];

    FILE *u = fopen("/proc/uptime", "r");
    if (u) {
        double up = 0;
        if (fscanf(u, "%lf", &up) == 1) out->uptime_s = (long)up;
        fclose(u);
    }
    return 0;
}

/* ---------------- cache + statystyki procesu (Fala 7) ---------------- */
static gz_perf_sample g_cache;
static double g_self_cpu = 0.0;
static long g_self_rss_kb = 0, g_self_peak_kb = 0;
static unsigned long long g_prev_self_jiffies = 0;
static time_t g_prev_self_t = 0;

static void read_self_stats(void) {
    FILE *f = fopen("/proc/self/status", "r");
    if (f) {
        char line[256];
        while (fgets(line, sizeof line, f)) {
            if (!strncmp(line, "VmRSS:", 6)) g_self_rss_kb = strtol(line + 6, NULL, 10);
            else if (!strncmp(line, "VmHWM:", 6)) g_self_peak_kb = strtol(line + 6, NULL, 10);
        }
        fclose(f);
    }
    FILE *s = fopen("/proc/self/stat", "r");
    if (s) {
        char buf[512];
        if (fgets(buf, sizeof buf, s)) {
            char *rp = strrchr(buf, ')');   /* comm może zawierać spacje */
            unsigned long long ut = 0, st = 0;
            if (rp && sscanf(rp + 2, "%*c %*u %*u %*u %*u %*u %*u %*u %*u %*u "
                             "%*u %llu %llu", &ut, &st) == 2) {
                unsigned long long tot = ut + st;
                time_t now = time(NULL);
                if (g_prev_self_t > 0 && now > g_prev_self_t) {
                    long hz = sysconf(_SC_CLK_TCK);
                    double dt = (double)(now - g_prev_self_t) * (double)hz;
                    if (dt > 0 && tot >= g_prev_self_jiffies)
                        g_self_cpu = 100.0 * (double)(tot - g_prev_self_jiffies) / dt;
                }
                g_prev_self_jiffies = tot;
                g_prev_self_t = now;
            }
        }
        fclose(s);
    }
}

void gz_perf_refresh(void) {
    gz_perf_read(&g_cache);
    read_self_stats();
}

const gz_perf_sample *gz_perf_cached(void) {
    return &g_cache;
}

double gz_perf_self_cpu_pct(void) { return g_self_cpu; }
long gz_perf_self_rss_kb(void) { return g_self_rss_kb; }
long gz_perf_self_peak_kb(void) { return g_self_peak_kb; }

void gz_perf_hist_push(double cpu) {
    if (g_hist_len < HIST) {
        g_hist[g_hist_len++] = cpu;
    } else {
        memmove(g_hist, g_hist + 1, (HIST - 1) * sizeof(double));
        g_hist[HIST - 1] = cpu;
    }
}

int gz_perf_hist_len(void) { return g_hist_len; }

double gz_perf_hist_at(int i) {
    if (i < 0 || i >= g_hist_len) return 0;
    return g_hist[i];
}

/* ---------------- statystyki obcego procesu (emulator gry) ---------------- */
static long g_proc_pid = -1;
static unsigned long long g_proc_prev_jiffies = 0;
static struct timespec g_proc_prev_ts;

int gz_perf_proc(long pid, gz_proc_sample *out) {
    if (!out) return -1;
    memset(out, 0, sizeof *out);
    if (pid <= 0) return -1;

    char path[128];
    snprintf(path, sizeof path, "/proc/%ld/stat", pid);
    FILE *s = fopen(path, "r");
    if (!s) { g_proc_pid = -1; return -1; }   /* proces zakończony */
    char buf[1024];
    size_t got = fread(buf, 1, sizeof buf - 1, s);
    fclose(s);
    buf[got] = 0;
    char *rp = strrchr(buf, ')');             /* comm może mieć spacje/nawiasy */
    unsigned long long ut = 0, st = 0;
    char state = 0;
    /* od ") ": stan, potem pola do 13., utime=14 stime=15 (wg proc(5)) */
    if (rp && sscanf(rp + 2, "%c %*d %*d %*d %*d %*d %*u %*u %*u %*u "
                              "%*u %llu %llu", &state, &ut, &st) == 3) {
        out->alive = (state != 'Z');
        unsigned long long tot = ut + st;
        struct timespec now;
        clock_gettime(CLOCK_MONOTONIC, &now);
        long hz = sysconf(_SC_CLK_TCK);
        if (g_proc_pid == pid && g_proc_prev_ts.tv_sec) {
            double dt = (double)(now.tv_sec - g_proc_prev_ts.tv_sec) +
                        (double)(now.tv_nsec - g_proc_prev_ts.tv_nsec) / 1e9;
            if (dt > 0.05 && tot >= g_proc_prev_jiffies)
                out->cpu_pct = 100.0 * (double)(tot - g_proc_prev_jiffies) /
                               (dt * (double)hz);
        }
        g_proc_pid = pid;
        g_proc_prev_jiffies = tot;
        g_proc_prev_ts = now;
    } else {
        out->alive = 1;   /* nie sparsował, ale /proc istnieje */
    }
    snprintf(path, sizeof path, "/proc/%ld/status", pid);
    FILE *f = fopen(path, "r");
    if (f) {
        char line[256];
        while (fgets(line, sizeof line, f)) {
            if (!strncmp(line, "VmRSS:", 6)) out->rss_kb = strtol(line + 6, NULL, 10);
            else if (!strncmp(line, "VmHWM:", 6)) out->peak_kb = strtol(line + 6, NULL, 10);
        }
        fclose(f);
    }
    return 0;
}
