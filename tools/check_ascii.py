#!/usr/bin/env python3
# Copyright 2026 Phinomenon Inc.
# Licensed under the Apache License, Version 2.0; see the LICENSE file.
"""Fails when text that should be ASCII is not.

  check_ascii.py client [--repo DIR]
  check_ascii.py framework [--lock FRAMEWORK_LOCK] [--cached]

client: every text file git tracks in the client repository, except under
node_modules/, dist/ and phi-browser-skill/ (third-party, generated,
copied) and lock files.

framework: only the lines the framework's Linux work added on top of its base
(framework_base.py), so text upstream already had is not ours to fix. Compares
the base with HEAD, or with the index under --cached (for a pre-commit hook).

Prints one line per character, path:line:column, then how to fix them, and
exits 1 when there is any; prints nothing and exits 0 otherwise.
"""

import argparse
import collections
import os
import re
import subprocess
import sys
import unicodedata

import framework_base
import unified_diff

REPO_DIR = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

# Third-party or generated: directories anywhere in a path, file names.
# phi-browser-skill is the Windows client's skill, copied as it is (the
# non-ASCII text stays; tools/phi-browser-skill/LINUX-CHANGES.md).
SKIPPED_DIRS = {"node_modules", "dist", "phi-browser-skill"}
SKIPPED_FILES = {"package-lock.json"}

Finding = collections.namedtuple("Finding", "path line column char")


def non_ascii(path, line_number, text):
    """Yields a Finding for each non-ASCII character of one line of text."""
    for column, char in enumerate(text, 1):
        if ord(char) > 0x7F:
            yield Finding(path, line_number, column, char)


def skipped(path):
    parts = path.split("/")
    return parts[-1] in SKIPPED_FILES or not SKIPPED_DIRS.isdisjoint(parts[:-1])


def check_client(repo):
    """Returns the Findings in the text files git tracks in repo."""
    paths = subprocess.run(["git", "-C", repo, "ls-files", "-z"],
                           check=True, capture_output=True,
                           text=True).stdout.split("\0")
    findings = []
    for path in paths:
        # A submodule is another repository with its own checks.
        if not path or skipped(path) or os.path.isdir(os.path.join(repo,
                                                                   path)):
            continue
        try:
            with open(os.path.join(repo, path), "rb") as f:
                data = f.read()
        except FileNotFoundError:  # Deleted, not yet staged.
            continue
        if b"\0" in data[:8000]:  # Binary, by git's own test.
            continue
        text = data.decode("utf-8", errors="surrogateescape")
        for number, line in enumerate(text.split("\n"), 1):
            findings.extend(non_ascii(path, number, line))
    return findings


# What a comment line starts with, for comparing text that was rewrapped.
# ASCII spacing only: a non-breaking space is text this check must see.
COMMENT_LEAD = re.compile(r"^[ \t]*(?://+|#+|\*+|/\*+)?[ \t]*")
SPACING = re.compile(r"[ \t\r\f\v]+")

# The diff the framework mode reads; check-framework.py runs the same with its
# sides.
DIFF_ARGS = ["-c", "core.quotePath=false", "diff", "-U0", "--no-color",
             "--no-ext-diff", "--no-renames", "--src-prefix=a/",
             "--dst-prefix=b/"]


def words(line):
    """line without its indentation, comment marker or spacing differences."""
    return SPACING.sub(" ", COMMENT_LEAD.sub("", line)).strip(" ")


def check_diff(diff):
    """Returns the Findings on the lines |diff| (git diff DIFF_ARGS) adds.

    A line whose text was already among the diff's removed lines is moved,
    not added: changes re-indent upstream lines under a guard, rewrap a
    comment or carry lines to another file. Its words must appear, whole and
    in order, in the removed text of the whole diff, any file (indentation,
    comment markers, ASCII spacing and line breaks aside).
    """
    parsed = unified_diff.parse(diff)
    # Spaces around both sides, so that only whole words match.
    removed_text = " %s " % " ".join(words(line.text)
                                     for line in parsed.removed)
    findings = []
    for path, number, line in parsed.added:
        found = list(non_ascii(path, number, line))
        if found and " %s " % words(line) not in removed_text:
            findings.extend(found)
    return findings


def check_framework(src, base, cached=False):
    """Returns the Findings on the lines added since base in the framework at
    src (check_diff()). The new side is HEAD, or the index when cached is true.
    """
    diff = subprocess.run(
        ["git", "-C", src] + DIFF_ARGS
        + (["--cached", base] if cached else [base, "HEAD"]),
        check=True, capture_output=True).stdout.decode(
            "utf-8", errors="surrogateescape")
    return check_diff(diff)


def describe(finding):
    code = ord(finding.char)
    if 0xDC80 <= code <= 0xDCFF:  # A byte that is not UTF-8.
        what = "byte 0x%02X (not UTF-8)" % (code - 0xDC00)
    else:
        what = "U+%04X %s" % (code, unicodedata.name(finding.char, ""))
    return "%s:%d:%d: non-ASCII character %s" % (
        finding.path, finding.line, finding.column, what.strip())


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    modes = parser.add_subparsers(dest="mode", required=True)
    client = modes.add_parser("client", help="tracked text files")
    client.add_argument("--repo", default=REPO_DIR)
    framework = modes.add_parser(
        "framework", help="lines added since the framework's base")
    framework.add_argument("--lock", default=framework_base.LOCK)
    framework.add_argument("--cached", action="store_true",
                           help="compare the base with the index, not HEAD")
    args = parser.parse_args()

    if args.mode == "client":
        findings = check_client(args.repo)
    else:
        try:
            src, base = framework_base.merge_base(args.lock)
        except framework_base.FrameworkBaseError as error:
            sys.exit("check_ascii: %s" % error)
        findings = check_framework(src, base, args.cached)
    for finding in findings:
        print(describe(finding))
    if findings:
        sys.exit("check_ascii: %d non-ASCII characters; replace each with "
                 "ASCII (e.g. -- for a dash, ' for a curly quote, \\uXXXX "
                 "in a string)" % len(findings))


if __name__ == "__main__":
    main()
