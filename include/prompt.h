#ifndef PROMPT_H
#define PROMPT_H

#include <stdbool.h>
#include <stddef.h>

/* Prints prompt to the terminal and reads a line with echo off.
   Returns false if there is no terminal, on read error, or if the line does not fit in len - 1 bytes. */
bool prompt_secret(const char* prompt, char buf[], size_t len);

#endif
