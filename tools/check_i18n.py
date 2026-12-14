#!/usr/bin/env python3
# Copyright 2026 Phinomenon Inc.
# Licensed under the Apache License, Version 2.0; see the LICENSE file.
"""Fails when the text catalogs break the rules of i18n/README.md.

  check_i18n.py [--repo DIR]

Reads the English catalogs i18n/en/<area>.json and their notes
i18n/notes/<area>.json, and the files that may use a key (CLIENT_USES, the
client's C++, for client.json; PAGE_USES, the pages, for every other one).
Refuses: a catalog that is not a flat JSON object of strings or is not
ASCII; a key not of the form word.word[.word...] or found in two catalogs
(client.json and one page catalog may hold the same key, with the same text:
the client's dialog and a page show the same Mac sentence); a
text whose placeholders are not {0}, {1}, ... without a gap, or that holds a
Mac format (%@, %d, %lld, %1$@) or other text in braces; a .one without its
.other or the other way round; a key no file of its uses holds as a string
literal (a plural pair by its base); a note for a key its catalog lacks; a
string literal given as the key of i18n::T, i18n::Tf or i18n::Tn in a file
under client/ (tests included) that client.json lacks (for Tn: either form);
a file under ui/src/ that imports client.json.

Prints one line per problem, file and key first, then how to fix them, and
exits 1 when there is any; prints nothing and exits 0 otherwise.
"""

import argparse
import collections
import json
import os
import re
import sys

REPO_DIR = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

CATALOGS = "i18n/en"
NOTES = "i18n/notes"

# Where a key may be used: (directory under the repository, file names that
# count, directories left out). A key is used when one of these files holds
# it as a string literal. Test files do not count: a key only a test reads is
# shown nowhere.
Use = collections.namedtuple("Use", "root names skip")
PAGE_USES = [
    Use("ui/src", re.compile(r"^(?!.*\.test\.tsx?$).*\.tsx?$"),
        {"node_modules"}),
]
# The client's texts: client.json, used by the C++ under client/ (not by a
# page: a page imports its own area's catalog).
CLIENT_CATALOG = CATALOGS + "/client.json"
CLIENT_USES = [
    Use("client", re.compile(r"^(?!.*_unittest\.cc$).*\.(cc|h)$"), {"test"}),
]

# A string literal given directly as the key of the client's lookup
# (client/i18n.h); every file under client/ is read, tests included.
CLIENT_CALL = re.compile(r'\bi18n::(Tf|Tn|T)\(\s*"([^"\\]*)"')
CLIENT_CODE = re.compile(r"\.(cc|h)$")
# A page's file, and its import of the client's catalog (of any language).
PAGE_CODE = re.compile(r"\.(tsx?|jsx?|mjs)$")
CLIENT_IMPORT = re.compile(
    r"""['"`][^'"`]*\b(i18n/[^'"`/]+/client\.json)['"`]""")

KEY = re.compile(r"^[A-Za-z][A-Za-z0-9]*(\.[A-Za-z][A-Za-z0-9]*)+$")
# Anything in braces; only {0}, {1}, ... (ASCII digits) is a position.
PLACEHOLDER = re.compile(r"\{([^{}]*)\}")
POSITION = re.compile(r"^[0-9]+$")
MAC_FORMAT = re.compile(r"%(\d+\$)?(@|lld|ld|d)")
PLURAL = re.compile(r"^(.+)\.(one|other)$")


class Pairs(list):
    """A JSON object's (key, value) pairs in file order."""


def read_object(repo, path, problems):
    """The entries of the flat JSON object of strings at |path|, as a dict, or
    None when it cannot be read as one; appends what is wrong to |problems|.
    """
    with open(os.path.join(repo, path), "rb") as f:
        data = f.read()
    for number, line in enumerate(data.split(b"\n"), 1):
        text = line.decode("utf-8", errors="surrogateescape")
        for column, char in enumerate(text, 1):
            code = ord(char)
            if 0xDC80 <= code <= 0xDCFF:
                problems.append("%s:%d:%d: byte 0x%02X (not UTF-8)" % (
                    path, number, column, code - 0xDC00))
            elif code > 0x7F:
                problems.append(
                    "%s:%d:%d: non-ASCII character U+%04X (write it as "
                    "\\u%04x)" % (path, number, column, code, code))
    try:
        # Each object as its list of pairs, so that a key twice is seen.
        value = json.loads(data.decode("utf-8", errors="replace"),
                           object_pairs_hook=Pairs)
    except ValueError as error:
        problems.append("%s: not JSON (%s)" % (path, error))
        return None
    if not isinstance(value, Pairs):
        problems.append("%s: not a JSON object of key -> text" % path)
        return None
    entries = {}
    for key, text in value:
        if key in entries:
            problems.append("%s: %s: twice in the file" % (path, key))
        if not isinstance(text, str):
            problems.append("%s: %s: not a string" % (path, key))
            continue
        entries[key] = text
    return entries


