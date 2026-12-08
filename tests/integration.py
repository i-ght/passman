#!/usr/bin/env python3
"""End-to-end tests: run bin/passman in a pseudo-terminal and answer its prompts.

Every test gets a fresh vault via PASSMAN_DIR, and HOME points at an empty
scratch folder, so the real ~/.passman is never touched.
"""
import os, pty, select, shutil, signal, stat, sys, tempfile, termios, time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
EXE = os.path.join(ROOT, "bin", "passman")
SCRATCH = os.path.join(ROOT, "tests", "tmp")
MPW = "master-pw"

passed = failed = 0


class Result:
    def __init__(self, rc, tty, out):
        self.rc, self.tty, self.out = rc, tty, out


def run(env, args, answers=(), timeout=20, interrupt=None):
    """Runs passman. answers are typed, in order, at each password/confirm prompt.
    interrupt: signal number to send at the first prompt instead of answering."""
    answers = list(answers)
    r, w = os.pipe()
    pid, fd = pty.fork()
    if pid == 0:
        os.dup2(w, 1)
        os.execve(EXE, [EXE] + args, env)
    os.close(w)

    tty, seen, deadline = b"", 0, time.time() + timeout
    echo_seen = None
    while time.time() < deadline:
        ready, _, _ = select.select([fd], [], [], 0.05)
        if ready:
            try:
                data = os.read(fd, 4096)
            except OSError:
                break
            if not data:
                break
            tty += data
        last = tty[seen:].split(b"\n")[-1]
        at_prompt = last.endswith(b": ") and (b"assword" in last or b"Type '" in last)
        if at_prompt and interrupt is not None:
            time.sleep(0.1)
            echo_seen = bool(termios.tcgetattr(fd)[3] & termios.ECHO)
            os.kill(pid, interrupt)
            interrupt, seen = None, len(tty)
        elif at_prompt and answers:
            time.sleep(0.05)
            os.write(fd, answers.pop(0).encode() + b"\n")
            seen = len(tty)
    else:
        os.kill(pid, signal.SIGKILL)
        tty += b"<<TIMEOUT>>"

    echo_after = None
    try:
        echo_after = bool(termios.tcgetattr(fd)[3] & termios.ECHO)
    except termios.error:
        pass
    out = b""
    while chunk := os.read(r, 4096):
        out += chunk
    os.close(r)
    _, status = os.waitpid(pid, 0)
    try:
        os.close(fd)
    except OSError:
        pass
    res = Result(os.waitstatus_to_exitcode(status), tty.decode(errors="replace").replace("\r\n", "\n"),
                 out.decode(errors="replace"))
    res.echo_seen, res.echo_after = echo_seen, echo_after
    return res


def expect(ok, what, res=None):
    global passed, failed
    if ok:
        passed += 1
        return
    failed += 1
    print(f"  FAIL: {what}")
    if res is not None:
        print(f"    rc={res.rc}\n    tty={res.tty!r}\n    stdout={res.out!r}")


class Env:
    """A fresh vault location plus an empty fake HOME."""
    def __init__(self):
        self.dir = tempfile.mkdtemp(prefix="it-", dir=SCRATCH)
        self.vault = os.path.join(self.dir, "vault")
        self.home = os.path.join(self.dir, "home")
        os.mkdir(self.home)
        self.env = {"PATH": "/usr/bin:/bin", "HOME": self.home, "PASSMAN_DIR": self.vault, "NO_COLOR": "1"}

    def __call__(self, *args, answers=(), **kw):
        return run(self.env, list(args), answers, **kw)

    def add(self, name, secret):
        first = not os.path.exists(self.vault)
        answers = [MPW, MPW, secret, secret] if first else [MPW, secret, secret]
        return self("add", name, answers=answers)

    def close(self):
        home_vault = os.path.join(self.home, ".passman")
        expect(not os.path.exists(home_vault), "HOME vault never created (PASSMAN_DIR respected)")
        shutil.rmtree(self.dir)


TESTS = []


def test(fn):
    TESTS.append(fn)
    return fn


@test
def no_vault(e):
    r = e()
    expect(r.rc == 1 and "no vault yet" in r.tty, "ls with no vault fails", r)
    r = e("get", "x")
    expect(r.rc == 1 and "no vault yet" in r.tty, "get with no vault fails", r)
    expect(not os.path.exists(e.vault), "failed command does not create a vault")


@test
def create_and_get(e):
    r = e.add("email/gmail", "s3cret")
    expect(r.rc == 0 and "Creating vault: OK" in r.tty and "Saving password: OK" in r.tty, "add creates vault", r)
    expect(stat.S_IMODE(os.stat(e.vault).st_mode) == 0o700, "vault is 0700")
    for dirpath, dirs, files in os.walk(e.vault):
        for d in dirs:
            expect(stat.S_IMODE(os.stat(os.path.join(dirpath, d)).st_mode) == 0o700, f"folder {d} is 0700")
        for f in files:
            expect(stat.S_IMODE(os.stat(os.path.join(dirpath, f)).st_mode) == 0o600, f"file {f} is 0600")

    r = e("get", "email/gmail", answers=[MPW])
    expect(r.rc == 0 and r.out == "s3cret\n", "get prints only the password on stdout", r)
    expect("s3cret" not in r.tty, "password not echoed to the terminal", r)


@test
def wrong_password(e):
    e.add("x", "a")
    r = e("get", "x", answers=["nope"])
    expect(r.rc == 1 and "wrong master password" in r.tty and r.out == "", "wrong master password", r)


