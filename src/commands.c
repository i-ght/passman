#include "commands.h"

#include "input.h"
#include "status.h"
#include "tree.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* The name argument, whichever command it belongs to. NULL for commands without one. */
static const char* command_name(const struct Command* cmd)
{
    switch (cmd->kind) {
    case COMMAND_PASSWORD_ADD: return cmd->add.name;
    case COMMAND_PASSWORD_GET: return cmd->get.name;
    case COMMAND_PASSWORD_DEL: return cmd->del.name;
    case COMMAND_PASSWORD_MOD: return cmd->mod.name;
    case COMMAND_LIST:         return cmd->ls.folder;
    }
    return NULL;
}

enum KeyNeed command_key_need(const struct Command* cmd)
{
    switch (cmd->kind) {
    case COMMAND_LIST:
        return KEY_NOT_NEEDED;
    case COMMAND_PASSWORD_ADD:
    case COMMAND_PASSWORD_GET:
    case COMMAND_PASSWORD_DEL:
    case COMMAND_PASSWORD_MOD:
        return KEY_NEEDED;
    }
    return KEY_NEEDED;
}

static void require_folder(const struct VaultPaths* p, const char* name)
{
    switch (folder_state(p, name)) {
    case FOLDER_PRESENT: return;
    case FOLDER_ABSENT:  panic2(name, "no such folder");
    case FOLDER_NOT_DIR: panic2(name, "is a password, not a folder; use get");
    }
}

static void require_entry(const struct VaultPaths* p, const char* name, enum EntryState want)
{
    const enum EntryState have = entry_state(p, name);
    if (have == want) {
        return;
    }
    switch (have) {
    case ENTRY_STATE_PRESENT: panic2(name, "already exists; use mod to change it");
    case ENTRY_STATE_ABSENT:  panic2(name, "no such entry");
    case ENTRY_STATE_ERR:     panic2(name, "not a password entry (folder?) or unreadable");
    case ENTRY_STATE_PARENT_NOT_DIR: panic2(name, "a folder in this name is already a password entry");
    }
}

void command_precheck(const struct Command* cmd, const struct VaultPaths* p, enum VaultState state)
{
    if (state == VAULT_ABSENT && cmd->kind != COMMAND_PASSWORD_ADD) {
        panic("no vault yet; `passman add <name>` creates one");
    }
    if (state == VAULT_ABSENT) {
        return; /* empty vault: any name is free */
    }

    switch (cmd->kind) {
    case COMMAND_PASSWORD_ADD:
        require_entry(p, cmd->add.name, ENTRY_STATE_ABSENT);
        break;
    case COMMAND_PASSWORD_GET:
    case COMMAND_PASSWORD_DEL:
    case COMMAND_PASSWORD_MOD:
        require_entry(p, command_name(cmd), ENTRY_STATE_PRESENT);
        break;
    case COMMAND_LIST:
        if (cmd->ls.folder != NULL) {
            require_folder(p, cmd->ls.folder);
        }
        break;
    }
}

/* ---------- commands ---------- */

/* Prompts for a password for name and stores it. Shared by add and mod. */
static void store_new_secret(const struct VaultPaths* p, const char* name, const u8 key[KEY_LEN], const char* status)
{
    char what[256];
    const int writ = snprintf(what, sizeof what, "password for %s", name);
    if (writ < 0 || writ >= (int)sizeof what) {
        panic("name too long");
    }

    char secret[PASSWORD_MAX];
    if (sodium_mlock(secret, sizeof secret) != 0) {
        panic("could not lock memory");
    }
    read_new_password(what, secret);

    status_begin(status);
    const enum EntryResult r = entry_write(p, name, key, secret);
    sodium_munlock(secret, sizeof secret);
    if (r != ENTRY_OK) {
        panic2(name, entry_str(r));
    }
    status_ok();
}

static void cmd_add(const struct VaultPaths* p, const struct PasswordAddArgs* a, const u8 key[KEY_LEN])
{
    store_new_secret(p, a->name, key, "Saving password");
}

static void cmd_mod(const struct VaultPaths* p, const struct PasswordModArgs* a, const u8 key[KEY_LEN])
{
    store_new_secret(p, a->name, key, "Replacing password");
}

static void cmd_get(const struct VaultPaths* p, const struct PasswordGetArgs* a, const u8 key[KEY_LEN])
{
    char secret[PASSWORD_MAX];
    if (sodium_mlock(secret, sizeof secret) != 0) {
        panic("could not lock memory");
    }

    const enum EntryResult r = entry_read(p, a->name, key, secret);
    if (r != ENTRY_OK) {
        sodium_munlock(secret, sizeof secret);
        panic2(a->name, entry_str(r));
    }

    const size_t len = strlen(secret);
    const int ok = fwrite(secret, 1, len, stdout) == len
                   && fputc('\n', stdout) != EOF
                   && fflush(stdout) == 0;
    sodium_munlock(secret, sizeof secret);
    if (!ok) {
        panic("could not write to stdout");
    }
}

static void cmd_del(const struct VaultPaths* p, const struct PasswordDelArgs* a)
{
    char prompt[256];
    const int writ = snprintf(prompt, sizeof prompt, "Delete %s? Type 'yes': ", a->name);
    if (writ < 0 || writ >= (int)sizeof prompt) {
        panic("name too long");
    }
    confirm_word(prompt, "yes");

    status_begin("Deleting password");
    const enum EntryResult r = entry_remove(p, a->name);
    if (r != ENTRY_OK) {
        panic2(a->name, entry_str(r));
    }
    status_ok();
}

static enum TreeColor stdout_color(void)
{
    return (isatty(STDOUT_FILENO) && getenv("NO_COLOR") == NULL) ? TREE_COLOR_ON : TREE_COLOR_OFF;
}

static void cmd_ls(const struct VaultPaths* p, const struct ListArgs* a)
{
    char dir[PATH_MAX];
    const char* title = "passman";
    if (a->folder == NULL) {
        (void)snprintf(dir, sizeof dir, "%s", p->root); /* root always fits: same buffer size */
    } else {
        if (entry_path(p, a->folder, dir) != ENTRY_OK) {
            panic2(a->folder, "path too long");
        }
        title = a->folder;
    }

    const enum TreeResult r = tree_print(stdout, dir, title, stdout_color());
    if (r != TREE_OK) {
        panic2(title, tree_str(r));
    }
}

void command_run_keyless(const struct Command* cmd, const struct VaultPaths* p)
{
    switch (cmd->kind) {
    case COMMAND_LIST:
        cmd_ls(p, &cmd->ls);
        break;
    case COMMAND_PASSWORD_ADD:
    case COMMAND_PASSWORD_GET:
    case COMMAND_PASSWORD_DEL:
    case COMMAND_PASSWORD_MOD:
        panic("internal error: command needs the key");
    }
}

void command_run(const struct Command* cmd, const struct VaultPaths* p, const u8 key[KEY_LEN])
{
    switch (cmd->kind) {
    case COMMAND_PASSWORD_ADD: cmd_add(p, &cmd->add, key); break;
    case COMMAND_PASSWORD_GET: cmd_get(p, &cmd->get, key); break;
    case COMMAND_PASSWORD_MOD: cmd_mod(p, &cmd->mod, key); break;
    case COMMAND_PASSWORD_DEL: cmd_del(p, &cmd->del); break;
    case COMMAND_LIST:         command_run_keyless(cmd, p); break;
    }
}
