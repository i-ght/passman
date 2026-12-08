# passman

A small command-line password manager in C. Each password is one encrypted file;
folders are plain directories.

```
$ passman
Checking vault: OK
passman
├── Email
│   ├── donenfeld.com
│   └── zx2c4.com
└── bank
```

## Build

Needs gcc and libsodium (`apt install libsodium-dev`).

```
./build.sh          # -> bin/passman
tests/run.sh        # build, then run all tests
```

## Usage

```
passman                list all entries
passman ls [folder]    list entries, optionally only those in folder
passman add <name>     store a new password
passman get <name>     print a password
passman mod <name>     replace a password
passman del <name>     delete a password
```

`<name>` may contain folders: `email/a@gmail.com` is the entry `a@gmail.com` in the
folder `email`. Passwords are always typed at a prompt (echo off), never given as
arguments, because arguments show up in `ps` and shell history.

The vault is `~/.passman`, or `$PASSMAN_DIR` if set. To delete it: `rm -rf` it.

## Examples

Create the vault and the first entry. The first `add` creates the vault and sets the
master password:

```
$ passman add email/a@gmail.com
New master password:
Confirm master password:
Creating vault: OK
Checking vault: OK
Unlocking vault: OK
New password for email/a@gmail.com:
Confirm password for email/a@gmail.com:
Saving password: OK
```

Read it back. Only the password goes to stdout, so it can be piped:

```
$ passman get email/a@gmail.com
Checking vault: OK
Master password:
Unlocking vault: OK
hello_world

$ passman get email/a@gmail.com | xclip -selection clipboard
```

Change it, list a folder, delete it:

```
$ passman mod email/a@gmail.com
$ passman ls email
$ passman del email/a@gmail.com
...
Delete email/a@gmail.com? Type 'yes': yes
Deleting password: OK
```

Use a throwaway vault, e.g. to try things out:

```
$ PASSMAN_DIR=./scratch-vault passman add test
```

Mistakes are caught before the master password is asked for:

```
$ passman add bank/pin             # bank is already a password
Checking vault: ERROR
passman: bank/pin: a folder in this name is already a password entry
```

Exit codes: `0` success, `1` error, `2` bad arguments.
Set `NO_COLOR` to turn colour off.

## How it works

```
~/.passman/              0700
├── .head                0600  salt (16) | nonce (24) | MAC (16) | encrypted canary (14)
├── bank                 0600  nonce (24) | encrypted password | tag (16)
└── email/               0700
    └── a@gmail.com      0600
```

- **Master password to key:** Argon2id (libsodium "moderate": about 0.7 s and
  256 MiB per unlock) with the salt from `.head`.
- **Password check:** `.head` holds a fixed text encrypted with the key. If it doesn't
  decrypt, the password is wrong.
- **Entries:** XChaCha20-Poly1305 with a random nonce per write. The entry name is
  authenticated, so a file copied or renamed to another name won't decrypt.
- **Writes are atomic:** temp file, fsync, rename, fsync folder. A crash leaves either
  the old file or the new one.
- **The vault is checked before every use:** the folder must be owned by you with no
  group/other access, and `.head` must be exactly 70 bytes. A missing `.head` is never
  regenerated, since that would orphan every entry.
- **Memory:** the password and key are locked in memory (`sodium_mlock`, so not
  swapped) and wiped after use. Prompts read `/dev/tty` byte by byte. Ctrl-C at a
  prompt restores echo.

**Not hidden:** entry and folder names are plain filenames, so anyone who can read the
folder sees which sites you have accounts for. That is why `ls` needs no password.

## Code

```
src/code.c       main: parse, check vault, prompt, unlock, run
src/cli.c        argv -> struct Command, name rules, usage text
src/commands.c   precheck and one function per command
src/vault.c      file format and crypto: header, unlock, entries
src/input.c      the prompts passman shows
src/prompt.c     terminal reading: echo off, signals
src/fileio.c     careful filesystem helpers (atomic write, no symlink following)
src/tree.c       the tree printer
src/status.c     "Step: OK" lines, panic()
```

Every public function is documented in its header in `include/`. Functions return an
enum, not a bool, and each enum has a `*_str()` for its error message. Code that can't
recover calls `panic()`, which prints the reason and exits 1.

## Tests

```
tests/run.sh                  # everything (~20 s, mostly Argon2)
tests/run.sh listing mod      # only these end-to-end tests
```

- `tests/unit.c` covers argument parsing, file helpers, entry crypto and tree output.
- `tests/integration.py` drives the real binary through a pseudo-terminal. It types at
  the prompts and checks output, exit codes, permissions and terminal echo.

Every test uses its own vault under `tests/tmp/` via `PASSMAN_DIR`, with `HOME`
pointing at an empty folder there too, so `~/.passman` is never touched.
