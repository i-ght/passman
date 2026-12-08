#include "vault.h"

#include "fileio.h"
#include "status.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static const char CANARY[] = "passman canary";
_Static_assert(sizeof CANARY - 1 == CANARY_LEN, "CANARY_LEN out of date");
_Static_assert(KEY_LEN == crypto_aead_xchacha20poly1305_ietf_KEYBYTES, "one key for both ciphers");

enum CanaryResult {
    CANARY_OK,
    CANARY_ERR_AUTH,     /* wrong key, or header tampered with */
    CANARY_ERR_MISMATCH  /* decrypted, but not the expected text */
};

/* ---------- crypto ---------- */

static void derive_key(u8 key[KEY_LEN], const char* password, const u8 salt[crypto_pwhash_SALTBYTES])
{
    if (crypto_pwhash(
        key, KEY_LEN,
        password, strlen(password),
        salt,
        crypto_pwhash_OPSLIMIT_MODERATE,
        crypto_pwhash_MEMLIMIT_MODERATE,
        crypto_pwhash_ALG_ARGON2ID13
    ) != 0) {
        panic("key derivation failed (out of memory?)");
    }
}

/* Fills hdr's nonce and ciphertext by encrypting the canary. Salt must already be set. */
static void seal_canary(u8 hdr[HDR_LEN], const u8 key[KEY_LEN])
{
    randombytes_buf(hdr + HDR_NONCE_OFF, crypto_secretbox_NONCEBYTES);
    if (crypto_secretbox_easy(hdr + HDR_CIPHER_OFF, (const u8*)CANARY, CANARY_LEN, hdr + HDR_NONCE_OFF, key) != 0) {
        panic("canary encryption failed");
    }
}

static enum CanaryResult open_canary(const u8 hdr[HDR_LEN], const u8 key[KEY_LEN])
{
    u8 plain[CANARY_LEN];
    if (crypto_secretbox_open_easy(plain, hdr + HDR_CIPHER_OFF, HDR_CIPHER_LEN, hdr + HDR_NONCE_OFF, key) != 0) {
        return CANARY_ERR_AUTH;
    }
    if (memcmp(plain, CANARY, CANARY_LEN) != 0) {
        return CANARY_ERR_MISMATCH;
    }
    return CANARY_OK;
}

/* ---------- vault ---------- */

/* Vault root: $PASSMAN_DIR if set and non-empty, else $HOME/.passman. */
static void vault_root(char root[PATH_MAX])
{
    const char* dir = getenv("PASSMAN_DIR");
    if (dir != NULL && dir[0] != '\0') {
        const int writ = snprintf(root, PATH_MAX, "%s", dir);
        if (writ < 0 || writ >= PATH_MAX) {
            panic("PASSMAN_DIR too long");
        }
        return;
    }

    const char* home = getenv("HOME");
    if (home == NULL) {
        panic("HOME not set");
    }
    if (join_path(root, home, ".passman") != JOIN_PATH_OK) {
        panic("path too long");
    }
}

struct VaultPaths vault_paths(void)
{
    struct VaultPaths p = {0};
    vault_root(p.root);
    if (join_path(p.header, p.root, ".head") != JOIN_PATH_OK) {
        panic("path too long");
    }
    return p;
}

enum VaultState vault_state(const struct VaultPaths* p)
{
    switch (path_kind(p->root)) {
    case PATH_KIND_ABSENT:
        return VAULT_ABSENT;
    case PATH_KIND_FILE:
    case PATH_KIND_DIR:
    case PATH_KIND_OTHER:
        return VAULT_PRESENT; /* vault_load_header decides if it is any good */
    case PATH_KIND_ERR:
        break;
    }
    panic2(p->root, "could not stat");
}

void vault_create(const struct VaultPaths* p, const char* password)
{
    if (mkdir(p->root, 0700) != 0) {
        panic2(p->root, "could not create vault directory");
    }

    u8 hdr[HDR_LEN];
    randombytes_buf(hdr + HDR_SALT_OFF, crypto_pwhash_SALTBYTES);

    u8 key[KEY_LEN];
    derive_key(key, password, hdr + HDR_SALT_OFF);
    seal_canary(hdr, key);
    sodium_memzero(key, sizeof key);

    const enum FileWriteResult w = file_write_exact(p->header, hdr, sizeof hdr);
    if (w != FILE_WRITE_OK) {
        panic2(p->header, file_write_str(w));
    }
}

