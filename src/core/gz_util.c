#include "gz_util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <strings.h>            /* strncasecmp */
#include <sys/stat.h>
#include <sys/wait.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
#include <dirent.h>

/* ---------------- bufor ---------------- */

void gz_buf_init(gz_buf *b) { b->data = NULL; b->len = 0; b->cap = 0; }

void gz_buf_free(gz_buf *b) {
    free(b->data);
    gz_buf_init(b);
}

void gz_buf_clear(gz_buf *b) { b->len = 0; if (b->data) b->data[0] = 0; }

static void buf_reserve(gz_buf *b, size_t extra) {
    if (b->len + extra + 1 <= b->cap) return;
    size_t ncap = b->cap ? b->cap : 128;
    while (ncap < b->len + extra + 1) ncap *= 2;
    b->data = gz_xrealloc(b->data, ncap);
    b->cap = ncap;
}

void gz_buf_append(gz_buf *b, const char *s, size_t n) {
    if (!s || !n) return;
    buf_reserve(b, n);
    memcpy(b->data + b->len, s, n);
    b->len += n;
    b->data[b->len] = 0;
}

void gz_buf_puts(gz_buf *b, const char *s) {
    if (s) gz_buf_append(b, s, strlen(s));
}

void gz_buf_printf(gz_buf *b, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    va_list ap2;
    va_copy(ap2, ap);
    int n = vsnprintf(NULL, 0, fmt, ap);
    va_end(ap);
    if (n > 0) {
        buf_reserve(b, (size_t)n);
        vsnprintf(b->data + b->len, (size_t)n + 1, fmt, ap2);
        b->len += (size_t)n;
    }
    va_end(ap2);
}

char *gz_buf_detach(gz_buf *b) {
    char *d = b->data;
    if (!d) d = gz_strdup("");
    gz_buf_init(b);
    return d;
}

/* ---------------- strlist ---------------- */

void gz_strlist_init(gz_strlist *l) { l->items = NULL; l->len = 0; l->cap = 0; }

void gz_strlist_free(gz_strlist *l) {
    for (size_t i = 0; i < l->len; i++) free(l->items[i]);
    free(l->items);
    gz_strlist_init(l);
}

static void strlist_reserve(gz_strlist *l, size_t n) {
    if (l->len + n <= l->cap) return;
    size_t ncap = l->cap ? l->cap : 8;
    while (ncap < l->len + n) ncap *= 2;
    l->items = gz_xrealloc(l->items, ncap * sizeof(char *));
    l->cap = ncap;
}

void gz_strlist_push(gz_strlist *l, const char *s) {
    strlist_reserve(l, 1);
    l->items[l->len++] = gz_strdup(s ? s : "");
}

void gz_strlist_pushf(gz_strlist *l, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    char tmp[1024];
    vsnprintf(tmp, sizeof tmp, fmt, ap);
    va_end(ap);
    gz_strlist_push(l, tmp);
}

void gz_strlist_push_owned(gz_strlist *l, char *s) {
    strlist_reserve(l, 1);
    l->items[l->len++] = s;
}

/* ---------------- pamiec ---------------- */

void *gz_xmalloc(size_t n) {
    void *p = malloc(n ? n : 1);
    if (!p) { fprintf(stderr, "gamehub-zero: out of memory (%zu)\n", n); abort(); }
    return p;
}

void *gz_xcalloc(size_t n, size_t sz) {
    void *p = calloc(n ? n : 1, sz ? sz : 1);
    if (!p) { fprintf(stderr, "gamehub-zero: out of memory\n"); abort(); }
    return p;
}

void *gz_xrealloc(void *p, size_t n) {
    void *q = realloc(p, n ? n : 1);
    if (!q) { fprintf(stderr, "gamehub-zero: out of memory\n"); abort(); }
    return q;
}

char *gz_strdup(const char *s) {
    if (!s) return NULL;
    size_t n = strlen(s) + 1;
    char *d = gz_xmalloc(n);
    memcpy(d, s, n);
    return d;
}

