/* GameHub Zero — punkt wejścia: inicjalizacja, pętla zdarzeń, tryb --sim. */
#include "ui/gz_ui.h"
#include "core/gz_log.h"
#include "core/gz_perf.h"
#include "core/gz_scanner.h"
#include "core/gz_watch.h"
#include "core/gz_backend.h"
#include "core/gz_config.h"
#include "core/gz_i18n.h"
#include "core/gz_paths.h"
#include "core/gz_update.h"
#include "core/gz_uninstall.h"
#include "core/gz_doctor.h"
#include "core/gz_util.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <signal.h>
#include <poll.h>
#include <unistd.h>
#include <time.h>

static volatile sig_atomic_t g_sig = 0;

static void on_signal(int sig) { g_sig = sig; }

static void usage(const char *argv0) {
    printf("GameHub Zero %s — game launcher for M5Stack Cardputer Zero / Gh0st OS\n"
           "Usage: %s [options]\n"
           "  --sim DIR     simulation mode: BMP frames to DIR, keys from stdin\n"
           "                (lines: 'key <action>', 'wait <ms>', 'quit')\n"
           "  --no-scan     do not scan games at startup\n"
           "  --check       diagnostics: which emulators/cores are installed\n"
           "                (0 = all ready, 1 = something missing)\n"
           "  --bench       performance self-test: scan/library/render timings\n"
           "                plus launcher CPU/RSS (power/CPU budget measurement)\n"
           "  --update      update the app to the latest GitHub release (needs sudo)\n"
           "  --update-check  only check whether a newer release exists\n"
           "  --uninstall   remove the application (dpkg -r, needs sudo); data stays\n"
           "  --uninstall-purge  clean removal: app + its config, library db and logs\n"
           "                (your GAMES, saves, states and BIOS are never touched)\n"
           "  --yes         do not ask for confirmation (with --uninstall[-purge])\n"
           "  --doctor      full diagnostics: paths, permissions, games, library, network\n"
           "  -v, --version show version\n"
           "  -h, --help    show this help\n"
           "Language: English is the default (Settings -> Language -> Polski).\n",
           GZ_VERSION, argv0);
}

/* zapis klatki w trybie --sim */
static void save_frame(gz_app *a) {
    if (!a->sim_mode || !a->canvas) return;
    char p[1024];
    snprintf(p, sizeof p, "%s/frame_%04d.bmp", a->sim_dir, a->frame_no++);
    gz_write_bmp(a->canvas, p);
    snprintf(p, sizeof p, "%s/latest.bmp", a->sim_dir);
    gz_write_bmp(a->canvas, p);
}

static long now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000L + ts.tv_nsec / 1000000L;
}

static int run_sim(gz_app *a) {
    gz_app_draw(a);
    save_frame(a);

    char line[256];
    while (a->running && fgets(line, sizeof line, stdin)) {
        gz_trim(line);
        if (!line[0] || line[0] == '#') continue;

        if (!strncmp(line, "wait ", 5)) {
            long ms = atol(line + 5);
            long until = now_ms() + (ms > 0 ? ms : 0);
            while (now_ms() < until) {
                gz_app_tick(a);
                /* tik co ≤100 ms — inaczej jeden sleep na cały okres
                 * dawał tylko1 tick na wait (splash/TTL nie odliczały) */
                long left = until - now_ms();
                long slice = left < 100 ? left : 100;
                struct timespec ts = { slice / 1000, (slice % 1000) * 1000000L };
                if (slice > 0) nanosleep(&ts, NULL);
            }
            gz_app_draw(a);
            save_frame(a);
            continue;
        }
        if (!strcmp(line, "quit") || !strcmp(line, "exit")) break;
        if (!strcmp(line, "scan")) {
            gz_scan_list sl;
            if (gz_scan(a->paths.games, &sl) == 0) {
                gz_library_sync(a->lib, &sl);
                gz_scan_list_free(&sl);
                gz_app_load_list(a);
            }
            gz_app_set_status(a, T("Scan finished: %zu games", "Skan zakończony: %zu gier"), a->list.len);
            gz_app_draw(a);
            save_frame(a);
            continue;
        }
        if (!strcmp(line, "tick")) { gz_app_tick(a); continue; }

        gz_input_event ev;
        if (gz_input_sim_line(line, &ev)) {
            gz_app_key(a, &ev);
            gz_app_tick(a);
            gz_app_draw(a);
            save_frame(a);
        }
    }
    GZ_INFO("sim: zapisano %d klatek", a->frame_no);
    return 0;
}

