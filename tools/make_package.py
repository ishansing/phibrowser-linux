#!/usr/bin/env python3
# Copyright 2026 Phinomenon Inc.
# Licensed under the Apache License, Version 2.0; see the LICENSE file.
"""Copies a framework build's runtime tree and the client library into one
self-contained directory (a package), ready to be archived.

  make_package.py --build-dir DIR --chromium-src DIR --client LIB --out DIR
                  --channel canary|release [--no-strip] [--build-number N]
                  [--tarball DIR | --dev-copy | --vm-test [--tarball DIR]]
                  [--telemetry-config PATH | --no-telemetry]

--channel is required and must be the channel the library's own marker names
(tools/library_channel.py); a release package also needs a library without
the forbidden strings. An open-source library (build-client.py --channel
opensource) makes no package. The package's CHANNEL file records it, and the
launcher `phi-browser` beside chrome (tools/phi-browser.sh.in) names the
canary channel's user data directory (phi-browser-canary) when the caller
gives none; the release launcher names none (the framework's fallback is
phi-browser). The launcher is listed, checksummed and never stripped. Its
channel is written into it too: a copy of it installed as <root>/phi-browser
(no chrome beside it) runs <root>/install.sh --channel <channel> for
`update` and `uninstall`.

The file list is `gn desc <build dir> //chrome:chrome runtime_deps`, not a
guess. Dropped from it because the browser does not read them at run time:
`gen/` (the DevTools front end sources; the browser has them packed in its
.pak files), `pyproto/`, `*.TOC`, `*.info`, `*.runtime_deps`, the framework's
test clients. The build's `chrome_sandbox` is added when the build has it,
as `chrome-sandbox` (the name Chromium looks for beside chrome,
sandbox/linux/suid/client/setuid_sandbox_host.cc), mode 0755, never setuid.
VERSION (one line) holds Phi's version, read from kPhiVersion in
client/phi_version.h of the checkout this script is in. BUILD (one line)
holds the build number given with --build-number N (a package and a VM
test package need it, a development copy refuses it); the library must be
stamped with the same N (build-client.py --stamp-build N) or the package is
refused. The package's ELF
files, the client library among them, are stripped with the framework's
llvm-strip (any architecture) unless --no-strip; the build directory and the
--client file are never touched (tools/upload_symbols.py takes the debug
information from them). The stripped library must still name the channel and
build and have the --client file's build-id, or the package is refused. Every ELF file
the package would ship from the build must be listed in SHIPPED_ELF, the table
tools/upload_symbols.py uploads the symbols of, or the package is refused.
tools/phi-browser-skill/ (with its
SOURCE.json and LINUX-CHANGES.md) is copied to phi-browser-skill/ beside
chrome, as it is: listed, checksummed, never stripped. desktop/ holds the
channel's desktop entry and the Phi icons read from tools/icons/
(tools/desktop_entry.py); a missing icon fails the package; install.sh puts
them under ~/.local/share/applications and ~/.local/share/icons.
install.sh is the checkout's tools/install.sh, unchanged, mode 0755, listed
and checksummed: install.sh makes it the installed copy
<root>/install.sh that `phi-browser update` and `uninstall` run, so the
script and the package are of one version. A development copy carries it
too (the same files and layout), though install.sh never installs one.

A package (neither --dev-copy nor --vm-test) says exactly one of
--telemetry-config PATH and --no-telemetry. --telemetry-config copies the file,
as it is, to phi_telemetry.json beside chrome (mode 0644, listed, checksummed,
in the tarball, never stripped): the client's configuration of usage
reporting, without which nothing is reported. It must be a regular file under 64 KiB holding a JSON object
with analytics_endpoint (https://...), analytics_key (not empty) and
analytics_format "posthog". Its content is never printed: a refusal names the
member and the rule only, and the run says only whether a configuration is
included. Development copies and VM test packages report nothing, so they
refuse --telemetry-config and need neither flag.

--tarball DIR also writes DIR/phi-browser-<version>-<x86_64|aarch64>.tar.gz
(the machine is the packaged chrome's ELF machine) and its .sha256 file. The
archive has one top-level directory named <version> holding the package, its
entries sorted, owner and group 0, no setuid or setgid bit, and no time or file
name in the gzip header, so the same package gives the same bytes.

--dev-copy makes a development copy instead of a package: the copy of the
framework's development (component) build with the development library that
scenario runs drive (`tools/verify.py run --chrome <copy>/chrome`). The same
files and layout, but the library must be the unstamped one (build 0, what
build-client.py builds without --stamp-build; a stamped library is refused),
BUILD says 0, the SHIPPED_ELF check is skipped (a component build ships
hundreds of lib*.so), --tarball is refused, and the directory carries the
file DEV_COPY saying it must not be shipped. A package never uses it.

--vm-test makes an installable package for the VM's retests from the
framework's development (component) build: everything as for a
package (the stamped library, BUILD, stripping, --tarball) except the
SHIPPED_ELF check, which is skipped because the symbols of such a package are
never uploaded. The package root carries the file VM_TEST (not a release,
made from a development build, no symbols uploaded, the client and framework
commits); tools/upload_symbols.py refuses it, tools/release_layout.py lays
it out only as a test root (--vm-test), never into a release, and
tools/install.sh says so at the end of the install. The build directory must
be a component build: its runtime files hold libbase.so, an ELF file that a
release build (static, base linked into chrome) never has; any other build
is refused, so a release build never becomes a test package. Not with
--dev-copy.
"""

