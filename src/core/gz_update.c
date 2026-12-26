/* GameHub Zero — aktualizacja zdalna (patrz gz_update.h).
 * Kontrakt bezpieczeństwa: żadnego system(); wszystkie procesy przez
 * fork+execvp z listy argv. Sieć tylko na wyraźne `--update` użytkownika. */
#include "gz_update.h"
#include "gz_json.h"
#include "gz_i18n.h"
#include "../ui/gz_ui.h"   /* GZ_VERSION */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <time.h>
#include <limits.h>
#include <strings.h>
#include <ctype.h>
#include <errno.h>
#include <signal.h>

#define GZ_UPDATE_API \
    "https://api.github.com/repos/NotonPL/GameHub-Zero/releases/latest"

#ifdef __aarch64__
#define GZ_UPDATE_ARCH "arm64"
#else
#define GZ_UPDATE_ARCH "amd64"
#endif

/* ---------- porównywanie wersji ---------- */

static const char *skip_v(const char *s) {
    return (s && (*s == 'v' || *s == 'V')) ? s + 1 : s;
}

static unsigned long long version_number(const char **sp) {
    const char *s = *sp;
    unsigned long long n = 0;
    while (*s >= '0' && *s <= '9') {
        unsigned digit = (unsigned)(*s - '0');
        /* Nie pozwalamy na overflow; przepełniony składnik jest po prostu
         * większy od każdego składnika mieszczącego się w zakresie. */
        if (n > (ULLONG_MAX - digit) / 10) n = ULLONG_MAX;
        else n = n * 10 + digit;
        s++;
    }
    *sp = s;
    return n;
}

int gz_update_cmp_ver(const char *a, const char *b) {
    a = skip_v(a); b = skip_v(b);
    if (!a) a = "";
    if (!b) b = "";
    for (;;) {
        unsigned long long na = version_number(&a);
        unsigned long long nb = version_number(&b);
        if (na < nb) return -1;
        if (na > nb) return 1;

        /* Suffix prerelease/build nie uczestniczy w porównaniu stable.
         * Ważne: każdy niecyfrowy sufiks kończy tę stronę, nie tylko -/+;
         * inaczej "1.2rc1" mogło kręcić się w nieskończonej pętli. */
        if (*a && *a != '.') a = "";
        if (*b && *b != '.') b = "";
        if (*a == '.') a++;
        if (*b == '.') b++;
        if (!*a && !*b) return 0;
        /* Brak kolejnego składnika oznacza zero: 1.2 == 1.2.0,
         * ale 1.2 < 1.2.1. Pętla zawsze przesuwa co najmniej jeden wskaźnik
         * albo kończy się, więc nie ma ryzyka zawieszenia. */
    }
}

/* ---------- parsowanie odpowiedzi GitHub API ---------- */

static int valid_release_url(const char *url) {
    if (!url || strncmp(url, "https://", 8) != 0) return 0;
    for (const unsigned char *p = (const unsigned char *)url; *p; p++)
        if (*p <= 0x20 || *p == 0x7f) return 0;
    return 1;
}

static int valid_arch(const char *arch) {
    if (!arch || !*arch) return 0;
    for (const unsigned char *p = (const unsigned char *)arch; *p; p++)
        if (!isalnum(*p) && *p != '_' && *p != '-') return 0;
    return 1;
}

