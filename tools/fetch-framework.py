#!/usr/bin/env python3
# Copyright 2026 Phinomenon Inc.
# Licensed under the Apache License, Version 2.0; see the LICENSE file.
"""Fetches the prebuilt Phi framework kit this client commit is built for.

  fetch-framework.py [--arch x64|arm64] [--out DIR] [--tarball FILE]
                     [--no-verify-sha256]

framework.lock's "release" names the kit: a GitHub repository, a release tag
and, per architecture, the asset's name and SHA-256. Without --tarball the kit
is downloaded from https://github.com/<repository>/releases/download/<tag>/
<name>; that needs both a tag and a SHA-256 for the architecture. With
--tarball FILE nothing is downloaded. Whenever the lock pins a SHA-256 the
file is checked against it; a tarball for which the lock pins none is taken
only with --no-verify-sha256 (the caller vouches for the file), and that flag
is refused when the lock pins one.

The kit is unpacked into <out>.partial (every member under the kit's one
top-level directory; an absolute name, "..", a link leaving the tree, a
device or a fifo is refused), its SHA256SUMS is checked, its
phi-framework.json must name the architecture and the lock's two ABI
versions, and only then does it replace <out> (default out/framework-<arch>,
where build-client.py looks for it). Standard library only.
"""

import argparse
import hashlib
import os
import platform
import posixpath
import shutil
import sys
import tarfile
import urllib.request

TOOLS_DIR = os.path.dirname(os.path.abspath(__file__))
REPO_DIR = os.path.dirname(TOOLS_DIR)
sys.path.insert(0, TOOLS_DIR)
import framework_base  # noqa: E402

SUMS = "SHA256SUMS"


def fail(message):
    sys.exit("fetch-framework: " + message)


def host_arch():
    machine = platform.machine()
    return {"x86_64": "x64", "aarch64": "arm64"}.get(machine, machine)


def sha256_of(path):
    digest = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            digest.update(block)
    return digest.hexdigest()


def kit_url(asset):
    return "https://github.com/%s/releases/download/%s/%s" % (
        asset["repository"], asset["tag"], asset["name"])


def download(asset, path):
    url = kit_url(asset)
    print("downloading " + url)
    with urllib.request.urlopen(url) as response, open(path, "wb") as f:
        shutil.copyfileobj(response, f)


def check_member(member, top):
    """Why |member| of the kit may not be unpacked, or None."""
    name = member.name
    if name.startswith("/") or os.path.isabs(name):
        return "an absolute name"
    if ".." in name.split("/"):
        return 'a ".." component'
    if name.rstrip("/") != top and not name.startswith(top + "/"):
        return "outside the kit's directory " + top

    def inside(path):
        path = posixpath.normpath(path)
        return path == top or path.startswith(top + "/")

    if member.issym():
        if member.linkname.startswith("/") or not inside(posixpath.join(
                posixpath.dirname(name), member.linkname)):
            return "a symbolic link leaving the kit (%s)" % member.linkname
    elif member.islnk():
        if member.linkname.startswith("/") or not inside(member.linkname):
            return "a hard link leaving the kit (%s)" % member.linkname
    elif member.isdev():  # character and block devices and fifos
        return "a device or fifo"
    elif not (member.isfile() or member.isdir()):
        return "neither a file, a directory nor a link"
    return None


def unpack(tarball, top, partial):
    """Unpacks |tarball| into |partial|; returns its |top| directory."""
    try:
        with tarfile.open(tarball, "r:gz") as tar:
            members = tar.getmembers()
            for member in members:
                why = check_member(member, top)
                if why:
                    fail("refusing %s in %s: %s" % (member.name, tarball,
                                                    why))
            tar.extractall(partial, members, filter="data")
    except (OSError, tarfile.TarError) as error:
        fail("cannot unpack %s: %s" % (tarball, error))
    root = os.path.join(partial, top)
    if not os.path.isdir(root):
        fail("%s holds no directory %s" % (tarball, top))
    return root


