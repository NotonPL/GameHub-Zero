#include "gz_log.h"
#include "gz_util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <time.h>
#include <unistd.h>
#include <dirent.h>
#include <sys/stat.h>

static FILE *g_log = NULL;
static gz_log_level g_level = GZ_LOG_INFO;
static int g_echo = 0;
static char g_path[1024];

static const char *lvl_name(gz_log_level l) {
    switch (l) {
        case GZ_LOG_DEBUG: return "DEBUG";
        case GZ_LOG_INFO:  return "INFO";
        case GZ_LOG_WARN:  return "WARN";
        default:           return "ERROR";
    }
}

static void rotate_if_big(const char *path) {
    struct stat st;
    if (stat(path, &st) != 0 || st.st_size < 512 * 1024) return;
    char a[1100], b[1100];
    snprintf(a, sizeof a, "%s.4", path);
    remove(a);
    for (int i = 3; i >= 1; i--) {
        snprintf(a, sizeof a, "%s.%d", path, i);
        snprintf(b, sizeof b, "%s.%d", path, i + 1);
        rename(a, b);
    }
    snprintf(a, sizeof a, "%s.1", path);
    rename(path, a);
}

/* Ogranicz liczbę plików (reguła gh0st-app17: pliki nie rosną bez
 * końca): codzienne gamehub-*.log zostawiamy14 dni, launch-*.log —
 *5 najnowszych. */
typedef struct { char name[300]; time_t m; } gz_launch_log;

static void prune_logs(const char *dir) {
    DIR *d = opendir(dir);
    if (!d) return;
    gz_launch_log launch[64];
    int nl = 0;
    time_t now = time(NULL);
    struct dirent *e;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        char path[1400];
        snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
        struct stat st;
        if (stat(path, &st) != 0) continue;
        if (!strncmp(e->d_name, "gamehub-", 8)) {
            if (now - st.st_mtime > 14 * 24 * 3600) unlink(path);
        } else if (!strncmp(e->d_name, "launch-", 7) && nl < 64) {
            snprintf(launch[nl].name, sizeof launch[0].name, "%s", e->d_name);
            launch[nl].m = st.st_mtime;
            nl++;
        }
    }
    closedir(d);
    /* malejąco po mtime; usuń wszystko poza5 najnowszymi */
    for (int i = 0; i < nl; i++)
        for (int j = i + 1; j < nl; j++)
            if (launch[j].m > launch[i].m) {
                gz_launch_log tmp = launch[i];
                launch[i] = launch[j];
                launch[j] = tmp;
            }
    for (int i = 5; i < nl; i++) {
        char path[1400];
        snprintf(path, sizeof path, "%s/%s", dir, launch[i].name);
        unlink(path);
    }
}

int gz_log_open(const char *dir, gz_log_level level, int echo) {
    gz_log_close();
    g_level = level;
    g_echo = echo;
    if (!dir || !*dir) return -1;
    gz_mkdirs(dir, 0755);
    prune_logs(dir);
    time_t t = time(NULL);
    struct tm tm;
    localtime_r(&t, &tm);
    snprintf(g_path, sizeof g_path, "%s/gamehub-%04d%02d%02d.log",
             dir, tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday);
    rotate_if_big(g_path);
    g_log = fopen(g_path, "a");
    return g_log ? 0 : -1;
}

void gz_log_close(void) {
    if (g_log) { fclose(g_log); g_log = NULL; }
}

void gz_log_write(gz_log_level lvl, const char *fmt, ...) {
    if (lvl < g_level) return;
    char msg[2048];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);

    time_t t = time(NULL);
    struct tm tm;
    localtime_r(&t, &tm);
    char stamp[32];
    strftime(stamp, sizeof stamp, "%H:%M:%S", &tm);

    if (g_log) {
        fprintf(g_log, "%s %-5s %s\n", stamp, lvl_name(lvl), msg);
        fflush(g_log);
    }
    if (g_echo || !g_log)
        fprintf(stderr, "[%s] %-5s %s\n", stamp, lvl_name(lvl), msg);
}