int gz_update_parse_latest(const char *json, size_t len, const char *arch,
                           gz_release_info *out) {
    if (!json || !out) return -1;
    memset(out, 0, sizeof *out);
    if (!arch || !*arch) arch = GZ_UPDATE_ARCH;
    if (!valid_arch(arch)) return -1;

    char err[128];
    gz_json *root = gz_json_parse(json, len, err, sizeof err);
    if (!root) return -1;

    const char *tag = gz_json_str(gz_json_get(root, "tag_name"), "");
    if (!tag[0] || strlen(tag) >= sizeof out->tag) {
        gz_json_free(root);
        return -1;
    }
    snprintf(out->tag, sizeof out->tag, "%s", tag);
    snprintf(out->ver, sizeof out->ver, "%s", skip_v(tag));

    /* Preferujemy pakiet z wersją; stabilna nazwa jest tylko fallbackiem.
     * Nie akceptujemy przypadkowych assetów z końcówką _arm64.deb. */
    gz_json *assets = gz_json_get(root, "assets");
    size_t n = gz_json_len(assets);
    char expected_name[192], stable_name[192];
    if (snprintf(expected_name, sizeof expected_name, "gamehub-zero_%s_%s.deb",
                 out->ver, arch) >= (int)sizeof expected_name ||
        snprintf(stable_name, sizeof stable_name, "gamehub-zero_%s.deb", arch) >=
        (int)sizeof stable_name) {
        gz_json_free(root);
        return -1;
    }
    int have_exact = 0;
    for (size_t i = 0; i < n; i++) {
        gz_json *a = gz_json_at(assets, i);
        const char *name = gz_json_str(gz_json_get(a, "name"), "");
        const char *url  = gz_json_str(gz_json_get(a, "browser_download_url"), "");
        int exact = !strcmp(name, expected_name);
        int stable = !strcmp(name, stable_name);
        int safe_name = (exact || stable) && strlen(name) < sizeof out->deb_name &&
                        !strchr(name, '/') && !strchr(name, '\\');
        for (const unsigned char *p = (const unsigned char *)name; *p; p++)
            if (*p <= 0x20 || *p == 0x7f) safe_name = 0;
        int safe_url = valid_release_url(url);
        if (safe_name && safe_url && strlen(url) < sizeof out->deb_url &&
            (!out->deb_url[0] || (exact && !have_exact))) {
            snprintf(out->deb_name, sizeof out->deb_name, "%s", name);
            snprintf(out->deb_url, sizeof out->deb_url, "%s", url);
            have_exact = exact;
        }
        if (!strcmp(name, "SHA256SUMS") && safe_url &&
            strlen(url) < sizeof out->sums_url && !out->sums_url[0]) {
            snprintf(out->sums_url, sizeof out->sums_url, "%s", url);
        }
    }
    gz_json_free(root);
    return out->deb_url[0] ? 0 : -1;
}

/* ---------- procesy pomocnicze ---------- */

static long long monotonic_ms(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0)
        return (long long)time(NULL) * 1000;
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* Zwraca kod wyjścia, 127 = nie znaleziono, 124 = przekroczony limit.
 * timeout_sec <= 0 oznacza brak limitu. Dla procesu sieciowego
 * limit musi obejmować także samo waitpid(): -T/--max-time nie wystarczą,
 * bo narzędzie może utknąć w DNS, TLS albo w potomnym procesie. */
static int run_argv_timeout(char *const argv[], int timeout_sec) {
    pid_t pid = fork();
    if (pid < 0) return -1;
    if (pid == 0) {
        setpgid(0, 0);
        execvp(argv[0], argv);
        _exit(127);
    }
    setpgid(pid, pid); /* bezpieczne także gdy child jeszcze nie wykonał setpgid */

    int st = 0;
    if (timeout_sec <= 0) {
        while (waitpid(pid, &st, 0) < 0) {
            if (errno != EINTR) return -1;
        }
    } else {
        long long now = monotonic_ms();
        long long deadline = (now >= 0) ? now + (long long)timeout_sec * 1000 : -1;
        for (;;) {
            pid_t wr = waitpid(pid, &st, WNOHANG);
            if (wr == pid) break;
            if (wr < 0) {
                if (errno == EINTR) continue;
                return -1;
            }
            now = monotonic_ms();
            if (now >= 0 && deadline >= 0 && now >= deadline) {
                /* Zabij całą grupę, nie tylko powłokę curl/wget. */
                kill(-pid, SIGKILL);
                kill(pid, SIGKILL);
                while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
                return 124;
            }
            struct timespec pause = { 0, 50000000 }; /* 50 ms */
            while (nanosleep(&pause, &pause) != 0 && errno == EINTR) {}
        }
    }
    if (WIFEXITED(st)) return WEXITSTATUS(st);
    if (WIFSIGNALED(st)) return 128 + WTERMSIG(st);
    return -1;
}

