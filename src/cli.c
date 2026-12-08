#include "cli.h"

#include <stddef.h>
#include <string.h>

const char USAGE[] =
    "usage:\n"
    "  passman                list all entries\n"
    "  passman ls [folder]    list entries, optionally only those in folder\n"
    "  passman add <name>     store a new password\n"
    "  passman get <name>     print a password\n"
    "  passman mod <name>     replace a password\n"
    "  passman del <name>     delete a password\n"
    "\n"
    "<name> may contain folders, e.g. email/gmail.\n"
    "The vault is ~/.passman, or $PASSMAN_DIR if set. To delete it: rm -rf it.\n";

enum Arity {
    ARITY_NAME,
    ARITY_OPTIONAL_NAME
};

struct CommandSpec {
    const char* word;
    enum CommandKind kind;
    enum Arity arity;
};

static const struct CommandSpec SPECS[] = {
    { "ls",   COMMAND_LIST,         ARITY_OPTIONAL_NAME },
    { "add",  COMMAND_PASSWORD_ADD, ARITY_NAME },
    { "get",  COMMAND_PASSWORD_GET, ARITY_NAME },
    { "mod",  COMMAND_PASSWORD_MOD, ARITY_NAME },
    { "del",  COMMAND_PASSWORD_DEL, ARITY_NAME },
};
enum { N_SPECS = sizeof SPECS / sizeof SPECS[0] };

enum { NAME_MAX_LEN = 200 };

enum NameCheck {
    NAME_OK,
    NAME_ERR
};

/* Rejects: empty, too long, leading or trailing '/', empty components ("a//b"),
   and any component starting with '.' (covers ".", "..", ".head", temp files). */
static enum NameCheck check_name(const char* name)
{
    const size_t len = strlen(name);
    if (len == 0 || len > NAME_MAX_LEN || name[len - 1] == '/') {
        return NAME_ERR;
    }

    const char* part = name;
    for (;;) {
        if (part[0] == '/' || part[0] == '.' || part[0] == '\0') {
            return NAME_ERR;
        }
        const char* slash = strchr(part, '/');
        if (slash == NULL) {
            return NAME_OK;
        }
        part = slash + 1;
    }
}

static const struct CommandSpec* find_spec(const char* word)
{
    for (size_t i = 0; i < N_SPECS; i++) {
        if (strcmp(SPECS[i].word, word) == 0) {
            return &SPECS[i];
        }
    }
    return NULL;
}

/* Stores name in whichever union member matches kind. */
static void set_name(struct Command* out, const char* name)
{
    switch (out->kind) {
    case COMMAND_PASSWORD_ADD: out->add.name = name; break;
    case COMMAND_PASSWORD_GET: out->get.name = name; break;
    case COMMAND_PASSWORD_DEL: out->del.name = name; break;
    case COMMAND_PASSWORD_MOD: out->mod.name = name; break;
    case COMMAND_LIST:         out->ls.folder = name; break;
    }
}

/* argv[2] is the name; it must be the last argument and pass check_name. */
static enum ParseResult parse_name(int argc, const char* argv[], struct Command* out)
{
    if (argc < 3) {
        return PARSE_ERR_MISSING_NAME;
    }
    if (argc > 3) {
        return PARSE_ERR_EXTRA_ARGS;
    }
    if (check_name(argv[2]) != NAME_OK) {
        return PARSE_ERR_BAD_NAME;
    }
    set_name(out, argv[2]);
    return PARSE_OK;
}

enum ParseResult parse_args(int argc, const char* argv[], struct Command* out)
{
    if (argc < 2) {
        out->kind = COMMAND_LIST;
        out->ls.folder = NULL;
        return PARSE_OK;
    }

    const char* word = argv[1];
    if (strcmp(word, "-h") == 0 || strcmp(word, "--help") == 0 || strcmp(word, "help") == 0) {
        return PARSE_HELP;
    }

    const struct CommandSpec* spec = find_spec(word);
    if (spec == NULL) {
        return PARSE_ERR_UNKNOWN_COMMAND;
    }
    out->kind = spec->kind;

    switch (spec->arity) {
    case ARITY_OPTIONAL_NAME:
        if (argc == 2) {
            set_name(out, NULL);
            return PARSE_OK;
        }
        return parse_name(argc, argv, out);
    case ARITY_NAME:
        return parse_name(argc, argv, out);
    }
    return PARSE_ERR_UNKNOWN_COMMAND;
}

const char* parse_str(enum ParseResult r)
{
    switch (r) {
    case PARSE_OK:                  return "ok";
    case PARSE_HELP:                return "help";
    case PARSE_ERR_UNKNOWN_COMMAND: return "unknown command";
    case PARSE_ERR_MISSING_NAME:    return "missing <name>";
    case PARSE_ERR_EXTRA_ARGS:      return "too many arguments";
    case PARSE_ERR_BAD_NAME:        return "bad <name>: no leading/trailing '/', no empty parts, no part starting with '.', max 200 chars";
    }
    return "unknown error";
}