static int run_live(gz_app *a) {
    int infd = gz_input_fd(&a->input);
    int uevfd = a->disp.uevent_fd;

    /* auto-wykrywanie nowych gier (inotify) — gra wrzucona do ~/Games
     * pojawia się w bibliotece bez restartu i bez ręcznego skanu */
    gz_watch watch;
    int watch_ok = gz_watch_open(&watch, a->paths.games) == 0;
    int watch_dirty = 0;
    long watch_ev_ms = 0;

    /* debounce HDMI: skaczące złącze/EDID wywołuje serię ueventów — fb
     * przełączamy co najwyżej raz na 1.5 s, żeby ekran nie migał */
    int hdmi_dirty = 0;
    long last_reopen = -100000;

    gz_app_draw(a);
    long last_tick = now_ms();

    while (a->running && !g_sig) {
        struct pollfd fds[10];
        int nfds = 0;
        int idx_in = -1, idx_uev = -1, idx_watch = -1;
        int idx_pads[GZ_MAX_PADS];
        int npad_fds = 0;
        if (infd >= 0) {
            fds[nfds].fd = infd;
            fds[nfds].events = POLLIN;
            idx_in = nfds++;
        }
        /* pady (Fala 5): poll budzi też na zdarzenia padów */
        for (int i = 0; i < a->input.npad && nfds < 9; i++) {
            if (a->input.pads[i].fd >= 0 && a->input.pads[i].enabled) {
                fds[nfds].fd = a->input.pads[i].fd;
                fds[nfds].events = POLLIN;
                idx_pads[npad_fds++] = nfds++;
            }
        }
        if (uevfd >= 0) {
            fds[nfds].fd = uevfd;
            fds[nfds].events = POLLIN;
            idx_uev = nfds++;
        }
        if (watch_ok && gz_watch_fd(&watch) >= 0) {
            fds[nfds].fd = gz_watch_fd(&watch);
            fds[nfds].events = POLLIN;
            idx_watch = nfds++;
        }
        int pr = poll(fds, (nfds_t)nfds, 500);

        int in_ready = (pr > 0 && idx_in >= 0 && (fds[idx_in].revents & POLLIN));
        for (int k = 0; k < npad_fds; k++)
            if (pr > 0 && (fds[idx_pads[k]].revents & POLLIN)) in_ready = 1;
        if (in_ready) {
            /* W edytorze i wyszukiwarce litery/cyfry/spacja są tekstem,
             * nie akcjami. Tryb jest wyliczany na bieżąco, więc Esc i
             * Enter automatycznie przywracają normalną nawigację. */
            a->input.text_input = (a->screen == SCR_TEXTEDIT) ||
                (a->screen == SCR_KEYBINDS && a->kb_search_on);
            gz_input_event evs[16];
            int n = gz_input_read(&a->input, evs, 16);
            for (int i = 0; i < n; i++) gz_app_key(a, &evs[i]);
        }
        if (pr > 0 && idx_uev >= 0 && (fds[idx_uev].revents & POLLIN)) {
            if (gz_display_wait(&a->disp, 0)) {
                /* podłączenie/wypięcie HDMI → przełącz framebuffer
                 * (auto/hdmi); faktyczne przełożenie w debouncie niżej */
                hdmi_dirty = 1;
            }
        }
        if (pr > 0 && idx_watch >= 0 && (fds[idx_watch].revents & POLLIN)) {
            if (gz_watch_drain(&watch)) {
                watch_dirty = 1;
                watch_ev_ms = now_ms();
            }
        }

        long t = now_ms();
        if (hdmi_dirty && t - last_reopen >= 1500) {
            hdmi_dirty = 0;
            last_reopen = t;
            gz_display_reopen_fb(&a->disp);
            gz_app_set_status(a, "%s", gz_display_state_name(&a->disp));
            a->need_redraw = 1;
        }
        /* debounce: skan800 ms po ostatnim zdarzeniu (koniec kopiowania
         * ROM). Podczas sesji gry NIE skanujemy: readdir+sqlite to skok
         * CPU, który potrafi rozjechać audio (trzaski). watch_dirty
         * zostaje — skan przejdzie zaraz po zakończeniu gry. */
        if (watch_dirty && t - watch_ev_ms >= 800 && !a->session.active) {
            watch_dirty = 0;
            gz_app_rescan(a);
            if (gz_watch_refresh(&watch) != 0) watch_ok = 0;
        }
        if (t - last_tick >= 1000) {
            last_tick = t;
            gz_app_tick(a);
        }
        if (a->need_redraw) gz_app_draw(a);
    }
    if (watch_ok) gz_watch_close(&watch);
    return 0;
}

