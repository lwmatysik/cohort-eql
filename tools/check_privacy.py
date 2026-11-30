#!/usr/bin/env python3
"""Keep things out of the repository that shouldn't be in it.

Checks what's being added - lines and files - for:
  - keys and tokens (Anthropic, OpenAI, GitHub, AWS, private keys, "api_key = ...")
  - email addresses (other than noreply ones and those in .privacy-allow)
  - absolute home paths (/home/you/..., /Users/you/..., C:\\Users\\you\\...)
  - files that are private or not ours to publish: game logs, inventory dumps, databases,
    .eqb-test.env, the game's own art and models
and, on your own machine only, for things that identify you without being written down here:
  - your character name (CHARACTER= in .eqb-test.env)
  - your real email address (git's global user.email, when it isn't a noreply one)
  - commits you're about to push whose author or committer email isn't a noreply address

    tools/check_privacy.py --staged          what `git commit` would record (the pre-commit hook)
    tools/check_privacy.py --range A..B      the commits in A..B (the pre-push hook, CI on pull requests)
    tools/check_privacy.py --all             every tracked file as it is now

Exit status 1 when something was found; each finding is printed as file:line: what. A false
alarm can be allowed with a regular expression in .privacy-allow (one per line, matched against
the finding's text).
"""
import argparse
import os
import re
import subprocess
import sys

ROOT = subprocess.run(["git", "rev-parse", "--show-toplevel"], capture_output=True, text=True).stdout.strip() or "."

SECRETS = [
    (re.compile(r"sk-ant-[A-Za-z0-9_\-]{20,}"), "an Anthropic API key"),
    (re.compile(r"\bsk-(?!ant-)(?:proj-)?[A-Za-z0-9_\-]{32,}"), "an OpenAI-style API key"),
    (re.compile(r"\bgh[pousr]_[A-Za-z0-9]{30,}"), "a GitHub token"),
    (re.compile(r"\bAKIA[0-9A-Z]{16}\b"), "an AWS access key"),
    (re.compile(r"-----BEGIN (?:RSA |EC |DSA |OPENSSH |PGP )?PRIVATE KEY"), "a private key"),
    (re.compile(r"(?i)\b(?:api[_-]?key|secret|token|password)\b\s*[:=]\s*['\"][A-Za-z0-9_\-/+=]{16,}['\"]"), "a hard-coded secret"),
]
EMAIL = re.compile(r"[A-Za-z0-9._%+\-]+@[A-Za-z0-9\-]+(?:\.[A-Za-z0-9\-]+)*\.[A-Za-z]{2,}")
OK_EMAIL = re.compile(r"(?i)(?:@users\.noreply\.github\.com|^noreply@|@example\.(?:com|org)$)")
HOME_PATH = re.compile(r"(?:/home/[a-z_][a-z0-9_\-]*/|/Users/[A-Za-z][A-Za-z0-9_\-.]*/|[A-Za-z]:\\\\?Users\\\\?[^\\\s]+\\)")
# Files that are private, or game files that aren't ours to publish.
BAD_FILES = [
    (re.compile(r"(?:^|/)\.eqb-test\.env$"), "your local test settings (.eqb-test.env)"),
    (re.compile(r"(?i)(?:^|/)eqlog_[^/]*\.txt$"), "a game log"),
    (re.compile(r"(?i)-Inventory\.txt$"), "an inventory dump"),
    (re.compile(r"(?i)\.sqlite(?:-wal|-shm|-journal)?$"), "a database (knowledge.sqlite ships with releases, not git)"),
    (re.compile(r"(?i)\.(?:s3d|eqg|wld|ani|mod|ter|lay|prt|zon|lit|pts|mds)$"), "a game data file (Daybreak's)"),
]
SKIP_CONTENT = re.compile(r"(?i)\.(?:wav|png|webp|ico|icns|jpg|jpeg|gif|zip|gz|pdf)$")


def git(*args):
    r = subprocess.run(["git", *args], capture_output=True, text=True, cwd=ROOT)
    return r.stdout


def allowlist():
    path = os.path.join(ROOT, ".privacy-allow")
    if not os.path.exists(path):
        return []
    out = []
    with open(path, encoding="utf-8") as f:
        for line in f:
            line = line.strip()
            if line and not line.startswith("#"):
                out.append(re.compile(line))
    return out


