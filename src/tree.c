#include "tree.h"

#include "fileio.h"

#include <dirent.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static const char BRANCH[]    = "├── ";
static const char LAST[]      = "└── ";
static const char PIPE[]      = "│   ";
static const char SPACE[]     = "    ";
static const char DIR_COLOR[] = "\033[1;34m";
static const char RESET[]     = "\033[0m";

enum {
    TREE_MAX_DEPTH = 64,
    PREFIX_MAX     = TREE_MAX_DEPTH * (sizeof PIPE - 1) + 1
};

struct Node {
    const char* name;
    enum PathKind kind;
};

struct Printer {
    FILE* out;
    enum TreeColor color;
    char prefix[PREFIX_MAX];
    size_t prefix_len;
};

static int visible(const struct dirent* e)
{
    return e->d_name[0] != '.';
}

/* Folders first, then names A-Z ignoring case. */
static int node_cmp(const void* a, const void* b)
{
    const struct Node* x = a;
    const struct Node* y = b;
    const int xdir = x->kind == PATH_KIND_DIR;
    const int ydir = y->kind == PATH_KIND_DIR;
    if (xdir != ydir) {
        return ydir - xdir;
    }
    return strcasecmp(x->name, y->name);
}

static enum TreeResult put(struct Printer* pr, const char* s)
{
    return fputs(s, pr->out) < 0 ? TREE_ERR_WRITE : TREE_OK;
}

static enum TreeResult print_line(struct Printer* pr, const char* connector, const struct Node* n)
{
    const int is_dir = n->kind == PATH_KIND_DIR;
    const int colored = is_dir && pr->color == TREE_COLOR_ON;

    if (fprintf(pr->out, "%.*s%s%s%s%s\n",
                (int)pr->prefix_len, pr->prefix,
                connector,
                colored ? DIR_COLOR : "",
                n->name,
                colored ? RESET : "") < 0) {
        return TREE_ERR_WRITE;
    }
    return TREE_OK;
}

static enum TreeResult print_dir(struct Printer* pr, const char* dir, int depth);

/* Prints node n and, if it is a folder, everything under it. last: n is the final sibling. */
static enum TreeResult print_node(struct Printer* pr, const char* dir, const struct Node* n, int last, int depth)
{
    enum TreeResult r = print_line(pr, last ? LAST : BRANCH, n);
    if (r != TREE_OK || n->kind != PATH_KIND_DIR) {
        return r;
    }

    char sub[PATH_MAX];
    if (join_path(sub, dir, n->name) != JOIN_PATH_OK) {
        return TREE_ERR_PATH;
    }

    const char* indent = last ? SPACE : PIPE;
    const size_t ilen = strlen(indent);
    if (pr->prefix_len + ilen >= PREFIX_MAX) {
        return TREE_ERR_DEPTH;
    }
    memcpy(pr->prefix + pr->prefix_len, indent, ilen);
    pr->prefix_len += ilen;

    r = print_dir(pr, sub, depth + 1);

    pr->prefix_len -= ilen;
    return r;
}

/* Collects visible files and folders of dir into nodes (sorted). Caller frees nodes and list. */
static enum TreeResult collect(const char* dir, struct dirent*** list, int* n_list, struct Node** nodes, size_t* n_nodes)
{
    *n_list = scandir(dir, list, visible, NULL);
    if (*n_list < 0) {
        return TREE_ERR_READ;
    }

    *nodes = calloc((size_t)*n_list + 1, sizeof **nodes);
    if (*nodes == NULL) {
        return TREE_ERR_READ;
    }

    *n_nodes = 0;
    for (int i = 0; i < *n_list; i++) {
        char path[PATH_MAX];
        if (join_path(path, dir, (*list)[i]->d_name) != JOIN_PATH_OK) {
            return TREE_ERR_PATH;
        }
        const enum PathKind kind = path_kind(path);
        if (kind == PATH_KIND_ERR) {
            return TREE_ERR_READ;
        }
        if (kind == PATH_KIND_FILE || kind == PATH_KIND_DIR) {
            (*nodes)[(*n_nodes)++] = (struct Node){ (*list)[i]->d_name, kind };
        }
        /* symlinks, sockets, ...: not ours, not shown */
    }

    qsort(*nodes, *n_nodes, sizeof **nodes, node_cmp);
    return TREE_OK;
}

static void free_list(struct dirent** list, int n_list, struct Node* nodes)
{
    for (int i = 0; i < n_list; i++) {
        free(list[i]);
    }
    free(list);
    free(nodes);
}

static enum TreeResult print_dir(struct Printer* pr, const char* dir, int depth)
{
    if (depth > TREE_MAX_DEPTH) {
        return TREE_ERR_DEPTH;
    }

    struct dirent** list = NULL;
    int n_list = 0;
    struct Node* nodes = NULL;
    size_t n_nodes = 0;

    enum TreeResult r = collect(dir, &list, &n_list, &nodes, &n_nodes);
    for (size_t i = 0; r == TREE_OK && i < n_nodes; i++) {
        r = print_node(pr, dir, &nodes[i], i + 1 == n_nodes, depth);
    }

    free_list(list, n_list, nodes);
    return r;
}

enum TreeResult tree_print(FILE* out, const char* dir, const char* title, enum TreeColor color)
{
    struct Printer pr = { .out = out, .color = color, .prefix_len = 0 };

    enum TreeResult r = put(&pr, title);
    if (r == TREE_OK) {
        r = put(&pr, "\n");
    }
    if (r == TREE_OK) {
        r = print_dir(&pr, dir, 0);
    }
    if (fflush(out) != 0 && r == TREE_OK) {
        r = TREE_ERR_WRITE;
    }
    return r;
}

const char* tree_str(enum TreeResult r)
{
    switch (r) {
    case TREE_OK:        return "ok";
    case TREE_ERR_PATH:  return "path too long";
    case TREE_ERR_READ:  return "could not read folder";
    case TREE_ERR_DEPTH: return "folders nested too deep";
    case TREE_ERR_WRITE: return "could not write output";
    }
    return "unknown error";
}
