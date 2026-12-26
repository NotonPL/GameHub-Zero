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

static void session_child_error(int fd, int error) {
    /* One int is enough for the parent to distinguish a successful exec
     * (EOF, because FD_CLOEXEC closed the pipe) from chdir/exec failure. */
    const char *p = (const char *)&error;
    size_t left = sizeof error;
    while (left > 0) {
        ssize_t n = write(fd, p, left);
        if (n > 0) {
            p += n;
            left -= (size_t)n;
        } else if (n < 0 && errno == EINTR) {
            continue;
        } else {
            break;
        }
    }
}

int gz_session_start(gz_session *s, gz_strlist *argv, const char *cwd,
                     const char *log_path) {
    if (!s) return -1;
    memset(s, 0, sizeof *s);
    if (!argv || argv->len == 0 || !argv->items[0]) return -1;

    int logfd = -1;
    if (log_path)
        logfd = open(log_path, O_WRONLY | O_CREAT | O_APPEND, 0644);

    /* The write end is closed by a successful exec.  Until then the child
     * writes errno if chdir or execvp fails; the parent waits for that
     * handshake instead of reporting a false successful launch. */
    int exec_pipe[2];
    if (pipe(exec_pipe) != 0) {
        if (logfd >= 0) close(logfd);
        return -1;
    }
    if (fcntl(exec_pipe[1], F_SETFD, FD_CLOEXEC) != 0) {
        close(exec_pipe[0]);
        close(exec_pipe[1]);
        if (logfd >= 0) close(logfd);
        return -1;
    }

    pid_t pid = fork();
    if (pid < 0) {
        close(exec_pipe[0]);
        close(exec_pipe[1]);
        if (logfd >= 0) close(logfd);
        return -1;
    }
    if (pid == 0) {
        close(exec_pipe[0]);
        /* dziecko: własna grupa, stdin/devnull, stdout/stderr → log */
        setpgid(0, 0);
        int devnull = open("/dev/null", O_RDONLY);
        if (devnull >= 0) { dup2(devnull, 0); close(devnull); }
        if (logfd >= 0) {
            dup2(logfd, 1);
            dup2(logfd, 2);
            close(logfd);
        }
        if (cwd && chdir(cwd) != 0) {
            int error = errno;
            session_child_error(exec_pipe[1], error);
            fprintf(stderr, "gamehub-zero: chdir failed: %s: %s\n",
                    cwd, strerror(error));
            _exit(126);
        }

        /* rozdziel argv na char*[] */
        char **args = gz_xcalloc(argv->len + 1, sizeof(char *));
        for (size_t i = 0; i < argv->len; i++) args[i] = argv->items[i];
        execvp(args[0], args);
        int error = errno;
        session_child_error(exec_pipe[1], error);
        fprintf(stderr, "gamehub-zero: exec failed: %s: %s\n",
                args[0], strerror(error));
        _exit(127);
    }

    close(exec_pipe[1]);
    if (logfd >= 0) close(logfd);
    setpgid(pid, pid);              /* also close the parent/child race */

    int child_error = 0;
    size_t got = 0;
    while (got < sizeof child_error) {
        ssize_t n = read(exec_pipe[0], (char *)&child_error + got,
                         sizeof child_error - got);
        if (n > 0) {
            got += (size_t)n;
        } else if (n == 0) {
            break;                  /* successful exec closed the pipe */
        } else if (errno == EINTR) {
            continue;
        } else {
            child_error = errno;
            got = sizeof child_error;
            break;
        }
    }
    close(exec_pipe[0]);

    if (got != 0) {
        if (got != sizeof child_error) child_error = EIO;
        int status = 0;
        while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
        /* The child log distinguishes chdir from execvp.  The parent does
         * not have a stage field in this small handshake, so do not claim
         * that the executable itself was missing when chdir failed. */
        GZ_ERROR("runner: could not start %s: %s", argv->items[0],
                 strerror(child_error));
        /* argv is still owned by the caller on failure. */
        return -1;
    }

    /* Ownership changes hands only after a successful exec. */
    s->argv = *argv;
    gz_strlist_init(argv);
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