@test
def mismatched_confirmation(e):
    r = e("add", "x", answers=["one", "two"])
    expect(r.rc == 1 and "passwords do not match" in r.tty, "master confirmation mismatch", r)
    expect(not os.path.exists(e.vault), "no vault after mismatch")


@test
def add_existing_fails_early(e):
    e.add("x", "a")
    r = e("add", "x")
    expect(r.rc == 1 and "already exists" in r.tty and "Master password" not in r.tty,
           "add existing fails before asking for the password", r)


@test
def missing_entry_fails_early(e):
    e.add("x", "a")
    for cmd in ("get", "mod", "del"):
        r = e(cmd, "nope")
        expect(r.rc == 1 and "no such entry" in r.tty and "Master password" not in r.tty, f"{cmd} missing entry", r)


@test
def parent_is_file(e):
    e.add("bank", "a")
    r = e("add", "bank/x")
    expect(r.rc == 1 and "already a password entry" in r.tty and "Master password" not in r.tty,
           "file used as folder fails early", r)


@test
def mod(e):
    e.add("bank", "old")
    r = e("mod", "bank", answers=[MPW, "new", "new"])
    expect(r.rc == 0 and "Replacing password: OK" in r.tty, "mod", r)
    r = e("get", "bank", answers=[MPW])
    expect(r.out == "new\n", "mod changed the password", r)


@test
def delete(e):
    e.add("email/gmail", "a")
    e.add("top", "b")
    r = e("del", "email/gmail", answers=[MPW, "no"])
    expect(r.rc == 1 and "cancelled" in r.tty, "del cancelled", r)
    expect(os.path.exists(os.path.join(e.vault, "email", "gmail")), "entry kept after cancel")
    r = e("del", "email/gmail", answers=[MPW, "yes"])
    expect(r.rc == 0 and "Deleting password: OK" in r.tty, "del confirmed", r)
    expect(not os.path.exists(os.path.join(e.vault, "email")), "empty folder removed")


@test
def listing(e):
    for name in ["Business/b.net", "Business/a.com", "Email/zzz.com", "France/mobile/phone", "France/bank", "zebra"]:
        e.add(name, "x")
    r = e()
    want = ("passman\n"
            "├── Business\n"
            "│   ├── a.com\n"
            "│   └── b.net\n"
            "├── Email\n"
            "│   └── zzz.com\n"
            "├── France\n"
            "│   ├── mobile\n"
            "│   │   └── phone\n"
            "│   └── bank\n"
            "└── zebra\n")
    expect(r.rc == 0 and r.out == want, "no command lists the tree", r)
    expect("Master password" not in r.tty, "ls needs no master password", r)
    r = e("ls", "France")
    expect(r.rc == 0 and r.out.startswith("France\n├── mobile"), "ls folder", r)
    r = e("ls", "Nope")
    expect(r.rc == 1 and "no such folder" in r.tty, "ls missing folder", r)
    r = e("ls", "zebra")
    expect(r.rc == 1 and "not a folder" in r.tty, "ls on a password", r)


@test
def bad_arguments(e):
    for args in (["get", "../x"], ["get", ".head"], ["get", "a//b"], ["frob"], ["add"], ["add", "a", "pw"]):
        r = e(*args)
        expect(r.rc == 2 and "usage:" in r.tty, f"bad args {args} exit 2 with usage", r)
    r = e("vault-delete")
    expect(r.rc == 2 and "unknown command" in r.tty, "vault-delete is gone", r)
    r = e("--help")
    expect(r.rc == 0 and "usage:" in r.out, "--help", r)


@test
def loose_permissions_refused(e):
    e.add("x", "a")
    os.chmod(e.vault, 0o750)
    r = e("get", "x")
    expect(r.rc == 1 and "group or others" in r.tty and "Master password" not in r.tty, "0750 vault refused", r)


@test
def damaged_header(e):
    e.add("x", "a")
    head = os.path.join(e.vault, ".head")
    with open(head, "r+b") as f:
        f.truncate(69)
    r = e("get", "x")
    expect(r.rc == 1 and "wrong size" in r.tty and "Master password" not in r.tty, "short header refused", r)
    os.remove(head)
    r = e("get", "x")
    expect(r.rc == 1 and "missing" in r.tty, "missing header refused", r)
    expect(not os.path.exists(head), "missing header is never regenerated")


@test
def moved_entry_fails(e):
    e.add("bank", "a")
    shutil.copy(os.path.join(e.vault, "bank"), os.path.join(e.vault, "stolen"))
    r = e("get", "stolen", answers=[MPW])
    expect(r.rc == 1 and "could not decrypt" in r.tty and r.out == "", "entry copied to another name fails", r)


@test
def ctrl_c_restores_echo(e):
    for sig in (signal.SIGINT, signal.SIGTERM):
        r = e("add", "x", interrupt=sig)
        expect(r.echo_seen is False, f"echo off at prompt ({signal.Signals(sig).name})", r)
        expect(r.echo_after is True, f"echo restored after {signal.Signals(sig).name}", r)
        expect(r.rc == -sig, f"process ended by {signal.Signals(sig).name}", r)


def main():
    if not os.access(EXE, os.X_OK):
        sys.exit(f"{EXE} not built; run ./build.sh")
    os.makedirs(SCRATCH, exist_ok=True)
    only = sys.argv[1:]
    for fn in TESTS:
        if only and fn.__name__ not in only:
            continue
        print(fn.__name__, flush=True)
        e = Env()
        try:
            fn(e)
        finally:
            e.close()
    print(f"integration: {passed} passed, {failed} failed")
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