char *gz_strndup(const char *s, size_t n) {
    if (!s) return NULL;
    size_t m = 0;
    while (m < n && s[m]) m++;
    char *d = gz_xmalloc(m + 1);
    memcpy(d, s, m);
    d[m] = 0;
    return d;
}

/* ---------------- pliki ---------------- */

int gz_read_file(const char *path, char **out, size_t *out_len) {
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return -1; }
    long sz = ftell(f);
    if (sz < 0) { fclose(f); return -1; }
    rewind(f);
    char *buf = gz_xmalloc((size_t)sz + 1);
    size_t got = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    buf[got] = 0;
    *out = buf;
    if (out_len) *out_len = got;
    return 0;
}

int gz_write_file(const char *path, const char *data, size_t len) {
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    size_t put = fwrite(data, 1, len, f);
    int rc = fclose(f);
    return (put == len && rc == 0) ? 0 : -1;
}

/* Uruchomienie procesu BEZ powłoki (kontrakt README: „nie używamy system()"
 * — wyłącznie execvp z listy argv). stdout/stderr → /dev/null.
 * Zwraca 0, gdy proces zakończył się kodem 0; -1 przy błędzie. */
int gz_run_argv(char *const argv[]) {
    if (!argv || !argv[0]) return -1;
    pid_t pid = fork();
    if (pid < 0) return -1;
    if (pid == 0) {
        int dn = open("/dev/null", O_RDWR);
        if (dn >= 0) { dup2(dn, 0); dup2(dn, 1); dup2(dn, 2); close(dn); }
        execvp(argv[0], argv);
        _exit(127);
    }
    int status = 0;
    while (waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR) return -1;
    }
    return (WIFEXITED(status) && WEXITSTATUS(status) == 0) ? 0 : -1;
}

static int mkdir_one(const char *path, int mode) {
    if (mkdir(path, mode) == 0) return 0;
    if (errno != EEXIST) return -1;
    /* EEXIST może oznaczać także zwykły plik albo symlink do niego.
     * Tylko istniejący katalog jest poprawnym rezultatem mkdir -p. */
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode) ? 0 : -1;
}

int gz_mkdirs(const char *path, int mode) {
    if (!path || !*path) return -1;
    char tmp[4096];
    size_t n = strlen(path);
    if (n >= sizeof tmp) return -1;
    memcpy(tmp, path, n + 1);
    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = 0;
            int rc = mkdir_one(tmp, mode);
            *p = '/';
            if (rc != 0) return -1;
        }
    }
    return mkdir_one(tmp, mode);
}

bool gz_file_exists(const char *path) {
    struct stat st;
    return stat(path, &st) == 0;
}

