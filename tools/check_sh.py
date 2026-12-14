#!/usr/bin/env python3
# Copyright 2026 Phinomenon Inc.
# Licensed under the Apache License, Version 2.0; see the LICENSE file.
"""The shellcheck step of build-client.py --check.

Runs shellcheck over every tracked *.sh, the launcher template and the
launcher as tools/make_package.py generates it for each channel (that text
is what users run). Quiet and 0 when clean; otherwise the tool's own output
and 1. Run from the checkout: python3 tools/check_sh.py

The tool is the first of: the file named by PHI_SHELLCHECK, shellcheck on
PATH, <checkout>/../tools/bin/shellcheck (the workspace's copy, reached the
same way from a worktree beside the checkout). Finding none is a failure,
not a skipped step.
"""

import os
import shutil
import subprocess
import sys
import tempfile

TOOLS = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, TOOLS)
import make_package  # noqa: E402

VARIABLE = "PHI_SHELLCHECK"
TEMPLATE = os.path.join("tools", "phi-browser.sh.in")


def workspace_copy(repo):
    return os.path.join(os.path.dirname(os.path.abspath(repo)), "tools",
                        "bin", "shellcheck")


def find_shellcheck(repo, env):
    """The tool's path, or None. A variable that is set is the answer even
    when it names nothing: the failure then names it."""
    if env.get(VARIABLE):
        return env[VARIABLE]
    found = shutil.which("shellcheck", path=env.get("PATH", ""))
    if found:
        return found
    copy = workspace_copy(repo)
    if os.path.isfile(copy) and os.access(copy, os.X_OK):
        return copy
    return None


def launcher_texts():
    """The launcher text of every channel, as make_package generates it."""
    return {channel: make_package.launcher_text(channel)
            for channel in sorted(make_package.LAUNCHER_NOTES)}


def shell_files(repo):
    result = subprocess.run(["git", "-C", repo, "ls-files", "-z", "--",
                             "*.sh"], capture_output=True, text=True)
    if result.returncode != 0:
        raise RuntimeError("cannot list the files of %s: %s" %
                           (repo, result.stderr))
    return sorted(f for f in result.stdout.split("\0")
                  if f and os.path.exists(os.path.join(repo, f)))


def run_tool(tool, args, cwd):
    try:
        result = subprocess.run([tool, "--format=gcc"] + args, cwd=cwd,
                                capture_output=True, text=True)
    except OSError as error:
        return 1, "%s: %s\n" % (tool, error)
    return result.returncode, result.stdout + result.stderr


def check(repo, env):
    """Returns (status, output) for |repo|."""
    tool = find_shellcheck(repo, env)
    if not tool:
        return 1, ("no shellcheck found; set %s to it, put it on PATH, or "
                   "place it at %s\n" % (VARIABLE, workspace_copy(repo)))
    if not (os.path.isfile(tool) and os.access(tool, os.X_OK)):
        return 1, "%s is not an executable file (%s)\n" % (tool, VARIABLE)
    outputs = []
    status = 0

    def run(args, cwd, rename=None):
        nonlocal status
        code, output = run_tool(tool, args, cwd)
        if code != 0:
            status = 1
            outputs.append(rename(output) if rename else output)

    files = shell_files(repo)
    if files:
        run(files, repo)
    if os.path.exists(os.path.join(repo, TEMPLATE)):
        run(["-s", "sh", TEMPLATE], repo)
    texts = launcher_texts()
    if texts:
        with tempfile.TemporaryDirectory(prefix="check_sh.") as tmp:
            for channel, text in texts.items():
                path = os.path.join(tmp, channel)
                with open(path, "w") as f:
                    f.write(text)
                run(["-s", "sh", channel], tmp, lambda out, c=channel:
                    out.replace(c + ":", "launcher (%s):" % c))
    return status, "".join(outputs)


def main():
    status, output = check(os.getcwd(), os.environ)
    sys.stdout.write(output)
    return status


if __name__ == "__main__":
    sys.exit(main())
