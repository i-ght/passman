#ifndef PROMPT_H
#define PROMPT_H

#include <stddef.h>

/*
 * prompt: read one line from the controlling terminal (/dev/tty).
 *
 * Reads byte by byte, so no copy of the input is left in a stdio buffer.
 * While a prompt is up:
 *   - SIGINT, SIGTERM, SIGHUP, SIGQUIT restore the terminal, wipe the partial input,
 *     and then kill the process with the same signal (the call does not return);
 *   - Ctrl-Z (SIGTSTP) is ignored, so the process can't be suspended with echo off.
 * Previous signal handlers are restored afterwards.
 */

enum PromptResult {
    PROMPT_OK,
    PROMPT_ERR_NO_TTY,
    PROMPT_ERR_TERMIOS,   /* could not read or change terminal settings */
    PROMPT_ERR_SIGNALS,   /* could not install or restore signal handlers */
    PROMPT_ERR_WRITE,
    PROMPT_ERR_READ,
    PROMPT_ERR_TOO_LONG,  /* the rest of the line was read and discarded */
    PROMPT_ERR_RESTORE    /* input read, but terminal or signals could not be restored */
};

/*
 * prompt_secret - print prompt, read a line with echo off.
 *
 * buf: receives the line without its newline, NUL-terminated; at most len - 1 bytes.
 *      The caller should wipe it (sodium_memzero) when done.
 *
 * Example:
 *     char pw[256];
 *     if (prompt_secret("Password: ", pw, sizeof pw) != PROMPT_OK) { ... }
 */
enum PromptResult prompt_secret(const char* prompt, char buf[], size_t len);

/* prompt_line - same as prompt_secret, with echo on. For confirmations, not secrets. */
enum PromptResult prompt_line(const char* prompt, char buf[], size_t len);

/* prompt_str - short human-readable description of r. Never NULL. */
const char* prompt_str(enum PromptResult r);

#endif