bool gz_is_dir(const char *path) {
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

/* ---------------- stringi ---------------- */

bool gz_starts_with(const char *s, const char *prefix) {
    if (!s || !prefix) return false;
    return strncmp(s, prefix, strlen(prefix)) == 0;
}

bool gz_ends_with(const char *s, const char *suffix) {
    if (!s || !suffix) return false;
    size_t ls = strlen(s), lf = strlen(suffix);
    return ls >= lf && strcmp(s + ls - lf, suffix) == 0;
}

bool gz_ends_with_ci(const char *s, const char *suffix) {
    if (!s || !suffix) return false;
    size_t ls = strlen(s), lf = strlen(suffix);
    if (ls < lf) return false;
    return gz_strcasecmp(s + ls - lf, suffix) == 0;
}

void gz_to_lower(char *s) {
    for (; *s; s++) *s = (char)tolower((unsigned char)*s);
}

char *gz_trim(char *s) {
    if (!s) return s;
    char *start = s;
    while (*start && isspace((unsigned char)*start)) start++;
    if (start != s) memmove(s, start, strlen(start) + 1);
    size_t len = strlen(s);
    while (len > 0 && isspace((unsigned char)s[len - 1])) s[--len] = 0;
    return s;
}

int gz_strcasecmp(const char *a, const char *b) {
    if (!a || !b) return a == b ? 0 : (a ? 1 : -1);
    while (*a && *b) {
        int ca = tolower((unsigned char)*a), cb = tolower((unsigned char)*b);
        if (ca != cb) return ca - cb;
        a++; b++;
    }
    return (unsigned char)*a - (unsigned char)*b;
}

char *gz_basename_noext(const char *path, char *out, size_t outsz) {
    const char *base = strrchr(path, '/');
    base = base ? base + 1 : path;
    snprintf(out, outsz, "%s", base);
    char *dot = strrchr(out, '.');
    if (dot && dot != out) *dot = 0;
    return out;
}

unsigned long gz_hash(const char *s) {
    unsigned long h = 1469598103934665603UL;
    if (!s) return h;
    for (; *s; s++) {
        h ^= (unsigned char)*s;
        h *= 1099511628211UL;
    }
    return h;
}

/* ---------------- formaty plików gier ---------------- */

static int read_at(const char *path, long off, void *buf, size_t n) {
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    if (fseek(f, off, SEEK_SET) != 0) { fclose(f); return 0; }
    size_t got = fread(buf, 1, n, f);
    fclose(f);
    return got == n;
}

bool gz_is_pe(const char *path) {
    unsigned char h[64];
    if (!path || !read_at(path, 0, h, sizeof h)) return false;
    if (h[0] != 'M' || h[1] != 'Z') return false;
    unsigned lfanew = (unsigned)h[0x3C] | ((unsigned)h[0x3D] << 8) |
                      ((unsigned)h[0x3E] << 16) | ((unsigned)h[0x3F] << 24);
    if (lfanew < 0x40 || lfanew > 0x10000) return false;
    unsigned char sig[4];
    if (!read_at(path, (long)lfanew, sig, 4)) return false;
    return sig[0] == 'P' && sig[1] == 'E' && sig[2] == 0 && sig[3] == 0;
}

bool gz_is_dos_mz(const char *path) {
    unsigned char h[2];
    if (!path || !read_at(path, 0, h, 2)) return false;
    if (h[0] != 'M' || h[1] != 'Z') return false;
    return !gz_is_pe(path);
}

bool gz_is_elf(const char *path, unsigned short *machine) {
    unsigned char h[20];
    if (!path || !read_at(path, 0, h, sizeof h)) return false;
    if (h[0] != 0x7f || h[1] != 'E' || h[2] != 'L' || h[3] != 'F') return false;
    if (machine) *machine = (unsigned short)(h[18] | ((unsigned)h[19] << 8));
    return true;
}

/* Nazwy plików/ów instalatora i narzędzi (pomijane przy szukaniu launchera). */
static int is_tool_name(const char *name) {
    static const char *const pre[] = { "unins", "setup", "install",
                                      "uninstall", "dosbox", NULL };
    for (int i = 0; pre[i]; i++)
        if (!strncasecmp(name, pre[i], strlen(pre[i]))) return 1;
    return 0;
}

static int looks_dos_file(const char *path, const char *name) {
    if (gz_ends_with_ci(name, ".exe"))
        /* narzędzia (setup/install/unins/dosbox…) pomijane także dla .exe —
         * wcześniej dotyczyło to tylko .com/.bat i instalator DOS potrafił
         * zostać wybrany jako „launcher" gry (np. przy starcie TES Arena) */
        return gz_is_dos_mz(path) && !is_tool_name(name);
    if (gz_ends_with_ci(name, ".com") || gz_ends_with_ci(name, ".bat"))
        return !is_tool_name(name);
    return 0;
}

/* Fallback: gdy katalog ma TYLKO pliki narzędzi (np. sam setup.exe) —
 * lepiej uruchomić instalator niż „nie znaleziono launchera". */
static int looks_dos_file_tool(const char *path, const char *name) {
    if (gz_ends_with_ci(name, ".exe")) return gz_is_dos_mz(path);
    if (gz_ends_with_ci(name, ".com") || gz_ends_with_ci(name, ".bat"))
        return 1;
    return 0;
}

int gz_dos_launcher(const char *dir, char *out, size_t outsz) {
    if (!dir || !out || !outsz) return -1;
    out[0] = 0;
    DIR *dp = opendir(dir);
    if (!dp) return -1;
    char dname[512];
    gz_basename_noext(dir, dname, sizeof dname);

    char best[1024]; int best_tier = 99; int found = 0;
    struct dirent *e;
    while ((e = readdir(dp))) {
        if (e->d_name[0] == '.') continue;
        char p[2048];
        snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
        struct stat st;
        if (stat(p, &st) != 0 || !S_ISREG(st.st_mode)) continue;
        if (!looks_dos_file(p, e->d_name)) continue;

        /* tier0: nazwa jak katalog;1: .bat; 2: .exe; 3: .com */
        int tier = 3;
        if (gz_ends_with_ci(e->d_name, ".exe")) tier = 2;
        if (gz_ends_with_ci(e->d_name, ".com")) tier = 3;
        if (gz_ends_with_ci(e->d_name, ".bat")) tier = 1;
        char ne[512];
        snprintf(ne, sizeof ne, "%s", e->d_name);
        size_t nl = strlen(ne);
        while (nl > 0 && ne[nl - 1] != '.') nl--;   /* obetnij rozszerzenie */
        if (nl > 0 && ne[nl - 1] == '.') ne[nl - 1] = 0;
        if (nl > 1 && gz_strcasecmp(ne, dname) == 0) tier = 0;

        if (!found || tier < best_tier ||
            (tier == best_tier && gz_strcasecmp(e->d_name, best) < 0)) {
            snprintf(best, sizeof best, "%s", e->d_name);
            best_tier = tier;
            found = 1;
        }
    }
    closedir(dp);
    if (!found) {
        /* druga passa: same narzędzia (setup.exe…) — lepsze to niż nic */
        dp = opendir(dir);
        if (!dp) return -1;
        best_tier = 99;
        while ((e = readdir(dp))) {
            if (e->d_name[0] == '.') continue;
            char p[2048];
            snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
            struct stat st;
            if (stat(p, &st) != 0 || !S_ISREG(st.st_mode)) continue;
            if (!looks_dos_file_tool(p, e->d_name)) continue;
            int tier = 4;
            if (gz_ends_with_ci(e->d_name, ".exe")) tier = 2;
            if (gz_ends_with_ci(e->d_name, ".bat")) tier = 1;
            if (!found || tier < best_tier ||
                (tier == best_tier && gz_strcasecmp(e->d_name, best) < 0)) {
                snprintf(best, sizeof best, "%s", e->d_name);
                best_tier = tier;
                found = 1;
            }
        }
        closedir(dp);
    }
    if (!found) return -1;
    snprintf(out, outsz, "%s", best);
    return 0;
}

int gz_linux_launcher(const char *dir, char *out, size_t outsz) {
    if (!dir || !out || !outsz) return -1;
    out[0] = 0;
    DIR *dp = opendir(dir);
    if (!dp) return -1;
    char dname[512];
    gz_basename_noext(dir, dname, sizeof dname);

    struct dirent *e;
    while ((e = readdir(dp))) {
        if (e->d_name[0] == '.') continue;
        char p[2048];
        snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
        struct stat st;
        if (stat(p, &st) != 0 || !S_ISREG(st.st_mode)) continue;
        if (gz_is_elf(p, NULL) && gz_strcasecmp(e->d_name, dname) == 0) {
            snprintf(out, outsz, "%s", p);
            closedir(dp);
            return 0;
        }
        if (gz_ends_with_ci(e->d_name, ".sh")) {
            char ne[512];
            snprintf(ne, sizeof ne, "%s", e->d_name);
            size_t nl = strlen(ne);
            if (nl > 3) ne[nl - 3] = 0;             /* obetnij .sh */
            if (gz_strcasecmp(ne, dname) == 0) {
                snprintf(out, outsz, "%s", p);
                closedir(dp);
                return 0;
            }
        }
    }
    closedir(dp);
    return -1;
}