def check_text(path, key, text, problems):
    mac = MAC_FORMAT.search(text)
    if mac:
        problems.append("%s: %s: Mac format %r; write {0}, {1}, ..."
                        % (path, key, mac.group(0)))
    positions = set()
    for name in PLACEHOLDER.findall(text):
        if POSITION.match(name):
            positions.add(int(name))
        else:
            problems.append("%s: %s: placeholder {%s} is not positional; "
                            "write {0}, {1}, ..." % (path, key, name))
    if positions and positions != set(range(max(positions) + 1)):
        problems.append("%s: %s: placeholders %s are not {0}, {1}, ... "
                        "without a gap" % (path, key, ", ".join(
                            "{%d}" % n for n in sorted(positions))))


def files_of(repo, root, names, skip=()):
    """(path relative to |repo|, text) of each file under |root| whose name
    matches |names|, outside the directories named in |skip|."""
    for directory, dirs, files in os.walk(os.path.join(repo, root)):
        dirs[:] = sorted(d for d in dirs if d not in skip)
        for name in sorted(files):
            if not names.search(name):
                continue
            path = os.path.join(directory, name)
            with open(path, encoding="utf-8", errors="replace") as f:
                yield os.path.relpath(path, repo), f.read()


def used_literals(repo, uses):
    """Every string literal of the files of |uses|."""
    literal = re.compile(r"""(['"`])([A-Za-z0-9.]+)\1""")
    found = set()
    for use in uses:
        for _, text in files_of(repo, use.root, use.names, use.skip):
            found.update(m.group(2) for m in literal.finditer(text))
    return found


def check_client_calls(repo, keys, problems):
    """A literal key of i18n::T / Tf / Tn under client/ that |keys| (the
    client catalog's) lacks; for Tn the base, whose two forms must exist."""
    for path, text in files_of(repo, "client", CLIENT_CODE):
        for match in CLIENT_CALL.finditer(text):
            name, key = match.groups()
            wanted = [key + ".one", key + ".other"] if name == "Tn" else [key]
            missing = [k for k in wanted if k not in keys]
            if missing:
                line = text.count("\n", 0, match.start()) + 1
                problems.append('%s:%d: i18n::%s("%s"): no such key in %s: %s'
                                % (path, line, name, key, CLIENT_CATALOG,
                                   ", ".join(missing)))


OLD_HEADER = "client/ui_strings.h"
OLD_INCLUDE = re.compile(r'#\s*include\s*["<][^">]*ui_strings\.h[">]')
OLD_CONSTANTS = re.compile(r"\bui_strings::")


def check_old_header(repo, problems):
    """The header the client's texts were written in, its include and
    its constants: all gone, and not to come back (a text is a key)."""
    if os.path.exists(os.path.join(repo, OLD_HEADER)):
        problems.append("%s: the client's texts are keys of %s now; remove "
                        "this header" % (OLD_HEADER, CLIENT_CATALOG))
    for path, text in files_of(repo, "client", CLIENT_CODE):
        for pattern, what in ((OLD_INCLUDE, "includes ui_strings.h"),
                              (OLD_CONSTANTS, "uses ui_strings::")):
            for match in pattern.finditer(text):
                problems.append("%s:%d: %s; write the text as a key of %s "
                                "(i18n::T)" % (
                                    path, text.count("\n", 0, match.start()) + 1,
                                    what, CLIENT_CATALOG))


