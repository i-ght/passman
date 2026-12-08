/* Unit tests: link against everything in src/ except code.c (which has main). */

#include "cli.h"
#include "fileio.h"
#include "tree.h"
#include "vault.h"

#include <limits.h>
#include <sodium.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int passed = 0;
static int failed = 0;
static char tmp[PATH_MAX]; /* per-run scratch dir */

static void expect(int ok, const char* what)
{
    if (ok) {
        passed++;
    } else {
        failed++;
        fprintf(stderr, "  FAIL: %s\n", what);
    }
}

static void section(const char* name)
{
    printf("%s\n", name);
}

/* tmp/<rel> */
static const char* at(const char* rel)
{
    static char buf[PATH_MAX];
    if (join_path(buf, tmp, rel) != JOIN_PATH_OK) {
        fprintf(stderr, "path too long\n");
        exit(2);
    }
    return buf;
}

static mode_t mode_of(const char* path)
{
    struct stat st = {0};
    if (lstat(path, &st) != 0) {
        return 0;
    }
    return st.st_mode & 0777;
}

static int write_plain(const char* path, const char* text)
{
    FILE* f = fopen(path, "w");
    if (f == NULL) {
        return 0;
    }
    const int ok = fputs(text, f) >= 0;
    return fclose(f) == 0 && ok;
}

/* ---------- cli ---------- */

static enum ParseResult parse(struct Command* cmd, int argc, const char* a1, const char* a2, const char* a3)
{
    const char* argv[] = { "passman", a1, a2, a3, NULL };
    memset(cmd, 0, sizeof *cmd);
    return parse_args(argc, argv, cmd);
}

static enum ParseResult parse_name(const char* name)
{
    struct Command cmd;
    return parse(&cmd, 3, "add", name, NULL);
}

static void test_cli(void)
{
    section("cli");
    struct Command cmd;

    expect(parse(&cmd, 1, NULL, NULL, NULL) == PARSE_OK && cmd.kind == COMMAND_LIST && cmd.ls.folder == NULL,
           "no arguments lists the whole vault");
    expect(parse(&cmd, 2, "ls", NULL, NULL) == PARSE_OK && cmd.kind == COMMAND_LIST && cmd.ls.folder == NULL,
           "ls without folder");
    expect(parse(&cmd, 3, "ls", "Email", NULL) == PARSE_OK && strcmp(cmd.ls.folder, "Email") == 0,
           "ls with folder");
    expect(parse(&cmd, 3, "add", "email/gmail", NULL) == PARSE_OK && cmd.kind == COMMAND_PASSWORD_ADD
           && strcmp(cmd.add.name, "email/gmail") == 0, "add with name");
    expect(parse(&cmd, 3, "get", "x", NULL) == PARSE_OK && cmd.kind == COMMAND_PASSWORD_GET, "get");
    expect(parse(&cmd, 3, "mod", "x", NULL) == PARSE_OK && cmd.kind == COMMAND_PASSWORD_MOD, "mod");
    expect(parse(&cmd, 3, "del", "x", NULL) == PARSE_OK && cmd.kind == COMMAND_PASSWORD_DEL, "del");

    expect(parse(&cmd, 2, "--help", NULL, NULL) == PARSE_HELP, "--help");
    expect(parse(&cmd, 2, "-h", NULL, NULL) == PARSE_HELP, "-h");
    expect(parse(&cmd, 2, "frob", NULL, NULL) == PARSE_ERR_UNKNOWN_COMMAND, "unknown command");
    expect(parse(&cmd, 2, "add", NULL, NULL) == PARSE_ERR_MISSING_NAME, "add without name");
    expect(parse(&cmd, 4, "add", "a", "pw") == PARSE_ERR_EXTRA_ARGS, "password on command line is rejected");
    expect(parse(&cmd, 2, "vault-delete", NULL, NULL) == PARSE_ERR_UNKNOWN_COMMAND, "vault-delete is gone");
    expect(parse(&cmd, 4, "ls", "a", "b") == PARSE_ERR_EXTRA_ARGS, "ls takes at most one folder");

    const char* good[] = { "a", "a.b", "x..y", "email/a@gmail.com", "Business/some-site.com", "a/b/c/d" };
    for (size_t i = 0; i < sizeof good / sizeof good[0]; i++) {
        char what[128];
        snprintf(what, sizeof what, "name accepted: \"%s\"", good[i]);
        expect(parse_name(good[i]) == PARSE_OK, what);
    }

    char long_name[202];
    memset(long_name, 'a', 201);
    long_name[201] = '\0';
    const char* bad[] = { "", "/a", "a/", "a//b", ".x", "a/.b", ".", "..", "../x", "a/../b", ".head", long_name };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        char what[300];
        snprintf(what, sizeof what, "name rejected: \"%.40s\"", bad[i]);
        expect(parse_name(bad[i]) == PARSE_ERR_BAD_NAME, what);
    }
}

