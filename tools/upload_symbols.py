#!/usr/bin/env python3
# Copyright 2026 Phinomenon Inc.
# Licensed under the Apache License, Version 2.0; see the LICENSE file.
"""Uploads the debug files of one release build to Sentry.

  upload_symbols.py --build-dir DIR --client LIB [--package DIR]
                    [--sentry PATH] [--preview] [--record FILE]

The files are the unstripped ELF files a package ships, SHIPPED_ELF of
tools/make_package.py (the one table; make_package.py refuses a build that
would ship an ELF file missing there), taken from --build-dir, plus --client
(the stamped library, build-client.py --stamp-build). Each must exist and
have a build-id and debug information; with --package (the unpacked package
directory) each packaged copy must have the same build-id, or the package
was not made from this build, and a package that carries VM_TEST (a VM test
package, make_package.py --vm-test) is refused: its symbols are never
uploaded. Any refusal names the file and runs nothing.

It prints one line per file, "<name in the package> <x86_64|aarch64>
<build-id>"; --record FILE writes the same lines to FILE once the upload
succeeded (a preview writes none). Then it runs, in a new empty directory
that is removed after,

  SENTRY_CLI_NO_TELEMETRY=1 sentry debug-files upload --wait <files>

(--preview: --no-upload in place of --wait: nothing is sent). The Sentry
organisation and project are the sentry command's own variables SENTRY_ORG
and SENTRY_PROJECT, taken from the environment; when either is not set the
tool stops before anything else and names it. The command is
--sentry or `sentry` on PATH; its exit code is this tool's. Sources are
never uploaded: there is no option that passes --include-sources. Sentry
matches a crash's modules by build-id, so the x64 and arm64 builds go to the
same project, one run per architecture's build directory.
"""

import argparse
import os
import shutil
import struct
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import make_package  # noqa: E402

SENTRY_ENV = {"SENTRY_CLI_NO_TELEMETRY": "1"}
# Where the files go: the sentry command's own variables, set by the caller.
TARGET_VARIABLES = {"SENTRY_ORG": "organisation", "SENTRY_PROJECT": "project"}
CLIENT_NAME = "libphi_client.so"


class Refused(Exception):
    pass


# ELF constants (System V gABI).
SHT_NOTE = 7
SHT_NOBITS = 8
NT_GNU_BUILD_ID = 3
DEBUG_SECTIONS = (b".debug_info", b".zdebug_info")


def refuse(message):
    raise Refused(message)


def read_at(f, offset, size, path):
    f.seek(offset)
    data = f.read(size)
    if len(data) != size:
        refuse("%s is cut short (an ELF read past its end)" % path)
    return data


def read_elf(path):
    """(machine word, build-id hex or None, has debug information) of the
    ELF file |path|, from its header, section headers and notes; refuses a
    file that is missing or not ELF."""
    if not os.path.isfile(path):
        refuse("%s does not exist" % path)
    with open(path, "rb") as f:
        ident = f.read(64)
        if len(ident) < 52 or ident[:4] != b"\x7fELF":
            refuse("%s is not an ELF file" % path)
        wide = {1: False, 2: True}.get(ident[4])
        order = {1: "<", 2: ">"}.get(ident[5])
        if wide is None or order is None:
            refuse("%s has an unknown ELF class or byte order" % path)
        if wide and len(ident) < 64:
            refuse("%s is cut short (no whole ELF64 header)" % path)
        machine = struct.unpack_from(order + "H", ident, 18)[0]
        if wide:
            shoff, = struct.unpack_from(order + "Q", ident, 0x28)
            shentsize, shnum, shstrndx = struct.unpack_from(
                order + "HHH", ident, 0x3a)
            section = order + "IIQQQQIIQQ"
        else:
            shoff, = struct.unpack_from(order + "I", ident, 0x20)
            shentsize, shnum, shstrndx = struct.unpack_from(
                order + "HHH", ident, 0x2e)
            section = order + "IIIIIIIIII"
        if machine not in make_package.ELF_MACHINES:
            refuse("%s has ELF machine 0x%x: only x86_64 and aarch64 are "
                   "shipped" % (path, machine))
        sections = []
        if shoff:
            if shentsize < struct.calcsize(section):
                refuse("%s has a section header size of %d" % (path,
                                                               shentsize))
            first = struct.unpack(section, read_at(
                f, shoff, struct.calcsize(section), path))
            # Extended numbering: the real count and string table index are
            # in section 0 when they do not fit the header.
            shnum = shnum or first[5]
            if shstrndx == 0xffff:
                shstrndx = first[6]
            for index in range(shnum):
                sections.append(struct.unpack(section, read_at(
                    f, shoff + index * shentsize, struct.calcsize(section),
                    path)))
        # (name, type, flags, addr, offset, size, ...) in both classes.
        names = b""
        if sections and shstrndx < len(sections):
            strtab = sections[shstrndx]
            names = read_at(f, strtab[4], strtab[5], path)
        build_id = None
        debug = False
        for entry in sections:
            name = names[entry[0]:names.find(b"\0", entry[0])]
            kind, offset, size = entry[1], entry[4], entry[5]
            if name in DEBUG_SECTIONS and kind != SHT_NOBITS and size:
                debug = True
            if kind == SHT_NOTE and build_id is None:
                build_id = find_build_id(read_at(f, offset, size, path),
                                         order)
    return make_package.ELF_MACHINES[machine], build_id, debug


