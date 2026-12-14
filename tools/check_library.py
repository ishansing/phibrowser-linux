#!/usr/bin/env python3
# Copyright 2026 Phinomenon Inc.
# Licensed under the Apache License, Version 2.0; see the LICENSE file.
"""Checks the dynamic symbol table of the built libphi_client.so.

  check_library.py LIB --imports FILE            run the checks
  check_library.py LIB --imports FILE --update-imports
                                                 rewrite FILE for LIB's imports

Three rules; the library passes only when it satisfies all of them, and every
problem is reported:

  exports  the defined dynamic symbols are exactly the entry points the
           framework's loader looks up (EXPORTS);
  needed   DT_NEEDED is a subset of NEEDED, the system libraries;
  imports  every undefined dynamic symbol is recorded in FILE, and FILE names
           nothing the library no longer imports.

Why imports are recorded: a symbol the library imports but does not define is
bound at run time by the process's lookup order, and a symbol Chromium also
defines (its allocator, its C++ runtime) binds to Chromium's object, not the
system's. The check needs no framework build, so FILE records the outcome
of a measurement: each line is `name kind [reason]`, kind being

  system    resolves in a system library (libc, libstdc++, libm, libgcc_s);
  weak      a weak reference that has no definition anywhere (a hook);
  chromium  resolves in a Chromium object in the browser process; accepted,
            and the reason is required;
  new       a name --update-imports added; it fails the check until a reviewer
            sets one of the kinds above.

--update-imports keeps the kind and reason of every name still imported, adds
the new names as `new` and drops the stale ones, so a reviewer sees exactly the
imports a change added or removed in the diff of FILE.

There is one FILE per architecture. check_drift(), which build-client.py
calls after these checks, compares the two, so that an import recorded from
one library is not left out of the other list.
"""

import argparse
import os
import re
import subprocess
import sys

# The entry points the framework's loader looks up: the two of the shared
# framework ABI (phi_framework_api.h: PhiClientAbiVersionFn,
# PhiClientCreateDelegateFn) and the two of the Linux shell interface
# (phi_linux_shell_api.h, comment at its top).
EXPORTS = ("PhiClientAbiVersion", "PhiClientCreateDelegate",
           "PhiClientLinuxShellAbiVersion", "PhiClientBindLinuxShell")
NEEDED = ("libstdc++.so.6", "libm.so.6", "libgcc_s.so.1", "libc.so.6",
          "ld-linux-x86-64.so.2", "ld-linux-aarch64.so.1", "libdl.so.2",
          "libpthread.so.0")
KINDS = ("system", "weak", "chromium")
NEW = "new"


def readelf(*args):
    result = subprocess.run(["readelf", *args], capture_output=True,
                            text=True, errors="replace")
    if result.returncode:
        raise SystemExit("check_library: readelf %s failed: %s" % (
            " ".join(args), result.stderr.strip()))
    return result.stdout


def dynamic_symbols(library):
    """(defined names, undefined names) of the library's dynamic symbol
    table, as sets, without version suffixes."""
    defined, undefined = set(), set()
    for line in readelf("--dyn-syms", "-W", library).splitlines():
        fields = line.split()
        if len(fields) < 8 or fields[0] == "Num:" or not fields[0].endswith(":"):
            continue
        name = fields[7].split("@")[0]
        if name:
            (undefined if fields[6] == "UND" else defined).add(name)
    return defined, undefined


def needed_libraries(library):
    return set(re.findall(r"Shared library: \[([^\]]+)\]",
                          readelf("-d", library)))


def read_imports(path):
    """({name: (kind, reason)}, [problems]) of the imports file."""
    entries, problems = {}, []
    with open(path) as f:
        for number, line in enumerate(f, 1):
            text = line.strip()
            if not text or text.startswith("#"):
                continue
            fields = text.split(None, 2)
            name, kind = fields[0], fields[1] if len(fields) > 1 else ""
            reason = fields[2] if len(fields) > 2 else ""
            if kind not in KINDS:
                problems.append("%s:%d: %s has kind %r; classify it as one "
                                "of %s" % (path, number, name, kind,
                                           ", ".join(KINDS)))
            elif kind == "chromium" and not reason:
                problems.append("%s:%d: %s is chromium and needs a reason" %
                                (path, number, name))
            entries[name] = (kind, reason)
    return entries, problems