def check_page_imports(repo, problems):
    pages = PAGE_USES[0]
    for path, text in files_of(repo, pages.root, PAGE_CODE, pages.skip):
        for match in CLIENT_IMPORT.finditer(text):
            problems.append("%s:%d: imports %s, the client's texts; a page "
                            "imports its own area's catalog" % (
                                path, text.count("\n", 0, match.start()) + 1,
                                match.group(1)))


def json_files(repo, directory):
    path = os.path.join(repo, directory)
    if not os.path.isdir(path):
        return []
    return sorted("%s/%s" % (directory, name) for name in os.listdir(path)
                  if name.endswith(".json"))


def shared_with_client(first, second, key, text, keys_of, shared, problems):
    """A key found in two catalogs, |first| (read earlier) and |second|, whose
    text is |text|. Accepted when one is client.json and the other a page
    catalog showing the same text, once: the same Mac key shown by a page and
    by the client's dialog. Anything else is a key in two catalogs."""
    others = {first, second} - {CLIENT_CATALOG}
    if (CLIENT_CATALOG in (first, second) and len(others) == 1
            and key not in shared):
        shared.add(key)
        page = others.pop()
        client_text = text if second == CLIENT_CATALOG else keys_of[first][key]
        page_text = keys_of[page][key]
        if client_text != page_text:
            problems.append(
                "%s: %s: the client and a page show it with different "
                "texts: %s: %r, %s: %r (one key, one sentence)" % (
                    page, key, CLIENT_CATALOG, client_text, page,
                    page_text))
        return
    problems.append("%s: %s: also in %s" % (second, key, first))


def check(repo):
    """Returns the problems of the catalogs in |repo|, one line each."""
    problems = []
    catalogs = json_files(repo, CATALOGS)
    if not catalogs:
        return ["%s: no catalog (*.json); the pages' texts live there" %
                CATALOGS]
    owner = {}
    shared = set()
    keys_of = {}
    for path in catalogs:
        entries = read_object(repo, path, problems)
        if entries is None:
            continue
        keys_of[path] = entries
        for key, text in entries.items():
            if not KEY.match(key):
                problems.append("%s: %s: not a key of the form word.word"
                                "[.word...] (letters and digits, each part "
                                "starting with a letter)" % (path, key))
            if key in owner:
                shared_with_client(owner[key], path, key, text, keys_of,
                                   shared, problems)
            else:
                owner[key] = path
            check_text(path, key, text, problems)
            plural = PLURAL.match(key)
            if plural:
                twin = "%s.%s" % (plural.group(1), "other"
                                  if plural.group(2) == "one" else "one")
                if twin not in entries:
                    problems.append("%s: %s: no %s" % (path, key, twin))

    page_literals = used_literals(repo, PAGE_USES)
    client_literals = used_literals(repo, CLIENT_USES)
    for path, entries in keys_of.items():
        uses, found = ((CLIENT_USES, client_literals)
                       if path == CLIENT_CATALOG else
                       (PAGE_USES, page_literals))
        for key in entries:
            plural = PLURAL.match(key)
            if key in found or (plural and plural.group(1) in found):
                continue
            problems.append("%s: %s: used nowhere (no non-test file under %s "
                            "holds it as a string literal); remove it" % (
                                path, key, ", ".join(u.root for u in uses)))
    if CLIENT_CATALOG not in catalogs or CLIENT_CATALOG in keys_of:
        check_client_calls(repo, keys_of.get(CLIENT_CATALOG, {}), problems)
    check_page_imports(repo, problems)
    check_old_header(repo, problems)

    for path in json_files(repo, NOTES):
        entries = read_object(repo, path, problems)
        catalog = "%s/%s" % (CATALOGS, os.path.basename(path))
        if catalog in catalogs and catalog not in keys_of:
            continue  # Its catalog is broken, and reported.
        for key in entries or {}:
            if key not in keys_of.get(catalog, {}):
                problems.append("%s: %s: not in %s" % (path, key, catalog))
    return problems


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--repo", default=REPO_DIR)
    args = parser.parse_args()
    problems = check(args.repo)
    for problem in problems:
        print(problem)
    if problems:
        sys.exit("check_i18n: %d problem%s; the rules are in i18n/README.md"
                 % (len(problems), "" if len(problems) == 1 else "s"))


if __name__ == "__main__":
    main()
