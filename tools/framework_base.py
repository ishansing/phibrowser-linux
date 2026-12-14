#!/usr/bin/env python3
# Copyright 2026 Phinomenon Inc.
# Licensed under the Apache License, Version 2.0; see the LICENSE file.
"""Prints the commit the framework's Linux work starts from.

  framework_base.py [--lock FRAMEWORK_LOCK]

framework.lock is public: the interface versions the client is built for and
the prebuilt framework kit of that framework (release). It names no checkout.
A checkout of the framework's source, when there is one, is described in
.claude/framework-checkout.json beside the lock (an optional local file, not
part of this repository; for this repository's own lock, the file
PHI_FRAMEWORK_CHECKOUT names instead, when it is set):
"chromium_src" (the checkout), "branch" (its Linux work branch), "gn_out"
(its x64 build directory, relative to the checkout), "framework_base" (the
upstream branch the Linux work sits on) and "commit" (the framework commit
the client was last built against). Every tool reads those fields through
this module; without the description there is no checkout and the client
builds against a kit.

The start point this script prints is the merge-base of "framework_base" and
the checkout's HEAD, so it stays right when the branch moves on. A checkout
description without "framework_base", or naming a branch the checkout does
not have, is an error; the checks never guess a base.

Other tools import merge_base() and catch FrameworkBaseError.
"""

import argparse
import json
import os
import re
import subprocess
import sys

LOCK = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(
    __file__))), "framework.lock")


class FrameworkBaseError(Exception):
    pass


# The checkout description: where it is beside a lock, the
# variable that names another file for this repository's lock, and the
# fields it holds (a public lock holding one of them is refused).
CHECKOUT_FILE = os.path.join(".claude", "framework-checkout.json")
CHECKOUT_ENV = "PHI_FRAMEWORK_CHECKOUT"
# Where a reader without the checkout learns what needs it.
SOURCE_DOC = "docs/BUILD.md, \"What needs the framework's source\""
CHECKOUT_FIELDS = ("kind", "chromium_src", "branch", "gn_out",
                   "framework_base", "commit")


def _read_json(path):
    try:
        with open(path) as f:
            value = json.load(f)
    except (OSError, ValueError) as error:
        raise FrameworkBaseError("cannot read %s: %s" % (path, error))
    if not isinstance(value, dict):
        raise FrameworkBaseError("cannot read %s: not a JSON object" % path)
    return value


def checkout_path(lock_path=None, environ=None):
    """The checkout description that goes with the lock at lock_path: the
    file CHECKOUT_ENV names when lock_path is this repository's lock and
    the variable is set, else CHECKOUT_FILE beside the lock."""
    lock_path = lock_path or LOCK
    environ = os.environ if environ is None else environ
    named = environ.get(CHECKOUT_ENV)
    if named and os.path.abspath(lock_path) == LOCK:
        return named
    return os.path.join(os.path.dirname(os.path.abspath(lock_path)),
                        CHECKOUT_FILE)


def read_checkout(lock_path=None):
    """The checkout description of the lock at lock_path, as a dict that
    has "chromium_src", or None when there is none (a clone built against
    a framework kit). A file CHECKOUT_ENV names must exist."""
    lock_path = lock_path or LOCK
    path = checkout_path(lock_path)
    if not os.path.exists(path):
        if path != checkout_path(lock_path, {}):
            raise FrameworkBaseError("%s names %s, which does not exist" % (
                CHECKOUT_ENV, path))
        return None
    checkout = _read_json(path)
    if not isinstance(checkout.get("chromium_src"), str):
        raise FrameworkBaseError('cannot read %s: no "chromium_src"' % path)
    return checkout


def read_lock(lock_path=None):
    """The public lock at lock_path, with the fields of its checkout
    description (read_checkout) when there is one; the one reader of the
    lock for the tools (build-client.py's read_lock checks the rest)."""
    lock_path = lock_path or LOCK
    lock = _read_json(lock_path)
    named = sorted(set(CHECKOUT_FIELDS) & set(lock))
    if named:
        raise FrameworkBaseError(
            "%s names %s: the checkout's fields belong in %s, never in the "
            "public lock" % (lock_path, ", ".join(named), CHECKOUT_FILE))
    lock.update(read_checkout(lock_path) or {})
    return lock