import argparse
import gzip
import hashlib
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import tarfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import build_number  # noqa: E402
import framework_base  # noqa: E402
import desktop_entry  # noqa: E402
import library_channel  # noqa: E402

DROP_PREFIXES = ("gen/", "pyproto/")
DROP_SUFFIXES = (".TOC", ".info", ".runtime_deps", ".dwo")
DROP_NAMES = ("libphi_test_client",)
# The build's setuid helper and the name it has in the package: Chromium looks
# for "chrome-sandbox" beside the executable.
SANDBOX_BUILD_NAME = "chrome_sandbox"
SANDBOX_NAME = "chrome-sandbox"
VERSION_FILE = "VERSION"
BUILD_FILE = "BUILD"
# The marker of a development copy (--dev-copy) and its one line.
DEV_COPY_FILE = "DEV_COPY"
DEV_COPY_TEXT = ("This is a development copy (make_package.py --dev-copy), "
                 "not a package: it must not be shipped.")
DEV_BUILD = "0"
# The telemetry configuration of a package (--telemetry-config), beside
# chrome.
TELEMETRY_FILE = "phi_telemetry.json"
# A configuration of this size or more is refused.
TELEMETRY_LIMIT = 64 * 1024
# The marker of a VM test package (--vm-test).
VM_TEST_FILE = "VM_TEST"
# A component build's runtime files hold this shared library; a release
# (static) build links base into chrome and has none (SHIPPED_ELF, the
# release build's whole ELF list, does not name it).
COMPONENT_LIBRARY = "libbase.so"
REPO_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
# What desktop_entry.icons() paths are relative to (tests point it elsewhere).
ICON_ROOT = REPO_ROOT
VERSION_HEADER = os.path.join(
    os.path.dirname(os.path.dirname(os.path.abspath(__file__))),
    "client", "phi_version.h")
VERSION_RE = re.compile(r'kPhiVersion\[\]\s*=\s*"([^"]*)"')
VERSION_FORM = re.compile(r"^\d+\.\d+\.\d+$")
# ELF e_machine -> the machine word of the archive's name.
ELF_MACHINES = {0x3e: "x86_64", 0xb7: "aarch64"}
# The agent skill is a directory of this repository, not a build output: it
# goes in as it is, beside chrome, with no strip step.
SKILL_DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                         "phi-browser-skill")
SKILL_NAME = "phi-browser-skill"
# The install script, carried in the package root.
INSTALL_SCRIPT = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                              "install.sh")
INSTALL_SCRIPT_NAME = "install.sh"
# The launcher: a shell script beside chrome that names the user data
# directory of the channel. Its text comes from the template; the channel is
# decided here, when the package is made, not by the script at run time.
LAUNCHER_NAME = "phi-browser"
LAUNCHER_TEMPLATE = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                                 "phi-browser.sh.in")
# Only the canary launcher names a directory; the release launcher leaves the
# choice to the framework, whose fallback is <config home>/phi-browser
# (chrome/common/chrome_paths_linux.cc).
LAUNCHER_DIRS = {"canary": "phi-browser-canary"}
LAUNCHER_NOTES = {
    "canary": """\
# When the caller names no user data directory it adds one under the config
# home, as Mac's app bundle does through CrProductDirName.""",
    "release": """\
# It adds no user data directory: the framework's default is
# <config home>/phi-browser (chrome/common/chrome_paths_linux.cc).""",
}
# The installed launcher's CHROME_DESKTOP: the name of the desktop entry the
# package carries (desktop_entry.py), one per channel.
LAUNCHER_DESKTOP = {channel: desktop_entry.entry_file_name(channel)
                    for channel in desktop_entry.BASE_NAMES}