/* ---------- fileio ---------- */

static void test_fileio(void)
{
    section("fileio");

    char out[PATH_MAX];
    char huge[PATH_MAX + 10];
    memset(huge, 'a', sizeof huge - 1);
    huge[sizeof huge - 1] = '\0';
    expect(join_path(out, "x", "y") == JOIN_PATH_OK && strcmp(out, "x/y") == 0, "join_path joins");
    expect(join_path(out, huge, "y") == JOIN_PATH_ERR_TOO_LONG, "join_path rejects overflow");

    const uint8_t data[] = { 1, 2, 3, 4, 5 };
    uint8_t back[5] = {0};
    char file[PATH_MAX];
    snprintf(file, sizeof file, "%s", at("f"));

    expect(file_write_exact(file, data, sizeof data) == FILE_WRITE_OK, "write");
    expect(mode_of(file) == 0600, "written file is 0600");
    expect(path_kind(at(".f.tmp")) == PATH_KIND_ABSENT, "no temp file left behind");
    expect(file_read_exact(file, back, sizeof back) == FILE_READ_OK && memcmp(data, back, sizeof data) == 0,
           "read back what was written");
    expect(file_check_size(file, 5) == FILE_SIZE_OK, "size matches");
    expect(file_check_size(file, 6) == FILE_SIZE_ERR_MISMATCH, "size mismatch detected");
    expect(file_read_exact(file, back, 6) == FILE_READ_ERR_SHORT, "short read detected");
    expect(file_check_size(at("missing"), 5) == FILE_SIZE_ERR_STAT, "missing file detected");

    const uint8_t data2[] = { 9, 9 };
    expect(file_write_exact(file, data2, sizeof data2) == FILE_WRITE_OK && file_check_size(file, 2) == FILE_SIZE_OK,
           "overwrite replaces the file");

    expect(chmod(file, 0644) == 0 && file_write_exact(file, data, sizeof data) == FILE_WRITE_OK
           && mode_of(file) == 0600, "overwrite tightens a 0644 file to 0600");

    expect(path_kind(file) == PATH_KIND_FILE, "path_kind file");
    expect(path_kind(tmp) == PATH_KIND_DIR, "path_kind dir");
    expect(path_kind(at("nope")) == PATH_KIND_ABSENT, "path_kind absent");
    expect(symlink("f", at("link")) == 0 && path_kind(at("link")) == PATH_KIND_OTHER, "path_kind does not follow symlinks");

    expect(mkdir_parents(tmp, "d1/d2/leaf") == MKDIRS_OK, "mkdir_parents creates folders");
    expect(path_kind(at("d1/d2")) == PATH_KIND_DIR && mode_of(at("d1")) == 0700 && mode_of(at("d1/d2")) == 0700,
           "created folders are 0700");
    expect(path_kind(at("d1/d2/leaf")) == PATH_KIND_ABSENT, "mkdir_parents does not create the leaf");
    expect(mkdir_parents(tmp, "f/sub") == MKDIRS_ERR_NOT_DIR, "mkdir_parents refuses a file as a folder");

    expect(write_plain(at("d1/d2/leaf"), "x") && unlink(at("d1/d2/leaf")) == 0, "setup leaf");
    remove_empty_parents(tmp, "d1/d2/leaf");
    expect(path_kind(at("d1")) == PATH_KIND_ABSENT, "remove_empty_parents removes empty folders");
    expect(path_kind(tmp) == PATH_KIND_DIR, "remove_empty_parents keeps root");

    expect(mkdir(at("keep"), 0700) == 0 && write_plain(at("keep/x"), "x") && mkdir_parents(tmp, "keep/y/z") == MKDIRS_OK,
           "setup non-empty parent");
    remove_empty_parents(tmp, "keep/y/z");
    expect(path_kind(at("keep/y")) == PATH_KIND_ABSENT && path_kind(at("keep")) == PATH_KIND_DIR,
           "remove_empty_parents stops at a non-empty folder");

    expect(dir_check_private(at("keep")) == DIR_CHECK_PRIVATE, "0700 folder is private");
    expect(chmod(at("keep"), 0750) == 0 && dir_check_private(at("keep")) == DIR_CHECK_ERR_MODE, "0750 folder is not private");
    expect(dir_check_private(at("link")) == DIR_CHECK_ERR_NOT_DIR, "symlink is not a private folder");
}

