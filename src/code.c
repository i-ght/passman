#include "fileio.h"
#include "prompt.h"

#include <sodium.h>
#include <sys/stat.h>
#include <errno.h>
#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef uint8_t u8;
typedef uint32_t u32;

static const char CANARY[] = "passman canary";
#define CANARY_LEN (sizeof CANARY - 1)

/* Header file layout: salt || nonce || ciphertext (ciphertext includes the MAC). */
#define HDR_SALT_OFF   0
#define HDR_NONCE_OFF  (HDR_SALT_OFF + crypto_pwhash_SALTBYTES)
#define HDR_CIPHER_OFF (HDR_NONCE_OFF + crypto_secretbox_NONCEBYTES)
#define HDR_CIPHER_LEN (crypto_secretbox_MACBYTES + CANARY_LEN)
#define HDR_LEN        (HDR_CIPHER_OFF + HDR_CIPHER_LEN)

#define PASSWORD_MAX 256

struct VaultPaths {
    char root[PATH_MAX];
    char header[PATH_MAX];
};

/* ---------- errors ---------- */

static _Noreturn void panic(const char* msg)
{
    fprintf(stderr, "passman: %s\n", msg);
    exit(1);
}

/* ---------- crypto ---------- */

static void derive_key(u8 key[crypto_secretbox_KEYBYTES], const char* password, const u8 salt[crypto_pwhash_SALTBYTES])
{
    if (crypto_pwhash(
        key, crypto_secretbox_KEYBYTES,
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
static void seal_canary(u8 hdr[HDR_LEN], const u8 key[crypto_secretbox_KEYBYTES])
{
    randombytes_buf(hdr + HDR_NONCE_OFF, crypto_secretbox_NONCEBYTES);
    if (crypto_secretbox_easy(hdr + HDR_CIPHER_OFF, (const u8*)CANARY, CANARY_LEN, hdr + HDR_NONCE_OFF, key) != 0) {
        panic("canary encryption failed");
    }
}

/* True if key decrypts hdr's canary, i.e. the master password is correct. */
static bool open_canary(const u8 hdr[HDR_LEN], const u8 key[crypto_secretbox_KEYBYTES])
{
    u8 plain[CANARY_LEN];
    if (crypto_secretbox_open_easy(plain, hdr + HDR_CIPHER_OFF, HDR_CIPHER_LEN, hdr + HDR_NONCE_OFF, key) != 0) {
        return false;
    }
    return memcmp(plain, CANARY, CANARY_LEN) == 0;
}

/* ---------- vault ---------- */

static struct VaultPaths build_paths(void)
{

    const char* home = getenv("HOME");
    if (home == NULL) {
        panic("HOME not set");
    }

    struct VaultPaths p = {0};
    if (!join_path(p.root, home, ".passman")
        || !join_path(p.header, p.root, ".head")) {
        panic("path too long");
    }

    return p;
}

/* True if something exists at the vault root. Panics on unexpected stat errors. */
static bool vault_exists(const struct VaultPaths* p)
{
    struct stat st;
    if (lstat(p->root, &st) == 0) {
        return true;
    }
    if (errno == ENOENT) {
        return false;
    }
    panic("could not stat vault directory");
}

/* Creates the directory and header. Does not leave the vault unlocked. */
static void create_vault(const struct VaultPaths* p, const char* password)
{
    if (mkdir(p->root, 0700) != 0) {
        panic("could not create vault directory");
    }

    u8 hdr[HDR_LEN];
    randombytes_buf(hdr + HDR_SALT_OFF, crypto_pwhash_SALTBYTES);

    u8 key[crypto_secretbox_KEYBYTES];
    derive_key(key, password, hdr + HDR_SALT_OFF);
    seal_canary(hdr, key);
    sodium_memzero(key, sizeof key);

    if (!file_write_exact(p->header, hdr, sizeof hdr)) {
        panic("could not write vault header");
    }
}

/* Checks the vault directory and reads its header. Panics if the vault is not in good condition. */
static void load_header(const struct VaultPaths* p, u8 hdr[HDR_LEN])
{
    if (!dir_is_private(p->root)) {
        panic("vault directory must be owned by you with mode 0700; refusing to continue");
    }

    /* Never regenerate the header of an existing vault. */
    if (!file_has_size(p->header, HDR_LEN) || !file_read_exact(p->header, hdr, HDR_LEN)) {
        panic("vault exists but .header is missing or the wrong size; refusing to continue");
    }
}

/* Derives the key from password and verifies it against the header's canary. */
static void unlock_vault(const u8 hdr[HDR_LEN], const char* password, u8 key[crypto_secretbox_KEYBYTES])
{
    derive_key(key, password, hdr + HDR_SALT_OFF);
    if (!open_canary(hdr, key)) {
        sodium_memzero(key, crypto_secretbox_KEYBYTES);
        panic("wrong master password");
    }
}

/* ---------- input ---------- */

static void read_password(const char* prompt, char password[PASSWORD_MAX])
{
    if (!prompt_secret(prompt, password, PASSWORD_MAX)) {
        sodium_memzero(password, PASSWORD_MAX);
        panic("could not read password (no terminal, or too long)");
    }
    if (password[0] == '\0') {
        panic("password must not be empty");
    }
}

/* Asks twice so a typo can't lock you out of a new vault. */
static void read_new_password(char password[PASSWORD_MAX])
{
    char confirm[PASSWORD_MAX];
    read_password("New master password: ", password);
    read_password("Confirm master password: ", confirm);

    const bool match = strcmp(password, confirm) == 0;
    sodium_memzero(confirm, sizeof confirm);
    if (!match) {
        sodium_memzero(password, PASSWORD_MAX);
        panic("passwords do not match");
    }
}

int main(void)
{
    umask(077); /* everything we create: dirs 0700, files 0600 */

    if (sodium_init() < 0) {
        panic("sodium_init failed");
    }

    struct VaultPaths paths = build_paths();

    char password[PASSWORD_MAX];
    if (sodium_mlock(password, sizeof password) != 0) {
        panic("could not lock password memory");
    }

    u8 hdr[HDR_LEN];
    if (vault_exists(&paths)) {
        load_header(&paths, hdr);
        read_password("Master password: ", password);
    } else {
        read_new_password(password);
        create_vault(&paths, password);
        load_header(&paths, hdr);
        if (puts("vault created") == EOF) {
            panic("could not write to stdout");
        }
    }

    u8 key[crypto_secretbox_KEYBYTES];
    if (sodium_mlock(key, sizeof key) != 0) {
        panic("could not lock key memory");
    }
    unlock_vault(hdr, password, key);
    sodium_munlock(password, sizeof password); /* munlock also zeroes */

    /* TODO: rest of program */

    sodium_munlock(key, sizeof key);
    return 0;
}
