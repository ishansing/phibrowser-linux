#!/usr/bin/env python3
# Copyright 2026 Phinomenon Inc.
# Licensed under the Apache License, Version 2.0; see the LICENSE file.
"""Keeps tools/phi-browser-skill/ honest about where it came from.

The directory is the Windows client's skill (its SOURCE.json names the
repository, commit and path) plus the Linux changes that LINUX-CHANGES.md
lists. SOURCE.json also holds a SHA-256 of every file as the source has it
and, for a file Linux changed, as Linux has it now. problems() fails when a
file is not in the record, a recorded file is missing, a file is neither the
source's nor the recorded Linux version, or a changed file is not named in
LINUX-CHANGES.md. It needs no other repository.

  phi_skill_source.py --record   store the current hash of every file that
                                 differs from the source as its Linux hash
                                 (then name the file in LINUX-CHANGES.md)
"""

import hashlib
import json
import os
import sys

TOOLS_DIR = os.path.dirname(os.path.abspath(__file__))
SKILL_DIR = os.path.join(TOOLS_DIR, "phi-browser-skill")
RECORD = "SOURCE.json"
CHANGES = "LINUX-CHANGES.md"
# The two records are not part of the source.
OWN_FILES = (RECORD, CHANGES)


def sha256(path):
    with open(path, "rb") as f:
        return hashlib.sha256(f.read()).hexdigest()


def skill_files(skill_dir):
    found = []
    for root, _, names in os.walk(skill_dir):
        for name in names:
            rel = os.path.relpath(os.path.join(root, name), skill_dir)
            if rel not in OWN_FILES:
                found.append(rel)
    return sorted(found)


def _read(skill_dir, name):
    with open(os.path.join(skill_dir, name), encoding="utf-8") as f:
        return f.read()


def problems(skill_dir=SKILL_DIR):
    """The reasons the directory does not match its record, one string each."""
    record = json.loads(_read(skill_dir, RECORD))["files"]
    changes = _read(skill_dir, CHANGES)
    found = []
    present = skill_files(skill_dir)
    for rel in present:
        if rel not in record:
            found.append("%s is not in %s" % (rel, RECORD))
    for rel, hashes in sorted(record.items()):
        if rel not in present:
            found.append("%s is recorded in %s but missing" % (rel, RECORD))
            continue
        current = sha256(os.path.join(skill_dir, rel))
        if current == hashes["source"]:
            continue
        if current != hashes.get("linux"):
            found.append("%s differs from the recorded source in a way %s "
                         "does not record (run --record, then name it in %s)"
                         % (rel, RECORD, CHANGES))
        elif "`%s`" % rel not in changes:
            found.append("%s is a recorded Linux change but %s does not "
                         "name it" % (rel, CHANGES))
    return found


def record_linux_hashes(skill_dir=SKILL_DIR):
    path = os.path.join(skill_dir, RECORD)
    with open(path, encoding="utf-8") as f:
        record = json.load(f)
    for rel, hashes in record["files"].items():
        current = sha256(os.path.join(skill_dir, rel))
        if current == hashes["source"]:
            hashes.pop("linux", None)
        else:
            hashes["linux"] = current
    with open(path, "w", encoding="utf-8") as f:
        json.dump(record, f, indent=2, sort_keys=True)
        f.write("\n")


def main():
    if sys.argv[1:] == ["--record"]:
        record_linux_hashes()
        return 0
    found = problems()
    for line in found:
        print(line)
    return 1 if found else 0


if __name__ == "__main__":
    sys.exit(main())