def local_identity():
    """What identifies this player but isn't written in the repo: the character name the tests run
    as, and a real (non-noreply) global git email."""
    words = []
    env = os.path.join(ROOT, ".eqb-test.env")
    if os.path.exists(env):
        with open(env, encoding="utf-8") as f:
            for line in f:
                if line.startswith("CHARACTER="):
                    name = line.split("=", 1)[1].strip()
                    if name:
                        words.append((re.compile(r"\b" + re.escape(name) + r"\b", re.I), "your character's name"))
    email = subprocess.run(["git", "config", "--global", "user.email"], capture_output=True, text=True).stdout.strip()
    if email and not OK_EMAIL.search(email):
        words.append((re.compile(re.escape(email), re.I), "your real email address"))
    return words


def added_lines(diff_args):
    """(file, line number, text) for every line the diff adds."""
    out, path, n = [], None, 0
    for line in git("diff", "--no-color", "--unified=0", "--no-ext-diff", *diff_args).splitlines():
        if line.startswith("+++ "):
            path = line[6:] if line.startswith("+++ b/") else None
        elif line.startswith("@@"):
            m = re.search(r"\+(\d+)", line)
            n = int(m.group(1)) if m else 0
        elif line.startswith("+") and path:
            out.append((path, n, line[1:]))
            n += 1
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    g = ap.add_mutually_exclusive_group(required=True)
    g.add_argument("--staged", action="store_true")
    g.add_argument("--range")
    g.add_argument("--all", action="store_true")
    ap.add_argument("--no-local", action="store_true", help="skip the checks that read your own config (CI)")
    a = ap.parse_args()

    if a.staged:
        files = git("diff", "--cached", "--name-only", "--diff-filter=ACMR").split("\n")
        lines = added_lines(["--cached"])
    elif a.range:
        files = git("diff", "--name-only", "--diff-filter=ACMR", a.range).split("\n")
        lines = added_lines([a.range])
    else:
        files = git("ls-files").split("\n")
        lines = []
        for f in files:
            p = os.path.join(ROOT, f)
            if f and os.path.isfile(p) and not SKIP_CONTENT.search(f):
                try:
                    with open(p, encoding="utf-8", errors="ignore") as fh:
                        for i, t in enumerate(fh, 1):
                            lines.append((f, i, t.rstrip("\n")))
                except OSError as e:
                    print(f"privacy check: couldn't read {f}: {e}", file=sys.stderr)
    files = [f for f in files if f]

    allow = allowlist()
    personal = [] if a.no_local else local_identity()
    findings = []

    def report(where, what, text):
        if any(rx.search(text) for rx in allow):
            return
        findings.append(f"{where}: {what}")

    for f in files:
        for rx, what in BAD_FILES:
            if rx.search(f):
                report(f, what, f)
    for f, n, text in lines:
        if SKIP_CONTENT.search(f) or f == "tools/check_privacy.py":
            continue
        where = f"{f}:{n}"
        for rx, what in SECRETS:
            if rx.search(text):
                report(where, what, text)
        for m in EMAIL.finditer(text):
            if not OK_EMAIL.search(m.group(0)):
                # Named on your own machine; in CI (a public log) just where it is.
                report(where, "an email address" if a.no_local else f"an email address ({m.group(0)})", m.group(0))
        if HOME_PATH.search(text):
            report(where, "an absolute home path", text)
        for rx, what in personal:
            if rx.search(text):
                report(where, what, text)

    # The commits themselves: who they say wrote them.
    if a.range and not a.no_local:
        # A range from the empty tree (a first push) means every commit up to its end.
        base, _, head = a.range.partition("..")
        empty = git("hash-object", "-t", "tree", "/dev/null").strip()
        for line in git("log", "--format=%h %ae %ce", *([head] if base == empty else [a.range])).splitlines():
            sha, ae, ce = line.split(" ", 2)
            for e in {ae, ce}:
                if not OK_EMAIL.search(e):
                    report(f"commit {sha}", f"author/committer email {e} isn't a noreply address "
                                            "(git config user.email <id>+<user>@users.noreply.github.com)", e)

    if findings:
        print("Privacy check: these shouldn't go into the repository:", file=sys.stderr)
        for x in findings:
            print("  " + x, file=sys.stderr)
        print("Fix them, or (for a false alarm) add a pattern to .privacy-allow.", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
