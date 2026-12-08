#ifndef COMMANDS_H
#define COMMANDS_H

#include "cli.h"
#include "vault.h"

/*
 * commands: runs a parsed struct Command against a vault.
 *
 * Order used by main:
 *     command_precheck   cheap checks, before any password prompt
 *     command_key_need   does this command need the master password?
 *     command_run_keyless / command_run
 *
 * All functions here panic (print the reason, exit 1) on failure.
 */

/*
 * command_precheck - fail fast, before the master password is asked for.
 *
 * Panics if cmd cannot succeed: no vault (for anything but add), add of an existing
 * name, get/mod/del of a missing one, a file used as a folder ("bank/x" when "bank"
 * is a password), or ls of a missing folder.
 *
 * state: what vault_state() returned. With VAULT_PRESENT the vault must already have
 *        passed vault_load_header().
 */
void command_precheck(const struct Command* cmd, const struct VaultPaths* p, enum VaultState state);

enum KeyNeed {
    KEY_NEEDED,      /* reads or writes secrets: master password required */
    KEY_NOT_NEEDED   /* names only (ls) */
};

/* command_key_need - whether cmd needs the vault unlocked. */
enum KeyNeed command_key_need(const struct Command* cmd);

/*
 * command_run_keyless - run a KEY_NOT_NEEDED command (ls).
 *
 * Output goes to stdout; folders are coloured when stdout is a terminal and
 * NO_COLOR is unset. Panics if given a KEY_NEEDED command.
 */
void command_run_keyless(const struct Command* cmd, const struct VaultPaths* p);

/*
 * command_run - run a KEY_NEEDED command against an unlocked vault.
 *
 * add/mod prompt for the new password twice; del asks the user to type "yes".
 * get prints the password and a newline to stdout, nothing else.
 *
 * key: from vault_unlock(). Not modified; the caller wipes it.
 */
void command_run(const struct Command* cmd, const struct VaultPaths* p, const u8 key[KEY_LEN]);

#endif