/* ---------- vault ---------- */

static struct VaultPaths test_vault(const char* rel)
{
    struct VaultPaths p = {0};
    snprintf(p.root, sizeof p.root, "%s", at(rel));
    join_path(p.header, p.root, ".head");
    return p;
}

static void test_vault_header(void)
{
    section("vault header");

    const struct VaultPaths p = test_vault("v1");
    vault_create(&p, "master");
    expect(mode_of(p.root) == 0700, "vault folder is 0700");
    expect(file_check_size(p.header, HDR_LEN) == FILE_SIZE_OK, "header has the right size");
    expect(mode_of(p.header) == 0600, "header is 0600");

    u8 hdr[HDR_LEN];
    vault_load_header(&p, hdr);
    u8 key[KEY_LEN];
    vault_unlock(hdr, "master", key); /* panics if wrong */
    expect(1, "unlock with the right password");
}

static void test_entries(void)
{
    section("entries");

    struct VaultPaths p = test_vault("v2");
    expect(mkdir(p.root, 0700) == 0, "setup vault folder");

    u8 key[KEY_LEN];
    u8 other[KEY_LEN];
    randombytes_buf(key, sizeof key);
    randombytes_buf(other, sizeof other);
    char secret[PASSWORD_MAX];

    expect(entry_state(&p, "email/gmail") == ENTRY_STATE_ABSENT, "new entry is absent");
    expect(entry_write(&p, "email/gmail", key, "s3cret") == ENTRY_OK, "write entry in a folder");
    expect(entry_state(&p, "email/gmail") == ENTRY_STATE_PRESENT, "entry is present");
    expect(folder_state(&p, "email") == FOLDER_PRESENT, "folder exists");
    expect(folder_state(&p, "email/gmail") == FOLDER_NOT_DIR, "entry is not a folder");
    expect(folder_state(&p, "nope") == FOLDER_ABSENT, "missing folder");
    expect(entry_read(&p, "email/gmail", key, secret) == ENTRY_OK && strcmp(secret, "s3cret") == 0, "read entry back");
    expect(entry_read(&p, "email/gmail", other, secret) == ENTRY_ERR_DECRYPT, "wrong key fails");

    expect(entry_write(&p, "email/gmail", key, "changed") == ENTRY_OK
           && entry_read(&p, "email/gmail", key, secret) == ENTRY_OK && strcmp(secret, "changed") == 0,
           "overwrite entry");

    char from[PATH_MAX], to[PATH_MAX];
    entry_path(&p, "email/gmail", from);
    entry_path(&p, "email/bank", to);
    expect(link(from, to) == 0, "setup: copy entry under another name");
    expect(entry_read(&p, "email/bank", key, secret) == ENTRY_ERR_DECRYPT, "renamed entry fails to decrypt");
    unlink(to);

    char max[PASSWORD_MAX];
    memset(max, 'x', PASSWORD_MAX - 1);
    max[PASSWORD_MAX - 1] = '\0';
    expect(entry_write(&p, "max", key, max) == ENTRY_OK && entry_read(&p, "max", key, secret) == ENTRY_OK
           && strcmp(secret, max) == 0, "longest password round-trips");
    expect(entry_write(&p, "empty", key, "") == ENTRY_ERR_SIZE, "empty password rejected");

    entry_path(&p, "max", from);
    expect(truncate(from, ENTRY_MIN_LEN - 1) == 0 && entry_read(&p, "max", key, secret) == ENTRY_ERR_SIZE,
           "truncated entry rejected");

    expect(entry_write(&p, "file", key, "x") == ENTRY_OK, "setup file entry");
    expect(entry_state(&p, "file/child") == ENTRY_STATE_PARENT_NOT_DIR, "file used as a folder detected");
    expect(entry_state(&p, "email") == ENTRY_STATE_ERR, "folder is not an entry");

    expect(entry_write(&p, "a/b/c", key, "x") == ENTRY_OK && entry_remove(&p, "a/b/c") == ENTRY_OK, "remove nested entry");
    expect(folder_state(&p, "a") == FOLDER_ABSENT, "empty parent folders removed");
    expect(entry_remove(&p, "a/b/c") == ENTRY_ERR_REMOVE, "removing missing entry fails");

}

