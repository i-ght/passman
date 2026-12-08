#ifndef TREE_H
#define TREE_H

#include <stdio.h>

/*
 * tree: print a folder as a tree, like tree(1).
 *
 *     passman
 *     ├── Email
 *     │   ├── zzzze
 *     │   └── zzzzezdsfszdf.com
 *     └── bank
 */

enum TreeColor {
    TREE_COLOR_OFF,
    TREE_COLOR_ON    /* folder names in bold blue */
};

enum TreeResult {
    TREE_OK,
    TREE_ERR_PATH,
    TREE_ERR_READ,   /* could not list or stat something */
    TREE_ERR_DEPTH,  /* nested deeper than 64 folders */
    TREE_ERR_WRITE
};

/*
 * tree_print - print title, then everything under dir.
 *
 * Folders come first, then files, each sorted A-Z ignoring case (byte order, so
 * "zzz.com" before "zzzze.com"). Names starting with '.' and anything that is not a
 * regular file or folder (symlinks, sockets) are skipped. An empty folder prints only
 * the title.
 *
 * Example:
 *     tree_print(stdout, "/home/me/.passman", "passman", TREE_COLOR_OFF);
 */
enum TreeResult tree_print(FILE* out, const char* dir, const char* title, enum TreeColor color);

/* tree_str - short human-readable description of r. Never NULL. */
const char* tree_str(enum TreeResult r);

#endif
