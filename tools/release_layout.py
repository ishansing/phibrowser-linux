#!/usr/bin/env python3
# Copyright 2026 Phinomenon Inc.
# Licensed under the Apache License, Version 2.0; see the LICENSE file.
"""Lays out what a Phi Browser release publishes, in a directory that does not
exist yet (or is empty):

  OUT/repo/install.sh            what goes into the public repository
  OUT/release-v<version>/        the five attachments of the release:
                                 VERSION, and for each architecture the
                                 tarball and its .sha256 file
  OUT/PUBLISH.txt                the commands to run by hand (printed as
                                 text, never run)

Usage: python3 tools/release_layout.py --out OUT [--only-arch ARCH]
                                      [--vm-test] DIR...

DIR... hold the phi-browser-<version>-<x86_64|aarch64>.tar.gz files and their
.sha256 files, as tools/make_package.py --tarball writes them. Before it
writes anything it checks what tools/install.sh checks of what it downloads
and a little more: the name, the one-line .sha256 and its match, one
top-level directory <version>/, its VERSION and CHANNEL (release only), the
ELF machine of chrome against the architecture, one version for all, and
both architectures (or only the one named with --only-arch). A tarball that
carries VM_TEST (a VM test package, make_package.py --vm-test) is refused.

--vm-test lays out a test root instead, from tarballs that all carry VM_TEST
(one without it is refused), with the same checks:

  OUT/install.sh                            the checkout's install script
  OUT/releases/download/v<version>/         the tarballs and .sha256 files

which is what tools/install.sh fetches when it is served under an address
BASE and run as PHI_BROWSER_INSTALL_BASE=BASE bash install.sh --version
<version>. There is no "latest" and no PUBLISH.txt: nothing of it is
published.

It writes files into OUT and nothing else: no network, no git, no gh."""

import argparse
import hashlib
import os
import re
import shutil
import struct
import sys
import tarfile

TOOLS_DIR = os.path.dirname(os.path.abspath(__file__))
INSTALL_SH = os.path.join(TOOLS_DIR, "install.sh")
REPO = "phibrowser/phibrowser-linux"
ARCHES = ("x86_64", "aarch64")
ELF_MACHINES = {0x3e: "x86_64", 0xb7: "aarch64"}
CHANNEL = "release"
NAME_RE = re.compile(
    r"^phi-browser-(\d+\.\d+\.\d+)-(x86_64|aarch64)\.tar\.gz$")
VM_TEST = "VM_TEST"
SHA_RE = re.compile(r"^([0-9a-f]{64})  (.+)\n$")


class Refused(Exception):
    pass


def refuse(message):
    raise Refused(message)


def sha256_of(path):
    digest = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            digest.update(chunk)
    return digest.hexdigest()


def check_sha_file(path, name):
    sum_path = path + ".sha256"
    if not os.path.isfile(sum_path):
        refuse("%s has no %s.sha256 beside it" % (path, name))
    with open(sum_path, "rb") as f:
        raw = f.read()
    try:
        text = raw.decode("ascii")
    except UnicodeDecodeError:
        refuse("%s is not ASCII" % sum_path)
    m = SHA_RE.match(text)
    if not m or "\n" in m.group(2):
        refuse("%s must be exactly one line '<64 lowercase hex>  <file "
               "name>'" % sum_path)
    if m.group(2) != name:
        refuse("%s names %s, not %s" % (sum_path, m.group(2), name))
    if m.group(1) != sha256_of(path):
        refuse("%s does not match %s" % (sum_path, path))


def read_member(tar, member, limit=4096):
    f = tar.extractfile(member)
    if f is None:
        refuse("%s is not a regular file" % member.name)
    return f.read(limit)


