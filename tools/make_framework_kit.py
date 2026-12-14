#!/usr/bin/env python3
# Copyright 2026 Phinomenon Inc.
# Licensed under the Apache License, Version 2.0; see the LICENSE file.
"""Makes the prebuilt framework kit of one architecture from a package.

  make_framework_kit.py --package DIR --chromium-src DIR --arch x64|arm64
                        --out DIR [--development]

The kit is what a clone of this repository needs, besides its own sources,
to build the client and run it (tools/fetch-framework.py fetches it,
build-client.py builds against it): every member of the package DIR
(tools/make_package.py) that the client repository does not add itself
(CLIENT_MEMBERS), the interface headers of the framework checkout under
include/, phi-framework.json (framework_commit, chrome_version, abi_version,
linux_shell_abi_version, arch; development: true with --development) and
SHA256SUMS of every other file. It writes
DIR/phi-browser-framework-linux-<arch>.tar.gz, one top-level directory of
that name, and its .sha256 file; the same package and checkout give the same
bytes.

The package carries no framework commit, so the checkout description's
"commit" (tools/framework_base.py) is the link: the checkout must be at it,
with no uncommitted change under the interface headers' directory, and the
headers' ABI numbers must be the lock's. The package's SHA256SUMS must match the files the kit takes, its
chrome must be of --arch and hold the checkout's chrome/VERSION number, and
a package from a development build (DEV_COPY or VM_TEST) is taken only with
--development, which is refused for any other package. A refusal is one
line. The client's members are never opened (phi_telemetry.json holds a
key); the output names files only, never contents.
"""

import argparse
import json
import os
import shutil
import subprocess
import sys

TOOLS_DIR = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, TOOLS_DIR)
import desktop_entry  # noqa: E402
import framework_base  # noqa: E402
import framework_version  # noqa: E402
import make_package  # noqa: E402

SUMS = "SHA256SUMS"
LIBRARY = "libphi_client.so"
# What tools/make_package.py adds to a package from this repository: the
# kit leaves these out. A name ending in "/" is a directory.
CLIENT_MEMBERS = (
    LIBRARY, "CHANNEL", make_package.VERSION_FILE, make_package.BUILD_FILE,
    make_package.DEV_COPY_FILE, make_package.VM_TEST_FILE,
    make_package.TELEMETRY_FILE, make_package.LAUNCHER_NAME,
    make_package.INSTALL_SCRIPT_NAME, SUMS,
    make_package.SKILL_NAME + "/", desktop_entry.PACKAGE_DIR + "/")
DEVELOPMENT_MARKERS = (make_package.DEV_COPY_FILE, make_package.VM_TEST_FILE)
ELF_ARCH = {"x64": "x86_64", "arm64": "aarch64"}


def fail(message):
    sys.exit("make_framework_kit: " + message)


def is_client_member(rel):
    return any(rel == member or (member.endswith("/") and
                                 rel.startswith(member))
               for member in CLIENT_MEMBERS)


def framework_files(package):
    """The package's files the kit takes, sorted, after checking them
    against the package's SHA256SUMS (the client's members are not
    opened)."""
    try:
        with open(os.path.join(package, SUMS)) as f:
            listed = dict(reversed(line.split("  ", 1))
                          for line in f.read().splitlines())
    except (OSError, ValueError) as error:
        fail("cannot read the package's %s: %s" % (SUMS, error))
    present = sorted(
        rel for rel in (os.path.relpath(os.path.join(root, name), package)
                        for root, _, names in os.walk(package)
                        for name in names)
        if not is_client_member(rel))
    for rel in present:
        if rel not in listed:
            fail("%s of the package is not in its %s" % (rel, SUMS))
        if make_package.sha256(os.path.join(package, rel)) != listed[rel]:
            fail("%s of the package does not match its %s" % (rel, SUMS))
    for rel in sorted(listed):
        if not is_client_member(rel) and rel not in present:
            fail("%s of the package's %s is missing" % (rel, SUMS))
    return present


def check_checkout(src, lock):
    """Fails unless the checkout is at the lock's commit with its interface
    headers committed and of the lock's ABI numbers."""
    def git(*args):
        return subprocess.run(["git", "-C", src] + list(args),
                              capture_output=True, text=True)

    head = git("rev-parse", "HEAD")
    if head.returncode:
        fail("cannot read the HEAD of %s: %s" % (src,
                                                 head.stderr.strip()))
    head = head.stdout.strip()
    if head != lock.get("commit"):
        fail("the framework in %s is at %s but its description pins %s: the "
             "kit must be of the locked commit" % (src, head,
                                                   lock.get("commit")))
    status = git("status", "--porcelain", "--", framework_base.API_DIR)
    if status.returncode or status.stdout.strip():
        fail("%s has uncommitted changes in %s" % (src,
                                                   framework_base.API_DIR))
    try:
        found = framework_base.header_abi_versions(
            os.path.join(src, framework_base.API_DIR))
    except framework_base.FrameworkBaseError as error:
        fail(str(error))
    for field, value in zip(("abi_version", "linux_shell_abi_version"),
                            found):
        if value != lock.get(field):
            fail("the headers in %s say %s %d but framework.lock pins %s" % (
                src, field, value, lock.get(field)))
    return head