def write_lock_pair(lock_path, fields):
    """Writes |fields| as the lock at lock_path, the checkout's fields
    (CHECKOUT_FIELDS) into the checkout description beside it, which is
    removed when there are none (for tests and fixtures)."""
    public = {k: v for k, v in fields.items() if k not in CHECKOUT_FIELDS}
    checkout = {k: v for k, v in fields.items() if k in CHECKOUT_FIELDS}
    with open(lock_path, "w") as f:
        json.dump(public, f)
    path = checkout_path(lock_path, {})
    if checkout:
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w") as f:
            json.dump(checkout, f)
    elif os.path.exists(path):
        os.remove(path)


def chromium_src(lock_path=None):
    """The framework checkout the checkout description names."""
    lock_path = lock_path or LOCK
    checkout = read_checkout(lock_path)
    if checkout is None:
        raise FrameworkBaseError("no checkout of the framework's source is "
                                 "described (%s)" % SOURCE_DOC)
    return checkout["chromium_src"]


def gn_out(lock_path=None):
    """The framework's build directory the checkout description names
    ("gn_out", e.g. out/Default), relative to the checkout. Missing or
    outside the checkout is an error: no tool falls back to a constant,
    because a checkout holds other build directories too and a tool that
    guessed would check or drive the wrong build without saying so."""
    lock_path = lock_path or LOCK
    chromium_src(lock_path)
    value = read_lock(lock_path).get("gn_out")
    if (not isinstance(value, str) or not value or os.path.isabs(value)
            or ".." in value.split("/")):
        raise FrameworkBaseError(
            '%s needs "gn_out", the framework build directory relative to '
            'the checkout (e.g. "out/Default"); got %r'
            % (checkout_path(lock_path), value))
    return value


def chrome_path(lock_path=None):
    """The browser of the lock's build: <chromium_src>/<gn_out>/chrome."""
    lock_path = lock_path or LOCK
    return os.path.join(chromium_src(lock_path), gn_out(lock_path), "chrome")


ARCHES = ("x64", "arm64")
# The published framework kit of one architecture (tools/fetch-framework.py,
# tools/make_framework_kit.py): a tarball whose one top-level directory is
# KIT_TOP, as an asset of a GitHub release.
KIT_TOP = "phi-browser-framework-linux-%s"
KIT_ASSET = KIT_TOP + ".tar.gz"
_REPOSITORY = re.compile(r"[A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+")
_SHA256 = re.compile(r"[0-9a-f]{64}")


def release(lock, arch):
    """The published kit of |arch| that |lock| (a dict) names in "release":
    {"repository", "tag", "name", "sha256"}. An empty tag or sha256 means
    that no kit is published for the lock's commit yet. Raises
    FrameworkBaseError, naming the field, when "release" is missing or
    malformed."""
    section = lock.get("release")
    if not isinstance(section, dict):
        raise FrameworkBaseError('framework.lock has no "release": the '
                                 "published framework kit of its commit")
    repository = section.get("repository")
    if not isinstance(repository, str) or not _REPOSITORY.fullmatch(
            repository):
        raise FrameworkBaseError('framework.lock release "repository" must '
                                 "be owner/name, not %r" % (repository,))
    tag = section.get("tag")
    if not isinstance(tag, str):
        raise FrameworkBaseError('framework.lock release "tag" must be a '
                                 "string, not %r" % (tag,))
    asset = (section.get("assets") or {}).get(arch)
    if not isinstance(asset, dict):
        raise FrameworkBaseError('framework.lock release "assets" has no %s '
                                 "kit" % arch)
    name, digest = asset.get("name"), asset.get("sha256")
    if name != KIT_ASSET % arch:
        raise FrameworkBaseError('framework.lock release %s "name" must be '
                                 "%s, not %r" % (arch, KIT_ASSET % arch, name))
    if not isinstance(digest, str) or not (
            digest == "" or _SHA256.fullmatch(digest)):
        raise FrameworkBaseError('framework.lock release %s "sha256" must be '
                                 "empty or 64 lower-case hex digits, not %r"
                                 % (arch, digest))
    return {"repository": repository, "tag": tag, "name": name,
            "sha256": digest}


# The interface headers' directory, relative to the checkout and to a kit's
# KIT_INCLUDE; the kit carries API_HEADERS of it.
API_DIR = "chrome/browser/phinomenon/phi_framework"
API_HEADERS = ("phi_framework_api.h", "phi_linux_shell_api.h", "phi_ids.h")
KIT_INCLUDE = "include"
KIT_INFO = "phi-framework.json"
_COMMIT = re.compile(r"[0-9a-f]{40}")
_VERSION = re.compile(r"(0|[1-9][0-9]*)(\.(0|[1-9][0-9]*)){3}")