def check_tarball(path, name, version, arch, vm_test=False):
    """Checks the contents of the tarball without unpacking it; it must carry
    VM_TEST exactly when |vm_test|."""
    try:
        tar = tarfile.open(path, "r:gz")
    except (tarfile.TarError, OSError, EOFError) as e:
        refuse("%s is not a gzip tarball: %s" % (path, e))
    with tar:
        try:
            members = tar.getmembers()
        except (tarfile.TarError, OSError, EOFError) as e:
            refuse("%s cannot be read: %s" % (path, e))
        tops = {m.name.split("/")[0] for m in members if m.name}
        if tops != {version}:
            refuse("%s must hold exactly one top-level directory %s/, it "
                   "holds: %s" % (name, version, ", ".join(sorted(tops))))
        by_name = {m.name: m for m in members}
        if version in by_name and not by_name[version].isdir():
            refuse("%s: %s is not a directory" % (name, version))

        def need(entry):
            m = by_name.get(version + "/" + entry)
            if m is None or not m.isreg():
                refuse("%s has no %s/%s" % (name, version, entry))
            return m

        text = read_member(tar, need("VERSION")).decode("ascii", "replace")
        if text != version + "\n":
            refuse("%s: its VERSION says %r, the name says %s" %
                   (name, text.strip(), version))
        text = read_member(tar, need("CHANNEL")).decode("ascii", "replace")
        if text != CHANNEL + "\n":
            refuse("%s: its CHANNEL is %r; only the %s channel is "
                   "published (a canary tarball is refused)" %
                   (name, text.strip(), CHANNEL))
        marked = version + "/" + VM_TEST in by_name
        if marked and not vm_test:
            refuse("%s carries %s: a VM test package is never laid out into "
                   "a release (a test root is laid out with --vm-test)" %
                   (name, VM_TEST))
        if vm_test and not marked:
            refuse("%s carries no %s: --vm-test lays out VM test packages "
                   "only (make_package.py --vm-test)" % (name, VM_TEST))
        header = read_member(tar, need("chrome"), 20)
        if len(header) < 20 or header[:4] != b"\x7fELF":
            refuse("%s: chrome is not an ELF file" % name)
        order = {1: "<", 2: ">"}.get(header[5])
        if not order:
            refuse("%s: chrome has an unknown ELF byte order" % name)
        machine = ELF_MACHINES.get(struct.unpack(order + "H",
                                                 header[18:20])[0])
        if machine != arch:
            refuse("%s: its chrome is %s, the name says %s" %
                   (name, machine or "another machine", arch))


def find_tarballs(dirs):
    found = {}
    for d in dirs:
        if not os.path.isdir(d):
            refuse("%s is not a directory" % d)
        for entry in sorted(os.listdir(d)):
            if not (entry.startswith("phi-browser-") and
                    entry.endswith(".tar.gz")):
                continue
            m = NAME_RE.match(entry)
            if not m:
                refuse("%s: the name must be phi-browser-<X.Y.Z>-"
                       "<x86_64|aarch64>.tar.gz" % os.path.join(d, entry))
            arch = m.group(2)
            if arch in found:
                refuse("two tarballs for %s: %s and %s" %
                       (arch, found[arch][0], os.path.join(d, entry)))
            found[arch] = (os.path.join(d, entry), m.group(1), entry)
    return found


def check_all(dirs, only_arch, vm_test=False):
    found = find_tarballs(dirs)
    wanted = (only_arch,) if only_arch else ARCHES
    for arch in wanted:
        if arch not in found:
            refuse("no tarball for %s (a release needs %s; --only-arch "
                   "names the one to publish alone)" %
                   (arch, " and ".join(wanted)))
    extra = sorted(set(found) - set(wanted))
    if extra:
        refuse("a tarball for %s was given but --only-arch %s was named" %
               (", ".join(extra), only_arch))
    versions = sorted({v for _, v, _ in found.values()})
    if len(versions) != 1:
        refuse("the tarballs have different versions: %s" %
               ", ".join(versions))
    for arch in wanted:
        path, version, name = found[arch]
        check_sha_file(path, name)
        check_tarball(path, name, version, arch, vm_test)
    return versions[0], [found[a] for a in wanted]