def holds(path, needle):
    """Whether the bytes of |path| contain |needle|."""
    tail = b""
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 22), b""):
            if needle in tail + block:
                return True
            tail = block[-len(needle):]
    return False


def main():
    parser = argparse.ArgumentParser(
        description=__doc__.splitlines()[0],
        formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--package", required=True,
                        help="a package directory (tools/make_package.py)")
    parser.add_argument("--chromium-src", required=True,
                        help="the framework checkout it was built from")
    parser.add_argument("--arch", required=True,
                        choices=framework_base.ARCHES)
    parser.add_argument("--out", required=True,
                        help="the directory to write the kit into")
    parser.add_argument("--development", action="store_true",
                        help="a kit of a development build (a package with "
                        "DEV_COPY or VM_TEST); never a release")
    parser.add_argument("--lock", default=framework_base.LOCK,
                        help=argparse.SUPPRESS)
    args = parser.parse_args()
    package = os.path.abspath(args.package)
    try:
        lock = framework_base.read_lock(args.lock)
    except framework_base.FrameworkBaseError as error:
        fail(str(error))
    files = framework_files(package)
    chrome = os.path.join(package, "chrome")
    if "chrome" not in files:
        fail("the package has no chrome")
    found = make_package.elf_arch(chrome)
    if found != ELF_ARCH[args.arch]:
        fail("the package's chrome is %s, not %s (--arch %s)" % (
            found, ELF_ARCH[args.arch], args.arch))
    commit = check_checkout(args.chromium_src, lock)
    markers = [name for name in DEVELOPMENT_MARKERS
               if os.path.exists(os.path.join(package, name))]
    if markers and not args.development:
        fail("the package holds %s (a development build): a kit of it needs "
             "--development" % " and ".join(markers))
    if args.development and not markers:
        fail("--development takes a package of a development build (with %s)"
             % " or ".join(DEVELOPMENT_MARKERS))
    try:
        version = framework_version.chromium_version(args.chromium_src)
    except SystemExit as error:
        fail(str(error))
    if not holds(chrome, version.encode()):
        fail("the package's chrome does not hold %s, the checkout's "
             "chrome/VERSION: not built from it" % version)

    top = framework_base.KIT_TOP % args.arch
    out = os.path.abspath(args.out)
    tarball = os.path.join(out, framework_base.KIT_ASSET % args.arch)
    if os.path.exists(tarball) or os.path.exists(tarball + ".sha256"):
        fail("%s exists" % tarball)
    staging = os.path.join(out, top + ".staging")
    if os.path.exists(staging):
        shutil.rmtree(staging)
    try:
        kit = []
        for rel in files:
            os.makedirs(os.path.dirname(os.path.join(staging, rel)),
                        exist_ok=True)
            shutil.copy2(os.path.join(package, rel),
                         os.path.join(staging, rel))
            kit.append(rel)
        include = os.path.join(framework_base.KIT_INCLUDE,
                               framework_base.API_DIR)
        os.makedirs(os.path.join(staging, include))
        for name in framework_base.API_HEADERS:
            rel = os.path.join(include, name)
            shutil.copyfile(os.path.join(args.chromium_src,
                                         framework_base.API_DIR, name),
                            os.path.join(staging, rel))
            kit.append(rel)
        info = {"framework_commit": commit, "chrome_version": version,
                "abi_version": lock["abi_version"],
                "linux_shell_abi_version": lock["linux_shell_abi_version"],
                "arch": args.arch}
        if args.development:
            info["development"] = True
        with open(os.path.join(staging, framework_base.KIT_INFO), "w") as f:
            json.dump(info, f, indent=1, sort_keys=True)
            f.write("\n")
        kit.append(framework_base.KIT_INFO)
        make_package.write_checksums(staging, kit)
        # Every member gets chrome's time: the same package gives the same
        # bytes, whenever the kit is made.
        make_package.write_archive(staging, top, tarball,
                                   int(os.stat(chrome).st_mtime))
    finally:
        if os.path.exists(staging):
            shutil.rmtree(staging)
    print("make_framework_kit: %d files of the package, %d headers, "
          "framework %s %s (%s)%s" % (
              len(files), len(framework_base.API_HEADERS), version,
              commit[:12], args.arch,
              ", development build" if args.development else ""))
    print("make_framework_kit: " + tarball)


if __name__ == "__main__":
    main()
