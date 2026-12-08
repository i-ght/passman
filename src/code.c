#include "cli.h"
#include "commands.h"
#include "input.h"
#include "status.h"
#include "vault.h"

#include <sodium.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>

/* ---------- startup ---------- */

enum PasswordState {
    PASSWORD_UNREAD,
    PASSWORD_READ
};

/* Checks the vault and the command. The master password is asked for later, only if needed. */
static enum PasswordState prepare_existing_vault(const struct VaultPaths* p, const struct Command* cmd,
                                                 u8 hdr[HDR_LEN])
{
    status_begin("Checking vault");
    vault_load_header(p, hdr);
    command_precheck(cmd, p, VAULT_PRESENT);
    status_ok();
    return PASSWORD_UNREAD;
}

/* Asks for a new master password, creates the vault, then checks it like an existing one. */
static enum PasswordState prepare_new_vault(const struct VaultPaths* p, const struct Command* cmd,
                                            u8 hdr[HDR_LEN], char password[PASSWORD_MAX])
{
    command_precheck(cmd, p, VAULT_ABSENT);
    read_new_password("master password", password);

    status_begin("Creating vault");
    vault_create(p, password);
    status_ok();

    status_begin("Checking vault");
    vault_load_header(p, hdr);
    status_ok();
    return PASSWORD_READ;
}

/* Gets the master password if not read yet, unlocks, runs cmd, wipes everything. */
static void run_unlocked(const struct VaultPaths* p, const struct Command* cmd, const u8 hdr[HDR_LEN],
                         char password[PASSWORD_MAX], enum PasswordState pw)
{
    if (pw == PASSWORD_UNREAD) {
        read_password("Master password: ", password);
    }

    u8 key[KEY_LEN];
    if (sodium_mlock(key, sizeof key) != 0) {
        panic("could not lock key memory");
    }
    status_begin("Unlocking vault");
    vault_unlock(hdr, password, key);
    status_ok();
    sodium_memzero(password, PASSWORD_MAX);

    command_run(cmd, p, key);
    sodium_munlock(key, sizeof key); /* also zeroes */
}

static struct Command parse_or_exit(int argc, const char* argv[])
{
    struct Command cmd = {0};
    const enum ParseResult r = parse_args(argc, argv, &cmd);
    switch (r) {
    case PARSE_OK:
        return cmd;
    case PARSE_HELP:
        (void)fputs(USAGE, stdout);
        exit(0);
    case PARSE_ERR_UNKNOWN_COMMAND:
    case PARSE_ERR_MISSING_NAME:
    case PARSE_ERR_EXTRA_ARGS:
    case PARSE_ERR_BAD_NAME:
        break;
    }
    (void)fprintf(stderr, "passman: %s\n\n%s", parse_str(r), USAGE);
    exit(2);
}

int main(const int argc,const char* argv[])
{
    umask(077); /* everything we create: dirs 0700, files 0600 */

    const struct Command cmd = parse_or_exit(argc, argv);

    if (sodium_init() < 0) {
        panic("sodium_init failed");
    }

    const struct VaultPaths paths = vault_paths();

    char password[PASSWORD_MAX];
    if (sodium_mlock(password, sizeof password) != 0) {
        panic("could not lock password memory");
    }

    u8 hdr[HDR_LEN];
    enum PasswordState pw = PASSWORD_UNREAD;
    switch (vault_state(&paths)) {
    case VAULT_PRESENT:
        pw = prepare_existing_vault(&paths, &cmd, hdr);
        break;
    case VAULT_ABSENT:
        pw = prepare_new_vault(&paths, &cmd, hdr, password);
        break;
    }

    switch (command_key_need(&cmd)) {
    case KEY_NOT_NEEDED:
        command_run_keyless(&cmd, &paths);
        break;
    case KEY_NEEDED:
        run_unlocked(&paths, &cmd, hdr, password, pw);
        break;
    }

    sodium_munlock(password, sizeof password); /* also zeroes */
    return 0;
}