/* ---------- tree ---------- */

static void test_tree(void)
{
    section("tree");

    const char* root = at("t");
    expect(mkdir(root, 0700) == 0, "setup tree root");
    const char* files[] = { "Business/b.net", "Business/a.com", "Email/zzz.com", "Email/zzzze.com",
                            "France/mobile/phone", "France/bank", "zebra", "Apple" };
    char rootbuf[PATH_MAX];
    snprintf(rootbuf, sizeof rootbuf, "%s", root);
    for (size_t i = 0; i < sizeof files / sizeof files[0]; i++) {
        char path[PATH_MAX];
        join_path(path, rootbuf, files[i]);
        mkdir_parents(rootbuf, files[i]);
        write_plain(path, "x");
    }
    char hidden[PATH_MAX];
    join_path(hidden, rootbuf, ".head");
    write_plain(hidden, "x");

    FILE* f = tmpfile();
    expect(f != NULL && tree_print(f, rootbuf, "passman", TREE_COLOR_OFF) == TREE_OK, "tree_print succeeds");

    char got[2048] = {0};
    rewind(f);
    const size_t n = fread(got, 1, sizeof got - 1, f);
    got[n] = '\0';
    fclose(f);

    const char* want =
        "passman\n"
        "├── Business\n"
        "│   ├── a.com\n"
        "│   └── b.net\n"
        "├── Email\n"
        "│   ├── zzz.com\n"     /* '.' sorts before letters */
        "│   └── zzzze.com\n"
        "├── France\n"
        "│   ├── mobile\n"
        "│   │   └── phone\n"
        "│   └── bank\n"
        "├── Apple\n"
        "└── zebra\n";
    expect(strcmp(got, want) == 0, "tree output matches (folders first, A-Z, hidden skipped)");
    if (strcmp(got, want) != 0) {
        fprintf(stderr, "--- got ---\n%s--- want ---\n%s", got, want);
    }

    char empty[PATH_MAX];
    join_path(empty, rootbuf, "Empty");
    f = tmpfile();
    mkdir(empty, 0700);
    expect(f != NULL && tree_print(f, empty, "Empty", TREE_COLOR_OFF) == TREE_OK, "empty folder prints");
    rewind(f);
    const size_t m = fread(got, 1, sizeof got - 1, f);
    got[m] = '\0';
    fclose(f);
    expect(strcmp(got, "Empty\n") == 0, "empty folder prints only its title");
}

int main(int argc, char* argv[])
{
    if (argc != 2) {
        fprintf(stderr, "usage: unit <scratch-dir>\n");
        return 2;
    }
    if (sodium_init() < 0) {
        return 2;
    }
    umask(077);

    snprintf(tmp, sizeof tmp, "%s/unit-XXXXXX", argv[1]);
    if (mkdtemp(tmp) == NULL) {
        perror("mkdtemp");
        return 2;
    }

    test_cli();
    test_fileio();
    test_vault_header();
    test_entries();
    test_tree();

    printf("unit: %d passed, %d failed\n", passed, failed);
    return failed == 0 ? 0 : 1;
}