static int run_argv(char *const argv[]) {
    /* dpkg również nie może zatrzymać aktualizacji na czas nieokreślony. */
    return run_argv_timeout(argv, 300) == 0 ? 0 : -1;
}

/* ostatnia przyczyna błędu sieci (do komunikatów) */
int gz_update_net_rc = 0;      /* kod curl; 127 = brak narzędzia */
int gz_update_net_tool = 0;    /* 0 = brak curl i wget, 1 = curl, 2 = wget */

static int fetch_timeout(int package) {
    const char *override = getenv("GAMEHUB_UPDATE_NET_TIMEOUT");
    if (override && *override) {
        char *end = NULL;
        long value = strtol(override, &end, 10);
        if (end && *end == 0 && value >= 1 && value <= 3600) return (int)value;
    }
    return package ? 300 : 45;
}

/* pobierz url → out (curl, fallback wget); sukces = 0 */
static int fetch_url(const char *url, const char *out, int package) {
    if (!valid_release_url(url) || !out || !*out) return -1;
    int timeout = fetch_timeout(package);
    char timeout_arg[16];
    snprintf(timeout_arg, sizeof timeout_arg, "%d", timeout);
    unlink(out);
    char *curlv[] = { "curl", "-fsSL", "--proto", "=https",
                      "--proto-redir", "=https", "--connect-timeout", "10",
                      "--max-time", timeout_arg, "-o", (char *)out, "--", (char *)url, NULL };
    int rc = run_argv_timeout(curlv, timeout);
    gz_update_net_tool = (rc == 127) ? 0 : 1;
    if (rc == 0) { gz_update_net_rc = 0; return 0; }
    gz_update_net_rc = rc;
    unlink(out);

    char *wgetv[] = { "wget", "-q", "-t", "1", "-T", timeout_arg,
                      "-O", (char *)out, "--", (char *)url, NULL };
    int wrc = run_argv_timeout(wgetv, timeout);
    if (wrc == 0) { gz_update_net_tool = 2; gz_update_net_rc = 0; return 0; }
    if (gz_update_net_tool == 0) {
        gz_update_net_tool = (wrc == 127) ? 0 : 2;
        gz_update_net_rc = wrc;
    }
    unlink(out);
    return -1;
}