# The ELF files a package ships from the build directory: build name ->
# package name. tools/upload_symbols.py uploads the debug files of exactly
# these (and of the client library), so main() refuses a build that would
# ship an ELF file missing here. The list is the first x64 release package's:
# the ten files it stripped, plus the sandbox, which is shipped
# only when the build has it (OPTIONAL_ELF; the release build has none).
SHIPPED_ELF = {
    "chrome": "chrome",
    "chrome_crashpad_handler": "chrome_crashpad_handler",
    SANDBOX_BUILD_NAME: SANDBOX_NAME,
    "libEGL.so": "libEGL.so",
    "libGLESv2.so": "libGLESv2.so",
    "libqt5_shim.so": "libqt5_shim.so",
    "libqt6_shim.so": "libqt6_shim.so",
    "libVkICD_mock_icd.so": "libVkICD_mock_icd.so",
    "libVkLayer_khronos_validation.so": "libVkLayer_khronos_validation.so",
    "libvk_swiftshader.so": "libvk_swiftshader.so",
    "libvulkan.so.1": "libvulkan.so.1",
}
# Shipped only when the build has it (add_sandbox).
OPTIONAL_ELF = (SANDBOX_BUILD_NAME,)
DATA_DIR_BLOCK = re.compile(
    r"^# BEGIN-DATA-DIR\n.*?^# END-DATA-DIR\n", re.M | re.S)


def fail(message):
    sys.exit("make_package: " + message)


def wanted(path):
    return not (path.startswith(DROP_PREFIXES)
                or path.endswith(DROP_SUFFIXES)
                or any(os.path.basename(path).startswith(n)
                       for n in DROP_NAMES))


def select_files(lines, build_dir):
    """The sorted relative paths of the files |lines| (runtime_deps output)
    name under |build_dir|, directories expanded, build-only files dropped.
    Fails on a listed path that does not exist."""
    found = set()
    for line in lines:
        rel = os.path.normpath(line.strip())
        if not line.strip():
            continue
        full = os.path.join(build_dir, rel)
        if os.path.isdir(full):
            for root, _, names in os.walk(full):
                for name in names:
                    found.add(os.path.relpath(os.path.join(root, name),
                                              build_dir))
        elif os.path.exists(full):
            found.add(rel)
        else:
            fail("runtime dependency %s is not in %s (build chrome first)" % (
                rel, build_dir))
    chosen = sorted(path for path in found if wanted(path))
    if not chosen:
        fail("no runtime files selected")
    return chosen


def check_channel(library, channel):
    """Fails unless |library| is a |channel| library (and, for release, has
    none of the forbidden strings)."""
    actual = library_channel.library_channel(library)
    if actual is None:
        fail("%s names no channel (no PHI-CLIENT-CHANNEL marker, or "
             "two different ones)" % library)
    if actual != channel:
        fail("%s is a %s library, not a %s one" % (library, actual, channel))
    if channel == "release":
        found = library_channel.forbidden_strings(library)
        if found:
            fail("%s is offered as release but carries %s" % (
                library, ", ".join(found)))


def read_version(header=VERSION_HEADER):
    """Phi's version: the kPhiVersion constant of |header| (the checkout's
    client/phi_version.h), the one place the client names it."""
    try:
        with open(header) as f:
            found = VERSION_RE.search(f.read())
    except OSError as error:
        fail("cannot read %s: %s" % (header, error))
    if not found:
        fail("no kPhiVersion in %s" % header)
    if not VERSION_FORM.match(found.group(1)):
        fail("kPhiVersion %r in %s is not <major>.<minor>.<patch>" % (
            found.group(1), header))
    return found.group(1)


