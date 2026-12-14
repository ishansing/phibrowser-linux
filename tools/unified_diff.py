# Copyright 2026 Phinomenon Inc.
# Licensed under the Apache License, Version 2.0; see the LICENSE file.
"""Reads the lines a unified diff (git diff -U0) adds and removes.

The one parser of git's diff output for check_ascii.py and check-framework.py.
It expects git's default a/ and b/ prefixes and --no-renames. A path git
C-quotes ("b/a\\"b") is unquoted; the tab git puts after a path holding a
space is dropped. Lines inside a hunk are content even when they look like a
header ("+++ b/x" as an added line "++ b/x").
"""

import collections
import re

# A line of a file: its path, its line number on that side, its text.
Line = collections.namedtuple("Line", "path number text")
Diff = collections.namedtuple("Diff", "added removed")

HUNK = re.compile(r"@@ -(\d+)(?:,\d+)? \+(\d+)(?:,\d+)? @@")
ESCAPES = {b"a": 7, b"b": 8, b"t": 9, b"n": 10, b"v": 11, b"f": 12,
           b"r": 13, b'"': 34, b"\\": 92}


def unquote(name):
    """A path as git wrote it after --- or +++, without its prefix."""
    name = name.rstrip("\t")
    if name.startswith('"') and name.endswith('"'):
        raw = name[1:-1].encode("utf-8", "surrogateescape")
        out, i = bytearray(), 0
        while i < len(raw):
            if raw[i:i + 1] == b"\\":
                if raw[i + 1:i + 2] in ESCAPES:
                    out.append(ESCAPES[raw[i + 1:i + 2]])
                    i += 2
                else:  # Three octal digits: one byte.
                    out.append(int(raw[i + 1:i + 4], 8))
                    i += 4
            else:
                out.append(raw[i])
                i += 1
        name = out.decode("utf-8", "surrogateescape")
    if name == "/dev/null":
        return None
    return name[2:]  # a/ or b/


def parse(diff):
    """Diff(added, removed) of |diff|, each a list of Line in diff order:
    the added lines with their new path and number, the removed ones with
    their old path and number."""
    added, removed = [], []
    old_path = new_path = None
    old_number = new_number = 0
    in_header = False
    for line in diff.split("\n"):
        if line.startswith("diff --git "):
            in_header = True
        elif in_header and line.startswith("--- "):
            old_path = unquote(line[4:])
        elif in_header and line.startswith("+++ "):
            new_path = unquote(line[4:])
        elif line.startswith("@@"):
            in_header = False
            match = HUNK.match(line)
            old_number, new_number = int(match.group(1)), int(match.group(2))
        elif in_header:
            continue
        elif line.startswith("+"):
            added.append(Line(new_path, new_number, line[1:]))
            new_number += 1
        elif line.startswith("-"):
            removed.append(Line(old_path, old_number, line[1:]))
            old_number += 1
    return Diff(added, removed)


def ranges(lines):
    """{path: [(first, count)]}: |lines| as runs of consecutive numbers."""
    result = {}
    for line in lines:
        runs = result.setdefault(line.path, [])
        if runs and runs[-1][0] + runs[-1][1] == line.number:
            runs[-1] = (runs[-1][0], runs[-1][1] + 1)
        else:
            runs.append((line.number, 1))
    return result