/* przetłumacz kod błędu curl na ludzki komunikat + wskazówkę */
static void net_error_help(void) {
    int rc = gz_update_net_rc;
    if (gz_update_net_tool == 0) {
        fprintf(stderr, "%s", T(
            "hint: neither curl nor wget is installed - install one: apt install curl (or busybox wget)\n",
            "wskazówka: brak curl i wget — zainstaluj jedno: apt install curl (albo busybox wget)\n"));
        return;
    }
    if (gz_update_net_tool == 2 && rc != 28 && rc != 124) {
        fprintf(stderr, T("hint: wget exit code %d - run 'gamehub-zero --doctor' for full diagnostics\n",
                          "wskazówka: kod błędu wget %d — uruchom 'gamehub-zero --doctor' po pełną diagnostykę\n"),
                rc);
        return;
    }
    /* kody wyjscia curl: 6=DNS, 7=polaczenie, 28/124=timeout, 35/51/60/77=SSL/TLS */
    if (rc == 6) {
        fprintf(stderr, "%s", T(
            "hint: DNS cannot resolve api.github.com — check network/Wi-Fi (try: ping github.com)\n",
            "wskazówka: DNS nie rozwiązuje api.github.com — sprawdź sieć/Wi-Fi (spróbuj: ping github.com)\n"));
    } else if (rc == 7) {
        fprintf(stderr, "%s", T(
            "hint: no connection to GitHub - is the network up? (try: ping github.com)\n",
            "wskazówka: brak połączenia z GitHubem — czy sieć działa? (spróbuj: ping github.com)\n"));
    } else if (rc == 28 || rc == 124) {
        fprintf(stderr, "%s", T(
            "hint: connection timed out - network too slow or blocked (firewall/proxy?)\n",
            "wskazówka: przekroczony czas połączenia — sieć za wolna albo blokowana (firewall/proxy?)\n"));
    } else if (rc == 35 || rc == 51 || rc == 60 || rc == 77 || rc == 90) {
        time_t now = time(NULL);
        struct tm tmv;
        char tbuf[64] = "?";
        if (localtime_r(&now, &tmv)) strftime(tbuf, sizeof tbuf, "%Y-%m-%d %H:%M", &tmv);
        fprintf(stderr, T(
            "hint: TLS/SSL error - the device clock may be wrong (system date is now: %s).\n"
            "      Certificates are only valid between their dates; set the clock first:\n"
            "      sudo date -s \"2026-12-24 12:00\"   (or enable NTP: sudo timedatectl set-ntp true)\n",
            "wskazówka: błąd TLS/SSL — zegar urządzenia może być przestawiony (data systemowa: %s).\n"
            "      Certyfikaty działają tylko w swoim zakresie dat; najpierw ustaw zegar:\n"
            "      sudo date -s \"2026-12-24 12:00\"   (albo włącz NTP: sudo timedatectl set-ntp true)\n"),
            tbuf);
    } else {
        fprintf(stderr, T("hint: curl exit code %d - run 'gamehub-zero --doctor' for full diagnostics\n",
                          "wskazówka: kod błędu curl %d — uruchom 'gamehub-zero --doctor' po pełną diagnostykę\n"),
                rc);
    }
}

static int valid_sha256(const char *s) {
    if (!s || strlen(s) != 64) return 0;
    for (size_t i = 0; i < 64; i++)
        if (!isxdigit((unsigned char)s[i])) return 0;
    return 1;
}

/* sha256 pliku przez sha256sum → hex w out (64 znaki); 0 = sukces */
static int file_sha256(const char *path, char *out, size_t outsz) {
    int pfd[2];
    if (pipe(pfd) != 0) return -1;
    pid_t pid = fork();
    if (pid < 0) { close(pfd[0]); close(pfd[1]); return -1; }
    if (pid == 0) {
        dup2(pfd[1], 1);
        close(pfd[0]); close(pfd[1]);
        char *v[] = { "sha256sum", "--", (char *)path, NULL };
        execvp("sha256sum", v);
        _exit(127);
    }
    close(pfd[1]);
    char buf[128];
    size_t used = 0;
    while (used < sizeof buf - 1) {
        ssize_t r = read(pfd[0], buf + used, sizeof buf - 1 - used);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) break;
        used += (size_t)r;
    }
    close(pfd[0]);
    int st = 0;
    pid_t waited;
    do { waited = waitpid(pid, &st, 0); } while (waited < 0 && errno == EINTR);
    if (waited < 0 || used == 0 || !WIFEXITED(st) || WEXITSTATUS(st) != 0) return -1;
    buf[used] = 0;
    /* wynik: „<hex>  <plik>\" */
    char *sp = strchr(buf, ' ');
    if (sp) *sp = 0;
    if (!valid_sha256(buf) || strlen(buf) >= outsz) return -1;
    snprintf(out, outsz, "%s", buf);
    return 0;
}