def check_build(library, number):
    """Fails unless |library| is stamped with the build number |number|
    (build-client.py --stamp-build)."""
    stamped = build_number.library_build(library)
    if stamped is None:
        fail("%s carries no %s<number> marker: build it with "
             "build-client.py --stamp-build N" % (
                 library, build_number.MARKER_PREFIX.decode()))
    if stamped != number:
        fail("%s is stamped with build %s but --build-number is %s (build "
             "the library again with --stamp-build %s, or pass "
             "--build-number %s)" % (library, stamped, number, number,
                                     stamped))


def check_build_number(given):
    """|given| (--build-number) when it can number a package, else fails."""
    if given is None:
        fail("a package and a VM test package need --build-number N, the "
             "number of this package (the library carries the same N: "
             "build-client.py --stamp-build N)")
    try:
        return build_number.stamp_number(given)
    except SystemExit as error:
        fail("--build-number: " + str(error))


def check_dev_build(library):
    """Fails unless |library| is the unstamped development library (marker
    build 0), the only one a development copy takes (its BUILD says 0)."""
    stamped = build_number.library_build(library)
    if stamped is None:
        fail("%s carries no %s<number> marker" % (
            library, build_number.MARKER_PREFIX.decode()))
    if stamped != DEV_BUILD:
        fail("%s is stamped with build %s: --dev-copy takes the development "
             "library (build %s); make a package without --dev-copy" % (
                 library, stamped, DEV_BUILD))


def check_library(library, channel, number, dev_copy):
    """The marker checks of the client library, on the --client file before
    the package is made and on the stripped copy in it."""
    check_channel(library, channel)
    if dev_copy:
        check_dev_build(library)
    else:
        check_build(library, number)


def write_dev_copy(out):
    """Writes <out>/DEV_COPY (one line) and returns its name."""
    with open(os.path.join(out, DEV_COPY_FILE), "w") as f:
        f.write(DEV_COPY_TEXT + "\n")
    return DEV_COPY_FILE


def check_component_build(build, rels):
    """Fails unless |rels| (build-relative runtime files) hold the ELF file
    COMPONENT_LIBRARY: --vm-test takes a component build only."""
    if not (COMPONENT_LIBRARY in rels
            and is_elf(os.path.join(build, COMPONENT_LIBRARY))):
        fail("%s is not a component build (its runtime files hold no ELF "
             "%s): --vm-test takes the framework's development build only; "
             "a release build is packaged without --vm-test" % (
                 build, COMPONENT_LIBRARY))


def source_commits():
    """(client commit, framework commit): this checkout's HEAD and the
    framework commit its checkout description names
    (tools/framework_base.py)."""
    done = subprocess.run(["git", "-C", REPO_ROOT, "rev-parse", "HEAD"],
                          capture_output=True, text=True)
    if done.returncode:
        fail("cannot read the client commit: " + done.stderr.strip())
    try:
        framework = framework_base.read_lock().get("commit")
    except framework_base.FrameworkBaseError as error:
        fail(str(error))
    if not framework:
        fail("%s names no commit" % framework_base.CHECKOUT_FILE)
    return done.stdout.strip(), framework


def vm_test_text(number, client, framework):
    return ("This is a VM test build (make_package.py --vm-test), not a "
            "release.\n"
            "It is made from the framework's development (component) build; "
            "no symbols of it are uploaded.\n"
            "build %s\nclient %s\nframework %s\n" % (
                number, client, framework))


def write_vm_test(out, number, commits):
    """Writes <out>/VM_TEST and returns its name."""
    with open(os.path.join(out, VM_TEST_FILE), "w") as f:
        f.write(vm_test_text(number, *commits))
    return VM_TEST_FILE


def write_build(out, number):
    """Writes <out>/BUILD (one line) and returns its name."""
    with open(os.path.join(out, BUILD_FILE), "w") as f:
        f.write(number + "\n")
    return BUILD_FILE


