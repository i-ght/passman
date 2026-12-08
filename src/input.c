#include "input.h"

#include "prompt.h"
#include "status.h"

#include <stdio.h>
#include <string.h>

enum { PROMPT_TEXT_MAX = 512 };

void read_password(const char* prompt, char password[PASSWORD_MAX])
{
    const enum PromptResult r = prompt_secret(prompt, password, PASSWORD_MAX);
    if (r != PROMPT_OK) {
        sodium_memzero(password, PASSWORD_MAX);
        panic2("could not read password", prompt_str(r));
    }
    if (password[0] == '\0') {
        panic("password must not be empty");
    }
}

static void format_prompt(char out[PROMPT_TEXT_MAX], const char* verb, const char* what)
{
    const int writ = snprintf(out, PROMPT_TEXT_MAX, "%s %s: ", verb, what);
    if (writ < 0 || writ >= PROMPT_TEXT_MAX) {
        panic("prompt text too long");
    }
}

void read_new_password(const char* what, char password[PASSWORD_MAX])
{
    char ask[PROMPT_TEXT_MAX];
    char again[PROMPT_TEXT_MAX];
    format_prompt(ask, "New", what);
    format_prompt(again, "Confirm", what);

    char confirm[PASSWORD_MAX];
    if (sodium_mlock(confirm, sizeof confirm) != 0) {
        panic("could not lock memory");
    }

    read_password(ask, password);
    read_password(again, confirm);

    const int differ = strcmp(password, confirm);
    sodium_munlock(confirm, sizeof confirm); /* also zeroes */
    if (differ != 0) {
        sodium_memzero(password, PASSWORD_MAX);
        panic("passwords do not match");
    }
}

void confirm_word(const char* prompt, const char* word)
{
    char typed[64];
    const enum PromptResult r = prompt_line(prompt, typed, sizeof typed);
    if (r != PROMPT_OK && r != PROMPT_ERR_TOO_LONG) {
        panic2("could not read confirmation", prompt_str(r));
    }
    if (r != PROMPT_OK || strcmp(typed, word) != 0) {
        panic("cancelled");
    }
}