def find_build_id(notes, order):
    """The GNU build-id in a note section's bytes, as hex, or None."""
    at = 0
    while at + 12 <= len(notes):
        namesz, descsz, kind = struct.unpack_from(order + "III", notes, at)
        name_at = at + 12
        desc_at = name_at + (namesz + 3) // 4 * 4
        if (kind == NT_GNU_BUILD_ID and
                notes[name_at:name_at + namesz] == b"GNU\0" and descsz):
            return notes[desc_at:desc_at + descsz].hex()
        at = desc_at + (descsz + 3) // 4 * 4
    return None


def check_files(files, package):
    """[(name, machine, build-id)] of |files|; refuses, naming the file, one
    that is missing, not ELF, without a build-id or without debug
    information, and with |package| one whose packaged copy is missing or
    has another build-id."""
    lines = []
    for name, path in files:
        machine, build_id, debug = read_elf(path)
        if not build_id:
            refuse("%s has no build-id: Sentry could not match it to a "
                   "crash" % path)
        if not debug:
            refuse("%s has no debug information (is it stripped?): give "
                   "the unstripped file of the build" % path)
        if package:
            packaged = os.path.join(package, name)
            if not os.path.isfile(packaged):
                refuse("the package has no %s" % packaged)
            packaged_id = read_elf(packaged)[1]
            if packaged_id != build_id:
                refuse("%s has build-id %s but %s has %s: the package was "
                       "not made from this build" % (
                           packaged, packaged_id, path, build_id))
        lines.append("%s %s %s" % (name, machine, build_id))
    return lines


def shipped_files(build, client):
    """[(package name, unstripped path)]: SHIPPED_ELF from |build| (an
    optional entry only when the build has it), then the client."""
    files = []
    for build_name, name in make_package.SHIPPED_ELF.items():
        path = os.path.join(build, build_name)
        if (build_name in make_package.OPTIONAL_ELF
                and not os.path.exists(path)):
            continue
        files.append((name, path))
    files.append((CLIENT_NAME, client))
    return files


def run_sentry(sentry, preview, paths):
    """Runs the upload in a new empty directory and returns its exit code."""
    mode = "--no-upload" if preview else "--wait"
    env = dict(os.environ, **SENTRY_ENV)
    work = tempfile.mkdtemp(prefix="upload_symbols.")
    try:
        return subprocess.run([sentry, "debug-files", "upload", mode] + paths,
                              cwd=work, env=env, check=False).returncode
    finally:
        shutil.rmtree(work)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0],
                                     allow_abbrev=False)
    parser.add_argument("--build-dir", required=True)
    parser.add_argument("--client", required=True)
    parser.add_argument("--package")
    parser.add_argument("--sentry")
    parser.add_argument("--preview", action="store_true")
    parser.add_argument("--record")
    args = parser.parse_args(argv)
    files = shipped_files(os.path.abspath(args.build_dir),
                          os.path.abspath(args.client))
    sentry = args.sentry or shutil.which("sentry")
    try:
        for name, what in TARGET_VARIABLES.items():
            if not os.environ.get(name):
                refuse("set %s (the Sentry %s)" % (name, what))
        if not sentry or not os.access(sentry, os.X_OK):
            refuse("no sentry command (%s): give it with --sentry" % (
                args.sentry or "not on PATH"))
        if args.package and os.path.exists(os.path.join(
                args.package, make_package.VM_TEST_FILE)):
            refuse("%s carries %s: a VM test package is never a release and "
                   "its symbols are not uploaded" % (
                       args.package, make_package.VM_TEST_FILE))
        lines = check_files(files, args.package)
    except Refused as error:
        print("upload_symbols: %s" % error, file=sys.stderr)
        return 1
    for line in lines:
        print(line)
    sys.stdout.flush()
    rc = run_sentry(sentry, args.preview, [path for _, path in files])
    if rc == 0 and args.record and not args.preview:
        with open(args.record, "w") as f:
            f.write("".join(line + "\n" for line in lines))
    return rc


if __name__ == "__main__":
    sys.exit(main())