void vault_load_header(const struct VaultPaths* p, u8 hdr[HDR_LEN])
{
    const enum DirCheckResult d = dir_check_private(p->root);
    if (d != DIR_CHECK_PRIVATE) {
        panic2(p->root, dir_check_str(d));
    }

    /* Never regenerate the header of an existing vault. */
    const enum FileSizeResult s = file_check_size(p->header, HDR_LEN);
    if (s != FILE_SIZE_OK) {
        panic2(p->header, file_size_str(s));
    }
    const enum FileReadResult r = file_read_exact(p->header, hdr, HDR_LEN);
    if (r != FILE_READ_OK) {
        panic2(p->header, file_read_str(r));
    }
}

void vault_unlock(const u8 hdr[HDR_LEN], const char* password, u8 key[KEY_LEN])
{
    derive_key(key, password, hdr + HDR_SALT_OFF);
    switch (open_canary(hdr, key)) {
    case CANARY_OK:
        return;
    case CANARY_ERR_AUTH:
        sodium_memzero(key, KEY_LEN);
        panic("wrong master password");
    case CANARY_ERR_MISMATCH:
        sodium_memzero(key, KEY_LEN);
        panic("header decrypted but canary text is wrong; header is corrupt");
    }
}

/* ---------- entries ---------- */

enum EntryResult entry_path(const struct VaultPaths* p, const char* name, char out[PATH_MAX])
{
    return join_path(out, p->root, name) == JOIN_PATH_OK ? ENTRY_OK : ENTRY_ERR_PATH;
}

/* Each existing parent of name (e.g. "email" for "email/gmail") must be a real folder. */
static enum EntryState check_parents(const struct VaultPaths* p, const char* name)
{
    char rel[PATH_MAX];
    const int writ = snprintf(rel, sizeof rel, "%s", name);
    if (writ < 0 || writ >= (int)sizeof rel) {
        return ENTRY_STATE_ERR;
    }

    for (char* slash = strchr(rel, '/'); slash != NULL; slash = strchr(slash + 1, '/')) {
        *slash = '\0';
        char path[PATH_MAX];
        const enum JoinPathResult j = join_path(path, p->root, rel);
        *slash = '/';
        if (j != JOIN_PATH_OK) {
            return ENTRY_STATE_ERR;
        }
        switch (path_kind(path)) {
        case PATH_KIND_ABSENT: return ENTRY_STATE_ABSENT; /* rest will be created */
        case PATH_KIND_DIR:    break;
        case PATH_KIND_FILE:
        case PATH_KIND_OTHER:  return ENTRY_STATE_PARENT_NOT_DIR;
        case PATH_KIND_ERR:    return ENTRY_STATE_ERR;
        }
    }
    return ENTRY_STATE_ABSENT;
}

enum EntryState entry_state(const struct VaultPaths* p, const char* name)
{
    const enum EntryState parents = check_parents(p, name);
    if (parents != ENTRY_STATE_ABSENT) {
        return parents;
    }

    char path[PATH_MAX];
    if (entry_path(p, name, path) != ENTRY_OK) {
        return ENTRY_STATE_ERR;
    }
    switch (path_kind(path)) {
    case PATH_KIND_ABSENT: return ENTRY_STATE_ABSENT;
    case PATH_KIND_FILE:   return ENTRY_STATE_PRESENT;
    case PATH_KIND_DIR:
    case PATH_KIND_OTHER:
    case PATH_KIND_ERR:    return ENTRY_STATE_ERR;
    }
    return ENTRY_STATE_ERR;
}

enum FolderState folder_state(const struct VaultPaths* p, const char* name)
{
    char path[PATH_MAX];
    if (entry_path(p, name, path) != ENTRY_OK) {
        return FOLDER_ABSENT;
    }
    switch (path_kind(path)) {
    case PATH_KIND_DIR:    return FOLDER_PRESENT;
    case PATH_KIND_ABSENT:
    case PATH_KIND_ERR:    return FOLDER_ABSENT;
    case PATH_KIND_FILE:
    case PATH_KIND_OTHER:  return FOLDER_NOT_DIR;
    }
    return FOLDER_ABSENT;
}