/* Tryb --check: diagnostyka emulatorów bez otwierania UI/bazy. */
static int run_check(void) {
    gz_paths paths;
    if (gz_paths_init(&paths) != 0) {
        fprintf(stderr, "gamehub-zero: missing $HOME / GAMEHUB_HOME\n");
        return 2;
    }
    gz_config cfg;
    char cfgpath[768];
    snprintf(cfgpath, sizeof cfgpath, "%s/config.json", paths.config);
    gz_config_load(&cfg, cfgpath);
    gz_i18n_set(gz_config_str(&cfg, "ui.language", "en"));
    char bdir[768];
    snprintf(bdir, sizeof bdir, "%s/backends", paths.config);
    gz_backend_load_dir(bdir); /* własne backendy użytkownika też sprawdzamy */

    char buf[8192];
    int missing = gz_backend_check(&cfg, buf, sizeof buf);
    fputs(buf, stdout);
    gz_config_free(&cfg);
    return missing ? 1 : 0;
}

/* Tryb --bench (żądanie: pomiar CPU/RSS i wydajności launchera):
 * mierzy czas skanu ~/Games, synchronizacji biblioteki, N renderów UI
 * oraz CPU/RSS samego launchera — uruchamiane na docelowym urządzeniu
 * (Cardputer Zero) daje realne liczby zamiast szacunków. */
static int run_bench(void) {
    char home[] = "/tmp/gz-bench-XXXXXX";
    int own_home = 0;
    if (!getenv("GAMEHUB_HOME")) {
        if (mkdtemp(home)) { setenv("GAMEHUB_HOME", home, 1); own_home = 1; }
    }
    setenv("LV_LINUX_FBDEV_DEVICE", "/dev/gz-sim-no-fb", 1);

    printf("=== GameHub Zero — bench (CPU/RSS launcher measurement) ===\n");
    gz_app a;
    long t0 = now_ms();
    if (gz_app_init(&a, 1, NULL, 1) != 0) {
        fprintf(stderr, "bench: init failed\n");
        return 1;
    }
    printf("init:            %ld ms\n", now_ms() - t0);

    /* 1) skan ~/Games (3 przebiegi — jak przy starcie z scan_on_start) */
    long scan_ms = 0;
    for (int i = 0; i < 3; i++) {
        gz_scan_list sl;
        long t = now_ms();
        if (gz_scan(a.paths.games, &sl) == 0) {
            scan_ms += now_ms() - t;
            gz_library_sync(a.lib, &sl);
            gz_scan_list_free(&sl);
        }
    }
    printf("scan x3:         %ld ms (avg %.1f ms)\n", scan_ms, scan_ms / 3.0);

    /* 2) render UI: 100 klatek Home (najczęstsza ścieżka rysowania) */
    a.screen = SCR_HOME;
    long t = now_ms();
    for (int i = 0; i < 100; i++) gz_app_draw(&a);
    printf("draw x100:       %ld ms (avg %.2f ms/klatka, %.0f fps)\n",
           now_ms() - t, (now_ms() - t) / 100.0,
           100000.0 / (double)(now_ms() - t > 0 ? now_ms() - t : 1));

    /* 3) próbkowanie /proc: launcher w spoczynku (1 s okno CPU) */
    gz_perf_refresh();
    {
        struct timespec ts = { 1, 0 };
        nanosleep(&ts, NULL);
    }
    gz_perf_refresh();
    printf("launcher CPU:    %.1f%% (1 s window)\n", gz_perf_self_cpu_pct());
    printf("launcher RSS:    %ld MB (peak %ld MB)\n",
           gz_perf_self_rss_kb() / 1024, gz_perf_self_peak_kb() / 1024);
    const gz_perf_sample *ps = gz_perf_cached();
    printf("system:          CPU %.0f%%  RAM %ld/%ld MB  load %.2f\n",
           ps->cpu_percent, ps->mem_avail_kb / 1024, ps->mem_total_kb / 1024,
           ps->cpu_1m);
    printf("power note:      no battery/power sensors exposed by this OS —\n"
           "                measure at USB meter; launcher idle draw cost above\n"
           "                (rule of thumb on A53@1GHz: ~0.3-0.6 W idle,\n"
           "                + emulator load dominates — see docs/emulators.md)\n");
    gz_app_free(&a);
    if (own_home) {
        /* home pochodzi z mkdtemp, ale nadal nie używamy powłoki do rm. */
        char *v[] = { "rm", "-rf", home, NULL };
        if (gz_run_argv(v) != 0) { /* sprzątanie niekrytyczne */ }
        unsetenv("GAMEHUB_HOME");
    }
    return 0;
}

