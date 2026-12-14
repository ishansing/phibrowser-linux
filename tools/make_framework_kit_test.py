#!/usr/bin/env python3
# Copyright 2026 Phinomenon Inc.
# Licensed under the Apache License, Version 2.0; see the LICENSE file.
"""Tests of make_framework_kit.py.

Run: python3 tools/make_framework_kit_test.py

Each test writes a tiny package (an ELF header stub as chrome, a few
framework files and every client member) and a stand-in for the framework
checkout (a git repository with the three interface headers and
chrome/VERSION), then runs the script as a command.
"""

import gzip
import hashlib
import io
import json
import os
import shutil
import struct
import subprocess
import sys
import tarfile
import tempfile
import unittest

TOOLS_DIR = os.path.dirname(os.path.abspath(__file__))
SCRIPT = os.path.join(TOOLS_DIR, "make_framework_kit.py")
sys.path.insert(0, TOOLS_DIR)

import framework_base  # noqa: E402

TOP = "phi-browser-framework-linux-x64"
API = "chrome/browser/phinomenon/phi_framework/"
MARKER = "telemetry-marker-5b1e"
VERSION = "158.0.8127.127"


def elf(machine):
    """A 64-byte ELF header of a little-endian 64-bit file of |machine|."""
    header = bytearray(64)
    header[:6] = b"\x7fELF\x02\x01"
    header[18:20] = struct.pack("<H", machine)
    return bytes(header)


def sha256(data):
    return hashlib.sha256(data).hexdigest()