def write_version(out, version):
    """Writes <out>/VERSION (one line) and returns its name."""
    with open(os.path.join(out, VERSION_FILE), "w") as f:
        f.write(version + "\n")
    return VERSION_FILE


def check_telemetry_flags(args):
    """A package says exactly one of --telemetry-config and --no-telemetry, so
    that none goes out without its configuration by oversight. A development
    copy and a VM test package report nothing: no configuration for them."""
    given = args.telemetry_config is not None
    mode = ("--dev-copy" if args.dev_copy
            else "--vm-test" if args.vm_test else None)
    if mode:
        if given:
            fail("--telemetry-config with %s: it reports nothing" % mode)
    elif given == args.no_telemetry:
        fail("a package needs exactly one of --telemetry-config PATH and "
             "--no-telemetry")


def read_telemetry_config(path):
    """The bytes of the telemetry configuration at |path|, checked. It holds
    the project's key: no message here says a value, the path or a parser's
    words about the text."""
    def refuse(rule):
        fail("--telemetry-config: " + rule)

    # Before opening: opening a pipe would wait for a writer.
    if not os.path.isfile(path):
        refuse("not a regular file")
    try:
        with open(path, "rb") as f:
            data = f.read(TELEMETRY_LIMIT)
    except OSError:
        refuse("cannot be read")
    if len(data) >= TELEMETRY_LIMIT:
        refuse("must be under %d KiB" % (TELEMETRY_LIMIT // 1024))
    def no_constant(_):
        # NaN and Infinity are not JSON; the client's reader refuses them.
        raise ValueError

    try:
        config = json.loads(data.decode("utf-8"), parse_constant=no_constant)
    except (ValueError, RecursionError):
        config = None
    if not isinstance(config, dict):
        refuse("not a JSON object")
    endpoint = config.get("analytics_endpoint")
    if not (isinstance(endpoint, str) and endpoint.startswith("https://")):
        refuse("analytics_endpoint must start with https://")
    key = config.get("analytics_key")
    if not (isinstance(key, str) and key):
        refuse("analytics_key must be a non-empty string")
    if config.get("analytics_format") != "posthog":
        refuse('analytics_format must be "posthog"')
    return data


def write_telemetry(out, config):
    """Writes the bytes |config| to <out>/phi_telemetry.json (mode 0644) and
    returns its name."""
    path = os.path.join(out, TELEMETRY_FILE)
    with open(path, "wb") as f:
        f.write(config)
    os.chmod(path, 0o644)
    return TELEMETRY_FILE


def add_sandbox(build, out):
    """Copies the build's chrome_sandbox, if it has one, to <out>/chrome-sandbox
    (mode 0755, never setuid) and returns the package paths added."""
    source = os.path.join(build, SANDBOX_BUILD_NAME)
    if not os.path.exists(source):
        return []
    target = os.path.join(out, SANDBOX_NAME)
    shutil.copy2(source, target)
    os.chmod(target, 0o755)
    return [SANDBOX_NAME]


def elf_arch(path):
    """x86_64 or aarch64, from the ELF machine of |path| (not the host's)."""
    with open(path, "rb") as f:
        header = f.read(20)
    if len(header) < 20 or header[:4] != b"\x7fELF":
        fail("%s is not an ELF file" % path)
    order = {1: "<", 2: ">"}.get(header[5])
    if not order:
        fail("%s has an unknown ELF byte order" % path)
    machine = struct.unpack(order + "H", header[18:20])[0]
    if machine not in ELF_MACHINES:
        fail("%s has ELF machine 0x%x: only x86_64 and aarch64 are packaged" %
             (path, machine))
    return ELF_MACHINES[machine]


def write_tarball(package, version, dest):
    """Writes <dest>/phi-browser-<version>-<arch>.tar.gz of the package
    directory (one top-level directory <version>) and its .sha256 file, and
    returns the archive's path. Refuses to replace an archive."""
    arch = elf_arch(os.path.join(package, "chrome"))
    path = os.path.join(dest, "phi-browser-%s-%s.tar.gz" % (version, arch))
    os.makedirs(dest, exist_ok=True)
    return write_archive(package, version, path)


def write_archive(package, top, path, mtime=None):
    """Writes |path|, a .tar.gz of the directory |package| as the one
    top-level directory |top|, and |path|.sha256; returns |path|. The same
    directory gives the same bytes: sorted, owner 0, no time in the gzip
    header, every member's time |mtime| when given. Refuses to replace an
    archive."""
    name = os.path.basename(path)
    if os.path.exists(path) or os.path.exists(path + ".sha256"):
        fail("%s exists" % path)
    entries = []
    for root, dirs, names in os.walk(package):
        for entry in dirs + names:
            full = os.path.join(root, entry)
            entries.append((os.path.relpath(full, package), full))
    entries.sort()
    with open(path, "wb") as raw:
        # No file name and no time in the gzip header: the same package gives
        # the same bytes.
        with gzip.GzipFile(filename="", mode="wb", fileobj=raw, mtime=0) as gz:
            with tarfile.open(fileobj=gz, mode="w",
                              format=tarfile.PAX_FORMAT) as tar:
                for rel, full in [("", package)] + entries:
                    info = tar.gettarinfo(full, os.path.join(top, rel)
                                          .rstrip("/"))
                    if mtime is not None:
                        info.mtime = mtime
                    info.uid = info.gid = 0
                    info.uname = info.gname = ""
                    info.mode &= 0o777
                    if info.isfile():
                        with open(full, "rb") as f:
                            tar.addfile(info, f)
                    elif info.isdir():
                        tar.addfile(info)
                    else:
                        fail("%s is neither a file nor a directory" % full)
    with open(path + ".sha256", "w") as f:
        f.write("%s  %s\n" % (sha256(path), name))
    return path


def write_channel(out, channel):
    with open(os.path.join(out, "CHANNEL"), "w") as f:
        f.write(channel + "\n")


def launcher_text(channel):
    with open(LAUNCHER_TEMPLATE) as f:
        template = f.read()
    if channel in LAUNCHER_DIRS:
        text = template.replace("# BEGIN-DATA-DIR\n", "").replace(
            "# END-DATA-DIR\n", "").replace("@DATA_DIR@",
                                            LAUNCHER_DIRS[channel])
    else:
        text = DATA_DIR_BLOCK.sub("", template)
    return (text.replace("@NOTE@", LAUNCHER_NOTES[channel])
            .replace("@CHANNEL@", channel)
            .replace("@DESKTOP@", LAUNCHER_DESKTOP[channel])
            .replace("@NAME@", desktop_entry.base_name(channel))
            .replace("@MENU_NAME@", desktop_entry.MENU_NAMES[channel]))


def write_launcher(out, channel):
    """Writes the launcher into |out| (mode 0755) and returns its name."""
    path = os.path.join(out, LAUNCHER_NAME)
    with open(path, "w") as f:
        f.write(launcher_text(channel))
    os.chmod(path, 0o755)
    return LAUNCHER_NAME


def add_install_script(out):
    """Copies the checkout's tools/install.sh into |out| (mode 0755) and
    returns its name."""
    path = os.path.join(out, INSTALL_SCRIPT_NAME)
    shutil.copyfile(INSTALL_SCRIPT, path)
    os.chmod(path, 0o755)
    return INSTALL_SCRIPT_NAME


def icon_sources(channel):
    """[(source path, theme path)] of the channel's icons, read from the
    repository's icon directory; fails on a missing icon file."""
    found = []
    for source, rel in desktop_entry.icons(channel):
        full = os.path.join(ICON_ROOT, source)
        if not os.path.isfile(full):
            fail("no icon %s in %s (the repository's icon directory)"
                 % (source, ICON_ROOT))
        found.append((full, rel))
    return found


def add_desktop(out, channel):
    """Writes the channel's desktop entry (Exec still holding the
    placeholder install.sh fills in) and copies the repository's icons into
    <out>/desktop/, all mode 0644; returns their package paths, sorted.
    Fails on a missing icon file."""
    top = os.path.join(out, desktop_entry.PACKAGE_DIR)
    written = []
    for full, rel in icon_sources(channel):
        target = os.path.join(top, rel)
        os.makedirs(os.path.dirname(target), exist_ok=True)
        shutil.copyfile(full, target)
        written.append(target)
    target = os.path.join(top, desktop_entry.entry_file_name(channel))
    with open(target, "w", encoding="ascii") as f:
        f.write(desktop_entry.entry_text(channel))
    written.append(target)
    for target in written:
        os.chmod(target, 0o644)
    return sorted(os.path.relpath(target, out) for target in written)


def is_elf(path):
    with open(path, "rb") as f:
        return f.read(4) == b"\x7fELF"


def sha256(path):
    digest = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            digest.update(block)
    return digest.hexdigest()


def add_skill(out, skill_dir):
    """Copies |skill_dir| to <out>/phi-browser-skill and returns the package
    paths of its files, sorted."""
    if not os.path.isdir(skill_dir):
        fail("no skill directory %s" % skill_dir)
    target = os.path.join(out, SKILL_NAME)
    shutil.copytree(skill_dir, target)
    return sorted(os.path.join(SKILL_NAME, os.path.relpath(
        os.path.join(root, name), target))
                  for root, _, names in os.walk(target) for name in names)


def strip_candidates(files):
    """The files of |files| that may be stripped (the ELF ones among them
    are): not the files this tool writes itself, not the skill, not
    desktop/."""
    return [rel for rel in files
            if rel not in ("CHANNEL", VERSION_FILE,
                           BUILD_FILE, DEV_COPY_FILE, VM_TEST_FILE,
                           LAUNCHER_NAME, INSTALL_SCRIPT_NAME, TELEMETRY_FILE)
            and not rel.startswith((SKILL_NAME + "/",
                                    desktop_entry.PACKAGE_DIR + "/"))]


def check_stripped_library(source, packaged, channel, number, dev_copy):
    """Fails unless the stripped library |packaged| still passes the checks
    of the --client file |source| and has its build-id: what the symbol
    upload and a user's crash report go by."""
    check_library(packaged, channel, number, dev_copy)
    # Here, not at the top: upload_symbols imports this module.
    import upload_symbols
    try:
        wanted_id = upload_symbols.read_elf(source)[1]
        packaged_id = upload_symbols.read_elf(packaged)[1]
    except upload_symbols.Refused as error:
        fail(str(error))
    if wanted_id is None or packaged_id != wanted_id:
        fail("%s has build-id %s, %s has %s: the packaged library must keep "
             "the build-id of the --client file" % (
                 packaged, packaged_id, source, wanted_id))


def check_shipped_elf(build, rels):
    """Fails, naming the file, when one of |rels| (build-relative) is an ELF
    file that SHIPPED_ELF does not list: its symbols would not be
    uploaded."""
    for rel in rels:
        if rel not in SHIPPED_ELF and is_elf(os.path.join(build, rel)):
            fail("%s is an ELF file the package would ship but SHIPPED_ELF "
                 "in tools/make_package.py does not list it (add it, so "
                 "tools/upload_symbols.py uploads its symbols)" % rel)


def write_checksums(out, files):
    with open(os.path.join(out, "SHA256SUMS"), "w") as f:
        for rel in sorted(files):
            f.write("%s  %s\n" % (sha256(os.path.join(out, rel)), rel))


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--build-dir", required=True)
    parser.add_argument("--chromium-src", required=True,
                        help="the framework checkout (gn, llvm-strip); "
                        "the icons come from tools/icons/")
    parser.add_argument("--client", required=True)
    parser.add_argument("--out", required=True)
    parser.add_argument("--channel", required=True,
                        choices=library_channel.PACKAGE_CHANNELS)
    parser.add_argument("--build-number", metavar="N",
                        help="the number of this package, a whole number of "
                        "1 or more; the library must be stamped with it "
                        "(build-client.py --stamp-build N). Needed for a "
                        "package and --vm-test, refused with --dev-copy")
    parser.add_argument("--no-strip", action="store_true")
    parser.add_argument("--tarball", metavar="DIR",
                        help="also write DIR/phi-browser-<version>-<arch>"
                        ".tar.gz and its .sha256")
    parser.add_argument("--dev-copy", action="store_true",
                        help="make a development copy of a component build "
                        "for scenario runs, not a package: takes the "
                        "unstamped library (build 0), skips the SHIPPED_ELF "
                        "check, writes DEV_COPY; no --tarball")
    parser.add_argument("--vm-test", action="store_true",
                        help="make a package for the VM's retests from a "
                        "component build: takes the stamped library, skips "
                        "the SHIPPED_ELF check, writes VM_TEST; never a "
                        "release")
    parser.add_argument("--telemetry-config", metavar="PATH",
                        help="copy this file into the package as "
                        "phi_telemetry.json: where and with what key it "
                        "reports usage")
    parser.add_argument("--no-telemetry", action="store_true",
                        help="a package without phi_telemetry.json, which "
                        "reports nothing")
    args = parser.parse_args()
    try:
        framework_base.require_checkout("tools/make_package.py")
    except framework_base.FrameworkBaseError as error:
        fail(str(error))
    if args.dev_copy and args.tarball:
        fail("--tarball with --dev-copy: a development copy is never an "
             "archive to hand out")
    if args.dev_copy and args.build_number is not None:
        fail("--build-number with --dev-copy: a development copy is build "
             "%s" % DEV_BUILD)
    if args.vm_test and args.dev_copy:
        fail("--vm-test with --dev-copy: a VM test package is a package "
             "(stamped library, BUILD); a development copy is not")
    check_telemetry_flags(args)
    telemetry_bytes = None
    if args.telemetry_config is not None:
        telemetry_bytes = read_telemetry_config(args.telemetry_config)
    version = read_version()
    number = DEV_BUILD if args.dev_copy else check_build_number(
        args.build_number)
    check_library(args.client, args.channel, number, args.dev_copy)
    build = os.path.abspath(args.build_dir)
    if os.path.exists(args.out) and os.listdir(args.out):
        fail("%s exists and is not empty" % args.out)
    listing = subprocess.run(
        ["gn", "desc", build, "//chrome:chrome", "runtime_deps"],
        cwd=args.chromium_src, capture_output=True, text=True)
    if listing.returncode:
        fail("gn desc failed: " + listing.stderr.strip())
    files = select_files(listing.stdout.splitlines(), build)
    icon_sources(args.channel)  # a missing icon fails here
    commits = None
    if args.vm_test:
        check_component_build(build, files)
        commits = source_commits()
    elif not args.dev_copy:
        check_shipped_elf(build, files)
    strip = os.path.join(args.chromium_src,
                         "third_party/llvm-build/Release+Asserts/bin/llvm-strip")
    if not args.no_strip and not os.path.exists(strip):
        fail("no %s" % strip)
    os.makedirs(args.out, exist_ok=True)
    for rel in files:
        target = os.path.join(args.out, rel)
        os.makedirs(os.path.dirname(target), exist_ok=True)
        shutil.copy2(os.path.join(build, rel), target)
    shutil.copy2(args.client, os.path.join(args.out, "libphi_client.so"))
    files.append("libphi_client.so")
    write_channel(args.out, args.channel)
    files.append("CHANNEL")
    files.append(write_version(args.out, version))
    files.append(write_build(args.out, number))
    if args.dev_copy:
        files.append(write_dev_copy(args.out))
    if args.vm_test:
        files.append(write_vm_test(args.out, number, commits))
    files += add_sandbox(build, args.out)
    if telemetry_bytes is not None:
        files.append(write_telemetry(args.out, telemetry_bytes))
    files.append(write_launcher(args.out, args.channel))
    files.append(add_install_script(args.out))
    files += add_skill(args.out, SKILL_DIR)
    files += add_desktop(args.out, args.channel)
    stripped = 0
    if not args.no_strip:
        for rel in strip_candidates(files):
            target = os.path.join(args.out, rel)
            if is_elf(target):
                subprocess.run([strip, "--strip-unneeded", target], check=True)
                stripped += 1
        check_stripped_library(
            args.client, os.path.join(args.out, "libphi_client.so"),
            args.channel, number, args.dev_copy)
    total = sum(os.path.getsize(os.path.join(args.out, rel)) for rel in files)
    print("make_package: %d files, %d stripped, %.1f MB in %s" % (
        len(files), stripped, total / 1e6, args.out))
    write_checksums(args.out, files)
    print("make_package: telemetry configuration %s" % (
        "not included" if telemetry_bytes is None else "included"))
    if args.tarball:
        tarball = write_tarball(args.out, version, args.tarball)
        print("make_package: %s" % tarball)


if __name__ == "__main__":
    main()
