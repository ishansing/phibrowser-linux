# Copyright 2026 Phinomenon Inc.
# Licensed under the Apache License, Version 2.0; see the LICENSE file.
"""The build number of a package build: the commit count of the client's
checkout, worked out here once. build-client.py --stamp-build
compiles it into the library; make_package.py writes it to the package's BUILD
file and refuses a library stamped with another number.

The library carries `PHI-CLIENT-BUILD=<N>` (client/build_marker.cc), so the
number can be read without starting the browser.
"""

import re
import subprocess

DEFINE = "PHI_CLIENT_BUILD_NUMBER"
MARKER_PREFIX = b"PHI-CLIENT-BUILD="
_DIGITS = re.compile(r"^(0|[1-9][0-9]*)$")


def check_number(number):
    """|number| if it is decimal digits only, else exits."""
    if not _DIGITS.match(number):
        raise SystemExit("build_number: %r is not a build number" % number)
    return number


def _git(repo, *args):
    try:
        done = subprocess.run(["git", "-C", repo] + list(args),
                              capture_output=True, text=True)
    except OSError as error:
        raise SystemExit("build_number: cannot run git: %s" % error)
    if done.returncode:
        raise SystemExit(
            "build_number: cannot work out the build number of %s: %s" % (
                repo, done.stderr.strip() or "git failed"))
    return done.stdout.strip()


def commit_count(repo):
    """`git rev-list --count HEAD` of |repo| as a string. Exits with a
    message when |repo| is no repository, has no commit, or is a shallow
    checkout (its count would be too small)."""
    if _git(repo, "rev-parse", "--is-shallow-repository") == "true":
        raise SystemExit("build_number: %s is a shallow checkout: its "
                         "commit count is not the build number" % repo)
    return check_number(_git(repo, "rev-list", "--count", "HEAD"))


def library_build(binary):
    """The number the marker in |binary| names, or None when there is no
    marker, the markers disagree, or the text is not a number."""
    with open(binary, "rb") as f:
        data = f.read()
    found = set()
    start = 0
    while True:
        at = data.find(MARKER_PREFIX, start)
        if at < 0:
            break
        begin = at + len(MARKER_PREFIX)
        end = data.find(b"\0", begin)
        found.add(data[begin:end if end >= 0 else len(data)])
        start = begin
    if len(found) != 1:
        return None
    text = found.pop().decode("ascii", "replace")
    return text if _DIGITS.match(text) else None
