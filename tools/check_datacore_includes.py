#!/usr/bin/env python3
# Copyright 2026 Phinomenon Inc.
# Licensed under the Apache License, Version 2.0; see the LICENSE file.
"""Checks the rule of datacore/ (datacore/README.md): its code depends on
nothing of this client.

Under datacore/, an #include names a standard C++ header (<vector>: no
directory, no extension), a file of datacore/ ("datacore/..."), or the data
core's phi_core.h; and no path or line names the platform this repository
builds for, but for the README's own rule sentence (its line carries the
marker below); and datacore/runtime/, datacore/model/ and datacore/sync/
use no thread, lock, clock, random source, file or stream (RUNTIME_REFUSED,
RUNTIME_NAMES). One line per problem, file and line first; exit 1 when
there is any. Quiet when the tree keeps the rule.

Usage: check_datacore_includes.py [--repo DIR]
"""

import argparse
import os
import re
import sys

DIRECTORY = "datacore"
README = os.path.join(DIRECTORY, "README.md")
# The README line that states the rule names the platform; this marks it.
RULE_MARKER = "<!-- the include rule -->"
PLATFORM = re.compile("linux", re.IGNORECASE)
INCLUDE = re.compile(r"^\s*#\s*include\b\s*(.*?)\s*$")
# The C++20 standard library's headers (C++20 [headers], tables 21-23).
STANDARD = {"<%s>" % name for name in """
algorithm any array atomic barrier bit bitset charconv chrono codecvt compare
complex concepts condition_variable coroutine deque exception execution
expected filesystem format forward_list fstream functional future
initializer_list iomanip ios iosfwd iostream istream iterator latch limits
list locale map memory memory_resource mutex new numbers numeric optional
ostream queue random ranges ratio regex scoped_allocator semaphore set
shared_mutex source_location span sstream stack stdexcept stop_token
streambuf string string_view strstream syncstream system_error thread tuple
type_traits typeindex typeinfo unordered_map unordered_set utility valarray
variant vector version cassert cctype cerrno cfenv cfloat cinttypes climits
clocale cmath csetjmp csignal cstdarg cstddef cstdint cstdio cstdlib cstring
ctime cuchar cwchar cwctype""".split()}
ALLOWED = re.compile(r'"datacore/[^"]+"|[<"]phi_core\.h[>"]')
# datacore/runtime/, datacore/model/ and datacore/sync/ start no thread, take
# no lock and read no clock, random source, file or stream
# (datacore/README.md): these headers and names are refused there (HELD).
HELD = {os.path.join(DIRECTORY, name) + os.sep: name
        for name in ("runtime", "model", "sync")}
RUNTIME_REFUSED = {"<%s>" % name for name in """
thread mutex shared_mutex condition_variable future semaphore latch barrier
stop_token chrono ctime random filesystem fstream iostream cstdio""".split()}
RUNTIME_NAMES = re.compile(
    r"std::(thread|jthread|\w*mutex|condition_variable\w*|chrono|filesystem|"
    r"random_device|[io]?fstream|async)\b")
SKIPPED_DIRS = {"__pycache__"}
# The files whose #include lines are checked.
SOURCE_SUFFIXES = (".h", ".cc", ".cpp", ".hpp", ".inc")


def problems(repo):
    root = os.path.join(repo, DIRECTORY)
    if not os.path.isdir(root):
        return ["no %s/ in %s" % (DIRECTORY, repo)]
    found = []
    for directory, dirs, files in os.walk(root):
        dirs[:] = sorted(d for d in dirs if d not in SKIPPED_DIRS)
        for name in sorted(files):
            path = os.path.join(directory, name)
            relative = os.path.relpath(path, repo)
            if PLATFORM.search(relative):
                found.append("%s: names the platform" % relative)
            found += file_problems(path, relative)
    return found


def file_problems(path, relative):
    try:
        with open(path, encoding="utf-8") as f:
            lines = f.read().splitlines()
    except (OSError, UnicodeDecodeError) as error:
        return ["%s: cannot read: %s" % (relative, error)]
    source = relative.endswith(SOURCE_SUFFIXES)
    found = []
    for number, line in enumerate(lines, 1):
        where = "%s:%d" % (relative, number)
        match = INCLUDE.match(line) if source else None
        held = source and next((name for prefix, name in HELD.items()
                                if relative.startswith(prefix)), None)
        if match:
            target = match.group(1)
            if not (target in STANDARD or ALLOWED.fullmatch(target)):
                found.append("%s: #include %s" % (where, target))
            elif held and target in RUNTIME_REFUSED:
                found.append("%s: #include %s in the %s" % (where, target,
                                                           held))
        if held and RUNTIME_NAMES.search(line):
            found.append("%s: %s in the %s" % (
                where, RUNTIME_NAMES.search(line).group(0), held))
        if PLATFORM.search(line) and not (relative == README and
                                          RULE_MARKER in line):
            found.append("%s: names the platform" % where)
    return found


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--repo", default=os.path.dirname(os.path.dirname(
        os.path.abspath(__file__))))
    args = parser.parse_args()
    found = problems(args.repo)
    for line in found:
        print(line)
    return 1 if found else 0


if __name__ == "__main__":
    sys.exit(main())