def header_abi_versions(api_dir):
    """(kPhiFrameworkAbiVersion, kPhiLinuxShellAbiVersion) of the interface
    headers in |api_dir|."""
    found = []
    for name, constant, missing in (
            ("phi_framework_api.h", "kPhiFrameworkAbiVersion", ""),
            ("phi_linux_shell_api.h", "kPhiLinuxShellAbiVersion",
             " (the framework is not a Linux shell framework)")):
        path = os.path.join(api_dir, name)
        try:
            with open(path) as f:
                match = re.search(constant + r" = (\d+);", f.read())
        except OSError as error:
            raise FrameworkBaseError("cannot read %s: %s%s" % (path, error,
                                                               missing))
        if not match:
            raise FrameworkBaseError("%s defines no %s" % (name, constant))
        found.append(int(match.group(1)))
    return tuple(found)


def read_kit_info(path):
    """A kit's KIT_INFO at |path|, checked: framework_commit (40 hex),
    chrome_version (A.B.C.D), abi_version and linux_shell_abi_version
    (integers), arch (one of ARCHES), and development (true) only for a kit
    made from a development build."""
    try:
        with open(path) as f:
            info = json.load(f)
    except (OSError, ValueError) as error:
        raise FrameworkBaseError("cannot read %s: %s" % (path, error))
    if not isinstance(info, dict):
        raise FrameworkBaseError("%s is not a JSON object" % path)
    checks = (("framework_commit", lambda v: isinstance(v, str) and
               _COMMIT.fullmatch(v), "a full commit hash"),
              ("chrome_version", lambda v: isinstance(v, str) and
               _VERSION.fullmatch(v), "MAJOR.MINOR.BUILD.PATCH"),
              ("abi_version", lambda v: type(v) is int, "an integer"),
              ("linux_shell_abi_version", lambda v: type(v) is int,
               "an integer"),
              ("arch", lambda v: v in ARCHES, " or ".join(ARCHES)))
    for field, good, what in checks:
        if not good(info.get(field)):
            raise FrameworkBaseError("%s: %s must be %s, not %r" % (
                path, field, what, info.get(field)))
    if "development" in info and info["development"] is not True:
        raise FrameworkBaseError("%s: development must be true when present, "
                                 "not %r" % (path, info["development"]))
    return info


def needs_framework_source(tool):
    """The one line a tool that needs the framework's source says without
    the checkout."""
    return "%s needs a checkout of the framework's source (%s)" % (
        tool, SOURCE_DOC)


def require_checkout(tool, lock_path=None):
    """The framework checkout the lock at |lock_path| (default LOCK) names;
    raises FrameworkBaseError with needs_framework_source(|tool|) when it is
    not there or not described (a clone built against a framework kit)."""
    try:
        src = chromium_src(lock_path or LOCK)
    except FrameworkBaseError:
        raise FrameworkBaseError(needs_framework_source(tool))
    if not os.path.isdir(src):
        raise FrameworkBaseError(needs_framework_source(tool))
    return src


def merge_base(lock_path=None):
    """Returns (chromium_src, merge-base commit) for the lock at lock_path.

    The other side of the merge-base is whatever the checkout has at HEAD
    (the description's "branch" and "commit" are build-client.py's
    business).
    """
    lock_path = lock_path or LOCK
    base = read_lock(lock_path).get("framework_base")
    src = chromium_src(lock_path)
    if not base:
        raise FrameworkBaseError(
            '%s has no "framework_base": set it to the upstream '
            'branch the framework\'s Linux work sits on, e.g. '
            '"origin/main"' % CHECKOUT_FILE)

    def git(*args):
        return subprocess.run(["git", "-C", src] + list(args),
                              capture_output=True, text=True)

    if git("rev-parse", "--verify", "--quiet",
           base + "^{commit}").returncode != 0:
        raise FrameworkBaseError(
            '%s names framework_base %r, which does not exist in %s; fetch '
            'it (git fetch) or fix the description' % (
                CHECKOUT_FILE, base, src))
    result = git("merge-base", base, "HEAD")
    if result.returncode != 0:
        raise FrameworkBaseError("no merge-base of %s and HEAD in %s: %s" % (
            base, src, result.stderr.strip() or "unrelated histories"))
    return src, result.stdout.strip()


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--lock", default=LOCK, help="framework.lock to read")
    args = parser.parse_args()
    try:
        _, commit = merge_base(args.lock)
    except FrameworkBaseError as error:
        sys.exit("framework_base: %s" % error)
    print(commit)


if __name__ == "__main__":
    main()
