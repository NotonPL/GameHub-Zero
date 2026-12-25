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

int gz_update_cmp_ver(const char *a, const char *b) {
    a = skip_v(a); b = skip_v(b);
    if (!a) a = "";
    if (!b) b = "";
    while (*a || *b) {
        long na = 0, nb = 0;
        while (*a >= '0' && *a <= '9') { na = na * 10 + (*a - '0'); a++; }
        while (*b >= '0' && *b <= '9') { nb = nb * 10 + (*b - '0'); b++; }
        if (na < nb) return -1;
        if (na > nb) return 1;
        if (*a == '.') a++;
        if (*b == '.') b++;
        if (*a == '-' || *a == '+') a = "";   /* sufiks nieważny (stable) */
        if (*b == '-' || *b == '+') b = "";
        if (!*a && !*b) break;
        if (!*a) { a = "0"; }                  /* 1.2 < 1.2.1 */
        if (!*b) { b = "0"; }
    }
    return 0;
}

/* ---------- parsowanie odpowiedzi GitHub API ---------- */

int gz_update_parse_latest(const char *json, size_t len, const char *arch,
                           gz_release_info *out) {
    if (!json || !out) return -1;
    memset(out, 0, sizeof *out);
    if (!arch || !*arch) arch = GZ_UPDATE_ARCH;

    char err[128];
    gz_json *root = gz_json_parse(json, len, err, sizeof err);
    if (!root) return -1;

    const char *tag = gz_json_str(gz_json_get(root, "tag_name"), "");
    if (!tag[0]) { gz_json_free(root); return -1; }
    snprintf(out->tag, sizeof out->tag, "%s", tag);
    snprintf(out->ver, sizeof out->ver, "%s", skip_v(tag));

    /* szukamy assetu .deb dla naszej architektury i SHA256SUMS */
    gz_json *assets = gz_json_get(root, "assets");
    size_t n = gz_json_len(assets);
    char suffix[32];
    snprintf(suffix, sizeof suffix, "_%s.deb", arch);
    size_t suflen = strlen(suffix);
    for (size_t i = 0; i < n; i++) {
        gz_json *a = gz_json_at(assets, i);
        const char *name = gz_json_str(gz_json_get(a, "name"), "");
        const char *url  = gz_json_str(gz_json_get(a, "browser_download_url"), "");
        size_t nlen = strlen(name);
        if (nlen > suflen && !strcmp(name + nlen - suflen, suffix) &&
            !strncmp(name, "gamehub-zero_", 13) && !out->deb_name[0]) {
            snprintf(out->deb_name, sizeof out->deb_name, "%s", name);
            snprintf(out->deb_url, sizeof out->deb_url, "%s", url);
        } else if (!strcmp(name, "SHA256SUMS") && !out->sums_url[0]) {
            snprintf(out->sums_url, sizeof out->sums_url, "%s", url);
        }
    }
    gz_json_free(root);
    return out->deb_url[0] ? 0 : -1;
}

/* ---------- procesy pomocnicze ---------- */

static int run_argv(char *const argv[]) {
    pid_t pid = fork();
    if (pid < 0) return -1;
    if (pid == 0) {
        execvp(argv[0], argv);
        _exit(127);
    }
    int st = 0;
    if (waitpid(pid, &st, 0) < 0) return -1;
    return (WIFEXITED(st) && WEXITSTATUS(st) == 0) ? 0 : -1;
}

/* jak run_argv, ale zwraca kod wyjścia procesu (127 = nie znaleziono) */
static int run_argv_rc(char *const argv[]) {
    pid_t pid = fork();
    if (pid < 0) return -1;
    if (pid == 0) {
        execvp(argv[0], argv);
        _exit(127);
    }
    int st = 0;
    if (waitpid(pid, &st, 0) < 0) return -1;
    if (!WIFEXITED(st)) return -1;
    return WEXITSTATUS(st);
}

/* ostatnia przyczyna błędu sieci (do komunikatów) */
int gz_update_net_rc = 0;      /* kod curl; 127 = brak narzędzia */
int gz_update_net_tool = 0;    /* 0 = brak curl i wget, 1 = curl, 2 = wget */