class KitTest(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp(prefix="make_framework_kit_test.")
        self.addCleanup(shutil.rmtree, self.dir)
        self.package = os.path.join(self.dir, "package")
        self.src = os.path.join(self.dir, "src")
        self.out = os.path.join(self.dir, "kit")
        self.framework_files = {
            "chrome": elf(0x3e) + b"\0version " + VERSION.encode() + b"\0",
            "chrome-sandbox": elf(0x3e),
            "resources.pak": b"pak\n",
            "locales/en-US.pak": b"en\n",
        }
        self.client_files = {
            "libphi_client.so": elf(0x3e),
            "CHANNEL": b"canary\n", "VERSION": b"0.1.4\n", "BUILD": b"0\n",
            "phi_telemetry.json": ('{"analytics_key": "%s"}' % MARKER)
            .encode(),
            "phi-browser": b"#!/bin/sh\n", "install.sh": b"#!/bin/sh\n",
            "phi-browser-skill/SKILL.md": b"skill\n",
            "desktop/phi-browser-canary.desktop": b"[Desktop Entry]\n",
        }
        self.write_package()
        self.headers = {
            "phi_framework_api.h":
            b"inline constexpr uint32_t kPhiFrameworkAbiVersion = 14;\n",
            "phi_linux_shell_api.h":
            b"inline constexpr uint32_t kPhiLinuxShellAbiVersion = 31;\n",
            "phi_ids.h": b"// ids\n"}
        for name, data in self.headers.items():
            self.put(self.src, API + name, data)
        self.put(self.src, "chrome/VERSION",
                 b"MAJOR=158\nMINOR=0\nBUILD=8127\nPATCH=127\n")
        self.git("init", "-q")
        self.git("add", "-A")
        self.git("commit", "-q", "-m", "framework")
        self.commit = self.git("rev-parse", "HEAD")
        self.lock = os.path.join(self.dir, "framework.lock")
        self.write_lock()

    def put(self, root, rel, data):
        path = os.path.join(root, rel)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "wb") as f:
            f.write(data)

    def git(self, *args):
        return subprocess.run(
            ["git", "-C", self.src, "-c", "user.name=test",
             "-c", "user.email=test@example.com"] + list(args),
            check=True, capture_output=True, text=True).stdout.strip()

    def write_package(self, extra=None):
        files = dict(self.framework_files, **self.client_files)
        files.update(extra or {})
        for rel, data in files.items():
            self.put(self.package, rel, data)
        self.put(self.package, "SHA256SUMS", "".join(
            "%s  %s\n" % (sha256(data), rel)
            for rel, data in sorted(files.items())).encode())

    def write_lock(self, **fields):
        lock = {"chromium_src": self.src, "commit": self.commit,
                "abi_version": 14, "linux_shell_abi_version": 31}
        lock.update(fields)
        framework_base.write_lock_pair(self.lock, lock)

    def run_kit(self, *args, out=None, arch="x64"):
        return subprocess.run(
            [sys.executable, "-B", SCRIPT, "--package", self.package,
             "--chromium-src", self.src, "--arch", arch, "--out",
             out or self.out, "--lock", self.lock] + list(args),
            capture_output=True, text=True)

    def made(self, *args):
        result = self.run_kit(*args)
        self.assertEqual(0, result.returncode, result.stderr)
        self.output = result.stdout + result.stderr
        return os.path.join(self.out, TOP + ".tar.gz")

    def members(self, tarball):
        """{name: bytes or None for a directory} of the kit."""
        with tarfile.open(tarball, "r:gz") as tar:
            return {m.name: tar.extractfile(m).read() if m.isfile() else None
                    for m in tar.getmembers()}

    def assertRefused(self, result, *words):
        self.assertEqual(1, result.returncode, result.stdout)
        self.assertTrue(result.stderr.startswith("make_framework_kit: "),
                        result.stderr)
        self.assertEqual(1, len(result.stderr.splitlines()), result.stderr)
        for word in words:
            self.assertIn(word, result.stderr)
        self.assertFalse(os.path.exists(os.path.join(self.out,
                                                     TOP + ".tar.gz")))

    def test_the_kit_holds_the_framework_files_and_no_client_member(self):
        members = self.members(self.made())
        files = {name[len(TOP) + 1:] for name, data in members.items()
                 if data is not None}
        self.assertEqual(
            {"chrome", "chrome-sandbox", "resources.pak", "locales/en-US.pak",
             "include/" + API + "phi_framework_api.h",
             "include/" + API + "phi_linux_shell_api.h",
             "include/" + API + "phi_ids.h",
             "phi-framework.json", "SHA256SUMS"}, files)
        self.assertTrue(all(name == TOP or name.startswith(TOP + "/")
                            for name in members))

    def test_the_telemetry_configuration_reaches_neither_kit_nor_output(self):
        tarball = self.made()
        with gzip.open(tarball) as f:
            self.assertNotIn(MARKER.encode(), f.read())
        self.assertNotIn(MARKER, self.output)

    def test_the_telemetry_configuration_is_never_opened(self):
        # Changed after the package's sums were written: not a refusal,
        # because the tool does not read it.
        self.put(self.package, "phi_telemetry.json", b"changed")
        self.made()

    def test_the_description_names_commit_version_abi_and_arch(self):
        members = self.members(self.made())
        self.assertEqual(
            {"framework_commit": self.commit, "chrome_version": VERSION,
             "abi_version": 14, "linux_shell_abi_version": 31,
             "arch": "x64"},
            json.loads(members[TOP + "/phi-framework.json"]))

    def test_a_development_kit_says_so(self):
        self.write_package({"DEV_COPY": b"dev\n"})
        members = self.members(self.made("--development"))
        self.assertIs(True, json.loads(
            members[TOP + "/phi-framework.json"])["development"])
        self.assertNotIn(TOP + "/DEV_COPY", members)

    def test_the_headers_are_the_checkouts(self):
        members = self.members(self.made())
        for name, data in self.headers.items():
            self.assertEqual(data, members[TOP + "/include/" + API + name])

    def test_the_sums_list_every_other_file_of_the_kit(self):
        members = self.members(self.made())
        sums = members.pop(TOP + "/SHA256SUMS").decode()
        self.assertEqual(
            "".join("%s  %s\n" % (sha256(data), name[len(TOP) + 1:])
                    for name, data in sorted(members.items())
                    if data is not None), sums)

    def test_the_tarball_has_its_sha256_file(self):
        tarball = self.made()
        with open(tarball, "rb") as f:
            digest = sha256(f.read())
        with open(tarball + ".sha256") as f:
            self.assertEqual("%s  %s.tar.gz\n" % (digest, TOP), f.read())

    def test_two_runs_give_the_same_bytes(self):
        first = self.made()
        second = self.run_kit(out=os.path.join(self.dir, "kit2"))
        self.assertEqual(0, second.returncode, second.stderr)
        with open(first, "rb") as f, open(os.path.join(
                self.dir, "kit2", TOP + ".tar.gz"), "rb") as g:
            self.assertEqual(f.read(), g.read())

    def test_an_existing_kit_is_not_overwritten(self):
        self.made()
        self.assertEqual(1, self.run_kit().returncode)

    # The refusals.
    def test_a_package_that_differs_from_its_sums_is_refused(self):
        self.put(self.package, "locales/en-US.pak", b"changed\n")
        self.assertRefused(self.run_kit(), "SHA256SUMS", "locales/en-US.pak")

    def test_a_package_file_the_sums_do_not_list_is_refused(self):
        self.put(self.package, "extra.pak", b"x\n")
        self.assertRefused(self.run_kit(), "SHA256SUMS", "extra.pak")

    def test_a_chrome_of_another_arch_is_refused(self):
        self.assertRefused(self.run_kit(arch="arm64"), "x86_64", "arm64")

    def test_a_checkout_away_from_the_locked_commit_is_refused(self):
        self.git("commit", "-q", "--allow-empty", "-m", "later")
        self.assertRefused(self.run_kit(), self.commit)

    def test_an_uncommitted_interface_change_is_refused(self):
        self.put(self.src, API + "phi_ids.h", b"// edited\n")
        self.assertRefused(self.run_kit(), "uncommitted", "phi_framework")

    def test_headers_with_other_abi_numbers_than_the_lock_are_refused(self):
        for field in ("abi_version", "linux_shell_abi_version"):
            with self.subTest(field):
                self.write_lock(**{field: 99})
                self.assertRefused(self.run_kit(), field)

    def test_a_development_package_without_the_flag_is_refused(self):
        for marker in ("DEV_COPY", "VM_TEST"):
            with self.subTest(marker):
                shutil.rmtree(self.package)
                self.write_package({marker: b"x\n"})
                self.assertRefused(self.run_kit(), marker, "--development")

    def test_the_flag_without_a_development_package_is_refused(self):
        self.assertRefused(self.run_kit("--development"), "--development")

    def test_a_chrome_without_the_checkouts_version_is_refused(self):
        self.framework_files["chrome"] = elf(0x3e)
        self.write_package()
        self.assertRefused(self.run_kit(), VERSION)


if __name__ == "__main__":
    unittest.main()
