#!/usr/bin/env python3
# Copyright 2026 Phinomenon Inc.
# Licensed under the Apache License, Version 2.0; see the LICENSE file.
"""Installs the pre-commit hooks that run the checks before each commit.

  tools/install-hooks.py [--client-repo DIR] [--chromium-src DIR]

The client repository's hook runs build-client.py --check-fast, and its
commit-msg hook runs the message check .claude/tools/check_public_text.py
--message when that file is present. The framework's hook (in the
framework's checkout, tools/framework_base.py, unless --chromium-src says
otherwise) runs .claude/tools/check-framework.py --staged on linux/* and
phi-*-linux/* branches and on the branch the checkout description names (the
framework's own mainline, where the Linux work lives now); on every other
branch it says in one line that the check was skipped, and lets the commit
through. Without that script (a plain clone) no framework hook is installed,
and one line says so. Running this again is safe: an up-to-date hook is left
alone, an older one of ours is updated, and a hook someone else wrote is
never overwritten (the script fails and says so). In an emergency, git commit --no-verify skips the hook;
the commit message must then say why.
"""

import argparse
import os
import shlex
import subprocess
import sys

import framework_base

REPO_DIR = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
MARKER = "# Installed by phibrowser-linux tools/install-hooks.py"
# The framework's checks, in the optional directory .claude/ when present.
FRAMEWORK_CHECK = os.path.join(REPO_DIR, ".claude", "tools",
                               "check-framework.py")

# git runs a pre-commit hook in the top directory of the work tree, so each
# worktree checks itself with its own build-client.py. All worktrees share
# the hook; a branch older than --check-fast is refused, never let through
# unchecked.
CLIENT_HOOK = """\
#!/bin/sh
%s; rerun it to update.
# Skip only in an emergency, with git commit --no-verify, and say why in the
# commit message.
if ! grep -q -e --check-fast build-client.py 2>/dev/null; then
  echo "pre-commit: this checkout's build-client.py has no --check-fast," \\
    "so the commit cannot be checked. Merge the checks into this" \\
    "branch (git merge main, once they are there), or" \\
    "commit with git commit --no-verify and say why in the message." >&2
  exit 1
fi
exec python3 build-client.py --check-fast
""" % MARKER

# git runs it in the top directory of the work tree with the message file
# as its argument. Without the check script every message goes through.
CLIENT_MSG_HOOK = """\
#!/bin/sh
%s; rerun it to update.
guard=.claude/tools/check_public_text.py
if [ ! -f "$guard" ]; then
  exit 0
fi
exec python3 "$guard" --message "$1"
""" % MARKER

# git runs it in the top directory of the framework's work tree; the script
# lives in this repository, so the hook names it by absolute path. %(patterns)s
# and %(names)s are the branch patterns checked and how the skip line names
# them (framework_hook()).
FRAMEWORK_HOOK = """\
#!/bin/sh
%(marker)s; rerun it to update.
# Skip only in an emergency, with git commit --no-verify, and say why in the
# commit message.
# The branches of the Linux work: linux/* (phase 1), phi-<base>-linux/* (the
# redo lines, e.g. phi-r158-linux/m1) and the framework's own branch the
# checkout description names, where the work lives since the lines were
# merged into it.
branch=$(git symbolic-ref --short -q HEAD)
case "$branch" in
  %(patterns)s) ;;
  *)
    echo "pre-commit: framework checks skipped on '${branch:-detached HEAD}':" \\
      "only branches matching %(names)s are checked." >&2
    exit 0 ;;
esac
script=%(script)s
if [ ! -f "$script" ]; then
  echo "pre-commit: $script is missing, so the commit cannot be checked." \\
    "Rerun tools/install-hooks.py from the client's main checkout, or" \\
    "commit with git commit --no-verify and say why in the message." >&2
  exit 1
fi
exec python3 "$script" --staged --src .
"""


def framework_hook():
    """The framework's hook text, for the branches the checkout names."""
    branches = ["linux/*", "phi-*-linux/*"]
    try:
        checkout = framework_base.read_checkout()
    except framework_base.FrameworkBaseError:
        checkout = None
    named = (checkout or {}).get("branch")
    if isinstance(named, str) and named and named not in branches:
        branches.append(named)
    return FRAMEWORK_HOOK % {
        "marker": MARKER,
        "patterns": "|".join(shlex.quote(b) if b == named else b
                             for b in branches),
        "names": " or ".join(branches),
        "script": shlex.quote(FRAMEWORK_CHECK)}


def fail(message):
    sys.exit("install-hooks: " + message)


def install_hook(repo, script, name="pre-commit"):
    """Writes |script| as the hook |name| of the git repository |repo|."""
    result = subprocess.run(
        ["git", "-C", repo, "rev-parse", "--path-format=absolute",
         "--git-path", "hooks/" + name], capture_output=True, text=True)
    if result.returncode != 0:
        fail("%s is not a git repository: %s" % (repo, result.stderr.strip()))
    path = result.stdout.strip()
    if os.path.exists(path):
        with open(path) as f:
            current = f.read()
        if current == script:
            return
        if MARKER not in current:
            fail("%s has a %s hook this script did not write; merge "
                 "it by hand or move it away and rerun" % (path, name))
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w") as f:
        f.write(script)
    os.chmod(path, 0o755)
    print("installed " + path)


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--client-repo", default=REPO_DIR,
                        help="default: this repository")
    parser.add_argument("--chromium-src",
                        help="the framework checkout; default: the "
                        "one tools/framework_base.py names")
    args = parser.parse_args()
    if not os.path.isfile(FRAMEWORK_CHECK):
        install_hook(args.client_repo, CLIENT_HOOK)
        install_hook(args.client_repo, CLIENT_MSG_HOOK, "commit-msg")
        print("install-hooks: no framework hook: this checkout has no "
              "framework check")
        return
    chromium_src = args.chromium_src
    if not chromium_src:
        try:
            chromium_src = framework_base.chromium_src()
        except framework_base.FrameworkBaseError as error:
            fail(str(error))
    install_hook(args.client_repo, CLIENT_HOOK)
    install_hook(args.client_repo, CLIENT_MSG_HOOK, "commit-msg")
    install_hook(chromium_src, framework_hook())


if __name__ == "__main__":
    main()