def check_sums(root):
    """Fails unless every file of the kit is listed in its SHA256SUMS with
    its digest, and every listed file is there."""
    try:
        with open(os.path.join(root, SUMS)) as f:
            lines = f.read().splitlines()
    except OSError as error:
        fail("the kit has no readable %s: %s" % (SUMS, error))
    listed = {}
    for line in lines:
        digest, _, rel = line.partition("  ")
        parts = rel.split("/")
        if not rel or os.path.isabs(rel) or ".." in parts:
            fail("%s of the kit names %r, which is not a file of the kit" % (
                SUMS, rel))
        listed[rel] = digest
    present = set()
    for directory, _, names in os.walk(root):
        for name in names:
            path = os.path.join(directory, name)
            rel = os.path.relpath(path, root)
            if rel != SUMS and not os.path.islink(path):
                present.add(rel)
    for rel in sorted(present - set(listed)):
        fail("%s of the kit is not in its %s" % (rel, SUMS))
    for rel, digest in sorted(listed.items()):
        path = os.path.join(root, rel)
        if not os.path.isfile(path) or sha256_of(path) != digest:
            fail("%s of the kit does not match its %s" % (rel, SUMS))


def check_info(root, arch, lock):
    try:
        info = framework_base.read_kit_info(
            os.path.join(root, framework_base.KIT_INFO))
    except framework_base.FrameworkBaseError as error:
        fail(str(error))
    if info["arch"] != arch:
        fail("this kit is %s, not %s" % (info["arch"], arch))
    for field in ("abi_version", "linux_shell_abi_version"):
        if info[field] != lock.get(field):
            fail("this kit has %s %s, framework.lock pins %s: use the kit "
                 "framework.lock names" % (field, info[field],
                                           lock.get(field)))
    return info


def remove(path):
    if os.path.isdir(path) and not os.path.islink(path):
        shutil.rmtree(path)
    elif os.path.lexists(path):
        os.remove(path)


def main(argv=None):
    parser = argparse.ArgumentParser(
        description=__doc__.splitlines()[0],
        formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--arch", choices=framework_base.ARCHES,
                        help="default: the host's")
    parser.add_argument("--out", help="default: out/framework-<arch>")
    parser.add_argument("--tarball", metavar="FILE",
                        help="use this kit; download nothing")
    parser.add_argument("--no-verify-sha256", action="store_true",
                        help="take a --tarball for which framework.lock "
                        "pins no SHA-256")
    parser.add_argument("--lock", default=framework_base.LOCK,
                        help=argparse.SUPPRESS)
    args = parser.parse_args(argv)
    arch = args.arch or host_arch()
    if arch not in framework_base.ARCHES:
        fail("no kit for a %s host: pass --arch" % arch)
    out = os.path.abspath(args.out or os.path.join(REPO_DIR, "out",
                                                   "framework-" + arch))
    try:
        lock = framework_base.read_lock(args.lock)
        asset = framework_base.release(lock, arch)
    except framework_base.FrameworkBaseError as error:
        fail(str(error))
    pinned = asset["sha256"]
    if args.no_verify_sha256 and (pinned or not args.tarball):
        fail("--no-verify-sha256 goes only with a --tarball for which "
             "framework.lock pins no SHA-256")
    if not args.tarball and not (asset["tag"] and pinned):
        fail("framework.lock names no published framework kit for %s yet: "
             "pass --tarball with a kit" % arch)
    if args.tarball and not pinned and not args.no_verify_sha256:
        fail("framework.lock pins no SHA-256 for the %s kit: pass "
             "--no-verify-sha256 to take %s unchecked" % (arch, args.tarball))
    os.makedirs(os.path.dirname(out), exist_ok=True)
    partial, fetched = out + ".partial", out + ".download"
    try:
        tarball = args.tarball
        if not tarball:
            remove(fetched)
            download(asset, fetched)
            tarball = fetched
        if pinned:
            found = sha256_of(tarball)
            if found != pinned:
                fail("%s has sha256 %s, framework.lock pins %s" % (
                    tarball, found, pinned))
        remove(partial)
        root = unpack(tarball, framework_base.KIT_TOP % arch, partial)
        check_sums(root)
        info = check_info(root, arch, lock)
        remove(out)
        os.rename(root, out)
    finally:
        remove(partial)
        remove(fetched)
    print("framework %s %s (%s) in %s" % (
        info["chrome_version"], info["framework_commit"][:12], arch, out))


if __name__ == "__main__":
    main()