/* znajdź sumę dla pliku w SHA256SUMS („<hex>  <nazwa>\") */
static int sums_lookup(const char *sums_path, const char *fname,
                       char *out, size_t outsz) {
    FILE *f = fopen(sums_path, "r");
    if (!f) return -1;
    char line[512];
    int found = -1;
    while (fgets(line, sizeof line, f)) {
        char hex[128], name[256];
        if (sscanf(line, "%127s %255s", hex, name) == 2) {
            const char *base = strrchr(name, '/');
            base = base ? base + 1 : name;
            if (!strcmp(base, fname) && valid_sha256(hex) && strlen(hex) < outsz) {
                snprintf(out, outsz, "%s", hex);
                found = 0;
                break;
            }
        }
    }
    fclose(f);
    return found;
}

static long read_file_all(const char *path, char *buf, size_t cap) {
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    size_t n = fread(buf, 1, cap - 1, f);
    fclose(f);
    buf[n] = 0;
    return (long)n;
}

/* ---------- pełny przepływ ---------- */

int gz_update_run(int check_only) {
    const char *tmp = getenv("GAMEHUB_UPDATE_TMP");
    if (!tmp || !*tmp) tmp = "/tmp";

    printf("%s", T("GameHub Zero — update (GitHub Releases, stable)\n",
                   "GameHub Zero — aktualizacja (GitHub Releases, stabilne)\n"));
    printf(T("Current version: %s\n", "Obecna wersja: %s\n"), GZ_VERSION);

    char json_path[512];
    snprintf(json_path, sizeof json_path, "%s/gz-latest-release.json", tmp);
    printf("%s", T("Checking latest release...\n", "Sprawdzam najnowsze wydanie...\n"));
    if (fetch_url(GZ_UPDATE_API, json_path, 0) != 0) {
        fprintf(stderr, "%s", T("error: cannot reach GitHub (network down? need curl or wget)\n",
                                "błąd: nie mogę połączyć się z GitHubem (brak sieci? potrzebny curl lub wget)\n"));
        net_error_help();
        return -1;
    }
    static char jsonbuf[256 * 1024];
    long jl = read_file_all(json_path, jsonbuf, sizeof jsonbuf);
    if (jl <= 0) {
        fprintf(stderr, "%s", T("error: empty release data\n",
                                "błąd: puste dane wydania\n"));
        return -1;
    }

    /* arch: z env (testy / nietypowe instalacje) albo z kompilacji */
    const char *arch = getenv("GAMEHUB_UPDATE_ARCH");
    if (!arch || !*arch) arch = GZ_UPDATE_ARCH;
    gz_release_info rel;
    if (gz_update_parse_latest(jsonbuf, (size_t)jl, arch, &rel) != 0) {
        fprintf(stderr, T("error: cannot parse release info or no .deb asset for architecture '%s'\n"
                          "hint: expected gamehub-zero_<version>_%s.deb or gamehub-zero_%s.deb\n",
                          "błąd: nie rozumiem danych wydania albo brak pakietu .deb dla architektury '%s'\n"
                          "wskazówka: oczekiwano gamehub-zero_<wersja>_%s.deb albo gamehub-zero_%s.deb\n"),
                arch, arch, arch);
        return -1;
    }

    int cmp = gz_update_cmp_ver(GZ_VERSION, rel.ver);
    if (cmp >= 0) {
        printf(T("Up to date (%s).\n", "Masz aktualną wersję (%s).\n"), GZ_VERSION);
        return 0;
    }
    printf(T("New version available: %s → %s\n",
             "Dostępna nowsza wersja: %s → %s\n"), GZ_VERSION, rel.ver);

    if (check_only) {
        printf("%s", T("Run: sudo gamehub-zero --update\n",
                 "Uruchom: sudo gamehub-zero --update\n"));
        printf("%s", T("(if 'gamehub-zero' is not found: sudo /usr/share/APPLaunch/bin/gamehub-zero --update)\n",
                 "(jeśli nie ma komendy 'gamehub-zero': sudo /usr/share/APPLaunch/bin/gamehub-zero --update)\n"));
        return 1;
    }

    /* pobierz .deb */
    char deb_path[512];
    snprintf(deb_path, sizeof deb_path, "%s/%s", tmp, rel.deb_name);
    printf(T("Downloading %s...\n", "Pobieram %s...\n"), rel.deb_name);
    if (fetch_url(rel.deb_url, deb_path, 1) != 0) {
        fprintf(stderr, "%s", T("error: download failed\n", "błąd: pobieranie nie powiodło się\n"));
        net_error_help();
        return -1;
    }

    /* Instalacja bez weryfikacji SHA256 byłaby niebezpieczna: brak SUMS,
     * błąd pobierania, niepoprawny wpis albo niezgodna suma zatrzymuje
     * aktualizację przed uruchomieniem dpkg. */
    if (!rel.sums_url[0]) {
        fprintf(stderr, "%s", T("error: release has no SHA256SUMS — refusing to install\n",
                                "błąd: wydanie nie ma SHA256SUMS — przerywam instalację\n"));
        return -1;
    }
    char sums_path[512];
    snprintf(sums_path, sizeof sums_path, "%s/SHA256SUMS", tmp);
    if (fetch_url(rel.sums_url, sums_path, 0) != 0) {
        fprintf(stderr, "%s", T("error: cannot download SHA256SUMS — refusing to install\n",
                                "błąd: nie można pobrać SHA256SUMS — przerywam instalację\n"));
        net_error_help();
        return -1;
    }
    char want[128], have[128];
    if (sums_lookup(sums_path, rel.deb_name, want, sizeof want) != 0 ||
        file_sha256(deb_path, have, sizeof have) != 0) {
        fprintf(stderr, "%s", T("error: cannot verify checksum (sha256sum missing or bad SUMS file) — refusing to install\n",
                                "błąd: nie można zweryfikować sumy — przerywam instalację\n"));
        return -1;
    }
    if (strcasecmp(want, have) != 0) {
        fprintf(stderr, T("error: checksum MISMATCH — got %s, expected %s — aborting\n",
                          "błąd: NIEZGODNA suma kontrolna — jest %s, oczekiwano %s — przerywam\n"),
                have, want);
        return -1;
    }
    printf("%s", T("Checksum OK (sha256).\n", "Suma kontrolna OK (sha256).\n"));

    if (getenv("GAMEHUB_UPDATE_DRYRUN") &&
        !strcmp(getenv("GAMEHUB_UPDATE_DRYRUN"), "1")) {
        printf(T("Dry run — skipping installation. Package: %s\n",
                 "Próba sucha — pomijam instalację. Pakiet: %s\n"), deb_path);
        return 1;
    }

    /* instalacja: GAMEHUB_UPDATE_DPKG (testy/niestandardowe) albo
     * root → dpkg wprost; w przeciwnym razie sudo dpkg */
    printf("%s", T("Installing (dpkg -i)...\n", "Instaluję (dpkg -i)...\n"));
    int inst;
    const char *dpkg_env = getenv("GAMEHUB_UPDATE_DPKG");
    if (dpkg_env && *dpkg_env) {
        char *v[] = { (char *)dpkg_env, "-i", deb_path, NULL };
        inst = run_argv(v);
    } else if (geteuid() == 0) {
        char *v[] = { "dpkg", "-i", deb_path, NULL };
        inst = run_argv(v);
    } else {
        char *v[] = { "sudo", "dpkg", "-i", deb_path, NULL };
        inst = run_argv(v);
    }
    if (inst != 0) {
        fprintf(stderr, T("error: installation failed — package kept at %s\n",
                          "błąd: instalacja nie powiodła się — pakiet zostawiony w %s\n"), deb_path);
        return -1;
    }
    printf(T("Updated to %s. Restart the app to use the new version.\n",
             "Zaktualizowano do %s. Uruchom aplikację ponownie.\n"), rel.ver);
    printf("%s", T("Note: from v0.2.3 on, 'sudo gamehub-zero --update' also works directly.\n",
             "Uwaga: od v0.2.3 działa też wprost 'sudo gamehub-zero --update'.\n"));
    return 1;
}