/* pobierz url → out (curl, fallback wget); sukces = 0 */
static int fetch_url(const char *url, const char *out) {
    char *curlv[] = { "curl", "-fsSL", "--connect-timeout", "15",
                      "--max-time", "600", "-o", (char *)out, (char *)url, NULL };
    int rc = run_argv_rc(curlv);
    gz_update_net_tool = (rc == 127) ? 0 : 1;
    if (rc == 0) { gz_update_net_rc = 0; return 0; }
    gz_update_net_rc = rc;

    char *wgetv[] = { "wget", "-q", "-T", "15", "-O", (char *)out, (char *)url, NULL };
    int wrc = run_argv_rc(wgetv);
    if (wrc == 0) { gz_update_net_tool = 2; gz_update_net_rc = 0; return 0; }
    if (gz_update_net_tool == 0) gz_update_net_tool = (wrc == 127) ? 0 : 2;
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
    /* kody wyjscia curl: 6=DNS, 7=polaczenie, 28=timeout, 35/51/60/77=SSL/TLS */
    if (rc == 6) {
        fprintf(stderr, "%s", T(
            "hint: DNS cannot resolve api.github.com — check network/Wi-Fi (try: ping github.com)\n",
            "wskazówka: DNS nie rozwiązuje api.github.com — sprawdź sieć/Wi-Fi (spróbuj: ping github.com)\n"));
    } else if (rc == 7) {
        fprintf(stderr, "%s", T(
            "hint: no connection to GitHub - is the network up? (try: ping github.com)\n",
            "wskazówka: brak połączenia z GitHubem — czy sieć działa? (spróbuj: ping github.com)\n"));
    } else if (rc == 28) {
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

/* sha256 pliku przez sha256sum → hex w out (64 znaki); 0 = sukces */
static int file_sha256(const char *path, char *out, size_t outsz) {
    int pfd[2];
    if (pipe(pfd) != 0) return -1;
    pid_t pid = fork();
    if (pid < 0) { close(pfd[0]); close(pfd[1]); return -1; }
    if (pid == 0) {
        dup2(pfd[1], 1);
        close(pfd[0]); close(pfd[1]);
        char *v[] = { "sha256sum", (char *)path, NULL };
        execvp("sha256sum", v);
        _exit(127);
    }
    close(pfd[1]);
    char buf[128];
    ssize_t r = read(pfd[0], buf, sizeof buf - 1);
    close(pfd[0]);
    int st = 0;
    waitpid(pid, &st, 0);
    if (r <= 0 || !WIFEXITED(st) || WEXITSTATUS(st) != 0) return -1;
    buf[r] = 0;
    /* wynik: „<hex>  <plik>\" */
    char *sp = strchr(buf, ' ');
    if (sp) *sp = 0;
    if (strlen(buf) < 32 || strlen(buf) >= outsz) return -1;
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
            if (!strcmp(base, fname) && strlen(hex) < outsz) {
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
    printf(T("Checking latest release...\n", "Sprawdzam najnowsze wydanie...\n"));
    if (fetch_url(GZ_UPDATE_API, json_path) != 0) {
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
        fprintf(stderr, "%s", T("error: cannot parse release info (no .deb asset for this arch?)\n",
                                "błąd: nie rozumiem danych wydania (brak pliku .deb dla tej architektury?)\n"));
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
        printf(T("Run: sudo gamehub-zero --update\n",
                 "Uruchom: sudo gamehub-zero --update\n"));
        printf(T("(if 'gamehub-zero' is not found: sudo /usr/share/APPLaunch/bin/gamehub-zero --update)\n",
                 "(jeśli nie ma komendy 'gamehub-zero': sudo /usr/share/APPLaunch/bin/gamehub-zero --update)\n"));
        return 1;
    }

    /* pobierz .deb */
    char deb_path[512];
    snprintf(deb_path, sizeof deb_path, "%s/%s", tmp, rel.deb_name);
    printf(T("Downloading %s...\n", "Pobieram %s...\n"), rel.deb_name);
    if (fetch_url(rel.deb_url, deb_path) != 0) {
        fprintf(stderr, "%s", T("error: download failed\n", "błąd: pobieranie nie powiodło się\n"));
        return -1;
    }

    /* weryfikacja sumy kontrolnej (jeśli release publikuje SHA256SUMS) */
    if (rel.sums_url[0]) {
        char sums_path[512];
        snprintf(sums_path, sizeof sums_path, "%s/SHA256SUMS", tmp);
        if (fetch_url(rel.sums_url, sums_path) == 0) {
            char want[128], have[128];
            if (sums_lookup(sums_path, rel.deb_name, want, sizeof want) == 0 &&
                file_sha256(deb_path, have, sizeof have) == 0) {
                if (strcmp(want, have) != 0) {
                    fprintf(stderr, T("error: checksum MISMATCH — got %s, expected %s — aborting\n",
                                      "błąd: NIEZGODNA suma kontrolna — jest %s, oczekiwano %s — przerywam\n"),
                            have, want);
                    return -1;
                }
                printf("%s", T("Checksum OK (sha256).\n", "Suma kontrolna OK (sha256).\n"));
            } else {
                printf("%s", T("warning: cannot verify checksum (sha256sum missing or bad SUMS file)\n",
                               "uwaga: nie mogę zweryfikować sumy (brak sha256sum albo zły plik SUMS)\n"));
            }
        }
    } else {
        printf("%s", T("warning: release has no SHA256SUMS — skipping verification\n",
                       "uwaga: wydanie nie ma SHA256SUMS — pomijam weryfikację\n"));
    }

    if (getenv("GAMEHUB_UPDATE_DRYRUN") &&
        !strcmp(getenv("GAMEHUB_UPDATE_DRYRUN"), "1")) {
        printf(T("Dry run — skipping installation. Package: %s\n",
                 "Próba sucha — pomijam instalację. Pakiet: %s\n"), deb_path);
        return 1;
    }

    /* instalacja: GAMEHUB_UPDATE_DPKG (testy/niestandardowe) albo
     * root → dpkg wprost; w przeciwnym razie sudo dpkg */
    printf(T("Installing (dpkg -i)...\n", "Instaluję (dpkg -i)...\n"));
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
    printf(T("Note: from v0.2.3 on, 'sudo gamehub-zero --update' also works directly.\n",
             "Uwaga: od v0.2.3 działa też wprost 'sudo gamehub-zero --update'.\n"));
    return 1;
}
