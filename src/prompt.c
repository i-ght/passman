#include "prompt.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>

/* Signals that would otherwise kill us with echo still off. */
static const int TRAPPED[] = { SIGINT, SIGTERM, SIGHUP, SIGQUIT };
enum { N_TRAPPED = sizeof TRAPPED / sizeof TRAPPED[0] };

enum SignalsResult {
    SIGNALS_OK,
    SIGNALS_ERR
};

enum ReadLineResult {
    READ_LINE_OK,
    READ_LINE_ERR_IO,
    READ_LINE_ERR_TOO_LONG,
    READ_LINE_INTERRUPTED   /* a trapped signal arrived */
};

struct SavedSignals {
    struct sigaction trapped[N_TRAPPED];
    struct sigaction tstp;
};

static volatile sig_atomic_t caught_signal = 0;

static void on_signal(int sig)
{
    caught_signal = sig;
}

/* Installs on_signal without SA_RESTART so a blocked read() returns EINTR.
   Ctrl-Z is ignored while the prompt is up. On failure, rolls back what it installed. */
static enum SignalsResult trap_signals(struct SavedSignals* saved)
{
    struct sigaction sa = {0};
    sa.sa_handler = on_signal;
    sigemptyset(&sa.sa_mask);

    caught_signal = 0;
    for (size_t i = 0; i < N_TRAPPED; i++) {
        if (sigaction(TRAPPED[i], &sa, &saved->trapped[i]) == -1) {
            while (i-- > 0) {
                (void)sigaction(TRAPPED[i], &saved->trapped[i], NULL); /* best-effort rollback */
            }
            return SIGNALS_ERR;
        }
    }

    struct sigaction ign = {0};
    ign.sa_handler = SIG_IGN;
    sigemptyset(&ign.sa_mask);
    if (sigaction(SIGTSTP, &ign, &saved->tstp) == -1) {
        for (size_t i = 0; i < N_TRAPPED; i++) {
            (void)sigaction(TRAPPED[i], &saved->trapped[i], NULL);
        }
        return SIGNALS_ERR;
    }
    return SIGNALS_OK;
}

/* Restores everything, even if one restore fails. */
static enum SignalsResult restore_signals(const struct SavedSignals* saved)
{
    enum SignalsResult result = SIGNALS_OK;
    for (size_t i = 0; i < N_TRAPPED; i++) {
        if (sigaction(TRAPPED[i], &saved->trapped[i], NULL) == -1) {
            result = SIGNALS_ERR;
        }
    }
    if (sigaction(SIGTSTP, &saved->tstp, NULL) == -1) {
        result = SIGNALS_ERR;
    }
    return result;
}

/* Reads one line from fd into buf, byte by byte so no copy is left in a stdio buffer.
   Excess input is consumed up to the newline. */
static enum ReadLineResult read_line(int fd, char buf[], size_t len)
{
    size_t n = 0;
    enum ReadLineResult result = READ_LINE_OK;

    for (;;) {
        char c;
        const ssize_t r = read(fd, &c, 1);
        if (caught_signal != 0) {
            return READ_LINE_INTERRUPTED;
        }
        if (r == -1 && errno == EINTR) {
            continue; /* a signal we don't care about */
        }
        if (r != 1) {
            return READ_LINE_ERR_IO;
        }
        if (c == '\n') {
            break;
        }
        if (n + 1 < len) {
            buf[n++] = c;
        } else {
            result = READ_LINE_ERR_TOO_LONG;
        }
    }

    buf[n] = '\0';
    return result;
}

/* Called with echo restored. Wipes input and dies the way the signal intended.
   Nothing useful can be done if these fail, so their results are ignored. */
static _Noreturn void die_by_signal(int fd, int sig, char buf[], size_t len, const struct SavedSignals* saved)
{
    explicit_bzero(buf, len);
    (void)write(fd, "\n", 1);
    (void)close(fd);
    (void)restore_signals(saved);
    (void)signal(sig, SIG_DFL);
    (void)raise(sig);
    _exit(128 + sig); /* only reached if raise() did not kill us */
}

enum EchoMode {
    ECHO_MODE_OFF,
    ECHO_MODE_ON
};

/* Writes the prompt and reads the line with the given terminal settings. Does not restore anything. */
static enum PromptResult prompt_with(int fd, const char* prompt, const struct termios* want, char buf[], size_t len)
{
    const size_t plen = strlen(prompt);
    if (write(fd, prompt, plen) != (ssize_t)plen) {
        return PROMPT_ERR_WRITE;
    }
    if (tcsetattr(fd, TCSAFLUSH, want) == -1) {
        return PROMPT_ERR_TERMIOS;
    }

    switch (read_line(fd, buf, len)) {
    case READ_LINE_OK:          return PROMPT_OK;
    case READ_LINE_ERR_TOO_LONG: return PROMPT_ERR_TOO_LONG;
    case READ_LINE_ERR_IO:      return PROMPT_ERR_READ;
    case READ_LINE_INTERRUPTED: return PROMPT_ERR_READ; /* caller checks caught_signal */
    }
    return PROMPT_ERR_READ;
}

static enum PromptResult prompt_tty(const char* prompt, char buf[], size_t len, enum EchoMode echo)
{
    const int fd = open("/dev/tty", O_RDWR | O_NOCTTY | O_CLOEXEC);
    if (fd == -1) {
        return PROMPT_ERR_NO_TTY;
    }

    struct termios old;
    if (tcgetattr(fd, &old) == -1) {
        (void)close(fd);
        return PROMPT_ERR_TERMIOS;
    }
    struct termios want = old;
    if (echo == ECHO_MODE_OFF) {
        want.c_lflag &= ~(tcflag_t)ECHO;
        want.c_lflag |= ECHONL;
    }

    struct SavedSignals saved;
    if (trap_signals(&saved) != SIGNALS_OK) {
        (void)close(fd);
        return PROMPT_ERR_SIGNALS;
    }

    enum PromptResult result = prompt_with(fd, prompt, &want, buf, len);

    /* Always restore, whatever happened above. */
    const int tty_restore = tcsetattr(fd, TCSAFLUSH, &old);

    if (caught_signal != 0) {
        die_by_signal(fd, caught_signal, buf, len, &saved);
    }

    const enum SignalsResult sig_restore = restore_signals(&saved);
    const int closed = close(fd);

    if (result == PROMPT_OK && (tty_restore == -1 || sig_restore != SIGNALS_OK || closed == -1)) {
        result = PROMPT_ERR_RESTORE;
    }
    return result;
}

enum PromptResult prompt_secret(const char* prompt, char buf[], size_t len)
{
    return prompt_tty(prompt, buf, len, ECHO_MODE_OFF);
}

enum PromptResult prompt_line(const char* prompt, char buf[], size_t len)
{
    return prompt_tty(prompt, buf, len, ECHO_MODE_ON);
}

const char* prompt_str(enum PromptResult r)
{
    switch (r) {
    case PROMPT_OK:           return "ok";
    case PROMPT_ERR_NO_TTY:   return "no terminal";
    case PROMPT_ERR_TERMIOS:  return "could not change terminal settings";
    case PROMPT_ERR_SIGNALS:  return "could not install signal handlers";
    case PROMPT_ERR_WRITE:    return "could not write prompt";
    case PROMPT_ERR_READ:     return "could not read input";
    case PROMPT_ERR_TOO_LONG: return "input too long";
    case PROMPT_ERR_RESTORE:  return "could not restore terminal";
    }
    return "unknown error";
}
