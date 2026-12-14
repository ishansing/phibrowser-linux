#!/usr/bin/env python3
# Copyright 2026 Phinomenon Inc.
# Licensed under the Apache License, Version 2.0; see the LICENSE file.
"""Tests of fetch-framework.py. Run: python3 tools/fetch_framework_test.py

Each test writes a framework.lock and a small kit tarball into a temporary
directory. Nothing touches the network: urllib.request.urlopen is replaced
by a stand-in that serves the kit's bytes and records the URL.
"""

import contextlib
import hashlib
import importlib.util
import io
import json
import os
import shutil
import sys
import tarfile
import tempfile
import unittest
import unittest.mock

TOOLS_DIR = os.path.dirname(os.path.abspath(__file__))
sys.dont_write_bytecode = True
sys.path.insert(0, TOOLS_DIR)


def load_fetch():
    spec = importlib.util.spec_from_file_location(
        "fetch_framework", os.path.join(TOOLS_DIR, "fetch-framework.py"))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


fetch = load_fetch()
COMMIT = "2f6aaab9a680de763988a74d6a9199d47d3dfaef"
TOP = "phi-browser-framework-linux-x64"
NAME = TOP + ".tar.gz"
URL = ("https://github.com/phibrowser/phibrowser-framework/releases/download/"
       "linux-v0.1.4.3626/" + NAME)


def sha256(data):
    return hashlib.sha256(data).hexdigest()


