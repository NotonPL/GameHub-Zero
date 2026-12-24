#include "gz_runner.h"
#include "gz_paths.h"
#include "gz_log.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
#include <signal.h>
#include <errno.h>
#include <sys/wait.h>
#include <time.h>

void gz_session_log_path(const char *game_name, char *out, size_t outsz) {
    const gz_paths *p = gz_paths_get();
    char safe[128];
    size_t j = 0;
    for (const char *c = game_name ? game_name : "game"; *c && j < sizeof safe - 1; c++) {
        char ch = *c;
        if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
            (ch >= '0' && ch <= '9') || ch == '-' || ch == '_')
            safe[j++] = ch;
        else if (ch == ' ')
            safe[j++] = '_';
    }
    safe[j] = 0;
    time_t t = time(NULL);
    struct tm tm;
    localtime_r(&t, &tm);
    char ts[32];
    strftime(ts, sizeof ts, "%Y%m%d-%H%M%S", &tm);
    const char *dir = p ? p->logs : "/tmp";
    snprintf(out, outsz, "%s/launch-%s-%s.log", dir, ts, safe);
}

int gz_session_start(gz_session *s, gz_strlist *argv, const char *cwd,
                     const char *log_path) {
    memset(s, 0, sizeof *s);
    if (!argv || argv->len == 0) return -1;
    s->argv = *argv;                 /* przejmuje własność listy */
    gz_strlist_init(argv);

    int logfd = -1;
    if (log_path)
        logfd = open(log_path, O_WRONLY | O_CREAT | O_APPEND, 0644);

    pid_t pid = fork();
    if (pid < 0) {
        if (logfd >= 0) close(logfd);
        return -1;
    }
    if (pid == 0) {
        /* dziecko: własna grupa, stdin/devnull, stdout/stderr → log */
        setpgid(0, 0);
        int devnull = open("/dev/null", O_RDONLY);
        if (devnull >= 0) { dup2(devnull, 0); close(devnull); }
        if (logfd >= 0) {
            dup2(logfd, 1);
            dup2(logfd, 2);
            close(logfd);
        }
        if (cwd && chdir(cwd) != 0) _exit(126);

        /* rozdziel argv na char*[] */
        char **args = gz_xcalloc(s->argv.len + 1, sizeof(char *));
        for (size_t i = 0; i < s->argv.len; i++) args[i] = s->argv.items[i];
        execvp(args[0], args);
        /* nie osiągalne */
        fprintf(stderr, "gamehub-zero: exec failed: %s: %s\n",
                args[0], strerror(errno));
        _exit(127);
    }
    if (logfd >= 0) close(logfd);
    s->pid = pid;
    s->active = 1;
    GZ_INFO("runner: start pid=%d: %s", (int)pid,
            s->argv.len ? s->argv.items[0] : "?");
    return 0;
}

int gz_session_poll(gz_session *s) {
    if (!s || !s->active) return s ? 1 : -1;
    int status = 0;
    pid_t r = waitpid(s->pid, &status, WNOHANG);
    if (r == 0) return 0;            /* wciąż działa */
    if (r < 0) {
        s->active = 0;
        return -1;
    }
    s->active = 0;
    if (WIFEXITED(status)) {
        s->exit_status = WEXITSTATUS(status);
        s->signaled = 0;
    } else if (WIFSIGNALED(status)) {
        s->exit_status = WTERMSIG(status);
        s->signaled = 1;
    }
    GZ_INFO("runner: koniec pid=%d status=%d%s", (int)s->pid, s->exit_status,
            s->signaled ? " (sygnał)" : "");
    return 1;
}

int gz_session_stop(gz_session *s, int grace_ms) {
    if (!s || !s->active) return gz_session_poll(s);
    GZ_INFO("runner: zamykanie pid=%d (SIGTERM)", (int)s->pid);
    kill(-s->pid, SIGTERM);          /* cała grupa */
    int waited = 0;
    while (waited < grace_ms) {
        if (gz_session_poll(s) == 1) return 1;
        struct timespec ts = { 0, 50 * 1000 * 1000 };
        nanosleep(&ts, NULL);
        waited += 50;
    }
    GZ_WARN("runner: wymuszam SIGKILL pid=%d", (int)s->pid);
    kill(-s->pid, SIGKILL);
    /* daj procesowi chwilę na faktyczne wyjście i zbierz status */
    for (int i = 0; i < 20; i++) {
        int r = gz_session_poll(s);
        if (r == 1) return 1;
        struct timespec ts = { 0, 10 * 1000 * 1000 };
        nanosleep(&ts, NULL);
    }
    return gz_session_poll(s);
}

void gz_session_free(gz_session *s) {
    if (!s) return;
    gz_strlist_free(&s->argv);
    memset(s, 0, sizeof *s);
}