int main(int argc, char **argv) {
    int sim = 0, no_scan = 0, check = 0, bench = 0, upd = 0, uninst = 0, yes = 0, doc = 0;
    const char *sim_dir = NULL;

    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--sim")) {
            sim = 1;
            if (i + 1 < argc && argv[i + 1][0] != '-') sim_dir = argv[++i];
        } else if (!strcmp(argv[i], "--no-scan")) {
            no_scan = 1;
        } else if (!strcmp(argv[i], "--check")) {
            check = 1;
        } else if (!strcmp(argv[i], "--bench")) {
            bench = 1;
        } else if (!strcmp(argv[i], "--update")) {
            upd = 1;
        } else if (!strcmp(argv[i], "--update-check")) {
            upd = 2;
        } else if (!strcmp(argv[i], "--uninstall")) {
            uninst = 1;
        } else if (!strcmp(argv[i], "--uninstall-purge") ||
                   (!strcmp(argv[i], "--purge") && uninst == 1)) {
            uninst = 2;
        } else if (!strcmp(argv[i], "--yes") || !strcmp(argv[i], "-y")) {
            yes = 1;
        } else if (!strcmp(argv[i], "--doctor")) {
            doc = 1;
        } else if (!strcmp(argv[i], "-v") || !strcmp(argv[i], "--version")) {
            printf("gamehub-zero %s\n", GZ_VERSION);
            return 0;
        } else if (!strcmp(argv[i], "-h") || !strcmp(argv[i], "--help")) {
            usage(argv[0]);
            return 0;
        } else {
            fprintf(stderr, "unknown option: %s\n", argv[i]);
            usage(argv[0]);
            return 2;
        }
    }

    if (sim && !sim_dir) sim_dir = "sim-frames";

    if (check) return run_check();
    if (bench) return run_bench();
    if (upd || uninst || doc) {
        /* język komunikatów z configu (pl/en/...) — bez tego --update
         * zawsze mówił po angielsku mimo polskiego configu */
        gz_paths ptmp;
        if (gz_paths_init(&ptmp) == 0) {
            gz_config ctmp;
            char cfgp[768];
            snprintf(cfgp, sizeof cfgp, "%s/config.json", ptmp.config);
            if (gz_config_load(&ctmp, cfgp) == 0) {
                gz_i18n_set(gz_config_str(&ctmp, "ui.language", "en"));
                gz_config_free(&ctmp);
            }
        }
    }
    if (upd) return gz_update_run(upd == 2 ? 1 : 0) < 0 ? 1 : 0;
    if (doc) return gz_doctor_run();
    if (uninst) {
        /* ścieżki potrzebne do listy danych; init może się nie udać na
         * egzotycznym systemie — wtedy i tak spróbujemy dpkg -r */
        gz_paths_init(NULL);
        return gz_uninstall_run(uninst == 2, yes) < 0 ? 1 : 0;
    }

    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
    signal(SIGPIPE, SIG_IGN);

    if (sim) {
        /* nie otwieraj prawdziwego framebuffera w symulacji */
        setenv("LV_LINUX_FBDEV_DEVICE", "/dev/gz-sim-no-fb", 1);
        if (gz_mkdirs(sim_dir, 0755) != 0) {
            fprintf(stderr, "cannot create directory %s\n", sim_dir);
            return 1;
        }
    }

    gz_app app;
    if (gz_app_init(&app, sim, sim_dir, no_scan) != 0) {
        fprintf(stderr, "initialization failed\n");
        return 1;
    }

    int rc = sim ? run_sim(&app) : run_live(&app);

    gz_app_free(&app);
    GZ_INFO("GameHub Zero koniec (rc=%d)", rc);
    return rc;
}
