#include "gz_perf.h"
#include "gz_util.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <time.h>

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

    double l1 = 0, l5 = 0, l15 = 0;
    if (getloadavg(&l1, 3) == 3) { (void)l5; (void)l15; }
    out->cpu_1m = l1;

    FILE *u = fopen("/proc/uptime", "r");
    if (u) {
        double up = 0;
        if (fscanf(u, "%lf", &up) == 1) out->uptime_s = (long)up;
        fclose(u);
    }
    return 0;
}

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
