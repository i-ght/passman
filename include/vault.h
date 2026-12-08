#ifndef VAULT_H
#define VAULT_H

#include "types.h"

#include <limits.h>
#include <sodium.h>

/*
 * vault: the on-disk format and the crypto.
 *
 * Layout:
 *     <root>/.head          salt + encrypted canary; checks the master password
 *     <root>/<name>         one encrypted password per file
 *     <root>/<folder>/...   folders are plain directories
 *
 * Master password -> key: Argon2id (libsodium "moderate": ~0.7 s, 256 MiB) with the
 * salt from .head. The key decrypts the canary to prove the password is right, and
 * encrypts every entry.
 *
 * Typical use:
 *     struct VaultPaths p = vault_paths();
 *     u8 hdr[HDR_LEN], key[KEY_LEN];
 *     vault_load_header(&p, hdr);
 *     vault_unlock(hdr, password, key);
 *     entry_write(&p, "email/gmail", key, "s3cret");
 */

enum {
    KEY_LEN      = crypto_secretbox_KEYBYTES,
    PASSWORD_MAX = 256,  /* buffer size; longest password is PASSWORD_MAX - 1 */
    CANARY_LEN   = 14    /* strlen of the canary text */
};

/* .head layout: salt || nonce || ciphertext (ciphertext includes the MAC). 70 bytes. */
enum HeaderLayout {
    HDR_SALT_OFF   = 0,
    HDR_NONCE_OFF  = HDR_SALT_OFF + crypto_pwhash_SALTBYTES,
    HDR_CIPHER_OFF = HDR_NONCE_OFF + crypto_secretbox_NONCEBYTES,
    HDR_CIPHER_LEN = crypto_secretbox_MACBYTES + CANARY_LEN,
    HDR_LEN        = HDR_CIPHER_OFF + HDR_CIPHER_LEN
};

/* Entry layout: nonce || ciphertext (ciphertext includes the tag). XChaCha20-Poly1305.
   The entry name is authenticated, so a file renamed or copied to another name fails
   to decrypt. */
enum EntryLayout {
    ENTRY_NONCE_OFF  = 0,
    ENTRY_CIPHER_OFF = crypto_aead_xchacha20poly1305_ietf_NPUBBYTES,
    ENTRY_OVERHEAD   = ENTRY_CIPHER_OFF + crypto_aead_xchacha20poly1305_ietf_ABYTES,
    ENTRY_MIN_LEN    = ENTRY_OVERHEAD + 1,
    ENTRY_MAX_LEN    = ENTRY_OVERHEAD + PASSWORD_MAX - 1
};

struct VaultPaths {
    char root[PATH_MAX];
    char header[PATH_MAX];
};

enum VaultState {
    VAULT_ABSENT,
    VAULT_PRESENT  /* something exists at the root; not yet checked */
};

enum EntryState {
    ENTRY_STATE_ABSENT,
    ENTRY_STATE_PRESENT,
    ENTRY_STATE_ERR,           /* exists but is not a regular file, or stat failed */
    ENTRY_STATE_PARENT_NOT_DIR /* a parent folder in the name is a file (or symlink) */
};

enum FolderState {
    FOLDER_PRESENT,
    FOLDER_ABSENT,
    FOLDER_NOT_DIR
};

enum EntryResult {
    ENTRY_OK,
    ENTRY_ERR_PATH,
    ENTRY_ERR_MKDIR,
    ENTRY_ERR_ENCRYPT,
    ENTRY_ERR_WRITE,
    ENTRY_ERR_SIZE,
    ENTRY_ERR_READ,
    ENTRY_ERR_DECRYPT,  /* wrong key, tampered, or renamed */
    ENTRY_ERR_REMOVE
};

/* ---------- vault: these panic on failure ---------- */

/* vault_paths - the vault location: $PASSMAN_DIR if set and non-empty, else $HOME/.passman. */
struct VaultPaths vault_paths(void);

/* vault_state - whether anything exists at the root. Says nothing about whether it is valid. */
enum VaultState vault_state(const struct VaultPaths* p);

/*
 * vault_create - make a new vault: the root folder (0700) and .head (0600).
 *
 * Generates a random salt, derives the key from password, encrypts the canary.
 * The key is wiped before returning; call vault_unlock() to get one.
 * Panics if the root already exists.
 */
void vault_create(const struct VaultPaths* p, const char* password);

/*
 * vault_load_header - check the vault is in good condition and read .head into hdr.
 *
 * Panics if the root is not a folder owned by us with mode 0700, or if .head is
 * missing or not exactly HDR_LEN bytes. Never creates or repairs anything.
 */
void vault_load_header(const struct VaultPaths* p, u8 hdr[HDR_LEN]);

/*
 * vault_unlock - derive the key from password and check it against hdr's canary.
 *
 * key: receives the key; lock it (sodium_mlock) beforehand and wipe it after.
 * Panics with "wrong master password" if the canary does not decrypt.
 */
void vault_unlock(const u8 hdr[HDR_LEN], const char* password, u8 key[KEY_LEN]);

/* ---------- entries: name is relative to the root and already passed parse_args ---------- */

/* entry_state - whether name is a stored password, and whether its folders are usable. */
enum EntryState entry_state(const struct VaultPaths* p, const char* name);

/* folder_state - whether name is a folder in the vault. */
enum FolderState folder_state(const struct VaultPaths* p, const char* name);

/* entry_path - out = root + "/" + name. out is PATH_MAX bytes. */
enum EntryResult entry_path(const struct VaultPaths* p, const char* name, char out[PATH_MAX]);

/*
 * entry_write - encrypt secret and store it as name, creating folders as needed.
 *
 * Replaces any existing entry atomically (see file_write_exact). Callers check
 * entry_state() first to decide between add and mod.
 * secret: 1 to PASSWORD_MAX - 1 bytes, NUL-terminated; otherwise ENTRY_ERR_SIZE.
 */
enum EntryResult entry_write(const struct VaultPaths* p, const char* name, const u8 key[KEY_LEN], const char* secret);

/*
 * entry_read - decrypt name into secret.
 *
 * secret: receives the password, NUL-terminated. Lock and wipe it.
 * ENTRY_ERR_DECRYPT: wrong key, the file was modified, or it was stored under another name.
 *
 * Example:
 *     char pw[PASSWORD_MAX];
 *     const enum EntryResult r = entry_read(&p, "email/gmail", key, pw);
 *     if (r != ENTRY_OK) {
 *         panic2("email/gmail", entry_str(r));
 *     }
 */
enum EntryResult entry_read(const struct VaultPaths* p, const char* name, const u8 key[KEY_LEN], char secret[PASSWORD_MAX]);

/* entry_remove - delete name, then any folders it leaves empty (never the root). */
enum EntryResult entry_remove(const struct VaultPaths* p, const char* name);

/* entry_str - short human-readable description of r. Never NULL. */
const char* entry_str(enum EntryResult r);

#endif
