#include <sodium.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <unistd.h>
#include <stdlib.h>
#include "slice.h"
#include <errno.h>


static bool dir_exists(const char* path)
{
    struct stat st = {0};

    if (stat(path, &st) == 0 && S_ISDIR(st.st_mode)) {
        return true;
    }

    return false;
}


static bool file_exists(const char* path)
{
    struct stat st = {0};

    if (stat(path, &st) == 0 && S_ISREG(st.st_mode)) {
        return true;
    }

    return false;
}

enum MkRootDirResult {
    MK_ROOT_DIR_OK,
    MK_ROOT_DIR_ERR_FMT_STR,
    MK_ROOT_DIR_ERR_MKDIR
};

static enum MkRootDirResult make_root_dir(const char* home, const char* root)
{
    u8 path[PATH_MAX] = {0};

    const int writ = snprintf(path, sizeof path, "%s/%s", home, root);
    if (writ < 0 || writ >= sizeof path) {
        return MK_ROOT_DIR_ERR_FMT_STR;
    }

    struct stat st = {0};

    if (!dir_exists(path)) {
        if (mkdir(path, 0700) == -1) {
            return MK_ROOT_DIR_ERR_MKDIR;
        }
    }
    
    return MK_ROOT_DIR_OK;
}

enum FileReadResult {
    FILE_READ_OK,
    FILE_READ_ERR_OPEN,
    FILE_READ_ERR_LEN
};

static enum FileReadResult file_read(const char* path, u8 data[], u32 len)
{
    FILE* file = fopen(path, "r");
    if (file == NULL) {
        return FILE_READ_ERR_OPEN;
    }

    bool ok = fread(data, 1, len, file)
              == len;
    fclose(file);
    if (ok) {
            return FILE_READ_OK;
    }

    return FILE_READ_ERR_LEN;
}

enum FileWriteResult {
    FILE_WRITE_OK,
    FILE_WRITE_ERR_OPEN,
    FILE_WRITE_ERR_WRITE
};

static enum FileWriteResult file_write(const char* path, const u8 data[], const u32 data_len)
{
    FILE* file = fopen(path, "w");
    if (file == NULL) {
        return FILE_WRITE_ERR_OPEN;
    }

    
    const u32 writ = fwrite(data, 1, data_len, file);
    if (writ != data_len) {
        fclose(file);
        return FILE_WRITE_ERR_WRITE;
    }

    fflush(file);
    fclose(file);

    return FILE_WRITE_OK;
}

enum StoreSaltResult {
    STORE_SALT_OK,
    STORE_SALT_ERR_FMT_STR,
    STORE_SALT_ERR_WRITE
};

static const char* path_to_salt_file(const char* home, const char* root)
{    
    static u8 path[PATH_MAX] = {0};
    const int writ = snprintf(path, sizeof path, "%s/%s/.salt", home, root);
    if (writ < 0 || writ >= sizeof path) {
        return NULL;
    }

    return path;
}

static enum StoreSaltResult store_salt(const char* home, const char* root)
{
    const char* path = path_to_salt_file(home, root);
    struct stat st = {0};
    if (!file_exists(path)) {
        u8 salt[crypto_pwhash_SALTBYTES] = {0};
        const char password[] = "assword";
        randombytes_buf(salt, sizeof salt);

        if (file_write(path, salt, sizeof salt) != FILE_WRITE_OK) {
            return STORE_SALT_ERR_WRITE;
        }
    }

    return STORE_SALT_OK;
}

bool init_filesystem(const char* home, const char* root)
{

    if (make_root_dir(home, root) != MK_ROOT_DIR_OK) {
        return false;
    }
    if (store_salt(home, root) != STORE_SALT_OK) {
        return false;
    }


    return true;
}

int main(const int argc, const char* argv[])
{
    if (sodium_init() < 0) {
        return 1;
    }

    static const char root[] = ".passman";
    const char* home = getenv("HOME");
    
    if (home == NULL) {
        return 1;
    }


    if (!init_filesystem(home, root)) {
        return 1;
    }


    const char* path_to_salt = path_to_salt_file(home, root);
    
    u8 salt[crypto_pwhash_SALTBYTES] = {0};
    if (file_read(path_to_salt, salt, crypto_pwhash_SALTBYTES) != FILE_READ_OK) {
        return 1;
    }

    u8 skelaton_key[crypto_kdf_KEYBYTES] = {0};
    const char password[] = "assword";

    if (crypto_pwhash(
        skelaton_key,
        sizeof skelaton_key,
        password,
        strlen(password),
        salt,
        crypto_pwhash_OPSLIMIT_MODERATE,
        crypto_pwhash_MEMLIMIT_MODERATE,
        crypto_pwhash_ALG_ARGON2ID13
    ) !=0) {
        return 1;
    }

    return 0;
}