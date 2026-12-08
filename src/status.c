#include "status.h"

#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

enum Color {
    COLOR_GREEN,
    COLOR_RED,
    COLOR_RESET
};

static const char* const COLOR_CODE[] = {
    [COLOR_GREEN] = "\033[32m",
    [COLOR_RED]   = "\033[31m",
    [COLOR_RESET] = "\033[0m",
};

static const char CLEAR_LINE[] = "\r\033[K";

enum ColorMode {
    COLOR_MODE_UNKNOWN,
    COLOR_MODE_ON,
    COLOR_MODE_OFF
};

static enum ColorMode color_mode = COLOR_MODE_UNKNOWN;
static const char* current = NULL; /* label of the step in progress */

static enum ColorMode color(void)
{
    if (color_mode == COLOR_MODE_UNKNOWN) {
        color_mode = (isatty(STDERR_FILENO) && getenv("NO_COLOR") == NULL) ? COLOR_MODE_ON : COLOR_MODE_OFF;
    }
    return color_mode;
}

/* Status output is best effort: if stderr is gone there is nobody to tell,
   so fprintf results are deliberately ignored. */

static void finish(const char* word, enum Color c)
{
    if (current == NULL) {
        return;
    }
    if (color() == COLOR_MODE_ON) {
        (void)fprintf(stderr, "%s%s: %s%s%s\n", CLEAR_LINE, current, COLOR_CODE[c], word, COLOR_CODE[COLOR_RESET]);
    } else {
        (void)fprintf(stderr, "%s\n", word);
    }
    current = NULL;
}

void status_begin(const char* label)
{
    finish("OK", COLOR_GREEN); /* close any step left open */
    current = label;
    if (color() == COLOR_MODE_ON) {
        (void)fprintf(stderr, "%s: ...", label);
    } else {
        (void)fprintf(stderr, "%s: ", label);
    }
    (void)fflush(stderr);
}

void status_ok(void)
{
    finish("OK", COLOR_GREEN);
}

_Noreturn void panic(const char* msg)
{
    finish("ERROR", COLOR_RED);
    if (color() == COLOR_MODE_ON) {
        (void)fprintf(stderr, "%spassman: %s%s\n", COLOR_CODE[COLOR_RED], msg, COLOR_CODE[COLOR_RESET]);
    } else {
        (void)fprintf(stderr, "passman: %s\n", msg);
    }
    exit(1);
}

_Noreturn void panic2(const char* what, const char* why)
{
    finish("ERROR", COLOR_RED);
    if (color() == COLOR_MODE_ON) {
        (void)fprintf(stderr, "%spassman: %s: %s%s\n", COLOR_CODE[COLOR_RED], what, why, COLOR_CODE[COLOR_RESET]);
    } else {
        (void)fprintf(stderr, "passman: %s: %s\n", what, why);
    }
    exit(1);
}