enum EntryResult entry_write(const struct VaultPaths* p, const char* name, const u8 key[KEY_LEN], const char* secret)
{
    char path[PATH_MAX];
    if (entry_path(p, name, path) != ENTRY_OK) {
        return ENTRY_ERR_PATH;
    }
    if (mkdir_parents(p->root, name) != MKDIRS_OK) {
        return ENTRY_ERR_MKDIR;
    }

    u8 buf[ENTRY_MAX_LEN];
    const size_t slen = strlen(secret);
    if (slen == 0 || slen > PASSWORD_MAX - 1) {
        return ENTRY_ERR_SIZE;
    }

    randombytes_buf(buf + ENTRY_NONCE_OFF, crypto_aead_xchacha20poly1305_ietf_NPUBBYTES);
    unsigned long long clen = 0;
    if (crypto_aead_xchacha20poly1305_ietf_encrypt(
        buf + ENTRY_CIPHER_OFF, &clen,
        (const u8*)secret, slen,
        (const u8*)name, strlen(name),
        NULL, buf + ENTRY_NONCE_OFF, key
    ) != 0) {
        return ENTRY_ERR_ENCRYPT;
    }

    if (file_write_exact(path, buf, (u32)(ENTRY_CIPHER_OFF + clen)) != FILE_WRITE_OK) {
        return ENTRY_ERR_WRITE;
    }
    return ENTRY_OK;
}

enum EntryResult entry_read(const struct VaultPaths* p, const char* name, const u8 key[KEY_LEN], char secret[PASSWORD_MAX])
{
    char path[PATH_MAX];
    if (entry_path(p, name, path) != ENTRY_OK) {
        return ENTRY_ERR_PATH;
    }

    off_t size = 0;
    if (file_get_size(path, &size) != FILE_SIZE_OK) {
        return ENTRY_ERR_READ;
    }
    if (size < ENTRY_MIN_LEN || size > ENTRY_MAX_LEN) {
        return ENTRY_ERR_SIZE;
    }

    u8 buf[ENTRY_MAX_LEN];
    if (file_read_exact(path, buf, (u32)size) != FILE_READ_OK) {
        return ENTRY_ERR_READ;
    }

    unsigned long long mlen = 0;
    if (crypto_aead_xchacha20poly1305_ietf_decrypt(
        (u8*)secret, &mlen, NULL,
        buf + ENTRY_CIPHER_OFF, (unsigned long long)size - ENTRY_CIPHER_OFF,
        (const u8*)name, strlen(name),
        buf + ENTRY_NONCE_OFF, key
    ) != 0) {
        return ENTRY_ERR_DECRYPT;
    }
    secret[mlen] = '\0';
    return ENTRY_OK;
}

enum EntryResult entry_remove(const struct VaultPaths* p, const char* name)
{
    char path[PATH_MAX];
    if (entry_path(p, name, path) != ENTRY_OK) {
        return ENTRY_ERR_PATH;
    }
    if (unlink(path) != 0) {
        return ENTRY_ERR_REMOVE;
    }
    remove_empty_parents(p->root, name);
    return ENTRY_OK;
}

const char* entry_str(enum EntryResult r)
{
    switch (r) {
    case ENTRY_OK:          return "ok";
    case ENTRY_ERR_PATH:    return "path too long";
    case ENTRY_ERR_MKDIR:   return "could not create folder";
    case ENTRY_ERR_ENCRYPT: return "encryption failed";
    case ENTRY_ERR_WRITE:   return "could not write";
    case ENTRY_ERR_SIZE:    return "wrong size; corrupt";
    case ENTRY_ERR_READ:    return "could not read";
    case ENTRY_ERR_DECRYPT: return "could not decrypt; corrupt, tampered with, or renamed";
    case ENTRY_ERR_REMOVE:  return "could not remove";
    }
    return "unknown error";
}