class FetchTest(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp(prefix="fetch_framework_test.")
        self.addCleanup(shutil.rmtree, self.dir)
        self.out = os.path.join(self.dir, "out", "framework-x64")
        self.info = {"framework_commit": COMMIT,
                     "chrome_version": "158.0.8127.127", "abi_version": 14,
                     "linux_shell_abi_version": 31, "arch": "x64"}
        self.tarball = os.path.join(self.dir, NAME)

    # The kit: files of one top-level directory, SHA256SUMS of the others.
    def kit_files(self):
        files = {"chrome": b"\x7fELF fake chrome\n",
                 "locales/en-US.pak": b"pak\n",
                 "include/chrome/browser/phinomenon/phi_framework/"
                 "phi_framework_api.h": b"// api\n",
                 "phi-framework.json": json.dumps(self.info).encode()}
        files["SHA256SUMS"] = "".join(
            "%s  %s\n" % (sha256(data), rel)
            for rel, data in sorted(files.items())).encode()
        return files

    def write_kit(self, files=None, extra=()):
        """Writes the tarball; |extra| is a list of (TarInfo, bytes or
        None) added after the files. Returns its bytes."""
        files = self.kit_files() if files is None else files
        with tarfile.open(self.tarball, "w:gz") as tar:
            for rel, data in sorted(files.items()):
                info = tarfile.TarInfo(TOP + "/" + rel)
                info.size = len(data)
                tar.addfile(info, io.BytesIO(data))
            for info, data in extra:
                tar.addfile(info, io.BytesIO(data) if data else None)
        with open(self.tarball, "rb") as f:
            return f.read()

    def write_lock(self, tag="linux-v0.1.4.3626", digest="", abi=14,
                   shell_abi=31):
        lock = {"abi_version": abi, "linux_shell_abi_version": shell_abi,
                "release": {
                    "repository": "phibrowser/phibrowser-framework",
                    "tag": tag,
                    "assets": {
                        "x64": {"name": NAME, "sha256": digest},
                        "arm64": {
                            "name": "phi-browser-framework-linux-arm64.tar.gz",
                            "sha256": ""}}}}
        path = os.path.join(self.dir, "framework.lock")
        with open(path, "w") as f:
            json.dump(lock, f)
        return path

    def run_fetch(self, *args, lock=None, served=None):
        """(exit message or None, stdout, the URLs asked for)."""
        urls = []

        def urlopen(url, *rest, **kwargs):
            urls.append(url)
            return io.BytesIO(served or b"")

        argv = ["--lock", lock or self.write_lock(), "--arch", "x64",
                "--out", self.out] + list(args)
        stdout = io.StringIO()
        message = None
        with unittest.mock.patch.object(fetch.urllib.request, "urlopen",
                                        urlopen), \
                contextlib.redirect_stdout(stdout):
            try:
                fetch.main(argv)
            except SystemExit as error:
                message = str(error)
        return message, stdout.getvalue(), urls

    def assertRefused(self, result, *words):
        message, _, _ = result
        self.assertIsNotNone(message)
        self.assertTrue(message.startswith("fetch-framework: "), message)
        for word in words:
            self.assertIn(word, message)
        self.assertFalse(os.path.exists(self.out))

    def assertLanded(self, result):
        message, stdout, _ = result
        self.assertIsNone(message)
        with open(os.path.join(self.out, "chrome"), "rb") as f:
            self.assertEqual(b"\x7fELF fake chrome\n", f.read())
        self.assertEqual("framework 158.0.8127.127 %s (x64) in %s" % (
            COMMIT[:12], self.out), stdout.splitlines()[-1])
        self.assertEqual([], [n for n in os.listdir(os.path.dirname(self.out))
                              if n != "framework-x64"])

    # The download.
    def test_an_empty_tag_downloads_nothing_and_says_to_pass_a_tarball(self):
        result = self.run_fetch(lock=self.write_lock(tag="", digest="0" * 64))
        self.assertRefused(result, "framework.lock names no published "
                           "framework kit for x64 yet: pass --tarball with "
                           "a kit")
        self.assertEqual([], result[2])

    def test_a_tag_without_a_sha256_downloads_nothing(self):
        result = self.run_fetch(lock=self.write_lock(digest=""))
        self.assertRefused(result, "no published framework kit for x64")
        self.assertEqual([], result[2])

    def test_the_url_is_built_from_the_lock_and_the_kit_lands(self):
        data = self.write_kit()
        result = self.run_fetch(lock=self.write_lock(digest=sha256(data)),
                                served=data)
        self.assertEqual([URL], result[2])
        self.assertLanded(result)

    def test_a_download_with_another_sha256_is_refused(self):
        data = self.write_kit()
        result = self.run_fetch(lock=self.write_lock(digest="0" * 64),
                                served=data)
        self.assertRefused(result, "sha256", sha256(data))

    # The sha256 rule with --tarball.
    def test_a_tarball_is_checked_against_a_pinned_sha256(self):
        data = self.write_kit()
        self.assertLanded(self.run_fetch(
            "--tarball", self.tarball, lock=self.write_lock(
                digest=sha256(data))))

    def test_a_tarball_with_another_sha256_than_the_pinned_is_refused(self):
        self.write_kit()
        self.assertRefused(self.run_fetch(
            "--tarball", self.tarball, lock=self.write_lock(digest="0" * 64)),
            "sha256")

    def test_a_tarball_without_a_pinned_sha256_needs_the_flag(self):
        self.write_kit()
        self.assertRefused(self.run_fetch("--tarball", self.tarball),
                           "--no-verify-sha256")
        result = self.run_fetch("--tarball", self.tarball,
                                "--no-verify-sha256")
        self.assertLanded(result)
        self.assertEqual([], result[2])

    def test_the_flag_with_a_pinned_sha256_is_refused(self):
        data = self.write_kit()
        self.assertRefused(self.run_fetch(
            "--tarball", self.tarball, "--no-verify-sha256",
            lock=self.write_lock(digest=sha256(data))),
            "--no-verify-sha256")

    # Unpacking.
    def unsafe(self, info, data=None):
        self.write_kit(extra=[(info, data)])
        return self.run_fetch("--tarball", self.tarball, "--no-verify-sha256")

    def test_each_unsafe_member_is_refused(self):
        def member(name, kind=tarfile.REGTYPE, link=""):
            info = tarfile.TarInfo(name)
            info.type = kind
            info.linkname = link
            return info

        cases = {
            "absolute": member("/etc/x"),
            "dotdot": member(TOP + "/../x"),
            "outside": member("other/x"),
            "symlink-out": member(TOP + "/l", tarfile.SYMTYPE, "../../x"),
            "symlink-abs": member(TOP + "/l", tarfile.SYMTYPE, "/etc/passwd"),
            "hardlink-out": member(TOP + "/h", tarfile.LNKTYPE, "other/x"),
            "device": member(TOP + "/d", tarfile.CHRTYPE),
            "block": member(TOP + "/b", tarfile.BLKTYPE),
            "fifo": member(TOP + "/f", tarfile.FIFOTYPE),
        }
        for case, info in cases.items():
            with self.subTest(case):
                self.assertRefused(self.unsafe(info), "refus")

    def test_a_symlink_inside_the_tree_is_accepted(self):
        info = tarfile.TarInfo(TOP + "/locales/link.pak")
        info.type = tarfile.SYMTYPE
        info.linkname = "en-US.pak"
        files = self.kit_files()
        self.write_kit(files, extra=[(info, None)])
        self.assertLanded(self.run_fetch("--tarball", self.tarball,
                                         "--no-verify-sha256"))

    def test_a_kit_whose_files_differ_from_its_sums_is_refused(self):
        files = self.kit_files()
        files["chrome"] = b"another chrome\n"
        self.write_kit(files)
        self.assertRefused(self.run_fetch("--tarball", self.tarball,
                                          "--no-verify-sha256"),
                           "SHA256SUMS", "chrome")

    def test_a_file_the_sums_do_not_list_is_refused(self):
        files = self.kit_files()
        files["extra"] = b"unlisted\n"
        self.write_kit(files)
        self.assertRefused(self.run_fetch("--tarball", self.tarball,
                                          "--no-verify-sha256"),
                           "SHA256SUMS", "extra")

    def test_sums_that_name_a_file_outside_the_kit_are_refused(self):
        outside = os.path.join(self.dir, "outside")
        with open(outside, "wb") as f:
            f.write(b"outside\n")
        for name in (outside, "../outside", "locales/../../outside", ""):
            with self.subTest(name):
                files = self.kit_files()
                files["SHA256SUMS"] += ("%s  %s\n" % (
                    sha256(b"outside\n"), name)).encode()
                self.write_kit(files)
                self.assertRefused(self.run_fetch(
                    "--tarball", self.tarball, "--no-verify-sha256"),
                    "SHA256SUMS", repr(name))

    # phi-framework.json.
    def test_a_kit_of_another_arch_is_refused(self):
        self.info["arch"] = "arm64"
        self.write_kit()
        self.assertRefused(self.run_fetch("--tarball", self.tarball,
                                          "--no-verify-sha256"),
                           "arm64", "x64")

    def test_a_kit_with_another_abi_than_the_lock_is_refused(self):
        self.write_kit()
        for abi, shell_abi, word in ((15, 31, "abi_version"),
                                     (14, 30, "linux_shell_abi_version")):
            with self.subTest(word):
                self.assertRefused(self.run_fetch(
                    "--tarball", self.tarball, "--no-verify-sha256",
                    lock=self.write_lock(abi=abi, shell_abi=shell_abi)),
                    word)

    def test_a_refused_kit_leaves_the_framework_there_untouched(self):
        self.write_kit()
        self.assertLanded(self.run_fetch("--tarball", self.tarball,
                                         "--no-verify-sha256"))
        self.info["arch"] = "arm64"
        self.write_kit()
        message, _, _ = self.run_fetch("--tarball", self.tarball,
                                       "--no-verify-sha256")
        self.assertIn("arm64", message)
        self.assertTrue(os.path.exists(os.path.join(self.out, "chrome")))
        self.assertFalse(os.path.exists(self.out + ".partial"))

    def test_a_lock_without_release_is_refused(self):
        path = self.write_lock()
        with open(path) as f:
            lock = json.load(f)
        del lock["release"]
        with open(path, "w") as f:
            json.dump(lock, f)
        self.write_kit()
        self.assertRefused(self.run_fetch("--tarball", self.tarball,
                                          "--no-verify-sha256", lock=path),
                           "release")


if __name__ == "__main__":
    unittest.main()