def check_out(out):
    if os.path.lexists(out) and not (os.path.isdir(out) and
                                     not os.path.islink(out)):
        refuse("%s exists and is not a directory" % out)
    if os.path.isdir(out) and os.listdir(out):
        refuse("%s is not empty" % out)


def publish_text(out, version, files):
    release = os.path.join(out, "release-v" + version)
    attachments = ["VERSION"]
    for _, _, name in files:
        attachments += [name, name + ".sha256"]
    paths = " \\\n    ".join(os.path.join(release, n) for n in attachments)
    return """\
Publishing Phi Browser %(v)s. Nothing here has been run: these are the
commands for you to run by hand, in order. The public repository is
%(repo)s on GitHub (release artefacts only, no source).

1. install.sh is a file of the repository. In your checkout of it:

    cp %(install)s install.sh
    git add install.sh
    git commit -m "install.sh for %(v)s"
    git push

2. The release has the tag v%(v)s and exactly these five attachments
   (VERSION is what "latest" serves to install.sh):

    gh release create v%(v)s --repo %(repo)s --latest \\
        --title "Phi Browser %(v)s" --notes "Phi Browser %(v)s" \\
    %(paths)s

3. Check from another machine (or a throw-away HOME):

    curl -fsSL https://github.com/%(repo)s/releases/latest/download/VERSION
""" % {"v": version, "repo": REPO, "paths": paths,
       "install": os.path.join(out, "repo", "install.sh")}


def copy_out(install_sh, attachments, files):
    """Copies install.sh to |install_sh| (mode 0755) and each tarball and
    its .sha256 file into the directory |attachments|."""
    shutil.copyfile(INSTALL_SH, install_sh)
    os.chmod(install_sh, 0o755)
    for path, _, name in files:
        shutil.copyfile(path, os.path.join(attachments, name))
        shutil.copyfile(path + ".sha256",
                        os.path.join(attachments, name + ".sha256"))


def lay_out(out, version, files):
    release = os.path.join(out, "release-v" + version)
    os.makedirs(os.path.join(out, "repo"), exist_ok=True)
    os.makedirs(release, exist_ok=True)
    with open(os.path.join(release, "VERSION"), "w") as f:
        f.write(version + "\n")
    copy_out(os.path.join(out, "repo", "install.sh"), release, files)
    with open(os.path.join(out, "PUBLISH.txt"), "w") as f:
        f.write(publish_text(out, version, files))


def lay_out_test_root(out, version, files):
    download = os.path.join(out, "releases", "download", "v" + version)
    os.makedirs(download)
    copy_out(os.path.join(out, "install.sh"), download, files)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--out", required=True,
                        help="output directory: new or empty")
    parser.add_argument("--only-arch", choices=ARCHES,
                        help="publish this architecture alone")
    parser.add_argument("--vm-test", action="store_true",
                        help="lay out a test root of VM test packages "
                        "(they carry VM_TEST), never a release")
    parser.add_argument("dirs", nargs="+", metavar="DIR",
                        help="directory with tarballs and .sha256 files")
    args = parser.parse_args(argv)
    out = os.path.abspath(args.out)
    try:
        check_out(out)
        version, files = check_all(args.dirs, args.only_arch, args.vm_test)
        if args.vm_test:
            lay_out_test_root(out, version, files)
        else:
            lay_out(out, version, files)
    except Refused as e:
        print("release_layout: %s" % e, file=sys.stderr)
        return 1
    if args.vm_test:
        print("release_layout: %s: a test root of VM test packages (not a "
              "release), v%s" % (out, version))
        print("release_layout: serve it at an address BASE and install with "
              "PHI_BROWSER_INSTALL_BASE=BASE bash install.sh --version %s" %
              version)
        return 0
    print("release_layout: %s v%s: %s" % (
        out, version, ", ".join(a for a in ARCHES
                                if any(n.endswith("%s.tar.gz" % a)
                                       for _, _, n in files))))
    print("release_layout: the commands for you to run: %s" %
          os.path.join(out, "PUBLISH.txt"))
    return 0


if __name__ == "__main__":
    sys.exit(main())
