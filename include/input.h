#ifndef INPUT_H
#define INPUT_H

#include "vault.h"

/*
 * input: the prompts passman shows, built on prompt.h.
 *
 * All of these read from the terminal (/dev/tty), not stdin. On failure they wipe
 * what they read and panic.
 */

/*
 * read_password - ask for a secret with echo off.
 *
 * Panics if it is empty, longer than PASSWORD_MAX - 1 bytes, or there is no terminal.
 *
 * Example:
 *     char pw[PASSWORD_MAX];
 *     read_password("Master password: ", pw);
 */
void read_password(const char* prompt, char password[PASSWORD_MAX]);

/*
 * read_new_password - ask for a new secret twice, so a typo can't slip in.
 *
 * Prompts are "New <what>: " and "Confirm <what>: ". Panics if they differ.
 *
 * Example:
 *     read_new_password("password for email/gmail", pw);
 */
void read_new_password(const char* what, char password[PASSWORD_MAX]);

/*
 * confirm_word - ask the user to type word (echo on). Returns only if they did.
 *
 * Anything else panics with "cancelled".
 *
 * Example:
 *     confirm_word("Delete bank? Type 'yes': ", "yes");
 */
void confirm_word(const char* prompt, const char* word);

#endif
