#include "prompt.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>

/* Signals that would otherwise kill us with echo still off. */
static const int TRAPPED[] = { SIGINT, SIGTERM, SIGHUP, SIGQUIT };
#define N_TRAPPED (sizeof TRAPPED / sizeof TRAPPED[0])

static volatile sig_atomic_t caught_signal = 0;

static void on_signal(int sig)
{
    caught_signal = sig;
}

/* Installs on_signal without SA_RESTART so a blocked read() returns EINTR.
   Ctrl-Z is ignored while the prompt is up. */
static bool trap_signals(struct sigaction saved[N_TRAPPED], struct sigaction* saved_tstp)
{
    struct sigaction sa = {0};
    sa.sa_handler = on_signal;
    sigemptyset(&sa.sa_mask);

    caught_signal = 0;
    for (size_t i = 0; i < N_TRAPPED; i++) {
        if (sigaction(TRAPPED[i], &sa, &saved[i]) == -1) {
            while (i-- > 0) {
                (void)sigaction(TRAPPED[i], &saved[i], NULL); /* best-effort rollback */
            }
            return false;
        }
    }

    struct sigaction ign = {0};
    ign.sa_handler = SIG_IGN;
    sigemptyset(&ign.sa_mask);
    if (sigaction(SIGTSTP, &ign, saved_tstp) == -1) {
        for (size_t i = 0; i < N_TRAPPED; i++) {
            (void)sigaction(TRAPPED[i], &saved[i], NULL);
        }
        return false;
    }
    return true;
}

static bool restore_signals(const struct sigaction saved[N_TRAPPED], const struct sigaction* saved_tstp)
{
    bool ok = true;
    for (size_t i = 0; i < N_TRAPPED; i++) {
        ok = (sigaction(TRAPPED[i], &saved[i], NULL) == 0) && ok;
    }
    ok = (sigaction(SIGTSTP, saved_tstp, NULL) == 0) && ok;
    return ok;
}

/* Reads one line from fd into buf, byte by byte so no copy is left in a stdio buffer.
   Excess input is consumed up to the newline. Returns false if it did not fit,
   on read error, or if a trapped signal arrived. */
static bool read_line(int fd, char buf[], size_t len)
{
    size_t n = 0;
    bool fits = true;

    for (;;) {
        char c;
        const ssize_t r = read(fd, &c, 1);
        if (caught_signal != 0) {
            return false;
        }
        if (r == -1 && errno == EINTR) {
            continue; /* a signal we don't care about */
        }
        if (r != 1) {
            return false;
        }
        if (c == '\n') {
            break;
        }
        if (n + 1 < len) {
            buf[n++] = c;
        } else {
            fits = false;
        }
    }

    buf[n] = '\0';
    return fits;
}

bool prompt_secret(const char* prompt, char buf[], size_t len)
{
    const int fd = open("/dev/tty", O_RDWR | O_NOCTTY | O_CLOEXEC);
    if (fd == -1) {
        return false;
    }

    struct termios old;
    if (tcgetattr(fd, &old) == -1) {
        (void)close(fd);
        return false;
    }

    struct termios noecho = old;
    noecho.c_lflag &= ~(tcflag_t)ECHO;
    noecho.c_lflag |= ECHONL;

    struct sigaction saved[N_TRAPPED], saved_tstp;
    if (!trap_signals(saved, &saved_tstp)) {
        (void)close(fd);
        return false;
    }

    bool ok = write(fd, prompt, strlen(prompt)) == (ssize_t)strlen(prompt)
              && tcsetattr(fd, TCSAFLUSH, &noecho) == 0;
    if (ok) {
        ok = read_line(fd, buf, len);
    }

    ok = (tcsetattr(fd, TCSAFLUSH, &old) == 0) && ok;

    const int sig = caught_signal;
    if (sig != 0) {
        /* Echo is back on; wipe the partial input and die the way the signal intended.
           Nothing useful can be done if these fail, so their results are ignored. */
        explicit_bzero(buf, len);
        (void)write(fd, "\n", 1);
        (void)close(fd);
        (void)restore_signals(saved, &saved_tstp);
        (void)signal(sig, SIG_DFL);
        (void)raise(sig);
        return false; /* only reached if raise() did not kill us */
    }

    ok = restore_signals(saved, &saved_tstp) && ok;
    ok = (close(fd) == 0) && ok;
    return ok;
}