def check(library, imports_path, exports=EXPORTS, needed=NEEDED):
    """The problems of |library|, one string per failed rule; none when it
    passes."""
    problems = []
    defined, undefined = dynamic_symbols(library)
    extra, missing = sorted(defined - set(exports)), sorted(
        set(exports) - defined)
    if extra or missing:
        problems.append("exports must be exactly %s; unexpected: %s; "
                        "missing: %s" % (", ".join(exports),
                                         ", ".join(extra) or "none",
                                         ", ".join(missing) or "none"))
    unexpected = sorted(needed_libraries(library) - set(needed))
    if unexpected:
        problems.append("needed libraries outside the allowed set: %s "
                        "(allowed: %s)" % (", ".join(unexpected),
                                           ", ".join(needed)))
    recorded, bad_lines = read_imports(imports_path)
    new = sorted(undefined - set(recorded))
    stale = sorted(set(recorded) - undefined)
    if new or stale or bad_lines:
        parts = []
        if new:
            parts.append("imports not recorded in %s: %s" % (
                imports_path, ", ".join(new)))
        if stale:
            parts.append("recorded but no longer imported: %s" % ", ".join(
                stale))
        parts += bad_lines
        problems.append("imports: " + "; ".join(parts) + "; review the "
                        "change, then run --update-imports and classify "
                        "each `new` line")
    return problems


def check_drift(first, second):
    """The problems between the recorded imports of two architectures, one
    string each. |first| and |second| are (arch, imports path, the names only
    that arch imports). Every other name must be in both lists."""
    missing = ["no imports record %s" % path
               for _, path, _ in (first, second) if not os.path.exists(path)]
    if missing:
        return missing
    reads = [read_imports(path) for _, path, _ in (first, second)]
    # An unclassified line of the list that was not just built is seen only
    # here.
    problems = reads[0][1] + reads[1][1]
    records = [entries for entries, _ in reads]
    names = [set(record) for record in records]
    for here, there in ((0, 1), (1, 0)):
        arch, path, only = (first, second)[here]
        other_arch, other_path, _ = (first, second)[there]
        for name in sorted(names[here] - names[there] - only):
            problems.append(
                "%s is in %s and not in %s; bring that list up to date from "
                "its own library: `python3 build-client.py --arch %s`, then "
                "`python3 tools/check_library.py out/%s/libphi_client.so "
                "--imports %s --update-imports`" % (
                    name, path, other_path, other_arch, other_arch,
                    other_path))
    for name in sorted(names[0] & names[1]):
        kinds = [record[name][0] for record in records]
        if kinds[0] != kinds[1]:
            problems.append(
                "%s is %s in %s and %s in %s; give it one kind, the one "
                "measured for each architecture" % (
                    name, kinds[0], first[1], kinds[1], second[1]))
    for (arch, _, only), here, there in ((first, names[0], names[1]),
                                         (second, names[1], names[0])):
        for name in sorted(only):
            where = ("both lists" if name in here and name in there else
                     "neither list" if name not in here | there else None)
            if where:
                problems.append(
                    "%s is named as imported by %s only (ARCH_ONLY_IMPORTS "
                    "in build-client.py) but is in %s; check which is wrong, the "
                    "list or ARCH_ONLY_IMPORTS" % (
                        name, arch, where))
    return problems


def update_imports(library, imports_path):
    """Rewrites |imports_path| for |library|'s imports (see the docstring)."""
    _, undefined = dynamic_symbols(library)
    with open(imports_path) as f:
        old = f.read().splitlines()
    recorded, _ = read_imports(imports_path)
    header = []
    for line in old:
        if line.strip() and not line.startswith("#"):
            break
        header.append(line)
    lines = []
    for name in sorted(undefined):
        kind, reason = recorded.get(name, (NEW, ""))
        lines.append(" ".join(part for part in (name, kind, reason) if part))
    with open(imports_path, "w") as f:
        f.write("\n".join(header + lines) + "\n")


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("library")
    parser.add_argument("--imports", required=True, metavar="FILE")
    parser.add_argument("--update-imports", action="store_true")
    args = parser.parse_args(argv)
    if args.update_imports:
        update_imports(args.library, args.imports)
        return 0
    if not os.path.exists(args.imports):
        print("check_library: FAILED: no imports record %s for this library; "
              "regenerate it with --update-imports from this library and "
              "classify each `new` line" % args.imports)
        return 1
    defined, undefined = dynamic_symbols(args.library)
    recorded, _ = read_imports(args.imports)
    chromium = sum(1 for kind, _ in recorded.values() if kind == "chromium")
    print("check_library: exports %d, needed %s, imports %d (%d bind to "
          "Chromium)" % (len(defined), ", ".join(sorted(needed_libraries(
              args.library))), len(undefined), chromium))
    problems = check(args.library, args.imports)
    for problem in problems:
        print("check_library: FAILED: " + problem)
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
