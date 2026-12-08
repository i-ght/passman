#ifndef CLI_H
#define CLI_H

/*
 * cli: turns argv into a struct Command. Pure: no I/O, no allocation, never exits.
 *
 *     passman                  -> COMMAND_LIST, ls.folder = NULL
 *     passman ls Email         -> COMMAND_LIST, ls.folder = "Email"
 *     passman add email/gmail  -> COMMAND_PASSWORD_ADD, add.name = "email/gmail"
 */

enum CommandKind {
    COMMAND_PASSWORD_ADD,
    COMMAND_PASSWORD_GET,
    COMMAND_PASSWORD_DEL,
    COMMAND_PASSWORD_MOD,
    COMMAND_LIST
};

/* Names point into argv; they live as long as argv does. */
struct PasswordAddArgs { const char* name; };
struct PasswordGetArgs { const char* name; };
struct PasswordDelArgs { const char* name; };
struct PasswordModArgs { const char* name; };
struct ListArgs        { const char* folder; }; /* NULL: whole vault */

/* Tagged union: read only the member that matches kind. */
struct Command {
    enum CommandKind kind;
    union {
        struct PasswordAddArgs add;
        struct PasswordGetArgs get;
        struct PasswordDelArgs del;
        struct PasswordModArgs mod;
        struct ListArgs ls;
    };
};

enum ParseResult {
    PARSE_OK,
    PARSE_HELP,               /* -h, --help, help */
    PARSE_ERR_UNKNOWN_COMMAND,
    PARSE_ERR_MISSING_NAME,
    PARSE_ERR_EXTRA_ARGS,     /* includes a password typed on the command line */
    PARSE_ERR_BAD_NAME
};

/* Help text, ready to print. */
extern const char USAGE[];

/*
 * parse_args - parse the command line.
 *
 * Every name is validated: 1-200 bytes, no leading or trailing '/', no empty parts
 * ("a//b"), and no part starting with '.' (so no "..", no ".head", no temp files).
 * '/' separates folders: "email/a@gmail.com" is entry "a@gmail.com" in folder "email".
 *
 * argc, argv: as given to main.
 * out:        filled in on PARSE_OK; unspecified otherwise.
 *
 * Example:
 *     struct Command cmd;
 *     if (parse_args(argc, argv, &cmd) == PARSE_OK && cmd.kind == COMMAND_PASSWORD_GET) {
 *         puts(cmd.get.name);
 *     }
 */
enum ParseResult parse_args(int argc, const char* argv[], struct Command* out);

/* parse_str - short human-readable description of r. Never NULL. */
const char* parse_str(enum ParseResult r);

#endif
